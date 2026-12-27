// SPDX-License-Identifier: GPL-3.0-or-later
#include "downloadmanager.h"
#include "localfolders.h"
#include "cardfolder.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRunnable>
#include <QSet>
#include <QStorageInfo>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

#include <cstring>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include "database.h"
#include "feedupdater.h"
#include "filenames.h"
#include "slowcall.h"
#include "netutil.h"
#include "removablemedia.h"

namespace {
const int MaxRedirects = 10;
const int StallTimeoutMs = 60000;
const char PartSuffix[] = ".part";
// (489) A card download: what may wait for the card before nothing more is taken from the network,
// when it goes on, and what the reply may hold itself
const int CardPendingMax = 2 * 1024 * 1024;
const int CardPendingResume = 512 * 1024;
const int CardReadBuffer = 1024 * 1024;
}

// (377) Lets the worker reach the manager as long as it lives (same pattern
// as RemovableMedia): the destructor clears target under the mutex
struct DownloadManager::VerifyShared
{
    QMutex mutex;
    DownloadManager *target = nullptr;
};

namespace {
// (388) File names of vfat are not compared by their bytes: a PC can change
// case or the Unicode form (Mac: decomposed umlauts)
QString nameKey(const QString &name)
{
    return name.normalized(QString::NormalizationForm_C).toLower();
}

// (388) The names in a folder: key (nameKey) -> real name. Returns 0 or the
// errno of the failing call. ENOENT/ENOTDIR = the folder is not there; every
// other error (EIO, EACCES, ...) means "the card does not tell", never
// "missing".
int listFolder(const QString &folder, QHash<QString, QString> *names, QSet<QString> *doubles = nullptr)
{
    DIR *dir = opendir(QFile::encodeName(folder).constData());
    if (!dir) {
        return errno;
    }
    errno = 0;
    while (struct dirent *entry = readdir(dir)) {
        const QString name = QFile::decodeName(entry->d_name);
        if (name != QLatin1String(".") && name != QLatin1String("..")) {
            const QString key = nameKey(name);
            if (doubles && names->contains(key)) {
                doubles->insert(key);       // (401e) two names that count as one (vfat: NFC and NFD side by side)
            }
            names->insert(key, name);
        }
        errno = 0;
    }
    const int error = errno;
    closedir(dir);
    return error;
}

bool folderGone(int error)
{
    return error == ENOENT || error == ENOTDIR;
}

// <mount>/<card folder>/<podcast folder> - the only folders Sailcast removes
// (400: the card folder is the user's, default "Podcasts")
bool isPodcastFolder(const QString &folder, const QString &mountPoint)
{
    const QString root = CardFolder::root(mountPoint) + QLatin1Char('/');
    const QString clean = QDir::cleanPath(folder);
    return clean.startsWith(root, Qt::CaseInsensitive) && clean.mid(root.size()).indexOf(QLatin1Char('/')) < 0
            && clean.size() > root.size();
}
} // namespace

// (377) Which downloads on a card that is there have lost their file. All file
// access happens here, never in the GUI thread. A file counts as gone only
// when the card answers as the expected one (mounted, not read-only, same
// UUID) before the look and after it.
// (388) One directory listing per podcast folder instead of a stat per file
// (thousands of files on vfat); only ENOENT means missing, any other error
// ends the look at this card without a result; a listing that misses more
// than half of the entries is made once more after a second (slow card, file
// system not ready); names are compared without case and in NFC.
class CardVerifyJob : public QRunnable
{
public:
    CardVerifyJob(const QSharedPointer<DownloadManager::VerifyShared> &shared, const QList<CardEntry> &entries,
                  int generation)
        : m_shared(shared), m_entries(entries), m_generation(generation) {}
    void run() override
    {
        QElapsedTimer clock;
        clock.start();
        QHash<QString, QList<CardEntry> > byCard;
        for (int i = 0; i < m_entries.size(); ++i) {
            byCard[m_entries.at(i).cardId].append(m_entries.at(i));
        }
        QList<qint64> missingIds;
        QStringList missingPaths;
        QList<qint64> foundIds;
        QList<qint64> foundSizes;
        QList<qint64> gonePodcasts;
        QList<qint64> scannedPodcasts;
        for (QHash<QString, QList<CardEntry> >::const_iterator it = byCard.constBegin(); it != byCard.constEnd(); ++it) {
            const QString uuid = it.value().first().uuid;
            // (review) Without a remembered UUID the card cannot be told from
            // another one with the same folder name: nothing is removed
            if (uuid.isEmpty() || !RemovableMedia::usableNow(it.key(), uuid)) {
                continue;
            }
            QHash<QString, QList<CardEntry> > byFolder;
            for (int i = 0; i < it.value().size(); ++i) {
                byFolder[QFileInfo(it.value().at(i).path).absolutePath()].append(it.value().at(i));
            }
            QList<qint64> cMissingIds;
            QStringList cMissingPaths;
            QList<qint64> cFoundIds;
            QList<qint64> cFoundSizes;
            QList<qint64> cGone;
            QList<qint64> cScanned;
            bool aborted = false;
            for (QHash<QString, QList<CardEntry> >::const_iterator f = byFolder.constBegin();
                 f != byFolder.constEnd() && !aborted; ++f) {
                QHash<QString, QString> names;
                int error = listFolder(f.key(), &names);
                if (error != 0 && !folderGone(error)) {
                    qWarning("Downloads: card %s - listing a podcast folder failed (error %d), nothing is judged",
                             qPrintable(it.key()), error);
                    aborted = true;
                    break;
                }
                if (error == 0) {
                    int absent = 0;
                    for (int i = 0; i < f.value().size(); ++i) {
                        if (!names.contains(nameKey(QFileInfo(f.value().at(i).path).fileName()))) {
                            ++absent;
                        }
                    }
                    if (absent * 2 > f.value().size()) {
                        // (388) Looks like a lot: a second look after a pause
                        QThread::msleep(1000);
                        names.clear();
                        error = listFolder(f.key(), &names);
                        if (error != 0 && !folderGone(error)) {
                            qWarning("Downloads: card %s - listing a podcast folder failed (error %d), nothing is judged",
                                     qPrintable(it.key()), error);
                            aborted = true;
                            break;
                        }
                    }
                }
                const bool gone = error != 0;
                for (int i = 0; i < f.value().size(); ++i) {
                    const CardEntry &e = f.value().at(i);
                    if (!cScanned.contains(e.podcastId)) {
                        cScanned.append(e.podcastId);
                    }
                    const QString real = gone ? QString() : names.value(nameKey(QFileInfo(e.path).fileName()));
                    if (real.isEmpty()) {
                        cMissingIds.append(e.id);
                        cMissingPaths.append(e.path);
                        if (gone && !cGone.contains(e.podcastId)) {
                            cGone.append(e.podcastId);
                        }
                    } else {
                        cFoundIds.append(e.id);
                        cFoundSizes.append(QFileInfo(f.key() + QLatin1Char('/') + real).size());
                    }
                }
            }
            // (review) The card must still be the one after the last look: a
            // card pulled meanwhile makes every file "not there"
            if (aborted || !RemovableMedia::usableNow(it.key(), uuid)) {
                continue;
            }
            missingIds += cMissingIds;
            missingPaths += cMissingPaths;
            foundIds += cFoundIds;
            foundSizes += cFoundSizes;
            gonePodcasts += cGone;
            scannedPodcasts += cScanned;
        }
        qInfo("Downloads: card scan of %d entries took %lld ms, %d not there", int(m_entries.size()),
              (long long)clock.elapsed(), int(missingIds.size()));
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onCardsVerified", Qt::QueuedConnection,
                                      Q_ARG(int, m_generation),
                                      Q_ARG(QList<qint64>, missingIds), Q_ARG(QStringList, missingPaths),
                                      Q_ARG(QList<qint64>, foundIds), Q_ARG(QList<qint64>, foundSizes),
                                      Q_ARG(QList<qint64>, gonePodcasts), Q_ARG(QList<qint64>, scannedPodcasts));
        }
    }
private:
    QSharedPointer<DownloadManager::VerifyShared> m_shared;
    QList<CardEntry> m_entries;
    int m_generation;
};

// (388) "Rescan": the missing files again, by name. The folders directly below
// <mount>/Podcasts are listed once; an entry is linked to the file of the same
// name (case and Unicode form ignored) when exactly one such file exists.
class CardRescanJob : public QRunnable
{
public:
    CardRescanJob(const QSharedPointer<DownloadManager::VerifyShared> &shared, const QList<CardEntry> &entries,
                  const CardLookFor &lookFor, const QString &lookForUuid, int generation)
        : m_shared(shared), m_entries(entries), m_lookFor(lookFor), m_lookForUuid(lookForUuid)
        , m_generation(generation) {}
    void run() override
    {
        QHash<QString, QList<CardEntry> > byCard;
        for (int i = 0; i < m_entries.size(); ++i) {
            byCard[m_entries.at(i).cardId].append(m_entries.at(i));
        }
        QList<qint64> ids;
        QStringList newPaths;
        for (QHash<QString, QList<CardEntry> >::const_iterator it = byCard.constBegin(); it != byCard.constEnd(); ++it) {
            const QString uuid = it.value().first().uuid;
            QString mount;
            if (uuid.isEmpty() || RemovableMedia::state(it.key(), uuid, &mount) != RemovableMedia::Mounted
                    || !RemovableMedia::usableNow(it.key(), uuid) || mount.isEmpty()) {
                continue;
            }
            const QString root = CardFolder::root(mount);     // (400)
            // file name key -> full paths of that name: in the card folder,
            // (401b) and in the earlier card folders (a move stopped half-way,
            // a file left behind) - a name in the card folder wins
            QHash<QString, QStringList> found;
            QHash<QString, QStringList> foundEarlier;
            if (collect(root, &found) != 0) {
                continue;
            }
            QStringList earlierRoots;
            const QStringList previous = CardFolder::previous();
            for (int p = 0; p < previous.size(); ++p) {
                const QString old = QDir::cleanPath(mount + QLatin1Char('/') + previous.at(p));
                bool seen = old.compare(root, Qt::CaseInsensitive) == 0;
                for (int k = 0; !seen && k < earlierRoots.size(); ++k) {
                    seen = earlierRoots.at(k).compare(old, Qt::CaseInsensitive) == 0;
                }
                if (!seen) {
                    earlierRoots.append(old);
                    collect(old, &foundEarlier);    // a folder that is gone is no error
                }
            }
            for (int i = 0; i < it.value().size(); ++i) {
                const QString key = nameKey(QFileInfo(it.value().at(i).path).fileName());
                QStringList hits = found.value(key);
                if (hits.isEmpty()) {
                    hits = foundEarlier.value(key);
                }
                if (hits.size() == 1) {
                    ids.append(it.value().at(i).id);
                    newPaths.append(hits.first());
                }
            }
            if (!RemovableMedia::usableNow(it.key(), uuid)) {
                // The card went while we looked: nothing found counts
                ids.clear();
                newPaths.clear();
            }
        }
        QList<qint64> linkIds;
        QStringList linkPaths;
        lookForFiles(&linkIds, &linkPaths);
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onCardsRescanned", Qt::QueuedConnection,
                                      Q_ARG(int, m_generation), Q_ARG(QList<qint64>, ids), Q_ARG(QStringList, newPaths),
                                      Q_ARG(QList<qint64>, linkIds), Q_ARG(QStringList, linkPaths));
        }
    }
private:
    // The names of the entries (folders and files) in a folder, as listFolder
    static int listFolderNames(const QString &folder, QHash<QString, QString> *names)
    {
        return listFolder(folder, names);
    }

    // The files of the podcast folders below root into found (0 = root read)
    static int collect(const QString &root, QHash<QString, QStringList> *found)
    {
        QHash<QString, QString> folders;
        const int error = listFolderNames(root, &folders);
        if (error != 0) {
            return error;
        }
        for (QHash<QString, QString>::const_iterator f = folders.constBegin(); f != folders.constEnd(); ++f) {
            const QString folder = root + QLatin1Char('/') + f.value();
            QHash<QString, QString> files;
            if (listFolder(folder, &files) != 0) {
                continue;       // a file, or not readable: not looked at
            }
            for (QHash<QString, QString>::const_iterator n = files.constBegin(); n != files.constEnd(); ++n) {
                (*found)[n.key()].append(folder + QLatin1Char('/') + n.value());
            }
        }
        return 0;
    }

    // (401e) The files of episodes without a download, in the podcast's own
    // folder on the card (the card folder first, then the earlier ones): a
    // name is a hit when exactly one file has it and it is not empty. Every
    // candidate gets one file at most; the names are tried in their order.
    void lookForFiles(QList<qint64> *linkIds, QStringList *linkPaths) const
    {
        if (m_lookFor.isEmpty() || m_lookForUuid.isEmpty()) {
            return;
        }
        QString mount;
        if (RemovableMedia::state(m_lookFor.cardId, m_lookForUuid, &mount) != RemovableMedia::Mounted
                || !RemovableMedia::usableNow(m_lookFor.cardId, m_lookForUuid) || mount.isEmpty()) {
            return;
        }
        QStringList roots;
        roots.append(CardFolder::root(mount));
        const QStringList previous = CardFolder::previous();
        for (int p = 0; p < previous.size(); ++p) {
            const QString old = QDir::cleanPath(mount + QLatin1Char('/') + previous.at(p));
            bool seen = false;
            for (int k = 0; !seen && k < roots.size(); ++k) {
                seen = roots.at(k).compare(old, Qt::CaseInsensitive) == 0;
            }
            if (!seen) {
                roots.append(old);
            }
        }
        // The names in the podcast folder of each root (a folder that is gone
        // or does not tell has no names)
        QList<QHash<QString, QString> > names;
        QList<QSet<QString> > doubles;      // names that occur twice in a folder: not a unique file
        QStringList folders;
        for (int r = 0; r < roots.size(); ++r) {
            QHash<QString, QString> listed;
            QSet<QString> twice;
            const QString folder = roots.at(r) + QLatin1Char('/') + m_lookFor.folderName;
            if (listFolder(folder, &listed, &twice) != 0) {
                listed.clear();
                twice.clear();
            }
            names.append(listed);
            doubles.append(twice);
            folders.append(folder);
        }
        QSet<QString> used;
        for (int i = 0; i < m_lookFor.candidates.size(); ++i) {
            const CardCandidate &candidate = m_lookFor.candidates.at(i);
            bool linked = false;
            for (int n = 0; !linked && n < candidate.names.size(); ++n) {
                const QString key = nameKey(candidate.names.at(n));
                // The card folder wins over an earlier one
                for (int r = 0; !linked && r < roots.size(); ++r) {
                    if (!names.at(r).contains(key) || doubles.at(r).contains(key)) {
                        continue;
                    }
                    const QString path = folders.at(r) + QLatin1Char('/') + names.at(r).value(key);
                    const QFileInfo file(path);
                    if (used.contains(path) || !file.isFile() || file.size() <= 0) {     // not a folder of that name
                        continue;
                    }
                    used.insert(path);
                    linkIds->append(candidate.id);
                    linkPaths->append(path);
                    linked = true;
                }
            }
        }
        if (!RemovableMedia::usableNow(m_lookFor.cardId, m_lookForUuid)) {
            // The card went while we looked: nothing found counts
            linkIds->clear();
            linkPaths->clear();
        }
    }

    QSharedPointer<DownloadManager::VerifyShared> m_shared;
    QList<CardEntry> m_entries;
    CardLookFor m_lookFor;
    QString m_lookForUuid;
    int m_generation;
};

// (388) The manual "delete played" for files on a card: removes the files
// (a missing file counts as deleted), then the podcast folders that are empty
// afterwards - only <mount>/Podcasts/<folder>, only with rmdir (a folder with
// foreign files stays). The card is asked again before every 25th file.
class CardDeleteJob : public QRunnable
{
public:
    CardDeleteJob(const QSharedPointer<DownloadManager::VerifyShared> &shared, const QList<CardEntry> &entries,
                  int generation)
        : m_shared(shared), m_entries(entries), m_generation(generation) {}
    void run() override
    {
        QList<qint64> ids;
        QStringList paths;
        int failed = 0;
        int firstReason = DownloadManager::CardDeleteOk;    // (415) of the first file that stays
        int logged = 0;
        qint64 bytes = 0;
        QHash<QString, QString> mounts;     // card id -> mount point
        QHash<QString, int> cardReason;     // card id -> why not (0 = usable at the last look)
        QSet<QString> folders;
        // (415) A file that stays: the reason in the log (the file name only,
        // the first 20) and the first reason for the message
        const auto keep = [&](const CardEntry &e, int reason, int error) {
            ++failed;
            if (firstReason == DownloadManager::CardDeleteOk) {
                firstReason = reason;
            }
            if (logged < 20) {
                ++logged;
                const QString why = DownloadManager::cardDeleteReasonName(reason)
                        + (error ? QStringLiteral(" (errno %1)").arg(error) : QString());
                qInfo("Downloads: card delete: %s stays - %s", qPrintable(QFileInfo(e.path).fileName()),
                      qPrintable(why));
            }
        };
        for (int i = 0; i < m_entries.size(); ++i) {
            const CardEntry &e = m_entries.at(i);
            if (i % 25 == 0) {
                cardReason.clear();
            }
            if (!cardReason.contains(e.cardId)) {
                // (415) Safety net: no remembered UUID = it could be another
                // card under the same folder name; the reason is named, not
                // counted silently (build 414: 7 files, 0 deleted, no line)
                QString mount;
                int why = DownloadManager::CardDeleteOk;
                if (e.uuid.isEmpty()) {
                    why = DownloadManager::CardDeleteNotRecognized;
                } else {
                    const RemovableMedia::State state = RemovableMedia::state(e.cardId, e.uuid, &mount);
                    if (state == RemovableMedia::Unverified) {
                        why = DownloadManager::CardDeleteNotRecognized;
                    } else if (state == RemovableMedia::OtherCard) {
                        why = DownloadManager::CardDeleteOtherCard;
                    } else if (state != RemovableMedia::Mounted) {
                        why = DownloadManager::CardDeleteNotReady;
                    } else if (!RemovableMedia::usableNow(e.cardId, e.uuid)) {
                        why = RemovableMedia::cardFor(mount).readOnly ? DownloadManager::CardDeleteReadOnly
                                                                      : DownloadManager::CardDeleteNotReady;
                    }
                }
                cardReason.insert(e.cardId, why);
                if (why == DownloadManager::CardDeleteOk) {
                    mounts.insert(e.cardId, mount);
                }
            }
            if (cardReason.value(e.cardId) != DownloadManager::CardDeleteOk) {
                keep(e, cardReason.value(e.cardId), 0);
                continue;
            }
            const QFileInfo info(e.path);
            const qint64 size = info.size();
            // (388, review) Only a real unlink or ENOENT counts as deleted; any
            // other error (EIO, EACCES, read-only) keeps the entry, and "not
            // found" is believed only while the card still answers as the card
            bool gone = LocalFolders::sysUnlink(QFile::encodeName(e.path).constData()) == 0;
            const int error = gone ? 0 : errno;
            if (!gone && error == ENOENT) {
                gone = RemovableMedia::usableNow(e.cardId, e.uuid);
                if (!gone) {
                    keep(e, DownloadManager::CardDeleteNotReady, 0);
                    continue;
                }
            }
            if (gone) {
                ids.append(e.id);
                paths.append(e.path);
                bytes += qMax<qint64>(0, size);
                folders.insert(info.absolutePath() + QLatin1Char('\t') + e.cardId);
            } else {
                keep(e, error == EROFS ? DownloadManager::CardDeleteReadOnly : DownloadManager::CardDeleteWriteError,
                     error);
            }
        }
        if (failed > logged) {
            qInfo("Downloads: card delete: %d more files stay", failed - logged);
        }
        for (QSet<QString>::const_iterator it = folders.constBegin(); it != folders.constEnd(); ++it) {
            const QStringList parts = it->split(QLatin1Char('\t'));
            const QString mount = mounts.value(parts.value(1));
            if (mount.isEmpty() || !isPodcastFolder(parts.value(0), mount)) {
                continue;
            }
            QHash<QString, QString> left;
            if (listFolder(parts.value(0), &left) == 0 && left.isEmpty()) {
                LocalFolders::removeDir(parts.value(0));
            }
        }
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onCardFilesDeleted", Qt::QueuedConnection,
                                      Q_ARG(int, m_generation), Q_ARG(QList<qint64>, ids), Q_ARG(QStringList, paths),
                                      Q_ARG(int, failed), Q_ARG(qint64, bytes), Q_ARG(int, firstReason));
        }
    }
private:
    QSharedPointer<DownloadManager::VerifyShared> m_shared;
    QList<CardEntry> m_entries;
    int m_generation;
};

// (389) Closes the file of a finished card download and puts it in place. On
// a card mounted with "flush" the last close() waits until the file's dirty
// pages are on the card (seconds at 1-4 MB/s); in the GUI thread that froze
// the whole interface. The descriptor was dup()ed, so the QFile in the GUI
// thread is closed at once and this is the last holder.
class CardFinishJob : public QRunnable
{
public:
    CardFinishJob(const QSharedPointer<DownloadManager::VerifyShared> &shared, qint64 episodeId, int fd,
                  const QString &part, const QString &target, const QString &ownPath)
        : m_shared(shared), m_episodeId(episodeId), m_fd(fd), m_part(part), m_target(target), m_own(ownPath) {}
    void run() override
    {
        QElapsedTimer clock;
        clock.start();
        const bool closeFailed = ::close(m_fd) != 0 && errno != EINTR;
        if (closeFailed) {
            qWarning("Downloads: closing %s failed (errno %d)", qPrintable(m_part), errno);
        }
        const qint64 closeMs = clock.elapsed();
        clock.restart();
        int result = 0;
        if (closeFailed) {
            // (389, review) The last write did not reach the card: not a finished file
            result = 3;
        }
        // A file of that name that is not this episode's own (another episode,
        // another app): not replaced
        QString target = m_target;
        if (result == 0 && QFile::exists(target) && m_own != target) {
            target = DownloadManager::withEpisodeNumber(target, m_episodeId);
        }
        // An old file of the same name is kept as ".old" until the new one is
        // in place (a failed rename on a card would have lost both)
        const QString old = target + QStringLiteral(".old");
        const bool replacing = result == 0 && QFile::exists(target);
        // (review) ::rename, not QFile::rename: Qt falls back to copy + remove,
        // which on a failing card could leave a partial copy
        const auto move = [](const QString &from, const QString &to) {
            return LocalFolders::sysRename(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0;
        };
        if (replacing) {
            LocalFolders::removeFile(old);
            if (!move(target, old)) {
                result = 1;
            }
        }
        if (result == 0 && !move(m_part, target)) {
            if (replacing) {
                move(old, target);
            }
            result = 2;
        }
        if (result == 0 && replacing) {
            LocalFolders::removeFile(old);
        }
        // (398, TODO 14c a) The new name is durable before the database points
        // to it (fsync of the file does not cover its name); vfat may answer
        // EINVAL - then there is nothing more to do
        if (result == 0) {
            const int dirFd = ::open(QFile::encodeName(QFileInfo(target).absolutePath()).constData(),
                                     O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (dirFd >= 0) {
                if (::fsync(dirFd) != 0 && errno != EINVAL && errno != ENOTSUP && errno != EROFS) {
                    qWarning("Downloads: folder sync after %s failed (errno %d)",
                             qPrintable(QFileInfo(target).fileName()), errno);
                }
                ::close(dirFd);
            }
        }
        const qint64 renameMs = clock.elapsed();
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onCardFinished", Qt::QueuedConnection,
                                      Q_ARG(qint64, m_episodeId), Q_ARG(int, result), Q_ARG(QString, target),
                                      Q_ARG(qint64, closeMs), Q_ARG(qint64, renameMs));
        }
    }
private:
    QSharedPointer<DownloadManager::VerifyShared> m_shared;
    qint64 m_episodeId;
    int m_fd;
    QString m_part;
    QString m_target;
    QString m_own;
};

// (473) ".part" files left on a card, in two steps: first a list of the old ones in the folders of
// Sailcast's podcasts; the GUI thread knows which are named like an episode; those are removed. At least
// 24 h old (vfat keeps local time with 2 s resolution; a changed clock must not make a fresh file old)
class CardPartsJob : public QRunnable
{
public:
    CardPartsJob(const QSharedPointer<DownloadManager::VerifyShared> &shared, int generation)
        : m_shared(shared), m_generation(generation) {}

    // In the folders of these names (nameKey) below the card folder and the earlier ones
    static QStringList list(const QString &mount, const QSet<QString> &podcastFolders)
    {
        QStringList found;
        QStringList roots(CardFolder::root(mount));
        const QStringList previous = CardFolder::previous();
        for (int p = 0; p < previous.size(); ++p) {
            const QString old = QDir::cleanPath(mount + QLatin1Char('/') + previous.at(p));
            if (!roots.contains(old, Qt::CaseInsensitive)) {
                roots.append(old);
            }
        }
        for (int r = 0; r < roots.size(); ++r) {
            QHash<QString, QString> folders;
            if (listFolder(roots.at(r), &folders) != 0) {
                continue;
            }
            for (QHash<QString, QString>::const_iterator f = folders.constBegin(); f != folders.constEnd(); ++f) {
                QHash<QString, QString> names;
                const QString folder = roots.at(r) + QLatin1Char('/') + f.value();
                if (!podcastFolders.contains(f.key()) || listFolder(folder, &names) != 0) {
                    continue;
                }
                for (QHash<QString, QString>::const_iterator n = names.constBegin(); n != names.constEnd(); ++n) {
                    const QString path = folder + QLatin1Char('/') + n.value();
                    if (n.key().endsWith(QLatin1String(PartSuffix)) && isOld(path)) {
                        found.append(path);
                    }
                }
            }
        }
        return found;
    }

    static bool isOld(const QString &path)
    {
        const QFileInfo info(path);
        return info.isFile() && !info.isSymLink() && info.lastModified() < QDateTime::currentDateTime().addDays(-1);
    }

    void run() override
    {
        QStringList found;
        int removed = 0;
        for (int c = 0; c < m_cardIds.size(); ++c) {
            const QString cardId = m_cardIds.at(c);
            const QString uuid = m_uuids.at(c);
            if (m_removing) {
                const QStringList paths = m_paths.value(cardId);
                for (int i = 0; i < paths.size(); ++i) {
                    if (!RemovableMedia::usableNow(cardId, uuid)) {
                        break;
                    }
                    removed += isOld(paths.at(i)) && LocalFolders::removeFile(paths.at(i)) ? 1 : 0;
                }
                continue;
            }
            QString mount;
            if (!RemovableMedia::usableNow(cardId, uuid)
                    || RemovableMedia::state(cardId, uuid, &mount) != RemovableMedia::Mounted || mount.isEmpty()) {
                continue;
            }
            found += list(mount, m_folders);
        }
        if (removed > 0) {
            qInfo("Downloads: %d old .part files of failed downloads removed from the memory card", removed);
        }
        QMutexLocker lock(&m_shared->mutex);
        if (!m_shared->target) {
            return;
        }
        if (m_removing) {
            QMetaObject::invokeMethod(m_shared->target, "onCardPartsRemoved", Qt::QueuedConnection);
        } else {
            QMetaObject::invokeMethod(m_shared->target, "onCardPartsFound", Qt::QueuedConnection,
                                      Q_ARG(int, m_generation), Q_ARG(QStringList, found));
        }
    }

    QStringList m_cardIds;
    QStringList m_uuids;                    // of m_cardIds
    QSet<QString> m_folders;                // nameKey of the podcast folders
    QHash<QString, QStringList> m_paths;    // by card: what to remove
    bool m_removing = false;

private:
    QSharedPointer<DownloadManager::VerifyShared> m_shared;
    int m_generation;
};

// (389) Removes the files of an unsubscribed podcast from a card (no result
// is needed: the entries go with the podcast). Same rules as CardDeleteJob:
// only a real unlink counts, the card is looked at every 25 files, a folder
// goes only when it is <card>/Podcasts/<name> and empty.
class CardRemoveJob : public QRunnable
{
public:
    explicit CardRemoveJob(const QList<CardEntry> &entries) : m_entries(entries) {}
    void run() override
    {
        int removed = 0;
        int kept = 0;
        QHash<QString, QString> mounts;
        QHash<QString, bool> usable;
        QSet<QString> folders;
        for (int i = 0; i < m_entries.size(); ++i) {
            const CardEntry &e = m_entries.at(i);
            if (i % 25 == 0) {
                usable.clear();
            }
            if (!usable.contains(e.cardId)) {
                QString mount;
                const bool ok = !e.uuid.isEmpty()
                        && RemovableMedia::state(e.cardId, e.uuid, &mount) == RemovableMedia::Mounted
                        && RemovableMedia::usableNow(e.cardId, e.uuid);
                usable.insert(e.cardId, ok);
                if (ok) {
                    mounts.insert(e.cardId, mount);
                }
            }
            if (!usable.value(e.cardId)) {
                ++kept;
                continue;
            }
            if (LocalFolders::sysUnlink(QFile::encodeName(e.path).constData()) == 0 || errno == ENOENT) {
                ++removed;
                folders.insert(QFileInfo(e.path).absolutePath() + QLatin1Char('\t') + e.cardId);
            } else {
                ++kept;
            }
        }
        for (QSet<QString>::const_iterator it = folders.constBegin(); it != folders.constEnd(); ++it) {
            const QStringList parts = it->split(QLatin1Char('\t'));
            const QString mount = mounts.value(parts.value(1));
            if (mount.isEmpty() || !isPodcastFolder(parts.value(0), mount)) {
                continue;
            }
            // Sailcast's own playlist (named after the folder) and the cover
            // that goes with it would keep the folder alive
            // (398e) The name has # ' % & replaced since 398e (FileNames::indexerSafe)
            const QString folderName = QFileInfo(parts.value(0)).fileName();
            const QString playlist = QDir(parts.value(0)).filePath(folderName + QStringLiteral(".m3u8"));
            const QString playlistSafe = QDir(parts.value(0)).filePath(FileNames::indexerSafe(folderName)
                                                                       + QStringLiteral(".m3u8"));
            // (398e, review) Each list only if it carries Sailcast's header (the
            // worker has no database for the SHA record): a list of the user's own stays
            bool removedList = false;
            const QStringList lists = playlist == playlistSafe ? QStringList(playlist)
                                                               : (QStringList() << playlist << playlistSafe);
            for (int l = 0; l < lists.size(); ++l) {
                QFile list(lists.at(l));
                if (!list.open(QIODevice::ReadOnly)) {
                    continue;
                }
                const bool ours = list.readLine(64).trimmed() == "#EXTM3U"
                                  && list.readLine(64).trimmed() == "# Sailcast";
                list.close();
                if (ours && LocalFolders::removeFile(lists.at(l))) {
                    removedList = true;
                }
            }
            if (removedList) {
                LocalFolders::removeFile(QDir(parts.value(0)).filePath(QStringLiteral("folder.jpg")));
            }
            QHash<QString, QString> left;
            if (listFolder(parts.value(0), &left) == 0 && left.isEmpty()) {
                LocalFolders::removeDir(parts.value(0));
            }
        }
        qInfo("Downloads: unsubscribed podcast - %d files removed from the memory card, %d stay", removed, kept);
    }
private:
    QList<CardEntry> m_entries;
};

DownloadManager::DownloadManager(Database *database, FeedUpdater *updater, QObject *parent)
    : QObject(parent)
    , m_database(database)
    , m_updater(updater)
    , m_network(new QNetworkAccessManager(this))
{
    NetworkAccess::keepAccessible(m_network);
    qRegisterMetaType<QList<qint64> >("QList<qint64>");
    m_verifyShared.reset(new VerifyShared);
    m_verifyShared->target = this;
    m_writer = new CardWriter(this);
    connect(m_writer, &CardWriter::opened, this, &DownloadManager::onPartOpened);
    connect(m_writer, &CardWriter::written, this, &DownloadManager::onPartWritten);
    connect(m_writer, &CardWriter::writeFailed, this, &DownloadManager::onPartWriteFailed);
    connect(m_writer, &CardWriter::finished, this, &DownloadManager::onPartFinished);
    connect(m_writer, &CardWriter::closed, this, &DownloadManager::onCardPartEnded);
    if (m_updater) {
        // Retry downloads that waited for a feed update (expired links)
        connect(m_updater, &FeedUpdater::podcastUpdated, this,
                [this](qint64 podcastId, int) { onFeedUpdated(podcastId); });
        connect(m_updater, &FeedUpdater::podcastFailed, this,
                [this](qint64 podcastId, const QString &) { onFeedUpdated(podcastId); });
    }
}

DownloadManager::~DownloadManager()
{
    // (377) A verify job stuck on a failing card must not keep the app from
    // closing: the pool is left behind then (same rule as RemovableMedia)
    if (m_verifyShared) {
        QMutexLocker lock(&m_verifyShared->mutex);
        m_verifyShared->target = nullptr;
    }
    if (m_verifyPool) {
        m_verifyPool->clear();
        if (m_verifyPool->waitForDone(2000)) {
            delete m_verifyPool;
        } else {
            qWarning("Downloads: a card does not answer - not waiting for it");
        }
    }
    if (m_finishPool) {
        // (389) A close that hangs on a card is left behind, as above (queued
        // finishes still run: their files are complete)
        if (m_finishPool->waitForDone(2000)) {
            delete m_finishPool;
        } else {
            qWarning("Downloads: a card does not finish a file - not waiting for it");
        }
    }
    // (412, code review) abort() reports "finished" at once and onFinished()
    // takes the job out of m_active: not while this loop walks it. A copy of
    // the list, and the reply no longer talks to us.
    const QList<JobPtr> jobs = m_active.values();
    for (const JobPtr &job : jobs) {
        if (job->reply) {
            job->reply->disconnect(this);
            job->reply->abort();
        }
        closeFile(job);
    }
    // (489) Waits a moment for the card (what is on the way is written); a ".part" that
    // stays is resumed or cleaned up later
    delete m_writer;
    m_writer = nullptr;
}

void DownloadManager::setMaxParallel(int count)
{
    m_maxParallel = qBound(1, count, 8);
}

void DownloadManager::setPassword(qint64 podcastId, const QString &password)
{
    if (password.isEmpty()) {
        m_passwords.remove(podcastId);
    } else {
        m_passwords.insert(podcastId, password);
    }
}

QString DownloadManager::defaultTarget(qint64 episodeId) const
{
    const EpisodeRow episode = m_database->episode(episodeId);
    if (!episode.id) {
        return QString();
    }
    QString target = m_directory + QLatin1Char('/') + FileNames::safe(episode.podcastTitle)
            + QLatin1Char('/') + FileNames::forEpisode(episode);
    // (320, code review) The name is date + title: two episodes with the same
    // title on one day got one file - the second download replaced the first,
    // and deleting either destroyed the other. A file of another episode (or
    // an unknown one) is there: the episode number goes into the name.
    if (QFile::exists(target) && episode.downloadPath != target) {
        const QFileInfo info(target);
        const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
        target = info.absolutePath() + QLatin1Char('/') + info.completeBaseName()
                + QStringLiteral(" (%1)").arg(episode.id) + suffix;
    }
    return target;
}

void DownloadManager::download(qint64 episodeId, const QString &targetPath, bool keepArchiveName)
{
    if (m_active.contains(episodeId)) {
        return;
    }
    if (LocalFolders::isLocalUrl(m_database->episode(episodeId).url)) {    // (478) a file of the user
        return;
    }
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue.at(i).episodeId == episodeId) {
            return;
        }
    }
    Queued queued;
    queued.episodeId = episodeId;
    queued.target = targetPath;
    queued.keepArchiveName = keepArchiveName;
    m_queue.append(queued);
    // Started from the event loop, so callers can queue several episodes
    // and connect to the signals first
    QMetaObject::invokeMethod(this, "pump", Qt::QueuedConnection);
}

bool DownloadManager::isWorking() const
{
    if (!m_active.isEmpty()) {
        return true;
    }
    for (const Queued &queued : m_queue) {
        if (!waitsForHold(queued.episodeId) || (m_archiveOnMobile && queued.keepArchiveName)) {
            return true;
        }
    }
    return false;
}

void DownloadManager::dropWaiting()
{
    const QList<Queued> queue = m_queue;
    m_queue.clear();
    for (const Queued &queued : queue) {
        m_mobileAllowed.remove(queued.episodeId);
        emit failed(queued.episodeId, cancelledError());
    }
}

bool DownloadManager::cancel(qint64 episodeId)
{
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue.at(i).episodeId == episodeId) {
            const Queued queued = m_queue.takeAt(i);
            m_mobileAllowed.remove(episodeId);
            if (queued.started && !queued.target.isEmpty()) {       // (478) its half file goes, too
                const QString part = queued.target + QLatin1String(PartSuffix);
                if (isCardPath(part) && m_verifyShared) {
                    endPart(episodeId, queued.target, part);
                } else {
                    LocalFolders::removeFile(part);
                }
            }
            emit failed(episodeId, cancelledError());
            QMetaObject::invokeMethod(this, "pump", Qt::QueuedConnection);
            return true;
        }
    }
    const JobPtr job = m_active.value(episodeId);
    if (!job) {
        return false;
    }
    if (job->finishing) {
        // (389) The file is complete and being put in place: it is removed
        // when that is done (onCardFinished)
        job->cancelRequested = true;
        return true;
    }
    job->cancelled = true;
    if (job->reply) {
        // onFinished() sees "cancelled" and cleans up
        job->reply->abort();
    } else {
        // Waiting for a feed update - no request running
        job->waitingForFeed = false;
        fail(job, cancelledError());
    }
    return true;
}

QList<qint64> DownloadManager::pendingIds() const
{
    QList<qint64> ids = m_active.keys();
    for (int i = 0; i < m_queue.size(); ++i) {
        ids.append(m_queue.at(i).episodeId);
    }
    return ids;
}

void DownloadManager::pump()
{
    for (int i = 0; i < m_queue.size() && m_active.size() < m_maxParallel;) {
        // (473) Its old ".part" is still being removed, or old ones on the card are: when that is done
        // (478) Nothing new is opened on a card while a half download is still
        // being closed or removed there: the GUI thread would wait with it
        if (m_ending.contains(m_queue.at(i).episodeId)
                || ((m_partsRemoving || !m_ending.isEmpty()) && isCardPath(m_queue.at(i).target))) {
            ++i;
            continue;
        }
        if (m_queue.at(i).notBefore > QDateTime::currentMSecsSinceEpoch()) {
            ++i;
            continue;
        }
        if (waitsForHold(m_queue.at(i).episodeId)
                && !(m_archiveOnMobile && m_queue.at(i).keepArchiveName)) {
            ++i;
            continue;
        }
        m_running = true;
        start(m_queue.takeAt(i));
        i = 0;      // start() may have failed and changed the queue
    }
    // pump() can be queued several times - report the end only once
    if (!isBusy() && m_running) {
        m_running = false;
        emit finished();
    }
}

qint64 DownloadManager::freeBytes() const
{
    const QStorageInfo storage(m_directory);
    return storage.isValid() ? storage.bytesAvailable() : -1;
}

bool DownloadManager::fitsInStorage(qint64 bytes) const
{
    const qint64 free = freeBytes();
    return free < 0 || free - qMax<qint64>(0, bytes) >= reserveBytes();
}

namespace {
// (380) The card of the last scan with this id (empty id: none)
RemovableMedia::Card snapshotCard(const RemovableMedia *cards, const QString &cardId)
{
    if (cards && !cardId.isEmpty()) {
        const QList<RemovableMedia::Card> list = cards->snapshot();
        for (int i = 0; i < list.size(); ++i) {
            if (list.at(i).id == cardId) {
                return list.at(i);
            }
        }
    }
    return RemovableMedia::Card();
}

// (380) The folder is the root of a mounted file system right now (reads the
// mount table; a folder left behind or a parent file system is not)
bool isMountRoot(const QString &root)
{
    if (root.isEmpty() || !QFileInfo(root).isDir()) {
        return false;
    }
    const QStorageInfo info(root);
    return info.isValid() && QDir::cleanPath(info.rootPath()) == QDir::cleanPath(root);
}
} // namespace

qint64 DownloadManager::freeBytesAt(const QString &path) const
{
    if (!isCardPath(path)) {
        return freeBytes();
    }
    if (m_cards->pathState(path) != RemovableMedia::CardAvailable) {
        return 0;
    }
    const QString root = RemovableMedia::volumeOf(path, RemovableMedia::mountRoots());
    QElapsedTimer clock;
    clock.start();
    qint64 free = 0;
    if (isMountRoot(root)) {
        const QStorageInfo info(root);
        free = info.bytesAvailable();
    }
    if (m_timingLog) {
        qWarning("TIMING card free space %lld MB, asked in %lld ms (scan said %lld MB)",
                 qint64(free / 1048576), qint64(clock.elapsed()),
                 qint64(snapshotCard(m_cards, m_cards->idForPath(path)).bytesFree / 1048576));
    }
    return free;
}

qint64 DownloadManager::reserveFor(const QString &path) const
{
    return isCardPath(path) ? 100LL * 1024 * 1024 : reserveBytes();
}

bool DownloadManager::fitsAt(const QString &path, qint64 bytes) const
{
    if (!isCardPath(path)) {
        return fitsInStorage(bytes);
    }
    const qint64 free = freeBytesAt(path);
    return free - qMax<qint64>(0, bytes) >= reserveFor(path);
}

bool DownloadManager::makeFolder(const QString &folder, QString *error) const
{
    const auto failWith = [error](const QString &text) {
        if (error) {
            *error = text;
        }
        return false;
    };
    const QString clean = QDir::cleanPath(folder);
    if (LocalFolders::isProtected(clean)) {     // (478)
        return failWith(QStringLiteral("This is a folder of the user: %1").arg(clean));
    }
    if (!onCardByName(clean)) {
        return QDir().mkpath(clean) ? true : failWith(QStringLiteral("Cannot create the folder %1").arg(clean));
    }
    // Only the known card that is there (scan), and not read-only; without
    // the card class (CLI) the mount check below decides alone
    if (m_cards) {
        if (m_cards->pathState(clean) != RemovableMedia::CardAvailable) {
            return failWith(cardMissingError());
        }
        if (snapshotCard(m_cards, m_cards->idForPath(clean)).readOnly) {
            return failWith(cardReadOnlyError());
        }
    }
    // The scan can be 1.5 s old: the card's folder must be a mount root now,
    // and it is never created - mkdir below it, one level at a time, fails
    // when the card went in between (the folder disappears on unmount)
    const QString root = QDir::cleanPath(RemovableMedia::volumeOf(clean, RemovableMedia::mountRoots()));
    if (!isMountRoot(root)) {
        return failWith(cardMissingError());
    }
    if (clean == root) {
        return true;
    }
    if (!clean.startsWith(root + QLatin1Char('/'))) {
        return failWith(QStringLiteral("Not below the card: %1").arg(clean));
    }
    const QStringList parts = clean.mid(root.size() + 1).split(QLatin1Char('/'), QString::SkipEmptyParts);
    QString current = root;
    for (int i = 0; i < parts.size(); ++i) {
        const QString &part = parts.at(i);
        if (part == QLatin1String(".") || part == QLatin1String("..")) {
            return failWith(QStringLiteral("Not below the card: %1").arg(clean));
        }
        const QString next = current + QLatin1Char('/') + part;
        if (!QFileInfo(next).isDir() && !QDir(current).mkdir(part)) {
            if (!isMountRoot(root)) {
                return failWith(cardMissingError());
            }
            if (QStorageInfo(root).isReadOnly()) {
                return failWith(cardReadOnlyError());
            }
            return failWith(QStringLiteral("Cannot create the folder %1").arg(next));
        }
        current = next;
    }
    return true;
}

bool DownloadManager::onCardByName(const QString &path)
{
    return !RemovableMedia::idOf(path, RemovableMedia::mountRoots()).isEmpty();
}

void DownloadManager::setMoveState(const QSet<qint64> &podcasts, const QSet<QString> &parts)
{
    m_movingPodcasts = podcasts;
    m_moveParts = parts;
}

QString DownloadManager::withEpisodeNumber(const QString &target, qint64 episodeId)
{
    const QFileInfo info(target);
    const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
    return info.absolutePath() + QLatin1Char('/') + info.completeBaseName()
            + QStringLiteral(" (%1)").arg(episodeId) + suffix;
}

bool DownloadManager::targetInUse(const JobPtr &job) const
{
    for (QHash<qint64, JobPtr>::const_iterator it = m_active.constBegin(); it != m_active.constEnd(); ++it) {
        if (it.value() && it.value() != job && (it.value()->file || it.value()->card || it.value()->finishing)
                && it.value()->target.compare(job->target, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    // (473) Its ".part" is still being closed or removed
    for (QHash<qint64, QString>::const_iterator it = m_ending.constBegin(); it != m_ending.constEnd(); ++it) {
        if (it.value().compare(job->target, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool DownloadManager::prepareCardTarget(const JobPtr &job, qint64 fileSize, QString *error)
{
    // The card first (scan, no I/O), then size limits - nothing is created
    // for a download that cannot start (review 380)
    if (m_cards->pathState(job->target) != RemovableMedia::CardAvailable) {
        *error = cardMissingError();
        return false;
    }
    const RemovableMedia::Card card = snapshotCard(m_cards, m_cards->idForPath(job->target));
    if (card.readOnly) {
        *error = cardReadOnlyError();
        return false;
    }
    job->onCard = true;
    job->cardId = card.id;
    job->cardRoot = QDir::cleanPath(RemovableMedia::volumeOf(job->target, RemovableMedia::mountRoots()));
    const QString fs = card.fileSystem.toLower();
    if (fs == QLatin1String("vfat") || fs == QLatin1String("msdos")) {
        job->fatLimit = fatFileLimit();
        if (fileSize > job->fatLimit) {
            *error = fatLimitError();
            return false;
        }
    }
    if (!fitsAt(job->target, fileSize)) {
        *error = cardNoSpaceError();
        return false;
    }
    if (!makeFolder(QFileInfo(job->target).absolutePath(), error)) {
        return false;
    }
    // (review 380, M1) The same name of another episode (date + title: two
    // started together) or a file that is not ours: decided here, where it
    // starts, not when queued (vfat ignores case)
    const EpisodeRow episode = m_database->episode(job->episodeId);
    if ((QFile::exists(job->target) && episode.downloadPath != job->target) || targetInUse(job)) {
        job->target = withEpisodeNumber(job->target, job->episodeId);
    }
    job->startedAt = QDateTime::currentMSecsSinceEpoch();
    qInfo("Downloads: episode %lld to the memory card %s (%s)", job->episodeId,
          qPrintable(card.id), qPrintable(fs.isEmpty() ? QStringLiteral("?") : fs));
    return true;
}

void DownloadManager::logCardStats(const JobPtr &job) const
{
    if (job->card) {
        job->writes = job->card->writes.load();
        job->slowestWriteMs = job->card->slowestWriteMs.load();
    }
}

void DownloadManager::logCardTiming(const JobPtr &job, const char *result) const
{
    logCardStats(job);
    if (!m_timingLog || !job->onCard || job->startedAt <= 0) {
        return;
    }
    qWarning("TIMING card download %s: %lld KB in %lld ms, %d writes, slowest %lld ms, flush %lld ms, close %lld ms, rename %lld ms",
             result, qint64(job->fileBytes / 1024), qint64(QDateTime::currentMSecsSinceEpoch() - job->startedAt),
             job->writes, job->slowestWriteMs, job->flushMs, job->closeMs, job->renameMs);
}

void DownloadManager::start(const Queued &queued)
{
    JobPtr job(new Job);
    job->episodeId = queued.episodeId;
    m_active.insert(job->episodeId, job);

    const EpisodeRow episode = m_database->episode(queued.episodeId);
    if (!episode.id) {
        fail(job, QStringLiteral("No episode with id %1").arg(queued.episodeId));
        return;
    }
    if (episode.url.isEmpty()) {
        fail(job, QStringLiteral("The episode has no media URL"));
        return;
    }
    job->podcastId = episode.podcastId;
    job->url = QUrl(episode.url);
    job->target = queued.target.isEmpty() ? defaultTarget(queued.episodeId) : queued.target;
    job->keepArchiveName = queued.keepArchiveName;     // (448)
    job->retried = queued.retried;
    // (380, SD step 3) A memory card: the known card, there and writable,
    // folders made safely, FAT32 limit, room on the card - never the phone
    // instead
    if (isCardPath(job->target)) {
        QString error;
        const SlowCall slow("download start: checking the memory card");
        if (!prepareCardTarget(job, qMax<qint64>(0, episode.fileSize), &error)) {
            fail(job, error);
            return;
        }
    } else if (!fitsInStorage(qMax<qint64>(0, episode.fileSize))) {
        // (289) Backstop for queued downloads and the archive: the storage
        // may have filled while they waited
        fail(job, noSpaceError());
        return;
    }
    const Database::FeedState feed = m_database->feedState(episode.podcastId);
    job->authUser = feed.authUser;
    job->authHost = QUrl(feed.url).host();
    // (333) An https media address keeps the login on https (a plain http
    // address of the feed host gets it as before)
    job->authSecure = job->url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0;

    if (!job->onCard) {
        // (review 380) Through makeFolder: a card path without the card class
        // (CLI) is never created on the phone
        QString folderError;
        if (!makeFolder(QFileInfo(job->target).absolutePath(), &folderError)) {
            fail(job, folderError);
            return;
        }
        // (review 380) Two downloads started together with the same name
        if (targetInUse(job)) {
            job->target = withEpisodeNumber(job->target, job->episodeId);
        }
    }
    if (LocalFolders::isProtected(job->target)) {       // (478)
        fail(job, QStringLiteral("The download folder is a folder of the user"));
        return;
    }
    if (job->onCard) {
        // (489) Opened in the writer thread, the request follows (onPartOpened)
        job->opening = true;
        job->card = m_writer->open(job->episodeId, job->target + QLatin1String(PartSuffix), job->cardRoot);
        return;
    }
    job->file = new QFile(job->target + QLatin1String(PartSuffix));
    bool opened = job->file->open(QIODevice::WriteOnly | QIODevice::Append);
    if (!opened && !QFileInfo(job->target).absoluteDir().exists()) {
        // (431) The folder made just before was removed again (the job that
        // removes empty folders ran at that moment): once more
        QString again;
        opened = makeFolder(QFileInfo(job->target).absolutePath(), &again)
                && job->file->open(QIODevice::WriteOnly | QIODevice::Append);
    }
    if (!opened) {
        const QString error = job->file->errorString();
        fail(job, QStringLiteral("Cannot write %1: %2").arg(job->file->fileName(), error));
        return;
    }
    job->resumeFrom = job->file->size();
    job->fileBytes = job->resumeFrom;
    send(job);
}

void DownloadManager::send(const JobPtr &job)
{
    // (478) The hold began while the feed was asked or between redirects
    if (waitsForHold(job->episodeId) && !(m_archiveOnMobile && job->keepArchiveName)) {
        putBack(job);
        return;
    }
    QNetworkRequest request(job->url);
    request.setRawHeader("User-Agent", NetworkAccess::userAgent());
    if (job->resumeFrom > 0) {
        request.setRawHeader("Range", "bytes=" + QByteArray::number(job->resumeFrom) + '-');
    }
    if (!job->authUser.isEmpty() && m_passwords.contains(job->podcastId)
            && job->url.host().compare(job->authHost, Qt::CaseInsensitive) == 0
            // (333, code review) never in clear text after a redirect from https to http
            && !(job->authSecure && job->url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) != 0)) {
        const QByteArray credentials = (job->authUser + QLatin1Char(':')
                                        + m_passwords.value(job->podcastId)).toUtf8();
        request.setRawHeader("Authorization", "Basic " + credentials.toBase64());
    }
    job->status = 0;
    QNetworkReply *reply = m_network->get(request);
    job->reply = reply;
    job->paused = false;
    if (job->onCard) {
        reply->setReadBufferSize(CardReadBuffer);     // (489) a slow card brakes the network
    }

    QTimer *stall = new QTimer(reply);
    job->stall = stall;
    stall->setSingleShot(true);
    stall->setInterval(StallTimeoutMs);
    connect(stall, &QTimer::timeout, reply, &QNetworkReply::abort);
    stall->start();

    connect(reply, &QNetworkReply::readyRead, this, [this, job]() { onReadyRead(job); });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, job, stall](qint64 received, qint64 total) {
        stall->start();
        if (job->status == 200 || job->status == 206) {
            job->total = total > 0 ? job->resumeFrom + total : 0;
            // (389) Every network chunk made the lists refresh: at most 4 a
            // second, the last one always
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (now - job->lastProgressMs >= 250 || (total > 0 && received >= total)) {
                job->lastProgressMs = now;
                emit progress(job->episodeId, job->resumeFrom + received, job->total);
            }
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, job]() { onFinished(job); });
}

void DownloadManager::onReadyRead(const JobPtr &job, bool all)
{
    QNetworkReply *reply = job->reply;
    if (!reply) {
        return;
    }
    if (job->status == 0) {
        job->status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (job->status == 200 && job->resumeFrom > 0) {
            // The server ignored the Range header: start from the beginning
            if (job->card) {
                m_writer->truncate(job->card);
            } else {
                job->file->resize(0);
            }
            job->resumeFrom = 0;
            job->fileBytes = 0;
        } else if (job->status == 206 && job->resumeFrom > 0) {
            emit resumed(job->episodeId, job->resumeFrom);
        }
    }
    // (489) Too much is waiting for the card: left in the reply, taken in onPartWritten
    if (!all && job->card && !job->cancelled && job->card->pending() > CardPendingMax
            && (job->status == 200 || job->status == 206)) {
        job->paused = true;
        return;
    }
    const QByteArray data = reply->readAll();
    // (478) Cancelled: nothing more is written. abort() reports "finished" at
    // once, and a write to the card would wait behind the half download that
    // is being removed there in the worker (14 s of a standing interface).
    // The same for one stopped for the hold: it resumes from what is written
    if (job->cancelled || (job->held && reply->error() != QNetworkReply::NoError)) {
        return;
    }
    if ((job->status == 200 || job->status == 206) && job->card) {
        // (380) FAT32, as below
        if (job->fatLimit > 0 && job->fileBytes + data.size() > job->fatLimit) {
            job->tooBig = true;
            reply->abort();
            return;
        }
        if (!job->writeError && !data.isEmpty()) {
            job->fileBytes += data.size();
            m_writer->write(job->card, data);     // (489)
        }
    } else if ((job->status == 200 || job->status == 206) && job->file) {
        // (380) FAT32: no file above 4 GiB - 1; the feed's size is often 0 or
        // wrong, so checked before each write
        if (job->fatLimit > 0 && job->fileBytes + data.size() > job->fatLimit) {
            job->tooBig = true;
            reply->abort();
            return;
        }
        QElapsedTimer clock;
        clock.start();
        const bool written = job->file->write(data) == data.size();
        if (written) {
            job->fileBytes += data.size();
        }
        if (clock.elapsed() > 300 && !job->slowLogged) {
            // (473) Writing waits for the storage in the interface thread: seen once per download
            job->slowLogged = true;
            qInfo("Downloads: writing %d KB took %lld ms", int(data.size() / 1024), (long long)clock.elapsed());
        }
        if (!written) {
            // (289) Almost nothing free: the storage is full, not the network
            const qint64 free = freeBytes();
            job->noSpace = free >= 0 && free < 5 * 1024 * 1024;
            reply->abort();
        }
    }
    // Bodies of redirects and error pages are discarded
}

void DownloadManager::onFinished(const JobPtr &job)
{
    QNetworkReply *reply = job->reply;
    if (!reply) {
        return;
    }
    if (reply->bytesAvailable() > 0) {
        onReadyRead(job, true);
    }
    job->reply = nullptr;
    reply->deleteLater();
    if (job->cancelled) {
        fail(job, cancelledError());
        return;
    }
    if (job->held && reply->error() == QNetworkReply::OperationCanceledError) {
        putBack(job);
        return;
    }
    job->held = false;      // it was finished before the abort
    if (job->tooBig) {
        // (380) A part that can never be completed on this card: gone
        job->cancelled = true;
        fail(job, fatLimitError());
        return;
    }
    if (job->cardLost || job->cardReadOnly) {
        // (380) The part stays on the card: the next try continues there
        fail(job, job->cardLost ? cardMissingError() : cardReadOnlyError());
        return;
    }
    if (job->noSpace) {
        // (289) The part would only fill the storage further: gone at once
        job->cancelled = true;
        fail(job, job->onCard ? cardNoSpaceError() : noSpaceError());
        return;
    }
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        const QUrl target = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (!target.isValid() || ++job->redirects > MaxRedirects) {
            fail(job, QStringLiteral("Too many or invalid redirects"));
            return;
        }
        job->url = reply->url().resolved(target);
        send(job);
        return;
    }
    if (status == 416 && job->resumeFrom > 0 && !job->restarted) {
        // The stored part does not fit the file on the server any more
        job->restarted = true;
        if (job->card) {
            m_writer->truncate(job->card);
            job->writeError = false;
        } else {
            job->file->resize(0);
        }
        job->resumeFrom = 0;
        job->fileBytes = 0;
        send(job);
        return;
    }
    if (status == 401 || status == 403 || status == 404 || status == 410) {
        if (!job->refreshed && m_updater) {
            // Possibly an expired (signed) link: get the current URL from
            // the feed and try once more
            job->refreshed = true;
            job->waitingForFeed = true;
            m_updater->updatePodcast(job->podcastId);
            return;
        }
        fail(job, status == 401 ? QStringLiteral("Login required or wrong (HTTP 401)")
                                : QStringLiteral("Not available (HTTP %1)").arg(status));
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        // (478) "Only on Wi-Fi": the connection may just have changed, and setHold() comes a moment
        // later. Once more after some seconds; without Wi-Fi it waits then
        if (m_wifiOnly && !job->retried && !m_mobileAllowed.contains(job->episodeId)
                && reply->error() < QNetworkReply::ProxyConnectionRefusedError
                && reply->error() != QNetworkReply::OperationCanceledError) {
            job->retried = true;
            putBack(job, QDateTime::currentMSecsSinceEpoch() + 4000);
            QTimer::singleShot(4100, this, &DownloadManager::pump);
            return;
        }
        fail(job, reply->error() == QNetworkReply::OperationCanceledError
             ? QStringLiteral("Timeout or write error - can be resumed")
             : reply->errorString());
        return;
    }
    if (status != 200 && status != 206) {
        fail(job, QStringLiteral("Unexpected answer (HTTP %1)").arg(status));
        return;
    }
    succeed(job);
}

void DownloadManager::onFeedUpdated(qint64 podcastId)
{
    const QList<JobPtr> jobs = m_active.values();
    for (int i = 0; i < jobs.size(); ++i) {
        const JobPtr &job = jobs.at(i);
        if (!job->waitingForFeed || job->podcastId != podcastId) {
            continue;
        }
        job->waitingForFeed = false;
        const EpisodeRow episode = m_database->episode(job->episodeId);
        if (!episode.id || episode.url.isEmpty()) {
            fail(job, QStringLiteral("The episode is no longer in the feed"));
            continue;
        }
        job->url = QUrl(episode.url);
        job->authSecure = job->url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0;
        job->redirects = 0;
        send(job);
    }
}

void DownloadManager::succeed(const JobPtr &job)
{
    if (job->card) {
        // (389) A worker closes the file and puts it in place; the job stays active meanwhile
        // (no second download of it, no cancel). (489) First all has to be written: onPartFinished
        job->finishing = true;
        job->startedFlushAt = QDateTime::currentMSecsSinceEpoch();
        m_writer->finish(job->card);
        return;
    }
    const QString part = job->file->fileName();
    // (review 380) The last bytes may still be in QFile's buffer: a full
    // storage must not leave a cut file marked as complete
    if (!job->file->flush()) {
        const qint64 free = freeBytes();
        const bool full = free >= 0 && free < 5 * 1024 * 1024;
        job->cancelled = full;
        fail(job, full ? noSpaceError() : QStringLiteral("Cannot write %1").arg(part));
        return;
    }
    closeFile(job);
    // (380) An old file of the same name is kept as ".old" until the new one
    // is in place (a failed rename on a card would have lost both); an
    // ".old" left by an earlier attempt goes first
    const QString old = job->target + QStringLiteral(".old");
    const bool replacing = QFile::exists(job->target);
    if (replacing) {
        LocalFolders::removeFile(old);
        if (!LocalFolders::renameFile(job->target, old)) {
            fail(job, QStringLiteral("Cannot replace %1").arg(job->target));
            return;
        }
    }
    if (!LocalFolders::renameFile(part, job->target)) {
        if (replacing) {
            LocalFolders::renameFile(old, job->target);
        }
        fail(job, QStringLiteral("Cannot rename %1").arg(part));
        return;
    }
    if (replacing) {
        LocalFolders::removeFile(old);
    }
    // (448) A new download is a plain download: a name left in archive_file by
    // an earlier copy must not make it "kept" (the Downloads page, the counters)
    if (!job->keepArchiveName) {
        m_database->setArchiveFile(job->episodeId, QString());
    }
    m_database->setDownloaded(job->episodeId, job->target);
    // Out of the active list before the signal (55): the episode page asks
    // isDownloading() while handling it and stayed at "100 %" otherwise
    const JobPtr keep = job;
    done(keep);
    emit downloaded(keep->episodeId, keep->target);
}

void DownloadManager::onCardFinished(qint64 episodeId, int result, const QString &target, qint64 closeMs,
                                     qint64 renameMs)
{
    const JobPtr job = m_active.value(episodeId);
    if (!job || !job->finishing) {
        return;
    }
    job->finishing = false;
    job->closeMs = closeMs;
    job->renameMs = renameMs;
    if (result != 0) {
        fail(job, !isMountRoot(job->cardRoot) ? cardMissingError()
             : (result == 1 ? QStringLiteral("Cannot replace %1").arg(target)
                : (result == 3 ? QStringLiteral("The card did not accept the end of %1").arg(target)
                               : QStringLiteral("Cannot rename the part of %1").arg(target))));
        return;
    }
    job->target = target;
    // (389, review) Cancelled or unsubscribed while the file was being put in
    // place: the finished file goes (one unlink, the file is ours)
    if (job->cancelRequested || !m_database->episode(job->episodeId).id) {
        endCardPart(job, target, true);     // (473) in a worker
        job->cancelled = true;
        fail(job, cancelledError());
        return;
    }
    m_cardSizes.insert(job->episodeId, job->fileBytes);     // (389) no stat of the card to show the size
    logCardTiming(job, "done");
    if (!job->keepArchiveName) {
        m_database->setArchiveFile(job->episodeId, QString());    // (448) see above
    }
    m_database->setDownloaded(job->episodeId, job->target);
    const JobPtr keep = job;
    done(keep);
    emit downloaded(keep->episodeId, keep->target);
}

void DownloadManager::fail(const JobPtr &job, const QString &error)
{
    // The .part file stays: a later download continues from there - unless
    // the download was cancelled
    QString part;
    if (job->cancelled && job->file) {
        part = job->file->fileName();
    }
    // (386) A cancel is no failure (the line read "failed" for "Cancel all")
    logCardTiming(job, error == cancelledError() ? "cancelled" : "failed");
    if (job->card) {
        // (473) Not here: both wait for the card
        endCardPart(job, job->card->path, job->cancelled);
    } else {
        closeFile(job);
        if (!part.isEmpty()) {
            LocalFolders::removeFile(part);
        }
    }
    const JobPtr keep = job;
    done(keep);
    emit failed(keep->episodeId, error);
}

// The ".part" of the job (closed, with "remove" removed) or, when the job has none any more,
// the file at "path" (removed): in the writer thread. pump() waits for it
void DownloadManager::endCardPart(const JobPtr &job, const QString &path, bool remove)
{
    m_ending.insertMulti(job->episodeId, job->target);
    if (job->card && job->card->path == path) {
        const CardWriter::FilePtr file = job->card;
        job->card.clear();
        m_writer->close(file, remove);
    } else {
        m_writer->remove(job->episodeId, path);
    }
}

void DownloadManager::endPart(qint64 episodeId, const QString &target, const QString &path)
{
    m_ending.insertMulti(episodeId, target);
    m_writer->remove(episodeId, path);
}

DownloadManager::JobPtr DownloadManager::cardJob(qint64 token, qint64 episodeId) const
{
    const JobPtr job = m_active.value(episodeId);
    return job && job->card && job->card->token == token ? job : JobPtr();
}

void DownloadManager::onPartOpened(qint64 token, qint64 episodeId, bool ok, qint64 size, int error, int problems)
{
    const JobPtr job = cardJob(token, episodeId);
    if (!job || !job->opening) {
        return;     // cancelled meanwhile: it is closed already
    }
    job->opening = false;
    if (!ok) {
        // (380) Opening the part is the write test of the card (a vfat card turns
        // read-only after errors: errors=remount-ro)
        fail(job, (problems & CardWriter::CardLost) ? cardMissingError()
                  : (problems & CardWriter::ReadOnly) ? cardReadOnlyError()
                  : QStringLiteral("Cannot write %1: %2").arg(job->card->path, QString::fromLocal8Bit(::strerror(error))));
        return;
    }
    job->resumeFrom = size;
    job->fileBytes = size;
    send(job);
}

void DownloadManager::onPartWritten(qint64 token, qint64 episodeId)
{
    const JobPtr job = cardJob(token, episodeId);
    if (!job) {
        return;
    }
    if (job->stall && job->reply) {
        job->stall->start();    // the card takes data: not stalled
    }
    if (job->paused && job->reply && job->card->pending() <= CardPendingResume) {
        job->paused = false;
        onReadyRead(job);
    }
}

void DownloadManager::onPartWriteFailed(qint64 token, qint64 episodeId, int problems)
{
    const JobPtr job = cardJob(token, episodeId);
    if (!job) {
        return;
    }
    // (380) The card was pulled or turned read-only - not "full" unless it really is
    job->writeError = true;
    job->cardLost = problems & CardWriter::CardLost;
    job->cardReadOnly = problems & CardWriter::ReadOnly;
    job->noSpace = !job->cardLost && !job->cardReadOnly && (problems & CardWriter::NoSpace);
    if (job->reply) {
        job->reply->abort();        // onFinished() sees why
    }
}

void DownloadManager::onPartFinished(qint64 token, qint64 episodeId, bool ok, int fd, int problems)
{
    const JobPtr job = cardJob(token, episodeId);
    if (!job || !job->finishing) {
        if (fd >= 0) {
            m_writer->closeDescriptor(fd);      // (489, review) the last holder: not in this thread
        }
        return;
    }
    job->flushMs = QDateTime::currentMSecsSinceEpoch() - job->startedFlushAt;
    if (job->cancelRequested || !ok) {
        job->finishing = false;
        if (fd >= 0) {
            m_writer->closeDescriptor(fd);      // before fail() removes the part
        }
        if (job->cancelRequested) {
            job->cancelled = true;
            fail(job, cancelledError());
            return;
        }
        // (review 380) A full or pulled card must not leave a cut file marked as complete
        const bool lost = job->cardLost || (problems & CardWriter::CardLost);
        const bool readOnly = !lost && (job->cardReadOnly || (problems & CardWriter::ReadOnly));
        const bool full = !lost && !readOnly && (job->noSpace || (problems & CardWriter::NoSpace));
        if (full) {
            job->cancelled = true;      // the part would only fill the card
        }
        fail(job, lost ? cardMissingError() : readOnly ? cardReadOnlyError() : full ? cardNoSpaceError()
                  : QStringLiteral("Cannot write %1").arg(job->card->path));
        return;
    }
    const QString part = job->card->path;
    logCardStats(job);
    job->card.clear();
    if (!m_finishPool) {
        m_finishPool = new QThreadPool;
        m_finishPool->setMaxThreadCount(2);
    }
    m_finishPool->start(new CardFinishJob(m_verifyShared, job->episodeId, fd, part, job->target,
                                          m_database->episode(job->episodeId).downloadPath));
}

void DownloadManager::onCardPartEnded(qint64 episodeId)
{
    m_ending.take(episodeId);     // one of them
    if (m_ending.isEmpty() && !m_removeAfterEnd.isEmpty()) {
        const QList<CardEntry> entries = m_removeAfterEnd;
        m_removeAfterEnd.clear();
        removeCardFilesInBackground(entries);
    }
    pump();
}

// (473) Old ".part" files on the cards that are there. Until now only in folders with a finished
// download: a podcast whose only download was cancelled kept its half file
void DownloadManager::lookForCardParts()
{
    if (!m_partsDue || m_partsRunning || !m_cards || !m_podcastsOfCardFolders) {
        return;
    }
    m_partsDue = false;
    const QHash<QString, QList<qint64> > folders = m_podcastsOfCardFolders();
    CardPartsJob *job = new CardPartsJob(m_verifyShared, m_cardGeneration);
    for (QHash<QString, QList<qint64> >::const_iterator it = folders.constBegin(); it != folders.constEnd(); ++it) {
        job->m_folders.insert(nameKey(it.key()));
    }
    const QHash<QString, QString> known = m_cards->knownUuids();
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &card = cards.at(i);
        if (card.mounted && card.ready && !card.readOnly && !card.uuid.isEmpty() && known.value(card.id) == card.uuid) {
            job->m_cardIds.append(card.id);
            job->m_uuids.append(card.uuid);
        }
    }
    if (job->m_cardIds.isEmpty() || job->m_folders.isEmpty()) {
        delete job;
        return;
    }
    m_partsRunning = true;
    startOnVerifyPool(job);
}

QStringList DownloadManager::oldCardParts(const QString &mount, const QStringList &podcastFolders)
{
    QSet<QString> keys;
    for (int i = 0; i < podcastFolders.size(); ++i) {
        keys.insert(nameKey(podcastFolders.at(i)));
    }
    return CardPartsJob::list(mount, keys);
}

void DownloadManager::startOnVerifyPool(QRunnable *job)
{
    if (!m_verifyPool) {
        m_verifyPool = new QThreadPool;
        m_verifyPool->setMaxThreadCount(1);
    }
    m_verifyPool->start(job);
}

void DownloadManager::onCardPartsFound(int generation, const QStringList &paths)
{
    m_partsRunning = false;
    if (generation != m_cardGeneration) {
        m_partsDue = true;      // with the look that follows a change of the cards
        return;
    }
    if (paths.isEmpty() || !m_podcastsOfCardFolders) {
        return;
    }
    const QStringList leftovers = ownCardParts(paths);
    if (leftovers.isEmpty()) {
        return;
    }
    CardPartsJob *job = new CardPartsJob(m_verifyShared, m_cardGeneration);
    job->m_removing = true;
    const QHash<QString, QString> known = m_cards->knownUuids();
    for (int i = 0; i < leftovers.size(); ++i) {
        const QString cardId = m_cards->idForPath(leftovers.at(i));
        if (!job->m_paths.contains(cardId)) {
            job->m_cardIds.append(cardId);
            job->m_uuids.append(known.value(cardId));
        }
        job->m_paths[cardId].append(leftovers.at(i));
    }
    m_partsRunning = true;
    m_partsRemoving = true;     // no download to a card starts until this is done (pump)
    startOnVerifyPool(job);
}

// Those named like an episode of the podcast whose folder it is, and in use by nobody
QStringList DownloadManager::ownCardParts(const QStringList &paths) const
{
    QStringList list;
    QHash<QString, QList<qint64> > folders;
    const QHash<QString, QList<qint64> > given = m_podcastsOfCardFolders();
    for (QHash<QString, QList<qint64> >::const_iterator it = given.constBegin(); it != given.constEnd(); ++it) {
        folders[nameKey(it.key())] += it.value();
    }
    // Running, waiting and ending downloads and a move own their ".part"
    QSet<QString> inUse;
    const auto use = [&inUse](const QString &target) { inUse.insert(nameKey(QDir::cleanPath(target))); };
    for (QHash<qint64, JobPtr>::const_iterator it = m_active.constBegin(); it != m_active.constEnd(); ++it) {
        use(it.value()->target + QLatin1String(PartSuffix));
    }
    for (int i = 0; i < m_queue.size(); ++i) {
        use(m_queue.at(i).target + QLatin1String(PartSuffix));
    }
    for (QHash<qint64, QString>::const_iterator it = m_ending.constBegin(); it != m_ending.constEnd(); ++it) {
        use(it.value() + QLatin1String(PartSuffix));
    }
    for (QSet<QString>::const_iterator it = m_moveParts.constBegin(); it != m_moveParts.constEnd(); ++it) {
        use(*it);
    }
    QHash<QString, QSet<QString> > namesOf;     // by folder: the names Sailcast gives there
    const QHash<QString, QString> known = m_cards->knownUuids();
    for (int i = 0; i < paths.size(); ++i) {
        const QFileInfo info(paths.at(i));
        const QString folder = nameKey(info.dir().dirName());
        if (!namesOf.contains(folder)) {
            QSet<QString> names;
            const QList<qint64> podcasts = folders.value(folder);
            for (int p = 0; p < podcasts.size(); ++p) {
                const QList<EpisodeRow> episodes = m_database->episodes(podcasts.at(p));
                for (int e = 0; e < episodes.size(); ++e) {
                    const EpisodeRow &row = episodes.at(e);
                    QStringList plain(FileNames::fitBytes(FileNames::forEpisode(row), 220));
                    if (!row.archiveFile.isEmpty()) {
                        plain.append(QFileInfo(row.archiveFile).fileName());
                    }
                    if (!row.downloadPath.isEmpty()) {
                        plain.append(QFileInfo(row.downloadPath).fileName());
                    }
                    for (int n = 0; n < plain.size(); ++n) {
                        names.insert(nameKey(plain.at(n) + QLatin1String(PartSuffix)));
                        names.insert(nameKey(QFileInfo(withEpisodeNumber(QLatin1Char('/') + plain.at(n), row.id)).fileName()
                                             + QLatin1String(PartSuffix)));
                    }
                }
            }
            namesOf.insert(folder, names);
        }
        const QString cardId = m_cards->idForPath(paths.at(i));
        if (!namesOf.value(folder).contains(nameKey(info.fileName())) || inUse.contains(nameKey(QDir::cleanPath(paths.at(i))))
                || known.value(cardId).isEmpty()) {
            continue;
        }
        list.append(paths.at(i));
    }
    return list;
}

void DownloadManager::onCardPartsRemoved()
{
    m_partsRunning = false;
    m_partsRemoving = false;
    pump();
}

void DownloadManager::closeFile(const JobPtr &job)
{
    if (job->card) {
        m_writer->close(job->card, false);
        job->card.clear();
    }
    if (job->file) {
        job->file->close();
        delete job->file;
        job->file = nullptr;
    }
}

void DownloadManager::setHold(bool hold)
{
    if (m_hold == hold) {
        return;
    }
    m_hold = hold;
    if (!hold) {
        QMetaObject::invokeMethod(this, "pump", Qt::QueuedConnection);
        return;
    }
    // A copy: abort() reports "finished" at once, which changes m_active
    const QList<JobPtr> jobs = m_active.values();
    for (const JobPtr &job : jobs) {
        if (job->finishing || job->cancelled || !waitsForHold(job->episodeId)
                || (m_archiveOnMobile && job->keepArchiveName)) {
            continue;
        }
        job->held = true;
        if (job->reply) {
            job->reply->abort();
        } else if (job->opening) {
            putBack(job);
        } else if (job->waitingForFeed) {
            job->waitingForFeed = false;
            putBack(job);
        }
    }
}

// (478) Back into the queue, first in line; the ".part" stays and is resumed
void DownloadManager::putBack(const JobPtr &job, qint64 notBefore)
{
    Queued queued;
    queued.episodeId = job->episodeId;
    queued.target = job->target;
    queued.keepArchiveName = job->keepArchiveName;
    queued.started = true;
    queued.retried = job->retried;
    queued.notBefore = notBefore;
    if (job->card) {
        endCardPart(job, job->card->path, false);
    } else {
        closeFile(job);
    }
    m_active.remove(job->episodeId);
    m_queue.prepend(queued);
    QMetaObject::invokeMethod(this, "pump", Qt::QueuedConnection);
}

void DownloadManager::done(const JobPtr &job)
{
    m_mobileAllowed.remove(job->episodeId);
    m_active.remove(job->episodeId);
    QMetaObject::invokeMethod(this, "pump", Qt::QueuedConnection);
}

int DownloadManager::removeStaleParts(const QString &archiveRoot, int days, bool musicNames)
{
    QSet<QString> running;
    for (QHash<qint64, JobPtr>::const_iterator it = m_active.constBegin(); it != m_active.constEnd(); ++it) {
        if (it.value()) {
            running.insert(QFileInfo(it.value()->target + QLatin1String(PartSuffix)).absoluteFilePath());
        }
    }
    const QDateTime limit = QDateTime::currentDateTime().addDays(-days);
    const QStringList pattern = QStringList() << (QStringLiteral("*") + QLatin1String(PartSuffix));
    int removed = 0;
    const auto removeIfStale = [&](const QFileInfo &info) {
        if (!running.contains(info.absoluteFilePath()) && info.lastModified() < limit
                && LocalFolders::removeFile(info.absoluteFilePath())) {
            ++removed;
        }
    };

    // The app's own download folder: only Sailcast writes there (Sailjail)
    if (!m_directory.isEmpty() && QDir(m_directory).exists()) {
        QDirIterator it(m_directory, pattern, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            removeIfStale(QFileInfo(it.next()));
        }
    }

    // Music is shared with other apps (their own podcast folders, maybe
    // even the same names): only the half downloads of Sailcast's own
    // files - in the folders of its podcasts, named as its episodes there
    // (380) Not on a memory card in the GUI thread (a later step does it in
    // a worker)
    if (!archiveRoot.isEmpty() && !isCardPath(archiveRoot) && QDir(archiveRoot).exists()) {
        const QList<PodcastRow> podcasts = m_database->podcasts();
        for (int p = 0; p < podcasts.size(); ++p) {
            // (416) The folder of "Music folder" downloads has a name of its
            // own when the archive folder is another one: both are looked at
            QStringList names;
            if (!podcasts.at(p).archiveFolder.isEmpty()) {
                names.append(podcasts.at(p).archiveFolder);
            }
            const QString musicName = musicNames
                    ? m_database->setting(QStringLiteral("podcast.%1.musicFolder").arg(podcasts.at(p).id)) : QString();
            if (!musicName.isEmpty() && !names.contains(musicName)) {
                names.append(musicName);
            }
            QFileInfoList parts;
            for (int n = 0; n < names.size(); ++n) {
                const QDir folder(QDir(archiveRoot).absoluteFilePath(names.at(n)));
                if (folder.exists()) {
                    parts += folder.entryInfoList(pattern, QDir::Files);
                }
            }
            if (parts.isEmpty()) {
                continue;
            }
            QSet<QString> own;
            const QList<EpisodeRow> episodes = m_database->episodes(podcasts.at(p).id);
            for (int e = 0; e < episodes.size(); ++e) {
                const EpisodeRow &row = episodes.at(e);
                own.insert((row.archiveFile.isEmpty() ? FileNames::forEpisode(row) : row.archiveFile)
                           + QLatin1String(PartSuffix));
            }
            for (int i = 0; i < parts.size(); ++i) {
                if (own.contains(parts.at(i).fileName())) {
                    removeIfStale(parts.at(i));
                }
            }
        }
    }
    return removed;
}

bool DownloadManager::storageMissing(const QString &path) const
{
    if (m_cards) {
        const RemovableMedia::PathState state = m_cards->pathState(path);
        if (state != RemovableMedia::NotOnCard) {
            return state != RemovableMedia::CardAvailable;
        }
    }
    return storageMissingByPath(path);
}

bool DownloadManager::isCardPath(const QString &path) const
{
    return m_cards && !m_cards->idForPath(path).isEmpty();
}

bool DownloadManager::storageMissingByPath(const QString &path)
{
    // Removable volumes: /run/media/<user>/<volume> (4 parts), /media/sdcard/<volume>
    // (3), /media/<volume> and /mnt/<volume> (2) - gone with the card. A
    // home folder that is not there (the user name changed) counts, too: all
    // paths would be wrong at once, nothing is deleted then.
    const QString clean = QDir::cleanPath(path);
    const QStringList parts = clean.split(QLatin1Char('/'), QString::SkipEmptyParts);
    int depth = 0;
    bool removable = true;
    if (parts.size() > 3 && parts.at(0) == QLatin1String("run") && parts.at(1) == QLatin1String("media")) {
        depth = 4;
    } else if (parts.size() > 2 && parts.at(0) == QLatin1String("media") && parts.at(1) == QLatin1String("sdcard")) {
        depth = 3;
    } else if (parts.size() > 1 && (parts.at(0) == QLatin1String("media") || parts.at(0) == QLatin1String("mnt"))) {
        depth = 2;
    } else if (parts.size() > 2 && parts.at(0) == QLatin1String("home")) {
        depth = 2;
        removable = false;
    }
    if (depth == 0) {
        return false;
    }
    QString volume;
    for (int i = 0; i < depth; ++i) {
        volume += QLatin1Char('/') + parts.at(i);
    }
    if (!QFileInfo::exists(volume)) {
        return true;
    }
    if (!removable) {
        return false;
    }
    // A mount point can stay as an empty folder: it must be the root of a
    // mounted file system (anything else = not mounted, the safe answer)
    const QStorageInfo info(volume);
    return !(info.isValid() && info.isReady() && QDir::cleanPath(info.rootPath()) == QDir::cleanPath(volume));
}

int DownloadManager::reconcile(qint64 podcastId, bool force)
{
    const qint64 key = podcastId > 0 ? podcastId : 0;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (!force && m_lastReconcile.contains(key) && qAbs(nowMs - m_lastReconcile.value(key)) < 5000) {
        return 0;
    }
    m_lastReconcile.insert(key, nowMs);
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId > 0 ? podcastId : -1, -1, Database::Downloaded);
    QHash<qint64, int> perPodcast;
    QHash<qint64, int> totalPer;     // (392) non-card downloads per podcast
    QList<qint64> cleared;
    bool cardEntries = false;
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        // (398, 14c d) Not while its downloads are being moved
        if (m_active.contains(e.id) || m_movingPodcasts.contains(e.podcastId)) {
            continue;
        }
        if (!isCardPath(e.downloadPath)) {
            totalPer[e.podcastId] += 1;
        }
        // (377) A card is not asked here (GUI thread, a card can hang): a
        // worker looks at those, see verifyCardEntries
        if (isCardPath(e.downloadPath)) {
            cardEntries = true;
            continue;
        }
        if (QFileInfo::exists(e.downloadPath) || storageMissing(e.downloadPath)) {
            continue;
        }
        if (m_database->clearDownload(e.id)) {
            cleared.append(e.id);
            perPodcast[e.podcastId] += 1;
        }
    }
    if (cardEntries) {
        verifyCardEntries(force);
    }
    for (QHash<qint64, int>::const_iterator it = perPodcast.constBegin(); it != perPodcast.constEnd(); ++it) {
        qInfo("Downloads: %d files of \"%s\" are not in their folder any more - entries removed",
              it.value(), qPrintable(m_database->podcast(it.key()).title));
        // (392) More than a few (and more than half): the user is told, with
        // the way to "Rescan folder" - a handful moved by hand stays in the log
        if (it.value() > cardSilentLimit() || it.value() * 2 > totalPer.value(it.key())) {
            m_vanished[it.key()] += it.value();
            emit vanishedChanged();
        }
    }
    if (!cleared.isEmpty()) {
        emit entriesCleared(cleared);
    }
    return cleared.size();
}

void DownloadManager::setRemovableMedia(RemovableMedia *cards)
{
    m_cards = cards;
    if (m_cards) {
        // (388) Any change of the card list: results of a worker that started
        // before are not valid any more (the next scan comes with the change)
        connect(m_cards, &RemovableMedia::changed, this, [this]() {
            ++m_cardGeneration;
            // (389) A scan whose result was dropped must not wait for the next
            // event: a look 3 s after every change (changes in a row make one)
            if (!m_cardScanTimer) {
                m_cardScanTimer = new QTimer(this);
                m_cardScanTimer->setSingleShot(true);
                m_cardScanTimer->setInterval(5200);   // not before the 5 s the rate limit asks for
                connect(m_cardScanTimer, &QTimer::timeout, this, [this]() { verifyCardEntries(true); });
            }
            m_cardScanTimer->start();
        });
        // (388) A card came (or was there at the start): old ".part" leftovers
        // are looked for once, in the next scan
        connect(m_cards, &RemovableMedia::firstScanFinished, this, [this]() { m_partsDue = true; });
        connect(m_cards, &RemovableMedia::cardAppeared, this, [this](const QString &) { m_partsDue = true; });
    }
}

QList<CardEntry> DownloadManager::cardEntriesOf(const QList<qint64> &episodeIds, const QStringList *expectedPaths) const
{
    // Entries on a card that is there (only those; a worker never gets another)
    QList<CardEntry> list;
    const QHash<QString, QString> known = m_cards->knownUuids();
    for (int i = 0; i < episodeIds.size(); ++i) {
        const EpisodeRow e = m_database->episode(episodeIds.at(i));
        if (!e.id || !e.downloaded || m_active.contains(e.id)) {
            continue;
        }
        if (expectedPaths && (i >= expectedPaths->size() || e.downloadPath != expectedPaths->at(i))) {
            continue;
        }
        if (m_cards->pathState(e.downloadPath) != RemovableMedia::CardAvailable) {
            continue;
        }
        CardEntry entry;
        entry.id = e.id;
        entry.podcastId = e.podcastId;
        entry.path = e.downloadPath;
        entry.cardId = m_cards->idForPath(e.downloadPath);
        entry.uuid = known.value(entry.cardId);
        list.append(entry);
    }
    return list;
}

bool DownloadManager::verifyCardsNow()
{
    m_lastVerify = 0;
    verifyCardEntries(true);
    return m_verifying;
}

void DownloadManager::databaseReplaced()
{
    ++m_cardGeneration;
    m_lastReconcile.clear();
    m_cardSizes.clear();
    if (!m_cardNotices.isEmpty()) {
        m_cardNotices.clear();
        emit cardNoticesChanged();
    }
    if (!m_vanished.isEmpty()) {
        m_vanished.clear();
        emit vanishedChanged();
    }
}

void DownloadManager::verifyCardEntries(bool force)
{
    // Before the first scan every card is unknown, nothing is judged
    if (!m_cards || !m_cards->firstScanDone() || !m_verifyShared) {
        return;
    }
    if (m_verifying) {
        m_verifyAgain = true;
        return;
    }
    // (review) Not more than once in 5 s (a mount event, the user), otherwise
    // once a minute (callers: playing, reconcile)
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastVerify < (force ? 5000 : 60000)) {
        return;
    }
    m_lastVerify = now;
    QList<CardEntry> list;
    const QHash<QString, QString> known = m_cards->knownUuids();
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (m_active.contains(e.id) || m_movingPodcasts.contains(e.podcastId)
                || m_cards->pathState(e.downloadPath) != RemovableMedia::CardAvailable) {
            continue;
        }
        CardEntry entry;
        entry.id = e.id;
        entry.podcastId = e.podcastId;
        entry.path = e.downloadPath;
        entry.cardId = m_cards->idForPath(e.downloadPath);
        entry.uuid = known.value(entry.cardId);
        list.append(entry);
    }
    if (!list.isEmpty()) {
        m_verifying = true;
        startOnVerifyPool(new CardVerifyJob(m_verifyShared, list, m_cardGeneration));
    }
    lookForCardParts();     // (473) after it, also without any download on the card
}

void DownloadManager::onCardsVerified(int generation, const QList<qint64> &missingIds, const QStringList &missingPaths,
                                      const QList<qint64> &foundIds, const QList<qint64> &foundSizes,
                                      const QList<qint64> &gonePodcasts, const QList<qint64> &scannedPodcasts)
{
    m_verifying = false;
    bool noticesChanged = false;
    int newNotices = 0;                 // (389) for the banner
    QString newTitle;
    int newMissing = 0;
    bool newFolderGone = false;
    QList<qint64> cleared;
    QHash<qint64, int> perPodcast;
    if (generation != m_cardGeneration) {
        // (388) The card list changed while the worker looked: the next scan decides
        qInfo("Downloads: card scan result dropped (the card list changed meanwhile)");
        // The look is made again (not before the 5 s the rate limit asks for)
        QTimer::singleShot(5200, this, [this]() { verifyCardEntries(true); });
    } else {
        bool sizesChanged = false;
        for (int i = 0; i < foundIds.size() && i < foundSizes.size(); ++i) {
            if (m_cardSizes.value(foundIds.at(i), -1) != foundSizes.at(i)) {
                sizesChanged = true;
            }
            m_cardSizes.insert(foundIds.at(i), foundSizes.at(i));
        }
        if (sizesChanged) {
            emit cardSizesChanged();    // (389) the lists show the feed's figure until then
        }
        // What is missing, per podcast; an entry that changed while the worker
        // looked (loaded again, moved) is not the one it saw
        QHash<qint64, QList<qint64> > idsOf;
        QHash<qint64, QStringList> pathsOf;
        for (int i = 0; i < missingIds.size() && i < missingPaths.size(); ++i) {
            if (m_active.contains(missingIds.at(i))) {
                continue;
            }
            const EpisodeRow e = m_database->episode(missingIds.at(i));
            // (401b) A move renames card files: missing for a moment is not missing
            if (!e.id || !e.downloaded || e.downloadPath != missingPaths.at(i) || m_movingPodcasts.contains(e.podcastId)) {
                continue;
            }
            idsOf[e.podcastId].append(e.id);
            pathsOf[e.podcastId].append(e.downloadPath);
        }
        const QSet<qint64> gone = QSet<qint64>::fromList(gonePodcasts);
        const QSet<qint64> scanned = QSet<qint64>::fromList(scannedPodcasts);
        for (QSet<qint64>::const_iterator it = scanned.constBegin(); it != scanned.constEnd(); ++it) {
            const qint64 podcastId = *it;
            const QList<qint64> ids = idsOf.value(podcastId);
            if (ids.isEmpty()) {
                if (m_cardNotices.remove(podcastId) > 0) {
                    noticesChanged = true;
                    qInfo("Downloads: the missing files of podcast %lld are there again", (long long)podcastId);
                }
                continue;
            }
            // How many downloads of the podcast are on a card now
            int total = 0;
            const QList<EpisodeRow> own = m_database->episodes(podcastId, -1, Database::Downloaded);
            for (int i = 0; i < own.size(); ++i) {
                // (388, review) Only those on a card that is there (not on another, absent one)
                if (m_cards && m_cards->pathState(own.at(i).downloadPath) == RemovableMedia::CardAvailable) {
                    ++total;
                }
            }
            const bool folderGone = gone.contains(podcastId);
            const QString title = m_database->podcast(podcastId).title;
            const bool silent = !folderGone && ids.size() <= cardSilentLimit() && ids.size() * 2 <= total;
            // (389) What the check saw, for the log (a notice that did not show)
            qInfo("Downloads: card check of \"%s\": %d missing of %d%s -> %s", qPrintable(title), int(ids.size()), total,
                  folderGone ? ", folder gone" : "", silent ? "entries removed" : "notice");
            if (silent) {
                // A few files taken away outside the app: the entries go
                for (int i = 0; i < ids.size(); ++i) {
                    if (m_database->clearDownload(ids.at(i))) {
                        cleared.append(ids.at(i));
                        perPodcast[podcastId] += 1;
                    }
                }
                if (m_cardNotices.remove(podcastId) > 0) {
                    noticesChanged = true;
                }
                continue;
            }
            CardNotice notice;
            notice.ids = ids;
            notice.paths = pathsOf.value(podcastId);
            notice.total = total;
            notice.folderGone = folderGone;
            const CardNotice old = m_cardNotices.value(podcastId);
            if (!m_cardNotices.contains(podcastId) || old.ids != notice.ids || old.folderGone != notice.folderGone
                    || old.total != notice.total) {
                qInfo("Downloads: %d of %d files of \"%s\" are not on their card%s - entries kept, the user is asked",
                      int(ids.size()), total, qPrintable(title), folderGone ? " (the folder is gone)" : "");
                noticesChanged = true;
                // Banner: a new notice or more files missing (not after a rescan
                // that found some of them)
                if (!m_cardNotices.contains(podcastId) || notice.ids.size() > old.ids.size()
                        || (notice.folderGone && !old.folderGone)) {
                    if (newNotices == 0) {
                        newTitle = title;
                        newMissing = int(ids.size());
                        newFolderGone = folderGone;
                    }
                    ++newNotices;
                }
            }
            m_cardNotices.insert(podcastId, notice);
        }
    }
    for (QHash<qint64, int>::const_iterator it = perPodcast.constBegin(); it != perPodcast.constEnd(); ++it) {
        qInfo("Downloads: %d files of \"%s\" are not on their card any more - entries removed",
              it.value(), qPrintable(m_database->podcast(it.key()).title));
    }
    if (!cleared.isEmpty()) {
        emit entriesCleared(cleared);
    }
    if (noticesChanged) {
        emit cardNoticesChanged();
    }
    if (newNotices > 0) {
        emit cardNoticeAppeared(newNotices, newTitle, newMissing, newFolderGone);
    }
    if (generation == m_cardGeneration) {
        emit cardsVerified();
    }
    if (m_verifyAgain) {
        m_verifyAgain = false;
        verifyCardEntries(true);
    }
}

QVariantList DownloadManager::cardNotices() const
{
    QVariantList list;
    for (QHash<qint64, CardNotice>::const_iterator it = m_cardNotices.constBegin(); it != m_cardNotices.constEnd(); ++it) {
        // (388, review) Only what is still true: the podcast is there and the
        // entries are still the ones the notice is about (unsubscribed, deleted
        // one by one, loaded again meanwhile)
        const PodcastRow podcast = m_database->podcast(it.key());
        if (!podcast.id) {
            continue;
        }
        int live = 0;
        for (int i = 0; i < it.value().ids.size() && i < it.value().paths.size(); ++i) {
            const EpisodeRow e = m_database->episode(it.value().ids.at(i));
            if (e.id && e.downloaded && e.downloadPath == it.value().paths.at(i)) {
                ++live;
            }
        }
        if (live == 0) {
            continue;
        }
        QVariantMap map;
        map.insert(QStringLiteral("podcastId"), int(it.key()));
        map.insert(QStringLiteral("title"), podcast.title);
        map.insert(QStringLiteral("missing"), live);
        map.insert(QStringLiteral("total"), it.value().total);
        map.insert(QStringLiteral("folderMissing"), it.value().folderGone);
        list.append(map);
    }
    return list;
}

bool DownloadManager::cardEntryMissing(qint64 episodeId) const
{
    for (QHash<qint64, CardNotice>::const_iterator it = m_cardNotices.constBegin(); it != m_cardNotices.constEnd(); ++it) {
        if (it.value().ids.contains(episodeId)) {
            return true;
        }
    }
    return false;
}

void DownloadManager::rescanCardEntries(qint64 podcastId, const CardLookFor &lookFor)
{
    if (!m_cards || !m_verifyShared || m_rescanning) {
        return;
    }
    QList<qint64> ids;
    QStringList paths;
    for (QHash<qint64, CardNotice>::const_iterator it = m_cardNotices.constBegin(); it != m_cardNotices.constEnd(); ++it) {
        if (podcastId <= 0 || it.key() == podcastId) {
            ids += it.value().ids;
            paths += it.value().paths;
        }
    }
    const QList<CardEntry> list = cardEntriesOf(ids, &paths);
    // (401e) The card for the files of episodes without a download: only one
    // that is there; its remembered UUID goes to the worker
    CardLookFor look;
    QString lookUuid;
    if (!lookFor.isEmpty()) {
        const QList<RemovableMedia::Card> cards = m_cards->snapshot();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards.at(i).id == lookFor.cardId
                    && m_cards->pathState(cards.at(i).mountPoint) == RemovableMedia::CardAvailable) {
                lookUuid = m_cards->knownUuids().value(lookFor.cardId);
                if (!lookUuid.isEmpty()) {
                    look = lookFor;
                }
                break;
            }
        }
    }
    if (list.isEmpty() && look.isEmpty()) {
        // The card is not there (any more): nothing to look at
        qInfo("Downloads: rescan - no card entries to look at");
        emit rescanFinished(podcastId, 0, int(ids.size()), 0);
        return;
    }
    if (!m_verifyPool) {
        m_verifyPool = new QThreadPool;
        m_verifyPool->setMaxThreadCount(1);
    }
    m_rescanning = true;
    m_rescanPodcast = podcastId;
    qInfo("Downloads: rescan of %d missing files started", int(list.size()));
    m_verifyPool->start(new CardRescanJob(m_verifyShared, list, look, lookUuid, m_cardGeneration));
}

void DownloadManager::onCardsRescanned(int generation, const QList<qint64> &ids, const QStringList &newPaths,
                                       const QList<qint64> &linkIds, const QStringList &linkPaths)
{
    m_rescanning = false;
    if (generation != m_cardGeneration) {
        qInfo("Downloads: rescan result dropped (the card list changed meanwhile)");
        emit rescanFinished(m_rescanPodcast, 0, -1, 0);
        return;
    }
    // A path that another entry uses already is no target. (390) Only id and
    // path of the downloads (one light query, not all rows: ~750 ms ui block
    // after each rescan in test 4.334); the entry's own path is no conflict.
    QElapsedTimer clock;
    clock.start();
    QHash<QString, qint64> used = m_database->downloadPathOwners();
    const qint64 ownersMs = clock.elapsed();
    int found = 0;
    for (int i = 0; i < ids.size() && i < newPaths.size(); ++i) {
        // Still in the notice, with the path the worker was given
        qint64 podcastId = 0;
        for (QHash<qint64, CardNotice>::iterator it = m_cardNotices.begin(); it != m_cardNotices.end(); ++it) {
            if (it.value().ids.contains(ids.at(i))) {
                podcastId = it.key();
                break;
            }
        }
        if (!podcastId) {
            continue;
        }
        const qint64 owner = used.value(newPaths.at(i), 0);
        if (owner && owner != ids.at(i)) {
            continue;
        }
        const EpisodeRow e = m_database->episode(ids.at(i));
        if (!e.id || !e.downloaded || m_active.contains(e.id)) {
            continue;
        }
        // (388, review) Still the entry the notice is about (not loaded again to another path meanwhile)
        const CardNotice &listed = m_cardNotices.value(podcastId);
        const int listedAt = listed.ids.indexOf(e.id);
        if (listedAt < 0 || listedAt >= listed.paths.size() || listed.paths.at(listedAt) != e.downloadPath) {
            continue;
        }
        // (390, test 4.334) The folder was renamed back: the file is at the
        // entry's own path again - found, nothing to write
        if (newPaths.at(i) == e.downloadPath || m_database->setDownloaded(e.id, newPaths.at(i))) {
            used.insert(newPaths.at(i), e.id);
            ++found;
            CardNotice &notice = m_cardNotices[podcastId];
            const int at = notice.ids.indexOf(e.id);
            if (at >= 0) {
                notice.ids.removeAt(at);
                notice.paths.removeAt(at);
            }
            if (notice.ids.isEmpty()) {
                m_cardNotices.remove(podcastId);
            }
        }
    }
    // (401e) Files of episodes without a download: the episode must still be
    // without one (and not loading), the path must not belong to another
    // (review) A path is also "owned" when the name differs only in case or
    // Unicode form from the path of an entry (a PC renamed the file or the folder)
    QSet<QString> usedKeys;
    for (QHash<QString, qint64>::const_iterator it = used.constBegin(); it != used.constEnd(); ++it) {
        usedKeys.insert(nameKey(QDir::cleanPath(it.key())));
    }
    int linked = 0;
    for (int i = 0; i < linkIds.size() && i < linkPaths.size(); ++i) {
        if (used.contains(linkPaths.at(i)) || usedKeys.contains(nameKey(QDir::cleanPath(linkPaths.at(i))))) {
            continue;
        }
        const EpisodeRow e = m_database->episode(linkIds.at(i));
        if (!e.id || e.downloaded || m_active.contains(e.id)
                || (m_rescanPodcast > 0 && e.podcastId != m_rescanPodcast)) {
            continue;
        }
        if (m_database->setDownloaded(e.id, linkPaths.at(i))) {
            used.insert(linkPaths.at(i), e.id);
            usedKeys.insert(nameKey(QDir::cleanPath(linkPaths.at(i))));
            ++linked;
        }
    }
    int still = 0;
    for (QHash<qint64, CardNotice>::const_iterator it = m_cardNotices.constBegin(); it != m_cardNotices.constEnd(); ++it) {
        // (388, review) Of the podcast that was rescanned (all: <= 0)
        if (m_rescanPodcast <= 0 || it.key() == m_rescanPodcast) {
            still += int(it.value().ids.size());
        }
    }
    qInfo("Downloads: rescan linked %d files again, %d files of episodes without a download, %d still missing",
          found, linked, still);
    if (m_timingLog) {
        qWarning("TIMING rescan result: owners %lld ms, all %lld ms", (long long)ownersMs, (long long)clock.elapsed());
    }
    emit cardNoticesChanged();
    emit rescanFinished(m_rescanPodcast, found, still, linked);
}

QVariantList DownloadManager::vanishedNotices() const
{
    QVariantList list;
    for (QHash<qint64, int>::const_iterator it = m_vanished.constBegin(); it != m_vanished.constEnd(); ++it) {
        QVariantMap map;
        map.insert(QStringLiteral("podcastId"), int(it.key()));
        map.insert(QStringLiteral("title"), m_database->podcast(it.key()).title);
        map.insert(QStringLiteral("removed"), it.value());
        list.append(map);
    }
    return list;
}

void DownloadManager::forgetCardNotices(const QSet<qint64> &podcastIds)
{
    bool changed = false;
    for (QSet<qint64>::const_iterator it = podcastIds.constBegin(); it != podcastIds.constEnd(); ++it) {
        changed = m_cardNotices.remove(*it) > 0 || changed;
    }
    if (changed) {
        emit cardNoticesChanged();
    }
}

void DownloadManager::dismissVanished(qint64 podcastId)
{
    if (podcastId <= 0) {
        if (m_vanished.isEmpty()) {
            return;
        }
        m_vanished.clear();
    } else if (m_vanished.remove(podcastId) == 0) {
        return;
    }
    emit vanishedChanged();
}

int DownloadManager::removeMissingCardEntries(qint64 podcastId)
{
    QList<qint64> cleared;
    QList<qint64> podcasts;
    for (QHash<qint64, CardNotice>::const_iterator it = m_cardNotices.constBegin(); it != m_cardNotices.constEnd(); ++it) {
        if (podcastId <= 0 || it.key() == podcastId) {
            podcasts.append(it.key());
        }
    }
    for (int p = 0; p < podcasts.size(); ++p) {
        const CardNotice notice = m_cardNotices.value(podcasts.at(p));
        int removed = 0;
        for (int i = 0; i < notice.ids.size() && i < notice.paths.size(); ++i) {
            const EpisodeRow e = m_database->episode(notice.ids.at(i));
            // Only the entry the notice is about (not one loaded again since)
            if (e.id && e.downloaded && e.downloadPath == notice.paths.at(i) && !m_active.contains(e.id)
                    && m_database->clearDownload(e.id)) {
                cleared.append(e.id);
                ++removed;
            }
        }
        qInfo("Downloads: the user removed %d entries of \"%s\" whose files are not on the card",
              removed, qPrintable(m_database->podcast(podcasts.at(p)).title));
        m_cardNotices.remove(podcasts.at(p));
    }
    if (!cleared.isEmpty()) {
        emit entriesCleared(cleared);
    }
    emit cardNoticesChanged();
    return int(cleared.size());
}

QString DownloadManager::cardDeleteReasonName(int reason)
{
    switch (reason) {
    case CardDeleteNotReady: return QStringLiteral("card not ready or not there");
    case CardDeleteNotRecognized: return QStringLiteral("card not recognized (no UUID)");
    case CardDeleteOtherCard: return QStringLiteral("another card under the same name");
    case CardDeleteReadOnly: return QStringLiteral("card is read-only");
    case CardDeleteWriteError: return QStringLiteral("file could not be removed");
    case CardDeleteRunning: return QStringLiteral("the last run is still going");
    case CardDeleteNoFile: return QStringLiteral("no file on a card");
    default: break;
    }
    return QStringLiteral("none");
}

void DownloadManager::deleteCardFiles(const QList<qint64> &episodeIds)
{
    // (415) Every early end says why (log and message): build 414 answered
    // "0 deleted, 7 not deleted" without a word
    if (!m_cards || !m_verifyShared) {
        qWarning("Downloads: card delete: no card watcher - nothing started");
        emit cardFilesDeleted(0, int(episodeIds.size()), 0, CardDeleteNotReady);
        return;
    }
    if (m_cardDeleting) {
        qInfo("Downloads: card delete: the last run is still going - nothing started");
        emit cardFilesDeleted(0, int(episodeIds.size()), 0, CardDeleteRunning);
        return;
    }
    const QList<CardEntry> list = cardEntriesOf(episodeIds, nullptr);
    if (list.isEmpty()) {
        // A file on a card that is not ready now, or none on a card at all
        int onCard = 0;
        for (int i = 0; i < episodeIds.size(); ++i) {
            const EpisodeRow e = m_database->episode(episodeIds.at(i));
            if (e.id && e.downloaded && !m_active.contains(e.id)
                    && m_cards->pathState(e.downloadPath) != RemovableMedia::NotOnCard) {
                ++onCard;
            }
        }
        const int reason = onCard > 0 ? CardDeleteNotReady : CardDeleteNoFile;
        qInfo("Downloads: card delete: nothing started - %s (%d of %d files on a card)",
              qPrintable(cardDeleteReasonName(reason)), onCard, int(episodeIds.size()));
        emit cardFilesDeleted(0, int(episodeIds.size()), 0, reason);
        return;
    }
    if (list.size() < episodeIds.size()) {
        qInfo("Downloads: card delete: %d of %d files are not on a card that is ready now and stay",
              int(episodeIds.size() - list.size()), int(episodeIds.size()));
    }
    if (!m_verifyPool) {
        m_verifyPool = new QThreadPool;
        m_verifyPool->setMaxThreadCount(1);
    }
    m_cardDeleting = true;
    qInfo("Downloads: deleting %d played files on the memory card (asked for by the user)", int(list.size()));
    m_verifyPool->start(new CardDeleteJob(m_verifyShared, list, m_cardGeneration));
}

QList<CardEntry> DownloadManager::prepareCardRemoval(const QList<qint64> &episodeIds) const
{
    if (!m_cards || episodeIds.isEmpty()) {
        return QList<CardEntry>();
    }
    const QList<CardEntry> list = cardEntriesOf(episodeIds, nullptr);
    if (list.size() < episodeIds.size()) {
        qInfo("Downloads: unsubscribe - %d of %d card files cannot be removed now (card not ready) and stay",
              int(episodeIds.size() - list.size()), int(episodeIds.size()));
    }
    return list;
}

void DownloadManager::removeCardFilesInBackground(const QList<CardEntry> &entries)
{
    if (!m_ending.isEmpty()) {
        m_removeAfterEnd += entries;    // (473) a ".part" would keep the folder
        return;
    }
    if (entries.isEmpty()) {
        return;
    }
    if (!m_verifyPool) {
        m_verifyPool = new QThreadPool;
        m_verifyPool->setMaxThreadCount(1);
    }
    m_verifyPool->start(new CardRemoveJob(entries));
}

void DownloadManager::onCardFilesDeleted(int generation, const QList<qint64> &ids, const QStringList &paths,
                                         int failed, qint64 bytes, int reason)
{
    Q_UNUSED(generation)    // the files are gone either way: the entries must follow
    m_cardDeleting = false;
    QList<qint64> cleared;
    for (int i = 0; i < ids.size() && i < paths.size(); ++i) {
        const EpisodeRow e = m_database->episode(ids.at(i));
        if (e.id && e.downloaded && e.downloadPath == paths.at(i) && m_database->clearDownload(e.id)) {
            cleared.append(e.id);
            m_cardSizes.remove(e.id);
        }
    }
    qInfo("Downloads: %d played files deleted on the memory card (%lld KB), %d not deleted%s%s",
          int(cleared.size()), (long long)(bytes / 1024), failed, failed > 0 ? " - first reason: " : "",
          failed > 0 ? qPrintable(cardDeleteReasonName(reason)) : "");
    if (!cleared.isEmpty()) {
        emit entriesCleared(cleared);
    }
    emit cardFilesDeleted(int(cleared.size()), failed, bytes, reason);
}

CleanupResult DownloadManager::cleanup(int days, const QString &archiveRoot, qint64 keepEpisodeId,
                                       const QHash<qint64, int> &podcastDays, bool all, bool dryRun,
                                       QList<CleanupItem> *items, qint64 onlyEpisode)
{
    // (398d) items: only look - one entry per download with what the clean-up
    // would do (nothing is deleted or cleared, no file is touched: the size
    // comes from the database); onlyEpisode: just that download
    if (items) {
        dryRun = true;
    }
    const auto note = [items](const EpisodeRow &row, int reason, qint64 due) {
        if (items) {
            CleanupItem item;
            item.episodeId = row.id;
            item.reason = reason;
            item.dueAt = due;
            item.bytes = qMax<qint64>(0, row.fileSize);
            items->append(item);
        }
    };
    // dryRun (274): only counts what would be deleted - the tile "played, can
    // be deleted" on the Downloads page uses the very same rules
    CleanupResult result;
    QSet<qint64> archivedPodcasts;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (podcasts.at(i).archived) {
            archivedPodcasts.insert(podcasts.at(i).id);
        }
    }
    Q_UNUSED(archiveRoot)    // (289) kept = named in the archive, no path test any more
    const qint64 now = Database::now();

    QList<EpisodeRow> downloads;
    if (onlyEpisode > 0) {
        const EpisodeRow one = m_database->episode(onlyEpisode);
        if (one.id && one.downloaded) {
            downloads.append(one);
        }
    } else {
        downloads = m_database->episodes(-1, -1, Database::Downloaded);
    }
    // (374, Thomas 19 Nov) A file that is not there: on a card that is not
    // mounted the download stays noted (the file is back with the card);
    // anywhere else it was moved or deleted outside the app - the entry goes
    // (also for an episode in the playlist, it stays there and streams). Was
    // "many missing at once = no storage" before (320): a renamed podcast
    // folder kept all its entries and nothing could be loaded again
    QList<qint64> clearedIds;
    QHash<qint64, QString> podcastTitle;
    for (int i = 0; i < podcasts.size(); ++i) {
        podcastTitle.insert(podcasts.at(i).id, podcasts.at(i).title);
    }
    // (320, code review) An episode in the playlist is going to be played: it
    // stays, also when it counts as played (and at start the player's one is not known yet)
    const QSet<qint64> queued = QSet<qint64>::fromList(m_database->queuedIds());
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (m_active.contains(e.id)) {
            continue;
        }
        // (377) A card that is not there keeps its entries; one that is there
        // is looked at by the worker (verifyCardEntries), never cleared here
        // (377, review) Files on a card are not touched at all here (GUI thread):
        // no stat, no delete; the automatic cleanup of the card comes with a
        // worker later (TODO)
        // (388, SD step 4) Only when the user asked ("all") and the card is
        // there: the played ones are counted and listed for deleteCardFiles
        // (a worker). Never by itself (rule 1), never in the GUI thread (rule 7).
        const bool onCard = isCardPath(e.downloadPath);
        if (onCard && (!all || !m_cards || m_cards->pathState(e.downloadPath) != RemovableMedia::CardAvailable)) {
            // (391) Said, when asked: played ones that stay because the card is not there
            if (all && e.played && (!m_cards || m_cards->pathState(e.downloadPath) != RemovableMedia::CardAvailable)) {
                ++result.keptCardMissing;
            }
            note(e, CleanupItem::Card, 0);
            continue;
        }
        QFileInfo info(onCard ? QString() : e.downloadPath);
        if (!items && !onCard && !info.exists()) {
            if (!storageMissing(e.downloadPath)) {
                if (!dryRun && m_database->clearDownload(e.id)) {
                    ++result.cleared;
                    clearedIds.append(e.id);
                }
            }
            continue;
        }
        if (e.id == keepEpisodeId || queued.contains(e.id)) {
            note(e, e.id == keepEpisodeId ? CleanupItem::Playing : CleanupItem::Queued, 0);
            // (391) Said, when asked
            if (all && e.played) {
                if (e.id == keepEpisodeId) {
                    ++result.keptPlaying;
                } else {
                    ++result.keptQueued;
                }
            }
            continue;
        }
        // The podcast's own choice (117), else the global one
        const bool own = podcastDays.contains(e.podcastId);
        int keepDays = own ? podcastDays.value(e.podcastId) : days;
        if (all) {
            keepDays = own && podcastDays.value(e.podcastId) < 0 ? -1 : days;
        }
        if (keepDays < 0) {
            if (all && e.played) {
                ++result.keptNever;
            }
            note(e, own && podcastDays.value(e.podcastId) < 0 ? CleanupItem::NeverPodcast : CleanupItem::CleanupOff, 0);
            continue;
        }
        const qint64 limit = now - static_cast<qint64>(keepDays) * 86400;
        // (274) Asked for by the user: an episode marked as played without
        // ever being played (no time) counts as played too
        // (398d) items: the time is not asked here (it is given as dueAt below)
        // (424) The days count from the later of "played" and "downloaded or taken over": the
        // files taken over from another app are played long ago and would go at once
        const qint64 since = qMax(e.lastPlayed, e.downloadedAt);
        const bool tooRecent = (all || items) ? false : (e.lastPlayed <= 0 || since > limit);
        if (!e.played || tooRecent) {
            if (!e.played) {
                note(e, CleanupItem::Unplayed, 0);
            }
            continue;
        }
        // (445) A favorite (heart) is never deleted by the clean-up, played or not; a
        // file the user deletes by hand goes as before
        if (e.favorite) {
            if (all) {
                ++result.keptFavorite;
            }
            note(e, CleanupItem::Favorite, 0);
            continue;
        }
        if (archivedPodcasts.contains(e.podcastId)) {
            if (all) {
                ++result.keptArchived;
            }
            note(e, CleanupItem::ArchivedPodcast, 0);
            continue;
        }
        // (209) In Music: only files kept or archived (named in the
        // archive) stay; "Downloads in Music" are cleaned up.
        // (289) The same rule as the section "Archived" on the Downloads
        // page: a file named in the archive stays wherever it lies (also after
        // the archive folder was changed, or a half-copied podcast whose file
        // came later by a normal download)
        // (448) One rule with the Downloads page and the counters: AppCore::isKept
        // - a leftover name in archive_file alone no longer protects a file
        if (m_isProtected ? m_isProtected(e) : !e.archiveFile.isEmpty()) {
            if (all) {
                ++result.keptInMusic;
            }
            note(e, CleanupItem::Kept, 0);
            continue;
        }
        if (items) {
            // Played, nothing keeps it: when the clean-up takes it. Marked as
            // played without ever playing it (no time): never by itself
            if (e.lastPlayed <= 0) {
                note(e, CleanupItem::MarkedOnly, 0);
            } else {
                note(e, CleanupItem::Delete, qMax(e.lastPlayed, e.downloadedAt) + static_cast<qint64>(keepDays) * 86400);
            }
            continue;
        }
        if (onCard) {
            const qint64 known = m_cardSizes.value(e.id, -1);
            result.cardIds.append(e.id);
            ++result.cardFiles;
            result.cardBytes += known >= 0 ? known : qMax<qint64>(0, e.fileSize);
            continue;
        }
        const qint64 size = info.size();
        if (dryRun) {
            ++result.files;
            result.bytes += size;
            continue;
        }
        if (LocalFolders::removeFile(e.downloadPath)) {
            m_database->clearDownload(e.id);
            ++result.files;
            result.bytes += size;
            // (374) Every automatic deletion is in the log
            qInfo("Cleanup: deleted \"%s\" - \"%s\" (%lld KB)", qPrintable(podcastTitle.value(e.podcastId)),
                  qPrintable(e.title), static_cast<long long>(size / 1024));
        }
    }
    if (result.cleared > 0) {
        qInfo("Cleanup: %d download entries without a file removed", result.cleared);
        emit entriesCleared(clearedIds);
    }
    return result;
}

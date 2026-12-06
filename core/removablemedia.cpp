// SPDX-License-Identifier: GPL-3.0-or-later
#include "removablemedia.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QMutex>
#include <QMutexLocker>
#include <QRunnable>
#include <QSet>
#include <QStorageInfo>
#include <QThreadPool>

#include <unistd.h>

namespace {

const char *const kRunMedia = "/run/media";
const char *const kMediaSdcard = "/media/sdcard";
const char *const kByUuid = "/dev/disk/by-uuid";
const char *const kTestName = ".sailcast-write-test";

QString userName()
{
    // The home folder's name: $USER is not always set inside the sandbox
    return QFileInfo(QDir::homePath()).fileName();
}

QStringList candidateRoots()
{
    QStringList list;
    const QString user = userName();
    if (!user.isEmpty()) {
        list << QString::fromLatin1(kRunMedia) + QLatin1Char('/') + user;
    }
    list << QString::fromLatin1(kMediaSdcard);
    return list;
}

// (415) "/dev/mapper/<name>" is a link to "../dm-N". When the sandbox does not
// show the target, canonicalFilePath() is empty and the device stays
// "/dev/mapper/<name>" (seen: encrypted card, log "UUID not visible"); the
// link itself can still be read: symLinkTarget() needs no existing target.
// Only for /dev/mapper: every other device (mmcblk..., sd...) is resolved
// exactly as before (this returns an empty string for them).
QString mapperLinkTarget(const QString &device)
{
    if (!device.startsWith(QLatin1String("/dev/mapper/"))) {
        return QString();
    }
    const QFileInfo info(device);
    if (!info.isSymLink()) {
        return QString();
    }
    return QDir::cleanPath(info.symLinkTarget());
}

// (415, device log 4 Dez) On the phone /dev/mapper/<name> is a device node, not a
// link (brw, 254:3), and the sandbox does not show dm-3: no link to read. The
// mount table has the device number of the mount ("254:3"); for a device
// mapper device the kernel name is dm-<minor>, the name the by-uuid link ends
// in. Only called for /dev/mapper devices.
QString mapperNameFromMount(const QString &mountPoint)
{
    QFile file(QStringLiteral("/proc/self/mountinfo"));
    if (mountPoint.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    const QStringList lines = QString::fromLocal8Bit(file.readAll()).split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        const QStringList fields = lines.at(i).split(QLatin1Char(' '));
        if (fields.size() < 6) {
            continue;
        }
        // field 5 is the mount point, escaped as \040 etc. (as in mountOptions)
        QString mount = fields.at(4);
        mount.replace(QLatin1String("\\040"), QLatin1String(" "));
        if (mount != mountPoint) {
            continue;
        }
        bool ok = false;
        const int minorNumber = fields.at(2).section(QLatin1Char(':'), 1, 1).toInt(&ok);
        return ok ? QStringLiteral("dm-") + QString::number(minorNumber) : QString();
    }
    return QString();
}

QString uuidOfDevice(const QString &target, const QString &mountPoint = QString())
{
    if (target.isEmpty()) {
        return QString();
    }
    const QString viaLink = mapperLinkTarget(target);
    const QFileInfoList links = QDir(QString::fromLatin1(kByUuid))
            .entryInfoList(QDir::Files | QDir::System | QDir::NoDotAndDotDot);
    for (int i = 0; i < links.size(); ++i) {
        if (links.at(i).canonicalFilePath() == target) {
            return links.at(i).fileName();
        }
    }
    // (415) Second round, only for /dev/mapper: the link target of the device
    // against the target of the by-uuid link (resolved, or read from the link)
    if (!viaLink.isEmpty()) {
        for (int i = 0; i < links.size(); ++i) {
            if (links.at(i).canonicalFilePath() == viaLink
                    || QDir::cleanPath(links.at(i).symLinkTarget()) == viaLink) {
                return links.at(i).fileName();
            }
        }
    }
    // (415) Third round, only for /dev/mapper: dm-<minor> from the mount table
    // against the name the by-uuid link points to
    if (target.startsWith(QLatin1String("/dev/mapper/"))) {
        const QString name = mapperNameFromMount(mountPoint);
        if (!name.isEmpty()) {
            for (int i = 0; i < links.size(); ++i) {
                if (QFileInfo(links.at(i).symLinkTarget()).fileName() == name
                        || QFileInfo(links.at(i).canonicalFilePath()).fileName() == name) {
                    return links.at(i).fileName();
                }
            }
        }
    }
    return QString();
}

// Only called for the mounts below /run/media (the card scan, 407): do not
// reuse it for other mounts, the /dev/mapper rule below would count an
// encrypted system partition as a card.
QString kindOf(const QString &target)
{
    const QString name = QFileInfo(target).fileName();
    if (name.startsWith(QLatin1String("mmcblk"))) {
        return QStringLiteral("card");
    }
    if (name.startsWith(QLatin1String("sd"))) {
        return QStringLiteral("usb");
    }
    // An encrypted card is /dev/dm-*: which device is below it is not
    // visible here - counted as a card (Sailfish encrypts only cards)
    if (name.startsWith(QLatin1String("dm-"))) {
        return QStringLiteral("card");
    }
    // (407) The same card when the link /dev/mapper/<name> was not resolved
    // to /dev/dm-N (seen on a device: log "[other, /dev/mapper/...]")
    if (target.startsWith(QLatin1String("/dev/mapper/"))) {
        return QStringLiteral("card");
    }
    return QStringLiteral("other");
}

// /proc/self/mountinfo escapes blanks etc. as \040
QString unescapeMount(const QString &text)
{
    QString out;
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('\\') && i + 3 < text.size()) {
            bool ok = false;
            const int code = text.mid(i + 1, 3).toInt(&ok, 8);
            if (ok) {
                out += QChar(code);
                i += 3;
                continue;
            }
        }
        out += text.at(i);
    }
    return out;
}

// Mount options of a mount point (log only): "rw,nosuid,... | errors=remount-ro,..."
QString mountOptions(const QString &mountPoint)
{
    QFile file(QStringLiteral("/proc/self/mountinfo"));
    if (!file.open(QIODevice::ReadOnly)) {
        return QStringLiteral("mountinfo not readable");
    }
    const QStringList lines = QString::fromLocal8Bit(file.readAll()).split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        const QStringList fields = lines.at(i).split(QLatin1Char(' '));
        const int dash = fields.indexOf(QStringLiteral("-"));
        if (fields.size() < 6 || dash < 6 || dash + 3 >= fields.size()) {
            continue;
        }
        if (unescapeMount(fields.at(4)) == mountPoint) {
            return fields.at(5) + QStringLiteral(" | ") + fields.at(dash + 3);
        }
    }
    return QStringLiteral("not in mountinfo");
}

QString megabytes(qint64 bytes)
{
    return bytes < 0 ? QStringLiteral("?") : QString::number(bytes / 1048576) + QStringLiteral(" MB");
}

// The canonical form of a path that may not exist yet: the longest existing
// part resolved, the rest appended
QString canonicalOf(const QString &path)
{
    QString existing = QDir::cleanPath(path);
    QString rest;
    while (!existing.isEmpty() && existing != QLatin1String("/")) {
        const QString canonical = QFileInfo(existing).canonicalFilePath();
        if (!canonical.isEmpty()) {
            return rest.isEmpty() ? canonical : canonical + rest;
        }
        const int slash = existing.lastIndexOf(QLatin1Char('/'));
        rest = existing.mid(slash) + rest;
        existing = existing.left(slash);
    }
    return QDir::cleanPath(path);
}

} // namespace

// Lets a worker reach the object as long as it lives: the destructor clears
// target under the mutex, a posted event to a deleted object is dropped by Qt
struct RemovableMedia::Shared
{
    QMutex mutex;
    RemovableMedia *target = nullptr;
};

class ScanJob : public QRunnable
{
public:
    explicit ScanJob(const QSharedPointer<RemovableMedia::Shared> &shared) : m_shared(shared) {}
    void run() override
    {
        const QList<RemovableMedia::Card> list = RemovableMedia::scan();
        const QString info = RemovableMedia::rootInfo();
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onScanned", Qt::QueuedConnection,
                                      Q_ARG(QList<RemovableMedia::Card>, list), Q_ARG(QString, info));
        }
    }
private:
    QSharedPointer<RemovableMedia::Shared> m_shared;
};

class WriteJob : public QRunnable
{
public:
    WriteJob(const QSharedPointer<RemovableMedia::Shared> &shared, const QString &cardId, const QString &folder)
        : m_shared(shared), m_cardId(cardId), m_folder(folder) {}
    void run() override
    {
        QString detail;
        const RemovableMedia::WriteResult result = RemovableMedia::writeTest(m_folder, &detail);
        qInfo("Memory card write test on %s: %s%s%s", qPrintable(m_cardId),
              qPrintable(RemovableMedia::writeResultName(result)), detail.isEmpty() ? "" : " - ",
              qPrintable(detail));
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onWriteTested", Qt::QueuedConnection,
                                      Q_ARG(QString, m_cardId), Q_ARG(int, int(result)));
        }
    }
private:
    QSharedPointer<RemovableMedia::Shared> m_shared;
    QString m_cardId;
    QString m_folder;
};

RemovableMedia::RemovableMedia(QObject *parent)
    : QObject(parent)
    , m_shared(new Shared)
    , m_watcher(new QFileSystemWatcher(this))
    , m_scanPool(new QThreadPool)
    , m_writePool(new QThreadPool)
{
    qRegisterMetaType<QList<RemovableMedia::Card> >("QList<RemovableMedia::Card>");
    m_shared->target = this;
    m_roots = mountRoots();
    // Separate threads: a hanging write test must not stop the scans
    m_scanPool->setMaxThreadCount(1);
    m_writePool->setMaxThreadCount(1);
    m_settle.setSingleShot(true);
    m_settle.setInterval(1500);
    connect(&m_settle, &QTimer::timeout, this, &RemovableMedia::requestScan);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &RemovableMedia::onDirectoryChanged);
    m_since.start();
}

RemovableMedia::~RemovableMedia()
{
    {
        QMutexLocker lock(&m_shared->mutex);
        m_shared->target = nullptr;
    }
    // A job stuck in the kernel on a failing card must not keep the app from
    // closing: the pool is left behind then (the process ends anyway)
    QThreadPool *pools[] = { m_scanPool, m_writePool };
    for (QThreadPool *pool : pools) {
        pool->clear();
        if (pool->waitForDone(2000)) {
            delete pool;
        } else {
            qWarning("Memory cards: a card does not answer - not waiting for it");
        }
    }
}

QStringList RemovableMedia::roots()
{
    QStringList list;
    const QStringList candidates = candidateRoots();
    for (int i = 0; i < candidates.size(); ++i) {
        if (QFileInfo(candidates.at(i)).isDir()) {
            list << candidates.at(i);
        }
    }
    return list;
}

QList<RemovableMedia::Card> RemovableMedia::scan()
{
    QList<Card> list;
    QSet<QString> seen;     // the same mount reached twice (bind mount, symlink)
    const QStringList rootList = roots();
    for (int r = 0; r < rootList.size(); ++r) {
        const QFileInfoList entries = QDir(rootList.at(r)).entryInfoList(
                    QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
        for (int i = 0; i < entries.size(); ++i) {
            // A symlinked /media/sdcard/<x> resolves to the mount elsewhere:
            // skipped there, found under its real place
            const QString path = entries.at(i).canonicalFilePath();
            if (path.isEmpty() || path != QDir::cleanPath(entries.at(i).absoluteFilePath())) {
                continue;
            }
            Card card;
            card.id = QStringLiteral("card:") + entries.at(i).fileName();
            card.mountPoint = path;
            const QStorageInfo info(path);
            // Only the root of a mounted file system: a folder left behind is
            // no card (same rule as DownloadManager::storageMissing)
            if (info.rootPath().isEmpty() || QDir::cleanPath(info.rootPath()) != path) {
                card.mounted = false;
                list << card;
                continue;
            }
            card.label = info.name();
            card.fileSystem = QString::fromLatin1(info.fileSystemType());
            card.device = QString::fromLocal8Bit(info.device());
            card.deviceTarget = QFileInfo(card.device).canonicalFilePath();
            if (card.deviceTarget.isEmpty()) {
                card.deviceTarget = card.device;
            }
            if (seen.contains(card.deviceTarget) || seen.contains(card.id)) {
                continue;
            }
            seen.insert(card.deviceTarget);
            seen.insert(card.id);
            card.kind = kindOf(card.deviceTarget);
            card.uuid = uuidOfDevice(card.deviceTarget, path);
            card.options = mountOptions(path);
            card.ready = info.isValid() && info.isReady();
            card.readOnly = info.isReadOnly();
            if (card.ready) {
                card.bytesTotal = info.bytesTotal();
                card.bytesFree = info.bytesAvailable();
            }
            list << card;
        }
    }
    return list;
}

QList<RemovableMedia::Card> RemovableMedia::cards()
{
    QList<Card> list = scan();
    for (int i = list.size() - 1; i >= 0; --i) {
        if (!list.at(i).mounted) {
            list.removeAt(i);
        }
    }
    return list;
}

RemovableMedia::Card RemovableMedia::cardFor(const QString &path)
{
    const QString canonical = canonicalOf(path);
    const QList<Card> list = cards();
    for (int i = 0; i < list.size(); ++i) {
        const QString &mount = list.at(i).mountPoint;
        if (canonical == mount || canonical.startsWith(mount + QLatin1Char('/'))) {
            return list.at(i);
        }
    }
    return Card();
}

RemovableMedia::State RemovableMedia::state(const QString &cardId, const QString &expectedUuid, QString *mountPoint)
{
    if (mountPoint) {
        mountPoint->clear();
    }
    const QList<Card> list = cards();
    for (int i = 0; i < list.size(); ++i) {
        const Card &card = list.at(i);
        if (card.id != cardId) {
            continue;
        }
        if (mountPoint) {
            *mountPoint = card.mountPoint;
        }
        if (!card.ready) {
            return NotReady;
        }
        if (expectedUuid.isEmpty()) {
            return Mounted;
        }
        if (card.uuid.isEmpty()) {
            return Unverified;
        }
        return card.uuid == expectedUuid ? Mounted : OtherCard;
    }
    return NotMounted;
}

bool RemovableMedia::usableNow(const QString &cardId, const QString &expectedUuid)
{
    const QList<Card> list = cards();
    for (int i = 0; i < list.size(); ++i) {
        const Card &card = list.at(i);
        if (card.id != cardId) {
            continue;
        }
        if (!card.ready || card.readOnly) {
            return false;
        }
        return expectedUuid.isEmpty() || card.uuid == expectedUuid;
    }
    return false;
}

QStringList RemovableMedia::mountRoots()
{
    return candidateRoots();
}

QString RemovableMedia::volumeOf(const QString &path, const QStringList &mountRoots)
{
    const QString clean = QDir::cleanPath(path);
    for (int i = 0; i < mountRoots.size(); ++i) {
        const QString root = QDir::cleanPath(mountRoots.at(i));
        if (root.isEmpty() || !clean.startsWith(root + QLatin1Char('/'))) {
            continue;
        }
        const QString first = clean.mid(root.size() + 1).section(QLatin1Char('/'), 0, 0);
        if (!first.isEmpty()) {
            return root + QLatin1Char('/') + first;
        }
    }
    return QString();
}

QString RemovableMedia::idOf(const QString &path, const QStringList &mountRoots)
{
    const QString volume = volumeOf(path, mountRoots);
    return volume.isEmpty() ? QString() : QStringLiteral("card:") + volume.section(QLatin1Char('/'), -1);
}

RemovableMedia::PathState RemovableMedia::classify(const QString &path, const QList<Card> &cards, bool scanDone,
                                                   const QHash<QString, QString> &known,
                                                   const QStringList &mountRoots)
{
    const QString id = idOf(path, mountRoots);
    if (id.isEmpty()) {
        return NotOnCard;
    }
    for (int i = 0; i < cards.size(); ++i) {
        const Card &card = cards.at(i);
        if (card.id != id) {
            continue;
        }
        // A folder without a mount, a file system that does not answer
        if (!card.mounted || !card.ready) {
            return CardUnknown;
        }
        // Seen before with another UUID, or the UUID cannot be read now: the
        // same folder name is not enough to say it is the same card
        const QString expected = known.value(id);
        if (!expected.isEmpty() && card.uuid != expected) {
            return CardUnknown;
        }
        return CardAvailable;
    }
    return scanDone ? CardAbsent : CardUnknown;
}

RemovableMedia::PathState RemovableMedia::pathState(const QString &path) const
{
    return classify(path, m_cards, !m_firstScan, m_known, m_roots);
}

RemovableMedia::WriteResult RemovableMedia::writeTest(const QString &folder, QString *detail)
{
    const QString clean = QDir::cleanPath(folder);
    // Checked again right before writing: a folder left behind after the
    // card went (or a mount the sandbox did not get) is on the phone
    const Card card = cardFor(clean);
    if (card.id.isEmpty() || !QFileInfo(clean).isDir()) {
        if (detail) {
            *detail = QStringLiteral("not on a mounted card");
        }
        return WriteMissing;
    }
    const QStorageInfo info(card.mountPoint);
    if (info.isReadOnly()) {
        if (detail) {
            *detail = QStringLiteral("mounted read-only");
        }
        return WriteReadOnly;
    }
    if (info.isValid() && info.bytesAvailable() < 64 * 1024) {
        if (detail) {
            *detail = QStringLiteral("%1 bytes free").arg(info.bytesAvailable());
        }
        return WriteNoSpace;
    }
    // One fixed name: a test cut off (card pulled, app killed) leaves at
    // most one file, removed by the next test (vfat shows dot files)
    const QString name = clean + QLatin1Char('/') + QLatin1String(kTestName);
    QFile::remove(name);
    QFile file(name);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (detail) {
            *detail = file.errorString();
        }
        return QStorageInfo(card.mountPoint).isReadOnly() ? WriteReadOnly : WriteFailed;
    }
    bool written = file.write("sailcast\n") == 9 && file.flush();
    QString error = file.errorString();
    // flush() only hands the data to the kernel: on vfat the error comes when
    // it is written out
    if (written && ::fsync(file.handle()) != 0) {
        written = false;
        error = QStringLiteral("fsync failed");
    }
    file.close();
    const bool removed = QFile::remove(name);
    if (!written) {
        if (detail) {
            *detail = error;
        }
        QStorageInfo after(card.mountPoint);
        if (after.isReadOnly()) {
            return WriteReadOnly;
        }
        return after.isValid() && after.bytesAvailable() < 64 * 1024 ? WriteNoSpace : WriteFailed;
    }
    if (!removed) {
        if (detail) {
            *detail = name.mid(clean.size() + 1);
        }
        return WriteNotRemoved;
    }
    return WriteOk;
}

QString RemovableMedia::writeResultName(WriteResult result)
{
    switch (result) {
    case WriteOk: return QStringLiteral("ok");
    case WriteMissing: return QStringLiteral("missing");
    case WriteReadOnly: return QStringLiteral("readOnly");
    case WriteNoSpace: return QStringLiteral("noSpace");
    case WriteNotRemoved: return QStringLiteral("notRemoved");
    case WriteFailed: break;
    }
    return QStringLiteral("failed");
}

QString RemovableMedia::describe(const Card &card)
{
    if (!card.mounted) {
        return QStringLiteral("%1: folder there, but not mounted here (mount after the app started not visible "
                              "in the sandbox?)").arg(card.id);
    }
    return QStringLiteral("%1 [%2, %3]: %4, %5 free of %6, %7, %8, UUID %9")
            .arg(card.id, card.kind, card.deviceTarget,
                 card.fileSystem.isEmpty() ? QStringLiteral("?") : card.fileSystem,
                 megabytes(card.bytesFree), megabytes(card.bytesTotal),
                 card.ready ? QStringLiteral("ready") : QStringLiteral("not ready"),
                 card.readOnly ? QStringLiteral("read-only") : QStringLiteral("writable"),
                 card.uuid.isEmpty() ? QStringLiteral("not visible") : card.uuid)
            + QStringLiteral("; options ") + card.options;
}

QString RemovableMedia::rootInfo()
{
    // For the log: which mount folders the sandbox shows, and /dev/disk/by-uuid
    QStringList parts;
    const QStringList candidates = candidateRoots();
    for (int i = 0; i < candidates.size(); ++i) {
        parts << candidates.at(i) + (QFileInfo(candidates.at(i)).isDir() ? QStringLiteral(" visible")
                                                                         : QStringLiteral(" not visible"));
    }
    const QDir byUuid(QString::fromLatin1(kByUuid));
    parts << (byUuid.exists()
              ? QStringLiteral("by-uuid %1 entries").arg(byUuid.entryList(QDir::Files | QDir::System
                                                                           | QDir::NoDotAndDotDot).size())
              : QStringLiteral("by-uuid not visible"));
    return parts.join(QStringLiteral(", "));
}

void RemovableMedia::startWatching()
{
    watchRoots();
    requestScan();
}

void RemovableMedia::checkNow()
{
    watchRoots();
    m_notify = true;
    requestScan();
}

void RemovableMedia::requestWriteTest(const QString &cardId)
{
    for (int i = 0; i < m_cards.size(); ++i) {
        if (m_cards.at(i).id == cardId && m_cards.at(i).mounted) {
            m_writePool->start(new WriteJob(m_shared, cardId, m_cards.at(i).mountPoint));
            return;
        }
    }
    emit writeTested(cardId, writeResultName(WriteMissing));
}

void RemovableMedia::watchRoots()
{
    // /run/media itself, too: /run/media/<user> appears with the first card
    // (inside the sandbox only if it was there when the app started)
    QStringList wanted = candidateRoots();
    wanted << QString::fromLatin1(kRunMedia);
    const QStringList watched = m_watcher->directories();
    for (int i = 0; i < wanted.size(); ++i) {
        if (!watched.contains(wanted.at(i)) && QFileInfo(wanted.at(i)).isDir()) {
            m_watcher->addPath(wanted.at(i));
        }
    }
}

void RemovableMedia::onDirectoryChanged()
{
    // A folder that went away is dropped by the watcher; one that came is added
    watchRoots();
    m_settle.start();
}

void RemovableMedia::requestScan()
{
    if (m_scanning) {
        m_scanAgain = true;
        return;
    }
    m_scanning = true;
    m_scanPool->start(new ScanJob(m_shared));
}

void RemovableMedia::onScanned(const QList<RemovableMedia::Card> &list, const QString &info)
{
    m_scanning = false;
    QSet<QString> before;     // the cards that were there in the scan before
    for (int i = 0; i < m_cards.size(); ++i) {
        if (m_cards.at(i).mounted && m_cards.at(i).ready) {
            before.insert(m_cards.at(i).id);
        }
    }
    const bool first = m_firstScan;
    m_cards = list;
    const QString now = signature(list);
    const bool differs = now != m_lastSignature;
    if (differs || info != m_lastRootInfo || m_firstScan) {
        const qint64 seconds = m_since.elapsed() / 1000;
        qInfo("Memory cards%s (%llds after start): %s", m_firstScan ? "" : " changed",
              static_cast<long long>(seconds), qPrintable(info));
        if (list.isEmpty()) {
            qInfo("Memory cards: %s", roots().isEmpty()
                  ? "no mount folder visible (no card yet, or the permission for memory cards not granted)"
                  : "none mounted");
        }
        for (int i = 0; i < list.size(); ++i) {
            qInfo("Memory card: %s", qPrintable(describe(list.at(i))));
        }
    }
    m_lastSignature = now;
    m_lastRootInfo = info;
    const bool notify = differs || m_notify || m_firstScan;
    m_notify = false;
    m_firstScan = false;
    if (m_scanAgain) {
        m_scanAgain = false;
        requestScan();
    }
    // (377) The scan always answers (an empty list when nothing is there),
    // so the first one ends the "unknown" time; a scan that hangs in the
    // kernel never does - everything stays unknown and nothing is removed
    if (first) {
        emit firstScanFinished();
    } else {
        for (int i = 0; i < list.size(); ++i) {
            if (list.at(i).mounted && list.at(i).ready && !before.contains(list.at(i).id)) {
                emit cardAppeared(list.at(i).id);
            }
        }
    }
    if (notify) {
        emit changed();
    }
}

void RemovableMedia::onWriteTested(const QString &cardId, int result)
{
    emit writeTested(cardId, writeResultName(static_cast<WriteResult>(result)));
    // Free space and read-only state after the test
    m_notify = true;
    requestScan();
}

QString RemovableMedia::signature(const QList<Card> &list)
{
    // Free space changes all the time: not part of it
    QStringList parts;
    for (int i = 0; i < list.size(); ++i) {
        const Card &c = list.at(i);
        parts << c.id + QLatin1Char('|') + c.mountPoint + QLatin1Char('|') + c.uuid + QLatin1Char('|')
                 + (c.mounted ? QLatin1Char('m') : QLatin1Char('-'))
                 + (c.readOnly ? QLatin1Char('r') : QLatin1Char('w')) + (c.ready ? QLatin1Char('1') : QLatin1Char('0'));
    }
    return parts.join(QLatin1Char('\n'));
}

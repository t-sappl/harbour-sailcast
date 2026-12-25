// SPDX-License-Identifier: GPL-3.0-or-later
#include "localfolders.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QUrl>

#include <cerrno>
#include <cstdio>
#include <unistd.h>

namespace {

QMutex s_mutex;
QStringList s_roots;        // as given and as resolved (symbolic links)

// The path without links: of the part that exists, the rest behind it
QString resolved(const QString &path)
{
    QString head = path;
    QString tail;
    while (!head.isEmpty() && head != QLatin1String("/")) {
        const QString canonical = QFileInfo(head).canonicalFilePath();
        if (!canonical.isEmpty()) {
            return QDir::cleanPath(canonical + tail);
        }
        const int slash = head.lastIndexOf(QLatin1Char('/'));
        tail = head.mid(slash) + tail;
        head = head.left(slash);
    }
    return path;
}

QStringList forms(const QString &path)
{
    const QString clean = QDir::cleanPath(path);
    QStringList list(clean);
    const QString real = resolved(clean);
    if (real != clean) {
        list << real;
    }
    return list;
}

bool anyInside(const QStringList &paths, const QStringList &folders)
{
    for (const QString &path : paths) {
        for (const QString &folder : folders) {
            if (LocalFolders::isInside(path, folder)) {
                return true;
            }
        }
    }
    return false;
}

QStringList resolvedNow(const QStringList &folders)
{
    QStringList list;
    for (const QString &folder : folders) {
        list << resolved(folder);
    }
    return list;
}

} // namespace

namespace LocalFolders {

bool isLocalUrl(const QString &url)
{
    return url.startsWith(QLatin1String("file:"), Qt::CaseInsensitive);
}

QString toUrl(const QString &path)
{
    return QString::fromLatin1(QUrl::fromLocalFile(path).toEncoded());
}

QString toPath(const QString &url)
{
    return isLocalUrl(url) ? QUrl(url).toLocalFile() : QString();
}

void setRoots(const QStringList &roots)
{
    QStringList all;
    for (const QString &root : roots) {
        if (QDir::isAbsolutePath(root) && QDir::cleanPath(root) != QLatin1String("/")) {
            all << forms(root);
        }
    }
    all.removeDuplicates();
    QMutexLocker lock(&s_mutex);
    s_roots = all;
}

QStringList roots()
{
    QMutexLocker lock(&s_mutex);
    return s_roots;
}

bool isInside(const QString &path, const QString &folder)
{
    const QString p = QDir::cleanPath(path);
    const QString f = QDir::cleanPath(folder);
    if (p.isEmpty() || f.isEmpty()) {
        return false;
    }
    // vfat and exFAT of a card: "Books" and "books" are the same folder
    const Qt::CaseSensitivity cs = f.startsWith(QLatin1String("/run/media/")) || f.startsWith(QLatin1String("/media/"))
            ? Qt::CaseInsensitive : Qt::CaseSensitive;
    return p.compare(f, cs) == 0 || p.startsWith(f + QLatin1Char('/'), cs);
}

bool isProtected(const QString &path)
{
    const QStringList protectedFolders = roots();
    if (path.isEmpty() || protectedFolders.isEmpty()) {
        return false;       // without local folders nothing is looked at
    }
    const QStringList asked = forms(path);
    // Again without links: one may lead to a card that was out when the folders were set
    return anyInside(asked, protectedFolders) || anyInside(asked, resolvedNow(protectedFolders));
}

bool overlaps(const QString &folder)
{
    const QStringList protectedFolders = roots();
    if (folder.isEmpty() || protectedFolders.isEmpty()) {
        return false;
    }
    const QStringList own = forms(folder);
    const QStringList now = protectedFolders + resolvedNow(protectedFolders);
    return anyInside(own, now) || anyInside(now, own);
}

Refusal refusal(const QString &folder, const QStringList &ownFolders)
{
    if (!QDir::isAbsolutePath(folder) || !QFileInfo(folder).isDir()) {
        return Missing;
    }
    const QStringList own = forms(folder);
    // Not "/", the home folder or anything above it
    for (const QString &path : own) {
        if (path == QLatin1String("/") || isInside(QDir::homePath(), path)) {
            return TooLarge;
        }
    }
    for (const QString &taken : ownFolders) {
        if (taken.isEmpty()) {
            continue;
        }
        const QStringList theirs = forms(taken);
        if (anyInside(own, theirs) || anyInside(theirs, own)) {
            return OwnFolder;
        }
    }
    return Ok;
}

static bool refused(const QString &path)
{
    if (!isProtected(path)) {
        return false;
    }
    // Not the path: it names the user's books
    qWarning("A file in one of your folders was to be removed or moved - refused");
    errno = EACCES;
    return true;
}

bool removeFile(const QString &path)
{
    return !refused(path) && QFile::remove(path);
}

bool renameFile(const QString &from, const QString &to)
{
    return !refused(from) && !refused(to) && QFile::rename(from, to);
}

bool removeDir(const QString &path)
{
    return !refused(path) && QDir().rmdir(path);
}

int sysUnlink(const char *path)
{
    return refused(QFile::decodeName(path)) ? -1 : ::unlink(path);
}

int sysRename(const char *from, const char *to)
{
    return refused(QFile::decodeName(from)) || refused(QFile::decodeName(to)) ? -1 : ::rename(from, to);
}

int sysRmdir(const char *path)
{
    return refused(QFile::decodeName(path)) ? -1 : ::rmdir(path);
}

} // namespace LocalFolders

// SPDX-License-Identifier: GPL-3.0-or-later
#include "cardfolder.h"

#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QStringList>

namespace {
QMutex s_mutex;
QString s_relative;     // empty = default
QStringList s_previous;

const int MaxParts = 4;
const int MaxPartBytes = 100;   // vfat allows 255 per name; room for podcast and file names
const int MaxBytes = 240;
}

namespace CardFolder {

QString defaultName()
{
    return QStringLiteral("Podcasts");
}

QString relative()
{
    QMutexLocker lock(&s_mutex);
    return s_relative.isEmpty() ? defaultName() : s_relative;
}

void setRelative(const QString &path)
{
    QString clean;
    const QString error = check(path, &clean);
    QMutexLocker lock(&s_mutex);
    // A stored value that does not pass (edited by hand, older rules): the default
    s_relative = error.isEmpty() ? clean : QString();
}

QString root(const QString &mountPoint)
{
    return QDir::cleanPath(mountPoint + QLatin1Char('/') + relative());
}

QString check(const QString &input, QString *clean)
{
    QString path = input.trimmed();
    if (path.isEmpty()) {
        return QStringLiteral("empty");
    }
    if (path.contains(QLatin1Char('\\'))) {
        return QStringLiteral("badChar");
    }
    while (path.startsWith(QLatin1Char('/'))) {
        path.remove(0, 1);
    }
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    if (path.isEmpty()) {
        return QStringLiteral("root");
    }
    const QStringList parts = path.split(QLatin1Char('/'));
    if (parts.size() > MaxParts) {
        return QStringLiteral("tooDeep");
    }
    // Forbidden on vfat/exFAT (the usual card file systems) and control characters
    static const QString bad = QStringLiteral(":*?\"<>|");
    for (int i = 0; i < parts.size(); ++i) {
        const QString &part = parts.at(i);
        if (part.isEmpty()) {
            return QStringLiteral("emptyPart");
        }
        if (part == QLatin1String(".") || part == QLatin1String("..")) {
            return QStringLiteral("dot");
        }
        if (part.startsWith(QLatin1Char('.'))) {
            return QStringLiteral("leadingDot");     // hidden from file managers and the tracker
        }
        for (int c = 0; c < part.size(); ++c) {
            if (bad.contains(part.at(c)) || part.at(c).unicode() < 0x20) {
                return QStringLiteral("badChar");
            }
        }
        if (part.endsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char(' ')) || part.startsWith(QLatin1Char(' '))) {
            return QStringLiteral("trailing");
        }
        if (part.toUtf8().size() > MaxPartBytes) {
            return QStringLiteral("tooLong");
        }
    }
    // System folders of cards (Android, cameras, Windows, the trash)
    static const char *const systemNames[] = { "Android", "DCIM", "LOST.DIR", "System Volume Information",
                                          "$RECYCLE.BIN", "Trash" };
    for (const char *name : systemNames) {
        if (parts.first().compare(QLatin1String(name), Qt::CaseInsensitive) == 0) {
            return QStringLiteral("system");
        }
    }
    if (path.toUtf8().size() > MaxBytes) {
        return QStringLiteral("tooLong");
    }
    if (clean) {
        *clean = parts.join(QLatin1Char('/'));
    }
    return QString();
}

QStringList previous()
{
    QMutexLocker lock(&s_mutex);
    QStringList list = s_previous;
    if (!list.contains(defaultName(), Qt::CaseInsensitive)) {
        list.prepend(defaultName());
    }
    return list;
}

void setPrevious(const QStringList &paths)
{
    QStringList clean;
    for (int i = 0; i < paths.size(); ++i) {
        QString c;
        if (check(paths.at(i), &c).isEmpty() && !clean.contains(c, Qt::CaseInsensitive)) {
            clean.append(c);
        }
    }
    QMutexLocker lock(&s_mutex);
    s_previous = clean;
}

bool inFolder(const QString &path, const QString &root)
{
    const QString folder = QFileInfo(QDir::cleanPath(path)).absolutePath();
    return QFileInfo(folder).absolutePath().compare(QDir::cleanPath(root), Qt::CaseInsensitive) == 0;
}

bool sameOrAbove(const QString &a, const QString &b)
{
    const QString x = QDir::cleanPath(a);
    const QString y = QDir::cleanPath(b);
    return x.compare(y, Qt::CaseInsensitive) == 0 || y.startsWith(x + QLatin1Char('/'), Qt::CaseInsensitive);
}

int maxDepth()
{
    return MaxParts + 1;
}

} // namespace CardFolder

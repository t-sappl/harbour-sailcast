// SPDX-License-Identifier: GPL-3.0-or-later
#include "emptyfolders.h"
#include "localfolders.h"

#include "folderextras.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

namespace EmptyFolders {

namespace {

const char *const ArchiveName = "episodes.json";

bool isMediaName(const QString &name)
{
    static const QSet<QString> suffixes = QSet<QString>()
        << QStringLiteral("mp3") << QStringLiteral("m4a") << QStringLiteral("m4b") << QStringLiteral("aac")
        << QStringLiteral("ogg") << QStringLiteral("oga") << QStringLiteral("opus") << QStringLiteral("flac")
        << QStringLiteral("wav") << QStringLiteral("wma") << QStringLiteral("mp4") << QStringLiteral("m4v")
        << QStringLiteral("mkv") << QStringLiteral("webm") << QStringLiteral("mov") << QStringLiteral("avi")
        << QStringLiteral("mpg") << QStringLiteral("mpeg") << QStringLiteral("3gp");
    return suffixes.contains(QFileInfo(name).suffix().toLower());
}

// Also a download that has not finished (".part") counts as content
bool isPartName(const QString &name)
{
    return name.endsWith(QLatin1String(".part"), Qt::CaseInsensitive);
}

} // namespace

Kind classify(const QString &folder)
{
    const QDir dir(folder);
    const QFileInfoList entries = dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    if (entries.isEmpty()) {
        // An unreadable folder lists nothing as well
        return dir.exists() && QFileInfo(folder).isReadable() ? Empty : Content;
    }
    const QString playlist = FolderExtras::playlistName(folder);
    const QString legacy = FolderExtras::legacyPlaylistName(folder);
    bool own = true;
    bool archive = false;
    for (int i = 0; i < entries.size(); ++i) {
        const QFileInfo &info = entries.at(i);
        const QString name = info.fileName();
        if (info.isDir() || isMediaName(name) || isPartName(name)) {
            return Content;
        }
        if (name == QLatin1String(ArchiveName)) {
            archive = true;
        } else if (name != QLatin1String("folder.jpg") && name != playlist && name != legacy) {
            own = false;
        }
    }
    // (only "episodes.json" + own extras, or only own extras, or something foreign)
    if (!own) {
        return OtherFiles;
    }
    return archive ? ArchiveOnly : OwnOnly;
}

Scan scan(const QStringList &roots, bool removeEmpty, const std::atomic<bool> *cancel)
{
    Scan result;
    for (int r = 0; r < roots.size(); ++r) {
        const QString root = QDir::cleanPath(roots.at(r));
        if (root.isEmpty() || root == QLatin1String("/") || !QFileInfo(root).isDir()) {
            continue;
        }
        const QFileInfoList children = QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (int i = 0; i < children.size(); ++i) {
            if (cancel && cancel->load()) {
                return result;
            }
            if (children.at(i).isSymLink()) {
                continue;
            }
            const QString path = children.at(i).absoluteFilePath();
            switch (classify(path)) {
            case Empty:
                if (removeEmpty) {
                    if (LocalFolders::removeDir(path)) {
                        ++result.removedEmpty;
                        qInfo("[EmptyFolders] Removed the empty folder %s", qPrintable(children.at(i).fileName()));
                    }
                } else {
                    result.empty.append(path);
                }
                break;
            case OwnOnly:
                result.ownOnly.append(path);
                break;
            case ArchiveOnly:
                result.archiveOnly.append(path);
                break;
            case OtherFiles:
                result.otherFiles.append(path);
                break;
            case Content:
                break;
            }
        }
    }
    return result;
}

} // namespace EmptyFolders

# SPDX-License-Identifier: GPL-3.0-or-later
TARGET = harbour-sailcast

CONFIG += sailfishapp sailfishapp_i18n
TRANSLATIONS += translations/harbour-sailcast-de.ts \
    translations/harbour-sailcast-en.ts \
    translations/harbour-sailcast-fr.ts

QT += network sql multimedia dbus

# Sailfish Secrets for the gpodder sync password (see src/secretstore.h).
# No own "CONFIG += link_pkgconfig": qmake loads CONFIG features in reverse
# order, so it would be processed before sailfishapp.prf adds its own
# PKGCONFIG entry - and -lsailfishapp would be missing when linking.
# sailfishapp.prf enables link_pkgconfig itself. (Same as in Sailwave.)
PKGCONFIG += sailfishsecrets
INCLUDEPATH += /usr/include/Sailfish

# The core library (database, feeds, OPML, importers), shared with the
# desktop test tool in cli/
# (350) Jolla Store build: no app update (Harbour does not allow installing
# packages); qmake CONFIG+=store, from the spec with "--with store".
# (436) The Chum build too (spec: vendor "chum"): it updates through Chum
CONFIG(store): DEFINES += SAILCAST_STORE

include(core/core.pri)
# (477) Reader for audio files and folders, with TagLib (3rdparty/taglib)
include(core/audiofiles.pri)

# Sailplay SDK v1 (provider side, copied from Sailplay - see
# sailplay-sdk/README.md): Sailcast in the car with Sailplay
include(sailplay-sdk/sailplay-sdk.pri)

SOURCES += src/harbour-sailcast.cpp \
    src/appcore.cpp \
    src/applog.cpp \
    src/artcomposer.cpp \
    src/episodelistmodel.cpp \
    src/imagecache.cpp \
    src/overviewimage.cpp \
    src/podcastlistmodel.cpp \
    src/sailplaybridge.cpp \
    src/secretstore.cpp \
    src/stallwatch.cpp \
    src/transcriptmodel.cpp

HEADERS += \
    src/appcore.h \
    src/applog.h \
    src/artcomposer.h \
    src/episodelistmodel.h \
    src/imagecache.h \
    src/overviewimage.h \
    src/imagefingerprint.h \
    src/networkaccess.h \
    src/podcastlistmodel.h \
    src/sailplaybridge.h \
    src/rowlistmodel.h \
    src/secretstore.h \
    src/stallwatch.h \
    src/transcriptmodel.h

# (347) The changelog, shown by version on the About page
changelog.files = CHANGELOG.md CHANGELOG.de.md CHANGELOG.fr.md
changelog.path = /usr/share/$${TARGET}
INSTALLS += changelog

# Listed only so that Qt Creator shows them in the project tree.
# Installation is handled by CONFIG += sailfishapp (the whole qml/ folder).
OTHER_FILES += rpm/harbour-sailcast.spec \
    sailplay-sdk/README.md \
    podcastindex.pri.example \
    3rdparty/taglib/README.md \
    tools/symvercheck.py \
    harbour-sailcast.desktop \
    qml/harbour-sailcast.qml \
    qml/CountdownPopup.qml \
    qml/SelectionBar.qml \
    qml/SelectionState.qml \
    qml/SelectionMark.qml \
    qml/BookmarkPanel.qml \
    qml/ChapterList.qml \
    qml/CoverImage.qml \
    qml/DiscoverRow.qml \
    qml/NewEpisodeRow.qml \
    qml/StatTiles.qml \
    qml/pages/CoverViewerPage.qml \
    qml/Chip.qml \
    qml/EpisodeArt.qml \
    qml/EpisodeDelegate.qml \
    qml/EpisodeMenu.qml \
    qml/SortArrows.qml \
    qml/MessageBanner.qml \
    qml/MoveSection.qml \
    qml/NameValueRow.qml \
    qml/MprisIntegration.qml \
    qml/MprisOthers.qml \
    qml/PlayerBar.qml \
    qml/PlayerPanel.qml \
    qml/NewDot.qml \
    qml/PodcastMenu.qml \
    qml/PlayerController.qml \
    qml/SeekBar.qml \
    qml/VideoView.qml \
    qml/MovingVideo.qml \
    qml/VideoIcon.qml \
    qml/pages/MarkAllPlayedDialog.qml \
    qml/pages/SharePodcastPage.qml \
    qml/pages/AppImportPage.qml \
    qml/pages/OtherAppsPage.qml \
    qml/ImportFilesSection.qml \
    qml/ExportLanguageBox.qml \
    qml/ExportResult.qml \
    qml/pages/ExportFileDialog.qml \
    qml/pages/OpmlOpenDialog.qml \
    qml/ActionPill.qml \
    qml/YearLine.qml \
    qml/ScrollKeeper.qml \
    qml/CardMissingNotice.qml \
    qml/VanishedNotice.qml \
    qml/FoldHeader.qml \
    qml/PageArrow.qml \
    qml/TasksBlock.qml \
    qml/DownloadsMenuItem.qml \
    qml/HoldNameBubble.qml \
    qml/PlaylistIcon.qml \
    qml/BookmarkIcon.qml \
    qml/TranscriptEntry.qml \
    qml/TranscriptTaskProgress.qml \
    qml/TranscriptIcon.qml \
    qml/HeartIcon.qml \
    qml/BookmarkList.qml \
    qml/FolderHeader.qml \
    qml/SavedMenuItem.qml \
    qml/RingNeighbours.qml \
    qml/FolderLegend.qml \
    qml/PlayerTabs.qml \
    qml/SkipButton.qml \
    qml/SleepBadge.qml \
    qml/SleepTimer.qml \
    qml/TimeFormat.js \
    qml/images/cover-sleep.png \
    qml/images/cover-bookmark.png \
    qml/images/icon-pin.svg \
    qml/images/icon-folder.svg \
    qml/cover/CoverPage.qml \
    qml/pages/AddPodcastDialog.qml \
    qml/pages/ArchiveDialog.qml \
    qml/pages/ArchiveFoldersPage.qml \
    qml/pages/ContinueListeningPage.qml \
    qml/pages/DownloadsPage.qml \
    qml/pages/EpisodePage.qml \
    qml/pages/EpisodesPage.qml \
    qml/pages/FeedLoginDialog.qml \
    qml/pages/HomePage.qml \
    qml/pages/ImportExportItem.qml \
    qml/pages/GpodderFilesPage.qml \
    qml/pages/GpodderFolderPicker.qml \
    qml/pages/ImportExportPage.qml \
    qml/pages/HtmlExportPage.qml \
    qml/pages/MobileDataDialog.qml \
    qml/pages/PasswordDialog.qml \
    qml/pages/PlaylistPage.qml \
    qml/pages/PodcastsMenu.qml \
    qml/pages/PodcastsPage.qml \
    qml/pages/SearchPage.qml \
    qml/pages/InterestsPage.qml \
    qml/pages/SimilarPage.qml \
    qml/pages/TranscriptFileDialog.qml \
    qml/pages/TranscriptLoadPage.qml \
    qml/pages/TranscriptPage.qml \
    qml/pages/DownloadAllDialog.qml \
    qml/pages/DownloadUnplayedDialog.qml \
    qml/pages/SortPlaylistPage.qml \
    qml/pages/SortDownloadsPage.qml \
    qml/pages/SortStoragePage.qml \
    qml/pages/MarkPlayedDialog.qml \
    qml/pages/CategoriesPage.qml \
    qml/pages/CategoryPage.qml \
    qml/pages/LanguagesPage.qml \
    qml/pages/InterestsCategoriesPage.qml \
    qml/pages/KeywordDialog.qml \
    qml/pages/LocalSearchPage.qml \
    qml/pages/LogPage.qml \
    qml/pages/FailedPodcastsPage.qml \
    qml/pages/SettingsPage.qml \
    qml/pages/SettingsGeneralPage.qml \
    qml/pages/SettingsSyncPage.qml \
    qml/pages/SettingsPlaybackPage.qml \
    qml/pages/SettingsDownloadsPage.qml \
    qml/pages/SettingsBackupPage.qml \
    qml/pages/RestoreBackupPage.qml \
    qml/pages/RestoreBackupDialog.qml \
    qml/SettingsEntry.qml \
    qml/pages/FolderNameDialog.qml \
    qml/pages/FavoriteFolderChoicePage.qml \
    qml/pages/ListChoicePage.qml \
    qml/pages/ListDeleteDialog.qml \
    qml/pages/ListNameDialog.qml \
    qml/pages/ListRulePreviewPage.qml \
    qml/pages/ListRulesDialog.qml \
    qml/pages/ListRuleSourcesPage.qml \
    qml/pages/ListsPage.qml \
    qml/pages/FavoriteFolderDeleteDialog.qml \
    qml/pages/FavoriteFoldersPage.qml \
    qml/pages/FolderPickerDialog.qml \
    qml/pages/FolderChoicePage.qml \
    qml/pages/FolderSelectPage.qml \
    qml/pages/StatsHiddenPage.qml \
    qml/pages/DownloadFilterPage.qml \
    qml/pages/NewHiddenPage.qml \
    qml/pages/NextcloudCleanPage.qml \
    qml/pages/HtmlExportPodcastsPage.qml \
    qml/pages/FolderPodcastsPage.qml \
    qml/pages/PodcastChoiceDialog.qml \
    qml/pages/ShareChoicePage.qml \
    qml/pages/MoveConfirmDialog.qml \
    qml/pages/MovePhonePage.qml \
    qml/MoveStep.qml \
    qml/NextcloudTransfer.qml \
    qml/RestoreRunning.qml \
    qml/pages/KeepConfirmDialog.qml \
    qml/pages/MoveAllDownloadsDialog.qml \
    qml/pages/CardBackDialog.qml \
    qml/pages/CardClearDialog.qml \
    qml/pages/ChangeCardPage.qml \
    qml/CardMoveProgress.qml \
    qml/LocalKindBox.qml \
    qml/TranscriptMarksLine.qml \
    qml/pages/MoveDownloadsDialog.qml \
    qml/pages/FolderDeleteDialog.qml \
    qml/pages/UnsubscribeDialog.qml \
    qml/pages/StoragePage.qml \
    qml/pages/AutoDeleteInfoPage.qml \
    qml/pages/NewCardDialog.qml \
    qml/pages/GpodderDeviceDialog.qml \
    qml/pages/SavedPage.qml \
    qml/pages/RestoreResultPage.qml \
    qml/pages/SavedExportPage.qml \
    qml/pages/StatisticsPage.qml \
    qml/pages/BookmarkNoteDialog.qml \
    qml/pages/AddLocalFolderDialog.qml \
    qml/pages/BookPage.qml \
    qml/pages/BookSettingsPage.qml \
    qml/pages/LocalFolderPicker.qml \
    qml/FolderSection.qml \
    qml/GetStarted.qml \
    qml/OnceHint.qml \
    qml/RingHint.qml \
    qml/FolderComboBox.qml \
    qml/PodcastTile.qml \
    qml/PodcastRowItem.qml \
    qml/pages/AboutPage.qml \
    qml/ToolbarButton.qml \
    qml/pages/PodcastFilesPage.qml \
    qml/pages/PodcastSettingsPage.qml \
    translations/*.ts

# Install the app icons in the four sizes Sailfish OS expects
icon86.files = icons/86x86/harbour-sailcast.png
icon86.path = /usr/share/icons/hicolor/86x86/apps
icon108.files = icons/108x108/harbour-sailcast.png
icon108.path = /usr/share/icons/hicolor/108x108/apps
icon128.files = icons/128x128/harbour-sailcast.png
icon128.path = /usr/share/icons/hicolor/128x128/apps
icon172.files = icons/172x172/harbour-sailcast.png
icon172.path = /usr/share/icons/hicolor/172x172/apps

INSTALLS += icon86 icon108 icon128 icon172

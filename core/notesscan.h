// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOTESSCAN_H
#define NOTESSCAN_H

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QTimer>

#include "database.h"

// (1.7) Chapters from the show notes for the episodes already in the
// library: at the start of the app (the query `notes_checked < RulesVersion`
// finds nothing once everything is parsed, so a start costs a few ms), after
// an import, in small slices in the GUI
// thread (the app has one database connection, see BACKGROUND-WORK-DESIGN).
// Episodes that arrive with a feed update are parsed by the feed worker and
// are not part of this. Nothing is loaded from the network; the slices write
// in one short transaction each and leave a UI frame in between.
class NotesScan : public QObject
{
    Q_OBJECT

public:
    explicit NotesScan(Database *database, QObject *parent = nullptr);

    // Starts over from the first episode (also while it runs: after an import
    // the ids are those of a new database); finds only what is not parsed yet
    void start();
    bool running() const { return m_running; }

signals:
    // `found` = episodes that got chapters, `scanned` = episodes looked at;
    // emitted at the end and every few slices so lists can show the counts
    void progress(int scanned, int found);
    void finished(int scanned, int found);

private slots:
    void slice();

private:
    Database *m_database;
    QTimer m_timer;
    QElapsedTimer m_elapsed;
    bool m_running = false;
    qint64 m_after = 0;
    QList<Database::NotesScanRow> m_pending;   // read, not parsed yet (the slice budget)
    int m_scanned = 0;
    int m_found = 0;
    int m_slices = 0;
    int m_longestMs = 0;
};

#endif // NOTESSCAN_H

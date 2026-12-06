// SPDX-License-Identifier: GPL-3.0-or-later
#include "notesscan.h"

#include <QDebug>

#include "database.h"
#include "shownoteschapters.h"

namespace {
const int SliceBudgetMs = 8;    // parsing time per slice, then the GUI gets a frame
const int RowsPerRead = 40;
}

NotesScan::NotesScan(Database *database, QObject *parent)
    : QObject(parent)
    , m_database(database)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(4);
    connect(&m_timer, SIGNAL(timeout()), this, SLOT(slice()));
}

void NotesScan::start()
{
    if (!m_database || !m_database->isOpen()) {
        return;
    }
    m_after = 0;
    m_pending.clear();
    if (m_running) {
        return;     // the next slice goes on from the first episode
    }
    m_running = true;
    m_scanned = 0;
    m_found = 0;
    m_slices = 0;
    m_longestMs = 0;
    m_elapsed.start();
    m_timer.start();
}

void NotesScan::slice()
{
    if (!m_running) {
        return;
    }
    QElapsedTimer sliceClock;
    sliceClock.start();
    if (m_pending.isEmpty()) {
        bool ok = false;
        m_pending = m_database->episodesForNotesScan(m_after, RowsPerRead, &ok);
        if (!ok) {
            m_running = false;      // a failed query is no "done": the next start tries again
            qWarning("[NotesScan] the query failed - stopped");
            return;
        }
    }
    if (m_pending.isEmpty()) {
        m_running = false;
        qInfo("[NotesScan] done: %d episodes looked at, %d with chapters from the show notes, "
              "%d slices (longest %d ms), %lld ms in all",
              m_scanned, m_found, m_slices, m_longestMs, (long long)m_elapsed.elapsed());
        emit finished(m_scanned, m_found);
        return;
    }
    QList<Database::NotesScanResult> results;
    while (!m_pending.isEmpty()) {
        // at least one row per slice, else the time budget
        if (!results.isEmpty() && sliceClock.elapsed() >= SliceBudgetMs) {
            break;
        }
        const Database::NotesScanRow row = m_pending.takeFirst();
        Database::NotesScanResult result;
        result.episodeId = row.id;
        result.chapters = ShownotesChapters::parseEpisode(row.description, row.descriptionHtml, row.duration);
        results.append(result);
        m_after = row.id;
    }
    m_found += m_database->applyNotesChapters(results);
    m_scanned += results.size();
    ++m_slices;
    m_longestMs = qMax(m_longestMs, int(sliceClock.elapsed()));
    if (m_slices % 25 == 0) {
        emit progress(m_scanned, m_found);
    }
    m_timer.start();
}

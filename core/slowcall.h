// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SLOWCALL_H
#define SLOWCALL_H

#include <QElapsedTimer>
#include <QtGlobal>

// (489) A log line when a step in the interface thread took long - for the places that may still
// ask the memory card there
class SlowCall
{
public:
    explicit SlowCall(const char *what, int limitMs = 300) : m_what(what), m_limit(limitMs) { m_clock.start(); }
    ~SlowCall()
    {
        if (m_clock.elapsed() >= m_limit) {
            qInfo("Slow: %s took %lld ms (interface thread)", m_what, (long long)m_clock.elapsed());
        }
    }
private:
    const char *m_what;
    int m_limit;
    QElapsedTimer m_clock;
};

#endif // SLOWCALL_H

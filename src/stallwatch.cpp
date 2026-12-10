// SPDX-License-Identifier: GPL-3.0-or-later
#include "stallwatch.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#include <QTimer>
#include <QtGlobal>

#include <atomic>
#include <chrono>
#include <thread>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <execinfo.h>
#define STALLWATCH_BACKTRACE 1
#endif

namespace {

std::atomic<unsigned> s_beat(0);
int s_fd = -1;                  // file for the stack of the signal handler
pthread_t s_guiThread;
QByteArray s_path;

#ifdef STALLWATCH_BACKTRACE
// In the GUI thread. Only calls that are meant for this (write, backtrace
// after it has been used once, backtrace_symbols_fd)
void onSignal(int)
{
    const int saved = errno;
    void *frames[48];
    const int count = backtrace(frames, 48);
    backtrace_symbols_fd(frames, count, s_fd);
    errno = saved;
}
#endif

void logStack(int stalledSeconds)
{
    qWarning("STALL the GUI thread has not answered for %d s - its stack:", stalledSeconds);
    const int fd = ::open(s_path.constData(), O_RDONLY);
    if (fd < 0) {
        return;
    }
    char buffer[8192];
    const ssize_t size = ::read(fd, buffer, sizeof buffer - 1);
    ::close(fd);
    if (size <= 0) {
        qWarning("STALL (no stack: the thread did not answer the signal)");
        return;
    }
    buffer[size] = 0;
    const QList<QByteArray> lines = QByteArray(buffer, int(size)).split('\n');
    // (431) One message: the log rotates between messages, and a stack written
    // line by line was cut in two (frames 0-30 were lost once)
    QByteArray text;
    int number = 0;
    for (int i = 0; i < lines.size(); ++i) {
        if (!lines.at(i).trimmed().isEmpty()) {
            text += "\nSTALL #" + QByteArray::number(number++) + " " + lines.at(i);
        }
    }
    qWarning("STALL stack of %d frames:%s", number, text.constData());
}

void watch()
{
    typedef std::chrono::steady_clock Clock;     // CLOCK_MONOTONIC: stands still while the phone sleeps
    const int steps[3] = {10, 20, 40};
    unsigned lastBeat = s_beat.load();
    Clock::time_point lastChange = Clock::now();
    int dumps = 0;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        const unsigned beat = s_beat.load();
        const Clock::time_point now = Clock::now();
        if (beat != lastBeat) {
            if (dumps > 0) {
                qWarning("STALL the GUI thread answers again after %d s",
                         int(std::chrono::duration_cast<std::chrono::seconds>(now - lastChange).count()));
            }
            lastBeat = beat;
            lastChange = now;
            dumps = 0;
            continue;
        }
        const int stalled = int(std::chrono::duration_cast<std::chrono::seconds>(now - lastChange).count());
        if (dumps < 3 && stalled >= steps[dumps]) {
            ++dumps;
#ifdef STALLWATCH_BACKTRACE
            if (s_fd >= 0 && ::ftruncate(s_fd, 0) == 0 && ::lseek(s_fd, 0, SEEK_SET) == 0
                    && pthread_kill(s_guiThread, SIGUSR2) == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(700));
                logStack(stalled);
                continue;
            }
#endif
            qWarning("STALL the GUI thread has not answered for %d s", stalled);
        }
    }
}

} // namespace

namespace StallWatch {

void install()
{
    if (qgetenv("SAILCAST_NO_STALLWATCH") == "1") {
        return;
    }
#ifdef STALLWATCH_BACKTRACE
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    s_path = QDir(dir).filePath(QStringLiteral("stall.txt")).toLocal8Bit();
    s_fd = ::open(s_path.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (s_fd >= 0) {
        // The first call may load a library (allocates): not in the handler
        void *frames[4];
        backtrace(frames, 4);
        struct sigaction action;
        sigemptyset(&action.sa_mask);
        action.sa_handler = onSignal;
        action.sa_flags = SA_RESTART;
        if (sigaction(SIGUSR2, &action, nullptr) != 0) {
            ::close(s_fd);
            s_fd = -1;
        }
    }
#endif
    s_guiThread = pthread_self();
    QTimer *beat = new QTimer(QCoreApplication::instance());
    beat->setInterval(2000);
    QObject::connect(beat, &QTimer::timeout, beat, []() { ++s_beat; });
    beat->start();
    std::thread(watch).detach();
    qInfo("StallWatch: on (stack in the log when the GUI thread stands for 10 s)");
}

} // namespace StallWatch

// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef STALLWATCH_H
#define STALLWATCH_H

// (428) Finds out where the GUI thread is when it stops answering. The 1.7
// log shows a freeze while archiving a podcast (GUI thread at full CPU for
// minutes, nothing in the log) that gdb cannot be used for on the phone.
// A beat in the GUI thread (every 2 s) is watched by a thread of its
// own; when it stays away for 10 s the GUI thread gets a signal and writes
// its call stack (backtrace) into the log as "STALL" lines; again after
// 20 s and 40 s of the same stall, and one line when it answers again.
// Nothing else changes: no work for the GUI thread besides the beat.
namespace StallWatch {

// Call once in the GUI thread, after AppLog::install; only if the log is on
void install();

} // namespace StallWatch

#endif // STALLWATCH_H

// SPDX-License-Identifier: GPL-3.0-or-later
.pragma library

// Formatting of durations and dates for the lists and the player.
// Texts are translated by the calling QML file (qsTr does not work in a
// .pragma library), so the functions take the translated patterns.

// 3725 -> "1:02:05", 125 -> "2:05"
function clock(seconds) {
    if (seconds === undefined || seconds < 0) {
        return "--:--"
    }
    seconds = Math.floor(seconds)
    var h = Math.floor(seconds / 3600)
    var m = Math.floor(seconds / 60) % 60
    var s = seconds % 60
    var mm = (h > 0 && m < 10 ? "0" : "") + m
    var ss = (s < 10 ? "0" : "") + s
    return (h > 0 ? h + ":" : "") + mm + ":" + ss
}

// Rough length: 3725 -> "1 h 2 min", 1500 -> "25 min", 40 -> "1 min".
// hourPattern e.g. "%1 h %2 min", minutePattern "%1 min"
function length(seconds, hourPattern, minutePattern) {
    if (seconds === undefined || seconds <= 0) {
        return ""
    }
    var minutes = Math.max(1, Math.round(seconds / 60))
    // (426) No-break spaces: "2 h 12 | min" did not break inside a value
    if (minutes >= 60) {
        return hourPattern.arg(Math.floor(minutes / 60)).arg(minutes % 60).replace(/ /g, "\u00a0")
    }
    return minutePattern.arg(minutes).replace(/ /g, "\u00a0")
}

// Date of publication: "today", "yesterday", weekday within a week,
// else the short date of the locale
function day(ms, today, yesterday) {
    if (!ms || ms <= 0) {
        return ""
    }
    var date = new Date(ms)
    var now = new Date()
    var startOfToday = new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime()
    // (333, code review) Midnights from the calendar, not "minus 24 h": on
    // the days after a change of the clock a day has 23 or 25 hours
    var startOfYesterday = new Date(now.getFullYear(), now.getMonth(), now.getDate() - 1).getTime()
    var startOfWeek = new Date(now.getFullYear(), now.getMonth(), now.getDate() - 6).getTime()
    if (ms >= startOfToday) {
        return today
    }
    if (ms >= startOfYesterday) {
        return yesterday
    }
    if (ms >= startOfWeek) {
        return Qt.formatDate(date, "dddd")
    }
    return shortDate(ms)
}

// (426) One short date everywhere: "9 Dec" within this year, "9 Dec 2025"
// before. The patterns are translated ("d. MMM" in German); the main
// window passes them once at the start
var _datePattern = "d MMM"
var _datePatternYear = "d MMM yyyy"
function setDatePatterns(withoutYear, withYear) {
    _datePattern = withoutYear
    _datePatternYear = withYear
}
function shortDate(ms) {
    if (!ms || ms <= 0) {
        return ""
    }
    var date = new Date(ms)
    return Qt.formatDate(date, date.getFullYear() === new Date().getFullYear() ? _datePattern : _datePatternYear)
}

// (426) Time of day from minutes since midnight, in the format of the
// system (12 h or 24 h); the space before AM/PM does not break
function clockOfDay(minutes) {
    var text = Qt.formatTime(new Date(2000, 0, 1, Math.floor(minutes / 60), minutes % 60), Qt.DefaultLocaleShortDate)
    return text.replace(/ /g, "\u00a0")
}

// File size: 734003200 -> "700 MB", 4724464025 -> "4,4 GB" (decimal
// separator of the locale). Patterns e.g. "%1 MB", "%1 GB"
// (427) With a no-break space between number and unit: a pill broke
// "69 | MB" at the largest font
function size(bytes, megabytePattern, gigabytePattern) {
    if (bytes === undefined || bytes <= 0) {
        return megabytePattern.arg(0).replace(/ /g, "\u00a0")
    }
    var mb = bytes / (1024 * 1024)
    if (mb >= 1024) {
        return gigabytePattern.arg(Number(mb / 1024).toLocaleString(Qt.locale(), "f", 1)).replace(/ /g, "\u00a0")
    }
    return megabytePattern.arg(Math.max(1, Math.round(mb))).replace(/ /g, "\u00a0")
}

// (428) A count with the thousands separator of the locale ("7763" ->
// "7,763" / "7.763" / "7 763"); `text` is the translated plural text with
// the number in it ("7763 episodes"), `n` the number
function grouped(text, n) {
    if (!(n >= 1000)) {
        return text
    }
    return text.replace(String(n), Number(n).toLocaleString(Qt.locale(), "f", 0).replace(/ /g, "\u00a0"))
}

// (398) Free space in the Downloads tile: from 10 GB without decimals
// ("185 GB", "6.9 GB"). (416, test W9) Number and unit with a no-break
// space (U+00A0): "Karte 6,2 | GB" broke between them
function sizeShort(bytes, megabytePattern, gigabytePattern) {
    var gb = (bytes || 0) / (1024 * 1024 * 1024)
    var text = gb >= 10 ? gigabytePattern.arg(Number(Math.floor(gb)).toLocaleString(Qt.locale(), "f", 0))
                        : size(bytes, megabytePattern, gigabytePattern)
    return text.replace(/ /g, "\u00a0")
}

// (256) Time stamps in show notes ("12:34", "1:02:03") as links
// "sailcast-seek:<seconds>" - outside links, not after "Uhr"/"h"/"am"/"pm",
// not past the length (lengthSeconds; 0 = unknown). From the episode page
// (53), shared with the Notes tab of the player.
function linkTimestamps(html, lengthSeconds) {
    var parts = ("" + (html || "")).split(/(<[^>]*>)/)
    var inLink = false
    var length = lengthSeconds > 0 ? lengthSeconds : 24 * 3600
    for (var i = 0; i < parts.length; i++) {
        var part = parts[i]
        if (part.charAt(0) === "<") {
            if (/^<a[\s>]/i.test(part)) {
                inLink = true
            } else if (/^<\/a\s*>/i.test(part)) {
                inLink = false
            }
            continue
        }
        if (inLink) {
            continue
        }
        parts[i] = part.replace(/\b(?:(\d{1,2}):)?([0-5]?\d):([0-5]\d)\b(?!\s*(Uhr|h\b|o'clock|am\b|pm\b))/gi, function(match, h, m, s) {
            var seconds = (h ? parseInt(h, 10) * 3600 : 0) + parseInt(m, 10) * 60 + parseInt(s, 10)
            if (seconds > length) {
                return match
            }
            return "<a href=\"sailcast-seek:" + seconds + "\">" + match + "</a>"
        })
    }
    return parts.join("")
}

// (412) One rule for dates with a time everywhere: "today 19:19",
// "yesterday 08:12", "Monday 21:05" within the last week, older ones only
// the date. The caller passes the translated words.
function dateTime(ms, today, yesterday, never) {
    if (!(ms > 0)) {
        return never
    }
    var now = new Date()
    var startOfWeek = new Date(now.getFullYear(), now.getMonth(), now.getDate() - 6).getTime()
    var label = day(ms, today, yesterday)
    // (426) "today, 7:20 AM": comma, and the time stays in one piece
    return ms >= startOfWeek ? label + ",\u00a0" + Qt.formatTime(new Date(ms), Qt.DefaultLocaleShortDate).replace(/ /g, "\u00a0") : label
}

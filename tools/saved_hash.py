#!/usr/bin/env python3
"""Hashes for the Sailcast "saved" text file (see SAVED-FORMAT.md).

Usage:
  saved_hash.py feed  <feed address>
  saved_hash.py guid  <episode GUID>
  saved_hash.py media <media address>
  saved_hash.py ep --feed URL [--guid GUID] [--media URL] [--published YYYY-MM-DD]
                   [--fav UNIXTIME] [--bm UNIXTIME] [--moved]
      prints the whole <!-- sailcast:ep ... --> line

The functions mirror core/savedtext.cpp and Database::feedKey (a test in
tests/datatest compares them with the app).
"""
import argparse
import hashlib
import sys

_PLAIN = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~=:@,;!$'()*")


def strip_userinfo(url):
    scheme = url.find("://")
    if scheme < 0:
        return url
    start = scheme + 3
    end = len(url)
    for i in range(start, len(url)):
        if url[i] in "/?#":
            end = i
            break
    at = url[start:end].rfind("@")
    if at < 0:
        return url
    return url[:start] + url[start + at + 1:]


def feed_key(url):
    text = url.strip()
    if not text:
        return ""
    low = text.lower()
    if low.startswith("feed://"):
        text = text[7:]
    elif low.startswith("feed:"):
        text = text[5:]
        scheme = text.find("://")
        if scheme > 0:
            text = text[scheme + 3:]
    else:
        scheme = text.find("://")
        if 0 < scheme < 10:
            text = text[scheme + 3:]
    out = []
    i = 0
    while i < len(text):
        c = text[i]
        if c == "%" and i + 2 < len(text):
            try:
                value = int(text[i + 1:i + 3], 16)
            except ValueError:
                value = None
            if value is not None:
                d = chr(value)
                out.append(d if d in _PLAIN else "%" + text[i + 1:i + 3].upper())
                i += 3
                continue
        out.append(c)
        i += 1
    joined = "".join(out)
    query = joined.find("?")
    path = joined[:query] if query >= 0 else joined
    tail = joined[query:] if query >= 0 else ""
    while path.endswith("/") and len(path) > 1:
        path = path[:-1]
    return (path + tail).lower()


def hash16(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()[:16]


def feed_hash(url):
    key = feed_key(strip_userinfo(url.strip()))
    return hash16(key) if key else ""


def guid_hash(guid):
    g = guid.strip()
    return hash16(g) if g else ""


def media_hash(url):
    u = url.strip()
    for mark in "#?":
        cut = u.find(mark)
        if cut >= 0:
            u = u[:cut]
    key = feed_key(strip_userinfo(u))
    return hash16(key) if key else ""


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("feed", "guid", "media"):
        sub.add_parser(name).add_argument("value")
    ep = sub.add_parser("ep")
    ep.add_argument("--feed")
    ep.add_argument("--guid")
    ep.add_argument("--media")
    ep.add_argument("--published")
    ep.add_argument("--fav", type=int)
    ep.add_argument("--bm", type=int)
    ep.add_argument("--moved", action="store_true")
    a = ap.parse_args(argv)
    if a.cmd == "feed":
        print(feed_hash(a.value))
    elif a.cmd == "guid":
        print(guid_hash(a.value))
    elif a.cmd == "media":
        print(media_hash(a.value))
    else:
        keys = []
        for tag, value in (("f", feed_hash(a.feed) if a.feed else ""), ("g", guid_hash(a.guid) if a.guid else ""),
                           ("m", media_hash(a.media) if a.media else "")):
            if value:
                keys.append("%s=%s" % (tag, value))
        if not keys:
            ap.error("at least one of --feed, --guid, --media must give a hash")
        if a.published:
            keys.append("p=" + a.published)
        if a.fav:
            keys.append("fav=%d" % a.fav)
        if a.bm:
            keys.append("bm=%d" % a.bm)
        if a.moved:
            keys.append("mv=1")
        print("<!-- sailcast:ep %s -->" % " ".join(keys))


if __name__ == "__main__":
    main(sys.argv[1:])

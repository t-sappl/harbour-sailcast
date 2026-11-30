#!/usr/bin/env python3
# (364) CHANGELOG.md and CHANGELOG.de.md must match: same versions with the
# same dates, and per version the same number of headings and bullets
# (the app shows the German text per version, falling back to English).
import re, sys, os
root = sys.argv[1] if len(sys.argv) > 1 else '.'
def parse(name):
    out, cur = {}, None
    for line in open(os.path.join(root, name), encoding='utf-8'):
        m = re.match(r'^## (\S+) \((\d{4}-\d{2}-\d{2})\)', line)
        if m:
            cur = m.group(1); out[cur] = {'date': m.group(2), 'h': 0, 'item': 0, 'sub': 0, 'order': len(out)}
            continue
        if cur is None: continue
        if line.startswith('### '): out[cur]['h'] += 1
        elif line.startswith('- '): out[cur]['item'] += 1
        elif re.match(r'^ {2,}- ', line): out[cur]['sub'] += 1
    return out
en, de = parse('CHANGELOG.md'), parse('CHANGELOG.de.md')
problems = 0
for v, e in en.items():
    d = de.get(v)
    if not d:
        print('missing in German: %s' % v); problems += 1; continue
    for k in ('date', 'h', 'item', 'sub', 'order'):
        if e[k] != d[k]:
            print('%s: %s differs (en %s, de %s)' % (v, k, e[k], d[k])); problems += 1
for v in de:
    if v not in en:
        print('only in German: %s' % v); problems += 1
# (Thomas 29 Nov) CHANGELOG.fr.md from 1.6 on: older versions may be missing
# (shown in English); every version in it must match the English one
if os.path.exists(os.path.join(root, 'CHANGELOG.fr.md')):
    fr = parse('CHANGELOG.fr.md')
    for v, f in fr.items():
        e = en.get(v)
        if not e:
            print('only in French: %s' % v); problems += 1; continue
        for k in ('date', 'h', 'item', 'sub'):
            if e[k] != f[k]:
                print('%s: %s differs (en %s, fr %s)' % (v, k, e[k], f[k])); problems += 1
    newest = min(en, key=lambda v: en[v]['order']) if en else None
    if newest and newest not in fr and not newest.startswith('1.5') and not newest.startswith('1.4'):
        print('missing in French: %s (newest version)' % newest); problems += 1
print('%d problems' % problems)
sys.exit(1 if problems else 0)

import re, os, sys, glob, json
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape
# usage: gen_ts.py <root> [extra.json] [--lang de|fr] [--seed other.ts]
args = [a for a in sys.argv[1:] if a != '--dump-missing']
lang = 'de'
seed = None
if '--lang' in args:
    i = args.index('--lang'); lang = args[i + 1]; del args[i:i + 2]
if '--seed' in args:
    i = args.index('--seed'); seed = args[i + 1]; del args[i:i + 2]
root = args[0]
ts = os.path.join(root, 'translations/harbour-sailcast-%s.ts' % lang)
extra = json.load(open(args[1], encoding='utf-8')) if len(args) > 1 else {}
# existing translations by source (any context), plus by (context, source)
known = {}
known_in = {}
for path in [p for p in (seed, ts) if p and os.path.exists(p)]:
    t = ET.parse(path)
    for ctx in t.getroot().findall('context'):
        for m in ctx.findall('message'):
            src = m.find('source').text
            tr = m.find('translation')
            if tr is None or tr.get('type') in ('unfinished', 'obsolete', 'vanished'):
                continue
            nf = tr.findall('numerusform')
            val = [n.text for n in nf] if nf else tr.text
            if not val or (isinstance(val, list) and not all(val)):
                continue
            known[src] = val
            known_in[(ctx.find('name').text, src)] = val
known.update(extra)
strpat = r'"((?:[^"\\]|\\.)*)"'
call = re.compile(r'\b(qsTr|tr|xr)\(\s*' + strpat + r'(\s*,\s*' + strpat + r'\s*,)?')
def unq(s): return s.encode().decode('unicode_escape').encode('latin1').decode('utf-8')
contexts = {}
files = sorted(glob.glob(root + '/qml/**/*.qml', recursive=True)) + [root + '/src/appcore.cpp', root + '/src/sailplaybridge.cpp', root + '/src/episodelistmodel.cpp']
# (410) episodelistmodel.cpp was never read: "Season %1" etc. stayed English
CPP_CTX = {'sailplaybridge.cpp': 'SailplayBridge', 'episodelistmodel.cpp': 'EpisodeListModel'}
for f in files:
    ctx = CPP_CTX.get(os.path.basename(f), 'AppCore') if f.endswith('.cpp') else os.path.splitext(os.path.basename(f))[0]
    text = open(f, encoding='utf-8').read()
    for m in call.finditer(text):
        # (454) xr() = tr() in the language of an export
        if f.endswith('.cpp') and m.group(1) not in ('tr', 'xr'): continue
        if f.endswith('.qml') and m.group(1) != 'qsTr': continue
        src = unq(m.group(2))
        numerus = m.group(3) is not None
        lst = contexts.setdefault(ctx, [])
        if not any(s == src for s, _ in lst):
            lst.append((src, numerus))
missing = []
out = ['<?xml version="1.0" encoding="utf-8"?>', '<!DOCTYPE TS>', '<TS version="2.1" language="%s">' % lang]
for ctx in sorted(contexts):
    out.append('<context>'); out.append('    <name>%s</name>' % ctx)
    for src, numerus in contexts[ctx]:
        # (478) the same source can mean two things ("from %1": a time, a podcast)
        tr = extra.get(src) or known_in.get((ctx, src)) or known.get(src)
        if tr is None: missing.append((ctx, src)); tr = [] if numerus else ''
        if numerus:
            if isinstance(tr, str): tr = [tr, tr]
            out.append('    <message numerus="yes">'); out.append('        <source>%s</source>' % escape(src))
            out.append('        <translation>')
            for n in tr: out.append('            <numerusform>%s</numerusform>' % escape(n))
            out.append('        </translation>'); out.append('    </message>')
        else:
            if isinstance(tr, list): tr = tr[-1]
            out.append('    <message>'); out.append('        <source>%s</source>' % escape(src))
            out.append('        <translation>%s</translation>' % escape(tr)); out.append('    </message>')
    out.append('</context>')
out.append('</TS>')
if missing:
    print('MISSING:'); [print(' ', c, '|', s) for c, s in missing]
    if '--dump-missing' in sys.argv:
        json.dump({s: '' for c, s in missing}, open('/tmp/missing_%s.json' % lang, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
else:
    open(ts, 'w', encoding='utf-8').write('\n'.join(out) + '\n')
    print('written', sum(len(v) for v in contexts.values()), 'messages')

# (248) English plural forms: no English translation exists, so Qt showed
# "1 episodes". harbour-sailcast-en.ts holds only the messages with a count
# (singular from tools/plurals_en.json, plural = the source); all other
# texts stay the source text.
if lang != 'de':
    sys.exit(0)
plurals_path = os.path.join(root, 'tools/plurals_en.json')
plurals = json.load(open(plurals_path, encoding='utf-8'))
missing_en = []
en = ['<?xml version="1.0" encoding="utf-8"?>', '<!DOCTYPE TS>', '<TS version="2.1" language="en">']
for ctx in sorted(contexts):
    msgs = [(src, n) for src, n in contexts[ctx] if n]
    if not msgs:
        continue
    en.append('<context>'); en.append('    <name>%s</name>' % ctx)
    for src, _ in msgs:
        one = plurals.get(src)
        if one is None:
            missing_en.append((ctx, src)); one = src
        en.append('    <message numerus="yes">'); en.append('        <source>%s</source>' % escape(src))
        en.append('        <translation>')
        en.append('            <numerusform>%s</numerusform>' % escape(one))
        en.append('            <numerusform>%s</numerusform>' % escape(src))
        en.append('        </translation>'); en.append('    </message>')
    en.append('</context>')
en.append('</TS>')
if missing_en:
    print('MISSING EN SINGULAR (tools/plurals_en.json):'); [print(' ', c, '|', s) for c, s in missing_en]
elif not missing:
    open(os.path.join(root, 'translations/harbour-sailcast-en.ts'), 'w', encoding='utf-8').write('\n'.join(en) + '\n')
    print('written English plural forms:', sum(1 for l in en if 'numerus="yes"' in l))

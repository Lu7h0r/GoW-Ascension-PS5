"""trp2ucp.py <TROPHY.TRP> <NPWR id for the PS5 set, NPWRnnnnn_00> <out folder> [model TROPHY.UCP]
Turns a PS3 trophy set (the player's own game file) into a PS5 one: <out>/TROPHY.UCP and <out>/set.json (id, grade,
hidden, English name). Texts of every language the PS3 file has; pictures enlarged to the PS5's sizes. The format was read from the
console's own files (2026-12-26): big-endian header (B228C60A, 1, u64 size, u32 count, u32 0x40, u32 0, SHA-1 of the whole file with
these 20 bytes zero), 0x40-byte entries from 0x60 (name[32], u64 offset, u64 size, 16 zero bytes), data at 16-byte steps (never without padding), names sorted."""
import sys, os, re, io, json, struct, hashlib, html
from PIL import Image
LANG = {0: 'ja-JP', 1: 'en-US', 2: 'fr-FR', 3: 'es-ES', 4: 'de-DE', 5: 'it-IT', 6: 'nl-NL', 7: 'pt-PT', 8: 'ru-RU', 9: 'ko-KR', 10: 'zh-Hant',
        11: 'zh-Hans', 12: 'fi-FI', 13: 'sv-SE', 14: 'da-DK', 15: 'no-NO', 16: 'pl-PL', 17: 'pt-BR', 18: 'en-GB', 19: 'tr-TR'}

def trp_read(b):
    magic, ver, size, n, esz = struct.unpack('>IIQII', b[:24])
    assert magic == 0xDCA24D00 and size == len(b), 'not a whole TROPHY.TRP'
    out = {}
    for i in range(n):
        e = b[0x40 + i * esz:0x40 + (i + 1) * esz]
        off, sz = struct.unpack('>QQ', e[0x20:0x30]); out[e[:0x20].split(b'\0')[0].decode()] = b[off:off + sz]
    return out

def sfm(x):
    x = x.decode('utf-8'); T = []
    def el(s, tag):
        m = re.search(r'<%s[^>]*>(.*?)</%s>' % (tag, tag), s, re.S); return html.unescape(m[1]).strip() if m else ''
    for m in re.finditer(r'<trophy ([^>]*)>(.*?)</trophy>', x, re.S):
        a = dict(re.findall(r'(\w+)="([^"]*)"', m[1]))
        T.append(dict(id=int(a['id']), hidden=a.get('hidden') == 'yes', grade=a['ttype'], pid=int(a.get('pid', -1)), name=el(m[2], 'name'), detail=el(m[2], 'detail')))
    return el(x, 'title-name'), el(x, 'trophyset-version') or '01.00', T

def ucp_write(files):
    names = sorted(files); off = 0x60 + 0x40 * len(names); ent = b''; data = b''
    for n in names:
        d = files[n]; assert len(n) < 32
        ent += n.encode().ljust(32, b'\0') + struct.pack('>QQ', off + len(data), len(d)) + bytes(16)
        data += d + bytes(16 - len(d) % 16 if n != names[-1] else -len(d) % 16)   # 16 more when a file already ends on a 16-byte step
    head = lambda dig: struct.pack('>IIQIII', 0xB228C60A, 1, off + len(data), len(names), 0x40, 0) + dig + bytes(0x30)
    b = head(bytes(20)) + ent + data
    return head(hashlib.sha1(b).digest()) + ent + data

def png(b, size):
    im = Image.open(io.BytesIO(b)).convert('RGBA')
    k = min(size[0] / im.width, size[1] / im.height); im = im.resize((round(im.width * k), round(im.height * k)), Image.LANCZOS)
    c = Image.new('RGBA', size, (0, 0, 0, 0)); c.paste(im, ((size[0] - im.width) // 2, (size[1] - im.height) // 2)); o = io.BytesIO(); c.save(o, 'PNG', optimize=True); return o.getvalue()

def js(x): return json.dumps(x, ensure_ascii=False, separators=(',', ':')).encode('utf-8')

def convert(trp, npwr, tsize=(512, 512), isize=(512, 512), rev=1):
    f = trp_read(trp); title, ver, base = sfm(f['TROP.SFM']); files = {}; langs = {}
    for k in f:
        m = re.fullmatch(r'TROP_(\d\d)\.SFM', k)
        if m and int(m[1]) in LANG: langs[LANG[int(m[1])]] = sfm(f[k])
    langs.setdefault('en-US', (title, ver, base))
    conf = []
    for t in base:
        e = dict(id='%04d' % t['id'], hidden=t['hidden'], grade=t['grade'], hasReward=False)
        if t['pid'] >= 0:
            e['platinumTrophyId'] = '%04d' % t['pid']
            e['unlockCondition'] = dict(udsStatId=str(t['id']), comparator='ge', targetValue='1', progressive=False, locations=[dict(unlockType='client', platform=['PS5'])])
        conf.append(e); files['trop%04d.png' % t['id']] = png(f['TROP%03d.PNG' % t['id']], tsize)
    files['tropconf.json'] = js(dict(schemaVersion='1.00', trophyDefinitionRevision=rev, platform=['PS5'], trophyNpCommId=npwr, udsNpCommId=npwr, trophySetVersion=ver,
                                     defaultLanguage='en-US', languages=sorted(langs), trophies=conf))
    for l, (tn, _, T) in langs.items():
        assert [x['id'] for x in T] == [x['id'] for x in base], l
        files['tropmeta_%s.json' % l] = js(dict(schemaVersion='0.90', trophyDefinitionRevision=rev, trophySetVersion=ver, trophyNpCommId=npwr,
            metadata=dict(titleMetadata=dict(name=tn), trophyMetadata=[dict(id='%04d' % x['id'], name=x['name'], detail=x['detail']) for x in T])))
    files['icon0_en-US.png'] = png(f['ICON0.PNG'], isize)
    stat = [dict(statId=t['id'], definitionGroup='autoGenTrophy', sourceId='%04d' % t['id'], statName='_autoGenTrophy_%04d' % t['id'], dataType='int32', aggregation='count') for t in base if t['pid'] >= 0]
    return ucp_write(files), title, ver, base, stat

if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8'); b, title, ver, base, _ = convert(open(sys.argv[1], 'rb').read(), sys.argv[2]); os.makedirs(sys.argv[3], exist_ok=True)
    open(os.path.join(sys.argv[3], 'TROPHY.UCP'), 'wb').write(b)
    json.dump([dict(id=t['id'], grade=t['grade'], hidden=t['hidden'], name=t['name']) for t in base], open(os.path.join(sys.argv[3], 'set.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
    g = ''.join(t['grade'] for t in base); print(title, ver, len(base), 'trophies', {k: g.count(k) for k in 'PGSB'}, len(b), 'bytes')

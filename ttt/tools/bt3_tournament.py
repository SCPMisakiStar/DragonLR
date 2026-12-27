#!/usr/bin/env python3
# BT3 tournament (Dragon World Tour) as a TTT mod: mods/<mod>/Tournament (movies.txt, .fod movies, textures, texts, music, sounds),
# guide voices in Packfile/Menus/tournament_voices: English in this mod, Japanese and Latin in the voice mods (--jp, --lat)
#   --iso BT3_US.iso --iso BT3_EN.iso [--mod bt3_tournament]   one disc per language, detected from the file
import argparse, hashlib, math, multiprocessing, os, shutil, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bt3_open as b3
import bt3_hud as hud
import char_ref_bt3 as crb

BASE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
TOURS = 5
# first entries of PZS3US1 / PZS3EU1 (0-based): menu archive, brackets, invitations
ENTRIES = {'US': (450, 454, 963), 'EU': (453, 457, None)}
# movie slot -> section_texture of its pack, as the screens of BT3 bind them
MENU = '0=2_1 1=2_2 2=2_3 3=2_0 4=3_0 5=3_3 6=3_1 7=4_0 8=5_0 9=4_2 10=4_1 11=5_1 12=12_1 13=25_1 14=25_0 15=25_2 16=12_2 17=10_0 ' \
       '18=9_0 20=11_0 21=13_0 22=8_0 23=8_1 24=8_2 25=7_0 26=14_0 27=6_0 28=13_1 29=26_1 30=26_0'
INVITE = '0=17_1 1=17_0 2=16_0 3=i_1 4=i_0 5=16_1'
TITLE = '0=1_0 1=28_4 2=28_0 3=28_5 4=28_1 5=28_6 6=28_2 7=28_7 8=28_3 9=5_0 15=35_1 16=37_0 17=35_0 18=32_0 19=34_2 20=34_0 21=34_3 22=34_1 ' \
        '23=3_0 24=3_1 25=28_8 26=3_2 27=2_2 28=2_0 29=2_3 30=2_1 31=3_3 32=27_1 33=6_1 34=2_5 35=2_4 36=27_0 37=6_0'
TREE = '0=30_0 1=30_1 2=30_2 3=30_3 4=9_1 5=9_0 7=8_0 8=8_1 25=7_0'
MOVE_A = '0=11_0 2=8_0 3=8_1 5=12_0'
MOVE_B = '0=11_0 2=8_0 3=8_1 5=11_1'
VERSUS = '0=15_0 1=19_0 2=17_0 3=20_0 4=19_1 7=18_0 8=18_2 9=18_1 10=18_3 11=15_1'
GUIDE = {0: '0=43_0 1=43_1', 1: '0=43_0 1=43_3 2=43_1 3=44_0 4=44_3 5=44_1', 2: '0=43_0 1=43_3 2=43_1 3=44_0 4=44_3 5=44_1', 3: '0=43_0 1=43_1', 4: '0=43_0 1=43_3 2=43_1 3=44_0 4=44_3 5=44_1 6=45_0 7=45_3 8=45_1'}

# entrant select (mode 34): slots left out here are filled by the port (big picture, chips)
SEL_NAMES = '0=1_0 1=2_0 2=9_0 3=2_1 4=4_0 6=5_0 7=5_2 18=2_2'
SEL_GUIDE = {0: (18, '0=17_0 1=17_1'), 1: (20, '0=19_0 1=19_3 2=19_1'), 2: (22, '0=21_0 1=21_3 2=21_1'), 3: (24, '0=23_0 1=23_1'),
             4: (25, '0=26_0 1=26_3 2=26_1 6=28_0 7=28_3 8=28_1')}
PANEL = '0=11_0 1=11_0 3=9_0 4=12_1 5=12_0 6=10_3 7=3_0 8=2_1 10=10_4 11=3_1 12=16_0 13=6_1 14=6_0 15=7_0 16=8_1 17=8_2 18=8_3 19=1_0 20=1_2'

REWARD = '0=1_0 1=1_3 2=1_2 5=2_1 6=2_0 7=4_0 8=2_2 9=3_1 10=3_2 11=3_0 12=1_1'

# PZS3xx2.AFS, entry (0-based) = id - 0xD48: guide lines (Japanese, + ALT = the disc's dub; his Latin disc has English in the first set), music and jingles
AFS2 = 0xD48
VOICE, ALT, LINES = 0x85D3, 0x55C, 246
MUSIC = {'menu': 0x10B19, 'select': 0x10B1B, 'bracket_world': 0x10B29, 'bracket_cell': 0x10B24, 'bracket': 0x10B18, 'fanfare': 0x10BCA, 'open': 0x10BDF}
# PZS3US1.AFS, sound banks 1 and 2 of the menus (0-based) and the samples the mode plays
BANKS = {1: (0x14A, (0, 1, 2, 7)), 2: (0x14B, (0, 1, 2, 4, 6, 7, 8, 0x29, 0x3A))}


def expand(d):
    return crb.bpe(d) if crb.es_cmp1(d) else d


def split(d):
    n = struct.unpack_from('<I', d, 0)[0] if len(d) >= 8 else 0
    if not 1 <= n <= 1024 or 8 + 4 * n > len(d):
        return None
    o = struct.unpack_from('<%dI' % (n + 1), d, 4)
    if any(o[i] > o[i + 1] for i in range(n)) or o[n] > len(d):
        return None
    return [d[o[i]:o[i + 1]] for i in range(n)]


def sections(d):
    return [None] + [expand(x) for x in split(expand(d)) or []]


def adx_wav(d):
    if len(d) < 0x20 or d[0] != 0x80 or d[1] or d[4] != 3 or d[5] != 18 or d[6] != 4 or d[0x13] in (8, 9):
        return None
    ch, rate, total, cut = d[7], *struct.unpack_from('>IIH', d, 8)
    v = {3: 0x18, 4: 0x24}.get(d[0x12])
    start = struct.unpack_from('>H', d, 2)[0] + 4
    loop = None
    if v and v + 0x10 <= start - 6 and struct.unpack_from('>I', d, v)[0] == 1:
        loop = (struct.unpack_from('>I', d, v + 4)[0], struct.unpack_from('>I', d, v + 12)[0])
    a, b = math.sqrt(2) - math.cos(2 * math.pi * cut / rate), math.sqrt(2) - 1
    k = (a - math.sqrt((a + b) * (a - b))) / b
    c1, c2 = int(k * 8192), int(k * k * -4096)
    out = [[] for _ in range(ch)]
    hist = [(0, 0)] * ch
    for f in range((total + 31) // 32):
        for c in range(ch):
            p = start + (f * ch + c) * 18
            x = d[p:p + 18]
            if len(x) < 18:
                break
            m = ((x[0] << 8 | x[1]) & 0x1FFF) + 1
            s1, s2 = hist[c]
            o = out[c]
            for y in x[2:]:
                for n in (y >> 4, y & 15):
                    t = (n - 16 if n > 7 else n) * m + (c1 * s1 + c2 * s2 >> 12)
                    t = 32767 if t > 32767 else -32768 if t < -32768 else t
                    o.append(t)
                    s2, s1 = s1, t
            hist[c] = (s1, s2)
    n = min(total, min(len(o) for o in out))
    pcm = [0] * (n * ch)
    for c in range(ch):
        pcm[c::ch] = out[c][:n]
    return wav(struct.pack('<%dh' % len(pcm), *pcm), ch, rate), n, rate, loop


def vag_wav(d, rate):
    F = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))
    out, s1, s2 = [], 0, 0
    for p in range(0, len(d) - 15, 16):
        sh, fl = d[p] & 15, d[p + 1]
        if fl == 7:
            break
        a, b = F[min(d[p] >> 4, 4)]
        for y in d[p + 2:p + 16]:
            for n in (y & 15, y >> 4):
                t = ((n - 16 if n > 7 else n) << 12 >> sh) + (a * s1 + b * s2 + 32 >> 6)
                t = 32767 if t > 32767 else -32768 if t < -32768 else t
                out.append(t)
                s2, s1 = s1, t
        if fl & 1:
            break
    return wav(struct.pack('<%dh' % len(out), *out), 1, rate)


def wav(pcm, ch, rate):
    return b'RIFF' + struct.pack('<I', 36 + len(pcm)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, ch, rate, rate * ch * 2, ch * 2, 16) + b'data' + struct.pack('<I', len(pcm)) + pcm


def samples(d):
    w = struct.unpack_from('<5I', d, 0) if len(d) > 0x60 else (0,) * 5
    if not 0x14 <= w[1] < w[2] < w[3] <= w[4] <= len(d) or d[w[2]:w[2] + 4] != b'IECS':
        return None
    v = w[2] + struct.unpack_from('<I', d, w[2] + 0x30)[0]
    if d[v + 4:v + 8] != b'igaV':
        return None
    n = struct.unpack_from('<I', d, v + 12)[0] + 1
    p = [struct.unpack_from('<IHBB', d, v + 16 + 4 * n + 8 * i) for i in range(n)]
    ends = sorted(set(x[0] for x in p) | {w[2] - w[1]})
    return [(d[w[1] + x[0]:w[1] + next((e for e in ends if e > x[0]), x[0])], x[1], x[2]) for x in p]


VOICES = os.path.join('Packfile', 'Menus', 'tournament_voices')


def voice_mod(mods, name, lang):   # the voice pack's own folder: Lang/<id>, or the only one there is
    base = os.path.join(mods, name, 'Lang')
    have = [x for x in os.listdir(base) if os.path.isdir(os.path.join(base, x))] if os.path.isdir(base) else []
    if not os.path.isfile(os.path.join(mods, name, 'mod.txt')) or (name not in have and len(have) != 1):
        sys.exit('torneo: no encuentro el mod de voces %s (%s) en %s' % (name, lang, os.path.normpath(mods)))
    return os.path.join(base, name if name in have else have[0], VOICES)


def convert(job):
    path, d = job
    r = adx_wav(d)
    if not r:
        return path, None
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as g:
        g.write(r[0])
    return path, r[1:]


def costs(f, ents):
    for e in range(12):
        try:
            p = split(expand(crb.leer(f, ents[e])))
        except Exception:
            continue
        t = p[0] if p else b''
        if len(t) >= 161 * 60 and len(t) - 161 * 60 < 0x400:
            v = [struct.unpack_from('<4H', t, 60 * i + 8) for i in range(161)]
            if all(1 <= x[1] <= 8 and x[2] <= 20 for x in v):
                print('torneo: costes en la entrada %d (base 1)' % (e + 1))
                return [x[2] for x in v]
    print('torneo: sin la tabla de costes')
    return []


def disc(iso):
    f, ents = crb.afs(iso, 'PZS3US1.AFS')
    p = split(crb.leer(f, ents[5]))
    lang = hud.IDIOMA.get(hashlib.sha1(p[3]).hexdigest()[:16]) if p and len(p) > 3 else None
    if not lang:
        sys.exit('torneo: %s no es un BT3 en ingles o espanol conocido' % iso)
    for menu, bracket, invite in ENTRIES.values():
        top = split(crb.leer(f, ents[menu]))
        pack = sections(top[0]) if top else [None]
        if len(pack) == 28 and b'fl_taikaisentaku_in' in pack[15]:
            break
    else:
        sys.exit('torneo: %s: no encuentro el menu del torneo' % iso)
    packs = {'menu': pack}
    sel = sections(top[1])
    if len(sel) < 40 or b'fl_reel_up' not in sel[10] or b'fl_custom_in' not in sel[16]:
        sys.exit('torneo: %s: la seleccion de participantes no coincide' % iso)
    packs['sel'] = sel
    packs['panel'] = sections(sel[39])
    if b'fl_evo_in' not in packs['panel'][4]:
        sys.exit('torneo: %s: el panel de objetos no coincide' % iso)
    packs['cost'] = costs(f, ents)
    msg = split(pack[20])
    packs['msg'] = [None] + [expand(x) for x in msg]
    for i in range(TOURS):
        packs['b%d' % i] = sections(crb.leer(f, ents[bracket + i]))
        if len(packs['b%d' % i]) < 44 or b'mc_tournament_frame_0' not in packs['b%d' % i][10]:
            sys.exit('torneo: %s: la llave %d no coincide' % (iso, i))
    if invite is not None:
        packs['i'] = [None] + [expand(crb.leer(f, ents[invite + i])) for i in range(TOURS)]
        packs['banks'] = {b: samples(crb.leer(f, ents[e])) for b, (e, _) in BANKS.items()}
    packs['get'] = sections(packs['b0'][42])
    if len(packs['get']) < 12 or b'fl_get_in' not in packs['get'][5]:
        sys.exit('torneo: %s: la ventana de premios no coincide' % iso)
    g, voc = crb.afs(iso, 'PZS3US2.AFS')
    packs['audio'] = {k: crb.leer(g, voc[i - AFS2]) for k, i in MUSIC.items()} if invite is not None else {}
    packs['voices'] = [[crb.leer(g, voc[VOICE + a + i - AFS2]) for i in range(LINES)] for a in (0, ALT)]
    print('torneo: %s, idioma %s, menu en la entrada %d y llaves en %d..%d (base 1) de PZS3%s1.AFS' % (
        os.path.basename(iso), lang, menu + 1, bracket + 1, bracket + TOURS, 'US' if invite is not None else 'EU'))
    return lang, packs


class Builder:
    def __init__(self, out, langs):
        self.out, self.langs, self.main = out, langs, 'es' if 'es' in langs else sorted(langs)[0]
        self.cache, self.names, self.movies, self.files = {}, {}, [], 0

    def write(self, rel, data):
        p = os.path.join(self.out, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as g:
            g.write(data)
        self.files += 1

    def textures(self, lang, pack, sec):
        key = (lang, pack, sec)
        if key not in self.cache:
            p = self.langs[lang].get(pack)
            r = b3.texturas_dbt(p[sec]) if p and sec < len(p) else None
            self.cache[key] = [hud.rgba(t) for t in r] if r else []
        return self.cache[key]

    def image(self, pack, sec, k):
        t = {l: self.textures(l, pack, sec)[k] for l in self.langs if k < len(self.textures(l, pack, sec))}
        if not t:
            sys.exit('torneo: falta la textura %s %d_%d' % (pack, sec, k))
        dig = {l: hashlib.sha1(struct.pack('<II', v[0], v[1]) + v[2]).hexdigest() for l, v in t.items()}
        same = len(set(dig.values())) == 1
        key = tuple(sorted(set(dig.values()))) if same else tuple(sorted(dig.items()))
        if key not in self.names:
            name = '%s_%02d_%d' % (pack, sec, k)
            self.names[key] = name
            for l, v in ([('common', next(iter(t.values())))] if same else t.items()):
                self.write('%s/%s.png' % (l, name), hud.png(*v))
        return self.names[key]

    def movie(self, name, pack, sec, slots, invite=None):
        fods = {l: p[pack][sec] for l, p in self.langs.items()}
        if len(set(fods.values())) == 1:
            self.write('common/%s.fod' % name, fods[self.main])
        else:
            for l, d in fods.items():
                self.write('%s/%s.fod' % (l, name), d)
        lines = ['[%s]' % name]
        for s in slots.split():
            slot, ref = s.split('=')
            sec_s, k = ref.split('_')
            src = ('i', invite + 1) if sec_s == 'i' else (pack, int(sec_s))
            n = max(len(self.textures(l, *src)) for l in self.langs)
            lines.append('%s=%s' % (slot, ' '.join(self.image(src[0], src[1], j) for j in range(int(k), n))))
        self.movies += lines

    def texts(self):
        for l, p in self.langs.items():
            t = split(p['menu'][19])
            out = []
            for i, x in enumerate(t):
                s = x.decode('utf-16-le', 'replace').lstrip('\ufeff').split('\0')[0]
                s = ' '.join(s.split())
                if s:
                    out.append('line.%d=%s' % (i, s))
            for key, sec in (('chara', 8), ('form', 7), ('item', 9), ('get', 11)):
                for i, x in enumerate(split(p['get'][sec]) or []):
                    s = ' '.join(x.decode('utf-16-le', 'replace').lstrip('\ufeff').split('\0')[0].split())
                    if s:
                        out.append('%s.%d=%s' % (key, i, s))
            self.write('%s.txt' % l, ('\n'.join(out) + '\n').encode('utf-8'))
            print('torneo: %d textos (%s)' % (len(out), l))

    def audio(self, voices):
        jobs = {}
        for l, p in self.langs.items():
            for k, d in p['audio'].items():
                jobs['Music/%s.wav' % k] = d
        dub = {}
        if 'en' in self.langs:
            dub['jp'], dub['en'] = self.langs['en']['voices']
        if 'es' in self.langs:
            first, dub['lat'] = self.langs['es']['voices']
            if 'en' in dub:
                print('torneo: primer juego de voces del disco latino: %d iguales al ingles, %d al japones, %d del latino iguales al ingles' % tuple(
                    sum(x == y for x, y in zip(a, b)) for a, b in ((first, dub['en']), (first, dub['jp']), (dub['lat'], dub['en']))))
        if 'en' in dub and sum(x == y for x, y in zip(dub['jp'], dub['en'])) > LINES // 2:
            sys.exit('torneo: el disco en ingles no trae las voces japonesas')
        for l, v in dub.items():
            to = os.path.abspath(voices[l])
            for n, d in enumerate(v):
                jobs[os.path.join(to, 'guide_%03d.wav' % n)] = d
            print('torneo: %d voces (%s) en %s' % (len(v), l, os.path.normpath(to)))
        with multiprocessing.Pool() as pool:
            res = pool.map(convert, [(os.path.join(self.out, k), d) for k, d in jobs.items() if d], 4)
        info, bad = [], []
        for path, r in res:
            rel = os.path.relpath(path, self.out).replace(os.sep, '/')
            if not r:
                bad.append(os.path.basename(os.path.dirname(rel)) + '/' + os.path.basename(rel) if rel.startswith('..') else rel)
            elif rel.startswith('Music/'):
                info.append('%s=%d %d %s' % (rel[6:-4], r[0], r[1], '%d %d' % r[2] if r[2] else '-1 -1'))
        for l, p in self.langs.items():
            for b, v in p.get('banks', {}).items():
                if not v:
                    sys.exit('torneo: el banco de sonidos %d no coincide' % b)
                for i in BANKS[b][1]:
                    if i < len(v) and v[i][0]:
                        self.write('Sounds/%d_%02d.wav' % (b, i), vag_wav(v[i][0], v[i][1]))
                    else:
                        bad.append('Sounds/%d_%02d.wav' % (b, i))
        self.write('music.txt', ('\n'.join(sorted(info)) + '\n').encode())
        self.files += len(res) - len([x for x in bad if not x.startswith('Sounds')])
        print('torneo: musica (muestras, Hz, bucle): ' + ' | '.join(sorted(info)))
        print('torneo: %d audios, %d sin convertir: %s' % (len(res), len(bad), ' '.join(bad[:12])))

    def tables(self):
        b = self.langs[self.main]
        cpu = [struct.unpack_from('<i', b['b0'][31], 20 * i)[0] for i in range(15)]
        rows = ['cpu=' + ' '.join(map(str, cpu))]
        for i in range(TOURS):
            v = struct.unpack_from('<21i', b['b0'][41], 0x64 * i + 0x10)
            rows.append('prize.%d=%s' % (i, ' '.join(map(str, v))))
        if b['cost']:
            rows.append('cost=' + ' '.join(map(str, b['cost'])))
        t = b['get'][10]
        rows.append('item=' + ' '.join(str(t[0x28 * i]) for i in range(len(t) // 0x28)))
        self.write('tables.txt', ('\n'.join(rows) + '\n').encode())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', action='append', default=[])
    ap.add_argument('--mod', default='bt3_tournament')
    ap.add_argument('--mods', default=os.path.join(BASE, 'mods'))
    ap.add_argument('--jp', default='voces_jp')
    ap.add_argument('--lat', default='CR_voces_lat')
    a = ap.parse_args()
    if not a.iso:
        ap.print_help()
        return
    for name, lang in ((a.jp, 'jp'), (a.lat, 'lat')):
        voice_mod(a.mods, name, lang)
    langs = dict(disc(x) for x in a.iso)
    if not any('i' in p for p in langs.values()):
        sys.exit('torneo: falta el ISO de EEUU (trae las invitaciones)')
    root = os.path.join(a.mods, a.mod)
    out = os.path.join(root, 'Tournament')
    if os.path.isdir(out):
        shutil.rmtree(out)
    b = Builder(out, langs)
    b.movie('menu', 'menu', 15, MENU)
    b.movie('msg', 'msg', 2, '0=1_0 1=1_1')
    b.movie('sel_names', 'sel', 3, SEL_NAMES)
    b.movie('panel', 'panel', 4, PANEL)
    b.movie('get', 'get', 5, REWARD)
    for i in range(TOURS):
        b.movie('sel_guide_%d' % i, 'sel', SEL_GUIDE[i][0], SEL_GUIDE[i][1])
        b.movie('invite_%d' % i, 'menu', 18, INVITE, i)
        p = 'b%d' % i
        for name, sec, slots in (('title', 4, TITLE), ('tree', 10, TREE), ('move_a', 13, MOVE_A), ('move_b', 14, MOVE_B), ('versus', 16, VERSUS), ('guide', 29, GUIDE[i])):
            b.movie('%s_%d' % (name, i), p, sec, slots)
    b.write('movies.txt', ('\n'.join(b.movies) + '\n').encode())
    b.texts()
    b.tables()
    b.audio({'en': os.path.join(root, VOICES), 'jp': voice_mod(a.mods, a.jp, 'jp'), 'lat': voice_mod(a.mods, a.lat, 'lat')})
    txt = os.path.join(root, 'mod.txt')
    if not os.path.isfile(txt):
        with open(txt, 'w', encoding='utf-8', newline='\n') as g:
            g.write('id=%s\nnombre=BT3 World Tournament\nversion=1\netiquetas=menu\ndescripcion=Budokai Tenkaichi 3 tournaments: World Tournament, Big Tournament, Cell Games, Otherworld and Yamcha Game.\n' % a.mod)
    size = sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(out) for f in fs)
    print('torneo: %d archivos (%.1f MB) en %s, idiomas %s' % (b.files, size / 1048576, os.path.normpath(out), ', '.join(sorted(langs))))


if __name__ == '__main__':
    main()

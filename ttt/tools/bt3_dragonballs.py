#!/usr/bin/env python3
# BT3 dragon balls as a TTT mod: mods/<mod>/DragonBalls (wish screen, texts, music, sounds, dragons), dragon voices, 3 characters and 4 maps
#   --iso BT3_US.iso --iso BT3_EU.iso [--mod bt3_dragonballs] [--maps BT3_maps] [--report esferas.txt]
import argparse, glob, hashlib, multiprocessing, os, shutil, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bt3_open as b3
import bt3_hud as hud
import char_ref_bt3 as crb
import bt3_tournament as tn

BASE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
# file ids of the US disc (entry = id, base 1). The EU disc has another order
US_FILES = 0xD47
RAW = {'stage_0': 0x194, 'stage_1': 0x195, 'stage_2': 0x196, 'dragon_0': 0xD3C, 'dragon_1': 0xD3D, 'dragon_2': 0xD45, 'balls': 0xD46, 'balls_gt': 0xD47}
VOICE, LINES, MUSIC, PICK = 0x85B7, 16, 0x10B18, 0x8D3A
BANKS = {1: (0, 1, 2, 7), 2: (6, 7, 8, 0x3D, 0x3E, 0x3F, 0x40)}
LISTS = ((0, 4, 1), (4, 7, 3), (11, 4, 1))   # first wish, count, granted
CHARA, SFX, CHARAS, CV = 0x590, 0xBDA, 161, 0x8D4E
CHARS = {157: ('Chi_Chi', 'Chi-Chi', 'Chi-Chi', None), 159: ('Future_Gohan', 'Future Gohan', 'Gohan del Futuro', None), 160: ('Future_Gohan_SS', None, None, 0)}
MAPS = {'Mount_Paozu': ('Mount Paozu', 'Monte Paozu'), 'Desert_Noon': ('Desert (Noon)', 'Desierto (Día)'),
        'Penguin_Village': ('Penguin Village', 'Aldea Pingüino'), 'Kings_Castle': ("King's Castle", 'Castillo del Rey')}
VOICES = os.path.join('Packfile', 'Menus', 'dragon_voices')
NAMES = [x if not c else '%s_%d' % (x, i + 1) for x, c in (
    ('intro', 3), ('win', 3), ('intro_spe', 24), ('win_spe', 10), ('switch_out_pd', 0), ('switch_in_pd', 0), ('lose', 0)) for i in range(c or 1)]
NAMES += ('throw_evade_1 throw_fail_1 throw_fail_2 throw_evade_2 charge_max_1 charge_max_2 beam_clash_start_1 beam_clash_win_1 beam_clash_win_2 '
          'beam_clash_win_3 beam_clash_lose_1 beam_clash_lose_2 beam_clash_start_2 beam_clash_start_3 rush_clash_start_1 rush_clash_start_2 '
          'rush_clash_win_1 rush_clash_win_2 rush_clash_lose_1 rush_clash_lose_2 react_block_phrase_1 react_block_phrase_2 taunt_why_idle '
          'taunt_serious vanish_reappear_1 vanish_reappear_2 look react_speed dodge_close_call_1 dodge_close_call_2 react_heavy_hit_1 '
          'react_heavy_hit_2 curse_defeat transformation_out taunt rush_1 rush_2 big_ki_blast look_around look_found').split()
NAMES += ['skill_%03d_%d' % (i // 2 + 1, i % 2 + 1) for i in range(10)]
NAMES += 'fatigue_grunt unused fusion_dance_fu fusion_dance_sion fusion_dance_haa unused potara_offer potara_accept'.split() + ['ex_ttt_%d' % (i + 1) for i in range(25)]
NAMES = ['%03d_%s' % (i + 1, x) for i, x in enumerate(NAMES)]
SCREEN = '0=4_0 1=4_1 2=4_2 4=4_3 5=4_4 6=4_5 7=4_6'
CONFIRM = '0=2_0 1=2_1 2=2_2 3=3_0 4=2_3 5=3_1'
HELP = '0=1_3 1=1_0 2=1_1 3=1_2 5=3_1 6=3_0'
TITLE = '0=1_1 1=1_0 2=3_0 3=1_2 4=3_1'
report = []


def say(s):
    print('esferas: ' + s)
    report.append(s)


def text(x):
    return ' '.join(x.decode('utf-16-le', 'replace').lstrip('\ufeff').split('\0')[0].split())


def put(path, d):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as g:
        g.write(d)


def is_screen(p):
    return len(p) > 13 and p[2] and len(p[2]) >= 0x78 and p[3] and b'mc_menu_plate_' in p[3] and b'mc_icon_play' in p[3]


def is_menu(p):
    return len(p) > 28 and p[20] and b'mc_ch_a_db_' in p[20]


def find(f, ents, first, test):
    for e in list(first) + [x for x in range(440, 500) if x not in first]:
        try:
            for k, s in enumerate(tn.split(crb.leer(f, ents[e])) or []):
                p = tn.sections(s)
                if test(p):
                    return e, k, p
        except (struct.error, IndexError, ValueError, TypeError):
            continue
    return None


def only_images(d):   # sheets with palette-only entries: the entries that have pixels
    n = struct.unpack_from('<I', d, 0)[0]
    keep = [d[32 + 64 * k:96 + 64 * k] for k in range(n) if struct.unpack_from('<I', d, 40 + 64 * k)[0] > 128]
    out = bytearray(d)
    struct.pack_into('<I', out, 0, len(keep))
    out[32:32 + 64 * len(keep)] = b''.join(keep)
    return bytes(out)


def screen_packs(p):
    cfm, head = tn.sections(p[6]), tn.sections(p[8])
    detail = tn.sections(cfm[4])
    detail[1] = only_images(detail[1])
    return {'screen': p, 'confirm': cfm, 'help': detail, 'title': head + [p[5]], 'msg': tn.sections(p[9]), 'get': tn.sections(p[11])}


def movies(b):
    b.movie('list', 'screen', 3, SCREEN)
    b.movie('confirm', 'confirm', 1, CONFIRM)
    b.movie('help', 'help', 2, HELP)
    b.movie('title', 'title', 2, TITLE)
    b.movie('msg', 'msg', 2, '0=1_0 1=1_1')
    b.movie('get', 'get', 5, tn.REWARD)
    b.write('movies.txt', ('\n'.join(b.movies) + '\n').encode())


ES = (('Bolas Dragón', 'Esferas del Dragón'), ('Bola de', 'Esfera de'), ('reunido la siete', 'reunido las siete'), ('¡Vale!', '¡De acuerdo!'), ('Saiyan', 'Saiyajin'),
      ('en la de un Super Saiyajin.', 'en la de un Súper Saiyajin 4.'), ('Des. - Medi.', 'Desierto de mediodía'), ('Chi-chi', 'Chi-Chi'))   # words the port uses


def texts(b):
    for l, p in b.langs.items():
        out = []
        for key, x in (('line', p['screen'][1]), ('wish', p['screen'][13]), ('chara', p['get'][8]), ('form', p['get'][7]), ('item', p['get'][9]), ('get', p['get'][11])):
            out += ['%s.%d=%s' % (key, i, text(s)) for i, s in enumerate(tn.split(x) or []) if text(s)]
        desc = tn.split(p['help'][5]) or []
        for i, kind in wishes(p['screen'][2]):
            if kind == 0 and 0 < i <= len(desc):
                out.append('desc.%d=%s' % (i, text(desc[i - 1])))
        body = '\n'.join(out) + '\n'
        for old, new in ES if l == 'es' else ():
            body = body.replace(old, new)
        b.write('%s.txt' % l, body.encode('utf-8'))
        say('%d textos (%s)' % (len(out), l))


def wishes(d):
    return [struct.unpack_from('<iI', d, 8 * i) for i in range(15)]


def tables(b):
    p = b.langs[b.main]['screen']
    w, items = wishes(p[2]), p[7]
    rows = ['dragon.%d=%d %s' % (n, grant, ' '.join('%d:%d' % (kind, i) for i, kind in w[a:a + c])) for n, (a, c, grant) in enumerate(LISTS)]
    rows.append('type=' + ' '.join('%d:%d' % (i, items[0x28 * (i - 1)]) for i, kind in w if kind == 0))
    b.write('tables.txt', ('\n'.join(rows) + '\n').encode())


def ball_sheet(p):   # 4 x 2 cells of 64: seven balls and an empty one
    for sec in range(1, len(p)):
        try:
            r = b3.texturas_dbt(p[sec]) if p[sec] else None
        except (struct.error, IndexError):
            continue
        for t in r or []:
            if t[:2] != (256, 128):
                continue
            w, h, px = hud.rgba(t)
            a = px[3::4]
            full = [a[(c // 4 * 64 + 32) * w + c % 4 * 64 + 32] > 200 and not a[(c // 4 * 64 + 2) * w + c % 4 * 64 + 2] for c in range(8)]
            if full == [True] * 7 + [False]:
                return hud.png(w, h, px)
    return None


def wheel_icon(t):   # first frame (48x48) of the summon icon, on 144x144 for the main menu wheel
    w, h, px = hud.rgba(t)
    op = [(x, y) for y in range(48) for x in range(48) if px[(y * w + x) * 4 + 3]]
    if not op:
        return None
    x0, x1, y0, y1 = min(p[0] for p in op), max(p[0] for p in op) + 1, min(p[1] for p in op), max(p[1] for p in op) + 1
    W = 144
    H = min(128, round(W * 6 / 7 * (y1 - y0) / (x1 - x0)))
    W = round(H * 7 / 6 * (x1 - x0) / (y1 - y0))
    out = bytearray(144 * 144 * 4)
    for j in range(H):
        v = (j + .5) * (y1 - y0) / H - .5
        for i in range(W):
            u = (i + .5) * (x1 - x0) / W - .5
            c = [0.0] * 4
            for dy in (0, 1):
                for dx in (0, 1):
                    fx, fy = u - (u // 1), v - (v // 1)
                    x, y = int(u // 1) + dx, int(v // 1) + dy
                    if 0 <= x < x1 - x0 and 0 <= y < y1 - y0:
                        o = ((y + y0) * w + x + x0) * 4
                        k = (fx if dx else 1 - fx) * (fy if dy else 1 - fy) * px[o + 3]
                        c[3] += k
                        for q in range(3):
                            c[q] += k * px[o + q]
            if c[3] > 0:
                o = (((144 - H) // 2 + j) * 144 + (144 - W) // 2 + i) * 4
                out[o:o + 4] = bytes([min(255, round(c[q] / c[3])) for q in range(3)] + [min(255, round(c[3]))])
    return hud.png(144, 144, out)


def bank(d):   # [(ADPCM, rate)] in the bank's own order; empty ones as b''
    w = struct.unpack_from('<5I', d, 0) if len(d) > 0x60 else (0,) * 5
    if not 0x14 <= w[1] < w[2] < w[3] <= w[4] <= len(d) or d[w[2]:w[2] + 4] != b'IECS':
        return None
    v = w[2] + struct.unpack_from('<I', d, w[2] + 0x30)[0]
    if d[v + 4:v + 8] != b'igaV':
        return None
    n = struct.unpack_from('<I', d, v + 12)[0] + 1
    p = [struct.unpack_from('<IH', d, v + 16 + 4 * n + 8 * i) for i in range(n)]
    ends = [x[0] for x in p[1:]] + [w[2] - w[1]]
    if any(e < x[0] for x, e in zip(p, ends)):
        return None
    return [(d[w[1] + x[0]:w[1] + e] if e - x[0] > 48 else b'', x[1]) for x, e in zip(p, ends)]


def slots(x):   # used rows of a pphd's sound table
    pos, n = struct.unpack_from('<I', x, 24)[0] + 0x20, 0
    while pos + 16 * n + 16 <= len(x) and any(x[pos + 16 * n:pos + 16 * n + 12]):
        n += 1
    return pos, n


def sfx_pak(tones, index):
    pos, n = slots(index)
    if len(tones) > n:
        return None
    out, body = bytearray(index), bytearray()
    rate = next((r for d, r in tones if d), 11025)
    for i in range(n):
        d, r = tones[i] if i < len(tones) else (b'', rate)
        struct.pack_into('<4I', out, pos + 16 * i, len(body), r or rate, len(d) if d else 0xFFFFFFD0, 0xFFFFFFFF)
        body += d
    body += b'\0' * (-len(body) % 64)
    out += b'\0' * (-len(out) % 64)
    return struct.pack('>4I', 2, 64, 64 + len(body), 64 + len(body) + len(out)).ljust(64, b'\0') + bytes(body) + bytes(out)


def pak_sizes(d):
    a, b, c = struct.unpack_from('>3I', d, 4)
    x = d[b:c]
    pos, n = slots(x)
    v = [struct.unpack_from('<I', x, pos + 16 * i + 8)[0] for i in range(n)]
    return [0 if s >= 0x80000000 else s for s in v]


def same_entry(d, f, ents):
    for i, e in enumerate(ents):
        if e[1] == len(d) and crb.leer(f, e) == d:
            return i
    return -1


def characters(a, root, discs, us, packs, jobs):
    pk = os.path.join(BASE, 'assets', 'Packfile', 'Characters')
    index = sorted(glob.glob(os.path.join(pk, '*', 'sfx', '2_index.pphd')) + glob.glob(os.path.join(pk, '*', '*', 'sfx', '2_index.pphd')))
    if not index:
        sys.exit('esferas: falta sfx/2_index.pphd de algun personaje en assets/Packfile/Characters')
    with open(index[0], 'rb') as g:
        index = g.read()
    f, ents = us
    ref = os.path.join(a.mods, 'BT3_CHARS', 'Packfile', 'Characters', 'Tapion', 'sfx.pak')
    if os.path.isfile(ref):
        with open(ref, 'rb') as g:
            want = pak_sizes(g.read())
        for alt in (0, CHARAS):
            t = [len(x[0]) for x in bank(crb.leer(f, ents[SFX + 62 + alt - 1])) or []]
            say('comprobacion de SFX con Tapion (juego %d): %d sonidos, %d de %d tamanos iguales' % (1 if alt else 0, len(t), sum(x == y for x, y in zip(t, want)), len(want)))
    vref = os.path.join(a.mods, 'BT3_CHARS', 'Packfile', 'Characters', 'Tapion', 'Voices')
    for l, (_, _, g, voc) in discs.items():
        for alt in (0, 1):
            v = []
            for i in (0, 1, 3, 4):
                q = os.path.join(vref, NAMES[i] + '.wav')
                if os.path.isfile(q):
                    d = crb.leer(g, voc[CV + alt * CHARAS * 100 + 6200 + i - tn.AFS2])
                    v.append('%d/%d' % (struct.unpack_from('>I', d, 12)[0] if len(d) > 16 else 0, (os.path.getsize(q) - 44) // 2))
            say('comprobacion de voces con Tapion (%s juego %d), muestras BT3/mod: %s' % (l, alt + 1, ' '.join(v)))
    eu = discs.get('en')
    out = os.path.join(root, 'Packfile', 'Characters')
    for n, (cid, _, _, _) in CHARS.items():
        to = os.path.join(out, cid)
        if os.path.isdir(to):
            shutil.rmtree(to)
        src, sents, first, where = f, ents, CHARA + 10 * n - 1, 'US'
        if eu and eu[0] is not f:
            j = same_entry(crb.leer(f, ents[first + 8]), eu[0], eu[1])
            if j >= 8:
                src, sents, first, where = eu[0], eu[1], j - 8, 'EU'
        part = [crb.leer(src, sents[first + i]) for i in range(10)]
        part = [d if b3.es_p(d) or b3.es_anm(d) or b3.es_eff(d) else tn.expand(d) for d in part]
        if not (b3.es_p(part[0]) and b3.es_anm(part[8]) and b3.es_eff(part[9])):
            sys.exit('esferas: %s: la entrada %d (base 1) de %s no es un personaje' % (cid, first + 1, where))
        seen, info = set(), []
        for c in range(4):
            k = hashlib.sha1(part[c]).digest()
            if not b3.es_p(part[c]) or k in seen:
                continue
            seen.add(k)
            col = os.path.join(to, 'color_%d' % (len(seen)))
            put(os.path.join(col, 'p.pak'), part[c])
            b3.abrir_p(os.path.join(col, 'p.pak'))
            dmg = b3.es_p(part[4 + c]) and part[4 + c] != part[c]
            if dmg:
                put(os.path.join(col, '1_p_dmg', 'p.pak'), part[4 + c])
                b3.abrir_p(os.path.join(col, '1_p_dmg', 'p.pak'))
            info.append('%d%s' % (len(seen), '+danado' if dmg else ''))
        for i, call in ((8, b3.abrir_anm), (9, b3.abrir_eff)):
            q = os.path.join(to, 'color_1', 'x%d.pak' % i)
            put(q, part[i])
            call(q)
        left = [x for x in glob.glob(os.path.join(to, '**', '*.pak'), recursive=True) if os.path.basename(x) in ('p.pak', 'x8.pak', 'x9.pak')]
        texts_ok = [l for l in ('en', 'es') if os.path.isfile(os.path.join(to, 'color_1', '1_p', '043_move_list_%s.txt' % l))]
        # English grunts from the EU disc, located by the US disc's first set
        base = crb.leer(f, ents[SFX + n - 1])
        sound, note = base, 'primer juego US'
        if eu and eu[0] is not f:
            j = same_entry(base, eu[0], eu[1])
            if j >= 0 and j + CHARAS < len(eu[1]):
                d = crb.leer(eu[0], eu[1][j + CHARAS])
                if bank(d):
                    sound, note = d, 'EU segundo juego%s' % (' (igual al primero)' if d == base else '')
        tones = bank(sound)
        x = sfx_pak(tones, index) if tones else None
        if x:
            put(os.path.join(to, 'sfx.pak'), x)
        say('%s: %s entrada %d (base 1), colores %s, tecnicas %s, SFX %s%s%s' % (
            cid, where, first + 1, ' '.join(info), '/'.join(texts_ok) or 'NO', '%d (%d con audio), %s' % (len(tones), sum(1 for t in tones if t[0]), note) if x else 'NO', '' if not left else ', SIN ABRIR ', ' '.join(os.path.basename(v) for v in left)))
        for lang, path in packs.items():
            v = lang_voices(discs, lang)
            if not v:
                continue
            g, voc, alt = v
            vt = os.path.join(path, 'Packfile', 'Characters', cid, 'Voices')
            if os.path.isdir(vt):
                shutil.rmtree(vt)
            for i, name in enumerate(NAMES):
                q = os.path.join(vt, name + '.wav')
                if i < 100:
                    jobs.append((q, crb.leer(g, voc[CV + (CHARAS * 100 if alt else 0) + n * 100 + i - tn.AFS2])))
                else:
                    put(q, tn.wav(b'', 1, 24000))
    lines = ['# BT3 dragon balls: characters of the wishes']
    for n, (cid, en, es, form) in CHARS.items():
        lines += ['', '[character %d]' % n, 'id = ' + cid] + (['name_en = ' + en, 'name_es = ' + es] if en else []) + ['base = none', 'unlocked = 0'] + (['form = %d' % form, 'form_of = %d' % (n - 1)] if form is not None else [])
    put(os.path.join(root, 'Roster', 'roster.txt'), ('\n'.join(lines) + '\n').encode('utf-8'))


def lang_voices(discs, lang):
    d = discs.get('es' if lang == 'lat' else 'en')
    return (d[2], d[3], lang != 'jp') if d else None


def maps(a, root):
    src, done = os.path.join(a.mods, a.maps), []
    lines = ['# BT3 dragon balls: maps of the wishes']
    for m, (en, es) in MAPS.items():
        files = [os.path.join('Packfile', 'Maps', m + '.pak'), os.path.join('Packfile', 'Maps', 'SFX', m + '.pak'), os.path.join('Stages', m, 'big.png'), os.path.join('Stages', m, 'small.png')]
        if not all(os.path.isfile(os.path.join(src, x)) for x in files):
            say('mapa %s: no esta completo en %s' % (m, a.maps))
            continue
        for x in files:
            os.makedirs(os.path.dirname(os.path.join(root, x)), exist_ok=True)
            shutil.copyfile(os.path.join(src, x), os.path.join(root, x))
        done.append(m)
        lines += ['', '[stage]', 'id = ' + m, 'name_en = ' + en, 'name_es = ' + es, 'unlocked = 0']
    if done:
        put(os.path.join(root, 'Stages', 'stages.txt'), ('\n'.join(lines) + '\n').encode('utf-8'))
    say('mapas: %d de %d (%s)' % (len(done), len(MAPS), ' '.join(done)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', action='append', default=[])
    ap.add_argument('--mod', default='bt3_dragonballs')
    ap.add_argument('--mods', default=os.path.join(BASE, 'mods'))
    ap.add_argument('--maps', default='BT3_maps')
    ap.add_argument('--jp', default='voces_jp')
    ap.add_argument('--lat', default='CR_voces_lat')
    ap.add_argument('--report', default=os.path.join(BASE, 'esferas.txt'))
    a = ap.parse_args()
    if not a.iso:
        ap.print_help()
        return
    cut = len(os.path.join('x', tn.VOICES)) - 1
    root = os.path.abspath(os.path.join(a.mods, a.mod))
    packs = {'en': root, 'jp': os.path.abspath(tn.voice_mod(a.mods, a.jp, 'jp'))[:-cut], 'lat': os.path.abspath(tn.voice_mod(a.mods, a.lat, 'lat'))[:-cut]}
    out = os.path.join(root, 'DragonBalls')
    own = {}   # backdrops changed by hand survive a rebuild
    for n in RAW:
        p = os.path.join(out, 'Models', n + '.bin')
        if n.startswith('stage') and os.path.isfile(p):
            with open(p, 'rb') as g:
                own[n] = g.read()
    for x in (out, os.path.join(root, '_src')):
        if os.path.isdir(x):
            shutil.rmtree(x)
    langs, discs, us, sheet, mark, wheel, tray = {}, {}, None, None, None, None, None
    for iso in a.iso:
        f, ents = crb.afs(iso, 'PZS3US1.AFS')
        top = tn.split(crb.leer(f, ents[5]))
        lang = hud.IDIOMA.get(hashlib.sha1(top[3]).hexdigest()[:16]) if top and len(top) > 3 else None
        if not lang:
            sys.exit('esferas: %s no es un BT3 en ingles o espanol conocido' % iso)
        s, m = find(f, ents, (475, 472), is_screen), find(f, ents, (452, 449), is_menu)
        if not s:
            sys.exit('esferas: %s: no encuentro la pantalla de deseos' % iso)
        langs[lang] = screen_packs(s[2])
        g, voc = crb.afs(iso, 'PZS3US2.AFS')
        discs[lang] = (f, ents, g, voc)
        say('%s (%s): deseos en la entrada %d, menu principal en %s (base 1)' % (os.path.basename(iso), lang, s[0] + 1, m[0] + 1 if m else 'NO'))
        if m:
            sheet = sheet or ball_sheet(m[2])
            for sec, d in enumerate(m[2]):
                try:
                    r = b3.texturas_dbt(d) if d else None
                except (struct.error, IndexError):
                    r = None
                for k, t in enumerate(r or []):
                    if not wheel and (sec, k) == (7, 2) and t[1] >= 48:
                        wheel = wheel_icon(t)
                    if not tray and (sec, k) == (11, 0) and t[:2] == (256, 64):
                        tray = hud.png(*hud.rgba(t))
                    put(os.path.join(root, '_src', 'menu', lang, '%02d_%d.png' % (sec, k)), hud.png(*hud.rgba(t)))
        if not mark:
            t = hud.una(top[0], 5)
            mark = hud.png(*hud.rgba(t)) if t else None
        if len(ents) == US_FILES:
            us = (f, ents)
    if not us:
        sys.exit('esferas: falta el ISO de EEUU (trae los dragones)')
    b = tn.Builder(out, langs)
    movies(b)
    texts(b)
    tables(b)
    for n, d in (('balls.png', sheet), ('mark.png', mark), ('wheel.png', wheel), ('tray.png', tray)):
        if d:
            b.write(n, d)
        else:
            say('FALTA ' + n)
    f, ents = us
    for n, i in RAW.items():
        d = crb.leer(f, ents[i - 1])
        if any(q[:4] == b'IECS' for q in tn.split(tn.expand(d)) or []):
            sys.exit('esferas: el modelo %s es un banco de sonido' % n)
        if own.get(n, d) != d:
            say('%s: se conserva el mapa propio' % n)
        b.write('Models/%s.bin' % n, own.get(n, d))
    for k, ids in BANKS.items():
        v = tn.samples(crb.leer(f, ents[tn.BANKS[k][0]]))
        for i in ids:
            if v and i < len(v) and v[i][0]:
                b.write('Sounds/%d_%02d.wav' % (k, i), tn.vag_wav(v[i][0], v[i][1]))
            else:
                say('FALTA el sonido %d_%02d' % (k, i))
    g, voc = next(iter(discs.values()))[2:]
    jobs = [(os.path.join(out, 'Music', 'wish.wav'), crb.leer(g, voc[MUSIC - tn.AFS2])), (os.path.join(root, 'Packfile', 'General_Audios', 'SFX', 'sfx_empty_2.wav'), crb.leer(g, voc[PICK - tn.AFS2]))]
    for lang, path in packs.items():
        v = lang_voices(discs, lang)
        if v:
            jobs += [(os.path.join(path, VOICES, 'line_%02d.wav' % i), crb.leer(v[0], v[1][VOICE + (tn.ALT if v[2] else 0) + i - tn.AFS2])) for i in range(LINES)]
    characters(a, root, discs, us, packs, jobs)
    maps(a, root)
    with multiprocessing.Pool() as pool:
        res = pool.map(tn.convert, jobs, 4)
    bad = [p for p, r in res if not r]
    r = res[0][1]
    if r:
        b.write('music.txt', ('wish=%d %d %s\n' % (r[0], r[1], '%d %d' % r[2] if r[2] else '-1 -1')).encode())
    for lang, path in packs.items():
        v = [r for p, r in res if p.startswith(path + os.sep) and (os.sep + 'Characters' + os.sep) in p and r]
        say('voces %s: %d lineas de personajes, %d con mas de 0.1 s, en %s' % (lang, len(v), sum(1 for x in v if x[0] > x[1] / 10), os.path.relpath(path, a.mods)))
    say('%d audios, %d sin convertir %s' % (len(res), len(bad), ' '.join(os.path.relpath(p, a.mods) for p in bad[:6])))
    txt = os.path.join(root, 'mod.txt')
    if not os.path.isfile(txt):
        put(txt, ('id=%s\nnombre=BT3 Dragon Balls\nversion=1\netiquetas=menu\ndescripcion=Budokai Tenkaichi 3 Dragon Balls: collect the seven and summon Shenron, Porunga or Ultimate Shenron.\n' % a.mod).encode())
    size = sum(os.path.getsize(os.path.join(r, x)) for r, _, fs in os.walk(root) for x in fs)
    say('mod en %s, %.1f MB, idiomas %s' % (os.path.relpath(root, os.path.abspath(BASE)), size / 1048576, ' '.join(sorted(langs))))
    with open(a.report, 'w', encoding='utf-8', newline='\n') as h:
        h.write('\n'.join(report) + '\n')


if __name__ == '__main__':
    main()

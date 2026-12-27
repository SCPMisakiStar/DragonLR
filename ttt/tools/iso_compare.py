#!/usr/bin/env python3
# Compares an original ISO with the one expanded by GU: disc files, EBOOT and every PACKFILE entry. Changes nothing.
#   python3 tools/iso_compare.py --a ORIGINAL.iso [--b game/game.iso] [--out iso_compare.txt]
import argparse, collections, hashlib, os, struct, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import extract_assets as ea

BASE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
SECTOR = 2048


def kind(b):
    if b[:4] == b'\x7fELF':
        return 'ELF'
    if b[:4] == b'~PSP':
        return 'PSP cifrado'
    m = b[:4]
    return m.decode('ascii') if len(m) == 4 and all(32 <= c < 127 for c in m) else m.hex()


def sha(b):
    return hashlib.sha1(b).hexdigest()[:16]


def eboot_words(d):
    if not d or d[:4] != b'\x7fELF':
        return None
    w1, w2 = struct.unpack_from('<2I', d, 0x0882FBF8 - 0x08804040 + 0x1018)
    return (w1 & 0xFFFF, w2 & 0xFFFF) if (w1 >> 16) == 0x3417 and (w2 >> 16) == 0x341E else None


def unpacked(a, b):
    for off in (0, 2, 4, 8, 12, 16):
        for wb in (15, -15, 31):
            try:
                if zlib.decompressobj(wb).decompress(a[off:]) == b:
                    return 'zlib %d desde +%d' % (wb, off)
            except Exception:
                pass
    return ''


class Iso:
    def __init__(self, path, out):
        self.path, self.f = path, open(path, 'rb')
        self.files = {k.upper(): v for k, v in ea.iso_listar(self.f).items()}
        self.eboot = None
        for n in ('PSP_GAME/SYSDIR/EBOOT.OLD', 'PSP_GAME/SYSDIR/EBOOT.BIN'):
            d = self.get(n)
            if d and d[:4] == b'\x7fELF':
                self.eboot = d
                break
        pk = self.files['PSP_GAME/USRDIR/PACKFILE.BIN']
        self.pk = pk
        w = eboot_words(self.eboot)
        self.f.seek(pk[0] * SECTOR)
        n = struct.unpack_from('<I', self.f.read(16), 4)[0]
        force = w[0] if w else (112 if n == 14097 else None)
        self.n, self.sd, self.ent, _ = ea.leer_indice(self.f, pk[0], pk[1], force)
        out.write('%s: %d bytes, PACKFILE %d entradas, datos en el sector %d (%s)\n' % (path, os.path.getsize(path), self.n, self.sd,
                  'EBOOT %d/%d' % w if w else 'sin EBOOT legible'))

    def get(self, name, limit=64 << 20):
        if name not in self.files or self.files[name][1] > limit:
            return None
        lba, size = self.files[name]
        self.f.seek(lba * SECTOR)
        return self.f.read(size)

    def entry(self, i):
        s, t, _, _ = self.ent[i]
        self.f.seek((self.pk[0] + self.sd + s) * SECTOR)
        return self.f.read(t)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--a', required=True)
    ap.add_argument('--b', default=os.path.join(BASE, 'game', 'game.iso'))
    ap.add_argument('--out', default=os.path.join(BASE, 'iso_compare.txt'))
    ap.add_argument('--index', help='only these entries: index fields and first bytes, e.g. 9,10,14')
    a = ap.parse_args()
    out = open(a.out, 'w', encoding='utf-8', newline='\n')
    A, B = Iso(a.a, out), Iso(a.b, out)
    if a.index:
        for i in [int(x) for x in a.index.split(',')]:
            for name, I in (('A', A), ('B', B)):
                s_, t, alt, cola = I.ent[i]
                d = I.entry(i)
                z = ''
                if d[:2] == b'\x1f\x8b':
                    o = zlib.decompressobj(31)
                    u = o.decompress(d)
                    z = ' gzip: %d bytes comprimidos -> %d' % (len(d) - len(o.unused_data), len(u))
                out.write('%5d %s sector %d tamano %d alterno %s cola %08X cabeza %s%s\n' % (i, name, s_, t, alt, cola, d[:16].hex(), z))
        out.close()
        return print('listo: %s' % a.out)

    out.write('\n== archivos del disco (A original, B GU)\n')
    for k in sorted(set(A.files) | set(B.files)):
        if k == 'PSP_GAME/USRDIR/PACKFILE.BIN':
            out.write('  %-44s A %d  B %d\n' % (k, A.files[k][1], B.files[k][1]))
            continue
        da, db = A.get(k), B.get(k)
        sa = '%d %s %s' % (A.files[k][1], kind(da or b''), sha(da) if da is not None else '?') if k in A.files else 'falta'
        sb = '%d %s %s' % (B.files[k][1], kind(db or b''), sha(db) if db is not None else '?') if k in B.files else 'falta'
        out.write('  %-44s A %s  B %s%s\n' % (k, sa, sb, '' if sa == sb else '  DISTINTO'))
    for name, I in (('A', A), ('B', B)):
        out.write('EBOOT %s: %s\n' % (name, ('ELF sha %s, %d bytes' % (sha(I.eboot), len(I.eboot))) if I.eboot else 'sin ELF (cifrado)'))

    lista = ea.leer_lista(os.path.join(BASE, 'tools', 'lists', 'LISTA_PACKFILE.txt'))
    voces = ea.leer_voces(os.path.join(BASE, 'tools', 'lists', 'LISTA_VO_TTT.txt'))
    pers = ea.leer_personajes(os.path.join(BASE, 'tools', 'lists', 'LISTA_PERSONAJES.txt'))
    rutas = ea.construir_rutas(max(A.n, B.n), lista, voces, pers, [])

    out.write('\n== entradas del PACKFILE distintas (indice base 1)\n')
    cat, folders, same = collections.Counter(), collections.Counter(), 0
    for i in range(1, max(A.n, B.n) + 1):
        if i > A.n or i > B.n:
            c = 'solo en ' + ('B' if i > A.n else 'A')
            db = B.entry(i) if i <= B.n else A.entry(i)
            out.write('%5d %-9s %8d %-10s %s\n' % (i, c, len(db), kind(db), rutas.get(i, '?')))
        else:
            da, db = A.entry(i), B.entry(i)
            if da == db:
                same += 1
                continue
            rel = unpacked(da, db) or ('A comprimida en B ' + unpacked(db, da) if unpacked(db, da) else '')
            c = 'descomp' if rel and rel[0] == 'z' else 'comp' if rel else 'distinta'
            out.write('%5d %-9s A %8d %-10s B %8d %-10s %s %s\n' % (i, c, len(da), kind(da), len(db), kind(db), rel, rutas.get(i, '?')))
        cat[c] += 1
        r = rutas.get(i, '?')
        folders[(c, r.split('/')[0] + ('/' + r.split('/')[1] if r.startswith(('Characters/', 'Menus/')) and r.count('/') > 1 else ''))] += 1
    out.write('\n== resumen: %d iguales, %s\n' % (same, ', '.join('%s %d' % kv for kv in sorted(cat.items()))))
    for (c, fo), k in sorted(folders.items(), key=lambda x: (-x[1], x[0])):
        out.write('  %-9s %5d  %s\n' % (c, k, fo))
    out.close()
    print('listo: %s' % a.out)


main()

# carpeta de color BT3 abierta (1_p, 2_anims, 3_effects) -> <nombre>_1p.pak, _anm.pak y _eff.pak para el BT3 de PS2
# python tools/bt3_pack.py <color_N> <salida> <nombre> [--base original_1p.pak] [--dmg]
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bt3_open as bo

PSM = {4: 20, 8: 19, 32: 0}
_mapas = {}


# ---------------- PNG ----------------
def leer_png(ruta):
    d = open(ruta, 'rb').read()
    p, idat, plte, trns, meta, cab = 8, b'', b'', b'', bytes(8), None
    while p + 8 <= len(d):
        n = struct.unpack_from('>I', d, p)[0]
        t, c = d[p + 4:p + 8], d[p + 8:p + 8 + n]
        if t == b'IHDR': cab = struct.unpack('>IIBBBBB', c)
        elif t == b'PLTE': plte = c
        elif t == b'tRNS': trns = c
        elif t == b'IDAT': idat += c
        elif t == b'tEXt' and c[:4] == b'bt3\x00': meta = bytes.fromhex(c[4:20].decode())
        p += 12 + n
    w, h, bits, tipo = cab[:4]
    if cab[6] or tipo not in (3, 6) or (tipo == 6 and bits != 8):
        raise ValueError('PNG no admitido (tipo %d, %d bits): %s' % (tipo, bits, ruta))
    can = 4 if tipo == 6 else 1
    paso, cr = (w * bits * can + 7) // 8, zlib.decompress(idat)
    ant, filas = bytearray(paso), []
    for y in range(h):
        ft, f = cr[y * (paso + 1)], bytearray(cr[y * (paso + 1) + 1:(y + 1) * (paso + 1)])
        for i in range(paso) if ft else ():
            a, b, c = f[i - can] if i >= can else 0, ant[i], ant[i - can] if i >= can else 0
            if ft == 4:
                q = a + b - c
                pa, pb, pc = abs(q - a), abs(q - b), abs(q - c)
                a = a if pa <= pb and pa <= pc else b if pb <= pc else c
            f[i] = (f[i] + (a if ft in (1, 4) else b if ft == 2 else (a + b) // 2)) & 255
        filas.append(f)
        ant = f
    if tipo == 6:
        return w, h, None, b''.join(filas), meta
    if bits < 8:
        filas = [bytes((f[x * bits // 8] >> (8 - bits - x * bits % 8)) & ((1 << bits) - 1) for x in range(w)) for f in filas]
    pal = b''.join(plte[i * 3:i * 3 + 3] + bytes([trns[i] if i < len(trns) else 255]) for i in range(len(plte) // 3))
    return w, h, b''.join(filas), pal, meta


# ---------------- DBT ----------------
def _decodificar(px, bits, w, h):
    if bits == 4:
        s = bo.entrelazado(bo.reordenar_px(px, w, h))
        t = bytearray(2 * len(s))
        t[0::2] = bytes(b & 15 for b in s)
        t[1::2] = bytes(b >> 4 for b in s)
        px = t
    s = bo.orden_bmp(px, w, h)
    return b''.join(bytes(s[(h - 1 - y) * w:(h - y) * w]) for y in range(h))


# para cada pixel de la imagen, su posicion en los datos del GS
def _mapa(bits, w, h):
    k = (bits, w, h)
    if k not in _mapas:
        n, m, d = w * h, [0] * (w * h), 0
        while (1 << d) < n:
            v = [(i >> d) & ((1 << bits) - 1) for i in range(n)]
            px = bytearray(v) if bits == 8 else bytearray(v[i] | v[i + 1] << 4 for i in range(0, n, 2))
            m = [a | b << d for a, b in zip(m, _decodificar(px, bits, w, h))]
            d += bits
        if len(set(m)) != n:
            raise ValueError('textura de %dx%d a %d bits no admitida' % (w, h, bits))
        _mapas[k] = m
    return _mapas[k]


def _ps2(pal):
    p = bytearray(pal)
    p[3::4] = bytes((a + 1) // 2 for a in p[3::4])
    return p


def _paquete(datos, w, h):
    q = len(datos) // 16
    return (struct.pack('<4I', 0, 0, 0, 0x50000000 | (q + 7)) + struct.pack('<4I', 0x8003, 0x10000000, 0xE, 0) +
            struct.pack('<4I', 0, 0, 0x51, 0) + struct.pack('<4I', w, h, 0x52, 0) + struct.pack('<4I', 0, 0, 0x53, 0) +
            struct.pack('<4I', 0x8000 | q, 0x08000000, 0, 0) + bytes(datos) +
            struct.pack('<4I', 0x8001, 0x10000000, 0xE, 0) + struct.pack('<4I', 0, 0, 0x3F, 0))


# texs: (w, h, indices o None, paleta o pixeles RGBA, 8 bytes del material); colores 16 o 256
def hacer_dbt(texs):
    n, tabla, cuerpo, bloques, cluts, rampas = len(texs), [], bytearray(), 0, 0, 0
    ini = 32 + 64 * n
    for w, h, idx, pal, meta in texs:
        lw, lh = w.bit_length() - 1, h.bit_length() - 1
        if (1 << lw, 1 << lh) != (w, h):
            raise ValueError('textura de %dx%d: no es potencia de 2' % (w, h))
        bits = 32 if idx is None else 4 if len(pal) <= 64 else 8
        if bits == 32:
            px = bytearray(_ps2(pal))
            uw, uh, clut = w, h, b''
        else:
            m, g = _mapa(bits, w, h), bytearray(w * h)
            for i, v in zip(m, idx):
                g[i] = v
            px = g if bits == 8 else bytearray(g[i] | g[i + 1] << 4 for i in range(0, w * h, 2))
            uw, uh = w // 2, h // (4 if bits == 4 else 2)
            c = _ps2(pal).ljust(64 if bits == 4 else 1024, b'\0')
            clut = c if bits == 4 else _paleta_ps2(c)
        nb, nc = len(px) // 256, (len(clut) + 255) // 256
        a = ini + len(cuerpo)
        cuerpo += _paquete(px, uw, uh)
        b = ini + len(cuerpo) if clut else 0
        if clut:
            cuerpo += _paquete(clut, *((8, 2) if bits == 4 else (16, 16)))
        tex0 = (0 if bits == 32 else w // 128 * 2) << 14 | PSM[bits] << 20 | lw << 26 | lh << 30 | 1 << 61
        tabla.append(struct.pack('<10I', a // 4, b // 4, len(px) + 128, len(clut) + 128 if clut else 0, nb, nc, uw // 64 if clut else 0, 0, bloques if clut else rampas, cluts if clut else 0) +
                     meta + struct.pack('<Q', tex0) + bytes(8))
        bloques += nb if clut else 0
        rampas += 0 if clut else nb
        cluts += nc
    cab = struct.pack('<4I', n, 8, bloques + rampas, cluts) + bytes(16)
    return cab + b''.join(tabla) + bytes(cuerpo)


def _paleta_ps2(c):
    pos = bytes(i for i in range(256))
    orden = bo.reordenar_pal(bytearray(b''.join(bytes([i, 0, 0, 0]) for i in pos)))[0::4]
    out = bytearray(1024)
    for i, j in enumerate(orden):
        out[j * 4:j * 4 + 4] = c[i * 4:i * 4 + 4]
    return out


def dbt_de_carpeta(r):
    texs, k = [], 1
    while os.path.isfile(os.path.join(r, '%02d.png' % k)):
        texs.append(leer_png(os.path.join(r, '%02d.png' % k)))
        k += 1
    return hacer_dbt(texs) if texs else b''


# ---------------- modelo: grupos sin forma (todos los vertices en el origen) fuera ----------------
def limpiar_mdl(b):
    if b[:4] != b'pmdl':
        return b, 0
    p, n = struct.unpack_from('<I', b, 0x6C)[0], struct.unpack_from('<I', b, 8)[0]
    out, quitados = bytearray(b[:p]), 0
    for _ in range(n):
        L = struct.unpack_from('<I', b, p)[0]
        if L < 64 or L % 16 or p + L > len(b):
            break
        i, buenos, q = p + 0x68, [], 0
        while L > 0x70 and i + 0x58 <= p + L and b[i:i + 4] == b'\x00\x80\x05\x6c':
            nv = b[i + 0x56] // 3
            fin = i + 0x5C + nv * 48
            if any(any(struct.unpack_from('<3f', b, i + 0x58 + v * 48)) for v in range(nv)):
                buenos.append((nv, b[i:fin]))
            else:
                q += 1
            i = fin
        if not q:
            out += b[p:p + L]
        elif not buenos:
            x = bytearray(b[p:p + 0x40])
            struct.pack_into('<I', x, 0, 0x40)
            struct.pack_into('<H', x, 8, 0)
            out += x
        else:
            x = bytearray(b[p:p + 0x68]) + b''.join(g for _, g in buenos)
            x += bytes(-len(x) % 16) + b'\0\0\0\x70' + bytes(12)
            struct.pack_into('<I', x, 0, len(x))
            struct.pack_into('<H', x, 8, sum(v for v, _ in buenos))
            struct.pack_into('<I', x, 0x60, 0x60000000 | ((len(x) >> 4) - 8))
            out += x
        quitados += q
        p += L
    return bytes(out + b[p:]), quitados


# ---------------- animaciones ----------------
def bpe_abrir(d, tam):
    out, p = bytearray(), 0
    while p < len(d) and len(out) < tam:
        izq, der, c, n = list(range(256)), [0] * 256, 0, d[p]
        p += 1
        while True:
            if n > 127:
                c += n - 127
                n = 0
            if c == 256:
                break
            for _ in range(n + 1):
                if c == 256:
                    break
                izq[c] = d[p]
                p += 1
                if izq[c] != c:
                    der[c] = d[p]
                    p += 1
                c += 1
            if c == 256:
                break
            n = d[p]
            p += 1
        blk = d[p] * 256 + d[p + 1]
        p += 2
        pila, i = [], 0
        while i < blk or pila:
            if pila:
                ch = pila.pop()
            else:
                ch = d[p]
                p += 1
                i += 1
            if izq[ch] == ch:
                out.append(ch)
            else:
                pila += [der[ch], izq[ch]]
    return bytes(out[:tam])


# BPE por bloques (pares de bytes mas repetidos)
def bpe_cerrar(d):
    out, p = bytearray(), 0
    while p < len(d):
        usados, fin = set(), p
        while fin < len(d) and fin - p < 5000 and (d[fin] in usados or len(usados) < 200):
            usados.add(d[fin])
            fin += 1
        s = d[p:fin]
        izq, der = list(range(256)), [0] * 256
        for libre in [c for c in range(256) if c not in usados]:
            cuenta, i = {}, 0
            while i + 1 < len(s):
                k = s[i:i + 2]
                cuenta[k] = cuenta.get(k, 0) + 1
                i += 2 if i + 2 < len(s) and s[i] == s[i + 1] == s[i + 2] else 1
            par = max(cuenta, key=cuenta.get) if cuenta else b''
            if not par or cuenta[par] < 4:
                break
            izq[libre], der[libre] = par
            s = s.replace(par, bytes([libre]))
        c = 0
        while c < 256:
            r = c
            while r < 256 and izq[r] == r:
                r += 1
            if r > c:
                k = min(r - c, 128)
                out.append(127 + k)
                c += k
                if c == 256:
                    break
                out += bytes([izq[c]]) + (bytes([der[c]]) if izq[c] != c else b'')
                c += 1
            else:
                k = c
                while k < 256 and izq[k] != k and k - c < 128:
                    k += 1
                out.append(k - c - 1)
                for j in range(c, k):
                    out += bytes([izq[j], der[j]])
                c = k
        out += bytes([len(s) >> 8, len(s) & 255]) + s
        p = fin
    return bytes(out)


# eventos propios del port (solo el bit 63) fuera; el resto de la animacion queda igual
def anim_ps2(x):
    if len(x) < 8:
        return x, 0
    tam, com = struct.unpack_from('<II', x, 0)
    a = bpe_abrir(x[8:8 + com], tam)
    n = a[1] if len(a) > 0x94 else 0
    ev = [a[0x94 + 16 * i:0xA4 + 16 * i] for i in range(n)]
    bien = [e for e in ev if e[:8] != b'\0' * 7 + b'\x80']
    if len(bien) == n:
        return x, 0
    b = bytearray(a)
    b[1] = len(bien)
    b[0x94:0x94 + 16 * n] = b''.join(bien) + bytes(16 * (n - len(bien)))
    z = bpe_cerrar(bytes(b))
    if bpe_abrir(z, tam) != bytes(b):
        raise ValueError('animacion: fallo al comprimir')
    return struct.pack('<II', tam, len(z)) + z, n - len(bien)


# ---------------- lista de movimientos: nombres propios sobre el texto original ----------------
def nombres(r):
    try:
        t = open(r, encoding='utf-8-sig').read()
    except OSError:
        return []
    return [m.strip() for m in re.findall(r'\[\d+ name\]\n(.*)', t)]


def costes(r):
    try:
        d = open(r, 'rb').read()
    except OSError:
        return []
    return ['%d%d%d' % (d[i + 24], d[i + 16], d[i + 20]) for i in range(0, len(d) - 31, 32) if not d[i]]


def poner_nombres(x, lista, cos):
    if x[:2] != b'\xff\xfe' or not lista:
        return x
    t = x[2:len(x) & ~1].decode('utf-16-le', errors='replace')
    fin = t.find('\0')
    t = t[:fin] if fin >= 0 else t
    lin, k, cat = t.split('\n'), 0, -1
    for i, l in enumerate(lin):
        if l.startswith('!F$'):
            cat += 1
        elif l.startswith('!F*') and cat == 0 and k < len(lista) and len(l) >= 6:
            lin[i] = l[:3] + (cos[k] if k < len(cos) else l[3:6]) + lista[k] + ('\r' if l.endswith('\r') else '')
            k += 1
    return b'\xff\xfe' + '\n'.join(lin).encode('utf-16-le') + b'\0\0'


# ---------------- paks ----------------
def pak(partes):
    return bo.pak_le([bytes(x) for x in partes])


def abrir_num(carpeta, n):
    out = [b''] * n
    for f in sorted(os.listdir(carpeta)):
        m = re.match(r'(\d+)_', f)
        r = os.path.join(carpeta, f)
        if not m or int(m[1]) >= n or f.startswith('011_textures_dmg'):
            continue
        i = int(m[1])
        if os.path.isdir(r):
            if f.lower().endswith('.dbt'):
                out[i] = dbt_de_carpeta(r)
        else:
            out[i] = open(r, 'rb').read()
    return out


def hacer_p(color, base, dmg):
    p = abrir_num(os.path.join(color, '1_p'), 43) + [b''] * 209
    d = os.path.join(color, '1_p_dmg')
    if dmg:
        x = abrir_num(d, 17)
        p[2:17] = x[2:17]
    if base:
        b = bo.entradas(base)
        p[43:] = b[43:]
        ln = nombres(os.path.join(color, '1_p', '043_move_list_en.txt'))
        for i in range(43, 52):
            p[i] = poner_nombres(p[i], ln, costes(os.path.join(color, '1_p', '043_move_list_name.dat')))
    p[2], q = limpiar_mdl(p[2])
    return pak(p)


def hacer_anm(color):
    q, t = 0, []
    for x in abrir_num(os.path.join(color, '2_anims'), 440):
        y, k = anim_ps2(x)
        q += k
        t.append(y)
    print('  %d animaciones, %d eventos exclusivos del port quitados' % (sum(1 for x in t if x), q))
    return pak(t)


def hacer_eff(color):
    r = os.path.join(color, '3_effects')
    t = abrir_num(r, 6)
    for i in range(5):
        if len(t[i]) < 12:
            continue
        e = bo.entradas(t[i])
        if len(e[0]) > 12 and struct.unpack_from('<I', e[0], 0)[0] == 252:
            m = bo.entradas(e[0])
            antes = len(t[i])
            m[2], q = limpiar_mdl(m[2])
            if q:
                e[0] = pak(m)
                t[i] = pak(e)
                print('  habilidad %d: %d grupos sin forma fuera del modelo, de %d a %d KB' % (i + 1, q, antes // 1024, len(t[i]) // 1024))
    c = os.path.join(r, '05_effect_common.pak')
    if os.path.isdir(c):
        x = abrir_num(c, 11)
        k = os.path.join(c, '07_skill_cameras.pak')
        if os.path.isdir(k):
            x[7] = pak(abrir_num(k, 1 + max(int(f[:2]) for f in os.listdir(k) if f[:2].isdigit())))
        t[5] = pak(x)
    return pak(t)


def main():
    a = sys.argv[1:]
    base = open(a.pop(a.index('--base') + 1), 'rb').read() if '--base' in a else None
    dmg = '--dmg' in a
    a = [x for x in a if not x.startswith('--')]
    color, sal, nom = a
    if base and not bo.es_p(base):
        sys.exit('el archivo base no es un _1p.pak de BT3')
    os.makedirs(sal, exist_ok=True)
    for suf, d in (('1p', lambda: hacer_p(color, base, dmg)), ('anm', lambda: hacer_anm(color)), ('eff', lambda: hacer_eff(color))):
        x = d()
        with open(os.path.join(sal, '%s_%s.pak' % (nom, suf)), 'wb') as o:
            o.write(x)
        print('%s_%s.pak: %d KB' % (nom, suf, len(x) // 1024))
    if not base:
        print('AVISO: sin personaje base, la lista de movimientos y los labios quedan vacios')


if __name__ == '__main__':
    main()

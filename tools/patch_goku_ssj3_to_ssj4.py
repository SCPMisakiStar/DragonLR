#!/usr/bin/env python3
# Parche seguro para BT3 NTSC-U:
# Goku Fin SSJ3 (ID 0x06) -> Goku SSJ4 (ID 0x0A), traje 1.
# No modifica los originales: crea copias en Download/BT3_GOKU_PATCHED.

import os
import struct
import hashlib
import shutil
import sys

ISO_ROOT = "/storage/emulated/0/Download/juego/iso extraída"
AFS_PATH = os.path.join(ISO_ROOT, "DATA", "PZS3US1.AFS")
OUT_DIR = "/storage/emulated/0/Download/BT3_GOKU_PATCHED"

PACKAGES = {
    "SSJ3 traje 1": (691904, "7b394467195adc0addbbfd908dd356850d4a082f38ca3bee1a36613b92fc5e05"),
    "SSJ3 traje 2": (730688, "83e18d67e2a5cbfb35b6d5a28d72cce3b04000e5492a0edbaa2ec3842361adf8"),
    "SSJ3 traje 3": (729856, "873bae14bd4c0fab3142717f05b63ad44120612b578a2721144257a0d1b408cb"),
    "SSJ4 traje 1 (referencia)": (721152, "d10ad51a9232a974147a9adf6f75075ccfbcbd756e4c23ae6ebe4f23b098c795"),
}

# ELF SLUS_216.78: offsets y firma verificados para la ISO NTSC-U subida.
PATCH_OFFSET = 0x104698
CAVE_OFFSET = 0x1bdc9c
CAVE_VADDR = 0x2bcc9c
RETURN_VADDR = 0x2036a0

ORIGINAL_WORDS = {
    0x104698: 0x8c430004,  # lw v1, 4(v0)
    0x10469c: 0x0280202d,  # move a0, s4 (delay slot, se conserva)
    0x1046a0: 0xae8512f8,  # sw a1, 0x12f8(s4)
    0x1046a4: 0xae8312d4,  # sw v1, 0x12d4(s4)
}
CAVE_WORDS = [
    0x8c480000,  # lw t0, 0(v0)       ; chara activo
    0x24090006,  # addiu t1, zero, 6  ; Goku Fin SSJ3
    0x15090002,  # bne t0, t1, +2
    0x8c430004,  # lw v1, 4(v0)       ; delay slot: traje original
    0x00001821,  # addu v1, zero, zero; si es SSJ3, forzar traje 1 (índice 0)
    0x08080da8,  # j 0x2036a0        ; continuar con stores originales
    0x00000000,  # nop
]
JUMP_TO_CAVE = 0x080af327  # j 0x2bcc9c

def fail(message):
    raise RuntimeError(message)

def sha256(data):
    return hashlib.sha256(data).hexdigest()

def find_slus(root):
    matches = []
    for base, dirs, files in os.walk(root):
        for name in files:
            if name.upper() == "SLUS_216.78":
                matches.append(os.path.join(base, name))
    if len(matches) != 1:
        fail("Debo encontrar exactamente un SLUS_216.78 dentro de la carpeta extraída. Encontrados: " + str(len(matches)))
    return matches[0]

def read_afs_entries(path):
    with open(path, "rb") as f:
        if f.read(4) != b"AFS\x00":
            fail("PZS3US1.AFS no tiene cabecera AFS válida.")
        count_raw = f.read(4)
        if len(count_raw) != 4:
            fail("Cabecera AFS incompleta.")
        count = struct.unpack("<I", count_raw)[0]
        f.seek(0, os.SEEK_END)
        total = f.tell()
        entries = []
        for i in range(count):
            f.seek(8 + i * 8)
            raw = f.read(8)
            if len(raw) != 8:
                fail("Tabla AFS incompleta en entrada " + str(i + 1))
            offset, size = struct.unpack("<II", raw)
            if offset + size > total:
                fail("Entrada AFS fuera de los límites: " + str(i + 1))
            entries.append((offset, size))
    return entries

def locate_packages(path, entries):
    expected_by_size = {}
    for label, (size, digest) in PACKAGES.items():
        expected_by_size.setdefault(size, []).append((label, digest))

    found = {}
    with open(path, "rb") as f:
        for index, (offset, size) in enumerate(entries):
            if size not in expected_by_size:
                continue
            f.seek(offset)
            data = f.read(size)
            digest = sha256(data)
            for label, expected in expected_by_size[size]:
                if digest == expected:
                    found[label] = (index, offset, size, data)
    missing = [name for name in PACKAGES if name not in found]
    if missing:
        fail("No pude identificar por hash estas entradas: " + ", ".join(missing) +
             ". No se modificó ningún archivo. Verificá que sea la ISO NTSC-U correcta.")
    return found

def validate_btlparam(label, data, expected_target):
    if len(data) < 0x50:
        fail(label + ": paquete demasiado pequeño.")
    start = struct.unpack_from("<I", data, 0x12 * 4)[0]
    end = struct.unpack_from("<I", data, 0x13 * 4)[0]
    if end - start != 256 or end > len(data):
        fail(label + ": la tabla BtlParam no coincide con el formato esperado.")
    param = data[start:end]
    if param[0x98:0x9c] != bytes((0xff, 0xff, 0xff, expected_target)):
        fail(label + ": transTarget inesperado: " + param[0x98:0x9c].hex(" "))
    return start

def patch_executable(src, dst):
    with open(src, "rb") as f:
        data = bytearray(f.read())
    if data[:4] != b"\x7fELF":
        fail("SLUS_216.78 no parece ser el ELF esperado.")
    for off, word in ORIGINAL_WORDS.items():
        actual = struct.unpack_from("<I", data, off)[0]
        if actual != word:
            fail("SLUS_216.78 no coincide con la versión verificada en " + hex(off) +
                 ". Valor encontrado: " + hex(actual) + ". No se parcheó.")
    if any(data[CAVE_OFFSET:CAVE_OFFSET + 28]):
        fail("El espacio reservado para el código no está vacío; se cancela por seguridad.")

    # Desviar la lectura del traje a una rutina pequeña dentro de un hueco .text verificado.
    struct.pack_into("<I", data, PATCH_OFFSET, JUMP_TO_CAVE)
    for i, word in enumerate(CAVE_WORDS):
        struct.pack_into("<I", data, CAVE_OFFSET + i * 4, word)

    # Verificación posterior del parche.
    if struct.unpack_from("<I", data, PATCH_OFFSET)[0] != JUMP_TO_CAVE:
        fail("Falló la verificación del salto del ejecutable.")
    if [struct.unpack_from("<I", data, CAVE_OFFSET + i * 4)[0] for i in range(7)] != CAVE_WORDS:
        fail("Falló la verificación del código insertado.")
    with open(dst, "wb") as f:
        f.write(data)

def main():
    if not os.path.isfile(AFS_PATH):
        fail("No encuentro el AFS: " + AFS_PATH)
    slus_src = find_slus(ISO_ROOT)
    os.makedirs(OUT_DIR, exist_ok=True)

    entries = read_afs_entries(AFS_PATH)
    print("Entradas AFS:", len(entries))
    found = locate_packages(AFS_PATH, entries)

    patch_offsets = []
    for label in ("SSJ3 traje 1", "SSJ3 traje 2", "SSJ3 traje 3"):
        index, offset, size, package = found[label]
        param_start = validate_btlparam(label, package, 0x03)
        patch_offsets.append((label, index, offset + param_start + 0x9b))
        print(label + ": entrada AFS", index + 1, "| BtlParam", hex(param_start),
              "| destino 0x03 -> 0x0A")

    validate_btlparam("SSJ4 traje 1 (referencia)", found["SSJ4 traje 1 (referencia)"][3], 0x07)
    print("SSJ4 traje 1: referencia verificada; no se modifica.")

    afs_out = os.path.join(OUT_DIR, "PZS3US1.AFS")
    slus_out = os.path.join(OUT_DIR, "SLUS_216.78")
    if os.path.abspath(afs_out) == os.path.abspath(AFS_PATH):
        fail("La salida no puede sobrescribir el AFS original.")

    print("\nCopiando AFS (puede tardar y necesita espacio libre)...")
    shutil.copy2(AFS_PATH, afs_out)
    with open(afs_out, "r+b") as f:
        for label, index, patch_at in patch_offsets:
            f.seek(patch_at)
            old = f.read(1)
            if old != b"\x03":
                fail(label + ": el byte a modificar no es 0x03 en la copia.")
            f.seek(patch_at)
            f.write(b"\x0a")

    # Confirmar que los tres bytes quedaron en 0x0A.
    with open(afs_out, "rb") as f:
        for label, index, patch_at in patch_offsets:
            f.seek(patch_at)
            if f.read(1) != b"\x0a":
                fail("No se pudo verificar el cambio de " + label)

    print("Parcheando ejecutable...")
    patch_executable(slus_src, slus_out)

    report = [
        "BT3 NTSC-U - Goku Fin SSJ3 -> Goku SSJ4 traje 1",
        "AFS original: " + AFS_PATH,
        "Ejecutable original: " + slus_src,
        "",
        "Cambios aplicados:",
        "- Los tres BtlParam de Goku Fin SSJ3: transTarget[3] 0x03 -> 0x0A.",
        "- SLUS_216.78: si el miembro activo es chara 0x06, form.costume se fuerza a 0 (traje 1).",
        "- Para otros personajes se conserva el traje activo.",
        "",
        "Entradas AFS identificadas:",
    ]
    for label in PACKAGES:
        index, offset, size, data = found[label]
        report.append("- " + label + ": entrada " + str(index + 1) + ", tamaño " + str(size))
    report += ["", "Los originales no se modificaron."]
    with open(os.path.join(OUT_DIR, "INFORME.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(report))

    print("\nLISTO. Archivos parcheados:")
    print(afs_out)
    print(slus_out)
    print(os.path.join(OUT_DIR, "INFORME.txt"))
    print("\nNo se modificaron los originales.")

if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print("\nERROR:", exc)
        sys.exit(1)

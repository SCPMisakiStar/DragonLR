#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ttt_elf {

struct ImageInfo {
    uint32_t phoff = 0;
    uint16_t phnum = 0;
    uint32_t modinfo_off = 0;
    uint32_t gp = 0;
    uint32_t import_begin = 0;
    uint32_t import_end = 0;
};

static inline uint16_t read16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t read32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline bool validate(const uint8_t* d, size_t n, uint32_t mem_mask,
                            ImageInfo* out, const char** error = nullptr) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    if (!d || !out || n < 52) return fail("cabecera ELF truncada");
    if (d[0] != 0x7F || d[1] != 'E' || d[2] != 'L' || d[3] != 'F' ||
        d[4] != 1 || d[5] != 1 || d[6] != 1)
        return fail("se requiere ELF32 little-endian version 1");
    const uint16_t type = read16(d + 16);
    const uint16_t machine = read16(d + 18);
    if (type != 2 && type != 3 && type != 0xFFA0)
        return fail("tipo ELF no compatible con ejecutable/PRX PSP");
    if (machine != 8 || read32(d + 20) != 1)
        return fail("la arquitectura o version ELF no es MIPS v1");
    if (read16(d + 40) != 52) return fail("tamano de cabecera ELF invalido");

    const uint32_t entry = read32(d + 24);
    const uint32_t phoff = read32(d + 28);
    const uint16_t phentsize = read16(d + 42);
    const uint16_t phnum = read16(d + 44);
    if ((entry & 3u) || phentsize != 32 || !phnum || phnum > 128 ||
        phoff < 52 || (uint64_t)phoff + (uint64_t)phentsize * phnum > n)
        return fail("tabla de segmentos o punto de entrada ELF invalido");

    const uint64_t memory_size = (uint64_t)mem_mask + 1u;
    if (!memory_size || (memory_size & (memory_size - 1u)))
        return fail("mascara de memoria PSP invalida");

    bool loaded = false, entry_executable = false;
    uint32_t modinfo_off = 0;
    for (uint32_t i = 0; i < phnum; ++i) {
        const uint8_t* ph = d + phoff + (size_t)phentsize * i;
        if (read32(ph) != 1) continue; // PT_LOAD
        const uint32_t off = read32(ph + 4);
        const uint32_t va = read32(ph + 8);
        const uint32_t pa = read32(ph + 12);
        const uint32_t filesz = read32(ph + 16);
        const uint32_t memsz = read32(ph + 20);
        const uint32_t flags = read32(ph + 24);
        const uint32_t align = read32(ph + 28);
        if (!memsz || filesz > memsz || (uint64_t)off + filesz > n)
            return fail("segmento PT_LOAD excede el archivo o tiene tamano invalido");
        // p_align must be a power of two when present. The (va - off) % align congruence of the generic ELF ABI is
        // NOT required: segments are copied (not mmap'ed) and the PSP loader ignores it, so real EBOOTs
        // (e.g. align 0x10000 with a small file offset) would be rejected.
        if (align > 1 && (align & (align - 1u)))
            return fail("alineacion PT_LOAD invalida (no es potencia de dos)");
        const uint64_t va_end = (uint64_t)va + memsz;
        const uint64_t dst = (uint64_t)(va & mem_mask);
        if (va_end > 0x100000000ull || dst + memsz > memory_size)
            return fail("segmento PT_LOAD excede la memoria PSP o desborda la direccion");
        if (!loaded) modinfo_off = pa & 0x7FFFFFFFu;
        loaded = true;
        if ((flags & 1u) && (uint64_t)entry >= va && (uint64_t)entry < va_end)
            entry_executable = true;
    }
    if (!loaded) return fail("no contiene segmentos PT_LOAD");
    if (!entry_executable) return fail("el punto de entrada no pertenece a un segmento ejecutable");
    if (!modinfo_off || (uint64_t)modinfo_off + 52u > n)
        return fail("tabla de informacion del modulo ausente o truncada");

    ImageInfo info;
    info.phoff = phoff;
    info.phnum = phnum;
    info.modinfo_off = modinfo_off;
    info.gp = read32(d + modinfo_off + 32);
    info.import_begin = read32(d + modinfo_off + 44);
    info.import_end = read32(d + modinfo_off + 48);
    if ((info.import_begin == 0) != (info.import_end == 0) ||
        (info.import_begin && ((info.import_begin & 3u) ||
         (info.import_end & 3u) || info.import_end <= info.import_begin ||
         // the table range is given as guest virtual addresses (0x088xxxxx): compare the mapped offset, not the VA
         (uint64_t)(info.import_begin & mem_mask) + (info.import_end - info.import_begin) > memory_size)))
        return fail("rango de importaciones invalido");
    *out = info;
    if (error) *error = nullptr;
    return true;
}

static inline bool load_image(const uint8_t* d, size_t n, uint8_t* memory,
                              size_t memory_bytes, uint32_t mem_mask,
                              ImageInfo* out, const char** error = nullptr) {
    if (!memory || (uint64_t)mem_mask + 1u > memory_bytes) {
        if (error) *error = "memoria guest insuficiente";
        return false;
    }
    ImageInfo info;
    if (!validate(d, n, mem_mask, &info, error)) return false;
    // validate() checks every PT_LOAD before the first write, so rejection
    // cannot leave guest RAM partially modified.
    for (uint32_t i = 0; i < info.phnum; ++i) {
        const uint8_t* ph = d + info.phoff + (size_t)32u * i;
        if (read32(ph) != 1u) continue;
        const uint32_t off = read32(ph + 4);
        const uint32_t va = read32(ph + 8);
        const uint32_t filesz = read32(ph + 16);
        const uint32_t memsz = read32(ph + 20);
        const size_t dst = (size_t)(va & mem_mask);
        std::memcpy(memory + dst, d + off, filesz);
        if (memsz > filesz) std::memset(memory + dst + filesz, 0, memsz - filesz);
    }
    *out = info;
    return true;
}

} // namespace ttt_elf

#include "../../runtime/core/boot/elf_validate.h"
#include <cstdio>
#include <cstring>
#include <vector>

static void w16(std::vector<uint8_t>& b, size_t p, uint16_t v) {
    b[p] = (uint8_t)v; b[p + 1] = (uint8_t)(v >> 8);
}
static void w32(std::vector<uint8_t>& b, size_t p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) b[p + i] = (uint8_t)(v >> (i * 8));
}
static std::vector<uint8_t> valid_elf() {
    std::vector<uint8_t> b(0x240, 0);
    b[0]=0x7F; b[1]='E'; b[2]='L'; b[3]='F'; b[4]=1; b[5]=1; b[6]=1;
    w16(b,16,2); w16(b,18,8); w32(b,20,1);
    w32(b,24,0x08800000); w32(b,28,52);
    w16(b,40,52); w16(b,42,32); w16(b,44,2);
    // PT_NOTE before PT_LOAD: module info must come from the first load segment.
    w32(b,52,4);
    w32(b,84,1); w32(b,88,0x100); w32(b,92,0x08800000);
    w32(b,96,0x100); w32(b,100,0x80); w32(b,104,0x100);
    w32(b,108,5); w32(b,112,0x100);
    w32(b,0x100+32,0x08812340);
    w32(b,0x100+44,0x00000F00); w32(b,0x100+48,0x00000F20);
    b[0x150]=0xA5; b[0x151]=0x5A;
    return b;
}
static bool rejects(std::vector<uint8_t> b) {
    std::vector<uint8_t> memory(0x1000, 0xCC);
    ttt_elf::ImageInfo info;
    const bool accepted = ttt_elf::load_image(b.data(), b.size(), memory.data(), memory.size(), 0x0FFF, &info);
    return !accepted && memory[0] == 0xCC && memory[0xFF] == 0xCC;
}
int main() {
    auto b=valid_elf();
    ttt_elf::ImageInfo info;
    const char* error=nullptr;
    std::vector<uint8_t> memory(0x1000, 0xCC);
    if (!ttt_elf::load_image(b.data(),b.size(),memory.data(),memory.size(),0x0FFF,&info,&error)) {
        std::fprintf(stderr,"valid ELF rejected: %s\n",error?error:"unknown"); return 1;
    }
    if (info.phoff!=52 || info.phnum!=2 || info.modinfo_off!=0x100 ||
        info.gp!=0x08812340 || info.import_begin!=0x00000F00 ||
        info.import_end!=0x00000F20) return 2;
    if (memory[0x50]!=0xA5 || memory[0x51]!=0x5A || memory[0x80]!=0 || memory[0xFF]!=0) return 12;

    auto bad=b; bad[4]=2; if (!rejects(bad)) return 3;
    bad=b; w32(bad,28,0xFFFFFFF0); if (!rejects(bad)) return 4;
    bad=b; w32(bad,100,0x101); if (!rejects(bad)) return 5; // filesz > memsz
    bad=b; w32(bad,92,0xFFFFFFF0); if (!rejects(bad)) return 6; // VA overflow
    bad=b; w32(bad,92,0x09FFFFFF); if (!rejects(bad)) return 7; // PSP RAM overrun
    bad=b; w32(bad,112,3); if (!rejects(bad)) return 8; // non-power-of-two alignment
    bad=b; w32(bad,108,4); if (!rejects(bad)) return 9; // entry not executable
    bad=b; w32(bad,0x100+48,0x1004); if (!rejects(bad)) return 10;
    bad=b; w32(bad,88,0xFFFFFFF0); if (!rejects(bad)) return 11; // file range overflow
    // Real PSP EBOOTs: large p_align without (va - off) congruence, and import table given as guest VAs.
    {
        auto real = b;
        w32(real,112,0x10000);                              // p_align 64 KiB, off 0x100, va 0x08800000: not congruent
        w32(real,0x100+44,0x08800F00); w32(real,0x100+48,0x08800F20);  // VA range, masked inside RAM
        std::vector<uint8_t> mem(0x1000, 0xCC);
        ttt_elf::ImageInfo ri; const char* why = nullptr;
        if (!ttt_elf::load_image(real.data(), real.size(), mem.data(), mem.size(), 0x0FFF, &ri, &why)) {
            std::fprintf(stderr, "real-style ELF rejected: %s\n", why ? why : "?"); return 13;
        }
        if (ri.import_begin != 0x08800F00 || ri.import_end != 0x08800F20) return 14;
        auto over = real; w32(over,0x100+48,0x08801004);   // masked range ends past RAM
        if (!rejects(over)) return 15;
    }
    std::puts("ELF loader: segment copy, BSS zeroing, 9 malformed images and real-style EBOOT headers passed");
    return 0;
}

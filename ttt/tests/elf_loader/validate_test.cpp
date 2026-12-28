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
    w32(b,0x120+32,0x08812340);
    w32(b,0x120+44,0x08900000); w32(b,0x120+48,0x08900020);
    return b;
}
static bool rejects(std::vector<uint8_t> b) {
    ttt_elf::ImageInfo info;
    return !ttt_elf::validate(b.data(), b.size(), 0x0FFFFFFF, &info);
}
int main() {
    auto b=valid_elf();
    ttt_elf::ImageInfo info;
    const char* error=nullptr;
    if (!ttt_elf::validate(b.data(),b.size(),0x0FFFFFFF,&info,&error)) {
        std::fprintf(stderr,"valid ELF rejected: %s\n",error?error:"unknown"); return 1;
    }
    if (info.phoff!=52 || info.phnum!=2 || info.modinfo_off!=0x100 ||
        info.gp!=0x08812340 || info.import_begin!=0x08900000 ||
        info.import_end!=0x08900020) return 2;

    auto bad=b; bad[4]=2; if (!rejects(bad)) return 3;
    bad=b; w32(bad,28,0xFFFFFFF0); if (!rejects(bad)) return 4;
    bad=b; w32(bad,100,0x101); if (!rejects(bad)) return 5; // filesz > memsz
    bad=b; w32(bad,92,0xFFFFFFF0); if (!rejects(bad)) return 6; // VA overflow
    bad=b; w32(bad,92,0x09FFFFFF); if (!rejects(bad)) return 7; // PSP RAM overrun
    bad=b; w32(bad,112,3); if (!rejects(bad)) return 8; // non-power-of-two alignment
    bad=b; w32(bad,108,4); if (!rejects(bad)) return 9; // entry not executable
    bad=b; w32(bad,0x120+48,0x10000000); if (!rejects(bad)) return 10;
    bad=b; w32(bad,88,0xFFFFFFF0); if (!rejects(bad)) return 11; // file range overflow
    std::puts("ELF loader validation: valid image and 9 malformed variants passed");
    return 0;
}

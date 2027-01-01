#include "dr_chd.h"
#include <stdint.h>

/* Character preview does not open CHD stages. These stubs keep the renderer's
   optional stage path inert until a separate stage-preview adapter is added. */
struct DrChd { int unused; };

extern "C" DrChd *dr_chd_open_path(const char *) { return 0; }
extern "C" uint64_t dr_chd_logical_size(const DrChd *) { return 0; }
extern "C" int dr_chd_iso_find(DrChd *, const char *, uint64_t *, uint64_t *) { return 0; }
extern "C" int64_t dr_chd_read(DrChd *, uint64_t, void *, size_t) { return -1; }
extern "C" void dr_chd_close(DrChd *) {}

extern "C" int Studio_ComposePartsEx(
    const uint8_t *, uint32_t, const uint8_t *, uint32_t,
    const uint8_t *const *, const uint32_t *, const uint8_t *const *, const uint32_t *,
    const int *, const uint8_t *const *, const uint32_t *,
    const uint8_t *const *, const uint32_t *, const int *,
    uint8_t **, uint32_t *, uint8_t **, uint32_t *) {
    /* The creator supplies a fully composed native PAK as customBodyPak. */
    return 0;
}
extern "C" void Studio_ApplyNativePaint(uint8_t *, uint32_t, const uint8_t *,
                                         uint32_t, uint32_t, uint32_t, uint32_t) {}

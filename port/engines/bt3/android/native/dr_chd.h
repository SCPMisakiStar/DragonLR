#ifndef DRAGONLR_PREVIEW_DR_CHD_H
#define DRAGONLR_PREVIEW_DR_CHD_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct DrChd DrChd;
DrChd *dr_chd_open_path(const char *path);
uint64_t dr_chd_logical_size(const DrChd *chd);
int dr_chd_iso_find(DrChd *chd, const char *path, uint64_t *offset, uint64_t *size);
int64_t dr_chd_read(DrChd *chd, uint64_t offset, void *out, size_t size);
void dr_chd_close(DrChd *chd);
#ifdef __cplusplus
}
#endif
#endif

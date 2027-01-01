#ifndef DRAGONLR_STUDIO_PREVIEW_BRIDGE_H
#define DRAGONLR_STUDIO_PREVIEW_BRIDGE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int StudioPreview_ExtractAfsEntry(const char *gameDataDir, const char *afsName,
                                  int index0, uint8_t **outBytes, uint32_t *outSize);
#ifdef __cplusplus
}
#endif
#endif

#ifndef PORT_MODS_ORIENTATION_H
#define PORT_MODS_ORIENTATION_H

#ifdef __cplusplus
extern "C" {
#endif

/* Per-mod display requests. A failed, disabled or unloaded mod releases its request. */
void ModsOrientation_Request(int mod, int portrait);
void ModsOrientation_Clear(int mod);
void ModsOrientation_Reset(void);
/* Read-only snapshot for the renderer; nonzero while a mod requests portrait. */
int ModsOrientation_IsPortrait(void);

#ifdef __cplusplus
}
#endif
#endif

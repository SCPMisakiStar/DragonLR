#ifndef PORT_SETTINGS_H
#define PORT_SETTINGS_H

/* Shared setting for all modern menu implementations in the port. */
int Port_ModernMenusEnabled(void);
void Port_ModernMenusSetEnabled(int enabled);

/* Keeps the modern roster's 3D preview projection widescreen while menu mode is active. */
void Port_ModernPreviewWideSet(int enabled);

#endif

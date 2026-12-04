#ifndef PORT_SETTINGS_H
#define PORT_SETTINGS_H

/* Shared setting for port-provided modern menu implementations. */
int Port_ModernMenusEnabled(void);
void Port_ModernMenusSetEnabled(int enabled);

/* Lets the 3D roster preview use widescreen projection while menus are open. */
void Port_ModernPreviewWideSet(int enabled);

#endif

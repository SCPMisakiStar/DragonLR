#ifndef PORT_SETTINGS_H
#define PORT_SETTINGS_H

/* Allows the character preview to use widescreen projection while a menu is open. */
void Port_ModernPreviewWideSet(int enabled);

/* True when the launcher has enabled the optional modern gameplay mode. */
int Port_GameplayModern(void);

#endif

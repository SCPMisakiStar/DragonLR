#ifndef PORT_MENU_MARKERS_H
#define PORT_MENU_MARKERS_H

/*
 * DragonLR-specific marker IDs for modern menu rendering.
 *
 * Do not reuse the older port's 0x22-0x27 IDs: DragonLR assigns
 * 0x22-0x34 to widescreen menu anchors and related layout controls.
 */
#define PORT_MENU_MARKER_HIDE_ORIGINAL_BEGIN 0x35
#define PORT_MENU_MARKER_HIDE_ORIGINAL_END   0x36
#define PORT_MENU_MARKER_WHOLE_2D_BEGIN      0x37
#define PORT_MENU_MARKER_WHOLE_2D_END        0x38

/* Bracket original menu drawing and modern-selector 2D that must span the wide viewport. */
void Port_MenuModernHideOriginal(int hidden);
void Port_MenuModernWhole2D(int enabled);

#endif

#ifndef PORT_UI_ANDROID_H
#define PORT_UI_ANDROID_H

#ifdef __cplusplus
extern "C" {
#endif

/* Calls the Android activity's touch-editor screen on the UI/render thread. */
void PortAndroidUi_OpenTouchEditor(void);

/* Returns from the Android game activity to the app launcher. */
void PortAndroidUi_ReturnToLauncher(void);

#ifdef __cplusplus
}
#endif

#endif

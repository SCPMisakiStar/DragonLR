#ifndef PORT_UI_ANDROID_H
#define PORT_UI_ANDROID_H

#ifdef __cplusplus
extern "C" {
#endif

/* Calls the Android activity's touch-editor screen on the UI/render thread. */
void PortAndroidUi_OpenTouchEditor(void);

/* Ends this game process and starts it again with the same game, at once (settings that are read only at start).
   Not for use during an online session: the match would be lost. */
void PortAndroidUi_RestartGame(void);

/* Returns from the Android game activity to the app launcher. */
void PortAndroidUi_ReturnToLauncher(void);

#ifdef __cplusplus
}
#endif

#endif

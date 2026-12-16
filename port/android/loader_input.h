#ifndef DRAGONLR_ANDROID_LOADER_INPUT_H
#define DRAGONLR_ANDROID_LOADER_INPUT_H

#include <jni.h>

void Android_InputSetGameRunning(bool running);
bool Android_InputIsGameRunning(void);
void Android_InputButton(jint button, jboolean down);
void Android_InputAxis(jint axis, jint value);

#endif

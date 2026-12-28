#ifndef GS_INPUT_STICK_H
#define GS_INPUT_STICK_H

/* Pure conversion between SDL stick axes and the byte/float representation
   consumed by the original game's pad system. No SDL or online state. */
void PortInput_StickBytes(int deadzone, int x, int y, unsigned char *bx, unsigned char *by);
void PortInput_GameStick(const unsigned char bytes[2], float out[2], int *dir);

#endif

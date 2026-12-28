#ifndef PLAT_SETTINGS_H
#define PLAT_SETTINGS_H

/* Reads a numeric setting from bt3_settings.txt, using def when absent. */
int Port_Setting(const char *name, int def);

/* Changes whenever the file was read again because the launcher changed it while the game was running. */
int Port_SettingsGeneration(void);

/* Nonzero when the launcher option "Gameplay moderno" is enabled. */
int Port_GameplayModern(void);
int Port_GameplayLinkedTransformations(void);
int Port_GameplayTtt(void);
int Port_GameplayModernControls(void);
int Port_GameplayClassicControls(void);

#endif

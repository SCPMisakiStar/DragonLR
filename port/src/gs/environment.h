/* Cross-renderer environmental state shared by the game, Lua mods and render back ends. */
#ifndef PORT_ENVIRONMENT_H
#define PORT_ENVIRONMENT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum PortEnvironmentWeather {
    PORT_ENV_WEATHER_CLEAR = 0,
    PORT_ENV_WEATHER_CLOUDY,
    PORT_ENV_WEATHER_RAIN,
    PORT_ENV_WEATHER_STORM,
    PORT_ENV_WEATHER_SNOW
} PortEnvironmentWeather;

typedef struct PortEnvironmentState {
    unsigned revision;
    int enabled;
    int native_rain_control;   /* 1: Lua owns the native rain switch */
    int native_rain_enabled;   /* compatibility switch; intensity is authoritative when supplied */
    float native_rain_intensity; /* 0..1 density of the original rain particles */
    float time_hours;          /* 0 <= hour < 24 */
    float ambient[3];          /* RGB multiplier, 0..2 */
    float sun_color[3];        /* RGB, 0..1 */
    float sun_direction[3];    /* normalized direction */
    float fog_color[3];        /* RGB, 0..1 */
    float fog_start;           /* stage-space distance, >= 0 */
    float fog_end;             /* stage-space distance, > fog_start */
    float fog_density;         /* 0..1 */
    PortEnvironmentWeather weather;
    float weather_intensity;  /* 0..1 */
    float ripple_rate;         /* rain ground-impact spawn rate, 0..100 percent */
    float wind[2];             /* normalized horizontal direction/speed, -1..1 */
} PortEnvironmentState;

/* Reset to a disabled, neutral environment. Safe from the game and render threads. */
void PortEnvironment_Reset(void);

/* Publish a complete environmental snapshot. Inputs are validated and clamped before publication.
   Returns 1 on success, 0 for a null input. This API changes render state only, never battle state. */
int PortEnvironment_Set(const PortEnvironmentState *state);

/* Copy the latest complete snapshot. Returns 0 only for a null output pointer. */
int PortEnvironment_Read(PortEnvironmentState *out);

#ifdef __cplusplus
}
#endif
#endif

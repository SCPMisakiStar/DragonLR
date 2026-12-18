#include "environment.h"

#include <math.h>
#include <pthread.h>
#include <string.h>

static pthread_mutex_t sEnvironmentLock = PTHREAD_MUTEX_INITIALIZER;
static PortEnvironmentState sEnvironment;
static unsigned sEnvironmentRevision;
static int sEnvironmentInitialized;

static float finite_or(float value, float fallback) {
    return isfinite(value) ? value : fallback;
}

static float clampf(float value, float low, float high, float fallback) {
    value = finite_or(value, fallback);
    return value < low ? low : value > high ? high : value;
}

static void defaults(PortEnvironmentState *out) {
    memset(out, 0, sizeof(*out));
    out->time_hours = 12.0f;
    out->ambient[0] = out->ambient[1] = out->ambient[2] = 1.0f;
    out->sun_color[0] = out->sun_color[1] = out->sun_color[2] = 1.0f;
    out->sun_direction[1] = -1.0f;
    out->fog_color[0] = out->fog_color[1] = out->fog_color[2] = 0.5f;
    out->fog_start = 10000.0f;
    out->fog_end = 20000.0f;
    out->weather = PORT_ENV_WEATHER_CLEAR;
    out->ripple_rate = 100.0f;
    out->native_rain_intensity = 1.0f;
}

static void initialize_locked(void) {
    if (!sEnvironmentInitialized) {
        defaults(&sEnvironment);
        sEnvironmentInitialized = 1;
    }
}

void PortEnvironment_Reset(void) {
    PortEnvironmentState next;
    defaults(&next);
    pthread_mutex_lock(&sEnvironmentLock);
    next.revision = ++sEnvironmentRevision;
    sEnvironment = next;
    sEnvironmentInitialized = 1;
    pthread_mutex_unlock(&sEnvironmentLock);
}

int PortEnvironment_Set(const PortEnvironmentState *state) {
    PortEnvironmentState next;
    float length;
    int i;

    if (state == NULL) {
        return 0;
    }
    next = *state;
    next.enabled = state->enabled != 0;
    next.native_rain_control = state->native_rain_control != 0;
    next.native_rain_enabled = state->native_rain_enabled != 0;
    next.native_rain_intensity = clampf(state->native_rain_intensity, 0.0f, 1.0f,
                                         next.native_rain_enabled ? 1.0f : 0.0f);
    next.time_hours = clampf(state->time_hours, 0.0f, 24.0f, 12.0f);
    if (next.time_hours >= 24.0f) {
        next.time_hours = 0.0f;
    }
    for (i = 0; i < 3; i++) {
        next.ambient[i] = clampf(state->ambient[i], 0.0f, 2.0f, 1.0f);
        next.sun_color[i] = clampf(state->sun_color[i], 0.0f, 1.0f, 1.0f);
        next.sun_direction[i] = clampf(state->sun_direction[i], -1000000.0f, 1000000.0f, 0.0f);
        next.fog_color[i] = clampf(state->fog_color[i], 0.0f, 1.0f, 0.5f);
    }
    length = sqrtf(next.sun_direction[0] * next.sun_direction[0] +
                   next.sun_direction[1] * next.sun_direction[1] +
                   next.sun_direction[2] * next.sun_direction[2]);
    if (!isfinite(length) || length < 0.0001f) {
        next.sun_direction[0] = 0.0f;
        next.sun_direction[1] = -1.0f;
        next.sun_direction[2] = 0.0f;
    } else {
        for (i = 0; i < 3; i++) {
            next.sun_direction[i] /= length;
        }
    }
    next.fog_start = clampf(state->fog_start, 0.0f, 1000000.0f, 10000.0f);
    next.fog_end = clampf(state->fog_end, 0.0f, 1000000.0f, 20000.0f);
    if (next.fog_end <= next.fog_start) {
        next.fog_end = next.fog_start < 999999.0f ? next.fog_start + 1.0f : 1000000.0f;
        if (next.fog_start >= next.fog_end) {
            next.fog_start = next.fog_end - 1.0f;
        }
    }
    next.fog_density = clampf(state->fog_density, 0.0f, 1.0f, 0.0f);
    if (state->weather < PORT_ENV_WEATHER_CLEAR || state->weather > PORT_ENV_WEATHER_SNOW) {
        next.weather = PORT_ENV_WEATHER_CLEAR;
    }
    next.weather_intensity = clampf(state->weather_intensity, 0.0f, 1.0f, 0.0f);
    next.ripple_rate = clampf(state->ripple_rate, 0.0f, 100.0f, 100.0f);
    next.wind[0] = clampf(state->wind[0], -1.0f, 1.0f, 0.0f);
    next.wind[1] = clampf(state->wind[1], -1.0f, 1.0f, 0.0f);

    pthread_mutex_lock(&sEnvironmentLock);
    initialize_locked();
    next.revision = ++sEnvironmentRevision;
    sEnvironment = next;
    pthread_mutex_unlock(&sEnvironmentLock);
    return 1;
}

int PortEnvironment_Read(PortEnvironmentState *out) {
    if (out == NULL) {
        return 0;
    }
    pthread_mutex_lock(&sEnvironmentLock);
    initialize_locked();
    *out = sEnvironment;
    pthread_mutex_unlock(&sEnvironmentLock);
    return 1;
}

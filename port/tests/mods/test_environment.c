#include "environment.h"

#include <assert.h>
#include <math.h>
#include <string.h>

int main(void) {
    PortEnvironmentState state, readback;

    PortEnvironment_Reset();
    assert(PortEnvironment_Read(&readback));
    assert(readback.enabled == 0);
    assert(readback.native_rain_control == 0);
    assert(readback.native_rain_enabled == 0);
    assert(readback.native_rain_intensity == 1.0f);
    assert(readback.time_hours == 12.0f);
    assert(readback.weather == PORT_ENV_WEATHER_CLEAR);

    memset(&state, 0, sizeof(state));
    state.enabled = 1;
    state.native_rain_control = -1;
    state.native_rain_enabled = 2;
    state.native_rain_intensity = 0.35f;
    state.time_hours = 25.0f;
    state.ambient[0] = 3.0f;
    state.ambient[1] = -1.0f;
    state.ambient[2] = NAN;
    state.sun_color[0] = 0.25f;
    state.sun_color[1] = 0.5f;
    state.sun_color[2] = 1.5f;
    state.sun_direction[0] = 3.0f;
    state.sun_direction[1] = 4.0f;
    state.sun_direction[2] = 0.0f;
    state.fog_color[0] = 0.1f;
    state.fog_color[1] = 0.2f;
    state.fog_color[2] = 0.3f;
    state.fog_start = 80.0f;
    state.fog_end = 20.0f;
    state.fog_density = 2.0f;
    state.weather = PORT_ENV_WEATHER_STORM;
    state.weather_intensity = 0.75f;
    state.wind[0] = -2.0f;
    state.wind[1] = 0.5f;

    assert(PortEnvironment_Set(&state));
    assert(PortEnvironment_Read(&readback));
    assert(readback.enabled == 1);
    assert(readback.native_rain_control == 1);
    assert(readback.native_rain_enabled == 1);
    assert(fabsf(readback.native_rain_intensity - 0.35f) < 0.0001f);
    assert(readback.time_hours == 0.0f);
    assert(readback.ambient[0] == 2.0f);
    assert(readback.ambient[1] == 0.0f);
    assert(readback.ambient[2] == 1.0f);
    assert(readback.sun_color[2] == 1.0f);
    assert(fabsf(readback.sun_direction[0] - 0.6f) < 0.0001f);
    assert(fabsf(readback.sun_direction[1] - 0.8f) < 0.0001f);
    assert(readback.fog_end > readback.fog_start);
    assert(readback.fog_density == 1.0f);
    assert(readback.weather == PORT_ENV_WEATHER_STORM);
    assert(readback.weather_intensity == 0.75f);
    assert(readback.wind[0] == -1.0f);
    assert(readback.wind[1] == 0.5f);
    assert(readback.revision != 0);

    assert(!PortEnvironment_Set(NULL));
    assert(!PortEnvironment_Read(NULL));
    PortEnvironment_Reset();
    assert(PortEnvironment_Read(&readback));
    assert(readback.enabled == 0);
    return 0;
}

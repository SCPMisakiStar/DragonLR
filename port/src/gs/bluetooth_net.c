/*
 * Independent Bluetooth Classic RFCOMM backend.
 *
 * Android owns device discovery, permissions and the RFCOMM stream in BluetoothTransport.java.
 * This file owns only the BT3 session protocol and exchanges the same 18-byte pad snapshots as LAN.
 * Protocol v4 adds per-tick ACK frames without changing the fixed RFCOMM frame size.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>
#include <jni.h>

#include "online_seam.h"

enum {
    BTL_MAGIC = 0x31425454u, /* "TTB1" */
    BTL_VERSION = 4,
    BTL_HELLO = 1,
    BTL_HELLO_ACK = 2,
    BTL_INPUT = 3,
    BTL_BYE = 4,
    BTL_SYNC = 5,
    BTL_ACK = 6,
    BTL_PAD_BYTES = 18,
    BTL_HEADER_BYTES = 10,
    BTL_FRAME_BYTES = BTL_HEADER_BYTES + BTL_PAD_BYTES,
    BTL_CONNECT_TIMEOUT_MS = 120000,
    BTL_HANDSHAKE_TIMEOUT_MS = 15000,
    BTL_TICK_TIMEOUT_MS = 6000
};

enum { BTL_ANDROID_IDLE = 0, BTL_ANDROID_PERMISSION = 1, BTL_ANDROID_DISCOVERING = 2,
       BTL_ANDROID_WAITING = 3, BTL_ANDROID_CONNECTING = 4, BTL_ANDROID_CONNECTED = 5,
       BTL_ANDROID_ERROR = -1 };

static int sActive, sMe, sSession;
static int sConnecting, sHaveRemote;
static int sHaveAck;
static int sTickMapReady;
static int sTickRebasePending;
static unsigned sTickLocalBase, sTickRemoteBase;
static uint64_t sConnectDeadline, sHandshakeDeadline, sLastHello;
static unsigned sTick;
static uint8_t sLocal[BTL_PAD_BYTES], sRemote[BTL_PAD_BYTES];
static jobject sActivity;
static jclass sActivityClass;
static jmethodID sStartHost, sStartDiscovery, sConnect, sStatus, sDeviceCount;
static jmethodID sDeviceName, sDeviceAddress, sError, sRead, sWrite, sStopDiscovery, sStop;
static jbyteArray sFrameArray;

extern int Port_PadRead(int socket, unsigned char *data);
extern int Port_SessionAsked(void);
extern void Port_SessionReturn(void);

static JNIEnv *bridge_env(void) {
    return (JNIEnv *)SDL_GetAndroidJNIEnv();
}

static int bridge_ready(void) {
    JNIEnv *env = bridge_env();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return 0;
    if (sActivity != NULL && sFrameArray != NULL &&
        (*env)->IsSameObject(env, activity, sActivity)) return 1;

    if (sActivity != NULL) (*env)->DeleteGlobalRef(env, sActivity);
    if (sActivityClass != NULL) (*env)->DeleteGlobalRef(env, sActivityClass);
    if (sFrameArray != NULL) (*env)->DeleteGlobalRef(env, sFrameArray);
    sActivity = (*env)->NewGlobalRef(env, activity);
    jclass local = (*env)->GetObjectClass(env, activity);
    sActivityClass = local != NULL ? (jclass)(*env)->NewGlobalRef(env, local) : NULL;
    if (local != NULL) (*env)->DeleteLocalRef(env, local);
    if (sActivity == NULL || sActivityClass == NULL) return 0;

#define BTL_METHOD(field, name, sig) s##field = (*env)->GetMethodID(env, sActivityClass, name, sig)
    BTL_METHOD(StartHost, "portBluetoothStartHost", "()V");
    BTL_METHOD(StartDiscovery, "portBluetoothStartDiscovery", "()V");
    BTL_METHOD(Connect, "portBluetoothConnect", "(Ljava/lang/String;)V");
    BTL_METHOD(Status, "portBluetoothStatus", "()I");
    BTL_METHOD(DeviceCount, "portBluetoothDeviceCount", "()I");
    BTL_METHOD(DeviceName, "portBluetoothDeviceName", "(I)Ljava/lang/String;");
    BTL_METHOD(DeviceAddress, "portBluetoothDeviceAddress", "(I)Ljava/lang/String;");
    BTL_METHOD(Error, "portBluetoothError", "()Ljava/lang/String;");
    BTL_METHOD(Read, "portBluetoothRead", "([BI)I");
    BTL_METHOD(Write, "portBluetoothWrite", "([B)Z");
    BTL_METHOD(StopDiscovery, "portBluetoothStopDiscovery", "()V");
    BTL_METHOD(Stop, "portBluetoothStop", "()V");
#undef BTL_METHOD
    {
        jbyteArray local_frame = (*env)->NewByteArray(env, BTL_FRAME_BYTES);
        if (local_frame == NULL || (*env)->ExceptionCheck(env)) {
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
            return 0;
        }
        sFrameArray = (jbyteArray)(*env)->NewGlobalRef(env, local_frame);
        (*env)->DeleteLocalRef(env, local_frame);
    }
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    return sStartHost && sStartDiscovery && sConnect && sStatus && sDeviceCount &&
           sDeviceName && sDeviceAddress && sError && sRead && sWrite &&
           sStopDiscovery && sStop && sFrameArray;
}

static int bridge_status(void) {
    JNIEnv *env = bridge_env();
    if (!bridge_ready()) return BTL_ANDROID_ERROR;
    jint status = (*env)->CallIntMethod(env, sActivity, sStatus);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return BTL_ANDROID_ERROR; }
    return (int)status;
}

static void bridge_start_host(void) {
    JNIEnv *env = bridge_env();
    if (bridge_ready()) (*env)->CallVoidMethod(env, sActivity, sStartHost);
    if (env != NULL && (*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
}

static void bridge_connect(const char *address) {
    JNIEnv *env = bridge_env();
    if (!bridge_ready()) return;
    jstring value = (*env)->NewStringUTF(env, address != NULL ? address : "");
    if (value != NULL) {
        (*env)->CallVoidMethod(env, sActivity, sConnect, value);
        (*env)->DeleteLocalRef(env, value);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
}

static int bridge_write(const uint8_t *packet) {
    JNIEnv *env = bridge_env();
    jboolean result;
    if (!bridge_ready()) return 0;
    (*env)->SetByteArrayRegion(env, sFrameArray, 0, BTL_FRAME_BYTES, (const jbyte *)packet);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    result = (*env)->CallBooleanMethod(env, sActivity, sWrite, sFrameArray);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    return result == JNI_TRUE;
}

static int bridge_read(uint8_t *packet, int timeout_ms) {
    JNIEnv *env = bridge_env();
    jint count;
    if (!bridge_ready()) return 0;
    count = (*env)->CallIntMethod(env, sActivity, sRead, sFrameArray, (jint)timeout_ms);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    if (count != BTL_FRAME_BYTES) return 0;
    (*env)->GetByteArrayRegion(env, sFrameArray, 0, BTL_FRAME_BYTES, (jbyte *)packet);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    return 1;
}

static void bridge_stop(void) {
    JNIEnv *env = bridge_env();
    if (bridge_ready()) (*env)->CallVoidMethod(env, sActivity, sStop);
    if (env != NULL && (*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
}

static void bridge_stop_discovery(void) {
    JNIEnv *env = bridge_env();
    if (bridge_ready()) (*env)->CallVoidMethod(env, sActivity, sStopDiscovery);
    if (env != NULL && (*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
}

static int bridge_device_count(void) {
    JNIEnv *env = bridge_env();
    if (!bridge_ready()) return 0;
    jint count = (*env)->CallIntMethod(env, sActivity, sDeviceCount);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    return (int)count;
}

static void bridge_error(char *out, int capacity) {
    JNIEnv *env = bridge_env();
    jstring value;
    const char *utf;
    if (out == NULL || capacity <= 0) return;
    out[0] = '\0';
    if (!bridge_ready()) return;
    value = (jstring)(*env)->CallObjectMethod(env, sActivity, sError);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return; }
    if (value == NULL) return;
    utf = (*env)->GetStringUTFChars(env, value, NULL);
    if (utf != NULL) {
        snprintf(out, (size_t)capacity, "%s", utf);
        (*env)->ReleaseStringUTFChars(env, value, utf);
    }
    (*env)->DeleteLocalRef(env, value);
}

static void bridge_string(jmethodID method, int index, char *out, int capacity) {
    JNIEnv *env = bridge_env();
    jstring value;
    const char *utf;
    if (out == NULL || capacity <= 0) return;
    out[0] = '\0';
    if (!bridge_ready()) return;
    value = (jstring)(*env)->CallObjectMethod(env, sActivity, method, (jint)index);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return; }
    if (value == NULL) return;
    utf = (*env)->GetStringUTFChars(env, value, NULL);
    if (utf != NULL) {
        snprintf(out, (size_t)capacity, "%s", utf);
        (*env)->ReleaseStringUTFChars(env, value, utf);
    }
    (*env)->DeleteLocalRef(env, value);
}

int Port_BluetoothDiscoveryStart(void) {
    JNIEnv *env = bridge_env();
    if (!bridge_ready()) return 0;
    (*env)->CallVoidMethod(env, sActivity, sStartDiscovery);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    return 1;
}

void Port_BluetoothDiscoveryStop(void) { bridge_stop_discovery(); }
int Port_BluetoothDeviceCount(void) { return bridge_device_count(); }
int Port_BluetoothStatus(void) { return bridge_status(); }
void Port_BluetoothDeviceName(int index, char *out, int capacity) {
    bridge_string(sDeviceName, index, out, capacity);
}
void Port_BluetoothDeviceAddress(int index, char *out, int capacity) {
    bridge_string(sDeviceAddress, index, out, capacity);
}

static void put_u32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)value; p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16); p[3] = (uint8_t)(value >> 24);
}
static uint32_t get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void make_packet(uint8_t *packet, uint8_t type, unsigned tick, const uint8_t *pad) {
    memset(packet, 0, BTL_FRAME_BYTES);
    put_u32(packet, BTL_MAGIC);
    packet[4] = type;
    packet[5] = BTL_VERSION;
    put_u32(packet + 6, tick);
    if (pad != NULL) memcpy(packet + BTL_HEADER_BYTES, pad, BTL_PAD_BYTES);
}
static int read_packet(uint8_t *packet, int timeout_ms) {
    if (!bridge_read(packet, timeout_ms)) return 0;
    return get_u32(packet) == BTL_MAGIC && packet[5] == BTL_VERSION;
}
static int bt_active(void) { return sActive; }
static int bt_connecting(void) { return sConnecting; }
static int bt_session(void) { return sActive && sSession; }
static int bt_me(void) { return sMe; }
static int bt_spectating(void) { return 0; }

static void bt_session_begin(int role, const char *address, int port) {
    (void)port;
    sActive = sSession = 0;
    sTickMapReady = 0;
    sTickRebasePending = 0;
    sTickLocalBase = sTickRemoteBase = 0;
    sMe = role == 1 ? 0 : 1;
    sConnecting = 0;
    sHandshakeDeadline = 0;
    sLastHello = 0;
    fprintf(stderr, "bt3: [CONEXION][BLUETOOTH] inicio rol=%s direccion=%s protocolo=%u\n",
            role == 1 ? "anfitrion" : "cliente", address != NULL ? address : "(servidor)", BTL_VERSION);
    if (role == 1) bridge_start_host();
    else bridge_connect(address);
    if (bridge_status() == BTL_ANDROID_ERROR) {
        char detail[192];
        bridge_error(detail, sizeof(detail));
        fprintf(stderr, "bt3: Bluetooth: %s\n",
                detail[0] != '\0' ? detail : "Android could not start the RFCOMM connection");
        bridge_stop();
        return;
    }
    sConnectDeadline = SDL_GetTicksNS() + (uint64_t)BTL_CONNECT_TIMEOUT_MS * 1000000ull;
    sConnecting = 1;
}

/* Called once per vertical blank by Port_LobbyAuto. Android owns blocking RFCOMM work on worker threads. */
static void bt_background(void) {
    uint64_t now;
    int status;
    uint8_t packet[BTL_FRAME_BYTES];

    if (!sConnecting) return;
    now = SDL_GetTicksNS();
    status = bridge_status();

    if (status == BTL_ANDROID_ERROR) {
        char detail[192];
        bridge_error(detail, sizeof(detail));
        fprintf(stderr, "bt3: Bluetooth: %s\n",
                detail[0] != '\0' ? detail : "Android could not establish the RFCOMM connection");
        sConnecting = 0;
        bridge_stop();
        return;
    }
    if (status != BTL_ANDROID_CONNECTED) {
        if (now >= sConnectDeadline) {
            fprintf(stderr, "bt3: Bluetooth: connection timed out\n");
            sConnecting = 0;
            bridge_stop();
        }
        return;
    }

    if (sHandshakeDeadline == 0) {
        sHandshakeDeadline = now + (uint64_t)BTL_HANDSHAKE_TIMEOUT_MS * 1000000ull;
        fprintf(stderr, "bt3: Bluetooth: RFCOMM connected; starting game handshake as %s\n", sMe == 0 ? "host" : "client");
        sLastHello = 0;
    }
    if (now >= sHandshakeDeadline) {
        fprintf(stderr, "bt3: Bluetooth: session handshake timed out\n");
        sConnecting = 0;
        sHandshakeDeadline = 0;
        bridge_stop();
        return;
    }

    if (sMe != 0 && (sLastHello == 0 || now - sLastHello >= 100000000ull)) {
        make_packet(packet, BTL_HELLO, 0, NULL);
        if (!bridge_write(packet)) {
            fprintf(stderr, "bt3: Bluetooth: could not send handshake\n");
            sConnecting = 0;
            sHandshakeDeadline = 0;
            bridge_stop();
            return;
        }
        sLastHello = now;
    }

    if (read_packet(packet, 0)) {
        uint8_t type = packet[4];
        unsigned tick = get_u32(packet + 6);
        if (sMe == 0 && type == BTL_HELLO && tick == 0) {
            fprintf(stderr, "bt3: Bluetooth: HELLO received; sending ACK\n");
            make_packet(packet, BTL_HELLO_ACK, 0, NULL);
            if (bridge_write(packet)) {
                sActive = sSession = 1;
                sConnecting = 0;
                sHandshakeDeadline = 0;
                fprintf(stderr, "bt3: Bluetooth: player connected; RFCOMM handshake complete\n");
            }
        } else if (sMe != 0 && type == BTL_HELLO_ACK && tick == 0) {
            fprintf(stderr, "bt3: Bluetooth: HELLO_ACK received; RFCOMM handshake complete\n");
            sActive = sSession = 1;
            sConnecting = 0;
            sHandshakeDeadline = 0;
            fprintf(stderr, "bt3: Bluetooth: connected to host\n");
        }
    }
}

static unsigned bt_tick_reset_margin(unsigned base) {
    return base > 120u ? 120u : 8u;
}

/* Reciprocal reset barrier; the first peer INPUT can complete the exchange
   if it arrives after the peer has already left the barrier. */
static int bt_sync_ticks(unsigned local_tick, uint8_t *early_pad,
                         unsigned *early_tick, int *have_early) {
    uint64_t deadline = SDL_GetTicksNS() + (uint64_t)BTL_TICK_TIMEOUT_MS * 1000000ull;
    unsigned remote_tick = 0;
    int got_peer_sync = 0;
    *have_early = 0;
    fprintf(stderr, "bt3: [CONEXION][BLUETOOTH] barrera SYNC iniciada tick_local=%u\\n", local_tick);
    {
        uint8_t sync_frame[BTL_FRAME_BYTES], incoming[BTL_FRAME_BYTES];
        make_packet(sync_frame, BTL_SYNC, local_tick, NULL);
        while (sActive && SDL_GetTicksNS() < deadline && !got_peer_sync) {
            if (!bridge_write(sync_frame)) return 0;
            if (read_packet(incoming, 4)) {
            uint8_t type = incoming[4];
            remote_tick = get_u32(incoming + 6);
            if (type == BTL_BYE) return 0;
            if ((type == BTL_SYNC || type == BTL_INPUT) &&
                remote_tick < sTickRemoteBase &&
                sTickRemoteBase - remote_tick > bt_tick_reset_margin(sTickRemoteBase)) {
                if (type == BTL_SYNC) got_peer_sync = 1;
                else {
                    memcpy(early_pad, incoming + BTL_HEADER_BYTES, BTL_PAD_BYTES);
                    *early_tick = remote_tick;
                    *have_early = 1;
                    got_peer_sync = 1;
                }
            }
            }
            if (!got_peer_sync && bridge_status() != BTL_ANDROID_CONNECTED) return 0;
        }
    }
    if (!got_peer_sync) {
        fprintf(stderr, "bt3: [CONEXION][BLUETOOTH] timeout en barrera SYNC tick=%u\\n", local_tick);
        return 0;
    }
    sTickLocalBase = local_tick;
    sTickRemoteBase = remote_tick;
    sTickMapReady = 1;
    sTickRebasePending = !*have_early;
    if (*have_early) {
        uint8_t ack[BTL_FRAME_BYTES];
        make_packet(ack, BTL_ACK, *early_tick, NULL);
        (void)bridge_write(ack);
    }

    fprintf(stderr, "bt3: [CONEXION][BLUETOOTH] barrera SYNC completada base_local=%u base_remota=%u\\n",
            sTickLocalBase, sTickRemoteBase);
    return 1;
}

static int bt_remote_tick_matches(unsigned local_tick, unsigned remote_tick) {
    unsigned expected;
    if (!sTickMapReady) {
        sTickLocalBase = local_tick;
        sTickRemoteBase = remote_tick;
        sTickMapReady = 1;
        fprintf(stderr, "bt3: [CONEXION][BLUETOOTH] sincronizacion inicial local=%u remoto=%u\\n",
                local_tick, remote_tick);
        return 1;
    }
    if (local_tick < sTickLocalBase &&
        sTickLocalBase - local_tick > bt_tick_reset_margin(sTickLocalBase)) return 0;
    if (local_tick < sTickLocalBase) return 0;
    if (sTickRebasePending) {
        /* Map this peer's current engine tick to the first peer tick observed
           after the shared reset barrier; the opposite peer does the inverse. */
        sTickLocalBase = local_tick;
        sTickRemoteBase = remote_tick;
        sTickRebasePending = 0;
        fprintf(stderr, "bt3: [CONEXION][BLUETOOTH] fase ajustada local=%u remoto=%u\\n",
                local_tick, remote_tick);
        return 1;
    }
    expected = sTickRemoteBase + (local_tick - sTickLocalBase);
    return remote_tick == expected;
}

static void bt_begin_tick(unsigned tick) {
    uint64_t deadline;
    uint8_t packet[BTL_FRAME_BYTES], remote[BTL_FRAME_BYTES];
    unsigned remote_tick;
    if (!sActive) return;
    sTick = tick;
    memset(sLocal, 0xFF, 2);
    memset(sLocal + 2, 0x80, 4);
    memset(sLocal + 6, 0, BTL_PAD_BYTES - 6);
    if (!Port_PadRead(0, sLocal)) {
        memset(sLocal, 0xFF, 2);
        memset(sLocal + 2, 0x80, 4);
        memset(sLocal + 6, 0, BTL_PAD_BYTES - 6);
    }
    sHaveRemote = 0;
    if (sTickMapReady && tick < sTickLocalBase &&
        sTickLocalBase - tick > bt_tick_reset_margin(sTickLocalBase)) {
        if (!bt_sync_ticks(tick, sRemote, &remote_tick, &sHaveRemote)) {
            fprintf(stderr, "bt3: Bluetooth: synchronization barrier failed at tick %u\\n", tick);
            make_packet(packet, BTL_BYE, tick, NULL);
            bridge_write(packet);
            sActive = sSession = 0;
            bridge_stop();
            if (Port_SessionAsked()) Port_SessionReturn();
            return;
        }
    }
    make_packet(packet, BTL_INPUT, tick, sLocal);
    deadline = SDL_GetTicksNS() + (uint64_t)BTL_TICK_TIMEOUT_MS * 1000000ull;
    {
        uint64_t last_send = 0;
        sHaveAck = 0;
        while (sActive && (!sHaveRemote || !sHaveAck) && SDL_GetTicksNS() < deadline) {
            uint64_t now = SDL_GetTicksNS();
            /* Keep RFCOMM's bounded Android frame queue from filling with duplicates. */
            if (!sHaveAck && (last_send == 0 || now - last_send >= 16000000ull)) {
                if (!bridge_write(packet)) break;
                last_send = now;
            }
            if (read_packet(remote, 4)) {
                uint8_t type = remote[4];
                remote_tick = get_u32(remote + 6);
                if (type == BTL_BYE) {
                    fprintf(stderr, "bt3: Bluetooth: the other player disconnected\\n");
                    sActive = sSession = 0;
                    bridge_stop();
                    if (Port_SessionAsked()) Port_SessionReturn();
                    return;
                }
                if (type == BTL_ACK && remote_tick == tick) {
                    sHaveAck = 1;
                } else if (type == BTL_INPUT && bt_remote_tick_matches(tick, remote_tick)) {
                    memcpy(sRemote, remote + BTL_HEADER_BYTES, BTL_PAD_BYTES);
                    sHaveRemote = 1;
                    make_packet(packet, BTL_ACK, remote_tick, NULL);
                    if (!bridge_write(packet)) break;
                    make_packet(packet, BTL_INPUT, tick, sLocal);
                }
            }
            if (bridge_status() != BTL_ANDROID_CONNECTED) break;
            if (!sHaveRemote || !sHaveAck) SDL_Delay(1);
        }
    }
    if (!sHaveRemote || !sHaveAck) {
        fprintf(stderr, "bt3: Bluetooth: input/ACK timeout tick=%u remote=%d ack=%d\\n",
                tick, sHaveRemote, sHaveAck);
        make_packet(packet, BTL_BYE, tick, NULL);
        bridge_write(packet);
        sActive = sSession = 0;
        bridge_stop();
        if (Port_SessionAsked()) Port_SessionReturn();
    }
}

static void bt_input(int player, unsigned char *data) {
    if (data == NULL || player < 0 || player > 1 || !sActive) return;
    memcpy(data, player == sMe ? sLocal : sRemote, BTL_PAD_BYTES);
}
static void bt_leave(void) {
    uint8_t packet[BTL_FRAME_BYTES];
    if (sActive) {
        make_packet(packet, BTL_BYE, sTick, NULL);
        bridge_write(packet);
    }
    sActive = sSession = 0;
    bridge_stop();
    if (Port_SessionAsked()) Port_SessionReturn();
}
static void bt_session_end(void) {
    sActive = sSession = 0;
    sConnecting = 0;
    sHandshakeDeadline = 0;
    sTickMapReady = 0;
    sTickLocalBase = sTickRemoteBase = 0;
    bridge_stop();
}
static unsigned bt_tick(void) { return sTick; }
static int bt_resim(void) { return 0; }

static const PortOnlineBackend sBluetoothBackend = {
    .active = bt_active,
    .connecting = bt_connecting,
    .background = bt_background,
    .session = bt_session,
    .me = bt_me,
    .spectating = bt_spectating,
    .begin_tick = bt_begin_tick,
    .input = bt_input,
    .leave = bt_leave,
    .session_begin = bt_session_begin,
    .session_end = bt_session_end,
    .tick = bt_tick,
    .resim = bt_resim
};

void Port_BluetoothInstall(void) {
    PortOnline_Install(&sBluetoothBackend);
}

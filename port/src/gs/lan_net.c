/*
 * Minimal direct UDP backend for Android local multiplayer.
 * Protocol v4 confirms each peer's input receipt before advancing a tick.
 *
 * This first milestone deliberately uses lockstep input exchange: no rollback,
 * matchmaking, relay, discovery, or Bluetooth. The backend is installed lazily
 * by Port_SessionPoll and remains inactive until a session is requested.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "online_seam.h"

enum {
    LAN_MAGIC = 0x314E4C54u, /* "TLN1" */
    LAN_VERSION = 4,
    LAN_HELLO = 1,
    LAN_HELLO_ACK = 2,
    LAN_INPUT = 3,
    LAN_BYE = 4,
    LAN_DISCOVERY = 5,
    LAN_SYNC = 6,
    LAN_ACK = 7,
    LAN_DISCOVERY_PORT = 28001,
    LAN_PAD_BYTES = 18,
    LAN_HEADER_BYTES = 10,
    LAN_PACKET_BYTES = LAN_HEADER_BYTES + LAN_PAD_BYTES,
    LAN_HANDSHAKE_MS = 15000,
    LAN_HOST_WAIT_MS = 120000,
    LAN_TICK_TIMEOUT_MS = 6000
};

static int sSocket = -1;
static int sActive;
static int sConnecting;
static int sMe;
static int sSession;
static unsigned sTick;
static struct sockaddr_in sPeer;
static socklen_t sPeerLen;
static uint8_t sLocal[LAN_PAD_BYTES];
static uint8_t sRemote[LAN_PAD_BYTES];
static int sHaveRemote;
static int sHaveAck;
static int sTickMapReady;
static int sTickRebasePending;
static unsigned sTickLocalBase, sTickRemoteBase;
static uint64_t sConnectDeadline, sLastHello, sLastBeacon, sHandshakeUntil;
static int sDiscoverySocket = -1;
static int sBeaconSocket = -1;

extern int Port_PadRead(int socket, unsigned char *data);
extern int Port_SessionAsked(void);
extern void Port_SessionReturn(void);

static uint64_t now_ns(void) {
    return SDL_GetTicksNS();
}

static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int same_peer(const struct sockaddr_in *a) {
    return a->sin_family == sPeer.sin_family &&
           a->sin_addr.s_addr == sPeer.sin_addr.s_addr &&
           a->sin_port == sPeer.sin_port;
}

static int send_packet(uint8_t type, unsigned tick, const uint8_t *pad) {
    uint8_t packet[LAN_PACKET_BYTES];
    int n = LAN_HEADER_BYTES;

    put_u32(packet, LAN_MAGIC);
    packet[4] = type;
    packet[5] = LAN_VERSION;
    put_u32(packet + 6, tick);
    if (pad != NULL) {
        memcpy(packet + LAN_HEADER_BYTES, pad, LAN_PAD_BYTES);
        n = LAN_PACKET_BYTES;
    }
    {
        int sent = (int)sendto(sSocket, packet, (size_t)n, 0,
                               (const struct sockaddr *)&sPeer, sPeerLen);
        if (sent != n) {
            fprintf(stderr, "bt3: LAN: send type=%u failed (sent=%d expected=%d errno=%d)\\n",
                    (unsigned)type, sent, n, errno);
            return 0;
        }
        return 1;
    }
}

static int receive_packet(uint8_t *type, unsigned *tick, uint8_t *pad) {
    uint8_t packet[LAN_PACKET_BYTES + 16];
    struct sockaddr_in from;
    socklen_t from_len = sizeof(from);
    int n = (int)recvfrom(sSocket, packet, sizeof(packet), 0,
                          (struct sockaddr *)&from, &from_len);
    if (n < LAN_HEADER_BYTES || get_u32(packet) != LAN_MAGIC ||
        packet[5] != LAN_VERSION || !same_peer(&from)) {
        return 0;
    }
    *type = packet[4];
    *tick = get_u32(packet + 6);
    if (*type == LAN_INPUT) {
        if (n != LAN_PACKET_BYTES || pad == NULL) {
            return 0;
        }
        memcpy(pad, packet + LAN_HEADER_BYTES, LAN_PAD_BYTES);
    }
    return 1;
}


static void close_discovery_socket(void) {
    if (sDiscoverySocket >= 0) {
        close(sDiscoverySocket);
        sDiscoverySocket = -1;
    }
}
void Port_LanDiscoveryStop(void) { close_discovery_socket(); }
int Port_LanDiscoveryStart(void) {
    fprintf(stderr, "bt3: [CONEXION][LAN] iniciando descubrimiento UDP puerto=%d\n", LAN_DISCOVERY_PORT);
    struct sockaddr_in local;
    int yes = 1, flags;
    close_discovery_socket();
    sDiscoverySocket = socket(AF_INET, SOCK_DGRAM, 0);
    if (sDiscoverySocket < 0) return 0;
    setsockopt(sDiscoverySocket, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    setsockopt(sDiscoverySocket, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(LAN_DISCOVERY_PORT);
    if (bind(sDiscoverySocket, (struct sockaddr *)&local, sizeof(local)) != 0) {
        fprintf(stderr, "bt3: LAN: cannot bind discovery UDP port %d (%d)\\n",
                LAN_DISCOVERY_PORT, errno);
        close_discovery_socket(); return 0;
    }
    flags = fcntl(sDiscoverySocket, F_GETFL, 0);
    if (flags >= 0) fcntl(sDiscoverySocket, F_SETFL, flags | O_NONBLOCK);
    fprintf(stderr, "bt3: [CONEXION][LAN] socket de descubrimiento listo puerto=%d\n", LAN_DISCOVERY_PORT);
    return 1;
}
int Port_LanDiscoveryPoll(char *address, int capacity) {
    uint8_t packet[64];
    struct sockaddr_in from;
    socklen_t from_len = sizeof(from);
    int n;
    if (sDiscoverySocket < 0 || address == NULL || capacity < 8) return 0;
    for (;;) {
        n = (int)recvfrom(sDiscoverySocket, packet, sizeof(packet), 0,
                          (struct sockaddr *)&from, &from_len);
        if (n < 0) break;
        if (n >= LAN_HEADER_BYTES && get_u32(packet) == LAN_MAGIC &&
            packet[4] == LAN_DISCOVERY && packet[5] == LAN_VERSION &&
            get_u32(packet + 6) == 0) {
            snprintf(address, (size_t)capacity, "%s", inet_ntoa(from.sin_addr));
            fprintf(stderr, "bt3: [CONEXION][LAN] anfitrion detectado ip=%s puerto_descubrimiento=%d\n",
                    address, LAN_DISCOVERY_PORT);
            return 1;
        }
        from_len = sizeof(from);
    }
    return 0;
}
static void send_discovery_beacon(void) {
    struct sockaddr_in destination;
    struct ifaddrs *interfaces = NULL, *it;
    uint8_t packet[LAN_HEADER_BYTES];
    int sent = 0;
    if (sBeaconSocket < 0) return;
    put_u32(packet, LAN_MAGIC);
    packet[4] = LAN_DISCOVERY; packet[5] = LAN_VERSION;
    put_u32(packet + 6, 0);

    /*
     * The limited broadcast (255.255.255.255) is not routed consistently by
     * Android Wi-Fi, hotspots and some access points. Also send to each active
     * IPv4 interface's directed subnet broadcast (for example 192.168.1.255).
     * This keeps discovery local to each interface and also covers tethered
     * networks whose routers suppress the limited broadcast.
     */
    if (getifaddrs(&interfaces) == 0) {
        for (it = interfaces; it != NULL; it = it->ifa_next) {
            const struct sockaddr_in *broadcast;
            if (it->ifa_addr == NULL || it->ifa_broadaddr == NULL ||
                it->ifa_addr->sa_family != AF_INET ||
                !(it->ifa_flags & IFF_UP) || !(it->ifa_flags & IFF_BROADCAST) ||
                (it->ifa_flags & IFF_LOOPBACK)) {
                continue;
            }
            broadcast = (const struct sockaddr_in *)it->ifa_broadaddr;
            if (broadcast->sin_addr.s_addr == htonl(INADDR_ANY) ||
                broadcast->sin_addr.s_addr == htonl(INADDR_BROADCAST)) {
                continue;
            }
            memset(&destination, 0, sizeof(destination));
            destination.sin_family = AF_INET;
            destination.sin_port = htons(LAN_DISCOVERY_PORT);
            destination.sin_addr = broadcast->sin_addr;
            if (sendto(sBeaconSocket, packet, sizeof(packet), 0,
                       (const struct sockaddr *)&destination, sizeof(destination)) ==
                (ssize_t)sizeof(packet)) {
                sent++;
            }
        }
        freeifaddrs(interfaces);
    }

    /* Always retain the standard broadcast as a fallback. */
    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(LAN_DISCOVERY_PORT);
    destination.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    if (sendto(sBeaconSocket, packet, sizeof(packet), 0,
               (const struct sockaddr *)&destination, sizeof(destination)) ==
        (ssize_t)sizeof(packet)) {
        sent++;
    }
    if (sent == 0) {
        fprintf(stderr, "bt3: LAN: discovery beacon send failed (%d)\\n", errno);
    }
}
static void close_socket(void) {
    if (sSocket >= 0) {
        close(sSocket);
        sSocket = -1;
    }
    sActive = 0;
    sConnecting = 0;
    sSession = 0;
    sHaveRemote = 0;
    sTickMapReady = 0;
    sTickRebasePending = 0;
    sTickLocalBase = sTickRemoteBase = 0;
    if (sBeaconSocket >= 0) { close(sBeaconSocket); sBeaconSocket = -1; }
}

static unsigned lan_tick_reset_margin(unsigned base) {
    return base > 120u ? 120u : 8u;
}

/*
 * Both peers enter this barrier after their local engine tick counter rewinds.
 * Repeated SYNC frames tolerate UDP loss. A first INPUT from the peer is also
 * a valid response: it proves the peer received our SYNC and committed the
 * reciprocal tick bases. No unilateral phase adjustment is permitted.
 */
static int lan_sync_ticks(unsigned local_tick, uint8_t *early_pad,
                          unsigned *early_tick, int *have_early) {
    uint64_t deadline = now_ns() + (uint64_t)LAN_TICK_TIMEOUT_MS * 1000000ull;
    uint64_t last_send = 0;
    uint8_t type, remote[LAN_PAD_BYTES];
    unsigned remote_tick = 0;
    int got_peer_sync = 0;

    *have_early = 0;
    fprintf(stderr, "bt3: [CONEXION][LAN] barrera SYNC iniciada tick_local=%u\\n", local_tick);
    while (sActive && now_ns() < deadline && !got_peer_sync) {
        uint64_t now = now_ns();
        if (last_send == 0 || now - last_send >= 4000000ull) {
            if (!send_packet(LAN_SYNC, local_tick, NULL)) return 0;
            last_send = now;
        }
        while (receive_packet(&type, &remote_tick, remote)) {
            if (type == LAN_BYE) return 0;
            if ((type == LAN_SYNC || type == LAN_INPUT) &&
                remote_tick < sTickRemoteBase &&
                sTickRemoteBase - remote_tick > lan_tick_reset_margin(sTickRemoteBase)) {
                if (type == LAN_SYNC) {
                    got_peer_sync = 1;
                    break;
                }
            }
            if (type == LAN_INPUT && remote_tick < sTickRemoteBase &&
                sTickRemoteBase - remote_tick > lan_tick_reset_margin(sTickRemoteBase)) {
                got_peer_sync = 1;
                memcpy(early_pad, remote, LAN_PAD_BYTES);
                *early_tick = remote_tick;
                *have_early = 1;
                break;
            }
        }
        if (!got_peer_sync) SDL_Delay(1);
    }
    if (!got_peer_sync) {
        fprintf(stderr, "bt3: [CONEXION][LAN] timeout en barrera SYNC tick=%u\\n", local_tick);
        return 0;
    }
    sTickLocalBase = local_tick;
    sTickRemoteBase = remote_tick;
    sTickMapReady = 1;
    sTickRebasePending = !*have_early;
    if (*have_early) (void)send_packet(LAN_ACK, *early_tick, NULL);

    fprintf(stderr, "bt3: [CONEXION][LAN] barrera SYNC completada base_local=%u base_remota=%u\\n",
            sTickLocalBase, sTickRemoteBase);
    return 1;
}

static int lan_remote_tick_matches(unsigned local_tick, unsigned remote_tick) {
    unsigned expected;
    if (!sTickMapReady) {
        sTickLocalBase = local_tick;
        sTickRemoteBase = remote_tick;
        sTickMapReady = 1;
        fprintf(stderr, "bt3: [CONEXION][LAN] sincronizacion inicial local=%u remoto=%u\\n",
                local_tick, remote_tick);
        return 1;
    }
    if (local_tick < sTickLocalBase &&
        sTickLocalBase - local_tick > lan_tick_reset_margin(sTickLocalBase)) {
        return 0; /* A reset must pass through the coordinated SYNC barrier. */
    }
    if (local_tick < sTickLocalBase) return 0;
    if (sTickRebasePending) {
        /* Map this peer's current engine tick to the first peer tick observed
           after the shared reset barrier; the opposite peer does the inverse. */
        sTickLocalBase = local_tick;
        sTickRemoteBase = remote_tick;
        sTickRebasePending = 0;
        fprintf(stderr, "bt3: [CONEXION][LAN] fase ajustada local=%u remoto=%u\\n",
                local_tick, remote_tick);
        return 1;
    }
    expected = sTickRemoteBase + (local_tick - sTickLocalBase);
    return remote_tick == expected;
}

static int lan_active(void) { return sActive; }
static int lan_connecting(void) { return sConnecting; }
static int lan_session(void) { return sActive && sSession; }
static int lan_me(void) { return sMe; }
static int lan_spectating(void) { return 0; }

static void lan_session_begin(int role, const char *address, int port) {
    struct sockaddr_in local;

    close_socket();
    sSocket = socket(AF_INET, SOCK_DGRAM, 0);
    if (sSocket < 0) {
        fprintf(stderr, "bt3: [CONEXION][LAN][ERROR] socket UDP no creado errno=%d\n", errno);
        return;
    }
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons((uint16_t)port);
    if (bind(sSocket, (struct sockaddr *)&local, sizeof(local)) != 0) {
        fprintf(stderr, "bt3: [CONEXION][LAN][ERROR] bind UDP puerto=%d errno=%d\n", port, errno);
        close_socket();
        return;
    }
    {
        int flags = fcntl(sSocket, F_GETFL, 0);
        if (flags >= 0) fcntl(sSocket, F_SETFL, flags | O_NONBLOCK);
    }

    memset(&sPeer, 0, sizeof(sPeer));
    sPeer.sin_family = AF_INET;
    sPeer.sin_port = htons((uint16_t)port);
    sPeerLen = sizeof(sPeer);
    sMe = role == 1 ? 0 : 1;

    if (role == 1) {
        int yes = 1;
        sPeer.sin_addr.s_addr = htonl(INADDR_ANY);
        sBeaconSocket = socket(AF_INET, SOCK_DGRAM, 0);
        if (sBeaconSocket >= 0) setsockopt(sBeaconSocket, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
        fprintf(stderr, "bt3: [CONEXION][LAN] anfitrion escuchando UDP %d; transporte compartido por Wi-Fi, hotspot y VPN\n", port);
    } else if (address == NULL || inet_pton(AF_INET, address, &sPeer.sin_addr) != 1) {
        fprintf(stderr, "bt3: LAN: invalid IPv4 address\n");
        close_socket();
        return;
    }

    if (role != 1) fprintf(stderr, "bt3: [CONEXION][LAN] iniciando sesion rol=cliente destino=%s:%d\n",
                           inet_ntoa(sPeer.sin_addr), port);
    sConnectDeadline = now_ns() + (uint64_t)(role == 1 ? LAN_HOST_WAIT_MS : LAN_HANDSHAKE_MS) * 1000000ull;
    sLastHello = 0;
    sLastBeacon = 0;
    sHandshakeUntil = 0;
    sConnecting = 1;
}

/* Called once per vertical blank by Port_LobbyAuto: never waits for a peer. */
static void lan_background(void) {
    uint64_t now;
    if (sSocket < 0) return;
    now = now_ns();

    /* UDP is not reliable: keep answering duplicate HELLOs briefly after the
       first ACK, while the joining device is still retrying its handshake. */
    if (!sConnecting) {
        if (sActive && sMe == 0 && sHandshakeUntil != 0 && now < sHandshakeUntil) {
            struct sockaddr_in from;
            socklen_t from_len = sizeof(from);
            uint8_t packet[64];
            int n = (int)recvfrom(sSocket, packet, sizeof(packet), 0,
                                  (struct sockaddr *)&from, &from_len);
            if (n >= LAN_HEADER_BYTES && get_u32(packet) == LAN_MAGIC &&
                packet[4] == LAN_HELLO && packet[5] == LAN_VERSION &&
                get_u32(packet + 6) == 0 && same_peer(&from)) {
                fprintf(stderr, "bt3: [CONEXION][LAN] HELLO repetido recibido; reenviando ACK\n");
                (void)send_packet(LAN_HELLO_ACK, 0, NULL);
            }
        }
        return;
    }
    if (now >= sConnectDeadline) {
        fprintf(stderr, "bt3: [CONEXION][LAN][ERROR] timeout de conexion rol=%s peer=%s:%u errno=%d\n",
                sMe == 0 ? "anfitrion" : "cliente", inet_ntoa(sPeer.sin_addr),
                (unsigned)ntohs(sPeer.sin_port), errno);
        close_socket();
        return;
    }

    if (sMe == 0) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        uint8_t packet[64];
        int n;
        if (sBeaconSocket >= 0 && (sLastBeacon == 0 || now - sLastBeacon >= 500000000ull)) {
            send_discovery_beacon();
            sLastBeacon = now;
        }
        n = (int)recvfrom(sSocket, packet, sizeof(packet), 0, (struct sockaddr *)&from, &from_len);
        if (n >= LAN_HEADER_BYTES && get_u32(packet) == LAN_MAGIC &&
            packet[4] == LAN_HELLO && packet[5] == LAN_VERSION && get_u32(packet + 6) == 0) {
            sPeer = from;
            fprintf(stderr, "bt3: [CONEXION][LAN] HELLO recibido desde %s:%u; enviando ACK\n",
                    inet_ntoa(from.sin_addr), (unsigned)ntohs(from.sin_port));
            (void)send_packet(LAN_HELLO_ACK, 0, NULL);
            sHandshakeUntil = now + 3000000000ull;
            sActive = 1;
            sSession = 1;
            sConnecting = 0;
            fprintf(stderr, "bt3: [CONEXION][LAN] sesion establecida rol=anfitrion peer=%s:%u\n",
                    inet_ntoa(sPeer.sin_addr), (unsigned)ntohs(sPeer.sin_port));
        }
    } else {
        uint8_t type, unused[LAN_PAD_BYTES];
        unsigned tick;
        if (sLastHello == 0 || now - sLastHello >= 200000000ull) {
            if (!send_packet(LAN_HELLO, 0, NULL)) {
                fprintf(stderr, "bt3: LAN: HELLO send failed to %s:%u\\n",
                        inet_ntoa(sPeer.sin_addr), (unsigned)ntohs(sPeer.sin_port));
            }
            sLastHello = now;
        }
        if (receive_packet(&type, &tick, unused) && type == LAN_HELLO_ACK && tick == 0) {
            fprintf(stderr, "bt3: [CONEXION][LAN] HELLO_ACK recibido desde anfitrion\n");
            sActive = 1;
            sSession = 1;
            sConnecting = 0;
            fprintf(stderr, "bt3: LAN: connected to host\n");
        }
    }
}

static void lan_begin_tick(unsigned tick) {
    uint64_t deadline, last_send;
    uint8_t type, remote[LAN_PAD_BYTES];
    unsigned remote_tick;

    if (!sActive) {
        return;
    }
    sTick = tick;
    memset(sLocal, 0xFF, 2);
    memset(sLocal + 2, 0x80, 4);
    memset(sLocal + 6, 0, LAN_PAD_BYTES - 6);
    if (!Port_PadRead(0, sLocal)) {
        memset(sLocal, 0xFF, 2);
        memset(sLocal + 2, 0x80, 4);
        memset(sLocal + 6, 0, LAN_PAD_BYTES - 6);
    }
    sHaveRemote = 0;
    if (sTickMapReady && tick < sTickLocalBase &&
        sTickLocalBase - tick > lan_tick_reset_margin(sTickLocalBase)) {
        if (!lan_sync_ticks(tick, sRemote, &remote_tick, &sHaveRemote)) {
            fprintf(stderr, "bt3: LAN: synchronization barrier failed at tick %u\\n", tick);
            send_packet(LAN_BYE, tick, NULL);
            close_socket();
            if (Port_SessionAsked()) Port_SessionReturn();
            return;
        }
    }
    deadline = now_ns() + (uint64_t)LAN_TICK_TIMEOUT_MS * 1000000ull;
    last_send = 0;
    sHaveAck = 0;
    while (sActive && (!sHaveRemote || !sHaveAck) && now_ns() < deadline) {
        uint64_t now = now_ns();
        /* Retransmit until the peer confirms receipt of this exact tick. */
        if (!sHaveAck && (last_send == 0 || now - last_send >= 16000000ull)) {
            if (!send_packet(LAN_INPUT, tick, sLocal)) {
                fprintf(stderr, "bt3: LAN: input send failed (%d)\\n", errno);
                break;
            }
            last_send = now;
        }
        while (receive_packet(&type, &remote_tick, remote)) {
            if (type == LAN_BYE) {
                fprintf(stderr, "bt3: LAN: the other player disconnected\\n");
                close_socket();
                if (Port_SessionAsked()) Port_SessionReturn();
                return;
            }
            if (type == LAN_ACK && remote_tick == tick) {
                sHaveAck = 1;
            } else if (type == LAN_INPUT && lan_remote_tick_matches(tick, remote_tick)) {
                memcpy(sRemote, remote, sizeof(sRemote));
                sHaveRemote = 1;
                /* A repeated INPUT recovers an ACK lost in transit. */
                (void)send_packet(LAN_ACK, remote_tick, NULL);
            }
        }
        if (!sHaveRemote || !sHaveAck) SDL_Delay(1);
    }
    if (!sHaveRemote || !sHaveAck) {
        fprintf(stderr, "bt3: LAN: input/ACK timeout tick=%u remote=%d ack=%d\\n",
                tick, sHaveRemote, sHaveAck);
        send_packet(LAN_BYE, tick, NULL);
        close_socket();
        if (Port_SessionAsked()) Port_SessionReturn();
    }
}

static void lan_input(int player, unsigned char *data) {
    if (data == NULL || player < 0 || player > 1) {
        return;
    }
    if (!sActive) {
        return;
    }
    memcpy(data, player == sMe ? sLocal : sRemote, LAN_PAD_BYTES);
}

static void lan_leave(void) {
    if (sActive) {
        send_packet(LAN_BYE, sTick, NULL);
    }
    close_socket();
    if (Port_SessionAsked()) {
        Port_SessionReturn();
    }
}

static void lan_session_end(void) {
    close_socket();
}

static unsigned lan_tick(void) { return sTick; }
static int lan_resim(void) { return 0; }

static const PortOnlineBackend sLanBackend = {
    .active = lan_active,
    .connecting = lan_connecting,
    .background = lan_background,
    .session = lan_session,
    .me = lan_me,
    .spectating = lan_spectating,
    .begin_tick = lan_begin_tick,
    .input = lan_input,
    .leave = lan_leave,
    .session_begin = lan_session_begin,
    .session_end = lan_session_end,
    .tick = lan_tick,
    .resim = lan_resim
};

void Port_LanInstall(void) {
    PortOnline_Install(&sLanBackend);
}

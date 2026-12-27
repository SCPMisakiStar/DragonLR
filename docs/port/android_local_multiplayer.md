# Android local multiplayer: architecture and implementation plan

Status: IP prototype present; independent Bluetooth Classic transport integrated at source level; device validation pending.

Target branch: `integration/android-reconstruction`.

## Current repository state

- `port/src/gs/online_seam.h` defines `PortOnlineBackend`, the engine-facing contract for a future online backend.
- `port/src/gs/online_seam.c` installs that backend through `PortOnline_Install()`. With no backend installed, its queries resolve to an inactive/single-device session.
- The seam already separates game simulation from the transport: the engine exchanges per-player input through `begin_tick`, `input`, session lifecycle, tick/rollback, and match-rule hooks.
- `docs/netplay_notes.md` documents a previous implementation that was removed while preparing a new Android backend. It describes deterministic input exchange, rollback, UDP peer communication, address discovery, rendezvous/matchmaking, and an optional TURN relay. These notes are valuable design/test evidence, but they do not mean that implementation is present in this branch.
- `port/matchmaking/` contains the Cloudflare Worker and its documentation. The service introduces peers and optionally provides TURN credentials; it does not carry ordinary game traffic.
- The Android manifest currently declares Internet and network-state permissions, but no local-network discovery or Bluetooth permissions. Android networking/discovery integration therefore remains to be designed and permission-gated.

## Design principle

Implement one game-session backend and a transport interface beneath it. The rollback/input protocol, lobby state, version checks, and match lifecycle must not be duplicated for each connection method.

The transport adapter should provide packet-oriented send/receive semantics to the existing netplay protocol. UDP/IP transports can use datagrams directly. A Bluetooth stream transport must add explicit packet framing, bounded buffering, and back-pressure; it must not pretend that stream reads preserve packet boundaries.

## Connection methods

### 1. Wi-Fi LAN

- Use the local network interface and UDP for peer traffic.
- Discover sessions with Android Network Service Discovery (NSD/mDNS), with a manual address fallback.
- Account for multicast filtering and acquire/release the Android Wi-Fi multicast lock only while discovery requires it.
- Test client isolation, guest networks, IPv4/IPv6, and devices on different Wi-Fi vendors.

### 2. Portable hotspot

- Treat this as the Wi-Fi LAN transport after the guest joins the host's hotspot; it is not a separate game protocol.
- The player hosting the hotspot is the preferred session host, but the game-session host and Android hotspot owner should not be conflated as a protocol requirement.
- Do not silently toggle hotspot settings. Android versions and manufacturers restrict programmatic hotspot control; guide the user to system settings and then discover or accept the peer address.
- Verify hotspot subnet discovery and whether the hotspot allows client-to-client traffic.

### 3. VPN

- Reuse the IP transport and advertise reachable VPN interface addresses in addition to suitable local addresses.
- A VPN is not guaranteed to allow peer-to-peer traffic: routes, ACLs, NAT, and provider isolation may block it.
- Keep VPN as an explicit IP path choice with diagnostics (selected interface/address, reachability, timeout), rather than introducing a separate rollback protocol.

### 4. Bluetooth

- Bluetooth Classic RFCOMM is the independent direct-link transport. It does not reuse the UDP socket, discovery port, IP address path, or LAN backend.
- Android's BluetoothTransport.java owns permission prompts, host discoverability, device discovery, RFCOMM accept/connect, and a bounded queue of fixed-size frames. Native bluetooth_net.c owns the BT3 handshake, tick exchange, and disconnect behavior.
- The stream reader reconstructs fixed 28-byte protocol frames; it does not assume that an RFCOMM read corresponds to one game packet.
- The multiplayer menu has separate Bluetooth create/search flows. Search lists nearby or bonded devices; the host requests temporary Bluetooth visibility.
- The current prototype is one host plus one joining peer. Pairing may be requested by Android during connection. Runtime permissions are scoped to the action and API level.
- Latency/jitter, device-vendor compatibility, background/foreground recovery, and long-session stability have not yet been measured. Bluetooth must remain experimental until two-device match tests pass.

## Shared session and transport architecture

1. Session/lobby layer: host/join, player identity, protocol version, room state, disconnect and timeout handling.
2. Netplay layer: deterministic input exchange, input delay, rollback, ping measurement, and synchronized match configuration.
3. Transport layer: open, close, send packet, receive packet, report peer/link status, and expose transport diagnostics.
4. Android adapter layer: NSD, interface enumeration, hotspot guidance, Bluetooth permissions/pairing, and lifecycle handling.

The existing PortOnlineBackend is the engine seam. state.c now selects and installs the IP or Bluetooth backend when a session is requested; ordinary offline play does not install either backend. The two transports keep separate Android/native implementations and share only the engine-facing backend contract.

## Implementation order

1. Reconstruct the removed backend from repository history/notes and identify the smallest testable netplay core.
2. Add the transport abstraction and host/join lifecycle while leaving the backend uninstalled by default.
3. Implement Wi-Fi LAN and hotspot (same IP transport), then validate two real Android devices.
4. Add VPN interface selection and reachability diagnostics.
5. Benchmark the independent Bluetooth Classic transport on two real devices; fix permission, pairing, stream framing, latency, and disconnect edge cases.
6. Add protocol/build compatibility checks and regression tests for offline play, IP transport, Bluetooth transport, and the existing Internet matchmaking service.

## Acceptance tests

- Two Android devices can discover/connect over the same Wi-Fi and over a hotspot with no Internet access.
- Two devices can connect over a supported VPN route, with blocked routes reported clearly.
- Bluetooth can establish a framed link and pass stress/latency tests before being offered for matches.
- Both peers exchange identical input/configuration and maintain equal simulation checksums throughout a recorded match.
- Disconnect, app backgrounding, Wi-Fi changes, and Bluetooth loss end or recover a session cleanly.
- Offline play and the existing Internet matchmaking/relay service remain unaffected.

## Safety and scope constraints

- Do not change the current online service or expose secrets/credentials in the app.
- Do not enable a new backend globally until transport tests and deterministic two-device match tests pass.
- Keep each transport optional and report unsupported Android/device conditions clearly.


## Recovered implementation from the pre-reconstruction backup

A read-only inspection found a complete earlier implementation on branch
`Alxcs-backup-before-main-20261216` (commit `b1e002eddeb033ae921ed6f012c2c6dcdd039494`).
It is not present on the target branch and has not been copied into it.

Relevant recovered files:

- `port/src/gs/net.c`: UDP game protocol, direct host/join, packet redundancy, lobby/session lifecycle, ping/configuration, input exchange and rollback coordination.
- `port/src/gs/net_match.c`: room-code matchmaking client and peer address discovery through STUN.
- `port/src/gs/net_relay.c`: TURN relay implementation.
- `port/src/gs/net_chat.c`, `net_lobby.c`, `net_update.c` and their headers: chat, lobby, release/update and spectator-related integration.
- `port/src/gs/state.c`: deterministic state snapshots and rollback machinery. The target branch already contains a later version of this file, so it must not be replaced wholesale.

The old direct-connect path is especially relevant to LAN/hotspot: it accepts a host UDP port and a joining peer's address/port and does not inherently require the matchmaking Worker or Internet access. The old source also uses SDL3 timing/thread primitives and native BSD/Winsock sockets, which makes an Android adaptation plausible, but not yet verified by an Android build.

## Migration risks found

- The recovered `net.c` exports the old direct `Port_Net*` API, whereas the target branch now has `PortOnlineBackend` and forwards engine calls through `online_seam.c`. This is an API migration, not a simple file restore.
- The old implementation depends on companion modules and UI/session hooks that are absent from the target branch. Restoring only `net.c` would leave unresolved symbols and incomplete lobby/session behavior.
- The target branch's `state.c` is newer and must be retained. Its rollback and session functions already call the current seam's lifecycle, so compatibility must be established at that boundary.
- `net_match.c` has platform-specific HTTPS paths; Android LAN should not depend on it. Internet matchmaking and TURN should be a later, separately validated transport/discovery path.
- Android hotspot ownership and Wi-Fi discovery are not implemented by the recovered C code. The first LAN milestone should support explicit host/join address and port; automatic NSD discovery can follow after basic packet transport works.

## Updated first implementation milestone

Port the minimal direct UDP host/join and input synchronization path behind `PortOnlineBackend`, preserving the target branch's `state.c`. Do not restore room codes, TURN, spectators, chat, or the old Launcher UI as part of this first milestone. Add explicit host/join controls only after the backend lifecycle and two-device tests are in place.


## Engine lifecycle confirmed for the LAN backend

A second source-level trace confirms the integration points and narrows the migration:

- `port/src/gs/state.c` exposes `Port_SessionRequest(role, address, port)`. At the next game-thread vertical blank, `Port_SessionPoll()` saves the player's current state, calls `Port_NetSessionBegin()`, and restores the boot snapshot so both devices enter the same initial game state. On return, `Port_SessionReturn()` calls `Port_NetSessionEnd()` and restores the player's own state. This existing mechanism must be used; the LAN screen must not restart or overwrite the Android process.
- `port/src/plat_stub.c` calls `Port_NetBeginTick(gPortVBlanks)` once per vertical blank.
- `src/sys/pad.c` routes both pad reads through `Port_NetInput(player, data)` whenever `Port_NetActive()` is true. A lockstep backend can therefore sample the local controller once in `begin_tick`, exchange that tick's input, and return the local/remote 18-byte pad records through `input`. Sampling only inside `input` would deadlock when the local player is player 2, because the engine reads pad 0 before pad 1.
- `port/tools/undefined.py` compiles every `port/src/gs/*.c` file automatically, so a new backend source in that directory is included without a separate CMake source-list edit.
- The Android manifest already grants `INTERNET`; UDP unicast host/join does not require NSD or Bluetooth permissions. Discovery permissions and multicast handling can be added later, only when NSD is implemented.

### First UDP implementation requirements

1. Lazily install the LAN backend through the current seam; do not activate it for ordinary offline play.
2. Host binds a UDP port; joiner retries a versioned hello until it receives a compatible response. Both sides validate the gameplay fingerprint before entering the session.
3. Complete a short ready/ack exchange before `Port_SessionPoll()` restores the common boot snapshot.
4. At each VBlank, sample the local 18-byte pad once, transmit it with the tick number, and wait for the matching remote tick. Reject stale, malformed, or wrong-peer datagrams; use bounded waits and a clear disconnect path.
5. Keep rollback disabled in the first lockstep milestone. Do not claim latency hiding or rollback until the state ring and resimulation path are wired and tested.
6. Expose host/join and the manual peer address in the in-game multiplayer screen. Automatic LAN discovery is a follow-up; hotspot mode reuses the same host/join path after the second device joins the hotspot.


## Initial UDP backend prototype (implemented; device validation pending)

The branch now contains an initial direct-IP UDP backend in `port/src/gs/lan_net.c`:

- The selected backend is installed when the player requests a session and stays inactive during ordinary offline play.
- The multiplayer screen exposes host and join flows for Wi-Fi, hotspot, and VPN. Join starts automatic IPv4 UDP broadcast discovery. Hosts announce availability on UDP port 28001 while waiting on gameplay port 28000; Square opens the manual IPv4 keypad from the search screen. Cancelling manual entry returns to discovery.
- The host waits for a versioned hello; the joining device retries until it receives the acknowledgement. The session lifecycle restores the player's prior game state if the handshake fails.
- Each VBlank exchanges one 18-byte raw controller report. Packets carry a protocol marker, version, and tick number; sends are repeated while waiting for the matching remote tick. A six-second timeout or peer goodbye closes the transport and returns through the existing session snapshot path.
- The multiplayer menu keeps its interactive layout inside the fixed 512x448 GS safe canvas; only the background fills that canvas, avoiding coordinate expansion that pushed controls off-screen at extreme aspect ratios. The first prototype is strict lockstep. It does not use rollback, input delay, redundant history, gameplay fingerprint verification, or synchronized battle-rule/seed negotiation. Automatic discovery uses IPv4 broadcast and is not guaranteed on networks that suppress broadcast traffic. It is therefore not yet certified for real matches and should be treated as an integration prototype only.
- Bluetooth now has a separate RFCOMM backend and Android adapter. It is an integration prototype only: no two-device connection or gameplay test has yet validated it. The VPN option still uses the IP backend and works only if the VPN routes peer UDP traffic.

The Android APK workflow is running for the latest changes. No two-device runtime test has been performed yet; successful compilation alone will not establish gameplay synchronization.

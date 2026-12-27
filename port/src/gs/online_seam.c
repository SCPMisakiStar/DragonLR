/*
 * The seam of online play.
 *
 * The first online system of this port (lobbies, a matchmaking service, rollback netcode, chat, spectators) was
 * taken out so that a new one can be built for Android. What the game's own files ask of "the network" goes
 * through the functions below; with no backend installed (today) every one answers "no session": the game plays
 * as a single device, and nothing else in the engine had to change.
 *
 * A new online system plugs in with PortOnline_Install(&backend): a table of the few hooks the engine calls
 * (see PortOnlineBackend). Whatever the backend does must stay deterministic for the game state: mods and the
 * settings never reach the exchanged data (docs/port/mods.md).
 *
 * Also kept here: the local "Two-player battles" view setting (setting battle_view). A two-player battle may give
 * each player's own camera the whole screen instead of splitting it (the way each player saw it online): the camera
 * override in src/battle/btl_cam.c and the HUD swap read Port_NetView() / Port_HudSwap(), exactly as they did when
 * the view came from an online session.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "online_seam.h"

extern int Port_Setting(const char *name, int def); /* plat_settings.c */

static const PortOnlineBackend *sBackend;

void PortOnline_Install(const PortOnlineBackend *backend) {
    sBackend = backend;
}

/* ------------------------------------------------------------------------------------------------- the session */
int Port_NetActive(void) {
    return sBackend != NULL && sBackend->active != NULL && sBackend->active();
}

int Port_NetConnecting(void) {
    return sBackend != NULL && sBackend->connecting != NULL && sBackend->connecting();
}

int Port_NetSession(void) {
    return Port_NetActive() && sBackend->session != NULL && sBackend->session();
}

int Port_NetMe(void) {
    return Port_NetActive() && sBackend->me != NULL ? sBackend->me() & 1 : 0;
}

int Port_NetSpectating(void) {
    return Port_NetActive() && sBackend->spectating != NULL && sBackend->spectating();
}

void Port_NetBeginTick(unsigned tick) {
    if (Port_NetActive() && sBackend->begin_tick != NULL) {
        sBackend->begin_tick(tick);
    }
}

void Port_NetInput(int player, unsigned char *data) {
    if (Port_NetActive() && sBackend->input != NULL) {
        sBackend->input(player, data);
    }
}

void Port_NetLeave(void) {
    if (sBackend != NULL && sBackend->leave != NULL) {
        sBackend->leave();
    }
}

void Port_NetSessionBegin(int role, const char *address, int port) {
    if (sBackend != NULL && sBackend->session_begin != NULL) {
        sBackend->session_begin(role, address, port);
    }
}

void Port_NetSessionEnd(void) {
    if (sBackend != NULL && sBackend->session_end != NULL) {
        sBackend->session_end();
    }
}

unsigned Port_NetTick(void) {
    return Port_NetActive() && sBackend->tick != NULL ? sBackend->tick() : 0;
}

int Port_NetResim(void) { /* blanks being run again after a rollback */
    return Port_NetActive() && sBackend->resim != NULL && sBackend->resim();
}

int Port_NetWarp(void) { /* the start-up of a session runs unseen and not held to real time */
    return Port_NetSession() && sBackend->warp != NULL && sBackend->warp();
}

int Port_NetSpecSkip(void) {
    return Port_NetSpectating() && sBackend->spec_skip != NULL && sBackend->spec_skip();
}

void Port_NetArrived(void) { /* the start-up is over (the character select is reached) */
    if (Port_NetActive() && sBackend->arrived != NULL) {
        sBackend->arrived();
    }
}

int Port_NetFixedStart(void) { /* the start of the game is the same on both copies (no setting skips a screen) */
    return Port_NetSession() && sBackend->fixed_start != NULL && sBackend->fixed_start();
}

unsigned Port_NetSeed(void) {
    return Port_NetSession() && sBackend->seed != NULL ? sBackend->seed() : 0;
}

/* The rules of the match (the defaults of the game's own menu offline: type 0, DP limit 0, time row 3). */
void Port_NetRules(int *type, int *dp, int *time) {
    *type = 0;
    *dp = 0;
    *time = 3;
    if (Port_NetSession() && sBackend->rules != NULL) {
        sBackend->rules(type, dp, time);
    }
}

int Port_NetSpeedMilli(void) { /* the game's speed, 1000 = 100% */
    return Port_NetActive() && sBackend->speed_milli != NULL ? sBackend->speed_milli() : 1000;
}

int Port_NetAudioSpeedMilli(void) {
    return Port_NetActive() && sBackend->audio_speed_milli != NULL ? sBackend->audio_speed_milli() : 1000;
}

int Port_NetVoiceAlt(void) { /* the second copy of a match hears the alternate voice set */
    return Port_NetActive() && sBackend->voice_alt != NULL && sBackend->voice_alt();
}

/* Each side's own camera type and screen shake (a match sets both sides up the same on both copies). */
int Port_NetSideOptions(int *camera, int *shake) {
    return Port_NetActive() && sBackend->side_options != NULL && sBackend->side_options(camera, shake);
}

int Port_NetLobbyOwnerSide(void) { /* in a room's match: the owner's side; -1 outside one */
    return Port_NetSession() && sBackend->lobby_owner_side != NULL ? sBackend->lobby_owner_side() : -1;
}

void Port_LobbyAuto(void) { /* once per blank, for a backend's own background work (connections, matchmaking) */
    if (sBackend != NULL && sBackend->background != NULL) {
        sBackend->background();
    }
}

int Port_LobbyWantsScreen(void) { /* a backend asks for a screen of its own in the main menu */
    return 0;
}

/* The wait for the other player, in nanoseconds, since last read (the frame meter's). */
uint64_t gPortNetWaitNs;

/* The test delays: BT3_TEST_SLOW_* (milliseconds) stretch the first data read, the start and a blank. */
void Port_TestSlow(int what, int amount) {
    (void)what;
    (void)amount;
}

/* ------------------------------------------------------------------------------------------ the battle's view */
/*
 * -1: both fighters, split screen (the game's own). 0 / 1: that player's camera over the whole screen.
 * BT3_VIEW=0/1 (testing) forces a view. Otherwise a backend's view of its session, else the local setting.
 */
int Port_NetView(void) {
    static int forced = -2;
    int s;
    if (forced == -2) {
        const char *e = getenv("BT3_VIEW");
        forced = e != NULL ? atoi(e) : -1;
    }
    if (forced >= 0) {
        return forced & 1;
    }
    if (Port_NetActive() && sBackend->view != NULL) {
        return sBackend->view();
    }
    s = Port_Setting("battle_view", 0); /* 0 split, 1 player 1's camera, 2 player 2's */
    return s == 1 ? 0 : s == 2 ? 1 : -1;
}

/* The two sides of the HUD are in each other's places: in player 2's view, so that the gauges of the player who
   looks are on the left (setting net_hud_own, on by default). BT3_HUD_SWAP=1 (testing) forces it. */
int Port_HudSwap(void) {
    static int forced = -1;
    if (forced < 0) {
        forced = getenv("BT3_HUD_SWAP") != NULL ? atoi(getenv("BT3_HUD_SWAP")) != 0 : 0;
    }
    return forced || (Port_NetView() == 1 && Port_Setting("net_hud_own", 1) != 0);
}

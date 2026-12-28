#ifndef PORT_ONLINE_SEAM_H
#define PORT_ONLINE_SEAM_H
/* The hooks a (future) online system gives the engine: see online_seam.c. Every member may be NULL. */
#include <stdint.h>

typedef struct PortOnlineBackend {
    int (*active)(void);            /* a match or session is under way */
    int (*connecting)(void);        /* session setup is pending; keep the local game responsive */
    int (*session)(void);           /* ... begun from the start of the program (the whole game is shared) */
    int (*me)(void);                /* this copy's side, 0 or 1 */
    int (*spectating)(void);
    void (*begin_tick)(unsigned tick);              /* once per vertical blank, before the game reads its pads */
    void (*input)(int player, unsigned char *data); /* a player's pad for this blank, as exchanged */
    void (*leave)(void);
    void (*session_begin)(int role, const char *address, int port);
    void (*session_end)(void);
    unsigned (*tick)(void);
    int (*resim)(void);
    int (*warp)(void);
    int (*spec_skip)(void);
    void (*arrived)(void);
    int (*fixed_start)(void);
    unsigned (*seed)(void);
    void (*rules)(int *type, int *dp, int *time);
    int (*speed_milli)(void);
    int (*audio_speed_milli)(void);
    int (*voice_alt)(void);
    int (*side_options)(int *camera, int *shake);
    int (*lobby_owner_side)(void);
    void (*background)(void);
    int (*view)(void);              /* -1 split screen, 0 / 1 that player's camera over the whole screen */
} PortOnlineBackend;

void PortOnline_Install(const PortOnlineBackend *backend);

/* Session state queries shared by the engine and the platform session manager. */
int Port_NetActive(void);
int Port_NetConnecting(void);

#endif

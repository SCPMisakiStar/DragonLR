#include "common.h"
#include "menu/menu_i.h"
#include "sys/bpe.h"
#include <stdio.h>

extern s32 File_GetSize(s32 id);
extern void *Sprite_UnpackBounded(void *src, u32 srcSize, void *dst, u32 dstSize, s32 *rawSize);

BootCard *gBootCard = NULL; /* 0x3B5908 */

/*
 * BootCard, 0x35D660..0x35D948: the memory card check shown once at boot (called by FirstRun_Main). It runs the
 * main executable's card flow 2 (boot load: look for a system save, load it or offer to go on without one)
 * over a black screen; the flow draws its own dialogs.
 */

/* Card-flow callback (both outcomes): start the 15-frame countdown to the fade out. */
void BootCard_OnFlowDone(void) {
    gBootCard->flags |= BOOTCARD_DONE;
    gBootCard->flags |= BOOTCARD_LEAVING;
    gBootCard->timer = 0xF;
}

/* Unpacks the screen (section `section` of archive 0) and starts the dialog and card modules. */
void BootCard_Init(s32 section) {
    s32 archiveSize;
    u32 tableBytes;
    u32 packOffset;
    u32 *archive;

    gBootCard = Heap_Alloc(0x14, 0x20, 0, 2);
    if (gBootCard == NULL) {
        fprintf(stderr, "[bootcard] allocation failed\\n");
        return;
    }
    memset(gBootCard, 0, 0x14);
    if (gMenuArc0 == NULL || section < 0) {
        fprintf(stderr, "[bootcard] missing archive or invalid section=%d\\n", section);
        return;
    }
    archiveSize = File_GetSize(gProgress->baseFile + 0x19);
    tableBytes = ((u32)section + 1) * sizeof(u32);
    if (archiveSize <= 0 || tableBytes > (u32)archiveSize) {
        fprintf(stderr, "[bootcard] invalid archive size=%d section=%d\\n", archiveSize, section);
        return;
    }
    archive = (u32 *)gMenuArc0;
    packOffset = archive[section] & ~3u;
    if (packOffset < tableBytes || packOffset > (u32)archiveSize ||
        (u32)archiveSize - packOffset < sizeof(BpeHeader)) {
        fprintf(stderr, "[bootcard] invalid section offset=%u size=%d section=%d\\n",
                packOffset, archiveSize, section);
        return;
    }
    gBootCard->pack = (u32 *)((u8 *)gMenuArc0 + packOffset);
    gBootCard->res = Sprite_UnpackBounded(gBootCard->pack, (u32)archiveSize - packOffset,
                                          NULL, 0, NULL);
    if (gBootCard->res == NULL) {
        BpeHeader *header = (BpeHeader *)gBootCard->pack;
        fprintf(stderr, "[bootcard] BPE rejected section=%d offset=%u raw=%d pack=%d available=%u\\n",
                section, packOffset, header->rawSize, header->packSize,
                (u32)archiveSize - packOffset);
        return;
    }
    Dialog_Init(MPACK_AT(gBootCard->res, 1), NULL, 0);
    McFlow_Init(1);
    McFlow_SetDoneCb(0, BootCard_OnFlowDone, NULL);
    McFlow_SetDoneCb(1, BootCard_OnFlowDone, NULL);
}

/* Stops the dialog and card modules and frees the screen. */
void BootCard_Term(void) {
    Dialog_Term();
    McFlow_Term();
    if (gBootCard->res != NULL) {
        Heap_Free(gBootCard->res);
        gBootCard->res = NULL;
    }
    if (gBootCard != NULL) {
        Heap_Free(gBootCard);
        gBootCard = NULL;
    }
}

/* The screen's frame loop: fade in, run the boot-load card flow, wait 15 frames, fade out. Returns 1. */
s32 BootCard_Run(s32 section) {
    BootCard_Init(section);
    if (gBootCard == NULL || gBootCard->res == NULL) {
        fprintf(stderr, "[bootcard] save-card prompt skipped after invalid archive section\\n");
        if (gBootCard != NULL) {
            Heap_Free(gBootCard);
            gBootCard = NULL;
        }
        return 1;
    }
    ColorFade_StartIn(0, 0, 0, 0x14);
    while (1) {
        Gfx_BeginFrame();
        Pad_Update();
        Snd_Update();
        ColorFade_Update();
        gBootCard->mcState = McFlow_Update();
        ColorFade_Draw();
        Gfx_EndFrame(1);
        Dma_Flush();
        File_Stub264D90();
        if (ColorFade_IsInDone()) {
            if (!(gBootCard->flags & BOOTCARD_STARTED)) {
                gBootCard->flags |= BOOTCARD_STARTED;
                McFlow_Start(2);
            }
        }
        if (ColorFade_IsFadingOut()) {
            continue;
        }
        if (ColorFade_IsOutDone()) {
            break;
        }
        if (gBootCard->flags & BOOTCARD_LEAVING) {
            if (--gBootCard->timer == -1) {
                ColorFade_StartOut(0, 0, 0, 0x14);
            }
        }
    }
    sceGsSyncPath(0, 0);
    BootCard_Term();
    Dma_ResetBuffers();
    return 1;
}

/*
 * Isolated character preview used by the Android Launcher.
 * This runs the original BT3 character viewer, not a battle scene.
 */
#include "common.h"
#include "battle/view_a.h"
#include "sys/dma.h"
#include "sys/gfx.h"
#include "sys/job.h"
#include "sys/pad.h"
#include "sys/snd.h"

#include <stdio.h>
#include <stdlib.h>

extern int PortLastCharacter_Load(int *chara, int *costume, int *variant, int *transformOrigin);

int Port_LauncherPreviewEnabled(void) {
    const char *value = getenv("BT3_LAUNCHER_PREVIEW");
    return value != NULL && value[0] == '1';
}

void Port_LauncherPreview_Run(void) {
    int chara = -1, costume = -1, variant = -1, origin = -1;
    int nextChara, nextCostume, nextVariant, nextOrigin;
    unsigned frame = 0;

    fprintf(stderr, "bt3: iniciando visor 3D aislado del Launcher\\n");
    ChrView_Init();

    for (;;) {
        /* Poll at a low rate: the game process writes this file atomically on tag/model changes. */
        if ((frame++ % 15u) == 0u) {
            if (PortLastCharacter_Load(&nextChara, &nextCostume, &nextVariant, &nextOrigin)) {
                if (nextChara != chara || nextCostume != costume ||
                    nextVariant != variant || nextOrigin != origin) {
                    fprintf(stderr, "bt3: preview P1 chara=%d costume=%d\\n", nextChara, nextCostume);
                    ChrView_Show(nextChara, nextCostume, 0);
                    chara = nextChara;
                    costume = nextCostume;
                    variant = nextVariant;
                    origin = nextOrigin;
                }
            } else if (chara >= 0) {
                ChrView_Hide();
                chara = costume = variant = origin = -1;
            }
        }

        Job_Run();
        Gfx_BeginFrame();
        Pad_Update();
        Snd_Update();
        ChrView_Update();
        Gfx_EndFrame(2);
        Dma_Flush();
    }
}

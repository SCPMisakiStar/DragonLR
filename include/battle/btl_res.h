#ifndef BATTLE_BTL_RES_H
#define BATTLE_BTL_RES_H

/* Fixed capacities shared by battle resource allocation and port-side staging. */
#define BTL_RES_PRELOAD_BUDGET 0x1000000 /* 16 MiB: keep reserve loading bounded on Android */
#define BTL_RES_MODEL_SIZE 0xCE000
#define BTL_RES_ANIM0_SIZE 0x160800
#define BTL_RES_ANIM1_SIZE 0xCE800

#endif

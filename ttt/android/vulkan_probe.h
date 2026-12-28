#pragma once
// Milestone H0 of the Vulkan backend (docs: claude/ttt-vulkan-backend-diseno.md): report what Vulkan the device offers.
// It only logs; it never changes how the game is drawn. libvulkan.so is opened at run time, so a device without
// Vulkan costs nothing and the engine does not link against it.
#ifdef __cplusplus
extern "C" {
#endif
// Returns 1 when a usable Vulkan 1.1+ device was found, 0 otherwise. Output goes to stdout (the TTT log).
int ttt_vulkan_probe(void);
#ifdef __cplusplus
}
#endif

AMD FidelityFX Super Resolution 1.0 integration

The files ffx_a.h and ffx_fsr1.h are copied from:
https://github.com/GPUOpen-Effects/FidelityFX-FSR

Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
They are distributed under the MIT License included in each source header.

The renderer integration uses the official 32-bit EASU and RCAS routines:
- EASU is the edge-adaptive spatial upscaling pass.
- RCAS is a separate post-upscale sharpening pass.
- CPU constants are prepared in gs_fsr1.c and shared by Vulkan and OpenGL.
- fsr.frag is preprocessed for the OpenGL runtime compiler and compiled to SPIR-V for SDL_GPU.

The upscaler is intended for internal scales from 0.5x up to (but not including) 1.0x.
At 1.0x or above the renderer bypasses EASU/RCAS rather than pretending a non-upscale
operation is FSR. The output is 512x448 before the later presentation effects.

The CPU constant helper includes the standard math declarations used by AMD's portability layer.

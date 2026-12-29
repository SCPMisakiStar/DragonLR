AMD FidelityFX Super Resolution 1.0 shader support

The files ffx_a.h and ffx_fsr1.h are copied from:
https://github.com/GPUOpen-Effects/FidelityFX-FSR

Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
They are distributed under the MIT License included in each source header.

This integration uses the official FSR 1 EASU and RCAS routines. EASU is the spatial
upscaling pass; RCAS is a separate post-upscale sharpening pass.

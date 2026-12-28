/*
 * Graphics Synthesizer, Vulkan back end (SDL3 GPU API: Vulkan on Linux and Android, Direct3D 12 / Metal elsewhere).
 *
 * gs_draw.c still records the frame (every primitive as a GsDraw, the vertices, the decoded textures); this
 * file owns the GPU objects and at the end of the frame uploads what is new, replays the recorded list on
 * the GPU, presents it, draws the settings window over it and writes the screenshots.
 *   render targets   one per GS frame-buffer address in use, GS_W x GS_H GS pixels at SCALE times the PS2's
 *                    resolution, each with its own depth buffer; the colour / aux / depth attachments of
 *                    gsTargets[i] live in sTgCol / sTgAux / sTgDep[i]
 *   textures         made from what gs_draw.c decoded, uploaded in the copy pass of the frame that needed them
 *   blending         the key gs_draw.c built out of the GS alpha register (bits 0..8) back into SDL blend
 *                    factors; the rest of the key (depth, topology, write mask, vertices) is in the same
 *                    pipeline creation call
 *   alpha            1.0 = 0x80, so that "source alpha" blending needs no extra scaling
 * Not handled yet: a target sampled while it is being drawn to, region clamp / repeat, destination-alpha tests,
 * frame-buffer masks, 16-bit targets' precision.
 */
#include <pthread.h>
#include "../port_thread.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "gs_internal.h"
#include "gs_draw.h"
#include "shaders.h" /* generated: kGsVertSpv, kGsFragSpv */
#include "ui.h"
#include "core_runtime.h"

#define GS_VERBOSE_ENABLED 1

extern int Port_Setting(const char *name, int def); /* plat_settings.c: the saved settings */
extern int Port_AspectMilli(void);

/* CPU scratch for pass merging; released by Android transient-memory trim. */
static GsDraw *sPassMergeTmp;
static signed char *sPassMergeReads;
static uint8_t *sPassMergeDone;
static uint32_t sPassMergeCapacity;

static SDL_Window *sWindow; /* the shared window (GsDraw_WindowCreate) */
static SDL_GPUDevice *sDev;
/* SDL wait APIs report device/driver failures through their bool result and thread-local error. */
static int gpu_wait_idle_checked(const char *where) {
    SDL_ClearError();
    if (!SDL_WaitForGPUIdle(sDev)) {
        const char *error = SDL_GetError();
        fprintf(stderr, "bt3: gpu-wait-idle-failed path=%s error=%s\n",
                where != NULL ? where : "unknown",
                error != NULL && error[0] != '\0' ? error : "(no SDL error)");
        return 0;
    }
    return 1;
}

static int gpu_wait_fences_checked(SDL_GPUFence *const *fences, Uint32 count, const char *where) {
    SDL_ClearError();
    if (!SDL_WaitForGPUFences(sDev, true, fences, count)) {
        const char *error = SDL_GetError();
        fprintf(stderr, "bt3: gpu-wait-fence-failed path=%s count=%u error=%s\n",
                where != NULL ? where : "unknown", count,
                error != NULL && error[0] != '\0' ? error : "(no SDL error)");
        return 0;
    }
    return 1;
}


static int sWindowClaimed;
/* The present thread submits a command buffer while the render thread acquires and begins others from the same pools;
   the Vulkan spec wants a pool externally synchronised there. Mali tolerates it; the Adreno driver crashed in it
   (SIGSEGV in vkBeginCommandBuffer, SIGABRT in vkEndCommandBuffer), so only Mali gets the thread. */
static int sPresentAllowed;
static SDL_GPUTextureFormat sDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
static int sShadowStencil;
static SDL_GPUShader *sFsAny; /* gs.frag with depth_any: used for every pipeline once the driver has refused gs.frag */
static int sUseFsAny;
static SDL_GPUShader *sVs, *sFs, *sFsNz, *sFsWb; /* (Nz: gs.frag without its depth output, key bit 23; Wb: and with the glow chain's sampling, bit 25) */
static SDL_GPUBuffer *sVbuf;
static Uint32 sVbufCapacity;
/* One mapped upload buffer for the three geometry streams; offsets keep their regions independent. */
static SDL_GPUTransferBuffer *sGeomXfer;
static Uint32 sGeomXferSize;
#define GS_GEOM_XFER_MIN (1u << 20)
/* Staging for decoded texture levels; grows only before acquiring the frame command buffer. */
static SDL_GPUTransferBuffer *sTexUploadXfer;
static Uint32 sTexUploadXferSize;
#define GS_TEX_XFER_MIN (1u << 20)
static SDL_GPUTransferBuffer *sReadbackXfer;
static Uint32 sReadbackXferSize;
/* StoreImage reads on the game thread; Android's trim callback releases on the renderer thread. */
static pthread_mutex_t sReadbackLock = PTHREAD_MUTEX_INITIALIZER;
/* Dedicated to render-thread diagnostic screenshots; never shared with game-thread target reads. */
static SDL_GPUTransferBuffer *sShotXfer;
static Uint32 sShotXferSize;
static SDL_GPUSampler *sSamplers[16]; /* bit 0 filtered, bit 1 / 2 clamped in u / v, bit 3 with the smaller copies (mip levels) */
static SDL_GPUTexture *sWhite;
static SDL_GPUGraphicsPipeline *sOutlinePipe, *sKeyPipe;
/* A script mod's look pass (native effect 6, shaders/grade.frag; gs_draw.c grade_add): its pipeline and the copy of
   the picture it reads, and the scene's average colour followed slowly (avg.frag) for its colour balance. */
static SDL_GPUGraphicsPipeline *sGradePipe, *sAvgPipe;
static SDL_GPUTexture *sGradeCopy, *sBalance; /* (the copy has mipmaps; sBalance: 1 x 1) */
static SDL_GPUSampler *sGradeSampler;         /* linear, between mipmaps too */
static Uint32 sGradeW, sGradeH, sGradeLevels;
static int sBalanceFresh = 1;
static SDL_GPUTexture *sFbTex[2]; /* pictures uploaded into the two display buffers (movies) */
static SDL_GPUTransferBuffer *sFbXfer[2]; /* reusable upload buffers for movie frames */
static unsigned sFbUploadFailures[2], sFbUploadFrames[2];

static void fb_upload_failed(int index, const char *stage) {
    unsigned n = ++sFbUploadFailures[index];
    if (n <= 8 || (n % 64u) == 0) {
        fprintf(stderr, "[media][gpu] movie framebuffer upload failed buffer=%d stage=%s failures=%u frame=%u error=%s\n",
                index, stage, n, gGsFrame, SDL_GetError());
    }
}
static SDL_GPUShader *sFxVs, *sDclutFs;
static SDL_GPUTexture *sDateCopy; /* the alpha bytes as they were before a run of draws that test them (TEST.DATE) */
static SDL_GPUTexture *sAuxCopy;  /* the alpha bytes, copied so that a pass can read them while it writes them */
static SDL_GPUTexture *sFeedbackCopy; /* full-size colour snapshot for ordered self-feedback draws */
/* The attachments of gsTargets[i]: what the shared table holds is GS state only, this is the GPU side of it. */
static SDL_GPUTexture *sTgCol[MAX_TARGETS], *sTgAux[MAX_TARGETS], *sTgDep[MAX_TARGETS];
static SDL_GPUBuffer *sVuVbuf;
static SDL_GPUBuffer *sVuIbuf;          /* gsVuIdx */
static Uint32 sVuVbufCapacity, sVuIbufCapacity;
static Uint32 sVuUniformCapacity[3];
#define GS_GEOM_VERT_MIN 4096u
#define GS_GEOM_VU_VERT_MIN 4096u
#define GS_GEOM_VU_IDX_MIN 8192u
#define GS_GEOM_UNIFORM_MIN 128u
static SDL_GPUShader *sVu0Vs, *sVu4Vs, *sVu6Vs; /* original UBO path, kept as fallback */
static SDL_GPUShader *sVu0SsboVs, *sVu4SsboVs, *sVu6SsboVs;
static SDL_GPUBuffer *sVuUniformBuf[3], *sVuIndexVbuf;
static unsigned sVuUniformSlot;
static int sVuStorageOn;
static int sVuIndexUploaded;
static int sForce32BitVuIndices; /* optional CPU-side index-conversion trade-off; off by default */
static int sVuIndex16; /* this frame's VU vertices fit in 16-bit indices */
static uint32_t sVuUniformIndices[MAX_VU_UNIFORMS];

typedef struct Pipe {
    uint32_t key;
    SDL_GPUGraphicsPipeline *p;
    int noAux; /* 1 + the index of the same pipeline without the alpha byte (key bit 26), 0 = not looked up yet */
} Pipe;
#define PIPE_CACHE_CAPACITY 1024
/* Leave one quarter of the runtime cache available for combinations first seen this run.
   The persisted set is a rolling window, so frequently used recent pipelines remain warm. */
#define PIPE_PRELOAD_LIMIT 768
static Pipe sPipes[PIPE_CACHE_CAPACITY];
static int sPipeCount;
/* Pipeline keys are looked up for every recorded draw. Keep a 2x open-addressed index so
   the hot path does not scan the whole pipeline array on every draw. */
#define PIPE_HASH_SIZE 2048u
static uint16_t sPipeHash[PIPE_HASH_SIZE]; /* pipeline index + 1; zero means empty */
static uint32_t sPipeKeysPending[PIPE_CACHE_CAPACITY];
static int sPipeKeysPendingCount;
static const char *pipeline_file(void);
uint64_t gPipeCacheHits, gPipeCacheMisses;
uint64_t gPipeLinearChecks, gPipeBackendHits, gPipeBackendMisses;

/* Keep only the most recently used distinct keys. Moving duplicates to the end makes
   the bounded file a rolling history rather than permanently favoring old entries. */
static void pipeline_key_remember(uint32_t *keys, int *count, int limit, uint32_t key) {
    int i;
    for (i = 0; i < *count; i++) {
        if (keys[i] == key) {
            if (i + 1 < *count) {
                memmove(&keys[i], &keys[i + 1], (size_t)(*count - i - 1) * sizeof(*keys));
            }
            (*count)--;
            break;
        }
    }
    if (*count == limit) {
        memmove(keys, keys + 1, (size_t)(limit - 1) * sizeof(*keys));
        (*count)--;
    }
    keys[(*count)++] = key;
}

/* Replace the cache file atomically; on failure the previous file remains intact. */
static int pipelines_write_keys(const uint32_t *keys, int count) {
    const char *path = pipeline_file();
    size_t n = strlen(path);
    char *tmp;
    FILE *f;
    int i, ok = 1;
    if (n > SIZE_MAX - 5) return 0;
    tmp = malloc(n + 5);
    if (tmp == NULL) return 0;
    snprintf(tmp, n + 5, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (f == NULL) {
        free(tmp);
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (fprintf(f, "%08x\n", keys[i]) < 0) { ok = 0; break; }
    }
    if (fclose(f) != 0) ok = 0;
    if (ok && rename(tmp, path) == 0) {
        free(tmp);
        return 1;
    }
    remove(tmp);
    free(tmp);
    return 0;
}

/* Persist newly discovered keys as a bounded, deduplicated rolling set. */
static void pipelines_save_pending(void) {
    uint32_t keys[PIPE_PRELOAD_LIMIT];
    FILE *f;
    unsigned key;
    int count = 0, i;
    if (sPipeKeysPendingCount == 0) return;
    f = fopen(pipeline_file(), "r");
    if (f != NULL) {
        while (fscanf(f, "%x", &key) == 1) {
            if ((key & ~0x7FF7FFFu) == 0) {
                pipeline_key_remember(keys, &count, PIPE_PRELOAD_LIMIT, key);
            }
        }
        fclose(f);
    }
    for (i = 0; i < sPipeKeysPendingCount; i++) {
        pipeline_key_remember(keys, &count, PIPE_PRELOAD_LIMIT, sPipeKeysPending[i]);
    }
    if (pipelines_write_keys(keys, count)) sPipeKeysPendingCount = 0;
}

/* textures created this frame, to upload in the copy pass */
#define MAX_PENDING 4096
static struct { SDL_GPUTexture *tex; uint32_t w, h; uint32_t *px; uint32_t bytes, level; int owns; /* bytes 0: w * h * 4 */ } sPending[MAX_PENDING];
static int sPendingCount;

static uint64_t gpu_now(void) { return SDL_GetTicksNS(); }

static int mobile_profile_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BT3_MOBILE_PROFILE");
        on = e == NULL || atoi(e) != 0;
    }
    return on;
}

/* Classify only from the device/driver strings supplied by SDL. Unknown stays unknown. */
static int gpu_text_has_ci(const char *text, const char *needle) {
    const unsigned char *p, *q;
    if (text == NULL || needle == NULL || *needle == '\0') return 0;
    for (p = (const unsigned char *)text; *p; ++p) {
        for (q = (const unsigned char *)needle; *q; ++q) {
            unsigned char a = p[q - (const unsigned char *)needle];
            if (a == 0 || SDL_tolower(a) != SDL_tolower(*q)) break;
        }
        if (*q == 0) return 1;
    }
    return 0;
}
static const char *gpu_family_name(const char *name, const char *driver, const char *info) {
    if (gpu_text_has_ci(name,"adreno") || gpu_text_has_ci(driver,"adreno") || gpu_text_has_ci(info,"adreno")) return "Qualcomm Adreno";
    if (gpu_text_has_ci(name,"mali") || gpu_text_has_ci(driver,"mali") || gpu_text_has_ci(info,"mali")) return "ARM Mali";
    if (gpu_text_has_ci(name,"xclipse") || gpu_text_has_ci(driver,"xclipse") || gpu_text_has_ci(info,"xclipse")) return "AMD Xclipse";
    if (gpu_text_has_ci(name,"amd") || gpu_text_has_ci(driver,"amd") || gpu_text_has_ci(info,"amd")) return "AMD (family unspecified)";
    if (gpu_text_has_ci(name,"qualcomm") || gpu_text_has_ci(driver,"qualcomm") || gpu_text_has_ci(info,"qualcomm")) return "Qualcomm (family unspecified)";
    if (gpu_text_has_ci(name,"arm") || gpu_text_has_ci(driver,"arm") || gpu_text_has_ci(info,"arm")) return "ARM (family unspecified)";
    return "unknown";
}

/* Per-upload clock reads are diagnostic only; keep them out of the normal frame path. */
static void present_flush(void); /* (the present thread, below) */

/* Geometry staging is sized to the current frame, not to every hard-limit maximum.
   Replacements happen only at a frame boundary or after the Android trim path has idled the GPU. */
static int geom_xfer_resize(Uint32 wanted) {
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_GPUTransferBuffer *next;
    Uint32 capacity = GS_GEOM_XFER_MIN;
    if (wanted < GS_GEOM_XFER_MIN) wanted = GS_GEOM_XFER_MIN;
    while (capacity < wanted && capacity <= 0x7FFFFFFFu) capacity <<= 1;
    if (capacity < wanted) return 0;
    if (sGeomXfer != NULL && capacity == sGeomXferSize) return 1;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    ti.size = capacity;
    next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    if (next == NULL && sGeomXfer != NULL) {
        /* Under memory pressure, avoid requiring old + new staging allocations at once. */
        present_flush();
        gpu_wait_idle_checked("gpu-idle");
        SDL_ReleaseGPUTransferBuffer(sDev, sGeomXfer);
        sGeomXfer = NULL;
        sGeomXferSize = 0;
        next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    }
    if (next == NULL) return 0;
    /* The old transfer buffer may still be referenced by a submitted copy command. */
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (sGeomXfer != NULL) SDL_ReleaseGPUTransferBuffer(sDev, sGeomXfer);
    sGeomXfer = next;
    sGeomXferSize = capacity;
    return 1;
}

static int geom_gpu_buffer_ensure(SDL_GPUBuffer **buffer, Uint32 *capacity, Uint32 wanted,
                                  Uint32 minimum, Uint32 maximum, SDL_GPUBufferUsageFlags usage, int force) {
    SDL_GPUBufferCreateInfo bi;
    SDL_GPUBuffer *next;
    Uint32 target = minimum;
    if (wanted > maximum) return 0;
    if (wanted < minimum) wanted = minimum;
    while (target < wanted && target <= 0x7FFFFFFFu) target <<= 1;
    if (target < wanted || target > maximum) target = maximum;
    if (!force && *buffer != NULL && *capacity >= wanted) return 1;
    SDL_zero(bi);
    bi.usage = usage;
    bi.size = target;
    next = SDL_CreateGPUBuffer(sDev, &bi);
    if (next == NULL) return 0;
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (*buffer != NULL) SDL_ReleaseGPUBuffer(sDev, *buffer);
    *buffer = next;
    *capacity = target;
    return 1;
}

static int geom_gpu_buffers_ensure(uint32_t verts, uint32_t vuVerts, uint32_t vuIndices, uint32_t uniforms) {
    struct GeomBufferGrowth {
        SDL_GPUBuffer **buffer;
        Uint32 *capacity;
        Uint32 wanted, minimum, maximum, target;
        SDL_GPUBufferUsageFlags usage;
        SDL_GPUBuffer *next;
    } growth[6];
    const Uint32 vuIndexSize = sVuIndex16 ? (Uint32)sizeof(uint16_t) : (Uint32)sizeof(uint32_t);
    int count = 3, i, staged = 1;

    growth[0] = (struct GeomBufferGrowth){ &sVbuf, &sVbufCapacity,
        verts * (Uint32)sizeof(Vtx), GS_GEOM_VERT_MIN * (Uint32)sizeof(Vtx),
        MAX_VERTS * (Uint32)sizeof(Vtx), 0, SDL_GPU_BUFFERUSAGE_VERTEX, NULL };
    growth[1] = (struct GeomBufferGrowth){ &sVuVbuf, &sVuVbufCapacity,
        vuVerts * 48u, GS_GEOM_VU_VERT_MIN * 48u, MAX_VU_VERTS * 48u,
        0, SDL_GPU_BUFFERUSAGE_VERTEX, NULL };
    growth[2] = (struct GeomBufferGrowth){ &sVuIbuf, &sVuIbufCapacity,
        vuIndices * vuIndexSize, GS_GEOM_VU_IDX_MIN * vuIndexSize,
        MAX_VU_IDX * (Uint32)sizeof(uint32_t), 0, SDL_GPU_BUFFERUSAGE_INDEX, NULL };
    if (sVuStorageOn) {
        for (i = 0; i < 3; i++) {
            growth[count++] = (struct GeomBufferGrowth){ &sVuUniformBuf[i], &sVuUniformCapacity[i],
                uniforms * (Uint32)sizeof(Vu0Uniform), GS_GEOM_UNIFORM_MIN * (Uint32)sizeof(Vu0Uniform),
                MAX_VU_UNIFORMS * (Uint32)sizeof(Vu0Uniform), 0,
                SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, NULL };
        }
    }

    /* Stage every required replacement while the current frame's buffers remain intact.
       A successful batch needs only one drain of the present queue and one GPU-idle wait. */
    for (i = 0; i < count; i++) {
        SDL_GPUBufferCreateInfo bi;
        Uint32 wanted = growth[i].wanted < growth[i].minimum ? growth[i].minimum : growth[i].wanted;
        Uint32 target = growth[i].minimum;
        if (wanted > growth[i].maximum) { staged = 0; break; }
        while (target < wanted && target <= 0x7FFFFFFFu) target <<= 1;
        if (target < wanted || target > growth[i].maximum) target = growth[i].maximum;
        growth[i].target = target;
        if (growth[i].buffer != NULL && *growth[i].buffer != NULL &&
            *growth[i].capacity >= wanted) continue;
        SDL_zero(bi);
        bi.usage = growth[i].usage;
        bi.size = target;
        growth[i].next = SDL_CreateGPUBuffer(sDev, &bi);
        if (growth[i].next == NULL) { staged = 0; break; }
    }

    if (staged) {
        int changed = 0;
        for (i = 0; i < count; i++) {
            if (growth[i].next != NULL) { changed = 1; break; }
        }
        if (changed) {
            present_flush();
            gpu_wait_idle_checked("gpu-idle");
            for (i = 0; i < count; i++) {
                if (growth[i].next == NULL) continue;
                if (*growth[i].buffer != NULL) SDL_ReleaseGPUBuffer(sDev, *growth[i].buffer);
                *growth[i].buffer = growth[i].next;
                *growth[i].capacity = growth[i].target;
                growth[i].next = NULL;
            }
        }
        return 1;
    }

    /* A batch can temporarily need old + new memory for several streams. If that
       exceeds the device budget, discard staged objects and retain the original
       one-at-a-time replacement path, which can retire each old buffer before retrying. */
    for (i = 0; i < count; i++) {
        if (growth[i].next != NULL) {
            SDL_ReleaseGPUBuffer(sDev, growth[i].next);
            growth[i].next = NULL;
        }
    }
    {
        int ok = 1;
        if (!geom_gpu_buffer_ensure(&sVbuf, &sVbufCapacity, verts * (Uint32)sizeof(Vtx),
            GS_GEOM_VERT_MIN * (Uint32)sizeof(Vtx), MAX_VERTS * (Uint32)sizeof(Vtx),
            SDL_GPU_BUFFERUSAGE_VERTEX, 0)) ok = 0;
        if (!geom_gpu_buffer_ensure(&sVuVbuf, &sVuVbufCapacity, vuVerts * 48u,
            GS_GEOM_VU_VERT_MIN * 48u, MAX_VU_VERTS * 48u,
            SDL_GPU_BUFFERUSAGE_VERTEX, 0)) ok = 0;
        if (!geom_gpu_buffer_ensure(&sVuIbuf, &sVuIbufCapacity, vuIndices * vuIndexSize,
            GS_GEOM_VU_IDX_MIN * vuIndexSize, MAX_VU_IDX * (Uint32)sizeof(uint32_t),
            SDL_GPU_BUFFERUSAGE_INDEX, 0)) ok = 0;
        if (sVuStorageOn) {
            for (i = 0; i < 3; i++) {
                if (!geom_gpu_buffer_ensure(&sVuUniformBuf[i], &sVuUniformCapacity[i],
                    uniforms * (Uint32)sizeof(Vu0Uniform), GS_GEOM_UNIFORM_MIN * (Uint32)sizeof(Vu0Uniform),
                    MAX_VU_UNIFORMS * (Uint32)sizeof(Vu0Uniform),
                    SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 0)) ok = 0;
            }
        }
        return ok;
    }
}

static void geom_gpu_buffers_trim(void) {
    int i;
    /* Called only after present_flush() and GPU idle. Drop the buffers instead of
       allocating minimum-size replacements while the system is under memory pressure.
       geom_gpu_buffers_ensure() recreates the baseline buffers during the next frame setup. */
    if (sVbuf != NULL) {
        SDL_ReleaseGPUBuffer(sDev, sVbuf);
        sVbuf = NULL;
    }
    sVbufCapacity = 0;
    if (sVuVbuf != NULL) {
        SDL_ReleaseGPUBuffer(sDev, sVuVbuf);
        sVuVbuf = NULL;
    }
    sVuVbufCapacity = 0;
    if (sVuIbuf != NULL) {
        SDL_ReleaseGPUBuffer(sDev, sVuIbuf);
        sVuIbuf = NULL;
    }
    sVuIbufCapacity = 0;
    for (i = 0; i < 3; i++) {
        if (sVuUniformBuf[i] != NULL) {
            SDL_ReleaseGPUBuffer(sDev, sVuUniformBuf[i]);
            sVuUniformBuf[i] = NULL;
        }
        sVuUniformCapacity[i] = 0;
    }
}

static int tex_upload_xfer_ensure(void) {
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_GPUTransferBuffer *next;
    Uint32 total = 0, capacity = GS_TEX_XFER_MIN;
    int i;
    if (sPendingCount == 0) return 1;
    for (i = 0; i < sPendingCount; i++) {
        uint32_t bytes = sPending[i].bytes ? sPending[i].bytes : sPending[i].w * sPending[i].h * 4u;
        uint32_t aligned = (bytes + 15u) & ~15u;
        if (aligned < bytes || total > UINT32_MAX - aligned) return 0;
        total += aligned;
    }
    if (sTexUploadXfer != NULL && total <= sTexUploadXferSize) return 1;
    while (capacity < total && capacity <= 0x7FFFFFFFu) capacity <<= 1;
    if (capacity < total) return 0;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    ti.size = capacity;
    next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    if (next == NULL && sTexUploadXfer != NULL) {
        /* Under memory pressure, retry without retaining both staging allocations. */
        present_flush();
        gpu_wait_idle_checked("gpu-idle");
        SDL_ReleaseGPUTransferBuffer(sDev, sTexUploadXfer);
        sTexUploadXfer = NULL;
        sTexUploadXferSize = 0;
        next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    }
    if (next == NULL) return 0;
    /* No frame command buffer has been acquired yet: drain old users before retiring the old staging buffer. */
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (sTexUploadXfer != NULL) SDL_ReleaseGPUTransferBuffer(sDev, sTexUploadXfer);
    sTexUploadXfer = next;
    sTexUploadXferSize = capacity;
    return 1;
}

static uint64_t upload_now(int enabled) { return enabled ? gpu_now() : 0; }

#define SHADER_FORMAT SDL_GPU_SHADERFORMAT_SPIRV
#define SHADER_ENTRY "main"
#define SHADER_CODE(name) name##Spv, sizeof(name##Spv)
static SDL_GPUShader *shader(const unsigned char *code, size_t size, SDL_GPUShaderStage stage, int samplers, int ubos) {
    SDL_GPUShaderCreateInfo ci;
    SDL_zero(ci);
    ci.code = code;
    ci.code_size = size;
    ci.entrypoint = SHADER_ENTRY;
    ci.format = SHADER_FORMAT;
    ci.stage = stage;
    ci.num_samplers = (Uint32)samplers;
    ci.num_uniform_buffers = (Uint32)ubos;
    return SDL_CreateGPUShader(sDev, &ci);
}

static SDL_GPUShader *shader_storage(const unsigned char *code, size_t size, SDL_GPUShaderStage stage, int storage_buffers) {
    SDL_GPUShaderCreateInfo ci;
    SDL_zero(ci);
    ci.code = code;
    ci.code_size = size;
    ci.entrypoint = SHADER_ENTRY;
    ci.format = SHADER_FORMAT;
    ci.stage = stage;
    ci.num_storage_buffers = (Uint32)storage_buffers;
    return SDL_CreateGPUShader(sDev, &ci);
}

static void pipelines_preload(void);

/* Alpha-copy images are sized to the current render target. Keep the DATE image resident because
   ordinary draws bind it; the less common auxiliary image can be recreated only when its effects need it. */
static int copy_texture_ensure(SDL_GPUTexture **texture) {
    SDL_GPUTextureCreateInfo ci;
    if (*texture != NULL) return 1;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ci.width = GS_W * SCALE;
    ci.height = GS_H * SCALE;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    *texture = SDL_CreateGPUTexture(sDev, &ci);
    return *texture != NULL;
}

static unsigned sFeedbackCopyFailures;
static void feedback_copy_failed(const char *reason, int target) {
    unsigned count = ++sFeedbackCopyFailures;
    uint32_t fbp = target >= 0 && target < MAX_TARGETS ? gsTargets[target].fbp : UINT32_MAX;
    if (count == 1 || (count % 120u) == 0) {
        fprintf(stderr,
                "gs-feedback-copy-failed backend=sdl-gpu frame=%u target=%d fbp=%u reason=%s count=%u\n",
                gGsFrame, target, fbp, reason, count);
    }
}

static int feedback_texture_ensure(void) {
    SDL_GPUTextureCreateInfo ci;
    if (sFeedbackCopy != NULL) return 1;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ci.width = GS_W * SCALE;
    ci.height = GS_H * SCALE;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    sFeedbackCopy = SDL_CreateGPUTexture(sDev, &ci);
    return sFeedbackCopy != NULL;
}
static GsTex feedback_tex(void) {
    return feedback_texture_ensure() ? (GsTex)(uintptr_t)sFeedbackCopy : 0;
}
static void copies_create(void) {
    /* Allocate independently: failure of one optional helper must not hide the other's status. */
    (void)copy_texture_ensure(&sDateCopy);
    (void)copy_texture_ensure(&sAuxCopy);
    (void)feedback_texture_ensure();
}

/* --- the attachments of the shared targets ------------------------------------------------------------ */

/* Spare render targets, made only after a direct allocation demonstrates demand for another target.
   A target is three large images (colour, helper, depth); prepare at most one per quiet frame, and never more
   than the number of recent direct allocations or the historical session peak can justify. Android trim
   clears both the images and pending refill demand. BT3_TARGET_SPARES=0: none. */
#define TARGET_SPARES 4
#define GPU_SPARE_BUDGET_BYTES (96ull << 20)
static SDL_GPUTexture *sSpareCol[TARGET_SPARES], *sSpareAux[TARGET_SPARES], *sSpareDep[TARGET_SPARES];
static int sSpareCount, sTargetPeak = -1, sSpareOn = -1;
static int sTargetRefillDemand;
static uint64_t sTargetSpareBytes, sPoolBytes;

/* Conservative estimate for a spare target: RGBA8 colour (4 B/px), R8 auxiliary
   (1 B/px), and up to 32-bit depth (4 B/px). Active targets are not part of this
   transient-reservation budget. */
static uint64_t target_spare_bytes(void) {
    return (uint64_t)GS_W * SCALE * (uint64_t)GS_H * SCALE * 9u;
}

static int target_make(SDL_GPUTexture **col, SDL_GPUTexture **aux, SDL_GPUTexture **dep) {
    SDL_GPUTextureCreateInfo ci;
    *col = *aux = *dep = NULL;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = GS_W * SCALE;
    ci.height = GS_H * SCALE;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    *col = SDL_CreateGPUTexture(sDev, &ci);
    if (*col != NULL) {
        ci.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        *aux = SDL_CreateGPUTexture(sDev, &ci);
    }
    if (*aux != NULL) {
        ci.format = sDepthFormat;
        ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER; /* the depth effects read it */
        *dep = SDL_CreateGPUTexture(sDev, &ci);
    }
    if (*col == NULL || *aux == NULL || *dep == NULL) {
        if (*col != NULL) SDL_ReleaseGPUTexture(sDev, *col);
        if (*aux != NULL) SDL_ReleaseGPUTexture(sDev, *aux);
        if (*dep != NULL) SDL_ReleaseGPUTexture(sDev, *dep);
        *col = *aux = *dep = NULL;
        return 0;
    }
    return 1;
}

static int target_ensure(int i) {
    extern int Port_Setting(const char *name, int def);
    extern void Port_SettingSave(const char *name, int value);
    if (sSpareCount > 0) {
        uint64_t spareBytes = target_spare_bytes();
        sSpareCount--;
        sTargetSpareBytes = sTargetSpareBytes >= spareBytes ? sTargetSpareBytes - spareBytes : 0;
        sTgCol[i] = sSpareCol[sSpareCount];
        sTgAux[i] = sSpareAux[sSpareCount];
        sTgDep[i] = sSpareDep[sSpareCount];
        sSpareCol[sSpareCount] = NULL;
        sSpareAux[sSpareCount] = NULL;
        sSpareDep[sSpareCount] = NULL;
    } else {
        if (!target_make(&sTgCol[i], &sTgAux[i], &sTgDep[i])) {
            return 0;
        }
        /* Only replenish reservations after an allocation was actually needed.
           Saturation bounds deferred work to the small spare-target limit. */
        if (sTargetRefillDemand < TARGET_SPARES) {
            sTargetRefillDemand++;
        }
    }
    if (sTargetPeak < 0) {
        sTargetPeak = Port_Setting("gpu_targets_peak", 0);
    }
    if (i + 1 > sTargetPeak) { /* (a new most, kept for the next run: written now, as nothing writes the settings at the end) */
        extern void Port_SettingsWrite(void);
        sTargetPeak = i + 1;
        Port_SettingSave("gpu_targets_peak", sTargetPeak);
        Port_SettingsWrite();
    }
    return 1;
}

static void targets_refill(uint64_t drawn) {
    extern int Port_Setting(const char *name, int def);
    if (sSpareOn < 0) {
        sSpareOn = getenv("BT3_TARGET_SPARES") == NULL || atoi(getenv("BT3_TARGET_SPARES")) != 0;
    }
    if (sTargetPeak < 0) {
        sTargetPeak = Port_Setting("gpu_targets_peak", 0);
    }
    {
        uint64_t bytes = target_spare_bytes();
        if (!sSpareOn || sTargetRefillDemand == 0 || drawn > 6000000ull ||
            sSpareCount == TARGET_SPARES || gsTargetCount + sSpareCount >= sTargetPeak ||
            sPoolBytes > GPU_SPARE_BUDGET_BYTES ||
            sTargetSpareBytes > GPU_SPARE_BUDGET_BYTES - sPoolBytes ||
            bytes > GPU_SPARE_BUDGET_BYTES - sPoolBytes - sTargetSpareBytes) {
            return;
        }
        if (!target_make(&sSpareCol[sSpareCount], &sSpareAux[sSpareCount], &sSpareDep[sSpareCount])) {
            return;
        }
        sSpareCount++;
        sTargetSpareBytes += bytes;
        sTargetRefillDemand--;
    }
}

static void target_drop(int i) {
    SDL_ReleaseGPUTexture(sDev, sTgCol[i]);
    SDL_ReleaseGPUTexture(sDev, sTgAux[i]);
    SDL_ReleaseGPUTexture(sDev, sTgDep[i]);
}

static GsTex target_color(int i) { return (GsTex)(uintptr_t)sTgCol[i]; }
static GsTex target_aux(int i) { return (GsTex)(uintptr_t)sTgAux[i]; }
static GsTex target_depth(int i) { return (GsTex)(uintptr_t)sTgDep[i]; }

/* --- textures ------------------------------------------------------------------- */

/* The format a texture pack's replacement can be in (gs_draw.h's GS_TEXFMT_*), as SDL GPU wants it. */
static const SDL_GPUTextureFormat kTexFormat[4] = {SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM,
                                                   SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM};

/* Makes a texture object; the levels' pixels come with tex_upload (the copy pass uploads them). 0 = unsupported. */
/* Spare images, made ahead in genuinely quiet frames. The target reservation follows a smoothed per-list
   request rate for each size (four lists of demand plus a small safety margin), rather than reserving 32 for every
   small size. 32 per size maximum; 96 MB total. Refill only after a list under 6 ms, at most one image per frame
   and a 1 ms scheduling budget. One SDL texture creation can itself exceed that budget. An image let go is not
   taken back (the graphics chip may still read it). BT3_TEX_POOL=0: none. */
#define POOL_SIZES 24
#define POOL_MAX 32
static struct { uint32_t w, h; SDL_GPUTexture *spare[POOL_MAX]; int count, want; unsigned demandQ8;
    unsigned listGs, listClut, listPack, listOther, listHits, listMisses, listMade; } sPool[POOL_SIZES];
static int sPoolCount, sPoolOn = -1;
static unsigned sPoolNext;

void GsGpu_PoolListStart(void) {
    int i;
    for (i = 0; i < sPoolCount; i++) {
        sPool[i].listGs = sPool[i].listClut = sPool[i].listPack = sPool[i].listOther = 0;
        sPool[i].listHits = sPool[i].listMisses = sPool[i].listMade = 0;
    }
}

/* Per-list counters are reset by GsGpu_ListStart in gs_draw.c. */
extern unsigned gDrawPoolRequests, gDrawPoolEligible, gDrawPoolHits, gDrawPoolMisses;
extern unsigned gDrawPoolOff, gDrawPoolFormat, gDrawPoolLevels, gDrawPoolSize, gDrawPoolDimensions, gDrawPoolTableFull;
extern unsigned gDrawPoolRefillCalls, gDrawPoolRefillMade, gDrawPoolRefillDisabled, gDrawPoolRefillBusy;
extern unsigned gDrawPoolRefillBudget, gDrawPoolRefillMemory, gDrawPoolRefillFailed;
extern uint64_t gDrawPoolRefillNs;

static SDL_GPUTexture *image_make(uint32_t w, uint32_t h, int format, int levels) {
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = kTexFormat[format & 3];
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = w;
    ci.height = h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = (Uint32)(levels < 1 ? 1 : levels);
    return SDL_CreateGPUTexture(sDev, &ci);
}

/* The pool of w x h, or -1 for a texture of another kind. */
static int pool_find(uint32_t w, uint32_t h, int format, int levels) {
    extern unsigned gDrawPoolCreateKind;
    int i;
    if (sPoolOn < 0) {
        sPoolOn = getenv("BT3_TEX_POOL") == NULL || atoi(getenv("BT3_TEX_POOL")) != 0;
    }
    gDrawPoolRequests++;
    if (!sPoolOn) {
        gDrawPoolOff++;
        return -1;
    }
    if (format != GS_TEXFMT_RGBA8) {
        gDrawPoolFormat++;
        return -1;
    }
    if (levels > 1) {
        gDrawPoolLevels++;
        return -1;
    }
    if (w == 0 || h == 0 || w > 1024 || h > 1024) {
        gDrawPoolSize++;
        return -1;
    }
    if ((w & (w - 1)) || (h & (h - 1))) {
        gDrawPoolDimensions++;
        return -1;
    }
    for (i = 0; i < sPoolCount && (sPool[i].w != w || sPool[i].h != h); i++) {
    }
    if (i == sPoolCount) {
        if (sPoolCount == POOL_SIZES) {
            gDrawPoolTableFull++;
            return -1;
        }
        sPool[sPoolCount].w = w;
        sPool[sPoolCount].h = h;
        sPoolCount++;
    }
    gDrawPoolEligible++;
    switch (gDrawPoolCreateKind) {
    case 1: sPool[i].listClut++; break;
    case 2: sPool[i].listPack++; break;
    case 3: sPool[i].listOther++; break;
    default: sPool[i].listGs++; break;
    }
    return i;
}

static void pool_refill(uint64_t drawn) {
    uint64_t start = gpu_now(), until;
    int n;
    gDrawPoolRefillCalls++;
    if (sPoolOn != 1) {
        if (sPoolOn == 0) { gDrawPoolRefillDisabled++; }
        gDrawPoolRefillNs += gpu_now() - start;
        return;
    }
    /* Update each size's demand estimate even on busy lists: otherwise the pool would learn only from
       the rare quiet frames. Q8 EMA (1/8 new sample); reserve about four lists of smoothed demand plus two
       spare images, clamped to the per-size limit. This adapts to real use without filling cold sizes to 32. */
    for (n = 0; n < sPoolCount; n++) {
        unsigned requests = sPool[n].listGs + sPool[n].listClut + sPool[n].listPack + sPool[n].listOther;
        unsigned target;
        if (requests > POOL_MAX) requests = POOL_MAX;
        sPool[n].demandQ8 = (sPool[n].demandQ8 * 7u + requests * 256u) / 8u;
        if (sPool[n].demandQ8 == 0) {
            sPool[n].want = 0;
        } else {
            target = (sPool[n].demandQ8 * 4u + 255u) / 256u + 2u;
            sPool[n].want = target > POOL_MAX ? POOL_MAX : (int)target;
        }
    }
    /* Do not spend CPU time preparing or retiring textures on a frame that already used its quiet-time allowance. */
    if (drawn > 6000000ull) {
        gDrawPoolRefillBusy++;
        gDrawPoolRefillNs += gpu_now() - start;
        return;
    }
    /* Spare images have never been submitted to the GPU. Retire at most one excess image per quiet frame,
       after demand has decayed, so cold sizes release memory without creating per-frame allocation churn. */
    if (sPoolCount > 0) {
        for (n = 0; n < sPoolCount; n++) {
            int i = (int)((sPoolNext + (unsigned)n) % (unsigned)sPoolCount);
            if (sPool[i].count > sPool[i].want) {
                SDL_GPUTexture *texture = sPool[i].spare[--sPool[i].count];
                sPool[i].spare[sPool[i].count] = NULL;
                if (texture != NULL) {
                    SDL_ReleaseGPUTexture(sDev, texture);
                    sPoolBytes -= (uint64_t)sPool[i].w * sPool[i].h * 4u;
                }
                sPoolNext = ((unsigned)i + 1u) % (unsigned)sPoolCount;
                gDrawPoolRefillNs += gpu_now() - start;
                return;
            }
        }
    }
    until = gpu_now() + 1000000ull;
    /* Round-robin the sizes with unmet demand. A single SDL creation may overrun the budget, so do at most
       one per frame; this also prevents the first size in the table from starving the others. */
    for (n = 0; n < sPoolCount; n++) {
        int i = (int)((sPoolNext + (unsigned)n) % (unsigned)sPoolCount);
        uint64_t bytes;
        SDL_GPUTexture *t;
        if (sPool[i].count >= sPool[i].want) {
            continue;
        }
        bytes = (uint64_t)sPool[i].w * sPool[i].h * 4;
        if (sTargetSpareBytes > GPU_SPARE_BUDGET_BYTES ||
            sPoolBytes > GPU_SPARE_BUDGET_BYTES - sTargetSpareBytes ||
            bytes > GPU_SPARE_BUDGET_BYTES - sTargetSpareBytes - sPoolBytes) {
            gDrawPoolRefillMemory++;
            gDrawPoolRefillNs += gpu_now() - start;
            return;
        }
        if (gpu_now() >= until) {
            gDrawPoolRefillBudget++;
            gDrawPoolRefillNs += gpu_now() - start;
            return;
        }
        sPoolNext = ((unsigned)i + 1u) % (unsigned)sPoolCount;
        t = image_make(sPool[i].w, sPool[i].h, GS_TEXFMT_RGBA8, 1);
        if (t == NULL) {
            gDrawPoolRefillFailed++;
            gDrawPoolRefillNs += gpu_now() - start;
            return;
        }
        sPool[i].spare[sPool[i].count++] = t;
        sPoolBytes += bytes;
        sPool[i].listMade++;
        gDrawPoolRefillMade++;
        gDrawPoolRefillNs += gpu_now() - start;
        return;
    }
    gDrawPoolRefillNs += gpu_now() - start;
}

/* Android memory pressure: called only on the renderer thread. Wait for the
   present worker and the GPU before releasing resources that may have been referenced
   by an earlier command buffer. Recently used targets and in-flight uploads are untouched. */
void GsVk_AndroidTrimTransientMemory(void) {
    int i;
    if (sDev == NULL) {
        return;
    }
    present_flush();
    gpu_wait_idle_checked("gpu-idle");

    /* Targets older than the same 120-frame window used by GsDraw_TargetGet's
       normal eviction policy no longer need to keep their three large attachments
       resident. Serialize with game-thread target readback before releasing them.
       Keep the shared slots (and their indices) stable; a later TargetGet recreates
       an evicted target through targetEnsure. */
    pthread_mutex_lock(&sReadbackLock);
    {
        unsigned keep = gGsFrame > 120u ? gGsFrame - 120u : 0u;
        for (i = 0; i < gsTargetCount; i++) {
            if (gsTargets[i].fbp == UINT32_MAX || gsTargets[i].last >= keep) {
                continue;
            }
            target_drop(i);
            sTgCol[i] = NULL;
            sTgAux[i] = NULL;
            sTgDep[i] = NULL;
            gsTargets[i].fbp = UINT32_MAX;
            gsTargets[i].cleared = 0;
            gsTargets[i].draws = 0;
            gsTargets[i].gen = 0;
            gsTargets[i].stale = 0;
            gsTargets[i].last = 0;
            gsTargets[i].lowres = 0;
        }
    }
    pthread_mutex_unlock(&sReadbackLock);
    sTargetRefillDemand = 0;
    while (sSpareCount > 0) {
        sSpareCount--;
        if (sSpareCol[sSpareCount] != NULL) {
            SDL_ReleaseGPUTexture(sDev, sSpareCol[sSpareCount]);
            sSpareCol[sSpareCount] = NULL;
        }
        if (sSpareAux[sSpareCount] != NULL) {
            SDL_ReleaseGPUTexture(sDev, sSpareAux[sSpareCount]);
            sSpareAux[sSpareCount] = NULL;
        }
        if (sSpareDep[sSpareCount] != NULL) {
            SDL_ReleaseGPUTexture(sDev, sSpareDep[sSpareCount]);
            sSpareDep[sSpareCount] = NULL;
        }
    }
    sTargetSpareBytes = 0;
    if (sTexUploadXfer != NULL) {
        SDL_ReleaseGPUTransferBuffer(sDev, sTexUploadXfer);
        sTexUploadXfer = NULL;
        sTexUploadXferSize = 0;
    }
    pthread_mutex_lock(&sReadbackLock);
    if (sReadbackXfer != NULL) {
        SDL_ReleaseGPUTransferBuffer(sDev, sReadbackXfer);
        sReadbackXfer = NULL;
        sReadbackXferSize = 0;
    }
    pthread_mutex_unlock(&sReadbackLock);
    if (sShotXfer != NULL) {
        SDL_ReleaseGPUTransferBuffer(sDev, sShotXfer);
        sShotXfer = NULL;
        sShotXferSize = 0;
    }
    for (i = 0; i < 2; i++) {
        if (sFbXfer[i] != NULL) {
            SDL_ReleaseGPUTransferBuffer(sDev, sFbXfer[i]);
            sFbXfer[i] = NULL;
        }
    }
    for (i = 0; i < sPoolCount; i++) {
        while (sPool[i].count > 0) {
            SDL_GPUTexture *texture = sPool[i].spare[--sPool[i].count];
            if (texture != NULL) {
                SDL_ReleaseGPUTexture(sDev, texture);
            }
            sPool[i].spare[sPool[i].count] = NULL;
        }
        sPool[i].want = 0;
        sPool[i].demandQ8 = 0;
    }
    sPoolBytes = 0;
    /* Pass-merge scratch is CPU-only and is not in use once the render thread reaches trim. */
    free(sPassMergeTmp);
    sPassMergeTmp = NULL;
    free(sPassMergeReads);
    sPassMergeReads = NULL;
    free(sPassMergeDone);
    sPassMergeDone = NULL;
    sPassMergeCapacity = 0;

    /* These images are not needed to resume ordinary rendering: DATE stays resident because it is
       bound by the normal draw path; the auxiliary and grading copies are rebuilt only if their effects recur. */
    if (sAuxCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sAuxCopy);
        sAuxCopy = NULL;
    }
    if (sFeedbackCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sFeedbackCopy);
        sFeedbackCopy = NULL;
    }
    if (sGradeCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sGradeCopy);
        sGradeCopy = NULL;
        sGradeW = sGradeH = sGradeLevels = 0;
    }

    /* Return transient geometry destinations to their small mobile baseline after GPU idle. */
    geom_gpu_buffers_trim();
    /* Geometry staging is recreated lazily by geom_xfer_resize() before the next non-empty upload.
       Drop even the baseline allocation here: keeping 4 MiB resident defeats a low-memory trim. */
    if (sGeomXfer != NULL) {
        SDL_ReleaseGPUTransferBuffer(sDev, sGeomXfer);
        sGeomXfer = NULL;
        sGeomXferSize = 0;
    }
}

static int tex_format_supported(int format) {
    if (format < GS_TEXFMT_RGBA8 || format > GS_TEXFMT_BC3) return 0;
    return SDL_GPUTextureSupportsFormat(sDev, kTexFormat[format], SDL_GPU_TEXTURETYPE_2D,
                                        SDL_GPU_TEXTUREUSAGE_SAMPLER);
}

static GsTex tex_create(uint32_t w, uint32_t h, int format, int levels) {
    SDL_GPUTextureCreateInfo ci;
    SDL_GPUTexture *tex;
    int pool = pool_find(w, h, format, levels);

    if (pool >= 0) {
        if (sPool[pool].count > 0) {
            extern unsigned gDrawImgPooled; /* BT3_DRAW_LOG */
            gDrawPoolHits++;
            sPool[pool].listHits++;
            gDrawImgPooled++;
            sPoolBytes -= (uint64_t)w * h * 4;
            return (GsTex)(uintptr_t)sPool[pool].spare[--sPool[pool].count];
        }
        gDrawPoolMisses++;
        sPool[pool].listMisses++;
    }

    if (!SDL_GPUTextureSupportsFormat(sDev, kTexFormat[format & 3], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        return 0;
    }
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = kTexFormat[format & 3];
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = w;
    ci.height = h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = (Uint32)(levels < 1 ? 1 : levels);
    {
        extern unsigned gDrawImgMade; /* BT3_DRAW_LOG */
        extern uint64_t gDrawImgNs;
        uint64_t t0 = gpu_now();
        tex = SDL_CreateGPUTexture(sDev, &ci);
        gDrawImgNs += gpu_now() - t0;
        gDrawImgMade++;
    }
    return (GsTex)(uintptr_t)tex;
}

/* Queues a level's pixels for the copy pass (which frees them). Takes ownership of `px`; 0 = dropped. */
static int tex_upload(GsTex handle, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes) {
    (void)format; /* a Vulkan texture is made with its format; the pixels arrive as they are */
    if (sPendingCount == MAX_PENDING) {
        static unsigned drops;
        unsigned n = ++drops;
        if (n <= 8 || (n % 64u) == 0) {
            fprintf(stderr, "[media][gpu] texture upload queue full; dropping owned upload count=%u size=%ux%u frame=%u\n",
                    n, w, h, gGsFrame);
        }
        free((void *)px);
        return 0;
    }
    sPending[sPendingCount].tex = (SDL_GPUTexture *)(uintptr_t)handle;
    sPending[sPendingCount].w = w;
    sPending[sPendingCount].h = h;
    sPending[sPendingCount].px = (uint32_t *)px;
    sPending[sPendingCount].bytes = bytes;
    sPending[sPendingCount].level = (uint32_t)level;
    sPending[sPendingCount].owns = 1;
    {
        extern uint64_t gDrawUpBytes; /* BT3_DRAW_LOG */
        gDrawUpBytes += bytes;
    }
    sPendingCount++;
    return 1;
}

/* Queues pack-cache pixels without taking ownership; the cache pins them until frameEnd returns. */
static int tex_upload_borrowed(GsTex handle, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes) {
    (void)format;
    if (sPendingCount == MAX_PENDING) {
        static unsigned drops;
        unsigned n = ++drops;
        if (n <= 8 || (n % 64u) == 0) {
            fprintf(stderr, "[media][gpu] texture upload queue full; dropping borrowed upload count=%u size=%ux%u frame=%u\n",
                    n, w, h, gGsFrame);
        }
        return 0;
    }
    sPending[sPendingCount].tex = (SDL_GPUTexture *)(uintptr_t)handle;
    sPending[sPendingCount].w = w;
    sPending[sPendingCount].h = h;
    sPending[sPendingCount].px = (uint32_t *)px;
    sPending[sPendingCount].bytes = bytes;
    sPending[sPendingCount].level = (uint32_t)level;
    sPending[sPendingCount].owns = 0;
    {
        extern uint64_t gDrawUpBytes;
        gDrawUpBytes += bytes;
    }
    sPendingCount++;
    return 1;
}

static void tex_destroy(GsTex tex) {
    extern unsigned gDrawImgFreed; /* BT3_DRAW_LOG */
    gDrawImgFreed++;
    SDL_ReleaseGPUTexture(sDev, (SDL_GPUTexture *)(uintptr_t)tex);
}

static int tex_slots_left(void) { return MAX_PENDING - sPendingCount; }
static int tex_uploads_pending(void) { return sPendingCount; }

static GsTex white_tex(void) { return (GsTex)(uintptr_t)sWhite; }

/* gsScale just changed: the shared table is emptied after this returns; every attachment and helper sized
   to the old resolution is dropped here and the helpers are made again at the new size. */
static void scale_changed(void) {
    int i;
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    for (i = 0; i < gsTargetCount; i++) {
        target_drop(i);
    }
    while (sSpareCount > 0) { /* (the spares are the old size) */
        sSpareCount--;
        SDL_ReleaseGPUTexture(sDev, sSpareCol[sSpareCount]);
        SDL_ReleaseGPUTexture(sDev, sSpareAux[sSpareCount]);
        SDL_ReleaseGPUTexture(sDev, sSpareDep[sSpareCount]);
    }
    sTargetSpareBytes = 0;
    if (sAuxCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sAuxCopy);
        sAuxCopy = NULL;
    }
    if (sFeedbackCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sFeedbackCopy);
        sFeedbackCopy = NULL;
    }
    if (sDateCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sDateCopy);
        sDateCopy = NULL;
    }
    copies_create();
}

/* The settings window (F1, ui.cpp) and the shared window it lives in are gs_draw.c's: what the user changes
   there reaches this back end through gsScale, gsFxOff and gsGlowPercent. */

/* --- measuring which kind of pass costs what (branch native-fx) -------------------------------------
   Every draw is one of: 1 into another buffer than the picture (the glow chain, the blur by depth, the haze, the
   shadow page), 2 onto the picture reading a buffer drawn before (an effect put back), 4 onto the picture through a
   vertex program (the fighters, the stage, 3D effects), 8 onto the picture from GS vertices (sprites: auras,
   flashes, rays, smoke, particles, the HUD). BT3_FX_SKIP=<bits>: those are left out
   (the picture is wrong: only for the time it takes). BT3_FX_STAT=<n>: every n frames, per kind and per buffer, the
   draws and the pixels of their scissors. */
/* Count VU1 independently of render-target classification: battle geometry can be
   drawn into intermediate buffers as well as the main picture. */
static struct {
    double px[4];
    unsigned draws[4];
    unsigned fbp[64];
    double fpx[64];
    unsigned fdraws[64];
    int nf;
    unsigned frames;
    unsigned vuDraws, vuIndices, vuFrames;
    unsigned frameVuDraws, frameVuIndices;
} sFx;
static int sLastFrameHadVu;
static unsigned sLastFrameVuDraws, sLastFrameVuIndices;
int GsGpu_LastFrameHadVu(void) { return sLastFrameHadVu; }
unsigned GsGpu_LastFrameVuDraws(void) { return sLastFrameVuDraws; }
unsigned GsGpu_LastFrameVuIndices(void) { return sLastFrameVuIndices; }

static int fx_kind(const GsDraw *d) {
    uint32_t fbp = gsTargets[d->target].fbp;
    if (fbp != 0x000 && fbp != 0x070) {
        return 0;
    }
    if (d->tex_is_target) {
        return 1;
    }
    return d->vu ? 2 : 3;
}
static int fx_measure(const GsDraw *d) {
    static int skip = -1, stat = -1;
    int k;
    if (skip < 0) {
        skip = getenv("BT3_FX_SKIP") != NULL ? atoi(getenv("BT3_FX_SKIP")) : 0;
        /* Detailed per-draw FX accounting is opt-in on Android: keep the VU frame counters below,
           but do not multiply and accumulate scissor areas for every draw in normal play. */
        stat = getenv("BT3_FX_STAT") != NULL ? atoi(getenv("BT3_FX_STAT")) : 0;
    }
    /* Per-frame VU1 activity is tracked even if detailed FX statistics are disabled. */
    if (d->vu) {
        sFx.frameVuDraws++;
        sFx.frameVuIndices += ((sPipes[d->pipeline].key >> 13) & 3u) == 2u && d->count >= 3 ?
                              (d->count - 2u) * 3u : d->count;
    }
    if (skip == 0 && stat == 0) {
        return 0;
    }
    k = fx_kind(d);
    if (stat) {
        double px = (double)d->scissor[2] * d->scissor[3];
        int i;
        sFx.px[k] += px;
        sFx.draws[k]++;
        if (k == 0) {
            for (i = 0; i < sFx.nf && sFx.fbp[i] != gsTargets[d->target].fbp; i++) {
            }
            if (i == sFx.nf && sFx.nf < 64) {
                sFx.fbp[sFx.nf++] = gsTargets[d->target].fbp;
            }
            if (i < 64) {
                sFx.fpx[i] += px;
                sFx.fdraws[i]++;
            }
        }
    }
    return (skip >> k) & 1;
}
static void fx_frame(void) {
    static const char *const names[4] = {"other buffers", "effects put back", "3D (vertex programs)", "sprites (GS vertices)"};
    static int interval = -1;
    const char *setting;
    int k;
    if (interval < 0) {
        setting = getenv("BT3_FX_STAT");
        interval = setting != NULL ? atoi(setting) : 0;
    }
    /* Snapshot the just-completed frame before checking the reporting interval. */
    sLastFrameVuDraws = sFx.frameVuDraws;
    sLastFrameVuIndices = sFx.frameVuIndices;
    sLastFrameHadVu = sLastFrameVuDraws != 0;
    if (sLastFrameHadVu) sFx.vuFrames++;
    sFx.vuDraws += sLastFrameVuDraws;
    sFx.vuIndices += sLastFrameVuIndices;
    sFx.frameVuDraws = sFx.frameVuIndices = 0;
    if (interval <= 0 || ++sFx.frames < (unsigned)interval) {
        return;
    }
    fprintf(stderr, "fx: frame %u, per frame over %u (scissor pixels in millions at this scale)\n", gGsFrame, sFx.frames);
    fprintf(stderr, "fx:   VU1 geometry: %u active frames, %.1f draws/frame, %.1f indices/frame\n",
            sFx.vuFrames, sFx.vuDraws / (double)sFx.frames, sFx.vuIndices / (double)sFx.frames);
    for (k = 0; k < 4; k++) {
        fprintf(stderr, "fx:   %-24s %7.1f draws %8.2f Mpx\n", names[k], sFx.draws[k] / (double)sFx.frames, sFx.px[k] / 1e6 / sFx.frames);
    }
    for (k = 0; k < sFx.nf; k++) {
        fprintf(stderr, "fx:     buffer %03x %7.1f draws %8.2f Mpx\n", sFx.fbp[k], sFx.fdraws[k] / (double)sFx.frames, sFx.fpx[k] / 1e6 / sFx.frames);
    }
    memset(&sFx, 0, sizeof(sFx));
}

/* BT3_LAG_LOG: when the graphics chip has finished a frame handed over ("lag G", after the frame's "lag S"): a thread
   of its own waits for each frame's fence in turn. Only with the log. */
static SDL_GPUFence *sLagFences[16];
static unsigned sLagHead, sLagTail;
static pthread_mutex_t sLagLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sLagWake = PTHREAD_COND_INITIALIZER;
static pthread_t sLagThread;
static int sLagStarted, sLagStop;

static void *lag_waiter(void *unused) {
    extern void Port_LagMark(int what);
    (void)unused;
    Port_ThreadName("bt3-lag-wait");
    for (;;) {
        SDL_GPUFence *f;
        pthread_mutex_lock(&sLagLock);
        while (sLagHead == sLagTail && !sLagStop) {
            pthread_cond_wait(&sLagWake, &sLagLock);
        }
        if (sLagHead == sLagTail && sLagStop) {
            pthread_mutex_unlock(&sLagLock);
            break;
        }
        f = sLagFences[sLagTail++ % 16];
        pthread_mutex_unlock(&sLagLock);
        if (f != NULL) {
            gpu_wait_fences_checked(&f, 1, "fence-wait");
            Port_LagMark('G');
            SDL_ReleaseGPUFence(sDev, f);
        }
    }
    return NULL;
}

static void lag_fence(SDL_GPUFence *f) {
    extern void Port_LagMark(int what);
    int wait_here = 0;
    pthread_mutex_lock(&sLagLock);
    if (!sLagStarted && !sLagStop) {
        if (pthread_create(&sLagThread, NULL, lag_waiter, NULL) == 0) {
            sLagStarted = 1;
        } else {
            /* Diagnostics must remain usable even if the optional worker cannot be created. */
            wait_here = 1;
        }
    }
    if (sLagStarted && !sLagStop) {
        if (sLagHead - sLagTail < 16) {
            sLagFences[sLagHead++ % 16] = f;
            pthread_cond_signal(&sLagWake);
        } else {
            SDL_ReleaseGPUFence(sDev, f); /* (the waiter is behind: this one is not timed) */
        }
    } else if (!wait_here) {
        wait_here = 1;
    }
    pthread_mutex_unlock(&sLagLock);

    if (wait_here && f != NULL) {
        gpu_wait_fences_checked(&f, 1, "fence-wait");
        Port_LagMark('G');
        SDL_ReleaseGPUFence(sDev, f);
    }
}

static void lag_waiter_stop(void) {
    pthread_t thread;
    int join = 0;

    pthread_mutex_lock(&sLagLock);
    if (sLagStarted) {
        sLagStop = 1;
        thread = sLagThread;
        join = 1;
        pthread_cond_broadcast(&sLagWake);
    }
    pthread_mutex_unlock(&sLagLock);

    if (join) {
        /* Drain queued fences before the GPU device is destroyed. */
        pthread_join(thread, NULL);
        pthread_mutex_lock(&sLagLock);
        memset(sLagFences, 0, sizeof(sLagFences));
        sLagHead = sLagTail = 0;
        sLagStarted = 0;
        sLagStop = 0;
        pthread_mutex_unlock(&sLagLock);
    }
}

/* --- pipelines ---------------------------------------------------------------------------------- */

/* Where the keys of the pipelines the game has used are remembered between runs. Creating a pipeline takes the
   driver 2 to 10 ms (measured: 46 ms for the ten of the first stage frame), so the known ones are made at start. */
static const char *pipeline_file(void) {
    return getenv("BT3_PIPELINES") != NULL ? getenv("BT3_PIPELINES") : "bt3_pipelines.txt";
}

/* The blend state of a key made by gs_draw.c's blend_key (bits 0..8: enabled, k source, k destination, C). */
static void blend_from_key(uint32_t bkey, SDL_GPUColorTargetBlendState *b) {
    int k[2] = {(int)((bkey >> 1) & 7), (int)((bkey >> 4) & 7)}, C = (int)((bkey >> 7) & 3), i;
    SDL_GPUBlendFactor fc = C == 0 ? SDL_GPU_BLENDFACTOR_SRC_ALPHA : C == 1 ? SDL_GPU_BLENDFACTOR_DST_ALPHA : SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
    SDL_GPUBlendFactor fi = C == 0 ? SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA : C == 1 ? SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA : SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR;
    SDL_GPUBlendFactor f[2];

    SDL_zerop(b);
    if (!(bkey & 1)) {
        return;
    }
    for (i = 0; i < 2; i++) {
        f[i] = k[i] == 0 ? SDL_GPU_BLENDFACTOR_ZERO : k[i] == 1 || k[i] == 5 ? SDL_GPU_BLENDFACTOR_ONE : k[i] == 4 ? fi : fc;
    }
    if (bkey & (1u << 9)) {
        f[0] = SDL_GPU_BLENDFACTOR_ONE; /* (the shader scaled the source by its alpha: gs_draw.c, blend_key) */
    }
    b->enable_blend = true;
    b->src_color_blendfactor = f[0];
    b->dst_color_blendfactor = f[1];
    b->color_blend_op = k[0] == 3 ? SDL_GPU_BLENDOP_REVERSE_SUBTRACT : k[1] == 3 ? SDL_GPU_BLENDOP_SUBTRACT : SDL_GPU_BLENDOP_ADD;
    b->src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE; /* the frame buffer keeps the source alpha */
    b->dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    b->alpha_blend_op = SDL_GPU_BLENDOP_ADD;
}

/* Creates the pipeline of a key (everything a pipeline depends on is in the key):
   bits 0..9 blend, 10..11 depth test, 12 depth write, 13..14 topology, 16..19 colour write mask,
   20..21 vertices: 0 GS vertices, 1 program 0, 2 program 4, 3 program 6, 23 gs.frag without its depth output,
   24 the flat-shadow stencil test, 25 gswb.frag, 26 the alpha byte left alone (aux_plan). */
static int sNoDepthClamp; /* 1: the device was made without depth clamping (Android fallback only) */

static SDL_GPUGraphicsPipeline *sPipeStandIn; /* the first pipeline that was made: used where another was refused */

static SDL_GPUGraphicsPipeline *pipe_ptr(int i) {
    return sPipes[i].p != NULL ? sPipes[i].p : sPipeStandIn;
}

static uint32_t pipe_hash_key(uint32_t key) {
    key ^= key >> 16;
    key *= 0x7feb352du;
    key ^= key >> 15;
    key *= 0x846ca68bu;
    key ^= key >> 16;
    return key;
}

static void pipe_hash_insert(uint32_t key, int index) {
    uint32_t slot = pipe_hash_key(key) & (PIPE_HASH_SIZE - 1u);
    while (sPipeHash[slot] != 0) {
        unsigned old = (unsigned)sPipeHash[slot] - 1u;
        if (old < (unsigned)sPipeCount && sPipes[old].key == key) return;
        slot = (slot + 1u) & (PIPE_HASH_SIZE - 1u);
    }
    sPipeHash[slot] = (uint16_t)(index + 1);
}

/* Optional Vulkan fast path: an ALWAYS depth comparison with no depth write is a no-op.
   Keep it opt-in and exclude stencil pipelines; some tile GPUs may gain little from skipping it. */
static int skip_always_depth_on(void) {
    static int on = -1;
    if (on < 0) {
        extern int Port_Setting(const char *name, int def);
        on = Port_Setting("gpu_skip_always_depth", 0) != 0;
    }
    return on;
}

static int pipeline_create(uint32_t key, int remember) {
    int ztst = (int)((key >> 10) & 3), zwrite = (int)((key >> 12) & 1), topo = (int)((key >> 13) & 3), vu = (int)((key >> 20) & 3);
    int fx = (int)((key >> 22) & 1); /* a full-screen table pass (dclut.frag): no vertices, no depth attachment */
    uint32_t wmask = (key >> 16) & 15;
    SDL_GPUColorTargetDescription cds[2];
    SDL_GPUGraphicsPipelineCreateInfo ci;
    SDL_GPUVertexBufferDescription vb[2];
    SDL_GPUVertexAttribute at[4];
    uint64_t t0;

    if (sPipeCount == PIPE_CACHE_CAPACITY) {
        return 0;
    }
    SDL_zero(ci);
    SDL_zero(vb);
    SDL_zero(at);
    SDL_zero(cds);
    cds[0].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    blend_from_key(key & 0x3FF, &cds[0].blend_state);
    cds[0].blend_state.color_write_mask = (SDL_GPUColorComponentFlags)wmask;
    cds[0].blend_state.enable_color_write_mask = true;
    vb[0].slot = 0;
    vb[0].pitch = sizeof(Vtx);
    vb[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    at[0].location = 0; at[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3; at[0].offset = 0;
    at[1].location = 1; at[1].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM; at[1].offset = 12;
    at[2].location = 2; at[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3; at[2].offset = 16;
    if (vu) { /* the vertex program's own vertices: three float quadwords */
        vb[0].pitch = 48;
        at[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4; at[0].offset = 0;
        at[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4; at[1].offset = 16;
        at[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4; at[2].offset = 32;
        if (sVuStorageOn) {
            vb[1].slot = 1;
            vb[1].pitch = sizeof(uint32_t);
            vb[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
            at[3].location = 3;
            at[3].buffer_slot = 1;
            at[3].format = SDL_GPU_VERTEXELEMENTFORMAT_UINT;
            at[3].offset = 0;
        }
    }
    ci.vertex_shader = vu == 3 ? (sVuStorageOn ? sVu6SsboVs : sVu6Vs) :
                       vu == 2 ? (sVuStorageOn ? sVu4SsboVs : sVu4Vs) :
                       vu ? (sVuStorageOn ? sVu0SsboVs : sVu0Vs) : sVs;
    ci.fragment_shader = (key >> 25) & 1 ? sFsWb : (key >> 23) & 1 ? sFsNz : sUseFsAny && sFsAny ? sFsAny : sFs;
    ci.vertex_input_state.vertex_buffer_descriptions = vb;
    ci.vertex_input_state.num_vertex_buffers = vu && sVuStorageOn ? 2 : 1;
    ci.vertex_input_state.vertex_attributes = at;
    ci.vertex_input_state.num_vertex_attributes = vu && sVuStorageOn ? 4 : 3;
    ci.primitive_type = topo == 0 ? SDL_GPU_PRIMITIVETYPE_TRIANGLELIST : topo == 1 ? SDL_GPU_PRIMITIVETYPE_LINELIST :
                        topo == 2 ? SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP : SDL_GPU_PRIMITIVETYPE_POINTLIST;
    ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    ci.rasterizer_state.enable_depth_clip = sNoDepthClamp; /* false: clamp (as always); true only without the GPU feature */
    ci.depth_stencil_state.enable_depth_test = !(skip_always_depth_on() && ztst == 1 && !zwrite && !(key & (1u << 24)));
    ci.depth_stencil_state.enable_depth_write = zwrite;
    ci.depth_stencil_state.compare_op = ztst == 0 ? SDL_GPU_COMPAREOP_NEVER : ztst == 1 ? SDL_GPU_COMPAREOP_ALWAYS :
                                        ztst == 2 ? SDL_GPU_COMPAREOP_GREATER_OR_EQUAL : SDL_GPU_COMPAREOP_GREATER;
    if (key & (1u << 24)) {
        SDL_GPUStencilOpState op;
        SDL_zero(op);
        op.fail_op = SDL_GPU_STENCILOP_KEEP;
        op.depth_fail_op = SDL_GPU_STENCILOP_KEEP;
        op.pass_op = SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP;
        op.compare_op = SDL_GPU_COMPAREOP_EQUAL;
        ci.depth_stencil_state.front_stencil_state = op;
        ci.depth_stencil_state.back_stencil_state = op;
        ci.depth_stencil_state.compare_mask = 0xff;
        ci.depth_stencil_state.write_mask = 0xff;
        ci.depth_stencil_state.enable_stencil_test = true;
    }
    /* the exact alpha byte: never blended, written whenever the frame's alpha is writable */
    cds[1].format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    cds[1].blend_state.color_write_mask = (wmask & SDL_GPU_COLORCOMPONENT_A) && !(key & (1u << 26)) ? SDL_GPU_COLORCOMPONENT_R : 0;
    cds[1].blend_state.enable_color_write_mask = true;
    ci.target_info.color_target_descriptions = cds;
    ci.target_info.num_color_targets = 2;
    ci.target_info.depth_stencil_format = sDepthFormat;
    ci.target_info.has_depth_stencil_target = true;
    if (fx) {
        ci.vertex_shader = sFxVs;
        ci.fragment_shader = sDclutFs;
        ci.vertex_input_state.num_vertex_buffers = 0;
        ci.vertex_input_state.num_vertex_attributes = 0;
        ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        ci.depth_stencil_state.enable_depth_test = false;
        ci.depth_stencil_state.enable_depth_write = false;
        ci.target_info.has_depth_stencil_target = false;
    }
    sPipes[sPipeCount].key = key;
    t0 = gpu_now();
    sPipes[sPipeCount].p = SDL_CreateGPUGraphicsPipeline(sDev, &ci);
    if (sPipes[sPipeCount].p == NULL && ci.fragment_shader == sFs && sFsAny != NULL) {
        /* Some drivers (Adreno 710, VK_ERROR_UNKNOWN) will not build gs.frag's depth_less output: the same shader with
           depth_any writes the same depth. Kept for every pipeline from here on if it works. */
        fprintf(stderr, "bt3: pipeline %08x refused (%s); trying gs.frag with depth_any\n", key, SDL_GetError());
        ci.fragment_shader = sFsAny;
        sPipes[sPipeCount].p = SDL_CreateGPUGraphicsPipeline(sDev, &ci);
        if (sPipes[sPipeCount].p != NULL) {
            sUseFsAny = 1;
            fprintf(stderr, "bt3: gs.frag with depth_any works on this driver: used from now on\n");
        } else if (sFsNz != NULL) {
            /* Last resort, so that something is drawn: without the depth output (a rare white dot on shiny
               characters was the cost of that, 0.1.31..0.1.34, against a game that does not start). */
            ci.fragment_shader = sFsNz;
            sPipes[sPipeCount].p = SDL_CreateGPUGraphicsPipeline(sDev, &ci);
            if (sPipes[sPipeCount].p != NULL) {
                fprintf(stderr, "bt3: this driver refuses gs.frag's depth output: its draws use the variant without it\n");
            }
            ci.fragment_shader = sFs;
        } else {
            ci.fragment_shader = sFs;
        }
    }
    gGpuPipeNs += gpu_now() - t0;
    {
        extern uint64_t gDrawPipeNs;
        gDrawPipeNs += gpu_now() - t0;
    }
    if (sPipes[sPipeCount].p == NULL) {
        /* The driver refused it. The key keeps its entry (so it is not tried again every draw) and draws with it
           use pipe_ptr()'s stand-in; before, the result was entry 0, which was NULL when it was the first to fail,
           and binding it closed the game inside the driver (Adreno 710, found from a user's log). */
        fprintf(stderr, "bt3: pipeline %08x: %s (vertex %s, fragment %s)\n", key, SDL_GetError(),
                ci.vertex_shader == sVs ? "gs.vert" : ci.vertex_shader == sVu0Vs ? "vu0" : ci.vertex_shader == sVu4Vs ? "vu4" :
                ci.vertex_shader == sVu6Vs ? "vu6" : "fx",
                ci.fragment_shader == sFs ? "gs.frag" : ci.fragment_shader == sFsNz ? "gs.frag no-depth" :
                ci.fragment_shader == sFsWb ? "gswb.frag" : "dclut");
        {
            int index = sPipeCount++;
            pipe_hash_insert(key, index);
            return index;
        }
    }
    if (sPipeStandIn == NULL) {
        sPipeStandIn = sPipes[sPipeCount].p;
    }
    if (remember) { /* first seen in this run: queued for one batched append at frame end */
        if (sPipeKeysPendingCount < PIPE_CACHE_CAPACITY) {
            sPipeKeysPending[sPipeKeysPendingCount++] = key;
        }
        gGpuNewPipes++;
    }
    {
        int index = sPipeCount++;
        pipe_hash_insert(key, index);
        return index;
    }
}

/* Preload only the recent rolling window, preserving room for new runtime states. */
static void pipelines_preload(void) {
    uint32_t keys[PIPE_PRELOAD_LIMIT];
    FILE *f = fopen(pipeline_file(), "r");
    unsigned key;
    int i, n = 0, count = 0, records = 0;
    uint64_t t0 = gpu_now();

    if (f == NULL) return;
    while (fscanf(f, "%x", &key) == 1) {
        records++;
        if ((key & ~0x7FF7FFFu) == 0) {
            if (!sShadowStencil) key &= ~(1u << 24);
            pipeline_key_remember(keys, &count, PIPE_PRELOAD_LIMIT, key);
        }
    }
    fclose(f);
    /* Compact oversized/duplicated legacy files once; a failed rewrite is harmless. */
    if (records != count) pipelines_write_keys(keys, count);
    for (i = 0; i < count; i++) {
        if (sPipeCount == PIPE_PRELOAD_LIMIT) break;
        pipeline_create(keys[i], 0);
        n++;
    }
    fprintf(stderr, "bt3: %d recent pipelines of earlier runs created in %.0f ms (%s)\n",
            n, (double)(gpu_now() - t0) / 1e6, pipeline_file());
}

/* The pipeline of a key gs_draw.c derived from GS state: cached here, created on first sight. */
static int pipe_get(uint32_t key) {
    uint32_t slot;
    if (!sShadowStencil) { key &= ~(1u << 24); }
    slot = pipe_hash_key(key) & (PIPE_HASH_SIZE - 1u);
    while (sPipeHash[slot] != 0) {
        unsigned i = (unsigned)sPipeHash[slot] - 1u;
        gPipeLinearChecks++;
        if (i < (unsigned)sPipeCount && sPipes[i].key == key) {
            gPipeBackendHits++;
            return (int)i;
        }
        slot = (slot + 1u) & (PIPE_HASH_SIZE - 1u);
    }
    gPipeBackendMisses++;
    return pipeline_create(key, 1);
}

/* How a finished picture reaches the display. on = 0: without waiting for it (MAILBOX: no tearing, no wait; else
   IMMEDIATE); on = 1: at its refresh (VSYNC, the settings window's "V-sync"). */
static int sVsyncPending = -1; /* asked for from the settings window: -1 nothing, else 0 / 1 */

static void vsync_apply(int on);

/* From the settings window, which is drawn inside a frame: the swapchain's picture of that frame is already taken,
   and changing how it presents then made the driver crash in the window's own drawing (found by the user: ticking
   "V-sync" closed the game). Kept until the next frame starts (frame_end, before anything of it is acquired). */
void GsGpu_Vsync(int on) {
    sVsyncPending = on != 0;
}

static void vsync_apply(int on) {
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (sDev == NULL || sWindow == NULL) {
        return;
    }
    present_flush();
    gpu_wait_idle_checked("gpu-idle"); /* (nothing of an earlier frame still on its way to the old swapchain) */
    if (!on && SDL_WindowSupportsGPUPresentMode(sDev, sWindow, SDL_GPU_PRESENTMODE_MAILBOX)) {
        mode = SDL_GPU_PRESENTMODE_MAILBOX;
    } else if (!on && SDL_WindowSupportsGPUPresentMode(sDev, sWindow, SDL_GPU_PRESENTMODE_IMMEDIATE)) {
        mode = SDL_GPU_PRESENTMODE_IMMEDIATE;
    }
    SDL_SetGPUSwapchainParameters(sDev, sWindow, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
    fprintf(stderr, "bt3: present mode %s\n", mode == SDL_GPU_PRESENTMODE_MAILBOX ? "mailbox" : mode == SDL_GPU_PRESENTMODE_IMMEDIATE ? "immediate" : "vsync");
}

/* --- init --------------------------------------------------------------------------------------- */

static int vk_init(void) {
    SDL_GPUBufferCreateInfo bi;
    static uint32_t white = 0xFFFFFFFFu;
    const char *gpuName = NULL, *gpuDriverName = NULL, *gpuDriverVersion = NULL, *gpuDriverInfo = NULL;
    int i;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "bt3: SDL_Init: %s\n", SDL_GetError());
        return 0;
    }
    {
        int n = SDL_GetNumGPUDrivers();
        fprintf(stderr, "bt3: SDL GPU drivers available: %d\n", n);
        for (i = 0; i < n; ++i) {
            fprintf(stderr, "bt3: SDL GPU driver %d: %s\n", i, SDL_GetGPUDriver(i));
        }
    }
    /* "bt3-vk:" every 60 frames: the GPU's own time (timestamps) and the parts of handing a frame to the driver
       (port/android/patches). Setting gpu_frame_log=0 turns it off. */
    if (Port_Setting("gpu_frame_log", 1) != 0) {
        SDL_SetHint("BT3_VULKAN_FRAME_LOG", "1");
    }
    sDev = SDL_CreateGPUDevice(SHADER_FORMAT, getenv("BT3_GPU_DEBUG") != NULL, NULL);
    if (sDev == NULL) {
        /* Only when the normal device cannot be made (a GPU without one of the optional features SDL asks for):
           make it again without the features the shaders do not use. Everything else about drawing is left as it
           was; in particular depth clamping stays ON whenever the GPU has it (sNoDepthClamp stays 0), because the
           menus' and the text's 2D pieces carry depth values the fixed depth clip would cut away. */
        SDL_PropertiesID props = SDL_CreateProperties();
        fprintf(stderr, "bt3: Vulkan device creation failed (%s); trying without optional features\n", SDL_GetError());
        if (props != 0) {
            SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, getenv("BT3_GPU_DEBUG") != NULL);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN, false);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, false);
            sDev = SDL_CreateGPUDeviceWithProperties(props);
            if (sDev == NULL) { /* last resort: no depth clamping either; depth is then clipped instead */
                SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, false);
                sDev = SDL_CreateGPUDeviceWithProperties(props);
                sNoDepthClamp = sDev != NULL;
            }
            SDL_DestroyProperties(props);
        }
    }
    if (sDev == NULL) {
        /* Keep this separate from window claiming: passing a NULL device to
           SDL_ClaimWindowForGPUDevice only reports the secondary "Invalid GPU device". */
        fprintf(stderr, "bt3: Vulkan device creation failed: %s\n", SDL_GetError());
        return 0;
    }
    fprintf(stderr, "bt3: Vulkan GPU device created successfully (driver: %s)\n", SDL_GetGPUDeviceDriver(sDev));
    {
        const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        const int hasRgba8 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            SDL_GPU_TEXTURETYPE_2D, usage);
        const int hasR8 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_R8_UNORM,
            SDL_GPU_TEXTURETYPE_2D, usage);
        if (!hasRgba8 || !hasR8) {
            fprintf(stderr, "bt3: Vulkan: required render-target formats unavailable (RGBA8: %d, R8: %d)\n",
                    hasRgba8, hasR8);
            return 0;
        }
    }
    {
        const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        /* Adreno (tile-based, little bandwidth: a 5 to 8 byte D32+S8 plane pair is stored and loaded with every pass
           split) gets the 24-bit depth + 8-bit stencil format by default: the PS2's depth is 24 bits (gsZMax) so
           nothing is lost, and the depth traffic should drop (expected, not yet measured on a device). BT3_VK_D24S8=0 forces the 32-bit format back,
           BT3_VK_D24S8=1 forces D24S8 on any GPU. Chosen from a log of an Adreno 610 at 15 to 22 FPS in a fight. */
        int d24Default = 0;
#if SDL_VERSION_ATLEAST(3, 4, 0)
        {
            SDL_PropertiesID dp = SDL_GetGPUDeviceProperties(sDev);
            if (dp != 0) {
                d24Default = strstr(gpu_family_name(SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_NAME_STRING, NULL),
                                                    SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, NULL),
                                                    SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, NULL)),
                                    "Adreno") != NULL;
            }
        }
#endif
        const int wantD24 = getenv("BT3_VK_D24S8") != NULL ? atoi(getenv("BT3_VK_D24S8")) != 0 : d24Default;
        fprintf(stderr, "bt3: depth format: D24S8 %s (Adreno default %d, BT3_VK_D24S8 %s); D24S8 supported %d\n",
                wantD24 ? "wanted" : "not wanted", d24Default, getenv("BT3_VK_D24S8") != NULL ? getenv("BT3_VK_D24S8") : "unset",
                SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D, usage) ? 1 : 0);
        const int hasD32S8 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT,
            SDL_GPU_TEXTURETYPE_2D, usage);
        const int hasD32 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
            SDL_GPU_TEXTURETYPE_2D, usage);
        const int hasD24S8 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT,
            SDL_GPU_TEXTURETYPE_2D, usage);

        /* Prefer the original 32-bit depth precision. D24S8 is a supported fallback,
           not an assumption: every candidate must support both attachment and sampling use. */
        sShadowStencil = 0;
        if (wantD24 && hasD24S8) {
            sDepthFormat = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
            sShadowStencil = 1;
            fprintf(stderr, "bt3: Vulkan: using D24S8 targets (24-bit depth; the default on Adreno, BT3_VK_D24S8)\n");
        } else if (hasD32S8) {
            sDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
            sShadowStencil = 1;
        } else if (hasD32) {
            sDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        } else if (hasD24S8) {
            sDepthFormat = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
            sShadowStencil = 1;
            fprintf(stderr, "bt3: Vulkan: using D24S8 fallback (24-bit depth)\n");
        } else {
            fprintf(stderr, "bt3: Vulkan: no supported sampled depth attachment format\n");
            return 0;
        }
        if (wantD24 && !hasD24S8) {
            fprintf(stderr, "bt3: Vulkan: D24S8 unavailable; keeping the best supported depth format\n");
        }
    }
    if (!sShadowStencil) {
        fprintf(stderr, "bt3: shadow stencil unavailable; flat shadows may show overlapping model parts\n");
    }
    sWindow = GsDraw_WindowCreate(0); /* the shared window: shape, display and full screen decided there */
    if (sWindow == NULL) {
        fprintf(stderr, "bt3: Vulkan window creation failed: %s\n", SDL_GetError());
        return 0;
    }
    if (!SDL_ClaimWindowForGPUDevice(sDev, sWindow)) {
        fprintf(stderr, "bt3: Vulkan could not claim window: %s\n", SDL_GetError());
        return 0;
    }
    sWindowClaimed = 1;
    fprintf(stderr, "bt3: Vulkan window claimed successfully\n");
    /* The game paces itself at 30 frames per second; waiting for the display's own refresh on top of that
       (VSYNC) costs up to a refresh period per frame. Prefer MAILBOX (no tearing, no wait), then IMMEDIATE. */
    vsync_apply(Port_Setting("vsync", 0)); /* (the setting "V-sync" asks for the wait all the same) */
    sVs = shader(SHADER_CODE(kGsVert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    sFs = shader(SHADER_CODE(kGsFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    sFsNz = shader(SHADER_CODE(kGsnzFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    sFsWb = shader(SHADER_CODE(kGswbFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    sFsAny = shader(SHADER_CODE(kGsanyFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    if (sVs == NULL || sFs == NULL || sFsNz == NULL || sFsWb == NULL) {
        fprintf(stderr, "bt3: shaders: %s\n", SDL_GetError());
        return 0;
    }
    SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bi.size = GS_GEOM_VERT_MIN * sizeof(Vtx);
    sVbuf = SDL_CreateGPUBuffer(sDev, &bi);
    sVbufCapacity = sVbuf != NULL ? bi.size : 0;
    for (i = 0; i < 16; i++) {
        SDL_GPUSamplerCreateInfo si;
        SDL_zero(si);
        si.min_filter = si.mag_filter = (i & 1) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        /* The game's own textures have one level. A texture pack's have smaller copies as well, used (bit 3)
           where the texture is on 3D geometry. Not for 2D art: a smaller copy averages neighbouring texels, and
           on a sheet of HUD pieces those are another piece (a strip of the next colour layer showed in a health
           bar once widescreen drew the HUD narrower and the smaller copies came into use). */
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
        si.max_lod = (i & 8) ? 16.0f : 0.0f;
        si.address_mode_u = (i & 2) ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        si.address_mode_v = (i & 4) ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        sSamplers[i] = SDL_CreateGPUSampler(sDev, &si);
    }
    sVu0Vs = shader(SHADER_CODE(kVu0Vert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    sVu4Vs = shader(SHADER_CODE(kVu4Vert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    sVu6Vs = shader(SHADER_CODE(kVu6Vert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    sVu0SsboVs = shader_storage(SHADER_CODE(kVu0_ssboVert), SDL_GPU_SHADERSTAGE_VERTEX, 1);
    sVu4SsboVs = shader_storage(SHADER_CODE(kVu4_ssboVert), SDL_GPU_SHADERSTAGE_VERTEX, 1);
    sVu6SsboVs = shader_storage(SHADER_CODE(kVu6_ssboVert), SDL_GPU_SHADERSTAGE_VERTEX, 1);
    bi.size = GS_GEOM_VU_VERT_MIN * 48u;
    sVuVbuf = SDL_CreateGPUBuffer(sDev, &bi);
    sVuVbufCapacity = sVuVbuf != NULL ? bi.size : 0;
    bi.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    bi.size = GS_GEOM_VU_IDX_MIN * sizeof(uint32_t);
    sVuIbuf = SDL_CreateGPUBuffer(sDev, &bi);
    sVuIbufCapacity = sVuIbuf != NULL ? bi.size : 0;
    bi.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    bi.size = GS_GEOM_UNIFORM_MIN * sizeof(Vu0Uniform);
    for (i = 0; i < 3; i++) { sVuUniformBuf[i] = SDL_CreateGPUBuffer(sDev, &bi); }
    for (i = 0; i < 3; i++) sVuUniformCapacity[i] = sVuUniformBuf[i] != NULL ? bi.size : 0;
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bi.size = MAX_VU_UNIFORMS * sizeof(uint32_t);
    sVuIndexVbuf = SDL_CreateGPUBuffer(sDev, &bi);
    sVuIndexUploaded = 0;
    sVuStorageOn = sizeof(Vu0Uniform) == 400 && sVu0SsboVs != NULL && sVu4SsboVs != NULL &&
                   sVu6SsboVs != NULL && sVuUniformBuf[0] != NULL && sVuUniformBuf[1] != NULL &&
                   sVuUniformBuf[2] != NULL && sVuIndexVbuf != NULL;
    if (sVuStorageOn) {
        for (i = 0; i < MAX_VU_UNIFORMS; i++) { sVuUniformIndices[i] = (uint32_t)i; }
        fprintf(stderr, "bt3: VU uniforms use an SSBO and persistent instance-rate index (400-byte std430 records)\n");
    } else {
        fprintf(stderr, "bt3: VU SSBO unavailable; keeping the original UBO path (%s)\n", SDL_GetError());
    }
    /* Keep the proven 32-bit path by default; opt in to 16-bit when this frame fits. */
    sForce32BitVuIndices = Port_Setting("gpu_vu_index16", 0) == 0;
    fprintf(stderr, "bt3: Vulkan-only optimizations on: render area, clear area, depth discard, pass merge, 32-bit VU indices (present thread: Mali only)\n");
    fprintf(stderr, "bt3: VU index format: %s%s\n",
            sForce32BitVuIndices ? "32-bit" : "16-bit when possible",
            sForce32BitVuIndices ? " (experimental CPU-conversion bypass)" : "");
    {
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = ci.height = 1;
        ci.layer_count_or_depth = 1;
        ci.num_levels = 1;
        sWhite = SDL_CreateGPUTexture(sDev, &ci);
        sPending[sPendingCount].tex = sWhite;
        sPending[sPendingCount].bytes = sPending[sPendingCount].level = 0;
        sPending[sPendingCount].w = sPending[sPendingCount].h = 1;
        sPending[sPendingCount].px = malloc(4);
        sPending[sPendingCount].owns = 1;
        if (sPending[sPendingCount].px == NULL) {
            fprintf(stderr, "bt3: white texture upload allocation failed\\n");
            return 0;
        }
        memcpy(sPending[sPendingCount].px, &white, 4);
        sPendingCount++;
    }
    {   /* native outline: destination minus source on the colour channels */
        SDL_GPUShader *vs = sFxVs = shader(SHADER_CODE(kFxVert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
        SDL_GPUShader *fs = shader(SHADER_CODE(kOutlineFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
        SDL_GPUColorTargetDescription cd;
        SDL_GPUGraphicsPipelineCreateInfo ci;
        SDL_zero(cd);
        SDL_zero(ci);
        cd.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        cd.blend_state.enable_blend = true;
        cd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        cd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        cd.blend_state.color_blend_op = SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
        cd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        cd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        cd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        cd.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
        cd.blend_state.enable_color_write_mask = true;
        ci.vertex_shader = vs;
        ci.fragment_shader = fs;
        ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        ci.target_info.color_target_descriptions = &cd;
        ci.target_info.num_color_targets = 1;
        sOutlinePipe = vs && fs ? SDL_CreateGPUGraphicsPipeline(sDev, &ci) : NULL;
        if (fs != NULL) {
            SDL_ReleaseGPUShader(sDev, fs);
            fs = NULL;
        }
        if (sOutlinePipe == NULL) {
            fprintf(stderr, "bt3: outline pipeline: %s\n", SDL_GetError());
            return 0;
        }
        /* native alpha key: the tint blended by its own alpha, colour channels only */
        fs = shader(SHADER_CODE(kAlphakeyFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
        cd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        cd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        cd.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        ci.fragment_shader = fs;
        sKeyPipe = fs ? SDL_CreateGPUGraphicsPipeline(sDev, &ci) : NULL;
        if (fs != NULL) {
            SDL_ReleaseGPUShader(sDev, fs);
            fs = NULL;
        }
        if (sKeyPipe == NULL) {
            fprintf(stderr, "bt3: alpha key pipeline: %s\n", SDL_GetError());
            return 0;
        }
        /* the look pass: the picture's colours replaced, alpha (the objects' numbers) kept. Without it the picture
           stays as the game draws it. */
        fs = shader(SHADER_CODE(kGradeFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
        cd.blend_state.enable_blend = false;
        ci.fragment_shader = fs;
        sGradePipe = fs ? SDL_CreateGPUGraphicsPipeline(sDev, &ci) : NULL;
        if (fs) { SDL_ReleaseGPUShader(sDev, fs); }
        if (sGradePipe == NULL) {
            fprintf(stderr, "bt3: look pipeline: %s (the colours stay as they are)\n", SDL_GetError());
        }
        if (SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET)) {
            /* the scene's average, followed slowly: new * k + old * (1 - k), k the blend constant */
            SDL_GPUColorTargetDescription ad = cd;
            SDL_GPUGraphicsPipelineCreateInfo ai = ci;
            SDL_GPUSamplerCreateInfo si;
            SDL_GPUTextureCreateInfo tci;
            ad.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
            ad.blend_state.enable_blend = true;
            ad.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
            ad.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR;
            ad.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            ad.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            ad.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            ad.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            ad.blend_state.enable_color_write_mask = false;
            ai.target_info.color_target_descriptions = &ad;
            fs = shader(SHADER_CODE(kAvgFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
            ai.fragment_shader = fs;
            sAvgPipe = fs ? SDL_CreateGPUGraphicsPipeline(sDev, &ai) : NULL;
            if (fs) { SDL_ReleaseGPUShader(sDev, fs); }
            SDL_zero(si);
            si.min_filter = SDL_GPU_FILTER_LINEAR;
            si.mag_filter = SDL_GPU_FILTER_LINEAR;
            si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
            si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.max_lod = 1000.0f;
            sGradeSampler = SDL_CreateGPUSampler(sDev, &si);
            SDL_zero(tci);
            tci.type = SDL_GPU_TEXTURETYPE_2D;
            tci.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
            tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            tci.width = tci.height = 1;
            tci.layer_count_or_depth = 1;
            tci.num_levels = 1;
            sBalance = SDL_CreateGPUTexture(sDev, &tci);
            if (sAvgPipe == NULL || sGradeSampler == NULL || sBalance == NULL) {
                fprintf(stderr, "bt3: look balance: %s (the colours stay as they are)\n", SDL_GetError());
                if (sGradePipe) { SDL_ReleaseGPUGraphicsPipeline(sDev, sGradePipe); sGradePipe = NULL; }
            }
        } else {
            fprintf(stderr, "bt3: look balance: RGBA16F render target unavailable (the colours stay as they are)\n");
        }
        cd.blend_state.enable_blend = true;
    }
    sDclutFs = shader(SHADER_CODE(kDclutFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
    copies_create();
#if SDL_VERSION_ATLEAST(3, 4, 0)
    {   /* the graphics card's name, for F1 > Video */
        SDL_PropertiesID props = SDL_GetGPUDeviceProperties(sDev);
        if (props != 0) {
            gpuName = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_NAME_STRING, NULL);
            gpuDriverName = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, NULL);
            gpuDriverVersion = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, NULL);
            gpuDriverInfo = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, NULL);
        }
    }
#endif
    if (!Ui_Init(sWindow, sDev, NULL, gpuName)) {
        fprintf(stderr, "bt3: the settings window could not be set up\n");
    }
    {
        const char *name = gpuName != NULL ? gpuName : "(not reported)";
        const char *driverName = gpuDriverName != NULL ? gpuDriverName : "(not reported)";
        const char *driverVersion = gpuDriverVersion != NULL ? gpuDriverVersion : "(not reported)";
        const char *driverInfo = gpuDriverInfo != NULL ? gpuDriverInfo : "(not reported)";
        sPresentAllowed = strstr(gpu_family_name(gpuName, gpuDriverName, gpuDriverInfo), "Mali") != NULL;
        fprintf(stderr,
                "bt3: GPU adapter: API=Vulkan; family=%s; device=%s; driver_name=%s; driver_version=%s; driver_info=%s; vendorID/deviceID=not exposed by SDL GPU properties\n",
                gpu_family_name(gpuName, gpuDriverName, gpuDriverInfo), name, driverName, driverVersion, driverInfo);
    }
    fprintf(stderr, "bt3: %d logical processors, %d MB of memory\n", SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM());
    pipelines_preload();
    return 1;
}

/* --- the frame ---------------------------------------------------------------------------------- */

/* The frame's clear, as the game draws it: an untextured, unblended black rectangle over the whole of its scissor,
   written whatever the depth test, at one depth (the first draw of a fight's picture: two triangles at the depth
   just above the farthest). Drawn, it is a pass of colour, alpha byte and depth over the whole picture through the
   shader that writes its own depth (8% of a fight frame on an integrated chip at 2x); the same values cleared by the
   render pass cost next to nothing. `depth`: what gs.frag would have written (its rounding to the depth buffer's
   whole numbers, worked out the same way). The whole texture is cleared, not only the scissor: nothing of a
   picture lies outside it (every draw on it is held inside), and outside it only the depth differs, which nothing
   reads. BT3_FAST_CLEAR=0: drawn as before. */
static int clear_draw(const GsDraw *d, float *depth) {
    static int on = -1;
    uint32_t key, j;
    const Vtx *v;
    float x0, y0, x1, y1, z;

    if (on < 0) { on = getenv("BT3_FAST_CLEAR") != NULL ? atoi(getenv("BT3_FAST_CLEAR")) : 1; }
    if (!on || d->native || d->vu || d->wall || d->mode[0] != 0 || d->mode[3] != 0 || d->misc[1] != 0.0f || d->misc[2] != 0.0f ||
        d->count != 6 || d->scissor[0] != 0 || d->scissor[1] != 0) {
        return 0;
    }
    key = sPipes[d->pipeline].key;
    /* no blending, depth test "always" (1), depth written, all four channels, GS vertices, no stencil */
    if ((key & 0x3FFu) != 0 || ((key >> 10) & 3) != 1 || !((key >> 12) & 1) || ((key >> 16) & 0xF) != 0xF || ((key >> 20) & 3) != 0 ||
        (key & (1u << 24)) != 0) {
        return 0;
    }
    v = &gsVerts[d->first];
    z = v[0].z;
    x0 = y0 = 1e9f;
    x1 = y1 = -1e9f;
    for (j = 0; j < 6; j++) {
        if (v[j].r != 0 || v[j].g != 0 || v[j].b != 0 || v[j].a != 0 || v[j].z != z) {
            return 0;
        }
        if (v[j].x < x0) { x0 = v[j].x; }
        if (v[j].x > x1) { x1 = v[j].x; }
        if (v[j].y < y0) { y0 = v[j].y; }
        if (v[j].y > y1) { y1 = v[j].y; }
    }
    /* the two triangles of the rectangle (0,0)..(x1,y1), and that rectangle is the scissor and the whole screen at
       least (a view of the split screen clears its half: a clear of the texture would take the other half too) */
    if (x0 != 0.0f || y0 != 0.0f || x1 < 512.0f || y1 < 448.0f ||
        x1 * (float)SCALE != (float)d->scissor[2] || y1 * (float)SCALE != (float)d->scissor[3] ||
        !(v[0].x != v[1].x || v[0].y != v[1].y) || (v[0].x == v[1].x && v[1].x == v[2].x) || (v[3].x == v[4].x && v[4].x == v[5].x)) {
        return 0;
    }
    {   /* the area of the two triangles together is the rectangle's: they do not overlap and leave nothing out */
        float a = 0.0f;
        int t;
        for (t = 0; t < 2; t++) {
            const Vtx *p = &v[t * 3];
            a += fabsf((p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y)) * 0.5f;
        }
        if (a != x1 * y1) {
            return 0;
        }
    }
    if (gsZMax > 0.0f && gsZMax < 2.0e7f) { /* (gs.frag, its end) */
        float zn = floorf(z * gsZMax), zq = zn / gsZMax;
        *depth = zq > z ? (zn - 1.0f) / gsZMax : zq;
    } else {
        *depth = z;
    }
    return 1;
}

/* The part of the alpha bytes that copy `k` (a native 4) has to hold: what the passes reading the copy (the table
   passes, the outline and the see-through tint) read before the next copy is taken. Each of them draws inside its
   scissor and reads its own place, the outline also up to 8 texels across and one PS2 pixel up and down: the
   scissors together, with that much more on every side. The whole buffer was copied, 2048 x 2048 at 2x, for a
   picture of 1024 x 896. 0 = no pass reads it: then the whole buffer, as before (BT3_AUX_COPY_WHOLE=1: always). */
static int aux_region(uint32_t k, int *rx, int *ry, int *rw, int *rh) {
    static int whole = -1;
    int W = (int)(GS_W * SCALE), H = (int)(GS_H * SCALE), m = 8 + (int)ceilf(2.0f * SCALE), x0 = W, y0 = H, x1 = 0, y1 = 0, any = 0;
    uint32_t i;

    if (whole < 0) { whole = getenv("BT3_AUX_COPY_WHOLE") != NULL; }
    for (i = k + 1; !whole && i < gsDrawCount && gsDraws[i].native != 4; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->native == 3 || d->native == 1 || d->native == 2) {
            if (d->scissor[0] < x0) { x0 = d->scissor[0]; }
            if (d->scissor[1] < y0) { y0 = d->scissor[1]; }
            if (d->scissor[0] + d->scissor[2] > x1) { x1 = d->scissor[0] + d->scissor[2]; }
            if (d->scissor[1] + d->scissor[3] > y1) { y1 = d->scissor[1] + d->scissor[3]; }
            any = 1;
        }
    }
    if (whole || !any) {
        return 0;
    }
    x0 = x0 - m < 0 ? 0 : x0 - m;
    y0 = y0 - m < 0 ? 0 : y0 - m;
    x1 = x1 + m > W ? W : x1 + m;
    y1 = y1 + m > H ? H : y1 + m;
    if (x1 <= x0 || y1 <= y0) {
        return 0;
    }
    *rx = x0, *ry = y0, *rw = x1 - x0, *rh = y1 - y0;
    return 1;
}

/* Where each draw's alpha bytes are read again (aux_plan). A draw writes them as the GS does, into their own
   buffer next to the colour (sTgAux); they are read only by the copies a native 4 (for the outline and the
   see-through tint) and a native 5 (the destination alpha test) take, each of a known part of the buffer
   (aux_region, GsDraw_DateRegion). Past the last copy that covers a place, what a draw writes there is never
   read: the next frame of that buffer begins with its clear. An ultimate's flash, its rays and the aura's
   glow are drawn there, after the last copy of the whole screen (only the HUD's bars are tested later): some
   fifty additive layers over the whole picture in the heaviest frames, each pixel of them read and written
   again, the byte with it. So those draws, or the parts of them outside the places still read, are drawn with
   a pipeline that leaves the byte alone (key bit 26). The picture is the same. sAuxNeed: the rectangle (at
   SCALE) of each draw where its byte is read later, empty when nowhere. BT3_AUX_ALL=1: every draw writes it. */
static int16_t sAuxNeed[MAX_DRAWS][4];
static uint8_t sAuxBegan[MAX_TARGETS]; /* the previous frame of the buffer began with the clear */
/* Android: off unless the setting "gpu_aux_plan" asks for it. Phone GPUs are tile-based: the byte is written in the
   tile's own memory, so leaving it out saves next to no bandwidth, while the plan costs extra pipeline changes and
   draws up to five calls for one (the split), most of them during big effects. Without it every draw writes the byte,
   as the GS does (what BT3_AUX_ALL=1 does elsewhere). */
static int aux_plan_on(void) {
    static int on = -1;
    if (on < 0) {
        extern int Port_Setting(const char *name, int def);
        on = getenv("BT3_AUX_ALL") == NULL && Port_Setting("gpu_aux_plan", 0) != 0;
    }
    return on;
}
static void aux_plan(void) {
    int W = GS_W * SCALE, H = GS_H * SCALE, u[MAX_TARGETS][4], first[MAX_TARGETS], t;
    float z;
    uint32_t i;

    for (t = 0; t < MAX_TARGETS; t++) { first[t] = -1, u[t][0] = 0, u[t][1] = 0, u[t][2] = W, u[t][3] = H; }
    for (i = 0; i < gsDrawCount; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->native == 0 && first[d->target] < 0) { first[d->target] = (int)i; }
    }
    /* A buffer that does not begin with the clear, or did not the frame before: its bytes may be read in a frame
       to come before anything covers them, so everything is kept. */
    for (t = 0; t < MAX_TARGETS; t++) {
        int began;
        if (first[t] < 0) { continue; }
        began = clear_draw(&gsDraws[first[t]], &z);
        if (began && sAuxBegan[t]) { u[t][0] = W, u[t][1] = H, u[t][2] = 0, u[t][3] = 0; }
        sAuxBegan[t] = (uint8_t)began;
    }
    for (i = gsDrawCount; i-- > 0;) {
        const GsDraw *d = &gsDraws[i];
        int *r = u[d->target], x0, y0, x1, y1;
        if (d->native == 4 || d->native == 5) {
            int rx, ry, rw, rh;
            if (d->native == 4 ? aux_region(i, &rx, &ry, &rw, &rh) : GsDraw_DateRegion(i, &rx, &ry, &rw, &rh)) {
                if (rx < r[0]) { r[0] = rx; }
                if (ry < r[1]) { r[1] = ry; }
                if (rx + rw > r[2]) { r[2] = rx + rw; }
                if (ry + rh > r[3]) { r[3] = ry + rh; }
            } else if (d->native == 4 && getenv("BT3_AUX_COPY_WHOLE") != NULL) { /* (the whole buffer copied: aux_region) */
                r[0] = 0, r[1] = 0, r[2] = W, r[3] = H;
            }
            continue;
        }
        if (d->native) {
            continue;
        }
        x0 = d->scissor[0], y0 = d->scissor[1], x1 = d->scissor[0] + d->scissor[2], y1 = d->scissor[1] + d->scissor[3];
        if (!d->vu) { /* its vertices' box (GS pixels), a pixel wider on every side */
            float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
            uint32_t j;
            for (j = 0; j < d->count; j++) {
                const Vtx *v = &gsVerts[d->first + j];
                if (v->x < bx0) { bx0 = v->x; }
                if (v->x > bx1) { bx1 = v->x; }
                if (v->y < by0) { by0 = v->y; }
                if (v->y > by1) { by1 = v->y; }
            }
            if (d->count > 0 && bx0 > -1e6f && bx1 < 1e6f && by0 > -1e6f && by1 < 1e6f) {
                int margin = (int)ceilf(SCALE);
                int b0 = (int)floorf(bx0 * SCALE) - margin, c0 = (int)floorf(by0 * SCALE) - margin;
                int b1 = (int)ceilf(bx1 * SCALE) + margin, c1 = (int)ceilf(by1 * SCALE) + margin;
                if (b0 > x0) { x0 = b0; }
                if (c0 > y0) { y0 = c0; }
                if (b1 < x1) { x1 = b1; }
                if (c1 < y1) { y1 = c1; }
            }
        }
        if (r[0] > x0) { x0 = r[0]; }
        if (r[1] > y0) { y0 = r[1]; }
        if (r[2] < x1) { x1 = r[2]; }
        if (r[3] < y1) { y1 = r[3]; }
        if (x1 <= x0 || y1 <= y0) { x0 = y0 = x1 = y1 = 0; }
        sAuxNeed[i][0] = (int16_t)x0, sAuxNeed[i][1] = (int16_t)y0, sAuxNeed[i][2] = (int16_t)x1, sAuxNeed[i][3] = (int16_t)y1;
        if (clear_draw(d, &z)) { /* before the clear nothing of this buffer is read again */
            r[0] = W, r[1] = H, r[2] = 0, r[3] = 0;
        }
    }
}
static int pipe_no_aux(int p) {
    if (sPipes[p].noAux == 0) {
        int q = pipe_get(sPipes[p].key | 1u << 26);
        sPipes[p].noAux = q >= 0 && sPipes[q].key == (sPipes[p].key | 1u << 26) ? q + 1 : p + 1;
    }
    return sPipes[p].noAux - 1;
}

/* Render area (Android, with the patched SDL: port/android/patches). A target is 1024 x 1024 GS pixels, the picture
   512 x 448 of it; a tile-based GPU loads and stores every tile of a pass's render area, and a fight frame has dozens of
   passes (each copy of the alpha bytes ends one). The passes that load what is there are limited to the corner that
   holds every scissor of the target's draws in this frame (rounded up to 64 pixels, more than any tile): the rest is
   not drawn to, so leaving it where it is gives the same picture. Passes that clear keep the whole texture.
   The setting "gpu_render_area" = 0 turns it off (on by default since a device log showed 453 -> 47 MB stored and loaded per fight frame and 76 -> 47 ms between frames). */
static int render_area_on(void) {
    static int on = -1;
    if (on < 0) {
        on = 1; /* always on (the launcher no longer has a switch for it) */
    }
    return on;
}
/* Options that can leave a visible trace, all off unless asked for (Ajustes > Rendimiento shows the warnings):
     gpu_clear_area    the passes that clear are limited to the corner the frame's draws can reach (as the passes that
                       load already are). Outside it the texture keeps what an earlier frame left there: if anything
                       samples that part (a full-screen effect, a copy of the whole page) it can show old pixels.
     gpu_depth_discard the last pass on a target in a frame does not store its depth (the chip writes less). A later
                       frame that loads that depth without clearing it first (a target the game keeps) sees garbage.
     gpu_time_probe    diagnostic: one frame in 30 waits for the chip to be idle and times that frame alone (stalls). */
static int opt_setting(const char *name, const char *env) {
    extern int Port_Setting(const char *name, int def);
    /* the options that cut work without a visible trace are always on; only the diagnostic one stays a switch */
    if (strcmp(name, "gpu_time_probe") != 0) { return 1; }
    return (getenv(env) != NULL ? atoi(getenv(env)) : Port_Setting(name, 0)) != 0;
}
/* Off by default (setting gpu_date_share, Opciones > Rendimiento): it gives more frames but can show small graphic differences, so it is the player's choice: one copy of the alpha bytes per target and
   frame for the runs of draws that test them (TEST.DATE), not one per run. The copy of every run ends the render pass,
   and on a Mali a fight frame's ~14 of them cost ~12 ms (gpu-lab-nodate). A later run then reads the bytes as they were
   at the first copy, not as the draws between had left them: the stage layers that test them can differ in places. */
static int date_share_on(void) {
    static int on = -1;
    extern int Port_Setting(const char *name, int def);
    if (on < 0) { on = (Port_Setting("gpu_date_share", 0)) != 0; }
    return on;
}
static int clear_area_on(void) {
    static int on = -1;
    if (on < 0) { on = opt_setting("gpu_clear_area", "BT3_GPU_CLEAR_AREA"); }
    return on;
}
static int depth_discard_on(void) {
    static int on = -1;
    if (on < 0) { on = opt_setting("gpu_depth_discard", "BT3_GPU_DEPTH_DISCARD"); }
    return on;
}
static uint32_t sPlainKey[48], sPlainBucket[48], sPlainN[48]; /* the plain-draw classes of the gpu-plain line */
static int sPlainSrc[48];
static double sPlainShare[48];
static unsigned sPlainClasses;
static uint32_t sFillKey[48]; /* the draw classes of the area diagnostic (vk_frame_end) */
static double sFillPx[48];
static unsigned sFillN[48], sFillBig[48], sFillClasses;
static int time_probe_on(void) {
    static int on = -1;
    if (on < 0) { on = opt_setting("gpu_time_probe", "BT3_GPU_TIME_PROBE"); }

    return on;
}

/* Diagnostic only (inside gpu_time_probe): one frame in 30, 10 frames after the gpu-alone one, is drawn with every scissor
   cut to one pixel and timed the same way ("gpu-lab"). What is left of its chip time is the work that does not depend on
   how many pixels are filled (draw and state costs, vertex work, the passes); the difference to gpu-alone is the fill.
   That frame's picture is wrong on purpose. Kind 2 (gpu-lab-nodraw) skips every draw call but keeps the render passes,
   their loads and stores: what is left is the cost of the passes themselves. */
/* Kinds 10 to 13 (frames 22, 23, 27 and 28 of 30): the frame as it is without one class of draws, so that what each costs
   the chip is what the frame loses: 10 the fighters' vertex-program draws (program 0 and its layers), 11 the stage's
   (program 4), 12 the other vertex-program draws (program 6, the stage's fans), 13 the plain draws (2D, the HUD, text,
   shadows and effects drawn as sprites). */
/* Kinds 14 to 16 (frames 1, 2 and 4 of 30) split the plain draws of 13: 14 without those that take a frame buffer as their
   texture (the game's own blurs, glare and cross-fades drawn as sprites), 15 without those that cover more than a
   quarter of the 512 x 448 picture (big sprites: fills, smoke, auras), 16 without those into a target other than the
   one shown (work buffers, shadow and reflection maps). */
static int lab_frame(void);
/* The box of a plain draw on the picture as a share of the 512 x 448 picture (0 when it cannot be worked out). */
static float lab_plain_share(const GsDraw *d) {
    if (d->count >= 3 && d->first + d->count <= gsVertCount) {
        const Vtx *v = &gsVerts[d->first];
        float x0 = v[0].x, x1 = v[0].x, y0 = v[0].y, y1 = v[0].y;
        uint32_t i;

        for (i = 1; i < d->count; i++) {
            x0 = v[i].x < x0 ? v[i].x : x0;
            x1 = v[i].x > x1 ? v[i].x : x1;
            y0 = v[i].y < y0 ? v[i].y : y0;
            y1 = v[i].y > y1 ? v[i].y : y1;
        }
        return (x1 - x0) * (y1 - y0) / ((float)GS_W * (float)GS_H * (float)SCALE * (float)SCALE);
    }
    return 0.0f;
}
/* Kinds 17 to 20 (frames 6, 7, 9 and 11 of 30) split the plain draws further, to see what the part of them that does not
   sample a frame buffer is made of: 17 without the untextured ones (fills, bars, fades), 18 without the tiny ones (under
   2% of the picture: text, icons, particles), 19 without the small ones (2% to 8%), 20 without the medium ones (8% to 25%).
   (A textured draw samples GS memory or a frame buffer; those that sample a frame buffer stay, kind 14 has them.) */
static int lab_skip_plain_raw(const GsDraw *d);
static struct { uint32_t key; int mode; unsigned n; float share; } sLabSk[8]; /* what the lab frame left out, by pipeline key and texture mode */
static unsigned sLabSkClasses, sLabSkDraws;
static float sLabSkShare;
static int lab_skip_plain(const GsDraw *d) {
    int skip = lab_skip_plain_raw(d);

    if (skip) {
        uint32_t key = d->pipeline >= 0 ? sPipes[d->pipeline].key : 0u;
        unsigned c;
        float share = lab_plain_share(d);

        for (c = 0; c < sLabSkClasses && !(sLabSk[c].key == key && sLabSk[c].mode == d->mode[0]); c++) {}
        if (c == sLabSkClasses && c < 8) { sLabSk[c].key = key; sLabSk[c].mode = d->mode[0]; sLabSk[c].n = 0; sLabSk[c].share = 0.0f; sLabSkClasses++; }
        if (c < 8) { sLabSk[c].n++; sLabSk[c].share += share; }
        sLabSkDraws++;
        sLabSkShare += share;
    }
    return skip;
}
static int lab_skip_plain_raw(const GsDraw *d) {
    int k = lab_frame();
    float share;

    if (d->native != 0 || d->vu != 0 || k < 14 || k > 20) {
        return 0;
    }
    if (k == 14) {
        return d->tex_is_target;
    }
    if (k == 16) {
        return d->target >= 0 && gsTargets[d->target].fbp != (uint32_t)gGsMainFbp;
    }
    if (k == 17) {
        return d->mode[0] == 0;
    }
    share = lab_plain_share(d);
    if (k == 15) {
        return share > 0.25f;
    }
    if (d->tex_is_target || share <= 0.0f) {
        return 0;
    }
    return k == 18 ? share < 0.02f : k == 19 ? (share >= 0.02f && share < 0.08f) : (share >= 0.08f && share <= 0.25f);
}
static int lab_frame(void) { /* 1: scissors cut to one pixel (frame 25 of 30); 2: no draw call at all, the passes kept (frame 20);
                                3: as 2 and no pass loads or stores its attachments (frame 10): what is left is the fixed cost of a pass;
                                4: nothing replayed (frame 5): the uploads; 5: as 3 and no native operation either: no copies, blits or effects (frame 0) */
    return time_probe_on() ? (gGsFrame % 30 == 25 ? 1 : gGsFrame % 30 == 20 ? 2 : gGsFrame % 30 == 10 ? 3 : gGsFrame % 30 == 5 ? 4 : gGsFrame % 30 == 0 ? 5 : gGsFrame % 30 == 3 ? 6 : gGsFrame % 30 == 8 ? 7 : gGsFrame % 30 == 12 ? 8 : gGsFrame % 30 == 18 ? 9 : gGsFrame % 30 == 22 ? 10 : gGsFrame % 30 == 23 ? 11 : gGsFrame % 30 == 27 ? 12 : gGsFrame % 30 == 28 ? 13 : gGsFrame % 30 == 1 ? 14 : gGsFrame % 30 == 2 ? 15 : gGsFrame % 30 == 4 ? 16 : gGsFrame % 30 == 6 ? 17 : gGsFrame % 30 == 7 ? 18 : gGsFrame % 30 == 9 ? 19 : gGsFrame % 30 == 11 ? 20 : 0) : 0;
}
/* Kind 6 (frame 3 of 30, gpu-lab-zraster): the frame as it is, but the draws that write depth take the fragment shader
   without a depth output (bit 23: the rasterizer's own depth), which an early depth test can reject hidden pixels before
   shading. What it saves against gpu-alone is the most a "depth from the rasterizer" option could win; the picture of
   that frame is not quite right (the depth is not rounded to whole numbers). */
static int pipe_get(uint32_t key);
static int lab_zpipe(int p) {
    uint32_t k = sPipes[p].key;
    int q;
    if (!(k & (1u << 12)) || (k & (1u << 23)) || (k & (1u << 22)) || (k & (1u << 24))) { return p; }
    q = pipe_get(k | 1u << 23);
    return q >= 0 && sPipes[q].key == (k | 1u << 23) ? q : p;
}
/* Native Vulkan path: use rasterizer depth for depth-writing draws.
   This code is only used by the Vulkan renderer; OpenGL ES keeps its own depth path. */
static int raster_depth_on(void) {
    return 1;
}
static int lab_nodraw(void) { int k = lab_frame(); return k == 2 || k == 3 || k == 5; }
static void lab_dontcare(SDL_GPUColorTargetInfo *c, int n, SDL_GPUDepthStencilTargetInfo *d) {
    int i;
    if (lab_frame() != 3 && lab_frame() != 5) { return; }
    for (i = 0; i < n; i++) { c[i].load_op = SDL_GPU_LOADOP_DONT_CARE; c[i].store_op = SDL_GPU_STOREOP_DONT_CARE; }
    d->load_op = SDL_GPU_LOADOP_DONT_CARE; d->store_op = SDL_GPU_STOREOP_DONT_CARE;
}
static unsigned sDiscardN, sClearAreaN; /* passes that skipped the depth store / cleared only an area, in 30 frames */
static uint64_t sAloneNs, sAloneSubmitNs;
static unsigned sAloneN, sAloneDone;


/* Where a draw (or native) writes the alpha bytes of its target, as a box at SCALE, a little wider than the vertices (the
   margin GsDraw_DateRegion uses); 0 when it writes nothing. Draws placed by a vertex program or drawn anew count as their
   scissor, anything not known as the whole buffer: the box only ever errs on the large side. */
static int draw_alpha_box(const GsDraw *d, int *b) {
    int W = GS_W * SCALE, H = GS_H * SCALE;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    uint32_t j;

    b[0] = 0, b[1] = 0, b[2] = W, b[3] = H;
    if (d->native != 0) { return 1; }
    if (d->vu || d->wall) {
        if (d->scissor[2] <= 0 || d->scissor[3] <= 0) { return 0; }
        b[0] = d->scissor[0], b[1] = d->scissor[1], b[2] = d->scissor[0] + d->scissor[2], b[3] = d->scissor[1] + d->scissor[3];
        return 1;
    }
    if (d->count == 0 || d->first + d->count > gsVertCount) { return 1; }
    for (j = 0; j < d->count; j++) {
        const Vtx *v = &gsVerts[d->first + j];
        if (!(v->x == v->x) || !(v->y == v->y)) { return 1; }
        if (v->x < x0) { x0 = v->x; }
        if (v->x > x1) { x1 = v->x; }
        if (v->y < y0) { y0 = v->y; }
        if (v->y > y1) { y1 = v->y; }
    }
    x0 = (x0 - 2.0f) * (float)SCALE, y0 = (y0 - 2.0f) * (float)SCALE;
    x1 = (x1 + 2.0f) * (float)SCALE, y1 = (y1 + 2.0f) * (float)SCALE;
    if (x1 < 0.0f || y1 < 0.0f || x0 > (float)W || y0 > (float)H) { return 0; }
    b[0] = x0 < 0.0f ? 0 : (int)x0;
    b[1] = y0 < 0.0f ? 0 : (int)y0;
    b[2] = x1 > (float)W ? W : (int)x1 + 1;
    b[3] = y1 > (float)H ? H : (int)y1 + 1;
    return 1;
}
/* Pass merge (always on in the Android build; the draws are rescheduled by dependency): the frame's draws alternate between a dozen targets
   (about 40 passes of a fight frame), and each pass costs the chip a fixed amount. Between two barriers (a native
   effect or copy, a draw that samples a frame buffer as texture) no draw reads what another target holds, so the draws
   of one target keep their order and the runs are regrouped by target: the same pictures, in fewer passes. The target
   that the barrier before the run belongs to stays first (what follows a copy of its bytes is found by position). */
static int pass_merge_on(void) {
    static int on = -1;
    if (on < 0) { on = opt_setting("gpu_pass_merge", "BT3_GPU_PASS_MERGE"); }
    return on;
}
static unsigned long long sNatSum[8], sDateSkipped, sDateSkippedArea; /* natives per kind (1..6, 7 = pictures), summed over 30 frames */
static unsigned sMergeBefore, sMergeAfter, sMergeFrames;
/* The colour of which target a draw samples (tex_is_target), -1: none, -2: something not known (a barrier). */
static int merge_reads(const GsDraw *d) {
    int t;
    if (!d->tex_is_target) { return -1; }
    for (t = 0; t < MAX_TARGETS && t < gsTargetCount; t++) {
        if (d->tex == (GsTex)(uintptr_t)sTgCol[t]) { return t; }
    }
    return -2;
}
/* Glare chain trim (experimental, setting gpu_glare_chain: 0 off, 1 (the default) keeps about 3 passes, 2 about half). The game
   averages the scene into a colour with a chain of tiny passes (a 64 x 64 target and its twin, ~14 draws a picture, one
   quad each, each reading the corner of what the one before wrote): a pass of the chip costs the same however small it
   is. A run of such draws keeps its first ones and its last; the last reads the twin the kept one wrote (the number
   kept is chosen so that the buffers match), so every later reader finds its colour where it always was, a little less
   settled than after the whole chain. */
static int glare_chain_level(void) {
    extern int Port_Setting(const char *name, int def);
    return Port_Setting("gpu_glare_chain", 1); /* (read every picture: the launcher can change it while the game waits) */
}
static unsigned sGlareTrimmed, sGlareFrames;
static int glare_link(const GsDraw *d, int prevTarget) { /* a chain draw: one quad into a tiny target from the twin the draw before wrote */
    int src;
    if (d->native || d->vu || d->count != 6 || !d->tex_is_target || d->scissor[2] > 64 || d->scissor[3] > 64 || d->scissor[2] <= 0) { return 0; }
    src = merge_reads(d);
    return src >= 0 && src != d->target && src == prevTarget;
}
static void glare_chain_trim(void) {
    int level = glare_chain_level();
    uint32_t i = 0, o = 0;

    if (level <= 0 || gsDrawCount < 8) { return; }
    while (i < gsDrawCount) {
        uint32_t j = i + 1;
        if (i > 0 && glare_link(&gsDraws[i], gsDraws[i - 1].target) && !gsDraws[i - 1].native) {
            uint32_t len;
            while (j < gsDrawCount && glare_link(&gsDraws[j], gsDraws[j - 1].target)) { j++; }
            len = j - i;
            if (len >= 6) {
                uint32_t want = level >= 2 ? len / 2 : 3, kept;
                if (want < 2) { want = 2; }
                kept = want - 1;                 /* the ones before the last */
                if (((len - 1) & 1u) != (kept & 1u)) { kept++; } /* the last reads the twin the kept one wrote */
                if (kept + 1 < len) {
                    uint32_t k;
                    for (k = 0; k < kept; k++) { gsDraws[o++] = gsDraws[i + k]; }
                    gsDraws[o++] = gsDraws[j - 1];
                    sGlareTrimmed += len - kept - 1;
                    i = j;
                    continue;
                }
            }
        }
        gsDraws[o++] = gsDraws[i];
        i++;
    }
    gsDrawCount = o;
    if (++sGlareFrames % 120 == 0) {
        fprintf(stderr, "gpu: glare chain trim level %d: %.1f draws left out per frame\n", level, (double)sGlareTrimmed / 120.0);
        sGlareTrimmed = 0;
    }
}
static void pass_merge(void) {
    GsDraw *tmp = sPassMergeTmp;
    signed char *rd = sPassMergeReads;
    uint8_t *done = sPassMergeDone;
    uint32_t cap = sPassMergeCapacity;
    uint32_t i = 0, o = 0, before = 0, after = 0;
    int last = -1;
    if (gsDrawCount < 2) { return; }
    if (cap < gsDrawCount) {
        GsDraw *newTmp;
        signed char *newReads;
        uint8_t *newDone;
        size_t drawCount = (size_t)gsDrawCount;

        /* Grow the three scratch arrays as one transaction. A partial growth
           must not leave the cached capacity out of sync with its buffers. */
        if (drawCount > SIZE_MAX / sizeof(*newTmp)) { return; }
        newTmp = (GsDraw *)malloc(drawCount * sizeof(*newTmp));
        if (newTmp == NULL) { return; }
        newReads = (signed char *)malloc(drawCount * sizeof(*newReads));
        if (newReads == NULL) {
            free(newTmp);
            return;
        }
        newDone = (uint8_t *)malloc(drawCount * sizeof(*newDone));
        if (newDone == NULL) {
            free(newReads);
            free(newTmp);
            return;
        }

        free(tmp);
        free(rd);
        free(done);
        tmp = newTmp;
        rd = newReads;
        done = newDone;
        sPassMergeTmp = tmp;
        sPassMergeReads = rd;
        sPassMergeDone = done;
        cap = gsDrawCount;
        sPassMergeCapacity = cap;
    }
    while (i < gsDrawCount) {
        const GsDraw *d = &gsDraws[i];
        uint32_t j, k, left;
        int t, cur;
        uint32_t head[MAX_TARGETS], rhead[MAX_TARGETS];
        int ntg = MAX_TARGETS;
        rd[i] = (signed char)merge_reads(d);
        if (d->native || rd[i] == -2 || d->target < 0 || d->target >= MAX_TARGETS) {
            if (d->target != last) { before++; after++; }
            last = d->target;
            tmp[o++] = *d;
            i++;
            continue;
        }
        /* the window: up to the next barrier */
        for (j = i; j < gsDrawCount; j++) {
            const GsDraw *e = &gsDraws[j];
            rd[j] = (signed char)merge_reads(e);
            if (e->native || rd[j] == -2 || e->target < 0 || e->target >= MAX_TARGETS) { break; }
            done[j] = 0;
            if (j > i && e->target != gsDraws[j - 1].target) { before++; }
        }
        before++;
        left = j - i;
        cur = d->target;
        for (t = 0; t < ntg; t++) { head[t] = rhead[t] = j; }
        for (k = j; k-- > i;) { head[gsDraws[k].target] = k; if (rd[k] >= 0 && rd[k] != gsDraws[k].target) { rhead[rd[k]] = k; } }
        while (left > 0) {
            int pick = -1;
            uint32_t pickIdx = 0xFFFFFFFFu;
            for (t = 0; t < ntg; t++) {
                uint32_t h = head[t];
                int ready;
                if (h >= j) { continue; }
                ready = 1;
                if (rd[h] >= 0 && rd[h] != t && head[rd[h]] < h) { ready = 0; } /* what it samples is still being drawn earlier */
                if (rhead[t] < h) { ready = 0; }                                 /* an earlier draw still samples what it would overwrite */
                if (!ready) { continue; }
                if (t == cur) { pick = t; break; }
                if (h < pickIdx) { pickIdx = h; pick = t; }
            }
            if (pick < 0) { /* (cannot happen: the first draw left has nothing before it to wait for) */
                for (t = 0; t < ntg; t++) { if (head[t] < j && head[t] < pickIdx) { pickIdx = head[t]; pick = t; } }
            }
            {
                uint32_t h = head[pick];
                if (pick != last) { after++; }
                last = pick;
                cur = pick;
                tmp[o++] = gsDraws[h];
                done[h] = 1;
                left--;
                /* next head of the target, and next unscheduled sampler of each target */
                for (k = h + 1; k < j && gsDraws[k].target != pick; k++) { }
                head[pick] = k;
                for (t = 0; t < ntg; t++) {
                    if (rhead[t] == h) {
                        for (k = h + 1; k < j; k++) { if (!done[k] && rd[k] == t && gsDraws[k].target != t) { break; } }
                        rhead[t] = k;
                    }
                }
            }
        }
        i = j;
    }
    if (o != gsDrawCount) { return; }
    memcpy(gsDraws, tmp, sizeof(GsDraw) * (size_t)gsDrawCount);
    sMergeBefore += before;
    sMergeAfter += after;
    if (++sMergeFrames % 120 == 0) {
        fprintf(stderr, "gpu: pass merge: target runs per frame %.1f -> %.1f\n", (double)sMergeBefore / 120.0, (double)sMergeAfter / 120.0);
        sMergeBefore = sMergeAfter = 0;
    }
}
static void render_areas(int w[MAX_TARGETS], int h[MAX_TARGETS]);
/* Nothing after the pass begun at draw n reads the depth of its target in this frame: the rest of its run holds no
   native operation (they sample the depth, and end the pass), no second pass (a stencil shadow start, a frame clear),
   and no later draw of the frame is on the same target. */
static int depth_dead_after(uint32_t n);
static void render_areas(int w[MAX_TARGETS], int h[MAX_TARGETS]) {
    uint32_t i;
    int t;
    for (t = 0; t < MAX_TARGETS; t++) { w[t] = h[t] = 0; }
    for (i = 0; i < gsDrawCount; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->native) { continue; } /* (copies, and effects in passes of their own) */
        if (d->scissor[0] + d->scissor[2] > w[d->target]) { w[d->target] = d->scissor[0] + d->scissor[2]; }
        if (d->scissor[1] + d->scissor[3] > h[d->target]) { h[d->target] = d->scissor[1] + d->scissor[3]; }
    }
}
static int depth_dead_after(uint32_t n) {
    uint32_t m, k;
    int t = gsDraws[n].target;
    float depth;
    for (m = n; m < gsDrawCount && gsDraws[m].target == t; m++) {
        if (gsDraws[m].native) { return 0; }
        if (m > n && ((sPipes[gsDraws[m].pipeline].key & (1u << 24)) != 0 || clear_draw(&gsDraws[m], &depth))) { return 0; }
    }
    for (k = m; k < gsDrawCount; k++) {
        if (gsDraws[k].target == t) { return 0; }
    }
    return 1;
}

/* Present thread (on for Mali only, see sPresentAllowed). SDL_SubmitGPUCommandBuffer does the
   queue submit and the present, and on the tested phone the present alone held the thread for 15-25 ms with the CPU
   idle. With the setting on, a thread of its own makes that call, and this thread starts preparing the next frame; the
   frame is flushed (submitted, in order) before the next swapchain image is asked for, and before anything else
   submits or waits for the chip, so what reaches the driver is the same, in the same order. SDL takes its own locks
   for this (command buffers may be submitted from a different thread). */
static SDL_Thread *sPresentThread;
static SDL_Mutex *sPresentMu;
static SDL_Condition *sPresentCv;
static SDL_GPUCommandBuffer *sPresentCmd;
static int sPresentBusy, sPresentQuit;
static uint64_t sPresentSubmitNs, sPresentFlushNs;
static unsigned sPresentFrames;

/* Capture SDL submission failures at the call site. SDL errors are thread-local; read them immediately. */
static int gpu_submit_checked(SDL_GPUCommandBuffer *cmd, const char *where) {
    SDL_ClearError();
    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        const char *error = SDL_GetError();
        fprintf(stderr, "bt3: gpu-submit-failed path=%s error=%s\n",
                where != NULL ? where : "unknown",
                error != NULL && error[0] != '\0' ? error : "(no SDL error)");
        return 0;
    }
    return 1;
}

static SDL_GPUFence *gpu_submit_fence_checked(SDL_GPUCommandBuffer *cmd, const char *where) {
    SDL_ClearError();
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == NULL) {
        const char *error = SDL_GetError();
        fprintf(stderr, "bt3: gpu-submit-fence-failed path=%s error=%s\n",
                where != NULL ? where : "unknown",
                error != NULL && error[0] != '\0' ? error : "(no SDL error)");
    }
    return fence;
}

static int SDLCALL present_main(void *arg) {
    (void)arg;
    SDL_LockMutex(sPresentMu);
    for (;;) {
        SDL_GPUCommandBuffer *c;
        uint64_t t0, dt;
        while (sPresentCmd == NULL && !sPresentQuit) {
            SDL_WaitCondition(sPresentCv, sPresentMu);
        }
        if (sPresentCmd == NULL) {
            break;
        }
        c = sPresentCmd;
        sPresentCmd = NULL;
        sPresentBusy = 1;
        SDL_UnlockMutex(sPresentMu);
        t0 = gpu_now();
        gpu_submit_checked(c, "present-thread");
        dt = gpu_now() - t0;
        SDL_LockMutex(sPresentMu);
        sPresentSubmitNs += dt;
        sPresentFrames++;
        sPresentBusy = 0;
        SDL_BroadcastCondition(sPresentCv);
    }
    SDL_UnlockMutex(sPresentMu);
    return 0;
}

static int present_thread_on(void) {
    static int on = -1;
    if (on < 0) {
        on = 0;
        {
            extern int Port_Setting(const char *name, int def);
            if (sPresentAllowed) { /* on for Mali only (see sPresentAllowed) */
                sPresentMu = SDL_CreateMutex();
                sPresentCv = SDL_CreateCondition();
                if (sPresentMu != NULL && sPresentCv != NULL) {
                    sPresentThread = SDL_CreateThread(present_main, "bt3-present", NULL);
                }
                on = sPresentThread != NULL;
                fprintf(stderr, "bt3: present thread %s\n", on ? "on" : "could not be started");
            }
        }
    }
    return on;
}

/* Everything handed to the thread has been submitted (a no-op with the thread off). */
static void present_flush(void) {
    if (sPresentThread == NULL) {
        return;
    }
    uint64_t t0 = gpu_now();
    SDL_LockMutex(sPresentMu);
    while (sPresentCmd != NULL || sPresentBusy) {
        SDL_WaitCondition(sPresentCv, sPresentMu);
    }
    SDL_UnlockMutex(sPresentMu);
    sPresentFlushNs += gpu_now() - t0;
}

/* Download transfers need only a 64 KiB-aligned allocation, not a power-of-two bucket.
   This avoids reserving almost twice the image size for common framebuffer dimensions. */
static int download_xfer_capacity(Uint32 required, Uint32 *capacity) {
    uint64_t aligned;
    if (required == 0 || capacity == NULL) return 0;
    aligned = ((uint64_t)required + 65535ull) & ~65535ull;
    if (aligned > UINT32_MAX) return 0;
    *capacity = (Uint32)aligned;
    return 1;
}

/* Reuse a download buffer for game-thread framebuffer reads. */
static int readback_xfer_ensure(Uint32 required) {
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_GPUTransferBuffer *next;
    Uint32 capacity;
    if (!download_xfer_capacity(required, &capacity)) return 0;
    if (sReadbackXfer != NULL && required <= sReadbackXferSize) return 1;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    ti.size = capacity;
    next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    if (next == NULL) return 0;
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (sReadbackXfer != NULL) SDL_ReleaseGPUTransferBuffer(sDev, sReadbackXfer);
    sReadbackXfer = next;
    sReadbackXferSize = capacity;
    return 1;
}

/* Diagnostic screenshots use a separate renderer-thread buffer. */
static int shot_xfer_ensure(Uint32 required) {
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_GPUTransferBuffer *next;
    Uint32 capacity;
    if (!download_xfer_capacity(required, &capacity)) return 0;
    if (sShotXfer != NULL && required <= sShotXferSize) return 1;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    ti.size = capacity;
    next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    if (next == NULL) return 0;
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (sShotXfer != NULL) SDL_ReleaseGPUTransferBuffer(sDev, sShotXfer);
    sShotXfer = next;
    sShotXferSize = capacity;
    return 1;
}

/* The frame's command buffer goes to the thread (the one before it was flushed before this frame's swapchain image). */
static void present_hand_over(SDL_GPUCommandBuffer *c) {
    SDL_LockMutex(sPresentMu);
    while (sPresentCmd != NULL) {
        SDL_WaitCondition(sPresentCv, sPresentMu);
    }
    sPresentCmd = c;
    SDL_SignalCondition(sPresentCv);
    SDL_UnlockMutex(sPresentMu);
}

/* The chip probe (the frame log's frame, one in 30): its fence is kept and asked again at the start and the end of the
   next frame, with the times, to tell how long the chip really worked on it: the line "chip-probe" in the log. */
/* Estimated memory traffic of the main passes (bytes a tile-based chip moves at their start and end: colour 4, aux 1,
   depth 4 per pixel of the pass's area), a count and a sum over 30 frames; printed in the "gpu-passes" line. Not a
   measurement of time: it says how much the passes ask of the memory, per kind. */
static unsigned long long sPassN[3], sPassPixels[3]; /* 0: clear, 1: load, 2: load limited to a render area */
/* Why each main pass was opened (the "gpu-pass-causes" line, summed over 30 frames; diagnostic, no cost to speak of):
   0 the frame's first pass, 1 the draw before was a native operation (copy, effect, table pass), 2 a shadow batch's
   start, 3 the draws moved to another target; and from which target to which (the busiest pairs are listed). */
static unsigned long long sPassCause[4], sPassPair[MAX_TARGETS][MAX_TARGETS];
static int sPassPrev = -1; /* the target of the last main pass opened this frame */
static SDL_GPUFence *sProbeFence;
static uint64_t sProbeReturnT;
static void probe_ask(const char *where) {
    if (sProbeFence != NULL) {
        int done = SDL_QueryGPUFence(sDev, sProbeFence) ? 1 : 0;
        fprintf(stderr, "chip-probe: %s: %.1f ms after the submit returned, chip %s\n", where, (double)(gpu_now() - sProbeReturnT) / 1e6, done ? "done" : "still working");
        if (done || strcmp(where, "before the next submit") == 0) {
            SDL_ReleaseGPUFence(sDev, sProbeFence);
            sProbeFence = NULL;
        }
    }
}

static void frame_discard(void) {
    int i;
    for (i = 0; i < gsTargetCount; i++) {
        gsTargets[i].draws = 0;
    }
    gsVertCount = 0;
    gsVuVertCount = 0;
    gsVuIdxCount = 0;
    gsVuUniCount = 0;
    gsDrawCount = 0;
    gsAnchor = 0;
    gsSkipped = 0;
    gsNative = 0;
}

/* Tells the Core runtime (core_runtime.c) what SDL reports about the app and its window: observation only. */
static void core_runtime_feed(const SDL_Event *ev) {
    switch ((int)ev->type) {
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESTORED:
        CoreRuntime_Surface(1, "window shown");
        break;
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_MINIMIZED:
        CoreRuntime_Surface(0, "window hidden");
        break;
    case SDL_EVENT_LOW_MEMORY:
        CoreRuntime_MemoryPressure(2);
        break;
    case SDL_EVENT_TERMINATING:
        CoreRuntime_Stop("terminating (the system)");
        break;
    default:
        break;
    }
}

static void vk_frame_end(void) {
    /* Recover a failed overlay setup before acquiring this frame's GPU command buffer. */
    (void)Ui_RetryInit();
    sVuUniformSlot = gGsFrame % 3; /* separate SSBO destinations for up to three frames in flight */
    probe_ask("at the next frame's start");
    fx_frame();
    pipelines_save_pending();
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUCopyPass *copy;
    SDL_GPURenderPass *pass = NULL;
    SDL_GPUTexture *swap = NULL;
    SDL_Event ev;
    Uint32 sw = 0, sh = 0;
    int cur = -1, best = -1, bound = -1, i, feedbackFailed = 0;
    bool acquired;
    uint64_t sEndT[6]; /* (the end of the frame in parts; [5]: the driver has it) */
    uint64_t presentFlushNs = 0, swapchainAcquireNs = 0, waitMark;
    uint64_t uploadDetail[14] = {0}, uploadMark = 0;
    static int uploadTiming = -1;
    uint32_t uploadBytes = 0;
    int uploadItems = 0;
    int texUploadReady = 1, textureUploadsMapped = 0;
    int lastPipe = -1, lastUni = -1, lastSampler = -1, haveFu = 0, haveScissor = 0, haveDateSampler = 0, haveIndexBuffer = 0, haveVuStorage = 0, pipe, split; /* what the pass has set (the replay loop) */
    uint32_t frameVuDraws = 0, frameVuIndices = 0;
    uint32_t geomVuVertOffset = 0, geomVuIdxOffset = 0, geomVuUniformOffset = 0, geomVuIndexOffset = 0;
    uint32_t geomRequired = 0;
    SDL_GPUTexture *lastTex = NULL;
    struct { int32_t mode[4]; float misc[4]; float rect[4]; float orig[4]; float extra[4]; } lastFu;
    int lastScissor[4];
    float lastBlend = -1.0f;
    uint32_t n;
    unsigned stat[11] = {0}; /* per-frame Vulkan command/state changes */
    static uint64_t statSum[11];
    int areaW[MAX_TARGETS], areaH[MAX_TARGETS];
    static unsigned statFrames;
    /* Sample Vulkan-facing SDL calls without timing every draw (which would distort this hot path). */
    static int apiLog = -1;
    uint64_t apiNs[8] = {0}, submitNs = 0;
    unsigned apiCount[8] = {0}, apiSamples[8] = {0};
    if (uploadTiming < 0) {
        const char *detail = getenv("BT3_UPLOAD_DETAIL");
        uploadTiming = detail != NULL && atoi(detail) > 0;
    }
    /* Classify this submitted picture from the actual VU draw records, not from
       the FX pass classifier (which intentionally groups several render targets). */
    for (i = 0; i < gsDrawCount; i++) {
        if (gsDraws[i].vu) {
            frameVuDraws++;
            frameVuIndices += gsDraws[i].count;
        }
    }
    /* Diagnostic (time probe on): which kinds of draw the picture's area goes to. Every drawing draw adds its scissor
       (an upper bound of its fill: a draw's own primitives may cover less) to a class by blend / depth test and write /
       colour mask / vertex program / reads a frame buffer / main picture or work buffer. The 30-frame line below
       lists the largest classes: what a half resolution for the big additive layers would have to cover. */
    if (time_probe_on()) {
        for (i = 0; i < (int)gsDrawCount; i++) {
            const GsDraw *fd = &gsDraws[i];
            uint32_t fk;
            unsigned c;
            if (fd->native != 0) { continue; }
            fk = (sPipes[fd->pipeline].key & 0x1FFFu) | (sPipes[fd->pipeline].key & 0xF0000u) |
                 (fd->vu ? 0x100000u : 0u) | (fd->tex_is_target ? 0x200000u : 0u) |
                 ((gsTargets[fd->target].fbp == 0x000 || gsTargets[fd->target].fbp == 0x070) ? 0x400000u : 0u);
            for (c = 0; c < sFillClasses && sFillKey[c] != fk; c++) {}
            if (c == sFillClasses) {
                if (sFillClasses == 48) { continue; }
                sFillKey[sFillClasses] = fk;
                sFillPx[sFillClasses] = 0.0;
                sFillN[sFillClasses] = 0;
                sFillBig[sFillClasses] = 0;
                sFillClasses++;
            }
            sFillPx[c] += (double)fd->scissor[2] * (double)fd->scissor[3];
            sFillN[c]++;
            if ((double)fd->scissor[2] * (double)fd->scissor[3] >= 0.4 * (double)(GS_W * SCALE) * (double)(GS_H * SCALE)) { sFillBig[c]++; }
            if (!fd->vu) { /* plain draws by pipeline key, texture mode, source and size of their box (diagnostic line gpu-plain) */
                float share = lab_plain_share(fd);
                uint32_t pk = (sPipes[fd->pipeline].key & 0x1FFFu) | (sPipes[fd->pipeline].key & 0xF0000u);
                unsigned bucket = share < 0.02f ? 0u : share < 0.08f ? 1u : share < 0.25f ? 2u : 3u, q;
                int src = fd->tex_is_target ? 2 : fd->mode[0] == 0 ? 0 : 1;
                for (q = 0; q < sPlainClasses && !(sPlainKey[q] == pk && sPlainSrc[q] == src && sPlainBucket[q] == bucket); q++) {}
                if (q == sPlainClasses && q < 48) {
                    sPlainKey[q] = pk; sPlainSrc[q] = src; sPlainBucket[q] = bucket; sPlainN[q] = 0; sPlainShare[q] = 0.0;
                    sPlainClasses++;
                }
                if (q < 48) { sPlainN[q]++; sPlainShare[q] += (double)share; }
            }
        }
    }
    /* Measure the interval between pictures handed to the Vulkan backend. This is
       output pacing, not a claim about GPU execution time. Keep 2D and 3D samples apart. */
    {
        static uint64_t previousFrameNs;
        static uint64_t intervalSum[2], intervalMin[2], intervalMax[2];
        static unsigned intervalCount[2];
        uint64_t now = gpu_now();
        if (previousFrameNs != 0 && now > previousFrameNs) {
            unsigned scene = frameVuDraws != 0 ? 1u : 0u;
            uint64_t interval = now - previousFrameNs;
            if (intervalCount[scene] == 0 || interval < intervalMin[scene]) intervalMin[scene] = interval;
            if (intervalCount[scene] == 0 || interval > intervalMax[scene]) intervalMax[scene] = interval;
            intervalSum[scene] += interval;
            if (++intervalCount[scene] == 60) {
                double averageMs = (double)intervalSum[scene] / 60.0e6;
                fprintf(stderr, "frame-pacing: %s @ frame %u: 60 backend intervals, avg %.2f ms (%.1f FPS), min %.2f, max %.2f ms\n",
                        scene ? "3D" : "2D/other", gGsFrame, averageMs, averageMs > 0.0 ? 1000.0 / averageMs : 0.0,
                        (double)intervalMin[scene] / 1.0e6, (double)intervalMax[scene] / 1.0e6);
                intervalSum[scene] = intervalMin[scene] = intervalMax[scene] = 0;
                intervalCount[scene] = 0;
            }
        }
        previousFrameNs = now;
    }
    if (apiLog < 0) {
        /* Per-call API timing is diagnostic: leave it off in normal Android play.
           BT3_GPU_API_LOG=1 enables it explicitly; BT3_DRAW_LOG also enables it for a unified
           slow-frame report, sampling one in 64 calls. */
        const char *apiEnv = getenv("BT3_GPU_API_LOG");
        const char *drawEnv = getenv("BT3_DRAW_LOG");
        apiLog = (apiEnv != NULL && atoi(apiEnv) != 0) ||
                 (drawEnv != NULL ? atoi(drawEnv) > 0 :
                  1); /* Android emits slow-frame draw diagnostics by default. */
    }
#define BT3_API_CALL(slot, ...) do { \
        if (apiLog) { \
            unsigned apiSeq = ++apiCount[(slot)]; \
            if ((apiSeq & 63u) == 0) { \
                uint64_t apiT0 = gpu_now(); \
                __VA_ARGS__; \
                apiNs[(slot)] += gpu_now() - apiT0; \
                apiSamples[(slot)]++; \
            } else { __VA_ARGS__; } \
        } else { __VA_ARGS__; } \
    } while (0)

    GsGpu_TitlePoll();
    if (sVsyncPending >= 0) {
        vsync_apply(sVsyncPending);
        sVsyncPending = -1;
    }
    {   /* "Low input lag" (plat_stub.c): no more than one picture may be on its way to the screen at a time (the
           library allows two by default, which is a picture more of delay whenever the graphics chip or V-sync
           is what paces the game). BT3_FRAMES_IN_FLIGHT=<1..3> overrides. */
        extern int Port_LateInput(void);
        static int have = -1;
        static int envFrames = -2; /* -2: not read; -1: use the runtime input-lag setting */
        int want;
        if (envFrames == -2) {
            const char *value = getenv("BT3_FRAMES_IN_FLIGHT");
            envFrames = value != NULL ? atoi(value) : -1;
        }
        want = envFrames >= 0 ? envFrames : Port_LateInput() ? 1 : 2;
        want = want < 1 ? 1 : want > 3 ? 3 : want;
        if (want != have) {
            have = want;
            SDL_SetGPUAllowedFramesInFlight(sDev, (Uint32)want);
        }
    }
    { extern void Port_LagMark(int what); Port_LagMark('E'); }
    while (SDL_PollEvent(&ev)) {
        core_runtime_feed(&ev);
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_AC_BACK && !ev.key.repeat) { /* the phone's Back, as SDL gets it */
            extern int Port_AndroidToggleSettings(void);
            Port_AndroidToggleSettings();
            continue;
        }
        if (ev.type == SDL_EVENT_QUIT) {
            CoreRuntime_Stop("SDL quit");
            exit(0);
        }
        { extern void PortA11y_Event(const SDL_Event *ev); PortA11y_Event(&ev); } /* a11y.c: the repeat key and button */
        {
            int hotkey = PortInput_Hotkey(&ev);
            if (hotkey == 1) { /* F1 or the configured settings-window button */
                Ui_Toggle();
                continue;
            }
            if (hotkey == 2) { /* START + SELECT: the independent custom menu, not the battle pause menu */
                Ui_StartSelectToggle();
                continue;
            }
        }
        if (Ui_Event(&ev)) { /* the settings window is open and used it (Esc closes it) */
            continue;
        }
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE) {
            if (!ev.key.repeat && !Ui_QuitAsk()) { CoreRuntime_Stop("Escape"); exit(0); } /* (asks first) */
        }
    }
    if (GS_VERBOSE_ENABLED && gGsFrame % 30 == 0) {
        fprintf(stderr, "gpu: frame %u: %u draws, %u vertices, %d targets, %d textures, %d pipelines, %u primitives of PS2-only passes dropped, %u native effects; VU1 geometry %u draws/%u indices (%u vertices, %u uniform blocks)\n",
                gGsFrame, gsDrawCount, gsVertCount + gsVuVertCount, gsTargetCount, gsTexCount, sPipeCount, gsSkipped, gsNative,
                frameVuDraws, frameVuIndices, gsVuVertCount, gsVuUniCount);
    }
    if (getenv("BT3_GPU_CUT") != NULL && (int)gGsFrame == atoi(getenv("BT3_GPU_CUT")) && strchr(getenv("BT3_GPU_CUT"), ':') != NULL) {
        /* BT3_GPU_CUT=<frame>:<n>: only the first n draws of that frame (finding the draw that spoils a picture) */
        uint32_t n = (uint32_t)atoi(strchr(getenv("BT3_GPU_CUT"), ':') + 1);
        fprintf(stderr, "cut: frame %u has %u draws, keeping %u\n", gGsFrame, gsDrawCount, n < gsDrawCount ? n : gsDrawCount);
        if (n < gsDrawCount) {
            const GsDraw *d = &gsDraws[n];
            fprintf(stderr, "cut: first dropped draw: native %d target %d (fbp %03x) vu %d count %u tex_is_target %d mode %d %d %d %d\n", d->native,
                    d->target, d->target >= 0 ? gsTargets[d->target].fbp : 0, d->vu, d->count, d->tex_is_target, d->mode[0], d->mode[1], d->mode[2], d->mode[3]);
            gsDrawCount = n;
        }
    }
    if (getenv("BT3_GPU_DUMP") != NULL && (int)gGsFrame == atoi(getenv("BT3_GPU_DUMP")) && strchr(getenv("BT3_GPU_DUMP"), ':') != NULL) {
        /* BT3_GPU_DUMP=<frame>:<n>: every vertex of that frame's draw n (one the game transformed itself) */
        uint32_t k = (uint32_t)atoi(strchr(getenv("BT3_GPU_DUMP"), ':') + 1), j;
        if (k < gsDrawCount && !gsDraws[k].native && !gsDraws[k].vu) {
            const GsDraw *d = &gsDraws[k];
            fprintf(stderr, "dump: draw %u: %u vertices, pipeline key %08x, mode %d %d %d %d\n", k, d->count, sPipes[d->pipeline].key, d->mode[0], d->mode[1], d->mode[2], d->mode[3]);
            for (j = 0; j < d->count; j++) {
                const Vtx *v = &gsVerts[d->first + j];
                fprintf(stderr, "dump: %3u (%.2f, %.2f) z %.9f st %.4f %.4f q %.5f rgba %u %u %u %u\n", j, v->x, v->y, v->z, v->s, v->t, v->q, v->r, v->g, v->b, v->a);
            }
        }
    }
    if (getenv("BT3_GPU_TAIL") != NULL && (int)gGsFrame == atoi(getenv("BT3_GPU_TAIL"))) { /* the frame's last draws */
        uint32_t k;
        for (k = gsDrawCount > 14 ? gsDrawCount - 14 : 0; k < gsDrawCount; k++) {
            const GsDraw *d = &gsDraws[k];
            fprintf(stderr, "tail: draw %u native %d target %d vu %d first %u count %u pipeline key %08x mode %d %d %d %d misc %.0f %.0f %.0f %.0f x %.1f..\n",
                    k, d->native, d->target, d->vu, d->first, d->count, d->native ? 0 : sPipes[d->pipeline].key, d->mode[0], d->mode[1], d->mode[2],
                    d->mode[3], d->misc[0], d->misc[1], d->misc[2], d->misc[3], d->native || d->vu ? 0.0f : gsVerts[d->first].x);
            if (!d->native && !d->vu && d->count <= 12 && k + 3 >= gsDrawCount) {
                uint32_t j;
                for (j = 0; j < d->count; j++) {
                    const Vtx *v = &gsVerts[d->first + j];
                    fprintf(stderr, "tail:    (%.1f, %.1f) z %.6f st %.4f %.4f q %.3f rgba %u %u %u %u\n", v->x, v->y, v->z, v->s, v->t, v->q, v->r, v->g, v->b, v->a);
                }
            }
        }
    }
    sEndT[0] = gpu_now();
    uploadItems = sPendingCount;
    /* Prepare any larger texture staging allocation before acquiring this frame's command buffer. */
    texUploadReady = tex_upload_xfer_ensure();
    if (!texUploadReady && sPendingCount != 0) {
        fprintf(stderr, "bt3: texture staging growth failed; pending texture uploads remain queued\\n");
    }
    /* A frame-wide 16-bit index stream is valid only when every VU vertex index fits. */
    sVuIndex16 = gsVuVertCount <= 65536u && !sForce32BitVuIndices;
    /* Pack only the streams used by this frame. Keep each region 16-byte aligned for GPU copies. */
    geomVuVertOffset = (gsVertCount * (uint32_t)sizeof(Vtx) + 15u) & ~15u;
    geomVuIdxOffset = (geomVuVertOffset + gsVuVertCount * 48u + 15u) & ~15u;
    geomVuUniformOffset = (geomVuIdxOffset +
        gsVuIdxCount * (sVuIndex16 ? (uint32_t)sizeof(uint16_t) : (uint32_t)sizeof(uint32_t)) + 15u) & ~15u;
    geomVuIndexOffset = (geomVuUniformOffset + gsVuUniCount * (uint32_t)sizeof(Vu0Uniform) + 15u) & ~15u;
    geomRequired = geomVuIndexOffset;
    (void)geom_gpu_buffers_ensure(gsVertCount, gsVuVertCount, gsVuIdxCount, gsVuUniCount);
    if (sVuStorageOn && gsVuUniCount != 0 && !sVuIndexUploaded) {
        geomRequired += MAX_VU_UNIFORMS * (uint32_t)sizeof(uint32_t);
    }
    if (geomRequired != 0 && !geom_xfer_resize(geomRequired)) {
        fprintf(stderr, "bt3: geometry staging buffer growth failed (%u bytes); this frame's geometry upload is skipped\\n", geomRequired);
    }
    uploadMark = upload_now(uploadTiming);
    cmd = SDL_AcquireGPUCommandBuffer(sDev);
    uploadDetail[0] = upload_now(uploadTiming) - uploadMark;
    if (cmd == NULL) {
        frame_discard();
        return;
    }
    uploadMark = upload_now(uploadTiming);
    /* uploads: this frame's vertices and the textures decoded for it */
    copy = SDL_BeginGPUCopyPass(cmd);
    if (copy == NULL) {
        gpu_submit_checked(cmd, "auxiliary");
        frame_discard();
        return;
    }
    uploadDetail[1] = upload_now(uploadTiming) - uploadMark;
    uploadMark = upload_now(uploadTiming);
    if ((gsVertCount != 0 || gsVuVertCount != 0 || gsVuIdxCount != 0 || (sVuStorageOn && gsVuUniCount != 0)) &&
        geomRequired <= sGeomXferSize && sGeomXfer != NULL) {
        const uint32_t vuVertOffset = geomVuVertOffset;
        const uint32_t vuIdxOffset = geomVuIdxOffset;
        const uint32_t vuUniformOffset = geomVuUniformOffset;
        const uint32_t vuIndexOffset = geomVuIndexOffset;
        SDL_GPUTransferBufferLocation src;
        SDL_GPUBufferRegion dst;
        uint64_t geomStep = upload_now(uploadTiming);
        uint8_t *p = (uint8_t *)SDL_MapGPUTransferBuffer(sDev, sGeomXfer, true);
        uploadDetail[9] = upload_now(uploadTiming) - geomStep;
        if (p != NULL) {
            geomStep = upload_now(uploadTiming);
            if (gsVertCount != 0) {
                memcpy(p, gsVerts, gsVertCount * sizeof(Vtx));
            }
            if (gsVuVertCount != 0) {
                memcpy(p + vuVertOffset, gsVuVerts, gsVuVertCount * 48);
            }
            if (gsVuIdxCount != 0) {
                if (sVuIndex16) {
                    uint16_t *idx = (uint16_t *)(void *)(p + vuIdxOffset);
                    uint32_t i;
                    for (i = 0; i < gsVuIdxCount; i++) {
                        idx[i] = (uint16_t)gsVuIdx[i];
                    }
                } else {
                    memcpy(p + vuIdxOffset, gsVuIdx, gsVuIdxCount * sizeof(uint32_t));
                }
            }
            if (sVuStorageOn && gsVuUniCount != 0) {
                memcpy(p + vuUniformOffset, gsVuUni, gsVuUniCount * sizeof(Vu0Uniform));
                if (!sVuIndexUploaded) {
                    memcpy(p + vuIndexOffset, sVuUniformIndices, MAX_VU_UNIFORMS * sizeof(uint32_t));
                }
            }
            uploadDetail[10] = upload_now(uploadTiming) - geomStep;
            geomStep = upload_now(uploadTiming);
            SDL_UnmapGPUTransferBuffer(sDev, sGeomXfer);
            uploadDetail[11] = upload_now(uploadTiming) - geomStep;
            geomStep = upload_now(uploadTiming);
            if (gsVertCount != 0 && gsVertCount * (uint32_t)sizeof(Vtx) <= sVbufCapacity) {
                src.transfer_buffer = sGeomXfer;
                src.offset = 0;
                dst.buffer = sVbuf;
                dst.offset = 0;
                dst.size = gsVertCount * sizeof(Vtx);
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
            }
            if (gsVuVertCount != 0 && gsVuVertCount * 48u <= sVuVbufCapacity) {
                src.transfer_buffer = sGeomXfer;
                src.offset = vuVertOffset;
                dst.buffer = sVuVbuf;
                dst.offset = 0;
                dst.size = gsVuVertCount * 48;
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
            }
            if (gsVuIdxCount != 0 && gsVuIdxCount * (uint32_t)sizeof(uint32_t) <= sVuIbufCapacity) {
                src.transfer_buffer = sGeomXfer;
                src.offset = vuIdxOffset;
                dst.buffer = sVuIbuf;
                dst.offset = 0;
                dst.size = gsVuIdxCount * (sVuIndex16 ? sizeof(uint16_t) : sizeof(uint32_t));
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
            }
            if (sVuStorageOn && gsVuUniCount != 0 &&
                gsVuUniCount * (uint32_t)sizeof(Vu0Uniform) <= sVuUniformCapacity[sVuUniformSlot]) {
                src.transfer_buffer = sGeomXfer;
                src.offset = vuUniformOffset;
                dst.buffer = sVuUniformBuf[sVuUniformSlot];
                dst.offset = 0;
                dst.size = gsVuUniCount * sizeof(Vu0Uniform);
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
                if (!sVuIndexUploaded) {
                    src.offset = vuIndexOffset;
                    dst.buffer = sVuIndexVbuf;
                    dst.offset = 0;
                    dst.size = MAX_VU_UNIFORMS * sizeof(uint32_t);
                    SDL_UploadToGPUBuffer(copy, &src, &dst, true);
                    sVuIndexUploaded = 1;
                }
            }
            uploadDetail[12] = upload_now(uploadTiming) - geomStep;
        } else {
            fprintf(stderr, "bt3: geometry upload map failed: %s\n", SDL_GetError());
        }
    }
    uploadDetail[13] = upload_now(uploadTiming) - uploadMark;
    uploadMark = upload_now(uploadTiming); /* (the textures' own parts from here) */
    if (sPendingCount != 0) {
        /* Texture levels share one frame staging buffer, mapped once with cycle=true. */
        uint32_t at = 0;
        SDL_GPUTransferBuffer *tb = sTexUploadXfer;
        uint8_t *p;
        for (i = 0; i < sPendingCount; i++) {
            uint32_t bytes = sPending[i].bytes ? sPending[i].bytes : sPending[i].w * sPending[i].h * 4u;
            uploadBytes += bytes;
        }
        uploadDetail[2] = upload_now(uploadTiming) - uploadMark;
        uploadMark = upload_now(uploadTiming);
        p = texUploadReady && tb != NULL && sTexUploadXferSize != 0 ? SDL_MapGPUTransferBuffer(sDev, tb, true) : NULL;
        if (p != NULL) textureUploadsMapped = 1;
        else if (sPendingCount != 0) {
            static unsigned mapFailures;
            unsigned n = ++mapFailures;
            if (n <= 8 || (n % 64u) == 0) {
                fprintf(stderr, "[media][gpu] texture staging map failed pending=%u bytes=%u failures=%u frame=%u error=%s\n",
                        sPendingCount, sTexUploadXferSize, n, gGsFrame, SDL_GetError());
            }
        }
        uploadDetail[3] = upload_now(uploadTiming) - uploadMark;
        for (i = 0; i < sPendingCount; i++) {
            uint32_t bytes = sPending[i].bytes ? sPending[i].bytes : sPending[i].w * sPending[i].h * 4;
            if (p != NULL) {
                SDL_GPUTextureTransferInfo src;
                SDL_GPUTextureRegion dst;
                uint64_t uploadStep = upload_now(uploadTiming);
                memcpy(p + at, sPending[i].px, bytes);
                uploadDetail[4] += upload_now(uploadTiming) - uploadStep;
                uploadStep = upload_now(uploadTiming);
                SDL_zero(src);
                src.transfer_buffer = tb;
                src.offset = at;
                SDL_zero(dst);
                dst.texture = sPending[i].tex;
                dst.mip_level = sPending[i].level;
                dst.w = sPending[i].w;
                dst.h = sPending[i].h;
                dst.d = 1;
                SDL_UploadToGPUTexture(copy, &src, &dst, false);
                uploadDetail[5] += upload_now(uploadTiming) - uploadStep;
                at += (bytes + 15) & ~15u;
            }
            if (p != NULL && sPending[i].owns) { free(sPending[i].px); }
        }
        if (p != NULL) {
            uploadMark = upload_now(uploadTiming);
            SDL_UnmapGPUTransferBuffer(sDev, tb);
            uploadDetail[6] = upload_now(uploadTiming) - uploadMark;
        }
    }
    if (sPendingCount == 0 || textureUploadsMapped) sPendingCount = 0;
    uploadMark = upload_now(uploadTiming);
    /* A picture the game uploaded straight into a display buffer (a movie frame): from GS memory into a 512 x 448
       texture here, then scaled into that buffer's texture before the frame's draws (a fade goes on top). */
    for (i = 0; i < 2; i++) {
        SDL_GPUTransferBufferCreateInfo ti;
        SDL_GPUTextureTransferInfo src;
        SDL_GPUTextureRegion dst;
        SDL_GPUTransferBuffer *tb;
        uint32_t *px, x, y, fbp = i ? 0x70 : 0;
        if (!(gGsFbUploads & (1u << i))) {
            continue;
        }
        if (sFbTex[i] == NULL) {
            SDL_GPUTextureCreateInfo ci;
            SDL_zero(ci);
            ci.type = SDL_GPU_TEXTURETYPE_2D;
            ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            ci.width = GS_W;
            ci.height = GS_H;
            ci.layer_count_or_depth = 1;
            ci.num_levels = 1;
            sFbTex[i] = SDL_CreateGPUTexture(sDev, &ci);
        }
        if (sFbTex[i] == NULL) {
            fb_upload_failed((int)i, "framebuffer-texture-create");
            continue;
        }
        tb = sFbXfer[i];
        if (tb == NULL) {
            SDL_zero(ti);
            ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            ti.size = GS_W * GS_H * 4;
            tb = SDL_CreateGPUTransferBuffer(sDev, &ti);
            sFbXfer[i] = tb;
        }
        if (tb == NULL) {
            fb_upload_failed((int)i, "transfer-buffer-create");
            continue;
        }
        /* Cycle the persistent transfer buffer instead of allocating and releasing one for every movie frame. */
        px = (uint32_t *)SDL_MapGPUTransferBuffer(sDev, tb, true);
        if (px == NULL) {
            fb_upload_failed((int)i, "transfer-buffer-map");
            continue;
        }
        for (y = 0; y < GS_H; y++) {
            for (x = 0; x < GS_W; x++) {
                px[y * GS_W + x] = Gs_VramRead(fbp * 32, 8, 0, x, y) | 0xFF000000u;
            }
        }
        SDL_UnmapGPUTransferBuffer(sDev, tb);
        SDL_zero(src);
        src.transfer_buffer = tb;
        SDL_zero(dst);
        dst.texture = sFbTex[i];
        dst.w = GS_W;
        dst.h = GS_H;
        dst.d = 1;
        SDL_UploadToGPUTexture(copy, &src, &dst, false);
        sFbUploadFrames[i]++;
        if (sFbUploadFrames[i] == 1 || (sFbUploadFrames[i] % 120u) == 0) {
            fprintf(stderr, "[media][gpu] movie framebuffer upload queued buffer=%u count=%u frame=%u\n",
                    i, sFbUploadFrames[i], gGsFrame);
        }
    }
    uploadDetail[7] = upload_now(uploadTiming) - uploadMark;
    uploadMark = upload_now(uploadTiming);
    SDL_EndGPUCopyPass(copy);
    uploadDetail[8] = upload_now(uploadTiming) - uploadMark;
    gGsFbUploads = 0;
    sEndT[1] = gpu_now();
    /* replay the frame */
    lastPipe = lastUni = lastSampler = -1;
    {
        uint32_t q;
        for (q = 0; q < gsDrawCount; q++) {
            int k = gsDraws[q].native;
            if (k > 0) { sNatSum[k >= 100 ? 7 : k < 7 ? k : 0]++; }
        }
    }
    glare_chain_trim(); /* (before the merge: the chain's draws are still next to each other) */
    if (pass_merge_on()) {
        pass_merge();
    }
    if (aux_plan_on()) {
        aux_plan();
    }
    if (render_area_on() || clear_area_on()) {
        render_areas(areaW, areaH);
    }
    /* sDateCopy holds a part of one target's alpha bytes (dateTgt, dateRect); while no draw or native writes that
       target's bytes (auxDirty), a later copy of a part inside it would copy the same bytes again, so it is left out:
       and with it the break of the render pass that a copy needs. */
    int dateTgt = -1, dateRect[4] = {0, 0, 0, 0}, dateVu = 0; /* (dateVu: the run that took the copy was drawn by vertex programs, the stage's layers) */
    uint8_t auxDirty[MAX_TARGETS];
    int dirtyBox[4] = {0, 0, 0, 0}, dirtyAny = 0; /* where the draws since the last copy (on dateTgt) wrote the alpha bytes: x0 y0 x1 y1 at SCALE */
    memset(auxDirty, 1, sizeof(auxDirty));
    sPassPrev = -1;
    for (n = 0; n < (lab_frame() == 4 ? 0u : gsDrawCount); n++) { /* (gpu-lab-uploads: nothing replayed) */
        const GsDraw *d = &gsDraws[n];
        SDL_GPUBufferBinding vb;
        SDL_GPUTextureSamplerBinding ts;
        SDL_FColor bc;
        struct { int32_t mode[4]; float misc[4]; float rect[4]; float orig[4]; float extra[4]; } fu;
        int shadowStart;

        if (lab_frame() == 5 && d->native != 0 && d->native != 7) { continue; } /* keep required feedback copies */
        /* Kinds 7 to 9 (frames 8, 12 and 18 of 30): the frame as it is without one kind of native operation, which costs
           what each of them takes out: 7 the date copies, 8 the table passes, 9 the rest (effects, aux copies, grading). */
        if (d->native == 0) {
            int k = lab_frame();
            if ((k == 10 && d->vu == 1) || (k == 11 && d->vu == 2) || (k == 12 && d->vu == 3) || (k == 13 && d->vu == 0)) { continue; }
        }
        if (lab_skip_plain(d)) { continue; }
        if (lab_frame() == 7 && d->native == 5) { continue; }
        if (lab_frame() == 8 && d->native == 3) { continue; }
        if (lab_frame() == 9 && (d->native == 1 || d->native == 2 || d->native == 4 || d->native == 6)) { continue; }
        if (d->native == 0 && ((!d->vu && gsVertCount * (uint32_t)sizeof(Vtx) > sVbufCapacity) ||
            (d->vu && (gsVuVertCount * 48u > sVuVbufCapacity ||
                       gsVuIdxCount * (sVuIndex16 ? (uint32_t)sizeof(uint16_t) : (uint32_t)sizeof(uint32_t)) > sVuIbufCapacity ||
                       (sVuStorageOn && gsVuUniCount * (uint32_t)sizeof(Vu0Uniform) >
                        sVuUniformCapacity[sVuUniformSlot]))))) {
            continue; /* This stream could not be grown safely; never draw from an undersized GPU buffer. */
        }
        if (d->target >= 0 && d->target < MAX_TARGETS) {
            if (d->native == 0 ? ((sPipes[d->pipeline].key >> 16) & 8u) != 0 : (d->native != 4 && d->native != 5 && d->native != 7)) {
                auxDirty[d->target] = 1;
                if (d->target == dateTgt) {
                    int bx[4];
                    if (draw_alpha_box(d, bx)) {
                        if (!dirtyAny) { memcpy(dirtyBox, bx, sizeof(dirtyBox)); dirtyAny = 1; }
                        else {
                            if (bx[0] < dirtyBox[0]) { dirtyBox[0] = bx[0]; }
                            if (bx[1] < dirtyBox[1]) { dirtyBox[1] = bx[1]; }
                            if (bx[2] > dirtyBox[2]) { dirtyBox[2] = bx[2]; }
                            if (bx[3] > dirtyBox[3]) { dirtyBox[3] = bx[3]; }
                        }
                    }
                }
            }
        }
        if (d->native >= 100) { /* a picture uploaded into this display buffer (GsGpu_FbUpload): scaled into its texture */
            SDL_GPUBlitInfo bl;
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            SDL_zero(bl);
            bl.source.texture = sFbTex[d->native - 100];
            bl.source.w = GS_W;
            bl.source.h = GS_H;
            bl.destination.texture = sTgCol[d->target];
            bl.destination.w = GS_W * SCALE;
            bl.destination.h = GS_H * SCALE;
            bl.load_op = SDL_GPU_LOADOP_DONT_CARE;
            bl.filter = SDL_GPU_FILTER_LINEAR;
            if (sFbTex[d->native - 100] != NULL) {
                SDL_BlitGPUTexture(cmd, &bl);
                gsTargets[d->target].cleared = 1;
            }
            continue;
        }
        if (d->native == 7) { /* the colour as it is now, for the immediately following self-feedback draw */
            SDL_GPUCopyPass *cp;
            SDL_GPUTextureLocation from, to;
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (d->target < 0 || d->target >= MAX_TARGETS) {
                feedback_copy_failed("target-index", d->target);
                feedbackFailed = 1;
                continue;
            }
            if (!gsTargets[d->target].cleared) {
                gsTargets[d->target].stale = 1;
                feedback_copy_failed("target-not-cleared", d->target);
                feedbackFailed = 1;
                continue;
            }
            if (sTgCol[d->target] == NULL) {
                gsTargets[d->target].stale = 1;
                feedback_copy_failed("target-color-missing", d->target);
                feedbackFailed = 1;
                continue;
            }
            if (!feedback_texture_ensure()) {
                gsTargets[d->target].stale = 1;
                feedback_copy_failed("scratch-unavailable", d->target);
                feedbackFailed = 1;
                continue;
            }
            cp = SDL_BeginGPUCopyPass(cmd);
            if (cp == NULL) {
                gsTargets[d->target].stale = 1;
                feedback_copy_failed("copy-pass-unavailable", d->target);
                feedbackFailed = 1;
                continue;
            }
            SDL_zero(from);
            SDL_zero(to);
            from.texture = sTgCol[d->target];
            to.texture = sFeedbackCopy;
            SDL_CopyGPUTextureToTexture(cp, &from, &to, GS_W * SCALE, GS_H * SCALE, 1, false);
            SDL_EndGPUCopyPass(cp);
            feedbackFailed = 0;
            continue;
        }
        if (d->native == 5) { /* the alpha bytes as they are now, for the draws that test them (TEST.DATE) */
            SDL_GPUCopyPass *cp;
            SDL_GPUTextureLocation from, to;
            int rx, ry, rw, rh;
            if (pass_merge_on() && gsTargets[d->target].cleared && d->target < MAX_TARGETS && dateTgt == d->target &&
                GsDraw_DateRegion(n, &rx, &ry, &rw, &rh) && rx >= dateRect[0] && ry >= dateRect[1] &&
                rx + rw <= dateRect[2] && ry + rh <= dateRect[3] &&
                (!auxDirty[d->target] || (date_share_on() && dateVu && n + 1 < gsDrawCount && gsDraws[n + 1].vu) ||
                 (!dirtyAny || rx >= dirtyBox[2] || rx + rw <= dirtyBox[0] || ry >= dirtyBox[3] || ry + rh <= dirtyBox[1]))) {
                sDateSkipped++;
                if (auxDirty[d->target]) { sDateSkippedArea++; } /* (left out only because what was written since lies elsewhere) */
                continue; /* the same bytes are in the copy already: the pass goes on */
            }
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (!gsTargets[d->target].cleared) {
                continue;
            }
            if (!GsDraw_DateRegion(n, &rx, &ry, &rw, &rh)) { /* only what the draws that follow read (gs_draw.c) */
                continue;
            }
            if (d->target < MAX_TARGETS) {
                dateTgt = d->target;
                dateVu = n + 1 < gsDrawCount && gsDraws[n + 1].vu;
                dateRect[0] = rx, dateRect[1] = ry, dateRect[2] = rx + rw, dateRect[3] = ry + rh;
                auxDirty[d->target] = 0;
                dirtyAny = 0;
            }
            cp = SDL_BeginGPUCopyPass(cmd);
            SDL_zero(from);
            SDL_zero(to);
            from.texture = sTgAux[d->target];
            from.x = to.x = (Uint32)rx;
            from.y = to.y = (Uint32)ry;
            to.texture = sDateCopy;
            SDL_CopyGPUTextureToTexture(cp, &from, &to, (Uint32)rw, (Uint32)rh, 1, false);
            SDL_EndGPUCopyPass(cp);
            continue;
        }
        if (d->native == 4) { /* the ids as they are now (GfxPost_CopyAlphaToDepth): kept for the passes that index them */
            SDL_GPUCopyPass *cp;
            SDL_GPUTextureLocation from, to;
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (!gsTargets[d->target].cleared || !copy_texture_ensure(&sAuxCopy)) {
                continue;
            }
            cp = SDL_BeginGPUCopyPass(cmd);
            if (cp == NULL) {
                continue;
            }
            SDL_zero(from);
            SDL_zero(to);
            from.texture = sTgAux[d->target];
            to.texture = sAuxCopy;
            {
                int rx, ry, rw, rh;
                if (aux_region(n, &rx, &ry, &rw, &rh)) { /* only what the passes reading it read */
                    from.x = to.x = (Uint32)rx;
                    from.y = to.y = (Uint32)ry;
                    SDL_CopyGPUTextureToTexture(cp, &from, &to, (Uint32)rw, (Uint32)rh, 1, false);
                } else {
                    SDL_CopyGPUTextureToTexture(cp, &from, &to, GS_W * SCALE, GS_H * SCALE, 1, false);
                }
            }
            SDL_EndGPUCopyPass(cp);
            continue;
        }
        if (d->native == 3) { /* a table pass: both attachments, no depth; reads the depth texture or the alpha copy */
            SDL_GPUColorTargetInfo cts[2];
            SDL_GPUTextureSamplerBinding fs[3];
            SDL_FColor bc;
            SDL_Rect sc = { d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3] };
            float params[4] = {(float)d->src, d->misc[0], 0.0f, 0.0f};
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (!gsTargets[d->target].cleared || !copy_texture_ensure(&sAuxCopy)) {
                continue;
            }
            SDL_zero(cts);
            cts[0].texture = sTgCol[d->target];
            cts[0].load_op = SDL_GPU_LOADOP_LOAD;
            cts[0].store_op = SDL_GPU_STOREOP_STORE;
            cts[1] = cts[0];
            cts[1].texture = sTgAux[d->target];
            BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, cts, 2, NULL));
            BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, pipe_ptr(d->pipeline)));
            bc.r = bc.g = bc.b = bc.a = d->blendc;
            BT3_API_CALL(5, SDL_SetGPUBlendConstants(pass, bc));
            fs[0].texture = sTgDep[d->target];
            fs[0].sampler = sSamplers[6];
            fs[1].texture = sAuxCopy;
            fs[1].sampler = sSamplers[6];
            fs[2].texture = (SDL_GPUTexture *)(uintptr_t)d->tex;
            fs[2].sampler = sSamplers[6];
            BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, fs, 3));
            BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params)));
            BT3_API_CALL(5, SDL_SetGPUScissor(pass, &sc));
            BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0));
            BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
            pass = NULL;
            continue;
        }
        if (d->native == 6) { /* a script mod's look: the picture copied, then drawn back over itself, changed */
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (sGradePipe != NULL && gsTargets[d->target].cleared) {
                Uint32 w = GS_W * SCALE, h = GS_H * SCALE;
                if (sGradeCopy == NULL || sGradeW != w || sGradeH != h) {
                    SDL_GPUTextureCreateInfo tci;
                    Uint32 m = w > h ? w : h;
                    if (sGradeCopy != NULL) { SDL_ReleaseGPUTexture(sDev, sGradeCopy); }
                    for (sGradeLevels = 1; (m >> sGradeLevels) > 0; sGradeLevels++) {
                    }
                    SDL_zero(tci);
                    tci.type = SDL_GPU_TEXTURETYPE_2D;
                    tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                    tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
                    tci.width = w;
                    tci.height = h;
                    tci.layer_count_or_depth = 1;
                    tci.num_levels = sGradeLevels; /* (the blur of the energy light and the scene's average) */
                    sGradeCopy = SDL_CreateGPUTexture(sDev, &tci);
                    if (sGradeCopy != NULL) {
                        sGradeW = w;
                        sGradeH = h;
                    } else {
                        sGradeW = sGradeH = sGradeLevels = 0;
                    }
                }
                if (sGradeCopy != NULL) {
                    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
                    SDL_GPUTextureLocation from, to;
                    SDL_GPUColorTargetInfo ft;
                    SDL_GPUTextureSamplerBinding fs[3];
                    float params[16 + GS_LIGHTS * 8];
                    SDL_zero(from);
                    SDL_zero(to);
                    from.texture = sTgCol[d->target];
                    to.texture = sGradeCopy;
                    SDL_CopyGPUTextureToTexture(cp, &from, &to, w, h, 1, false);
                    SDL_EndGPUCopyPass(cp);
                    SDL_GenerateMipmapsForGPUTexture(cmd, sGradeCopy);
                    {   /* the scene's average into the slow one (the first time: taken as it is) */
                        SDL_GPUColorTargetInfo bt;
                        SDL_GPUTextureSamplerBinding bs;
                        SDL_FColor k;
                        /* a level where the picture (512 x 448 GS pixels of the 1024 x 1024 buffer) is ~8 texels across */
                        float lod[4] = {6.0f, 512.0f / (float)GS_W, 448.0f / (float)GS_H, 0.0f};
                        for (float sc3 = SCALE; sc3 > 1.0f; sc3 *= 0.5f) { lod[0] += 1.0f; }
                        SDL_zero(bt);
                        bt.texture = sBalance;
                        bt.load_op = sBalanceFresh ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
                        bt.store_op = SDL_GPU_STOREOP_STORE;
                        BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, &bt, 1, NULL));
                        BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, sAvgPipe));
                        k.r = k.g = k.b = k.a = sBalanceFresh ? 1.0f : 0.06f;
                        BT3_API_CALL(5, SDL_SetGPUBlendConstants(pass, k));
                        bs.texture = sGradeCopy;
                        bs.sampler = sGradeSampler;
                        BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, &bs, 1));
                        BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, lod, sizeof(lod)));
                        BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0));
                        BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                        pass = NULL;
                        sBalanceFresh = 0;
                    }
                    SDL_zero(ft);
                    ft.texture = sTgCol[d->target];
                    ft.load_op = SDL_GPU_LOADOP_LOAD;
                    ft.store_op = SDL_GPU_STOREOP_STORE;
                    BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, &ft, 1, NULL));
                    BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, sGradePipe));
                    fs[0].texture = sGradeCopy;
                    fs[0].sampler = sGradeSampler; /* (level 0 at its own size; the blurs from the mipmaps) */
                    fs[1].texture = sTgDep[d->target]; /* (the ambient shadows read the depth) */
                    fs[1].sampler = sSamplers[6];
                    fs[2].texture = sBalance;
                    fs[2].sampler = sSamplers[6];
                    BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, fs, 3));
                    memcpy(params, d->misc, sizeof(float) * 4);
                    memcpy(params + 4, d->rect, sizeof(float) * 4);
                    memcpy(params + 8, d->orig, sizeof(float) * 4);
                    params[12] = d->blendc;                  /* (the depth buffer's maximum / 65536) */
                    params[13] = (float)d->mode[0] / 100.0f; /* balance */
                    params[14] = (float)d->mode[1] / 100.0f; /* energy light */
                    {   /* the frame's energy lights (gs_draw.c light_add) */
                        int set = d->src >= 0 && d->src < GS_LIGHT_SETS ? d->src : 0, n = gsGradeLightCount[set];
                        params[15] = (float)n;
                        for (int li = 0; li < GS_LIGHTS; li++) {
                            const GsLight *l = &gsGradeLights[set][li];
                            float *o = params + 16 + li * 8;
                            if (li >= n) { memset(o, 0, sizeof(float) * 8); continue; }
                            o[0] = l->x; o[1] = l->y; o[2] = l->rad; o[3] = l->z;
                            o[4] = l->r; o[5] = l->g; o[6] = l->b; o[7] = l->w;
                        }
                    }
                    BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params)));
                    BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0));
                    BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                    pass = NULL;
                }
            }
            continue;
        }
        if (d->native) { /* a native full-screen effect: its own pass on the colour texture alone, reading the alpha copy */
            SDL_GPUColorTargetInfo ft;
            SDL_GPUTextureSamplerBinding fs;
            SDL_Rect sc;
            float params[4];
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (!gsTargets[d->target].cleared) {
                continue;
            }
            SDL_zero(ft);
            ft.texture = sTgCol[d->target];
            ft.load_op = SDL_GPU_LOADOP_LOAD;
            ft.store_op = SDL_GPU_STOREOP_STORE;
            BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, &ft, 1, NULL));
            BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, d->native == 2 ? sKeyPipe : sOutlinePipe));
            fs.texture = sAuxCopy; /* the ids as copied by the game, not the live alpha (later passes overwrite it) */
            fs.sampler = sSamplers[6]; /* nearest, clamped */
            BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, &fs, 1));
            extern int Port_PageAspectMilli(void); /* plat_stub.c: the shape of the page shown now */
            params[0] = 1333.333f / (float)Port_PageAspectMilli() / (float)GS_W; /* one PS2 pixel across, as wide as at 4:3 (outline.frag) */
            params[1] = 1.0f / (float)GS_H;
            params[2] = 100.0f / 255.0f; /* the dark rectangle's 0x64 */
            params[3] = getenv("BT3_FX_DEBUG") != NULL ? 1.0f : 0.0f;
            BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params)));
            sc = (SDL_Rect){ d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3] };
            BT3_API_CALL(5, SDL_SetGPUScissor(pass, &sc));
            BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0));
            BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
            pass = NULL;
            continue;
        }
        if (feedbackFailed && d->native == 0) {
            feedbackFailed = 0;
            continue; /* the copy could not be recorded: never sample an older scratch image */
        }
        {
            float clearDepth;
            if (clear_draw(d, &clearDepth)) { /* the frame's clear: the render pass clears instead (clear_draw) */
                SDL_GPUColorTargetInfo cts[2];
                SDL_GPUDepthStencilTargetInfo dt;
                if (pass != NULL) {
                    BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                }
                SDL_zero(cts);
                SDL_zero(dt);
                cts[0].texture = sTgCol[d->target];
                cts[0].load_op = SDL_GPU_LOADOP_CLEAR;
                cts[0].store_op = SDL_GPU_STOREOP_STORE;
                cts[1] = cts[0];
                cts[1].texture = sTgAux[d->target];
                dt.texture = sTgDep[d->target];
                dt.load_op = SDL_GPU_LOADOP_CLEAR;
                dt.store_op = SDL_GPU_STOREOP_STORE;
                dt.clear_depth = clearDepth;
                dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
                dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
                if (depth_discard_on() && depth_dead_after(n)) { dt.store_op = SDL_GPU_STOREOP_DONT_CARE; sDiscardN++; }
                gsTargets[d->target].cleared = 1;
                if (clear_area_on() && areaW[d->target] > 0 && areaH[d->target] > 0) {
                    char area[32];
                    snprintf(area, sizeof(area), "%dx%d", (areaW[d->target] + 63) & ~63, (areaH[d->target] + 63) & ~63);
                    SDL_SetHint("BT3_VULKAN_RENDER_AREA", area);
                    lab_dontcare(cts, 2, &dt);
                    BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, cts, 2, &dt));
                    SDL_ResetHint("BT3_VULKAN_RENDER_AREA");
                    sClearAreaN++;
                } else {
                    lab_dontcare(cts, 2, &dt);
                    BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, cts, 2, &dt));
                }
                stat[9]++;
                if (sShadowStencil) { SDL_SetGPUStencilReference(pass, 0); }
                cur = d->target;
                bound = -1;
                haveIndexBuffer = 0;
                lastPipe = lastUni = lastSampler = -1;
                lastTex = NULL;
                haveFu = haveScissor = haveDateSampler = 0;
                lastBlend = -1.0f;
                continue;
            }
        }
        shadowStart = (sPipes[d->pipeline].key & (1u << 24)) != 0 &&
            (n == 0 || gsDraws[n - 1].native || gsDraws[n - 1].target != d->target ||
             (sPipes[gsDraws[n - 1].pipeline].key & (1u << 24)) == 0);
        if (shadowStart && pass != NULL) {
            BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
            pass = NULL;
            cur = -1;
        }
        if (d->target != cur) {
            SDL_GPUColorTargetInfo ct, cts[2];
            stat[10]++; /* count target switches separately from passes (native operations split them) */
            sPassCause[sPassPrev < 0 ? 0 : shadowStart ? 2 : (n > 0 && gsDraws[n - 1].native) ? 1 : 3]++;
            if (sPassPrev >= 0 && sPassPrev < MAX_TARGETS && d->target < MAX_TARGETS) { sPassPair[sPassPrev][d->target]++; }
            sPassPrev = d->target;
            if (areaW[d->target] > 0 && areaW[d->target] <= 64 && areaH[d->target] > 0 && areaH[d->target] <= 64) {
                static unsigned small; /* the first few passes into a target of at most 64 x 64: what do they draw? */
                if (small < 40 && gGsFrame > 600) {
                    uint32_t e = n, src = 0;
                    int srcFbp = -1, t2;

                    while (e < gsDrawCount && !gsDraws[e].native && gsDraws[e].target == d->target) { e++; }
                    if (d->tex_is_target) {
                        for (t2 = 0; t2 < MAX_TARGETS && t2 < gsTargetCount; t2++) {
                            if (d->tex == (GsTex)(uintptr_t)sTgCol[t2]) { srcFbp = (int)gsTargets[t2].fbp; src = 1; }
                        }
                    }
                    fprintf(stderr, "gpu-small-pass: frame %u: fbp %u area %dx%d, %u draws, first draw: vu %d, %u vertices, samples %s fbp %d, mode %d %d %d %d, scissor %d,%d %dx%d\n",
                            (unsigned)gGsFrame, (unsigned)gsTargets[d->target].fbp, areaW[d->target], areaH[d->target], (unsigned)(e - n),
                            d->vu, (unsigned)d->count, src ? "a target:" : "texture", srcFbp, d->mode[0], d->mode[1], d->mode[2], d->mode[3],
                            d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3]);
                    if (!d->vu && d->first + d->count <= gsVertCount) { /* the quad itself: where it is on the target and what it reads */
                        uint32_t vi;

                        fprintf(stderr, "gpu-small-pass:   pipeline key 0x%08x, blend constant %.3f; vertices (x y, s t q, rgba):", (unsigned)sPipes[d->pipeline].key, d->blendc);
                        for (vi = 0; vi < d->count && vi < 12; vi++) {
                            const Vtx *v = &gsVerts[d->first + vi];

                            fprintf(stderr, " [%.1f %.1f, %.3f %.3f %.3f, %02x%02x%02x%02x]", v->x, v->y, v->s, v->t, v->q, v->r, v->g, v->b, v->a);
                        }
                        fprintf(stderr, "\n");
                    }
                    small++;
                }
            }
            SDL_GPUDepthStencilTargetInfo dt;
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
            }
            SDL_zero(ct);
            SDL_zero(dt);
            ct.texture = sTgCol[d->target];
            ct.load_op = gsTargets[d->target].cleared ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
            ct.store_op = SDL_GPU_STOREOP_STORE;
            cts[1] = ct;
            cts[1].texture = sTgAux[d->target];
            if (getenv("BT3_GPU_MAGENTA") != NULL) { ct.clear_color.r = 1.0f; ct.clear_color.b = 1.0f; ct.clear_color.a = 1.0f; }
            dt.texture = sTgDep[d->target];
            dt.load_op = gsTargets[d->target].cleared ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
            dt.store_op = SDL_GPU_STOREOP_STORE;
            /* Shadow batches stay in this pass. The mask has no use after it, so avoid
               loading or storing stencil on all the other render passes. */
            dt.stencil_load_op = shadowStart ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_DONT_CARE;
            dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            if (depth_discard_on() && depth_dead_after(n)) { dt.store_op = SDL_GPU_STOREOP_DONT_CARE; sDiscardN++; }
            gsTargets[d->target].cleared = 1;
            cts[0] = ct;
            {
                int clearLimit = clear_area_on() && ct.load_op != SDL_GPU_LOADOP_LOAD;
                int limit = ((render_area_on() && ct.load_op == SDL_GPU_LOADOP_LOAD) || clearLimit) && areaW[d->target] > 0 && areaH[d->target] > 0;
                if (limit && clearLimit) { sClearAreaN++; }
                if (limit) {
                    char area[32];
                    snprintf(area, sizeof(area), "%dx%d", (areaW[d->target] + 63) & ~63, (areaH[d->target] + 63) & ~63);
                    SDL_SetHint("BT3_VULKAN_RENDER_AREA", area);
                }
                {
                    int kind = ct.load_op != SDL_GPU_LOADOP_LOAD ? (limit ? 2 : 0) : limit ? 2 : 1;
                    unsigned long long full = (unsigned long long)(GS_W * SCALE) * (unsigned long long)(GS_H * SCALE);
                    sPassN[kind]++;
                    sPassPixels[kind] += limit ? (unsigned long long)((areaW[d->target] + 63) & ~63) * (unsigned long long)((areaH[d->target] + 63) & ~63) : full;
                }
                lab_dontcare(cts, 2, &dt);
                BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, cts, 2, &dt));
                if (limit) { SDL_ResetHint("BT3_VULKAN_RENDER_AREA"); }
                stat[9]++;
            }
            if (sShadowStencil) { SDL_SetGPUStencilReference(pass, 0); }
            cur = d->target;
            bound = -1;
            haveIndexBuffer = 0;
            haveVuStorage = 0;
            lastPipe = lastUni = lastSampler = -1; /* a new pass: everything is set again */
            lastTex = NULL;
            haveFu = haveScissor = haveDateSampler = 0;
            lastBlend = -1.0f;
        }
        if (bound != (d->vu != 0)) {
            vb.buffer = d->vu ? sVuVbuf : sVbuf;
            vb.offset = 0;
            BT3_API_CALL(6, SDL_BindGPUVertexBuffers(pass, 0, &vb, 1));
            stat[0]++;
            if (d->vu && !haveIndexBuffer) {
                SDL_GPUBufferBinding ib;
                ib.buffer = sVuIbuf;
                ib.offset = 0;
                BT3_API_CALL(6, SDL_BindGPUIndexBuffer(pass, &ib, sVuIndex16 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT));
                haveIndexBuffer = 1;
            }
            if (d->vu && sVuStorageOn) {
                SDL_GPUBufferBinding instanceVb;
                instanceVb.buffer = sVuIndexVbuf;
                instanceVb.offset = 0;
                BT3_API_CALL(6, SDL_BindGPUVertexBuffers(pass, 1, &instanceVb, 1));
                stat[0]++;
            }
            bound = d->vu != 0;
        }
        /* Only what changed since the previous draw is set again: most of a frame's 2,000 draws differ from their
           neighbour in one thing (the matrix, or the texture), and each call below costs time in the graphics
           driver (a texture binding makes the library write a new descriptor set). */
        /* Uniform blocks are immutable for this frame. Different draw records can carry identical bytes,
           so compare their contents rather than their allocation indices before pushing another block. */
        if (d->vu && !sVuStorageOn && (lastUni < 0 ||
            (d->uniform != lastUni && memcmp(&gsVuUni[d->uniform], &gsVuUni[lastUni], sizeof(Vu0Uniform)) != 0))) {
            BT3_API_CALL(2, SDL_PushGPUVertexUniformData(cmd, 0, &gsVuUni[d->uniform], sizeof(Vu0Uniform)));
            stat[1]++;
            lastUni = (int)d->uniform;
        }
        /* the alpha bytes: kept where they are read later, left alone elsewhere (aux_plan) */
        pipe = (int)d->pipeline;
        split = 0;
        if (aux_plan_on() && (sPipes[pipe].key >> 16 & SDL_GPU_COLORCOMPONENT_A)) {
            const int16_t *r = sAuxNeed[n];
            if (r[2] <= r[0]) {
                pipe = pipe_no_aux(pipe);
            } else if (!d->vu && (r[0] > d->scissor[0] || r[1] > d->scissor[1] || r[2] < d->scissor[0] + d->scissor[2] ||
                                  r[3] < d->scissor[1] + d->scissor[3]) && pipe_no_aux(pipe) != pipe) {
                split = 1; /* (a vertex program's draw is not split: its vertices would be worked out again) */
            }
        }
        if (lab_frame() == 6 || raster_depth_on()) { pipe = lab_zpipe(pipe); }
        if (pipe != lastPipe) {
            BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, pipe_ptr(pipe)));
            stat[2]++;
            lastPipe = pipe;
        }
        if (d->vu && sVuStorageOn && !haveVuStorage) {
            SDL_GPUBuffer *storage = sVuUniformBuf[sVuUniformSlot];
            BT3_API_CALL(6, SDL_BindGPUVertexStorageBuffers(pass, 0, &storage, 1));
            haveVuStorage = 1;
        }
        if (!haveDateSampler) {
            SDL_GPUTextureSamplerBinding dateBinding;
            dateBinding.texture = sDateCopy;
            dateBinding.sampler = sSamplers[6];
            BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 1, &dateBinding, 1));
            stat[8]++;
            haveDateSampler = 1;
        }
        if ((SDL_GPUTexture *)(uintptr_t)d->tex != lastTex || (int)d->sampler != lastSampler) {
            SDL_GPUTextureSamplerBinding one;
            lastTex = (SDL_GPUTexture *)(uintptr_t)d->tex;
            lastSampler = (int)d->sampler;
            one.texture = lastTex;
            one.sampler = sSamplers[d->sampler];
            BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, &one, 1));
            stat[3]++;
        }
        {
            /* Compare the recorded draw directly with the last uniform first. Most adjacent draws share these
               values; do not clear and rebuild an 80-byte structure on every draw just to discover that. Keep
               the comparisons byte-exact (including signed zero / NaN payloads), as the old whole-struct test. */
            float extra0 = d->vu ? (gsVuUni[d->uniform].misc[2] > 0.0f ? gsVuUni[d->uniform].misc[2] : 0.0f) : gsZMax;
            float extra1 = (sPipes[d->pipeline].key & (1u << 9)) ? 1.0f : 0.0f;
            int same = haveFu && memcmp(d->mode, lastFu.mode, sizeof(d->mode)) == 0 &&
                       memcmp(d->misc, lastFu.misc, sizeof(d->misc)) == 0 &&
                       memcmp(d->rect, lastFu.rect, sizeof(d->rect)) == 0 &&
                       memcmp(d->orig, lastFu.orig, sizeof(d->orig)) == 0 &&
                       memcmp(&extra0, &lastFu.extra[0], sizeof(extra0)) == 0 &&
                       memcmp(&extra1, &lastFu.extra[1], sizeof(extra1)) == 0;
            if (!same) {
                memset(&fu, 0, sizeof(fu));
                memcpy(fu.mode, d->mode, sizeof(fu.mode));
                memcpy(fu.misc, d->misc, sizeof(fu.misc));
                memcpy(fu.rect, d->rect, sizeof(fu.rect));
                memcpy(fu.orig, d->orig, sizeof(fu.orig));
                fu.extra[0] = extra0;
                fu.extra[1] = extra1;
                BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, &fu, sizeof(fu)));
                stat[4]++;
                memcpy(&lastFu, &fu, sizeof(fu));
                haveFu = 1;
            }
        }
        if (d->blendc != lastBlend) {
            bc.r = bc.g = bc.b = bc.a = d->blendc;
            BT3_API_CALL(5, SDL_SetGPUBlendConstants(pass, bc));
            stat[5]++;
            lastBlend = d->blendc;
        }
        if (!haveScissor || memcmp(d->scissor, lastScissor, sizeof(d->scissor)) != 0) {
            SDL_Rect r = { d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3] };
            if (lab_frame() == 1) { r.x = 0; r.y = 0; r.w = 1; r.h = 1; }
            BT3_API_CALL(5, SDL_SetGPUScissor(pass, &r));
            stat[6]++;
            memcpy(lastScissor, d->scissor, sizeof(lastScissor));
            haveScissor = 1;
        }
        if (fx_measure(d)) {
            continue;
        }
        if (d->vu) {
            stat[7]++;
            if (!lab_nodraw()) {
                if (((sPipes[d->pipeline].key >> 13) & 3u) == 2u) {
                    BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, d->count, 1, d->first, sVuStorageOn ? d->uniform : 0));
                } else {
                    BT3_API_CALL(4, SDL_DrawGPUIndexedPrimitives(pass, d->count, 1, d->first, 0, sVuStorageOn ? d->uniform : 0));
                }
            }
        } else if (split) {
            /* inside the part read later with the byte, the rest of its scissor without: four bands around it */
            const int16_t *r = sAuxNeed[n];
            int sx0 = d->scissor[0], sy0 = d->scissor[1], sx1 = sx0 + d->scissor[2], sy1 = sy0 + d->scissor[3], b;
            SDL_Rect in = { r[0], r[1], r[2] - r[0], r[3] - r[1] }, out[4];
            out[0] = (SDL_Rect){ sx0, sy0, sx1 - sx0, r[1] - sy0 };
            out[1] = (SDL_Rect){ sx0, r[3], sx1 - sx0, sy1 - r[3] };
            out[2] = (SDL_Rect){ sx0, r[1], r[0] - sx0, r[3] - r[1] };
            out[3] = (SDL_Rect){ r[2], r[1], sx1 - r[2], r[3] - r[1] };
            BT3_API_CALL(5, SDL_SetGPUScissor(pass, &in));
            stat[6]++;
            stat[7]++;
            if (!lab_nodraw()) { BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, d->count, 1, d->first, 0)); }
            lastPipe = pipe_no_aux(pipe);
            BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, pipe_ptr(lastPipe)));
            for (b = 0; b < 4; b++) {
                if (out[b].w > 0 && out[b].h > 0) {
                    BT3_API_CALL(5, SDL_SetGPUScissor(pass, &out[b]));
                    stat[6]++;
                    stat[7]++;
                    if (!lab_nodraw()) { BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, d->count, 1, d->first, 0)); }
                }
            }
            haveScissor = 0;
        } else {
            stat[7]++;
            if (!lab_nodraw()) { BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, d->count, 1, d->first, 0)); }
        }
    }
    if (pass != NULL) {
        BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
    }
    /* Show the frame's own buffer: the one sceGsSwapDBuff set up for this frame. (Guessing "the buffer with the most
       draws" showed the shadow buffer, a grey fighter on black, on frames where it happened to receive more.) */
    best = gGsMainFbp >= 0 ? GsDraw_TargetGet((uint32_t)gGsMainFbp, 0) : -1;
    for (i = 0; best < 0 && i < gsTargetCount; i++) {
        best = i;
    }
    sEndT[2] = gpu_now();
    waitMark = gpu_now();
    present_flush(); /* the frame before is submitted before this frame asks for its swapchain image (SDL pairs them by count) */
    presentFlushNs = gpu_now() - waitMark;
    waitMark = gpu_now();
    acquired = SDL_WaitAndAcquireGPUSwapchainTexture(cmd, sWindow, &swap, &sw, &sh);
    swapchainAcquireNs = gpu_now() - waitMark;
    sEndT[3] = gpu_now();
    if (acquired && swap != NULL && best >= 0 && gsTargets[best].cleared) {
        SDL_GPUBlitInfo bl;
        SDL_zero(bl);
        bl.source.texture = sTgCol[best];
        bl.source.w = 512 * SCALE;
        bl.source.h = 448 * SCALE;
        bl.destination.texture = swap;
        {
            /* The picture keeps its shape whatever the window's: 4:3, or 16:9 in widescreen, centred, the rest
               black. (The 512 x 448 buffer is not square-pixelled: it always fills a 4:3 or 16:9 screen.) */
            extern int Port_PageAspectMilli(void); /* plat_stub.c: 4:3 while the menus run, if asked for */
            float want = (float)Port_PageAspectMilli() / 1000.0f;
            Uint32 w = sw, h = sh;
            if ((float)sw > (float)sh * want) {
                w = (Uint32)((float)sh * want + 0.5f);
            } else {
                h = (Uint32)((float)sw / want + 0.5f);
            }
            bl.destination.x = (sw - w) / 2;
            bl.destination.y = (sh - h) / 2;
            bl.destination.w = w;
            bl.destination.h = h;
            bl.clear_color.a = 1.0f;
        }
        bl.load_op = SDL_GPU_LOADOP_CLEAR;
        bl.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(cmd, &bl);
        gUiPresentX = (int)bl.destination.x; /* the stage-name overlay maps game pixels through this rectangle */
        gUiPresentY = (int)bl.destination.y;
        gUiPresentW = (int)bl.destination.w;
        gUiPresentH = (int)bl.destination.h;
        Ui_Draw(cmd, swap);
        {   /* BT3_UI_SHOT=<frame>:<file.ppm>: the window's picture with the settings window on it, for checking
                the settings window without a person or a screen capture (drawn a second time into a texture) */
            static int frame = -1;
            static const char *file;
            if (frame < 0) {
                frame = 0;
                if (getenv("BT3_UI_SHOT") != NULL && (file = strchr(getenv("BT3_UI_SHOT"), ':')) != NULL) {
                    frame = atoi(getenv("BT3_UI_SHOT"));
                    file++;
                }
            }
            if (frame > 0 && gGsFrame >= (unsigned)frame) {
                SDL_GPUTextureCreateInfo ci;
                SDL_GPUTransferBuffer *tb;
                SDL_GPUTextureRegion src;
                SDL_GPUTextureTransferInfo dst;
                SDL_GPUCommandBuffer *c2;
                SDL_GPUCopyPass *cp;
                SDL_GPUFence *fence;
                SDL_GPUTexture *tex;
                SDL_GPUTextureFormat fmt = SDL_GetGPUSwapchainTextureFormat(sDev, sWindow);
                int bgr = fmt == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM || fmt == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
                uint64_t required = (uint64_t)sw * sh * 4u;
                uint8_t *px;
            int gpuReady = 0;
                FILE *fp;
                Uint32 x, y;

                frame = 0;
                if (required <= UINT32_MAX && shot_xfer_ensure((Uint32)required)) {
                    tb = sShotXfer;
                    SDL_zero(ci);
                    ci.type = SDL_GPU_TEXTURETYPE_2D;
                    ci.format = fmt;
                    ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
                    ci.width = sw;
                    ci.height = sh;
                    ci.layer_count_or_depth = 1;
                    ci.num_levels = 1;
                    tex = SDL_CreateGPUTexture(sDev, &ci);
                    if (tex != NULL) {
                        c2 = SDL_AcquireGPUCommandBuffer(sDev);
                        if (c2 != NULL) {
                            bl.destination.texture = tex;
                            SDL_BlitGPUTexture(c2, &bl);
                            Ui_DrawAgain(c2, tex);
                            SDL_zero(src);
                            src.texture = tex;
                            src.w = sw;
                            src.h = sh;
                            src.d = 1;
                            SDL_zero(dst);
                            dst.transfer_buffer = tb;
                            cp = SDL_BeginGPUCopyPass(c2);
                            if (cp != NULL) {
                                SDL_DownloadFromGPUTexture(cp, &src, &dst);
                                SDL_EndGPUCopyPass(cp);
                                fence = gpu_submit_fence_checked(c2, "screenshot");
                                if (fence != NULL) {
                                    gpuReady = gpu_wait_fences_checked(&fence, 1, "screenshot-readback");
                                    SDL_ReleaseGPUFence(sDev, fence);
                                } else {
                                    gpuReady = gpu_wait_idle_checked("screenshot-idle-fallback");
                                }
                                px = gpuReady ? SDL_MapGPUTransferBuffer(sDev, tb, false) : NULL;
                                fp = px != NULL ? fopen(file, "wb") : NULL;
                                if (fp != NULL) {
                                    fprintf(fp, "P6\n%u %u\n255\n", sw, sh);
                                    for (y = 0; y < sh; y++) {
                                        for (x = 0; x < sw; x++) {
                                            const uint8_t *q = &px[(y * sw + x) * 4];
                                            uint8_t rgb[3] = {q[bgr ? 2 : 0], q[1], q[bgr ? 0 : 2]};
                                            fwrite(rgb, 1, 3, fp);
                                        }
                                    }
                                    fclose(fp);
                                }
                                if (px != NULL) SDL_UnmapGPUTransferBuffer(sDev, tb);
                            }
                        }
                        SDL_ReleaseGPUTexture(sDev, tex);
                    }
                }
            }
        }
    }
    sEndT[4] = gpu_now();
    probe_ask("before the next submit");
    if (getenv("BT3_LAG_LOG") != NULL || (time_probe_on() && (gGsFrame % 30 == 15 || lab_frame() != 0))) { present_flush(); }
    if (getenv("BT3_LAG_LOG") != NULL) { /* (and when the graphics chip has finished it: lag_fence) */
        uint64_t submitT0 = gpu_now();
        SDL_GPUFence *f = gpu_submit_fence_checked(cmd, "readback-or-lag-probe");
        submitNs = gpu_now() - submitT0;
        extern void Port_LagMark(int what);
        Port_LagMark('S');
        lag_fence(f);
    } else if (time_probe_on() && (gGsFrame % 30 == 15 || lab_frame() != 0)) {
        /* Setting "gpu_time_probe": the chip is made idle first, so this frame runs alone on it. The time from the submit
           until its fence signals is then the frame's chip time, unless the fence was already signalled when the submit
           returned (the present waited for it): then it is only known to be shorter than the submit call. */
        uint64_t t0, t1;
        SDL_GPUFence *f;
        gpu_wait_idle_checked("gpu-idle");
        t0 = gpu_now();
        f = gpu_submit_fence_checked(cmd, "readback-or-lag-probe");
        t1 = gpu_now();
        submitNs = t1 - t0;
        if (f != NULL) {
            int done = SDL_QueryGPUFence(sDev, f) ? 1 : 0;
            if (!done) { gpu_wait_fences_checked(&f, 1, "fence-wait"); }
            if (!lab_frame()) {
                sAloneNs += gpu_now() - t0;
                sAloneSubmitNs += submitNs;
                sAloneDone += done;
                sAloneN++;
            }
            SDL_ReleaseGPUFence(sDev, f);
            fprintf(stderr, "%s: frame %u: %.2f ms from submit to the chip's end (submit call %.2f ms, %s at its return)\n",
                    lab_frame() == 1 ? "gpu-lab (scissors cut to 1 pixel)" : lab_frame() == 2 ? "gpu-lab-nodraw (no draw calls, passes kept)" : lab_frame() == 3 ? "gpu-lab-nopass (no draws, no attachment loads/stores)" : lab_frame() == 4 ? "gpu-lab-uploads (nothing replayed: uploads only)" : lab_frame() == 5 ? "gpu-lab-nonative (no draws, no loads/stores, no copies or effects)" : lab_frame() == 7 ? "gpu-lab-nodate (no date copies)" : lab_frame() == 8 ? "gpu-lab-notable (no table passes)" : lab_frame() == 9 ? "gpu-lab-noother (no effects, aux copies or grading)" : lab_frame() == 6 ? "gpu-lab-zraster (depth-writing draws with the rasterizer's depth)" : lab_frame() == 10 ? "gpu-lab-nofighters (no vertex-program-0 draws)" : lab_frame() == 11 ? "gpu-lab-nostage (no vertex-program-4 draws)" : lab_frame() == 12 ? "gpu-lab-nofans (no vertex-program-6 draws)" : lab_frame() == 13 ? "gpu-lab-no2d (no plain draws: 2D, HUD, text, sprites)" : lab_frame() == 14 ? "gpu-lab-nofbtex (no plain draws that sample a frame buffer)" : lab_frame() == 15 ? "gpu-lab-nobig (no plain draws over a quarter of the picture)" : lab_frame() == 16 ? "gpu-lab-nowork (no plain draws into targets other than the shown one)" : lab_frame() == 17 ? "gpu-lab-nountextured (no untextured plain draws: fills, bars, fades)" : lab_frame() == 18 ? "gpu-lab-notiny (no plain draws under 2% of the picture)" : lab_frame() == 19 ? "gpu-lab-nosmall (no plain draws of 2% to 8% of the picture)" : lab_frame() == 20 ? "gpu-lab-nomedium (no plain draws of 8% to 25% of the picture)" : "gpu-alone", (unsigned)gGsFrame, (double)(gpu_now() - t0) / 1e6, (double)submitNs / 1e6, done ? "chip already done: so at most this" : "chip still working");
            if (lab_frame() >= 14 && lab_frame() <= 20 && sLabSkDraws != 0) {
                unsigned c;
                fprintf(stderr, "gpu-lab-skipped: kind %d: %u draws left out, %.2f pictures of box area in all; by pipeline key / texture mode:", lab_frame(), sLabSkDraws, (double)sLabSkShare);
                for (c = 0; c < sLabSkClasses; c++) {
                    fprintf(stderr, " [key %08x mode %d: %u draws, %.2f pictures]", sLabSk[c].key, sLabSk[c].mode, sLabSk[c].n, (double)sLabSk[c].share);
                }
                fprintf(stderr, "\n");
            }
            sLabSkClasses = sLabSkDraws = 0; sLabSkShare = 0.0f;
        }
        { extern void Port_LagMark(int what); Port_LagMark('S'); }
    } else if (present_thread_on()) {
        uint64_t submitT0 = gpu_now();
        present_hand_over(cmd); /* the thread submits and presents it; this one goes on with the next frame */
        submitNs = gpu_now() - submitT0;
        { extern void Port_LagMark(int what); Port_LagMark('S'); }
    } else {
        uint64_t submitT0 = gpu_now();
        gpu_submit_checked(cmd, "frame-or-auxiliary");
        submitNs = gpu_now() - submitT0;
        { extern void Port_LagMark(int what); Port_LagMark('S'); }
    }
    sEndT[5] = gpu_now(); /* before the lines below are written: "handing over" is the submit, not the log */
    if (apiLog && gGsFrame % 30 == 0) {
        static const char *apiNames[8] = {"pipeline", "sampler", "vu-uniform", "fu-uniform", "draw", "dynamic", "vertex-buffer", "render-pass"};
        int k;
        fprintf(stderr, "vk-api: frame %u sampled 1/64; submit/handover %.2f ms", gGsFrame, (double)submitNs / 1e6);
        for (k = 0; k < 8; k++) {
            fprintf(stderr, "; %s %u calls/%u samples ~%.2f ms", apiNames[k], apiCount[k], apiSamples[k],
                    (double)apiNs[k] * 64.0 / 1e6);
        }
        fprintf(stderr, "; no synchronous fence probe (normal present path)");
        fputc('\n', stderr);
    }
#undef BT3_API_CALL
    {   /* BT3_DRAW_LOG=<ms>: each picture whose drawing took longer, from the start of its list to the driver, in parts:
           to find what makes a drawing slow now and then (a laptop: 1 in 10 took 10 to 20 ms instead of 2) */
        static int limit = -1;
        extern uint64_t gDrawStartNs, gDrawTexNs, gDrawPipeNs, gDrawUpBytes, gDrawImgNs, gDrawLookNs, gDrawVuNs, gDrawXferNs;
        extern uint64_t gDrawXferMaxNs;
        extern uint32_t gDrawXferMaxBytes, gDrawXferMaxPsm, gDrawXferMaxW, gDrawXferMaxH;
        extern uint64_t gDrawVuStateNs, gDrawVuUniformNs, gDrawVuIndexNs, gDrawVuRecordNs;
        extern unsigned gDrawVuStateCalls, gDrawVuStateSame;
        extern unsigned gDrawVuStripMergeCandidates, gDrawVuSameStateDifferentUniform;
        extern unsigned gDrawVu4Strips, gDrawVu4Merged;
        extern uint64_t gDrawVu4IndicesAvoided;
        extern uint64_t gDrawVu4StateNs, gDrawVu4UniformNs, gDrawVu4RecordNs;
        extern unsigned gDrawVu4StateCalls;
        extern unsigned gDrawTexLookups, gDrawTexLastHits, gDrawTexBucketLookups, gDrawTexBucketHits, gDrawTexDecodes;
        extern uint64_t gDrawTexPageChecks;
        extern unsigned gDrawNewTex, gDrawImgMade, gDrawImgFreed, gDrawImgPooled, gGsFrame;
        extern int gDrawTexProfileActive;
        extern uint64_t gDrawTexPageHashNs, gDrawTexClutHashNs, gDrawTexBucketNs, gDrawTexBuildNs;
        extern uint64_t gDrawTexDecodeNs, gDrawTexCreateNs, gDrawTexUploadNs;
        extern uint64_t gGsPageHashCacheHits, gGsPageHashCacheMisses;
        extern unsigned gDrawTexPageHashCalls, gDrawTexPageHashPages, gDrawTexPageFastHits;
        extern unsigned gDrawTexClutHits, gDrawTexClutMisses, gDrawTexClutCollisions;
        extern unsigned gDrawTexBucketLookups, gDrawTexBucketHits, gDrawTexBucketMisses, gDrawTexBucketProbes, gDrawTexBucketMaxProbes;
        extern int gDrawLogged;
        if (limit < 0) {
            limit = getenv("BT3_DRAW_LOG") != NULL ? atoi(getenv("BT3_DRAW_LOG")) :
                    25; /* report only slow frames by default on Android */
        }
        if (limit > 0 && !gDrawLogged && gDrawStartNs != 0) {
            uint64_t now = gpu_now(), total = sEndT[5] - gDrawStartNs;
            int sample = !GS_VERBOSE_ENABLED || gGsFrame % 30 == 0, report = sample && total >= (uint64_t)limit * 1000000ull;
            /* a stutter between two samples: 80 ms or more, at most one line a second */
            static uint64_t lastHitch;
            if (!sample && total >= 80000000ull && now - lastHitch >= 1000000000ull) {
                lastHitch = now;
                report = 1;
            }
            gDrawLogged = 1;
            if (report) {
                uint64_t walk = sEndT[0] > gDrawStartNs ? sEndT[0] - gDrawStartNs : 0;
                fprintf(stderr, "draw: frame %u: %.1f ms: the list %.1f (of it vertex programs %.1f, pictures into GS memory %.1f, texture lookups %.1f, %u new textures decoded %.1f, pipelines made %.1f), "
                                "uploads %.1f, issuing the draws %.1f, waiting for previous present %.1f, acquiring screen buffer %.1f, showing %.1f, handing over %.1f; "
                                "images made %u (%.1f ms) and %u spares taken, released %u, uploaded %u KB\n",
                        gGsFrame, (double)total / 1e6, (double)walk / 1e6, (double)gDrawVuNs / 1e6, (double)gDrawXferNs / 1e6, (double)gDrawLookNs / 1e6, gDrawNewTex, (double)gDrawTexNs / 1e6, (double)gDrawPipeNs / 1e6,
                        (double)(sEndT[1] - sEndT[0]) / 1e6, (double)(sEndT[2] - sEndT[1]) / 1e6,
                         (double)presentFlushNs / 1e6, (double)swapchainAcquireNs / 1e6,
                        (double)(sEndT[4] - sEndT[3]) / 1e6, (double)(sEndT[5] - sEndT[4]) / 1e6, gDrawImgMade, (double)gDrawImgNs / 1e6, gDrawImgPooled, gDrawImgFreed,
                        (unsigned)(gDrawUpBytes / 1024));
                fprintf(stderr, "draw-gs-image: frame %u: total %.2f ms; slowest IMAGE %.2f ms, %u bytes, PSM 0x%02x, rectangle %ux%u\n",
                        gGsFrame, (double)gDrawXferNs / 1e6, (double)gDrawXferMaxNs / 1e6,
                        gDrawXferMaxBytes, gDrawXferMaxPsm, gDrawXferMaxW, gDrawXferMaxH);
                if (gDrawTexProfileActive) {
                    fprintf(stderr, "draw-tex-profile: frame %u sampled 1/30: page-hash %.3f ms (%u calls, %u pages; page-cache %llu hits/%llu misses; last-texture fast hits %u), CLUT %.3f ms (%u hits, %u misses, %u memo collisions), bucket %.3f ms (%u lookups, %u hits, %u misses, %u probes, max %u), build total %.3f ms; decode %.3f, GPU create %.3f, upload %.3f ms (%u new textures)\n",
                            gGsFrame, (double)gDrawTexPageHashNs / 1e6,
                            gDrawTexPageHashCalls, gDrawTexPageHashPages,
                            (unsigned long long)gGsPageHashCacheHits, (unsigned long long)gGsPageHashCacheMisses,
                            gDrawTexPageFastHits,
                            (double)gDrawTexClutHashNs / 1e6, gDrawTexClutHits, gDrawTexClutMisses,
                            gDrawTexClutCollisions,
                            (double)gDrawTexBucketNs / 1e6, gDrawTexBucketLookups, gDrawTexBucketHits,
                            gDrawTexBucketMisses, gDrawTexBucketProbes, gDrawTexBucketMaxProbes,
                            (double)gDrawTexBuildNs / 1e6, (double)gDrawTexDecodeNs / 1e6,
                            (double)gDrawTexCreateNs / 1e6, (double)gDrawTexUploadNs / 1e6, gDrawNewTex);
                }
                fprintf(stderr, "draw-vu: frame %u: VU0 draw_state %.2f ms (of VU programs %.2f ms); %u state calls, %u merged, %u strip merge candidates, %u same-state/different-uniform; %u total draws, %u indices, %u uniform blocks\n",
                        gGsFrame, (double)gDrawVuStateNs / 1e6, (double)gDrawVuNs / 1e6, gDrawVuStateCalls, gDrawVuStateSame, gDrawVuStripMergeCandidates, gDrawVuSameStateDifferentUniform, gsDrawCount, gsVuIdxCount, gsVuUniCount);
                {
                    extern unsigned gDrawVuLayerDraws[8], gDrawVuLayerVerts[8];
                    fprintf(stderr, "draw-vu-layers: frame %u: recorded VU0 draws/vertices by layer (1 shading, 2 DATE, 4 debris, 6 rim, others as the game sends): 0:%u/%u 1:%u/%u 2:%u/%u 3:%u/%u 4:%u/%u 5:%u/%u 6:%u/%u 7:%u/%u\n", gGsFrame,
                            gDrawVuLayerDraws[0], gDrawVuLayerVerts[0], gDrawVuLayerDraws[1], gDrawVuLayerVerts[1], gDrawVuLayerDraws[2], gDrawVuLayerVerts[2],
                            gDrawVuLayerDraws[3], gDrawVuLayerVerts[3], gDrawVuLayerDraws[4], gDrawVuLayerVerts[4], gDrawVuLayerDraws[5], gDrawVuLayerVerts[5],
                            gDrawVuLayerDraws[6], gDrawVuLayerVerts[6], gDrawVuLayerDraws[7], gDrawVuLayerVerts[7]);
                }
                fprintf(stderr, "draw-vu-prep: frame %u: VU0 uniform %.2f ms, geometry/index %.2f ms, record/merge %.2f ms (state %.2f ms; diagnostic timers)\n",
                        gGsFrame, (double)gDrawVuUniformNs / 1e6, (double)gDrawVuIndexNs / 1e6,
                        (double)gDrawVuRecordNs / 1e6, (double)gDrawVuStateNs / 1e6);
                fprintf(stderr, "draw-vu4: frame %u: %u strips, %u merged, %llu triangle-list indices avoided\n",
                        gGsFrame, gDrawVu4Strips, gDrawVu4Merged, (unsigned long long)gDrawVu4IndicesAvoided);
                fprintf(stderr, "draw-vu4-prep: frame %u: state %.2f ms, uniform %.2f ms, record/merge %.2f ms (%u state calls; diagnostic timers)\n",
                        gGsFrame, (double)gDrawVu4StateNs / 1e6, (double)gDrawVu4UniformNs / 1e6,
                        (double)gDrawVu4RecordNs / 1e6, gDrawVu4StateCalls);
                fprintf(stderr, "upload-detail: frame %u items %d bytes %u KB; acquire %.2f ms, begin %.2f, geom-map %.2f, geom-memcpy %.2f, geom-unmap %.2f, geom-enqueue %.2f, geom-total %.2f, transfer-create %.2f, map %.2f, memcpy %.2f, enqueue %.2f, unmap %.2f, framebuffer %.2f, end-copy %.2f ms\n",
                        gGsFrame, uploadItems, uploadBytes / 1024,
                        (double)uploadDetail[0] / 1e6, (double)uploadDetail[1] / 1e6,
                        (double)uploadDetail[9] / 1e6, (double)uploadDetail[10] / 1e6,
                        (double)uploadDetail[11] / 1e6, (double)uploadDetail[12] / 1e6,
                        (double)uploadDetail[13] / 1e6, (double)uploadDetail[2] / 1e6,
                        (double)uploadDetail[3] / 1e6, (double)uploadDetail[4] / 1e6,
                        (double)uploadDetail[5] / 1e6, (double)uploadDetail[6] / 1e6,
                        (double)uploadDetail[7] / 1e6, (double)uploadDetail[8] / 1e6);
            }
        }
    }
    {   /* spare images for coming bursts, when this picture left time (the drawing from its list's start) */
        extern uint64_t gDrawStartNs;
        pool_refill(gDrawStartNs != 0 ? gpu_now() - gDrawStartNs : ~0ull);
        targets_refill(gDrawStartNs != 0 ? gpu_now() - gDrawStartNs : ~0ull); /* (and spare render targets) */
        {   /* Report after refill so these counters are not cleared at the next list start. */
            extern int gDrawLogged;
            extern unsigned gDrawPoolRequests, gDrawPoolEligible, gDrawPoolHits, gDrawPoolMisses;
            extern unsigned gDrawPoolOff, gDrawPoolFormat, gDrawPoolLevels, gDrawPoolSize, gDrawPoolDimensions, gDrawPoolTableFull;
            extern unsigned gDrawPoolRefillCalls, gDrawPoolRefillMade, gDrawPoolRefillDisabled, gDrawPoolRefillBusy;
            extern unsigned gDrawPoolRefillBudget, gDrawPoolRefillMemory, gDrawPoolRefillFailed;
            extern uint64_t gDrawPoolRefillNs;
            if (gDrawLogged) {
                int poolIndex;
                fprintf(stderr, "draw-tex-pool: frame %u: requests %u eligible %u hits %u misses %u; excluded off %u format %u levels %u size %u dimensions %u table-full %u; refill calls %u made %u skipped disabled %u busy %u time-budget %u memory-cap %u failed %u; refill %.3f ms\n",
                        gGsFrame, gDrawPoolRequests, gDrawPoolEligible, gDrawPoolHits, gDrawPoolMisses,
                        gDrawPoolOff, gDrawPoolFormat, gDrawPoolLevels, gDrawPoolSize, gDrawPoolDimensions, gDrawPoolTableFull,
                        gDrawPoolRefillCalls, gDrawPoolRefillMade, gDrawPoolRefillDisabled, gDrawPoolRefillBusy,
                        gDrawPoolRefillBudget, gDrawPoolRefillMemory, gDrawPoolRefillFailed, (double)gDrawPoolRefillNs / 1e6);
                for (poolIndex = 0; poolIndex < sPoolCount; poolIndex++) {
                    if (sPool[poolIndex].listGs + sPool[poolIndex].listClut + sPool[poolIndex].listPack +
                        sPool[poolIndex].listOther + sPool[poolIndex].listMade != 0) {
                        fprintf(stderr, "draw-tex-pool-size: frame %u: %ux%u gs %u clut %u pack %u other %u hits %u misses %u made %u reserve %d/%d demand %u/256\n",
                                gGsFrame, sPool[poolIndex].w, sPool[poolIndex].h, sPool[poolIndex].listGs,
                                sPool[poolIndex].listClut, sPool[poolIndex].listPack, sPool[poolIndex].listOther,
                                sPool[poolIndex].listHits, sPool[poolIndex].listMisses, sPool[poolIndex].listMade,
                                sPool[poolIndex].count, sPool[poolIndex].want, sPool[poolIndex].demandQ8);
                    }
                }
            }
        }
    }
    {   /* BT3_GS_VERBOSE: once a second, where the end of the frame spends its time */
        static uint64_t sum[5];
        static int count;
        sum[0] += sEndT[1] - sEndT[0];
        sum[1] += sEndT[2] - sEndT[1];
        sum[2] += sEndT[3] - sEndT[2];
        sum[3] += sEndT[4] - sEndT[3];
        sum[4] += sEndT[5] - sEndT[4];
        if (++count == 60) {
            if (GS_VERBOSE_ENABLED) {
                fprintf(stderr, "time:   of ending the frame: uploads %.2f ms, issuing the draws %.2f, waiting for the screen's buffer %.2f, "
                                "showing %.2f, handing over to the driver %.2f\n",
                        (double)sum[0] / 60e6, (double)sum[1] / 60e6, (double)sum[2] / 60e6, (double)sum[3] / 60e6, (double)sum[4] / 60e6);
            }
            count = 0;
            memset(sum, 0, sizeof(sum));
        }
    }
    {   /* Average state-change counts over 30 frames; cheap counters, no per-draw logging. */
        int k;
        for (k = 0; k < 11; k++) { statSum[k] += stat[k]; }
        if (++statFrames == 30) {
            if (GS_VERBOSE_ENABLED) {
                fprintf(stderr, "natives: avg/30f: 1:%llu 2:%llu 3:%llu 4:%llu(aux copies) 5:%llu(date copies) 6:%llu pictures:%llu, date copies skipped %llu (%llu of them for the area only)\n",
                        sNatSum[1] / 30, sNatSum[2] / 30, sNatSum[3] / 30, sNatSum[4] / 30, sNatSum[5] / 30, sNatSum[6] / 30, sNatSum[7] / 30, sDateSkipped / 30, sDateSkippedArea / 30);
                if (sFillClasses != 0) { /* the five classes with most scissor area, per frame */
                    unsigned used[5] = {0}, r, c;
                    double tot = 0.0;
                    for (c = 0; c < sFillClasses; c++) { tot += sFillPx[c]; }
                    for (r = 0; r < 5; r++) {
                        int best = -1;
                        for (c = 0; c < sFillClasses; c++) {
                            unsigned q, taken = 0;
                            for (q = 0; q < r; q++) { if (used[q] == c) { taken = 1; } }
                            if (!taken && (best < 0 || sFillPx[c] > sFillPx[best])) { best = (int)c; }
                        }
                        if (best < 0) { break; }
                        used[r] = (unsigned)best;
                        fprintf(stderr, "gpu-fill: class %u: blend %03x depth %u/%u mask %x %s%s%s: %.2f MP/frame of %.2f, %u draws/frame (%u of them over 40%% of the picture)\n",
                                r + 1, sFillKey[best] & 0x3FFu, (sFillKey[best] >> 10) & 3u, (sFillKey[best] >> 12) & 1u,
                                (sFillKey[best] >> 16) & 15u, (sFillKey[best] & 0x100000u) ? "vu " : "gs ",
                                (sFillKey[best] & 0x200000u) ? "reads-buffer " : "", (sFillKey[best] & 0x400000u) ? "main" : "work",
                                sFillPx[best] / 30.0 / 1e6, tot / 30.0 / 1e6, sFillN[best] / 30, sFillBig[best] / 30);
                    }
                    sFillClasses = 0;
                }
                if (sPlainClasses != 0) { /* the plain draws (2D, HUD, text, sprites, shadows) by what they are: five largest by box area */
                    unsigned used[6] = {0}, r, c;
                    static const char *const sizes[4] = {"<2%", "2-8%", "8-25%", ">25%"};
                    static const char *const srcs[3] = {"untextured", "GS memory", "frame buffer"};
                    for (r = 0; r < 6; r++) {
                        int best = -1;
                        for (c = 0; c < sPlainClasses; c++) {
                            unsigned q, taken = 0;
                            for (q = 0; q < r; q++) { if (used[q] == c) { taken = 1; } }
                            if (!taken && (best < 0 || sPlainShare[c] > sPlainShare[best])) { best = (int)c; }
                        }
                        if (best < 0) { break; }
                        used[r] = (unsigned)best;
                        fprintf(stderr, "gpu-plain: class %u: key %05x, %s, boxes %s: %.1f draws/frame, %.2f pictures of box area/frame\n",
                                r + 1, sPlainKey[best], srcs[sPlainSrc[best]], sizes[sPlainBucket[best]],
                                (double)sPlainN[best] / 30.0, sPlainShare[best] / 30.0);
                    }
                    sPlainClasses = 0;
                }
                fprintf(stderr, "vk-state: avg/30f: vertex %llu, vu-uniform %llu, pipeline %llu, texture %llu, fu-uniform %llu, blend %llu, scissor %llu, draws %llu, date-sampler %llu, passes %llu, target-switches %llu; pipe-cache hit %llu miss %llu, backend hit %llu miss %llu checks %llu\n",
                        (unsigned long long)statSum[0] / 30, (unsigned long long)statSum[1] / 30,
                        (unsigned long long)statSum[2] / 30, (unsigned long long)statSum[3] / 30,
                        (unsigned long long)statSum[4] / 30, (unsigned long long)statSum[5] / 30,
                        (unsigned long long)statSum[6] / 30, (unsigned long long)statSum[7] / 30,
                        (unsigned long long)statSum[8] / 30, (unsigned long long)statSum[9] / 30,
                        (unsigned long long)statSum[10] / 30,
                        (unsigned long long)gPipeCacheHits / 30, (unsigned long long)gPipeCacheMisses / 30,
                        (unsigned long long)gPipeBackendHits / 30, (unsigned long long)gPipeBackendMisses / 30,
                        (unsigned long long)gPipeLinearChecks / 30);
            }
            if ((GS_VERBOSE_ENABLED || mobile_profile_on()) && sPresentThread != NULL) {
                unsigned n = sPresentFrames != 0 ? sPresentFrames : 1;
                fprintf(stderr, "present-thread: avg/30f: submit+present in the thread %.2f ms a frame, this thread waited for it %.2f ms a frame\n",
                        (double)sPresentSubmitNs / n / 1e6, (double)sPresentFlushNs / 30 / 1e6);
                sPresentSubmitNs = sPresentFlushNs = 0;
                sPresentFrames = 0;
            }
            if (GS_VERBOSE_ENABLED) {
                /* what the main passes ask of the memory, per frame: loads and stores of colour + aux + depth (9 bytes a pixel) */
                {   /* why the passes were opened and between which targets (fbp = the GS frame buffer address of each) */
                    int r, a, b, ba = -1, bb = -1;
                    unsigned long long bestN;
                    char list[320];
                    size_t len = 0;

                    list[0] = 0;
                    for (r = 0; r < 6; r++) {
                        bestN = 0;
                        for (a = 0; a < MAX_TARGETS; a++) {
                            for (b = 0; b < MAX_TARGETS; b++) {
                                if (sPassPair[a][b] > bestN) { bestN = sPassPair[a][b]; ba = a; bb = b; }
                            }
                        }
                        if (bestN == 0) { break; }
                        len += (size_t)snprintf(list + len, sizeof(list) - len, " %u->%u:%llu(%dx%d)", (unsigned)gsTargets[ba].fbp,
                                                (unsigned)gsTargets[bb].fbp, bestN / 30, areaW[bb], areaH[bb]);
                        sPassPair[ba][bb] = 0;
                        if (len >= sizeof(list) - 24) { break; }
                    }
                    fprintf(stderr, "gpu-pass-causes: avg/30f: first %llu, after a native operation %llu, shadow batch %llu, target change %llu; busiest fbp->fbp:%s\n",
                            sPassCause[0] / 30, sPassCause[1] / 30, sPassCause[2] / 30, sPassCause[3] / 30, list);
                    memset(sPassCause, 0, sizeof(sPassCause));
                    memset(sPassPair, 0, sizeof(sPassPair));
                }
                fprintf(stderr, "gpu-passes: avg/30f: clear %llu passes (%.1f MP), load %llu (%.1f MP), load in a render area %llu (%.1f MP); about %.0f MB stored and %.0f MB loaded a frame\n",
                        sPassN[0] / 30, (double)sPassPixels[0] / 30e6, sPassN[1] / 30, (double)sPassPixels[1] / 30e6,
                        sPassN[2] / 30, (double)sPassPixels[2] / 30e6,
                        (double)(sPassPixels[0] + sPassPixels[1] + sPassPixels[2]) * 9.0 / 30e6,
                        (double)(sPassPixels[1] + sPassPixels[2]) * 9.0 / 30e6);
            }
            if (depth_discard_on() || clear_area_on()) {
                fprintf(stderr, "gpu-options: avg/30f: %u passes without the depth store, %u clears in an area\n", sDiscardN / 30, sClearAreaN / 30);
            }
            sDiscardN = sClearAreaN = 0;
            memset(sPassN, 0, sizeof(sPassN));
            memset(sPassPixels, 0, sizeof(sPassPixels));
            gPipeCacheHits = gPipeCacheMisses = 0;
            gPipeBackendHits = gPipeBackendMisses = gPipeLinearChecks = 0;
            memset(statSum, 0, sizeof(statSum));
            statFrames = 0;
            memset(sNatSum, 0, sizeof(sNatSum));
            sDateSkipped = sDateSkippedArea = 0;
        }
    }
    /* BT3_SHOT=<n>: every n frames, read the shown buffer back and write port/build/shots/gpu_NNNNN.ppm */
    {
        static int every = -1;
        if (every < 0) {
            every = getenv("BT3_SHOT") != NULL ? atoi(getenv("BT3_SHOT")) : 0;
        }
        {   /* BT3_SHOT_VBLANK=<n>: one screenshot at the first frame shown at or after that vertical blank (the
                clock of the headless traces, so a console save state's tick can be matched) */
            extern unsigned gPortVBlanks;
            static int done;
            if (!done && getenv("BT3_SHOT_VBLANK") != NULL && gPortVBlanks >= (unsigned)atoi(getenv("BT3_SHOT_VBLANK"))) {
                done = 1;
                every = 1;
                fprintf(stderr, "bt3: screenshot at vertical blank %u = frame %u\n", gPortVBlanks, gGsFrame);
            } else if (getenv("BT3_SHOT_VBLANK") != NULL) {
                every = 0;
            }
        }
        /* BT3_SHOT_FROM / BT3_SHOT_TO limit the frames */
        if (every > 0 && gGsFrame % (unsigned)every == 0 && best >= 0 && gsTargets[best].cleared &&
            (getenv("BT3_SHOT_FROM") == NULL || (int)gGsFrame >= atoi(getenv("BT3_SHOT_FROM"))) &&
            (getenv("BT3_SHOT_TO") == NULL || (int)gGsFrame <= atoi(getenv("BT3_SHOT_TO")))) {
            SDL_GPUTransferBuffer *tb;
            SDL_GPUTextureRegion src;
            SDL_GPUTextureTransferInfo dst;
            SDL_GPUCommandBuffer *c2;
            SDL_GPUCopyPass *cp;
            SDL_GPUFence *fence;
            Uint32 w = 512 * SCALE, h = 448 * SCALE, x, y;
            uint64_t required = (uint64_t)w * h * 4u;
/*
 * Graphics Synthesizer, Vulkan back end (SDL3 GPU API: Vulkan on Linux and Android, Direct3D 12 / Metal elsewhere).
 *
 * gs_draw.c still records the frame (every primitive as a GsDraw, the vertices, the decoded textures); this
 * file owns the GPU objects and at the end of the frame uploads what is new, replays the recorded list on
 * the GPU, presents it, draws the settings window over it and writes the screenshots.
 *   render targets   one per GS frame-buffer address in use, GS_W x GS_H GS pixels at SCALE times the PS2's
 *                    resolution, each with its own depth buffer; the colour / aux / depth attachments of
 *                    gsTargets[i] live in sTgCol / sTgAux / sTgDep[i]
 *   textures         made from what gs_draw.c decoded, uploaded in the copy pass of the frame that needed them
 *   blending         the key gs_draw.c built out of the GS alpha register (bits 0..8) back into SDL blend
 *                    factors; the rest of the key (depth, topology, write mask, vertices) is in the same
 *                    pipeline creation call
 *   alpha            1.0 = 0x80, so that "source alpha" blending needs no extra scaling
 * Not handled yet: a target sampled while it is being drawn to, region clamp / repeat, destination-alpha tests,
 * frame-buffer masks, 16-bit targets' precision.
 */
#include <pthread.h>
#include "../port_thread.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "gs_internal.h"
#include "gs_draw.h"
#include "shaders.h" /* generated: kGsVertSpv, kGsFragSpv */
#include "ui.h"
#include "core_runtime.h"

#define GS_VERBOSE_ENABLED 1

extern int Port_Setting(const char *name, int def); /* plat_settings.c: the saved settings */
extern int Port_AspectMilli(void);

/* CPU scratch for pass merging; released by Android transient-memory trim. */
static GsDraw *sPassMergeTmp;
static signed char *sPassMergeReads;
static uint8_t *sPassMergeDone;
static uint32_t sPassMergeCapacity;

static SDL_Window *sWindow; /* the shared window (GsDraw_WindowCreate) */
static SDL_GPUDevice *sDev;
/* SDL wait APIs report device/driver failures through their bool result and thread-local error. */
static int gpu_wait_idle_checked(const char *where) {
    SDL_ClearError();
    if (!SDL_WaitForGPUIdle(sDev)) {
        const char *error = SDL_GetError();
        fprintf(stderr, "bt3: gpu-wait-idle-failed path=%s error=%s\n",
                where != NULL ? where : "unknown",
                error != NULL && error[0] != '\0' ? error : "(no SDL error)");
        return 0;
    }
    return 1;
}

static int gpu_wait_fences_checked(SDL_GPUFence *const *fences, Uint32 count, const char *where) {
    SDL_ClearError();
    if (!SDL_WaitForGPUFences(sDev, true, fences, count)) {
        const char *error = SDL_GetError();
        fprintf(stderr, "bt3: gpu-wait-fence-failed path=%s count=%u error=%s\n",
                where != NULL ? where : "unknown", count,
                error != NULL && error[0] != '\0' ? error : "(no SDL error)");
        return 0;
    }
    return 1;
}


static int sWindowClaimed;
/* The present thread submits a command buffer while the render thread acquires and begins others from the same pools;
   the Vulkan spec wants a pool externally synchronised there. Mali tolerates it; the Adreno driver crashed in it
   (SIGSEGV in vkBeginCommandBuffer, SIGABRT in vkEndCommandBuffer), so only Mali gets the thread. */
static int sPresentAllowed;
static SDL_GPUTextureFormat sDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
static int sShadowStencil;
static SDL_GPUShader *sFsAny; /* gs.frag with depth_any: used for every pipeline once the driver has refused gs.frag */
static int sUseFsAny;
static SDL_GPUShader *sVs, *sFs, *sFsNz, *sFsWb; /* (Nz: gs.frag without its depth output, key bit 23; Wb: and with the glow chain's sampling, bit 25) */
static SDL_GPUBuffer *sVbuf;
static Uint32 sVbufCapacity;
/* One mapped upload buffer for the three geometry streams; offsets keep their regions independent. */
static SDL_GPUTransferBuffer *sGeomXfer;
static Uint32 sGeomXferSize;
#define GS_GEOM_XFER_MIN (1u << 20)
/* Staging for decoded texture levels; grows only before acquiring the frame command buffer. */
static SDL_GPUTransferBuffer *sTexUploadXfer;
static Uint32 sTexUploadXferSize;
#define GS_TEX_XFER_MIN (1u << 20)
static SDL_GPUTransferBuffer *sReadbackXfer;
static Uint32 sReadbackXferSize;
/* StoreImage reads on the game thread; Android's trim callback releases on the renderer thread. */
static pthread_mutex_t sReadbackLock = PTHREAD_MUTEX_INITIALIZER;
/* Dedicated to render-thread diagnostic screenshots; never shared with game-thread target reads. */
static SDL_GPUTransferBuffer *sShotXfer;
static Uint32 sShotXferSize;
static SDL_GPUSampler *sSamplers[16]; /* bit 0 filtered, bit 1 / 2 clamped in u / v, bit 3 with the smaller copies (mip levels) */
static SDL_GPUTexture *sWhite;
static SDL_GPUGraphicsPipeline *sOutlinePipe, *sKeyPipe;
/* A script mod's look pass (native effect 6, shaders/grade.frag; gs_draw.c grade_add): its pipeline and the copy of
   the picture it reads, and the scene's average colour followed slowly (avg.frag) for its colour balance. */
static SDL_GPUGraphicsPipeline *sGradePipe, *sAvgPipe;
static SDL_GPUTexture *sGradeCopy, *sBalance; /* (the copy has mipmaps; sBalance: 1 x 1) */
static SDL_GPUSampler *sGradeSampler;         /* linear, between mipmaps too */
static Uint32 sGradeW, sGradeH, sGradeLevels;
static int sBalanceFresh = 1;
static SDL_GPUTexture *sFbTex[2]; /* pictures uploaded into the two display buffers (movies) */
static SDL_GPUTransferBuffer *sFbXfer[2]; /* reusable upload buffers for movie frames */
static unsigned sFbUploadFailures[2], sFbUploadFrames[2];

static void fb_upload_failed(int index, const char *stage) {
    unsigned n = ++sFbUploadFailures[index];
    if (n <= 8 || (n % 64u) == 0) {
        fprintf(stderr, "[media][gpu] movie framebuffer upload failed buffer=%d stage=%s failures=%u frame=%u error=%s\n",
                index, stage, n, gGsFrame, SDL_GetError());
    }
}
static SDL_GPUShader *sFxVs, *sDclutFs;
static SDL_GPUTexture *sDateCopy; /* the alpha bytes as they were before a run of draws that test them (TEST.DATE) */
static SDL_GPUTexture *sAuxCopy;  /* the alpha bytes, copied so that a pass can read them while it writes them */
static SDL_GPUTexture *sFeedbackCopy; /* full-size colour snapshot for ordered self-feedback draws */
/* The attachments of gsTargets[i]: what the shared table holds is GS state only, this is the GPU side of it. */
static SDL_GPUTexture *sTgCol[MAX_TARGETS], *sTgAux[MAX_TARGETS], *sTgDep[MAX_TARGETS];
static SDL_GPUBuffer *sVuVbuf;
static SDL_GPUBuffer *sVuIbuf;          /* gsVuIdx */
static Uint32 sVuVbufCapacity, sVuIbufCapacity;
static Uint32 sVuUniformCapacity[3];
#define GS_GEOM_VERT_MIN 4096u
#define GS_GEOM_VU_VERT_MIN 4096u
#define GS_GEOM_VU_IDX_MIN 8192u
#define GS_GEOM_UNIFORM_MIN 128u
static SDL_GPUShader *sVu0Vs, *sVu4Vs, *sVu6Vs; /* original UBO path, kept as fallback */
static SDL_GPUShader *sVu0SsboVs, *sVu4SsboVs, *sVu6SsboVs;
static SDL_GPUBuffer *sVuUniformBuf[3], *sVuIndexVbuf;
static unsigned sVuUniformSlot;
static int sVuStorageOn;
static int sVuIndexUploaded;
static int sForce32BitVuIndices; /* optional CPU-side index-conversion trade-off; off by default */
static int sVuIndex16; /* this frame's VU vertices fit in 16-bit indices */
static uint32_t sVuUniformIndices[MAX_VU_UNIFORMS];

typedef struct Pipe {
    uint32_t key;
    SDL_GPUGraphicsPipeline *p;
    int noAux; /* 1 + the index of the same pipeline without the alpha byte (key bit 26), 0 = not looked up yet */
} Pipe;
#define PIPE_CACHE_CAPACITY 1024
/* Leave one quarter of the runtime cache available for combinations first seen this run.
   The persisted set is a rolling window, so frequently used recent pipelines remain warm. */
#define PIPE_PRELOAD_LIMIT 768
static Pipe sPipes[PIPE_CACHE_CAPACITY];
static int sPipeCount;
/* Pipeline keys are looked up for every recorded draw. Keep a 2x open-addressed index so
   the hot path does not scan the whole pipeline array on every draw. */
#define PIPE_HASH_SIZE 2048u
static uint16_t sPipeHash[PIPE_HASH_SIZE]; /* pipeline index + 1; zero means empty */
static uint32_t sPipeKeysPending[PIPE_CACHE_CAPACITY];
static int sPipeKeysPendingCount;
static const char *pipeline_file(void);
uint64_t gPipeCacheHits, gPipeCacheMisses;
uint64_t gPipeLinearChecks, gPipeBackendHits, gPipeBackendMisses;

/* Keep only the most recently used distinct keys. Moving duplicates to the end makes
   the bounded file a rolling history rather than permanently favoring old entries. */
static void pipeline_key_remember(uint32_t *keys, int *count, int limit, uint32_t key) {
    int i;
    for (i = 0; i < *count; i++) {
        if (keys[i] == key) {
            if (i + 1 < *count) {
                memmove(&keys[i], &keys[i + 1], (size_t)(*count - i - 1) * sizeof(*keys));
            }
            (*count)--;
            break;
        }
    }
    if (*count == limit) {
        memmove(keys, keys + 1, (size_t)(limit - 1) * sizeof(*keys));
        (*count)--;
    }
    keys[(*count)++] = key;
}

/* Replace the cache file atomically; on failure the previous file remains intact. */
static int pipelines_write_keys(const uint32_t *keys, int count) {
    const char *path = pipeline_file();
    size_t n = strlen(path);
    char *tmp;
    FILE *f;
    int i, ok = 1;
    if (n > SIZE_MAX - 5) return 0;
    tmp = malloc(n + 5);
    if (tmp == NULL) return 0;
    snprintf(tmp, n + 5, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (f == NULL) {
        free(tmp);
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (fprintf(f, "%08x\n", keys[i]) < 0) { ok = 0; break; }
    }
    if (fclose(f) != 0) ok = 0;
    if (ok && rename(tmp, path) == 0) {
        free(tmp);
        return 1;
    }
    remove(tmp);
    free(tmp);
    return 0;
}

/* Persist newly discovered keys as a bounded, deduplicated rolling set. */
static void pipelines_save_pending(void) {
    uint32_t keys[PIPE_PRELOAD_LIMIT];
    FILE *f;
    unsigned key;
    int count = 0, i;
    if (sPipeKeysPendingCount == 0) return;
    f = fopen(pipeline_file(), "r");
    if (f != NULL) {
        while (fscanf(f, "%x", &key) == 1) {
            if ((key & ~0x7FF7FFFu) == 0) {
                pipeline_key_remember(keys, &count, PIPE_PRELOAD_LIMIT, key);
            }
        }
        fclose(f);
    }
    for (i = 0; i < sPipeKeysPendingCount; i++) {
        pipeline_key_remember(keys, &count, PIPE_PRELOAD_LIMIT, sPipeKeysPending[i]);
    }
    if (pipelines_write_keys(keys, count)) sPipeKeysPendingCount = 0;
}

/* textures created this frame, to upload in the copy pass */
#define MAX_PENDING 4096
static struct { SDL_GPUTexture *tex; uint32_t w, h; uint32_t *px; uint32_t bytes, level; int owns; /* bytes 0: w * h * 4 */ } sPending[MAX_PENDING];
static int sPendingCount;

static uint64_t gpu_now(void) { return SDL_GetTicksNS(); }

static int mobile_profile_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BT3_MOBILE_PROFILE");
        on = e == NULL || atoi(e) != 0;
    }
    return on;
}

/* Classify only from the device/driver strings supplied by SDL. Unknown stays unknown. */
static int gpu_text_has_ci(const char *text, const char *needle) {
    const unsigned char *p, *q;
    if (text == NULL || needle == NULL || *needle == '\0') return 0;
    for (p = (const unsigned char *)text; *p; ++p) {
        for (q = (const unsigned char *)needle; *q; ++q) {
            unsigned char a = p[q - (const unsigned char *)needle];
            if (a == 0 || SDL_tolower(a) != SDL_tolower(*q)) break;
        }
        if (*q == 0) return 1;
    }
    return 0;
}
static const char *gpu_family_name(const char *name, const char *driver, const char *info) {
    if (gpu_text_has_ci(name,"adreno") || gpu_text_has_ci(driver,"adreno") || gpu_text_has_ci(info,"adreno")) return "Qualcomm Adreno";
    if (gpu_text_has_ci(name,"mali") || gpu_text_has_ci(driver,"mali") || gpu_text_has_ci(info,"mali")) return "ARM Mali";
    if (gpu_text_has_ci(name,"xclipse") || gpu_text_has_ci(driver,"xclipse") || gpu_text_has_ci(info,"xclipse")) return "AMD Xclipse";
    if (gpu_text_has_ci(name,"amd") || gpu_text_has_ci(driver,"amd") || gpu_text_has_ci(info,"amd")) return "AMD (family unspecified)";
    if (gpu_text_has_ci(name,"qualcomm") || gpu_text_has_ci(driver,"qualcomm") || gpu_text_has_ci(info,"qualcomm")) return "Qualcomm (family unspecified)";
    if (gpu_text_has_ci(name,"arm") || gpu_text_has_ci(driver,"arm") || gpu_text_has_ci(info,"arm")) return "ARM (family unspecified)";
    return "unknown";
}

/* Per-upload clock reads are diagnostic only; keep them out of the normal frame path. */
static void present_flush(void); /* (the present thread, below) */

/* Geometry staging is sized to the current frame, not to every hard-limit maximum.
   Replacements happen only at a frame boundary or after the Android trim path has idled the GPU. */
static int geom_xfer_resize(Uint32 wanted) {
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_GPUTransferBuffer *next;
    Uint32 capacity = GS_GEOM_XFER_MIN;
    if (wanted < GS_GEOM_XFER_MIN) wanted = GS_GEOM_XFER_MIN;
    while (capacity < wanted && capacity <= 0x7FFFFFFFu) capacity <<= 1;
    if (capacity < wanted) return 0;
    if (sGeomXfer != NULL && capacity == sGeomXferSize) return 1;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    ti.size = capacity;
    next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    if (next == NULL && sGeomXfer != NULL) {
        /* Under memory pressure, avoid requiring old + new staging allocations at once. */
        present_flush();
        gpu_wait_idle_checked("gpu-idle");
        SDL_ReleaseGPUTransferBuffer(sDev, sGeomXfer);
        sGeomXfer = NULL;
        sGeomXferSize = 0;
        next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    }
    if (next == NULL) return 0;
    /* The old transfer buffer may still be referenced by a submitted copy command. */
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (sGeomXfer != NULL) SDL_ReleaseGPUTransferBuffer(sDev, sGeomXfer);
    sGeomXfer = next;
    sGeomXferSize = capacity;
    return 1;
}

static int geom_gpu_buffer_ensure(SDL_GPUBuffer **buffer, Uint32 *capacity, Uint32 wanted,
                                  Uint32 minimum, Uint32 maximum, SDL_GPUBufferUsageFlags usage, int force) {
    SDL_GPUBufferCreateInfo bi;
    SDL_GPUBuffer *next;
    Uint32 target = minimum;
    if (wanted > maximum) return 0;
    if (wanted < minimum) wanted = minimum;
    while (target < wanted && target <= 0x7FFFFFFFu) target <<= 1;
    if (target < wanted || target > maximum) target = maximum;
    if (!force && *buffer != NULL && *capacity >= wanted) return 1;
    SDL_zero(bi);
    bi.usage = usage;
    bi.size = target;
    next = SDL_CreateGPUBuffer(sDev, &bi);
    if (next == NULL) return 0;
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (*buffer != NULL) SDL_ReleaseGPUBuffer(sDev, *buffer);
    *buffer = next;
    *capacity = target;
    return 1;
}

static int geom_gpu_buffers_ensure(uint32_t verts, uint32_t vuVerts, uint32_t vuIndices, uint32_t uniforms) {
    struct GeomBufferGrowth {
        SDL_GPUBuffer **buffer;
        Uint32 *capacity;
        Uint32 wanted, minimum, maximum, target;
        SDL_GPUBufferUsageFlags usage;
        SDL_GPUBuffer *next;
    } growth[6];
    const Uint32 vuIndexSize = sVuIndex16 ? (Uint32)sizeof(uint16_t) : (Uint32)sizeof(uint32_t);
    int count = 3, i, staged = 1;

    growth[0] = (struct GeomBufferGrowth){ &sVbuf, &sVbufCapacity,
        verts * (Uint32)sizeof(Vtx), GS_GEOM_VERT_MIN * (Uint32)sizeof(Vtx),
        MAX_VERTS * (Uint32)sizeof(Vtx), 0, SDL_GPU_BUFFERUSAGE_VERTEX, NULL };
    growth[1] = (struct GeomBufferGrowth){ &sVuVbuf, &sVuVbufCapacity,
        vuVerts * 48u, GS_GEOM_VU_VERT_MIN * 48u, MAX_VU_VERTS * 48u,
        0, SDL_GPU_BUFFERUSAGE_VERTEX, NULL };
    growth[2] = (struct GeomBufferGrowth){ &sVuIbuf, &sVuIbufCapacity,
        vuIndices * vuIndexSize, GS_GEOM_VU_IDX_MIN * vuIndexSize,
        MAX_VU_IDX * (Uint32)sizeof(uint32_t), 0, SDL_GPU_BUFFERUSAGE_INDEX, NULL };
    if (sVuStorageOn) {
        for (i = 0; i < 3; i++) {
            growth[count++] = (struct GeomBufferGrowth){ &sVuUniformBuf[i], &sVuUniformCapacity[i],
                uniforms * (Uint32)sizeof(Vu0Uniform), GS_GEOM_UNIFORM_MIN * (Uint32)sizeof(Vu0Uniform),
                MAX_VU_UNIFORMS * (Uint32)sizeof(Vu0Uniform), 0,
                SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, NULL };
        }
    }

    /* Stage every required replacement while the current frame's buffers remain intact.
       A successful batch needs only one drain of the present queue and one GPU-idle wait. */
    for (i = 0; i < count; i++) {
        SDL_GPUBufferCreateInfo bi;
        Uint32 wanted = growth[i].wanted < growth[i].minimum ? growth[i].minimum : growth[i].wanted;
        Uint32 target = growth[i].minimum;
        if (wanted > growth[i].maximum) { staged = 0; break; }
        while (target < wanted && target <= 0x7FFFFFFFu) target <<= 1;
        if (target < wanted || target > growth[i].maximum) target = growth[i].maximum;
        growth[i].target = target;
        if (growth[i].buffer != NULL && *growth[i].buffer != NULL &&
            *growth[i].capacity >= wanted) continue;
        SDL_zero(bi);
        bi.usage = growth[i].usage;
        bi.size = target;
        growth[i].next = SDL_CreateGPUBuffer(sDev, &bi);
        if (growth[i].next == NULL) { staged = 0; break; }
    }

    if (staged) {
        int changed = 0;
        for (i = 0; i < count; i++) {
            if (growth[i].next != NULL) { changed = 1; break; }
        }
        if (changed) {
            present_flush();
            gpu_wait_idle_checked("gpu-idle");
            for (i = 0; i < count; i++) {
                if (growth[i].next == NULL) continue;
                if (*growth[i].buffer != NULL) SDL_ReleaseGPUBuffer(sDev, *growth[i].buffer);
                *growth[i].buffer = growth[i].next;
                *growth[i].capacity = growth[i].target;
                growth[i].next = NULL;
            }
        }
        return 1;
    }

    /* A batch can temporarily need old + new memory for several streams. If that
       exceeds the device budget, discard staged objects and retain the original
       one-at-a-time replacement path, which can retire each old buffer before retrying. */
    for (i = 0; i < count; i++) {
        if (growth[i].next != NULL) {
            SDL_ReleaseGPUBuffer(sDev, growth[i].next);
            growth[i].next = NULL;
        }
    }
    {
        int ok = 1;
        if (!geom_gpu_buffer_ensure(&sVbuf, &sVbufCapacity, verts * (Uint32)sizeof(Vtx),
            GS_GEOM_VERT_MIN * (Uint32)sizeof(Vtx), MAX_VERTS * (Uint32)sizeof(Vtx),
            SDL_GPU_BUFFERUSAGE_VERTEX, 0)) ok = 0;
        if (!geom_gpu_buffer_ensure(&sVuVbuf, &sVuVbufCapacity, vuVerts * 48u,
            GS_GEOM_VU_VERT_MIN * 48u, MAX_VU_VERTS * 48u,
            SDL_GPU_BUFFERUSAGE_VERTEX, 0)) ok = 0;
        if (!geom_gpu_buffer_ensure(&sVuIbuf, &sVuIbufCapacity, vuIndices * vuIndexSize,
            GS_GEOM_VU_IDX_MIN * vuIndexSize, MAX_VU_IDX * (Uint32)sizeof(uint32_t),
            SDL_GPU_BUFFERUSAGE_INDEX, 0)) ok = 0;
        if (sVuStorageOn) {
            for (i = 0; i < 3; i++) {
                if (!geom_gpu_buffer_ensure(&sVuUniformBuf[i], &sVuUniformCapacity[i],
                    uniforms * (Uint32)sizeof(Vu0Uniform), GS_GEOM_UNIFORM_MIN * (Uint32)sizeof(Vu0Uniform),
                    MAX_VU_UNIFORMS * (Uint32)sizeof(Vu0Uniform),
                    SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 0)) ok = 0;
            }
        }
        return ok;
    }
}

static void geom_gpu_buffers_trim(void) {
    int i;
    /* Called only after present_flush() and GPU idle. Drop the buffers instead of
       allocating minimum-size replacements while the system is under memory pressure.
       geom_gpu_buffers_ensure() recreates the baseline buffers during the next frame setup. */
    if (sVbuf != NULL) {
        SDL_ReleaseGPUBuffer(sDev, sVbuf);
        sVbuf = NULL;
    }
    sVbufCapacity = 0;
    if (sVuVbuf != NULL) {
        SDL_ReleaseGPUBuffer(sDev, sVuVbuf);
        sVuVbuf = NULL;
    }
    sVuVbufCapacity = 0;
    if (sVuIbuf != NULL) {
        SDL_ReleaseGPUBuffer(sDev, sVuIbuf);
        sVuIbuf = NULL;
    }
    sVuIbufCapacity = 0;
    for (i = 0; i < 3; i++) {
        if (sVuUniformBuf[i] != NULL) {
            SDL_ReleaseGPUBuffer(sDev, sVuUniformBuf[i]);
            sVuUniformBuf[i] = NULL;
        }
        sVuUniformCapacity[i] = 0;
    }
}

static int tex_upload_xfer_ensure(void) {
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_GPUTransferBuffer *next;
    Uint32 total = 0, capacity = GS_TEX_XFER_MIN;
    int i;
    if (sPendingCount == 0) return 1;
    for (i = 0; i < sPendingCount; i++) {
        uint32_t bytes = sPending[i].bytes ? sPending[i].bytes : sPending[i].w * sPending[i].h * 4u;
        uint32_t aligned = (bytes + 15u) & ~15u;
        if (aligned < bytes || total > UINT32_MAX - aligned) return 0;
        total += aligned;
    }
    if (sTexUploadXfer != NULL && total <= sTexUploadXferSize) return 1;
    while (capacity < total && capacity <= 0x7FFFFFFFu) capacity <<= 1;
    if (capacity < total) return 0;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    ti.size = capacity;
    next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    if (next == NULL && sTexUploadXfer != NULL) {
        /* Under memory pressure, retry without retaining both staging allocations. */
        present_flush();
        gpu_wait_idle_checked("gpu-idle");
        SDL_ReleaseGPUTransferBuffer(sDev, sTexUploadXfer);
        sTexUploadXfer = NULL;
        sTexUploadXferSize = 0;
        next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    }
    if (next == NULL) return 0;
    /* No frame command buffer has been acquired yet: drain old users before retiring the old staging buffer. */
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (sTexUploadXfer != NULL) SDL_ReleaseGPUTransferBuffer(sDev, sTexUploadXfer);
    sTexUploadXfer = next;
    sTexUploadXferSize = capacity;
    return 1;
}

static uint64_t upload_now(int enabled) { return enabled ? gpu_now() : 0; }

#define SHADER_FORMAT SDL_GPU_SHADERFORMAT_SPIRV
#define SHADER_ENTRY "main"
#define SHADER_CODE(name) name##Spv, sizeof(name##Spv)
static SDL_GPUShader *shader(const unsigned char *code, size_t size, SDL_GPUShaderStage stage, int samplers, int ubos) {
    SDL_GPUShaderCreateInfo ci;
    SDL_zero(ci);
    ci.code = code;
    ci.code_size = size;
    ci.entrypoint = SHADER_ENTRY;
    ci.format = SHADER_FORMAT;
    ci.stage = stage;
    ci.num_samplers = (Uint32)samplers;
    ci.num_uniform_buffers = (Uint32)ubos;
    return SDL_CreateGPUShader(sDev, &ci);
}

static SDL_GPUShader *shader_storage(const unsigned char *code, size_t size, SDL_GPUShaderStage stage, int storage_buffers) {
    SDL_GPUShaderCreateInfo ci;
    SDL_zero(ci);
    ci.code = code;
    ci.code_size = size;
    ci.entrypoint = SHADER_ENTRY;
    ci.format = SHADER_FORMAT;
    ci.stage = stage;
    ci.num_storage_buffers = (Uint32)storage_buffers;
    return SDL_CreateGPUShader(sDev, &ci);
}

static void pipelines_preload(void);

/* Alpha-copy images are sized to the current render target. Keep the DATE image resident because
   ordinary draws bind it; the less common auxiliary image can be recreated only when its effects need it. */
static int copy_texture_ensure(SDL_GPUTexture **texture) {
    SDL_GPUTextureCreateInfo ci;
    if (*texture != NULL) return 1;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ci.width = GS_W * SCALE;
    ci.height = GS_H * SCALE;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    *texture = SDL_CreateGPUTexture(sDev, &ci);
    return *texture != NULL;
}

static unsigned sFeedbackCopyFailures;
static void feedback_copy_failed(const char *reason, int target) {
    unsigned count = ++sFeedbackCopyFailures;
    uint32_t fbp = target >= 0 && target < MAX_TARGETS ? gsTargets[target].fbp : UINT32_MAX;
    if (count == 1 || (count % 120u) == 0) {
        fprintf(stderr,
                "gs-feedback-copy-failed backend=sdl-gpu frame=%u target=%d fbp=%u reason=%s count=%u\n",
                gGsFrame, target, fbp, reason, count);
    }
}

static int feedback_texture_ensure(void) {
    SDL_GPUTextureCreateInfo ci;
    if (sFeedbackCopy != NULL) return 1;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ci.width = GS_W * SCALE;
    ci.height = GS_H * SCALE;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    sFeedbackCopy = SDL_CreateGPUTexture(sDev, &ci);
    return sFeedbackCopy != NULL;
}
static GsTex feedback_tex(void) {
    return feedback_texture_ensure() ? (GsTex)(uintptr_t)sFeedbackCopy : 0;
}
static void copies_create(void) {
    /* Allocate independently: failure of one optional helper must not hide the other's status. */
    (void)copy_texture_ensure(&sDateCopy);
    (void)copy_texture_ensure(&sAuxCopy);
    (void)feedback_texture_ensure();
}

/* --- the attachments of the shared targets ------------------------------------------------------------ */

/* Spare render targets, made only after a direct allocation demonstrates demand for another target.
   A target is three large images (colour, helper, depth); prepare at most one per quiet frame, and never more
   than the number of recent direct allocations or the historical session peak can justify. Android trim
   clears both the images and pending refill demand. BT3_TARGET_SPARES=0: none. */
#define TARGET_SPARES 4
#define GPU_SPARE_BUDGET_BYTES (96ull << 20)
static SDL_GPUTexture *sSpareCol[TARGET_SPARES], *sSpareAux[TARGET_SPARES], *sSpareDep[TARGET_SPARES];
static int sSpareCount, sTargetPeak = -1, sSpareOn = -1;
static int sTargetRefillDemand;
static uint64_t sTargetSpareBytes, sPoolBytes;

/* Conservative estimate for a spare target: RGBA8 colour (4 B/px), R8 auxiliary
   (1 B/px), and up to 32-bit depth (4 B/px). Active targets are not part of this
   transient-reservation budget. */
static uint64_t target_spare_bytes(void) {
    return (uint64_t)GS_W * SCALE * (uint64_t)GS_H * SCALE * 9u;
}

static int target_make(SDL_GPUTexture **col, SDL_GPUTexture **aux, SDL_GPUTexture **dep) {
    SDL_GPUTextureCreateInfo ci;
    *col = *aux = *dep = NULL;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = GS_W * SCALE;
    ci.height = GS_H * SCALE;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    *col = SDL_CreateGPUTexture(sDev, &ci);
    if (*col != NULL) {
        ci.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        *aux = SDL_CreateGPUTexture(sDev, &ci);
    }
    if (*aux != NULL) {
        ci.format = sDepthFormat;
        ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER; /* the depth effects read it */
        *dep = SDL_CreateGPUTexture(sDev, &ci);
    }
    if (*col == NULL || *aux == NULL || *dep == NULL) {
        if (*col != NULL) SDL_ReleaseGPUTexture(sDev, *col);
        if (*aux != NULL) SDL_ReleaseGPUTexture(sDev, *aux);
        if (*dep != NULL) SDL_ReleaseGPUTexture(sDev, *dep);
        *col = *aux = *dep = NULL;
        return 0;
    }
    return 1;
}

static int target_ensure(int i) {
    extern int Port_Setting(const char *name, int def);
    extern void Port_SettingSave(const char *name, int value);
    if (sSpareCount > 0) {
        uint64_t spareBytes = target_spare_bytes();
        sSpareCount--;
        sTargetSpareBytes = sTargetSpareBytes >= spareBytes ? sTargetSpareBytes - spareBytes : 0;
        sTgCol[i] = sSpareCol[sSpareCount];
        sTgAux[i] = sSpareAux[sSpareCount];
        sTgDep[i] = sSpareDep[sSpareCount];
        sSpareCol[sSpareCount] = NULL;
        sSpareAux[sSpareCount] = NULL;
        sSpareDep[sSpareCount] = NULL;
    } else {
        if (!target_make(&sTgCol[i], &sTgAux[i], &sTgDep[i])) {
            return 0;
        }
        /* Only replenish reservations after an allocation was actually needed.
           Saturation bounds deferred work to the small spare-target limit. */
        if (sTargetRefillDemand < TARGET_SPARES) {
            sTargetRefillDemand++;
        }
    }
    if (sTargetPeak < 0) {
        sTargetPeak = Port_Setting("gpu_targets_peak", 0);
    }
    if (i + 1 > sTargetPeak) { /* (a new most, kept for the next run: written now, as nothing writes the settings at the end) */
        extern void Port_SettingsWrite(void);
        sTargetPeak = i + 1;
        Port_SettingSave("gpu_targets_peak", sTargetPeak);
        Port_SettingsWrite();
    }
    return 1;
}

static void targets_refill(uint64_t drawn) {
    extern int Port_Setting(const char *name, int def);
    if (sSpareOn < 0) {
        sSpareOn = getenv("BT3_TARGET_SPARES") == NULL || atoi(getenv("BT3_TARGET_SPARES")) != 0;
    }
    if (sTargetPeak < 0) {
        sTargetPeak = Port_Setting("gpu_targets_peak", 0);
    }
    {
        uint64_t bytes = target_spare_bytes();
        if (!sSpareOn || sTargetRefillDemand == 0 || drawn > 6000000ull ||
            sSpareCount == TARGET_SPARES || gsTargetCount + sSpareCount >= sTargetPeak ||
            sPoolBytes > GPU_SPARE_BUDGET_BYTES ||
            sTargetSpareBytes > GPU_SPARE_BUDGET_BYTES - sPoolBytes ||
            bytes > GPU_SPARE_BUDGET_BYTES - sPoolBytes - sTargetSpareBytes) {
            return;
        }
        if (!target_make(&sSpareCol[sSpareCount], &sSpareAux[sSpareCount], &sSpareDep[sSpareCount])) {
            return;
        }
        sSpareCount++;
        sTargetSpareBytes += bytes;
        sTargetRefillDemand--;
    }
}

static void target_drop(int i) {
    SDL_ReleaseGPUTexture(sDev, sTgCol[i]);
    SDL_ReleaseGPUTexture(sDev, sTgAux[i]);
    SDL_ReleaseGPUTexture(sDev, sTgDep[i]);
}

static GsTex target_color(int i) { return (GsTex)(uintptr_t)sTgCol[i]; }
static GsTex target_aux(int i) { return (GsTex)(uintptr_t)sTgAux[i]; }
static GsTex target_depth(int i) { return (GsTex)(uintptr_t)sTgDep[i]; }

/* --- textures ------------------------------------------------------------------- */

/* The format a texture pack's replacement can be in (gs_draw.h's GS_TEXFMT_*), as SDL GPU wants it. */
static const SDL_GPUTextureFormat kTexFormat[4] = {SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM,
                                                   SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM};

/* Makes a texture object; the levels' pixels come with tex_upload (the copy pass uploads them). 0 = unsupported. */
/* Spare images, made ahead in genuinely quiet frames. The target reservation follows a smoothed per-list
   request rate for each size (four lists of demand plus a small safety margin), rather than reserving 32 for every
   small size. 32 per size maximum; 96 MB total. Refill only after a list under 6 ms, at most one image per frame
   and a 1 ms scheduling budget. One SDL texture creation can itself exceed that budget. An image let go is not
   taken back (the graphics chip may still read it). BT3_TEX_POOL=0: none. */
#define POOL_SIZES 24
#define POOL_MAX 32
static struct { uint32_t w, h; SDL_GPUTexture *spare[POOL_MAX]; int count, want; unsigned demandQ8;
    unsigned listGs, listClut, listPack, listOther, listHits, listMisses, listMade; } sPool[POOL_SIZES];
static int sPoolCount, sPoolOn = -1;
static unsigned sPoolNext;

void GsGpu_PoolListStart(void) {
    int i;
    for (i = 0; i < sPoolCount; i++) {
        sPool[i].listGs = sPool[i].listClut = sPool[i].listPack = sPool[i].listOther = 0;
        sPool[i].listHits = sPool[i].listMisses = sPool[i].listMade = 0;
    }
}

/* Per-list counters are reset by GsGpu_ListStart in gs_draw.c. */
extern unsigned gDrawPoolRequests, gDrawPoolEligible, gDrawPoolHits, gDrawPoolMisses;
extern unsigned gDrawPoolOff, gDrawPoolFormat, gDrawPoolLevels, gDrawPoolSize, gDrawPoolDimensions, gDrawPoolTableFull;
extern unsigned gDrawPoolRefillCalls, gDrawPoolRefillMade, gDrawPoolRefillDisabled, gDrawPoolRefillBusy;
extern unsigned gDrawPoolRefillBudget, gDrawPoolRefillMemory, gDrawPoolRefillFailed;
extern uint64_t gDrawPoolRefillNs;

static SDL_GPUTexture *image_make(uint32_t w, uint32_t h, int format, int levels) {
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = kTexFormat[format & 3];
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = w;
    ci.height = h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = (Uint32)(levels < 1 ? 1 : levels);
    return SDL_CreateGPUTexture(sDev, &ci);
}

/* The pool of w x h, or -1 for a texture of another kind. */
static int pool_find(uint32_t w, uint32_t h, int format, int levels) {
    extern unsigned gDrawPoolCreateKind;
    int i;
    if (sPoolOn < 0) {
        sPoolOn = getenv("BT3_TEX_POOL") == NULL || atoi(getenv("BT3_TEX_POOL")) != 0;
    }
    gDrawPoolRequests++;
    if (!sPoolOn) {
        gDrawPoolOff++;
        return -1;
    }
    if (format != GS_TEXFMT_RGBA8) {
        gDrawPoolFormat++;
        return -1;
    }
    if (levels > 1) {
        gDrawPoolLevels++;
        return -1;
    }
    if (w == 0 || h == 0 || w > 1024 || h > 1024) {
        gDrawPoolSize++;
        return -1;
    }
    if ((w & (w - 1)) || (h & (h - 1))) {
        gDrawPoolDimensions++;
        return -1;
    }
    for (i = 0; i < sPoolCount && (sPool[i].w != w || sPool[i].h != h); i++) {
    }
    if (i == sPoolCount) {
        if (sPoolCount == POOL_SIZES) {
            gDrawPoolTableFull++;
            return -1;
        }
        sPool[sPoolCount].w = w;
        sPool[sPoolCount].h = h;
        sPoolCount++;
    }
    gDrawPoolEligible++;
    switch (gDrawPoolCreateKind) {
    case 1: sPool[i].listClut++; break;
    case 2: sPool[i].listPack++; break;
    case 3: sPool[i].listOther++; break;
    default: sPool[i].listGs++; break;
    }
    return i;
}

static void pool_refill(uint64_t drawn) {
    uint64_t start = gpu_now(), until;
    int n;
    gDrawPoolRefillCalls++;
    if (sPoolOn != 1) {
        if (sPoolOn == 0) { gDrawPoolRefillDisabled++; }
        gDrawPoolRefillNs += gpu_now() - start;
        return;
    }
    /* Update each size's demand estimate even on busy lists: otherwise the pool would learn only from
       the rare quiet frames. Q8 EMA (1/8 new sample); reserve about four lists of smoothed demand plus two
       spare images, clamped to the per-size limit. This adapts to real use without filling cold sizes to 32. */
    for (n = 0; n < sPoolCount; n++) {
        unsigned requests = sPool[n].listGs + sPool[n].listClut + sPool[n].listPack + sPool[n].listOther;
        unsigned target;
        if (requests > POOL_MAX) requests = POOL_MAX;
        sPool[n].demandQ8 = (sPool[n].demandQ8 * 7u + requests * 256u) / 8u;
        if (sPool[n].demandQ8 == 0) {
            sPool[n].want = 0;
        } else {
            target = (sPool[n].demandQ8 * 4u + 255u) / 256u + 2u;
            sPool[n].want = target > POOL_MAX ? POOL_MAX : (int)target;
        }
    }
    /* Do not spend CPU time preparing or retiring textures on a frame that already used its quiet-time allowance. */
    if (drawn > 6000000ull) {
        gDrawPoolRefillBusy++;
        gDrawPoolRefillNs += gpu_now() - start;
        return;
    }
    /* Spare images have never been submitted to the GPU. Retire at most one excess image per quiet frame,
       after demand has decayed, so cold sizes release memory without creating per-frame allocation churn. */
    if (sPoolCount > 0) {
        for (n = 0; n < sPoolCount; n++) {
            int i = (int)((sPoolNext + (unsigned)n) % (unsigned)sPoolCount);
            if (sPool[i].count > sPool[i].want) {
                SDL_GPUTexture *texture = sPool[i].spare[--sPool[i].count];
                sPool[i].spare[sPool[i].count] = NULL;
                if (texture != NULL) {
                    SDL_ReleaseGPUTexture(sDev, texture);
                    sPoolBytes -= (uint64_t)sPool[i].w * sPool[i].h * 4u;
                }
                sPoolNext = ((unsigned)i + 1u) % (unsigned)sPoolCount;
                gDrawPoolRefillNs += gpu_now() - start;
                return;
            }
        }
    }
    until = gpu_now() + 1000000ull;
    /* Round-robin the sizes with unmet demand. A single SDL creation may overrun the budget, so do at most
       one per frame; this also prevents the first size in the table from starving the others. */
    for (n = 0; n < sPoolCount; n++) {
        int i = (int)((sPoolNext + (unsigned)n) % (unsigned)sPoolCount);
        uint64_t bytes;
        SDL_GPUTexture *t;
        if (sPool[i].count >= sPool[i].want) {
            continue;
        }
        bytes = (uint64_t)sPool[i].w * sPool[i].h * 4;
        if (sTargetSpareBytes > GPU_SPARE_BUDGET_BYTES ||
            sPoolBytes > GPU_SPARE_BUDGET_BYTES - sTargetSpareBytes ||
            bytes > GPU_SPARE_BUDGET_BYTES - sTargetSpareBytes - sPoolBytes) {
            gDrawPoolRefillMemory++;
            gDrawPoolRefillNs += gpu_now() - start;
            return;
        }
        if (gpu_now() >= until) {
            gDrawPoolRefillBudget++;
            gDrawPoolRefillNs += gpu_now() - start;
            return;
        }
        sPoolNext = ((unsigned)i + 1u) % (unsigned)sPoolCount;
        t = image_make(sPool[i].w, sPool[i].h, GS_TEXFMT_RGBA8, 1);
        if (t == NULL) {
            gDrawPoolRefillFailed++;
            gDrawPoolRefillNs += gpu_now() - start;
            return;
        }
        sPool[i].spare[sPool[i].count++] = t;
        sPoolBytes += bytes;
        sPool[i].listMade++;
        gDrawPoolRefillMade++;
        gDrawPoolRefillNs += gpu_now() - start;
        return;
    }
    gDrawPoolRefillNs += gpu_now() - start;
}

/* Android memory pressure: called only on the renderer thread. Wait for the
   present worker and the GPU before releasing resources that may have been referenced
   by an earlier command buffer. Recently used targets and in-flight uploads are untouched. */
void GsVk_AndroidTrimTransientMemory(void) {
    int i;
    if (sDev == NULL) {
        return;
    }
    present_flush();
    gpu_wait_idle_checked("gpu-idle");

    /* Targets older than the same 120-frame window used by GsDraw_TargetGet's
       normal eviction policy no longer need to keep their three large attachments
       resident. Serialize with game-thread target readback before releasing them.
       Keep the shared slots (and their indices) stable; a later TargetGet recreates
       an evicted target through targetEnsure. */
    pthread_mutex_lock(&sReadbackLock);
    {
        unsigned keep = gGsFrame > 120u ? gGsFrame - 120u : 0u;
        for (i = 0; i < gsTargetCount; i++) {
            if (gsTargets[i].fbp == UINT32_MAX || gsTargets[i].last >= keep) {
                continue;
            }
            target_drop(i);
            sTgCol[i] = NULL;
            sTgAux[i] = NULL;
            sTgDep[i] = NULL;
            gsTargets[i].fbp = UINT32_MAX;
            gsTargets[i].cleared = 0;
            gsTargets[i].draws = 0;
            gsTargets[i].gen = 0;
            gsTargets[i].stale = 0;
            gsTargets[i].last = 0;
            gsTargets[i].lowres = 0;
        }
    }
    pthread_mutex_unlock(&sReadbackLock);
    sTargetRefillDemand = 0;
    while (sSpareCount > 0) {
        sSpareCount--;
        if (sSpareCol[sSpareCount] != NULL) {
            SDL_ReleaseGPUTexture(sDev, sSpareCol[sSpareCount]);
            sSpareCol[sSpareCount] = NULL;
        }
        if (sSpareAux[sSpareCount] != NULL) {
            SDL_ReleaseGPUTexture(sDev, sSpareAux[sSpareCount]);
            sSpareAux[sSpareCount] = NULL;
        }
        if (sSpareDep[sSpareCount] != NULL) {
            SDL_ReleaseGPUTexture(sDev, sSpareDep[sSpareCount]);
            sSpareDep[sSpareCount] = NULL;
        }
    }
    sTargetSpareBytes = 0;
    if (sTexUploadXfer != NULL) {
        SDL_ReleaseGPUTransferBuffer(sDev, sTexUploadXfer);
        sTexUploadXfer = NULL;
        sTexUploadXferSize = 0;
    }
    pthread_mutex_lock(&sReadbackLock);
    if (sReadbackXfer != NULL) {
        SDL_ReleaseGPUTransferBuffer(sDev, sReadbackXfer);
        sReadbackXfer = NULL;
        sReadbackXferSize = 0;
    }
    pthread_mutex_unlock(&sReadbackLock);
    if (sShotXfer != NULL) {
        SDL_ReleaseGPUTransferBuffer(sDev, sShotXfer);
        sShotXfer = NULL;
        sShotXferSize = 0;
    }
    for (i = 0; i < 2; i++) {
        if (sFbXfer[i] != NULL) {
            SDL_ReleaseGPUTransferBuffer(sDev, sFbXfer[i]);
            sFbXfer[i] = NULL;
        }
    }
    for (i = 0; i < sPoolCount; i++) {
        while (sPool[i].count > 0) {
            SDL_GPUTexture *texture = sPool[i].spare[--sPool[i].count];
            if (texture != NULL) {
                SDL_ReleaseGPUTexture(sDev, texture);
            }
            sPool[i].spare[sPool[i].count] = NULL;
        }
        sPool[i].want = 0;
        sPool[i].demandQ8 = 0;
    }
    sPoolBytes = 0;
    /* Pass-merge scratch is CPU-only and is not in use once the render thread reaches trim. */
    free(sPassMergeTmp);
    sPassMergeTmp = NULL;
    free(sPassMergeReads);
    sPassMergeReads = NULL;
    free(sPassMergeDone);
    sPassMergeDone = NULL;
    sPassMergeCapacity = 0;

    /* These images are not needed to resume ordinary rendering: DATE stays resident because it is
       bound by the normal draw path; the auxiliary and grading copies are rebuilt only if their effects recur. */
    if (sAuxCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sAuxCopy);
        sAuxCopy = NULL;
    }
    if (sFeedbackCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sFeedbackCopy);
        sFeedbackCopy = NULL;
    }
    if (sGradeCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sGradeCopy);
        sGradeCopy = NULL;
        sGradeW = sGradeH = sGradeLevels = 0;
    }

    /* Return transient geometry destinations to their small mobile baseline after GPU idle. */
    geom_gpu_buffers_trim();
    /* Geometry staging is recreated lazily by geom_xfer_resize() before the next non-empty upload.
       Drop even the baseline allocation here: keeping 4 MiB resident defeats a low-memory trim. */
    if (sGeomXfer != NULL) {
        SDL_ReleaseGPUTransferBuffer(sDev, sGeomXfer);
        sGeomXfer = NULL;
        sGeomXferSize = 0;
    }
}

static int tex_format_supported(int format) {
    if (format < GS_TEXFMT_RGBA8 || format > GS_TEXFMT_BC3) return 0;
    return SDL_GPUTextureSupportsFormat(sDev, kTexFormat[format], SDL_GPU_TEXTURETYPE_2D,
                                        SDL_GPU_TEXTUREUSAGE_SAMPLER);
}

static GsTex tex_create(uint32_t w, uint32_t h, int format, int levels) {
    SDL_GPUTextureCreateInfo ci;
    SDL_GPUTexture *tex;
    int pool = pool_find(w, h, format, levels);

    if (pool >= 0) {
        if (sPool[pool].count > 0) {
            extern unsigned gDrawImgPooled; /* BT3_DRAW_LOG */
            gDrawPoolHits++;
            sPool[pool].listHits++;
            gDrawImgPooled++;
            sPoolBytes -= (uint64_t)w * h * 4;
            return (GsTex)(uintptr_t)sPool[pool].spare[--sPool[pool].count];
        }
        gDrawPoolMisses++;
        sPool[pool].listMisses++;
    }

    if (!SDL_GPUTextureSupportsFormat(sDev, kTexFormat[format & 3], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        return 0;
    }
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = kTexFormat[format & 3];
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = w;
    ci.height = h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = (Uint32)(levels < 1 ? 1 : levels);
    {
        extern unsigned gDrawImgMade; /* BT3_DRAW_LOG */
        extern uint64_t gDrawImgNs;
        uint64_t t0 = gpu_now();
        tex = SDL_CreateGPUTexture(sDev, &ci);
        gDrawImgNs += gpu_now() - t0;
        gDrawImgMade++;
    }
    return (GsTex)(uintptr_t)tex;
}

/* Queues a level's pixels for the copy pass (which frees them). Takes ownership of `px`; 0 = dropped. */
static int tex_upload(GsTex handle, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes) {
    (void)format; /* a Vulkan texture is made with its format; the pixels arrive as they are */
    if (sPendingCount == MAX_PENDING) {
        static unsigned drops;
        unsigned n = ++drops;
        if (n <= 8 || (n % 64u) == 0) {
            fprintf(stderr, "[media][gpu] texture upload queue full; dropping owned upload count=%u size=%ux%u frame=%u\n",
                    n, w, h, gGsFrame);
        }
        free((void *)px);
        return 0;
    }
    sPending[sPendingCount].tex = (SDL_GPUTexture *)(uintptr_t)handle;
    sPending[sPendingCount].w = w;
    sPending[sPendingCount].h = h;
    sPending[sPendingCount].px = (uint32_t *)px;
    sPending[sPendingCount].bytes = bytes;
    sPending[sPendingCount].level = (uint32_t)level;
    sPending[sPendingCount].owns = 1;
    {
        extern uint64_t gDrawUpBytes; /* BT3_DRAW_LOG */
        gDrawUpBytes += bytes;
    }
    sPendingCount++;
    return 1;
}

/* Queues pack-cache pixels without taking ownership; the cache pins them until frameEnd returns. */
static int tex_upload_borrowed(GsTex handle, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes) {
    (void)format;
    if (sPendingCount == MAX_PENDING) {
        static unsigned drops;
        unsigned n = ++drops;
        if (n <= 8 || (n % 64u) == 0) {
            fprintf(stderr, "[media][gpu] texture upload queue full; dropping borrowed upload count=%u size=%ux%u frame=%u\n",
                    n, w, h, gGsFrame);
        }
        return 0;
    }
    sPending[sPendingCount].tex = (SDL_GPUTexture *)(uintptr_t)handle;
    sPending[sPendingCount].w = w;
    sPending[sPendingCount].h = h;
    sPending[sPendingCount].px = (uint32_t *)px;
    sPending[sPendingCount].bytes = bytes;
    sPending[sPendingCount].level = (uint32_t)level;
    sPending[sPendingCount].owns = 0;
    {
        extern uint64_t gDrawUpBytes;
        gDrawUpBytes += bytes;
    }
    sPendingCount++;
    return 1;
}

static void tex_destroy(GsTex tex) {
    extern unsigned gDrawImgFreed; /* BT3_DRAW_LOG */
    gDrawImgFreed++;
    SDL_ReleaseGPUTexture(sDev, (SDL_GPUTexture *)(uintptr_t)tex);
}

static int tex_slots_left(void) { return MAX_PENDING - sPendingCount; }
static int tex_uploads_pending(void) { return sPendingCount; }

static GsTex white_tex(void) { return (GsTex)(uintptr_t)sWhite; }

/* gsScale just changed: the shared table is emptied after this returns; every attachment and helper sized
   to the old resolution is dropped here and the helpers are made again at the new size. */
static void scale_changed(void) {
    int i;
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    for (i = 0; i < gsTargetCount; i++) {
        target_drop(i);
    }
    while (sSpareCount > 0) { /* (the spares are the old size) */
        sSpareCount--;
        SDL_ReleaseGPUTexture(sDev, sSpareCol[sSpareCount]);
        SDL_ReleaseGPUTexture(sDev, sSpareAux[sSpareCount]);
        SDL_ReleaseGPUTexture(sDev, sSpareDep[sSpareCount]);
    }
    sTargetSpareBytes = 0;
    if (sAuxCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sAuxCopy);
        sAuxCopy = NULL;
    }
    if (sFeedbackCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sFeedbackCopy);
        sFeedbackCopy = NULL;
    }
    if (sDateCopy != NULL) {
        SDL_ReleaseGPUTexture(sDev, sDateCopy);
        sDateCopy = NULL;
    }
    copies_create();
}

/* The settings window (F1, ui.cpp) and the shared window it lives in are gs_draw.c's: what the user changes
   there reaches this back end through gsScale, gsFxOff and gsGlowPercent. */

/* --- measuring which kind of pass costs what (branch native-fx) -------------------------------------
   Every draw is one of: 1 into another buffer than the picture (the glow chain, the blur by depth, the haze, the
   shadow page), 2 onto the picture reading a buffer drawn before (an effect put back), 4 onto the picture through a
   vertex program (the fighters, the stage, 3D effects), 8 onto the picture from GS vertices (sprites: auras,
   flashes, rays, smoke, particles, the HUD). BT3_FX_SKIP=<bits>: those are left out
   (the picture is wrong: only for the time it takes). BT3_FX_STAT=<n>: every n frames, per kind and per buffer, the
   draws and the pixels of their scissors. */
/* Count VU1 independently of render-target classification: battle geometry can be
   drawn into intermediate buffers as well as the main picture. */
static struct {
    double px[4];
    unsigned draws[4];
    unsigned fbp[64];
    double fpx[64];
    unsigned fdraws[64];
    int nf;
    unsigned frames;
    unsigned vuDraws, vuIndices, vuFrames;
    unsigned frameVuDraws, frameVuIndices;
} sFx;
static int sLastFrameHadVu;
static unsigned sLastFrameVuDraws, sLastFrameVuIndices;
int GsGpu_LastFrameHadVu(void) { return sLastFrameHadVu; }
unsigned GsGpu_LastFrameVuDraws(void) { return sLastFrameVuDraws; }
unsigned GsGpu_LastFrameVuIndices(void) { return sLastFrameVuIndices; }

static int fx_kind(const GsDraw *d) {
    uint32_t fbp = gsTargets[d->target].fbp;
    if (fbp != 0x000 && fbp != 0x070) {
        return 0;
    }
    if (d->tex_is_target) {
        return 1;
    }
    return d->vu ? 2 : 3;
}
static int fx_measure(const GsDraw *d) {
    static int skip = -1, stat = -1;
    int k;
    if (skip < 0) {
        skip = getenv("BT3_FX_SKIP") != NULL ? atoi(getenv("BT3_FX_SKIP")) : 0;
        /* Detailed per-draw FX accounting is opt-in on Android: keep the VU frame counters below,
           but do not multiply and accumulate scissor areas for every draw in normal play. */
        stat = getenv("BT3_FX_STAT") != NULL ? atoi(getenv("BT3_FX_STAT")) : 0;
    }
    /* Per-frame VU1 activity is tracked even if detailed FX statistics are disabled. */
    if (d->vu) {
        sFx.frameVuDraws++;
        sFx.frameVuIndices += ((sPipes[d->pipeline].key >> 13) & 3u) == 2u && d->count >= 3 ?
                              (d->count - 2u) * 3u : d->count;
    }
    if (skip == 0 && stat == 0) {
        return 0;
    }
    k = fx_kind(d);
    if (stat) {
        double px = (double)d->scissor[2] * d->scissor[3];
        int i;
        sFx.px[k] += px;
        sFx.draws[k]++;
        if (k == 0) {
            for (i = 0; i < sFx.nf && sFx.fbp[i] != gsTargets[d->target].fbp; i++) {
            }
            if (i == sFx.nf && sFx.nf < 64) {
                sFx.fbp[sFx.nf++] = gsTargets[d->target].fbp;
            }
            if (i < 64) {
                sFx.fpx[i] += px;
                sFx.fdraws[i]++;
            }
        }
    }
    return (skip >> k) & 1;
}
static void fx_frame(void) {
    static const char *const names[4] = {"other buffers", "effects put back", "3D (vertex programs)", "sprites (GS vertices)"};
    static int interval = -1;
    const char *setting;
    int k;
    if (interval < 0) {
        setting = getenv("BT3_FX_STAT");
        interval = setting != NULL ? atoi(setting) : 0;
    }
    /* Snapshot the just-completed frame before checking the reporting interval. */
    sLastFrameVuDraws = sFx.frameVuDraws;
    sLastFrameVuIndices = sFx.frameVuIndices;
    sLastFrameHadVu = sLastFrameVuDraws != 0;
    if (sLastFrameHadVu) sFx.vuFrames++;
    sFx.vuDraws += sLastFrameVuDraws;
    sFx.vuIndices += sLastFrameVuIndices;
    sFx.frameVuDraws = sFx.frameVuIndices = 0;
    if (interval <= 0 || ++sFx.frames < (unsigned)interval) {
        return;
    }
    fprintf(stderr, "fx: frame %u, per frame over %u (scissor pixels in millions at this scale)\n", gGsFrame, sFx.frames);
    fprintf(stderr, "fx:   VU1 geometry: %u active frames, %.1f draws/frame, %.1f indices/frame\n",
            sFx.vuFrames, sFx.vuDraws / (double)sFx.frames, sFx.vuIndices / (double)sFx.frames);
    for (k = 0; k < 4; k++) {
        fprintf(stderr, "fx:   %-24s %7.1f draws %8.2f Mpx\n", names[k], sFx.draws[k] / (double)sFx.frames, sFx.px[k] / 1e6 / sFx.frames);
    }
    for (k = 0; k < sFx.nf; k++) {
        fprintf(stderr, "fx:     buffer %03x %7.1f draws %8.2f Mpx\n", sFx.fbp[k], sFx.fdraws[k] / (double)sFx.frames, sFx.fpx[k] / 1e6 / sFx.frames);
    }
    memset(&sFx, 0, sizeof(sFx));
}

/* BT3_LAG_LOG: when the graphics chip has finished a frame handed over ("lag G", after the frame's "lag S"): a thread
   of its own waits for each frame's fence in turn. Only with the log. */
static SDL_GPUFence *sLagFences[16];
static unsigned sLagHead, sLagTail;
static pthread_mutex_t sLagLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sLagWake = PTHREAD_COND_INITIALIZER;
static pthread_t sLagThread;
static int sLagStarted, sLagStop;

static void *lag_waiter(void *unused) {
    extern void Port_LagMark(int what);
    (void)unused;
    Port_ThreadName("bt3-lag-wait");
    for (;;) {
        SDL_GPUFence *f;
        pthread_mutex_lock(&sLagLock);
        while (sLagHead == sLagTail && !sLagStop) {
            pthread_cond_wait(&sLagWake, &sLagLock);
        }
        if (sLagHead == sLagTail && sLagStop) {
            pthread_mutex_unlock(&sLagLock);
            break;
        }
        f = sLagFences[sLagTail++ % 16];
        pthread_mutex_unlock(&sLagLock);
        if (f != NULL) {
            gpu_wait_fences_checked(&f, 1, "fence-wait");
            Port_LagMark('G');
            SDL_ReleaseGPUFence(sDev, f);
        }
    }
    return NULL;
}

static void lag_fence(SDL_GPUFence *f) {
    extern void Port_LagMark(int what);
    int wait_here = 0;
    pthread_mutex_lock(&sLagLock);
    if (!sLagStarted && !sLagStop) {
        if (pthread_create(&sLagThread, NULL, lag_waiter, NULL) == 0) {
            sLagStarted = 1;
        } else {
            /* Diagnostics must remain usable even if the optional worker cannot be created. */
            wait_here = 1;
        }
    }
    if (sLagStarted && !sLagStop) {
        if (sLagHead - sLagTail < 16) {
            sLagFences[sLagHead++ % 16] = f;
            pthread_cond_signal(&sLagWake);
        } else {
            SDL_ReleaseGPUFence(sDev, f); /* (the waiter is behind: this one is not timed) */
        }
    } else if (!wait_here) {
        wait_here = 1;
    }
    pthread_mutex_unlock(&sLagLock);

    if (wait_here && f != NULL) {
        gpu_wait_fences_checked(&f, 1, "fence-wait");
        Port_LagMark('G');
        SDL_ReleaseGPUFence(sDev, f);
    }
}

static void lag_waiter_stop(void) {
    pthread_t thread;
    int join = 0;

    pthread_mutex_lock(&sLagLock);
    if (sLagStarted) {
        sLagStop = 1;
        thread = sLagThread;
        join = 1;
        pthread_cond_broadcast(&sLagWake);
    }
    pthread_mutex_unlock(&sLagLock);

    if (join) {
        /* Drain queued fences before the GPU device is destroyed. */
        pthread_join(thread, NULL);
        pthread_mutex_lock(&sLagLock);
        memset(sLagFences, 0, sizeof(sLagFences));
        sLagHead = sLagTail = 0;
        sLagStarted = 0;
        sLagStop = 0;
        pthread_mutex_unlock(&sLagLock);
    }
}

/* --- pipelines ---------------------------------------------------------------------------------- */

/* Where the keys of the pipelines the game has used are remembered between runs. Creating a pipeline takes the
   driver 2 to 10 ms (measured: 46 ms for the ten of the first stage frame), so the known ones are made at start. */
static const char *pipeline_file(void) {
    return getenv("BT3_PIPELINES") != NULL ? getenv("BT3_PIPELINES") : "bt3_pipelines.txt";
}

/* The blend state of a key made by gs_draw.c's blend_key (bits 0..8: enabled, k source, k destination, C). */
static void blend_from_key(uint32_t bkey, SDL_GPUColorTargetBlendState *b) {
    int k[2] = {(int)((bkey >> 1) & 7), (int)((bkey >> 4) & 7)}, C = (int)((bkey >> 7) & 3), i;
    SDL_GPUBlendFactor fc = C == 0 ? SDL_GPU_BLENDFACTOR_SRC_ALPHA : C == 1 ? SDL_GPU_BLENDFACTOR_DST_ALPHA : SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
    SDL_GPUBlendFactor fi = C == 0 ? SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA : C == 1 ? SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA : SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR;
    SDL_GPUBlendFactor f[2];

    SDL_zerop(b);
    if (!(bkey & 1)) {
        return;
    }
    for (i = 0; i < 2; i++) {
        f[i] = k[i] == 0 ? SDL_GPU_BLENDFACTOR_ZERO : k[i] == 1 || k[i] == 5 ? SDL_GPU_BLENDFACTOR_ONE : k[i] == 4 ? fi : fc;
    }
    if (bkey & (1u << 9)) {
        f[0] = SDL_GPU_BLENDFACTOR_ONE; /* (the shader scaled the source by its alpha: gs_draw.c, blend_key) */
    }
    b->enable_blend = true;
    b->src_color_blendfactor = f[0];
    b->dst_color_blendfactor = f[1];
    b->color_blend_op = k[0] == 3 ? SDL_GPU_BLENDOP_REVERSE_SUBTRACT : k[1] == 3 ? SDL_GPU_BLENDOP_SUBTRACT : SDL_GPU_BLENDOP_ADD;
    b->src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE; /* the frame buffer keeps the source alpha */
    b->dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    b->alpha_blend_op = SDL_GPU_BLENDOP_ADD;
}

/* Creates the pipeline of a key (everything a pipeline depends on is in the key):
   bits 0..9 blend, 10..11 depth test, 12 depth write, 13..14 topology, 16..19 colour write mask,
   20..21 vertices: 0 GS vertices, 1 program 0, 2 program 4, 3 program 6, 23 gs.frag without its depth output,
   24 the flat-shadow stencil test, 25 gswb.frag, 26 the alpha byte left alone (aux_plan). */
static int sNoDepthClamp; /* 1: the device was made without depth clamping (Android fallback only) */

static SDL_GPUGraphicsPipeline *sPipeStandIn; /* the first pipeline that was made: used where another was refused */

static SDL_GPUGraphicsPipeline *pipe_ptr(int i) {
    return sPipes[i].p != NULL ? sPipes[i].p : sPipeStandIn;
}

static uint32_t pipe_hash_key(uint32_t key) {
    key ^= key >> 16;
    key *= 0x7feb352du;
    key ^= key >> 15;
    key *= 0x846ca68bu;
    key ^= key >> 16;
    return key;
}

static void pipe_hash_insert(uint32_t key, int index) {
    uint32_t slot = pipe_hash_key(key) & (PIPE_HASH_SIZE - 1u);
    while (sPipeHash[slot] != 0) {
        unsigned old = (unsigned)sPipeHash[slot] - 1u;
        if (old < (unsigned)sPipeCount && sPipes[old].key == key) return;
        slot = (slot + 1u) & (PIPE_HASH_SIZE - 1u);
    }
    sPipeHash[slot] = (uint16_t)(index + 1);
}

/* Optional Vulkan fast path: an ALWAYS depth comparison with no depth write is a no-op.
   Keep it opt-in and exclude stencil pipelines; some tile GPUs may gain little from skipping it. */
static int skip_always_depth_on(void) {
    static int on = -1;
    if (on < 0) {
        extern int Port_Setting(const char *name, int def);
        on = Port_Setting("gpu_skip_always_depth", 0) != 0;
    }
    return on;
}

static int pipeline_create(uint32_t key, int remember) {
    int ztst = (int)((key >> 10) & 3), zwrite = (int)((key >> 12) & 1), topo = (int)((key >> 13) & 3), vu = (int)((key >> 20) & 3);
    int fx = (int)((key >> 22) & 1); /* a full-screen table pass (dclut.frag): no vertices, no depth attachment */
    uint32_t wmask = (key >> 16) & 15;
    SDL_GPUColorTargetDescription cds[2];
    SDL_GPUGraphicsPipelineCreateInfo ci;
    SDL_GPUVertexBufferDescription vb[2];
    SDL_GPUVertexAttribute at[4];
    uint64_t t0;

    if (sPipeCount == PIPE_CACHE_CAPACITY) {
        return 0;
    }
    SDL_zero(ci);
    SDL_zero(vb);
    SDL_zero(at);
    SDL_zero(cds);
    cds[0].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    blend_from_key(key & 0x3FF, &cds[0].blend_state);
    cds[0].blend_state.color_write_mask = (SDL_GPUColorComponentFlags)wmask;
    cds[0].blend_state.enable_color_write_mask = true;
    vb[0].slot = 0;
    vb[0].pitch = sizeof(Vtx);
    vb[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    at[0].location = 0; at[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3; at[0].offset = 0;
    at[1].location = 1; at[1].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM; at[1].offset = 12;
    at[2].location = 2; at[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3; at[2].offset = 16;
    if (vu) { /* the vertex program's own vertices: three float quadwords */
        vb[0].pitch = 48;
        at[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4; at[0].offset = 0;
        at[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4; at[1].offset = 16;
        at[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4; at[2].offset = 32;
        if (sVuStorageOn) {
            vb[1].slot = 1;
            vb[1].pitch = sizeof(uint32_t);
            vb[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
            at[3].location = 3;
            at[3].buffer_slot = 1;
            at[3].format = SDL_GPU_VERTEXELEMENTFORMAT_UINT;
            at[3].offset = 0;
        }
    }
    ci.vertex_shader = vu == 3 ? (sVuStorageOn ? sVu6SsboVs : sVu6Vs) :
                       vu == 2 ? (sVuStorageOn ? sVu4SsboVs : sVu4Vs) :
                       vu ? (sVuStorageOn ? sVu0SsboVs : sVu0Vs) : sVs;
    ci.fragment_shader = (key >> 25) & 1 ? sFsWb : (key >> 23) & 1 ? sFsNz : sUseFsAny && sFsAny ? sFsAny : sFs;
    ci.vertex_input_state.vertex_buffer_descriptions = vb;
    ci.vertex_input_state.num_vertex_buffers = vu && sVuStorageOn ? 2 : 1;
    ci.vertex_input_state.vertex_attributes = at;
    ci.vertex_input_state.num_vertex_attributes = vu && sVuStorageOn ? 4 : 3;
    ci.primitive_type = topo == 0 ? SDL_GPU_PRIMITIVETYPE_TRIANGLELIST : topo == 1 ? SDL_GPU_PRIMITIVETYPE_LINELIST :
                        topo == 2 ? SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP : SDL_GPU_PRIMITIVETYPE_POINTLIST;
    ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    ci.rasterizer_state.enable_depth_clip = sNoDepthClamp; /* false: clamp (as always); true only without the GPU feature */
    ci.depth_stencil_state.enable_depth_test = !(skip_always_depth_on() && ztst == 1 && !zwrite && !(key & (1u << 24)));
    ci.depth_stencil_state.enable_depth_write = zwrite;
    ci.depth_stencil_state.compare_op = ztst == 0 ? SDL_GPU_COMPAREOP_NEVER : ztst == 1 ? SDL_GPU_COMPAREOP_ALWAYS :
                                        ztst == 2 ? SDL_GPU_COMPAREOP_GREATER_OR_EQUAL : SDL_GPU_COMPAREOP_GREATER;
    if (key & (1u << 24)) {
        SDL_GPUStencilOpState op;
        SDL_zero(op);
        op.fail_op = SDL_GPU_STENCILOP_KEEP;
        op.depth_fail_op = SDL_GPU_STENCILOP_KEEP;
        op.pass_op = SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP;
        op.compare_op = SDL_GPU_COMPAREOP_EQUAL;
        ci.depth_stencil_state.front_stencil_state = op;
        ci.depth_stencil_state.back_stencil_state = op;
        ci.depth_stencil_state.compare_mask = 0xff;
        ci.depth_stencil_state.write_mask = 0xff;
        ci.depth_stencil_state.enable_stencil_test = true;
    }
    /* the exact alpha byte: never blended, written whenever the frame's alpha is writable */
    cds[1].format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    cds[1].blend_state.color_write_mask = (wmask & SDL_GPU_COLORCOMPONENT_A) && !(key & (1u << 26)) ? SDL_GPU_COLORCOMPONENT_R : 0;
    cds[1].blend_state.enable_color_write_mask = true;
    ci.target_info.color_target_descriptions = cds;
    ci.target_info.num_color_targets = 2;
    ci.target_info.depth_stencil_format = sDepthFormat;
    ci.target_info.has_depth_stencil_target = true;
    if (fx) {
        ci.vertex_shader = sFxVs;
        ci.fragment_shader = sDclutFs;
        ci.vertex_input_state.num_vertex_buffers = 0;
        ci.vertex_input_state.num_vertex_attributes = 0;
        ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        ci.depth_stencil_state.enable_depth_test = false;
        ci.depth_stencil_state.enable_depth_write = false;
        ci.target_info.has_depth_stencil_target = false;
    }
    sPipes[sPipeCount].key = key;
    t0 = gpu_now();
    sPipes[sPipeCount].p = SDL_CreateGPUGraphicsPipeline(sDev, &ci);
    if (sPipes[sPipeCount].p == NULL && ci.fragment_shader == sFs && sFsAny != NULL) {
        /* Some drivers (Adreno 710, VK_ERROR_UNKNOWN) will not build gs.frag's depth_less output: the same shader with
           depth_any writes the same depth. Kept for every pipeline from here on if it works. */
        fprintf(stderr, "bt3: pipeline %08x refused (%s); trying gs.frag with depth_any\n", key, SDL_GetError());
        ci.fragment_shader = sFsAny;
        sPipes[sPipeCount].p = SDL_CreateGPUGraphicsPipeline(sDev, &ci);
        if (sPipes[sPipeCount].p != NULL) {
            sUseFsAny = 1;
            fprintf(stderr, "bt3: gs.frag with depth_any works on this driver: used from now on\n");
        } else if (sFsNz != NULL) {
            /* Last resort, so that something is drawn: without the depth output (a rare white dot on shiny
               characters was the cost of that, 0.1.31..0.1.34, against a game that does not start). */
            ci.fragment_shader = sFsNz;
            sPipes[sPipeCount].p = SDL_CreateGPUGraphicsPipeline(sDev, &ci);
            if (sPipes[sPipeCount].p != NULL) {
                fprintf(stderr, "bt3: this driver refuses gs.frag's depth output: its draws use the variant without it\n");
            }
            ci.fragment_shader = sFs;
        } else {
            ci.fragment_shader = sFs;
        }
    }
    gGpuPipeNs += gpu_now() - t0;
    {
        extern uint64_t gDrawPipeNs;
        gDrawPipeNs += gpu_now() - t0;
    }
    if (sPipes[sPipeCount].p == NULL) {
        /* The driver refused it. The key keeps its entry (so it is not tried again every draw) and draws with it
           use pipe_ptr()'s stand-in; before, the result was entry 0, which was NULL when it was the first to fail,
           and binding it closed the game inside the driver (Adreno 710, found from a user's log). */
        fprintf(stderr, "bt3: pipeline %08x: %s (vertex %s, fragment %s)\n", key, SDL_GetError(),
                ci.vertex_shader == sVs ? "gs.vert" : ci.vertex_shader == sVu0Vs ? "vu0" : ci.vertex_shader == sVu4Vs ? "vu4" :
                ci.vertex_shader == sVu6Vs ? "vu6" : "fx",
                ci.fragment_shader == sFs ? "gs.frag" : ci.fragment_shader == sFsNz ? "gs.frag no-depth" :
                ci.fragment_shader == sFsWb ? "gswb.frag" : "dclut");
        {
            int index = sPipeCount++;
            pipe_hash_insert(key, index);
            return index;
        }
    }
    if (sPipeStandIn == NULL) {
        sPipeStandIn = sPipes[sPipeCount].p;
    }
    if (remember) { /* first seen in this run: queued for one batched append at frame end */
        if (sPipeKeysPendingCount < PIPE_CACHE_CAPACITY) {
            sPipeKeysPending[sPipeKeysPendingCount++] = key;
        }
        gGpuNewPipes++;
    }
    {
        int index = sPipeCount++;
        pipe_hash_insert(key, index);
        return index;
    }
}

/* Preload only the recent rolling window, preserving room for new runtime states. */
static void pipelines_preload(void) {
    uint32_t keys[PIPE_PRELOAD_LIMIT];
    FILE *f = fopen(pipeline_file(), "r");
    unsigned key;
    int i, n = 0, count = 0, records = 0;
    uint64_t t0 = gpu_now();

    if (f == NULL) return;
    while (fscanf(f, "%x", &key) == 1) {
        records++;
        if ((key & ~0x7FF7FFFu) == 0) {
            if (!sShadowStencil) key &= ~(1u << 24);
            pipeline_key_remember(keys, &count, PIPE_PRELOAD_LIMIT, key);
        }
    }
    fclose(f);
    /* Compact oversized/duplicated legacy files once; a failed rewrite is harmless. */
    if (records != count) pipelines_write_keys(keys, count);
    for (i = 0; i < count; i++) {
        if (sPipeCount == PIPE_PRELOAD_LIMIT) break;
        pipeline_create(keys[i], 0);
        n++;
    }
    fprintf(stderr, "bt3: %d recent pipelines of earlier runs created in %.0f ms (%s)\n",
            n, (double)(gpu_now() - t0) / 1e6, pipeline_file());
}

/* The pipeline of a key gs_draw.c derived from GS state: cached here, created on first sight. */
static int pipe_get(uint32_t key) {
    uint32_t slot;
    if (!sShadowStencil) { key &= ~(1u << 24); }
    slot = pipe_hash_key(key) & (PIPE_HASH_SIZE - 1u);
    while (sPipeHash[slot] != 0) {
        unsigned i = (unsigned)sPipeHash[slot] - 1u;
        gPipeLinearChecks++;
        if (i < (unsigned)sPipeCount && sPipes[i].key == key) {
            gPipeBackendHits++;
            return (int)i;
        }
        slot = (slot + 1u) & (PIPE_HASH_SIZE - 1u);
    }
    gPipeBackendMisses++;
    return pipeline_create(key, 1);
}

/* How a finished picture reaches the display. on = 0: without waiting for it (MAILBOX: no tearing, no wait; else
   IMMEDIATE); on = 1: at its refresh (VSYNC, the settings window's "V-sync"). */
static int sVsyncPending = -1; /* asked for from the settings window: -1 nothing, else 0 / 1 */

static void vsync_apply(int on);

/* From the settings window, which is drawn inside a frame: the swapchain's picture of that frame is already taken,
   and changing how it presents then made the driver crash in the window's own drawing (found by the user: ticking
   "V-sync" closed the game). Kept until the next frame starts (frame_end, before anything of it is acquired). */
void GsGpu_Vsync(int on) {
    sVsyncPending = on != 0;
}

static void vsync_apply(int on) {
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (sDev == NULL || sWindow == NULL) {
        return;
    }
    present_flush();
    gpu_wait_idle_checked("gpu-idle"); /* (nothing of an earlier frame still on its way to the old swapchain) */
    if (!on && SDL_WindowSupportsGPUPresentMode(sDev, sWindow, SDL_GPU_PRESENTMODE_MAILBOX)) {
        mode = SDL_GPU_PRESENTMODE_MAILBOX;
    } else if (!on && SDL_WindowSupportsGPUPresentMode(sDev, sWindow, SDL_GPU_PRESENTMODE_IMMEDIATE)) {
        mode = SDL_GPU_PRESENTMODE_IMMEDIATE;
    }
    SDL_SetGPUSwapchainParameters(sDev, sWindow, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
    fprintf(stderr, "bt3: present mode %s\n", mode == SDL_GPU_PRESENTMODE_MAILBOX ? "mailbox" : mode == SDL_GPU_PRESENTMODE_IMMEDIATE ? "immediate" : "vsync");
}

/* --- init --------------------------------------------------------------------------------------- */

static int vk_init(void) {
    SDL_GPUBufferCreateInfo bi;
    static uint32_t white = 0xFFFFFFFFu;
    const char *gpuName = NULL, *gpuDriverName = NULL, *gpuDriverVersion = NULL, *gpuDriverInfo = NULL;
    int i;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "bt3: SDL_Init: %s\n", SDL_GetError());
        return 0;
    }
    {
        int n = SDL_GetNumGPUDrivers();
        fprintf(stderr, "bt3: SDL GPU drivers available: %d\n", n);
        for (i = 0; i < n; ++i) {
            fprintf(stderr, "bt3: SDL GPU driver %d: %s\n", i, SDL_GetGPUDriver(i));
        }
    }
    /* "bt3-vk:" every 60 frames: the GPU's own time (timestamps) and the parts of handing a frame to the driver
       (port/android/patches). Setting gpu_frame_log=0 turns it off. */
    if (Port_Setting("gpu_frame_log", 1) != 0) {
        SDL_SetHint("BT3_VULKAN_FRAME_LOG", "1");
    }
    sDev = SDL_CreateGPUDevice(SHADER_FORMAT, getenv("BT3_GPU_DEBUG") != NULL, NULL);
    if (sDev == NULL) {
        /* Only when the normal device cannot be made (a GPU without one of the optional features SDL asks for):
           make it again without the features the shaders do not use. Everything else about drawing is left as it
           was; in particular depth clamping stays ON whenever the GPU has it (sNoDepthClamp stays 0), because the
           menus' and the text's 2D pieces carry depth values the fixed depth clip would cut away. */
        SDL_PropertiesID props = SDL_CreateProperties();
        fprintf(stderr, "bt3: Vulkan device creation failed (%s); trying without optional features\n", SDL_GetError());
        if (props != 0) {
            SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, getenv("BT3_GPU_DEBUG") != NULL);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN, false);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, false);
            sDev = SDL_CreateGPUDeviceWithProperties(props);
            if (sDev == NULL) { /* last resort: no depth clamping either; depth is then clipped instead */
                SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, false);
                sDev = SDL_CreateGPUDeviceWithProperties(props);
                sNoDepthClamp = sDev != NULL;
            }
            SDL_DestroyProperties(props);
        }
    }
    if (sDev == NULL) {
        /* Keep this separate from window claiming: passing a NULL device to
           SDL_ClaimWindowForGPUDevice only reports the secondary "Invalid GPU device". */
        fprintf(stderr, "bt3: Vulkan device creation failed: %s\n", SDL_GetError());
        return 0;
    }
    fprintf(stderr, "bt3: Vulkan GPU device created successfully (driver: %s)\n", SDL_GetGPUDeviceDriver(sDev));
    {
        const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        const int hasRgba8 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            SDL_GPU_TEXTURETYPE_2D, usage);
        const int hasR8 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_R8_UNORM,
            SDL_GPU_TEXTURETYPE_2D, usage);
        if (!hasRgba8 || !hasR8) {
            fprintf(stderr, "bt3: Vulkan: required render-target formats unavailable (RGBA8: %d, R8: %d)\n",
                    hasRgba8, hasR8);
            return 0;
        }
    }
    {
        const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        /* Adreno (tile-based, little bandwidth: a 5 to 8 byte D32+S8 plane pair is stored and loaded with every pass
           split) gets the 24-bit depth + 8-bit stencil format by default: the PS2's depth is 24 bits (gsZMax) so
           nothing is lost, and the depth traffic should drop (expected, not yet measured on a device). BT3_VK_D24S8=0 forces the 32-bit format back,
           BT3_VK_D24S8=1 forces D24S8 on any GPU. Chosen from a log of an Adreno 610 at 15 to 22 FPS in a fight. */
        int d24Default = 0;
#if SDL_VERSION_ATLEAST(3, 4, 0)
        {
            SDL_PropertiesID dp = SDL_GetGPUDeviceProperties(sDev);
            if (dp != 0) {
                d24Default = strstr(gpu_family_name(SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_NAME_STRING, NULL),
                                                    SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, NULL),
                                                    SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, NULL)),
                                    "Adreno") != NULL;
            }
        }
#endif
        const int wantD24 = getenv("BT3_VK_D24S8") != NULL ? atoi(getenv("BT3_VK_D24S8")) != 0 : d24Default;
        fprintf(stderr, "bt3: depth format: D24S8 %s (Adreno default %d, BT3_VK_D24S8 %s); D24S8 supported %d\n",
                wantD24 ? "wanted" : "not wanted", d24Default, getenv("BT3_VK_D24S8") != NULL ? getenv("BT3_VK_D24S8") : "unset",
                SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D, usage) ? 1 : 0);
        const int hasD32S8 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT,
            SDL_GPU_TEXTURETYPE_2D, usage);
        const int hasD32 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
            SDL_GPU_TEXTURETYPE_2D, usage);
        const int hasD24S8 = SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT,
            SDL_GPU_TEXTURETYPE_2D, usage);

        /* Prefer the original 32-bit depth precision. D24S8 is a supported fallback,
           not an assumption: every candidate must support both attachment and sampling use. */
        sShadowStencil = 0;
        if (wantD24 && hasD24S8) {
            sDepthFormat = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
            sShadowStencil = 1;
            fprintf(stderr, "bt3: Vulkan: using D24S8 targets (24-bit depth; the default on Adreno, BT3_VK_D24S8)\n");
        } else if (hasD32S8) {
            sDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
            sShadowStencil = 1;
        } else if (hasD32) {
            sDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        } else if (hasD24S8) {
            sDepthFormat = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
            sShadowStencil = 1;
            fprintf(stderr, "bt3: Vulkan: using D24S8 fallback (24-bit depth)\n");
        } else {
            fprintf(stderr, "bt3: Vulkan: no supported sampled depth attachment format\n");
            return 0;
        }
        if (wantD24 && !hasD24S8) {
            fprintf(stderr, "bt3: Vulkan: D24S8 unavailable; keeping the best supported depth format\n");
        }
    }
    if (!sShadowStencil) {
        fprintf(stderr, "bt3: shadow stencil unavailable; flat shadows may show overlapping model parts\n");
    }
    sWindow = GsDraw_WindowCreate(0); /* the shared window: shape, display and full screen decided there */
    if (sWindow == NULL) {
        fprintf(stderr, "bt3: Vulkan window creation failed: %s\n", SDL_GetError());
        return 0;
    }
    if (!SDL_ClaimWindowForGPUDevice(sDev, sWindow)) {
        fprintf(stderr, "bt3: Vulkan could not claim window: %s\n", SDL_GetError());
        return 0;
    }
    sWindowClaimed = 1;
    fprintf(stderr, "bt3: Vulkan window claimed successfully\n");
    /* The game paces itself at 30 frames per second; waiting for the display's own refresh on top of that
       (VSYNC) costs up to a refresh period per frame. Prefer MAILBOX (no tearing, no wait), then IMMEDIATE. */
    vsync_apply(Port_Setting("vsync", 0)); /* (the setting "V-sync" asks for the wait all the same) */
    sVs = shader(SHADER_CODE(kGsVert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    sFs = shader(SHADER_CODE(kGsFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    sFsNz = shader(SHADER_CODE(kGsnzFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    sFsWb = shader(SHADER_CODE(kGswbFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    sFsAny = shader(SHADER_CODE(kGsanyFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    if (sVs == NULL || sFs == NULL || sFsNz == NULL || sFsWb == NULL) {
        fprintf(stderr, "bt3: shaders: %s\n", SDL_GetError());
        return 0;
    }
    SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bi.size = GS_GEOM_VERT_MIN * sizeof(Vtx);
    sVbuf = SDL_CreateGPUBuffer(sDev, &bi);
    sVbufCapacity = sVbuf != NULL ? bi.size : 0;
    for (i = 0; i < 16; i++) {
        SDL_GPUSamplerCreateInfo si;
        SDL_zero(si);
        si.min_filter = si.mag_filter = (i & 1) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        /* The game's own textures have one level. A texture pack's have smaller copies as well, used (bit 3)
           where the texture is on 3D geometry. Not for 2D art: a smaller copy averages neighbouring texels, and
           on a sheet of HUD pieces those are another piece (a strip of the next colour layer showed in a health
           bar once widescreen drew the HUD narrower and the smaller copies came into use). */
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
        si.max_lod = (i & 8) ? 16.0f : 0.0f;
        si.address_mode_u = (i & 2) ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        si.address_mode_v = (i & 4) ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        sSamplers[i] = SDL_CreateGPUSampler(sDev, &si);
    }
    sVu0Vs = shader(SHADER_CODE(kVu0Vert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    sVu4Vs = shader(SHADER_CODE(kVu4Vert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    sVu6Vs = shader(SHADER_CODE(kVu6Vert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    sVu0SsboVs = shader_storage(SHADER_CODE(kVu0_ssboVert), SDL_GPU_SHADERSTAGE_VERTEX, 1);
    sVu4SsboVs = shader_storage(SHADER_CODE(kVu4_ssboVert), SDL_GPU_SHADERSTAGE_VERTEX, 1);
    sVu6SsboVs = shader_storage(SHADER_CODE(kVu6_ssboVert), SDL_GPU_SHADERSTAGE_VERTEX, 1);
    bi.size = GS_GEOM_VU_VERT_MIN * 48u;
    sVuVbuf = SDL_CreateGPUBuffer(sDev, &bi);
    sVuVbufCapacity = sVuVbuf != NULL ? bi.size : 0;
    bi.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    bi.size = GS_GEOM_VU_IDX_MIN * sizeof(uint32_t);
    sVuIbuf = SDL_CreateGPUBuffer(sDev, &bi);
    sVuIbufCapacity = sVuIbuf != NULL ? bi.size : 0;
    bi.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    bi.size = GS_GEOM_UNIFORM_MIN * sizeof(Vu0Uniform);
    for (i = 0; i < 3; i++) { sVuUniformBuf[i] = SDL_CreateGPUBuffer(sDev, &bi); }
    for (i = 0; i < 3; i++) sVuUniformCapacity[i] = sVuUniformBuf[i] != NULL ? bi.size : 0;
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bi.size = MAX_VU_UNIFORMS * sizeof(uint32_t);
    sVuIndexVbuf = SDL_CreateGPUBuffer(sDev, &bi);
    sVuIndexUploaded = 0;
    sVuStorageOn = sizeof(Vu0Uniform) == 400 && sVu0SsboVs != NULL && sVu4SsboVs != NULL &&
                   sVu6SsboVs != NULL && sVuUniformBuf[0] != NULL && sVuUniformBuf[1] != NULL &&
                   sVuUniformBuf[2] != NULL && sVuIndexVbuf != NULL;
    if (sVuStorageOn) {
        for (i = 0; i < MAX_VU_UNIFORMS; i++) { sVuUniformIndices[i] = (uint32_t)i; }
        fprintf(stderr, "bt3: VU uniforms use an SSBO and persistent instance-rate index (400-byte std430 records)\n");
    } else {
        fprintf(stderr, "bt3: VU SSBO unavailable; keeping the original UBO path (%s)\n", SDL_GetError());
    }
    /* Keep the proven 32-bit path by default; opt in to 16-bit when this frame fits. */
    sForce32BitVuIndices = Port_Setting("gpu_vu_index16", 0) == 0;
    fprintf(stderr, "bt3: Vulkan-only optimizations on: render area, clear area, depth discard, pass merge, 32-bit VU indices (present thread: Mali only)\n");
    fprintf(stderr, "bt3: VU index format: %s%s\n",
            sForce32BitVuIndices ? "32-bit" : "16-bit when possible",
            sForce32BitVuIndices ? " (experimental CPU-conversion bypass)" : "");
    {
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = ci.height = 1;
        ci.layer_count_or_depth = 1;
        ci.num_levels = 1;
        sWhite = SDL_CreateGPUTexture(sDev, &ci);
        sPending[sPendingCount].tex = sWhite;
        sPending[sPendingCount].bytes = sPending[sPendingCount].level = 0;
        sPending[sPendingCount].w = sPending[sPendingCount].h = 1;
        sPending[sPendingCount].px = malloc(4);
        sPending[sPendingCount].owns = 1;
        if (sPending[sPendingCount].px == NULL) {
            fprintf(stderr, "bt3: white texture upload allocation failed\\n");
            return 0;
        }
        memcpy(sPending[sPendingCount].px, &white, 4);
        sPendingCount++;
    }
    {   /* native outline: destination minus source on the colour channels */
        SDL_GPUShader *vs = sFxVs = shader(SHADER_CODE(kFxVert), SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
        SDL_GPUShader *fs = shader(SHADER_CODE(kOutlineFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
        SDL_GPUColorTargetDescription cd;
        SDL_GPUGraphicsPipelineCreateInfo ci;
        SDL_zero(cd);
        SDL_zero(ci);
        cd.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        cd.blend_state.enable_blend = true;
        cd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        cd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        cd.blend_state.color_blend_op = SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
        cd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        cd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        cd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        cd.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
        cd.blend_state.enable_color_write_mask = true;
        ci.vertex_shader = vs;
        ci.fragment_shader = fs;
        ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        ci.target_info.color_target_descriptions = &cd;
        ci.target_info.num_color_targets = 1;
        sOutlinePipe = vs && fs ? SDL_CreateGPUGraphicsPipeline(sDev, &ci) : NULL;
        if (fs != NULL) {
            SDL_ReleaseGPUShader(sDev, fs);
            fs = NULL;
        }
        if (sOutlinePipe == NULL) {
            fprintf(stderr, "bt3: outline pipeline: %s\n", SDL_GetError());
            return 0;
        }
        /* native alpha key: the tint blended by its own alpha, colour channels only */
        fs = shader(SHADER_CODE(kAlphakeyFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
        cd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        cd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        cd.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        ci.fragment_shader = fs;
        sKeyPipe = fs ? SDL_CreateGPUGraphicsPipeline(sDev, &ci) : NULL;
        if (fs != NULL) {
            SDL_ReleaseGPUShader(sDev, fs);
            fs = NULL;
        }
        if (sKeyPipe == NULL) {
            fprintf(stderr, "bt3: alpha key pipeline: %s\n", SDL_GetError());
            return 0;
        }
        /* the look pass: the picture's colours replaced, alpha (the objects' numbers) kept. Without it the picture
           stays as the game draws it. */
        fs = shader(SHADER_CODE(kGradeFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
        cd.blend_state.enable_blend = false;
        ci.fragment_shader = fs;
        sGradePipe = fs ? SDL_CreateGPUGraphicsPipeline(sDev, &ci) : NULL;
        if (fs) { SDL_ReleaseGPUShader(sDev, fs); }
        if (sGradePipe == NULL) {
            fprintf(stderr, "bt3: look pipeline: %s (the colours stay as they are)\n", SDL_GetError());
        }
        if (SDL_GPUTextureSupportsFormat(sDev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET)) {
            /* the scene's average, followed slowly: new * k + old * (1 - k), k the blend constant */
            SDL_GPUColorTargetDescription ad = cd;
            SDL_GPUGraphicsPipelineCreateInfo ai = ci;
            SDL_GPUSamplerCreateInfo si;
            SDL_GPUTextureCreateInfo tci;
            ad.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
            ad.blend_state.enable_blend = true;
            ad.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
            ad.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR;
            ad.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            ad.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            ad.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            ad.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            ad.blend_state.enable_color_write_mask = false;
            ai.target_info.color_target_descriptions = &ad;
            fs = shader(SHADER_CODE(kAvgFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
            ai.fragment_shader = fs;
            sAvgPipe = fs ? SDL_CreateGPUGraphicsPipeline(sDev, &ai) : NULL;
            if (fs) { SDL_ReleaseGPUShader(sDev, fs); }
            SDL_zero(si);
            si.min_filter = SDL_GPU_FILTER_LINEAR;
            si.mag_filter = SDL_GPU_FILTER_LINEAR;
            si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
            si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.max_lod = 1000.0f;
            sGradeSampler = SDL_CreateGPUSampler(sDev, &si);
            SDL_zero(tci);
            tci.type = SDL_GPU_TEXTURETYPE_2D;
            tci.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
            tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            tci.width = tci.height = 1;
            tci.layer_count_or_depth = 1;
            tci.num_levels = 1;
            sBalance = SDL_CreateGPUTexture(sDev, &tci);
            if (sAvgPipe == NULL || sGradeSampler == NULL || sBalance == NULL) {
                fprintf(stderr, "bt3: look balance: %s (the colours stay as they are)\n", SDL_GetError());
                if (sGradePipe) { SDL_ReleaseGPUGraphicsPipeline(sDev, sGradePipe); sGradePipe = NULL; }
            }
        } else {
            fprintf(stderr, "bt3: look balance: RGBA16F render target unavailable (the colours stay as they are)\n");
        }
        cd.blend_state.enable_blend = true;
    }
    sDclutFs = shader(SHADER_CODE(kDclutFrag), SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
    copies_create();
#if SDL_VERSION_ATLEAST(3, 4, 0)
    {   /* the graphics card's name, for F1 > Video */
        SDL_PropertiesID props = SDL_GetGPUDeviceProperties(sDev);
        if (props != 0) {
            gpuName = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_NAME_STRING, NULL);
            gpuDriverName = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, NULL);
            gpuDriverVersion = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, NULL);
            gpuDriverInfo = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, NULL);
        }
    }
#endif
    if (!Ui_Init(sWindow, sDev, NULL, gpuName)) {
        fprintf(stderr, "bt3: the settings window could not be set up\n");
    }
    {
        const char *name = gpuName != NULL ? gpuName : "(not reported)";
        const char *driverName = gpuDriverName != NULL ? gpuDriverName : "(not reported)";
        const char *driverVersion = gpuDriverVersion != NULL ? gpuDriverVersion : "(not reported)";
        const char *driverInfo = gpuDriverInfo != NULL ? gpuDriverInfo : "(not reported)";
        sPresentAllowed = strstr(gpu_family_name(gpuName, gpuDriverName, gpuDriverInfo), "Mali") != NULL;
        fprintf(stderr,
                "bt3: GPU adapter: API=Vulkan; family=%s; device=%s; driver_name=%s; driver_version=%s; driver_info=%s; vendorID/deviceID=not exposed by SDL GPU properties\n",
                gpu_family_name(gpuName, gpuDriverName, gpuDriverInfo), name, driverName, driverVersion, driverInfo);
    }
    fprintf(stderr, "bt3: %d logical processors, %d MB of memory\n", SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM());
    pipelines_preload();
    return 1;
}

/* --- the frame ---------------------------------------------------------------------------------- */

/* The frame's clear, as the game draws it: an untextured, unblended black rectangle over the whole of its scissor,
   written whatever the depth test, at one depth (the first draw of a fight's picture: two triangles at the depth
   just above the farthest). Drawn, it is a pass of colour, alpha byte and depth over the whole picture through the
   shader that writes its own depth (8% of a fight frame on an integrated chip at 2x); the same values cleared by the
   render pass cost next to nothing. `depth`: what gs.frag would have written (its rounding to the depth buffer's
   whole numbers, worked out the same way). The whole texture is cleared, not only the scissor: nothing of a
   picture lies outside it (every draw on it is held inside), and outside it only the depth differs, which nothing
   reads. BT3_FAST_CLEAR=0: drawn as before. */
static int clear_draw(const GsDraw *d, float *depth) {
    static int on = -1;
    uint32_t key, j;
    const Vtx *v;
    float x0, y0, x1, y1, z;

    if (on < 0) { on = getenv("BT3_FAST_CLEAR") != NULL ? atoi(getenv("BT3_FAST_CLEAR")) : 1; }
    if (!on || d->native || d->vu || d->wall || d->mode[0] != 0 || d->mode[3] != 0 || d->misc[1] != 0.0f || d->misc[2] != 0.0f ||
        d->count != 6 || d->scissor[0] != 0 || d->scissor[1] != 0) {
        return 0;
    }
    key = sPipes[d->pipeline].key;
    /* no blending, depth test "always" (1), depth written, all four channels, GS vertices, no stencil */
    if ((key & 0x3FFu) != 0 || ((key >> 10) & 3) != 1 || !((key >> 12) & 1) || ((key >> 16) & 0xF) != 0xF || ((key >> 20) & 3) != 0 ||
        (key & (1u << 24)) != 0) {
        return 0;
    }
    v = &gsVerts[d->first];
    z = v[0].z;
    x0 = y0 = 1e9f;
    x1 = y1 = -1e9f;
    for (j = 0; j < 6; j++) {
        if (v[j].r != 0 || v[j].g != 0 || v[j].b != 0 || v[j].a != 0 || v[j].z != z) {
            return 0;
        }
        if (v[j].x < x0) { x0 = v[j].x; }
        if (v[j].x > x1) { x1 = v[j].x; }
        if (v[j].y < y0) { y0 = v[j].y; }
        if (v[j].y > y1) { y1 = v[j].y; }
    }
    /* the two triangles of the rectangle (0,0)..(x1,y1), and that rectangle is the scissor and the whole screen at
       least (a view of the split screen clears its half: a clear of the texture would take the other half too) */
    if (x0 != 0.0f || y0 != 0.0f || x1 < 512.0f || y1 < 448.0f ||
        x1 * (float)SCALE != (float)d->scissor[2] || y1 * (float)SCALE != (float)d->scissor[3] ||
        !(v[0].x != v[1].x || v[0].y != v[1].y) || (v[0].x == v[1].x && v[1].x == v[2].x) || (v[3].x == v[4].x && v[4].x == v[5].x)) {
        return 0;
    }
    {   /* the area of the two triangles together is the rectangle's: they do not overlap and leave nothing out */
        float a = 0.0f;
        int t;
        for (t = 0; t < 2; t++) {
            const Vtx *p = &v[t * 3];
            a += fabsf((p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y)) * 0.5f;
        }
        if (a != x1 * y1) {
            return 0;
        }
    }
    if (gsZMax > 0.0f && gsZMax < 2.0e7f) { /* (gs.frag, its end) */
        float zn = floorf(z * gsZMax), zq = zn / gsZMax;
        *depth = zq > z ? (zn - 1.0f) / gsZMax : zq;
    } else {
        *depth = z;
    }
    return 1;
}

/* The part of the alpha bytes that copy `k` (a native 4) has to hold: what the passes reading the copy (the table
   passes, the outline and the see-through tint) read before the next copy is taken. Each of them draws inside its
   scissor and reads its own place, the outline also up to 8 texels across and one PS2 pixel up and down: the
   scissors together, with that much more on every side. The whole buffer was copied, 2048 x 2048 at 2x, for a
   picture of 1024 x 896. 0 = no pass reads it: then the whole buffer, as before (BT3_AUX_COPY_WHOLE=1: always). */
static int aux_region(uint32_t k, int *rx, int *ry, int *rw, int *rh) {
    static int whole = -1;
    int W = (int)(GS_W * SCALE), H = (int)(GS_H * SCALE), m = 8 + (int)ceilf(2.0f * SCALE), x0 = W, y0 = H, x1 = 0, y1 = 0, any = 0;
    uint32_t i;

    if (whole < 0) { whole = getenv("BT3_AUX_COPY_WHOLE") != NULL; }
    for (i = k + 1; !whole && i < gsDrawCount && gsDraws[i].native != 4; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->native == 3 || d->native == 1 || d->native == 2) {
            if (d->scissor[0] < x0) { x0 = d->scissor[0]; }
            if (d->scissor[1] < y0) { y0 = d->scissor[1]; }
            if (d->scissor[0] + d->scissor[2] > x1) { x1 = d->scissor[0] + d->scissor[2]; }
            if (d->scissor[1] + d->scissor[3] > y1) { y1 = d->scissor[1] + d->scissor[3]; }
            any = 1;
        }
    }
    if (whole || !any) {
        return 0;
    }
    x0 = x0 - m < 0 ? 0 : x0 - m;
    y0 = y0 - m < 0 ? 0 : y0 - m;
    x1 = x1 + m > W ? W : x1 + m;
    y1 = y1 + m > H ? H : y1 + m;
    if (x1 <= x0 || y1 <= y0) {
        return 0;
    }
    *rx = x0, *ry = y0, *rw = x1 - x0, *rh = y1 - y0;
    return 1;
}

/* Where each draw's alpha bytes are read again (aux_plan). A draw writes them as the GS does, into their own
   buffer next to the colour (sTgAux); they are read only by the copies a native 4 (for the outline and the
   see-through tint) and a native 5 (the destination alpha test) take, each of a known part of the buffer
   (aux_region, GsDraw_DateRegion). Past the last copy that covers a place, what a draw writes there is never
   read: the next frame of that buffer begins with its clear. An ultimate's flash, its rays and the aura's
   glow are drawn there, after the last copy of the whole screen (only the HUD's bars are tested later): some
   fifty additive layers over the whole picture in the heaviest frames, each pixel of them read and written
   again, the byte with it. So those draws, or the parts of them outside the places still read, are drawn with
   a pipeline that leaves the byte alone (key bit 26). The picture is the same. sAuxNeed: the rectangle (at
   SCALE) of each draw where its byte is read later, empty when nowhere. BT3_AUX_ALL=1: every draw writes it. */
static int16_t sAuxNeed[MAX_DRAWS][4];
static uint8_t sAuxBegan[MAX_TARGETS]; /* the previous frame of the buffer began with the clear */
/* Android: off unless the setting "gpu_aux_plan" asks for it. Phone GPUs are tile-based: the byte is written in the
   tile's own memory, so leaving it out saves next to no bandwidth, while the plan costs extra pipeline changes and
   draws up to five calls for one (the split), most of them during big effects. Without it every draw writes the byte,
   as the GS does (what BT3_AUX_ALL=1 does elsewhere). */
static int aux_plan_on(void) {
    static int on = -1;
    if (on < 0) {
        extern int Port_Setting(const char *name, int def);
        on = getenv("BT3_AUX_ALL") == NULL && Port_Setting("gpu_aux_plan", 0) != 0;
    }
    return on;
}
static void aux_plan(void) {
    int W = GS_W * SCALE, H = GS_H * SCALE, u[MAX_TARGETS][4], first[MAX_TARGETS], t;
    float z;
    uint32_t i;

    for (t = 0; t < MAX_TARGETS; t++) { first[t] = -1, u[t][0] = 0, u[t][1] = 0, u[t][2] = W, u[t][3] = H; }
    for (i = 0; i < gsDrawCount; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->native == 0 && first[d->target] < 0) { first[d->target] = (int)i; }
    }
    /* A buffer that does not begin with the clear, or did not the frame before: its bytes may be read in a frame
       to come before anything covers them, so everything is kept. */
    for (t = 0; t < MAX_TARGETS; t++) {
        int began;
        if (first[t] < 0) { continue; }
        began = clear_draw(&gsDraws[first[t]], &z);
        if (began && sAuxBegan[t]) { u[t][0] = W, u[t][1] = H, u[t][2] = 0, u[t][3] = 0; }
        sAuxBegan[t] = (uint8_t)began;
    }
    for (i = gsDrawCount; i-- > 0;) {
        const GsDraw *d = &gsDraws[i];
        int *r = u[d->target], x0, y0, x1, y1;
        if (d->native == 4 || d->native == 5) {
            int rx, ry, rw, rh;
            if (d->native == 4 ? aux_region(i, &rx, &ry, &rw, &rh) : GsDraw_DateRegion(i, &rx, &ry, &rw, &rh)) {
                if (rx < r[0]) { r[0] = rx; }
                if (ry < r[1]) { r[1] = ry; }
                if (rx + rw > r[2]) { r[2] = rx + rw; }
                if (ry + rh > r[3]) { r[3] = ry + rh; }
            } else if (d->native == 4 && getenv("BT3_AUX_COPY_WHOLE") != NULL) { /* (the whole buffer copied: aux_region) */
                r[0] = 0, r[1] = 0, r[2] = W, r[3] = H;
            }
            continue;
        }
        if (d->native) {
            continue;
        }
        x0 = d->scissor[0], y0 = d->scissor[1], x1 = d->scissor[0] + d->scissor[2], y1 = d->scissor[1] + d->scissor[3];
        if (!d->vu) { /* its vertices' box (GS pixels), a pixel wider on every side */
            float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
            uint32_t j;
            for (j = 0; j < d->count; j++) {
                const Vtx *v = &gsVerts[d->first + j];
                if (v->x < bx0) { bx0 = v->x; }
                if (v->x > bx1) { bx1 = v->x; }
                if (v->y < by0) { by0 = v->y; }
                if (v->y > by1) { by1 = v->y; }
            }
            if (d->count > 0 && bx0 > -1e6f && bx1 < 1e6f && by0 > -1e6f && by1 < 1e6f) {
                int margin = (int)ceilf(SCALE);
                int b0 = (int)floorf(bx0 * SCALE) - margin, c0 = (int)floorf(by0 * SCALE) - margin;
                int b1 = (int)ceilf(bx1 * SCALE) + margin, c1 = (int)ceilf(by1 * SCALE) + margin;
                if (b0 > x0) { x0 = b0; }
                if (c0 > y0) { y0 = c0; }
                if (b1 < x1) { x1 = b1; }
                if (c1 < y1) { y1 = c1; }
            }
        }
        if (r[0] > x0) { x0 = r[0]; }
        if (r[1] > y0) { y0 = r[1]; }
        if (r[2] < x1) { x1 = r[2]; }
        if (r[3] < y1) { y1 = r[3]; }
        if (x1 <= x0 || y1 <= y0) { x0 = y0 = x1 = y1 = 0; }
        sAuxNeed[i][0] = (int16_t)x0, sAuxNeed[i][1] = (int16_t)y0, sAuxNeed[i][2] = (int16_t)x1, sAuxNeed[i][3] = (int16_t)y1;
        if (clear_draw(d, &z)) { /* before the clear nothing of this buffer is read again */
            r[0] = W, r[1] = H, r[2] = 0, r[3] = 0;
        }
    }
}
static int pipe_no_aux(int p) {
    if (sPipes[p].noAux == 0) {
        int q = pipe_get(sPipes[p].key | 1u << 26);
        sPipes[p].noAux = q >= 0 && sPipes[q].key == (sPipes[p].key | 1u << 26) ? q + 1 : p + 1;
    }
    return sPipes[p].noAux - 1;
}

/* Render area (Android, with the patched SDL: port/android/patches). A target is 1024 x 1024 GS pixels, the picture
   512 x 448 of it; a tile-based GPU loads and stores every tile of a pass's render area, and a fight frame has dozens of
   passes (each copy of the alpha bytes ends one). The passes that load what is there are limited to the corner that
   holds every scissor of the target's draws in this frame (rounded up to 64 pixels, more than any tile): the rest is
   not drawn to, so leaving it where it is gives the same picture. Passes that clear keep the whole texture.
   The setting "gpu_render_area" = 0 turns it off (on by default since a device log showed 453 -> 47 MB stored and loaded per fight frame and 76 -> 47 ms between frames). */
static int render_area_on(void) {
    static int on = -1;
    if (on < 0) {
        on = 1; /* always on (the launcher no longer has a switch for it) */
    }
    return on;
}
/* Options that can leave a visible trace, all off unless asked for (Ajustes > Rendimiento shows the warnings):
     gpu_clear_area    the passes that clear are limited to the corner the frame's draws can reach (as the passes that
                       load already are). Outside it the texture keeps what an earlier frame left there: if anything
                       samples that part (a full-screen effect, a copy of the whole page) it can show old pixels.
     gpu_depth_discard the last pass on a target in a frame does not store its depth (the chip writes less). A later
                       frame that loads that depth without clearing it first (a target the game keeps) sees garbage.
     gpu_time_probe    diagnostic: one frame in 30 waits for the chip to be idle and times that frame alone (stalls). */
static int opt_setting(const char *name, const char *env) {
    extern int Port_Setting(const char *name, int def);
    /* the options that cut work without a visible trace are always on; only the diagnostic one stays a switch */
    if (strcmp(name, "gpu_time_probe") != 0) { return 1; }
    return (getenv(env) != NULL ? atoi(getenv(env)) : Port_Setting(name, 0)) != 0;
}
/* Off by default (setting gpu_date_share, Opciones > Rendimiento): it gives more frames but can show small graphic differences, so it is the player's choice: one copy of the alpha bytes per target and
   frame for the runs of draws that test them (TEST.DATE), not one per run. The copy of every run ends the render pass,
   and on a Mali a fight frame's ~14 of them cost ~12 ms (gpu-lab-nodate). A later run then reads the bytes as they were
   at the first copy, not as the draws between had left them: the stage layers that test them can differ in places. */
static int date_share_on(void) {
    static int on = -1;
    extern int Port_Setting(const char *name, int def);
    if (on < 0) { on = (Port_Setting("gpu_date_share", 0)) != 0; }
    return on;
}
static int clear_area_on(void) {
    static int on = -1;
    if (on < 0) { on = opt_setting("gpu_clear_area", "BT3_GPU_CLEAR_AREA"); }
    return on;
}
static int depth_discard_on(void) {
    static int on = -1;
    if (on < 0) { on = opt_setting("gpu_depth_discard", "BT3_GPU_DEPTH_DISCARD"); }
    return on;
}
static uint32_t sPlainKey[48], sPlainBucket[48], sPlainN[48]; /* the plain-draw classes of the gpu-plain line */
static int sPlainSrc[48];
static double sPlainShare[48];
static unsigned sPlainClasses;
static uint32_t sFillKey[48]; /* the draw classes of the area diagnostic (vk_frame_end) */
static double sFillPx[48];
static unsigned sFillN[48], sFillBig[48], sFillClasses;
static int time_probe_on(void) {
    static int on = -1;
    if (on < 0) { on = opt_setting("gpu_time_probe", "BT3_GPU_TIME_PROBE"); }

    return on;
}

/* Diagnostic only (inside gpu_time_probe): one frame in 30, 10 frames after the gpu-alone one, is drawn with every scissor
   cut to one pixel and timed the same way ("gpu-lab"). What is left of its chip time is the work that does not depend on
   how many pixels are filled (draw and state costs, vertex work, the passes); the difference to gpu-alone is the fill.
   That frame's picture is wrong on purpose. Kind 2 (gpu-lab-nodraw) skips every draw call but keeps the render passes,
   their loads and stores: what is left is the cost of the passes themselves. */
/* Kinds 10 to 13 (frames 22, 23, 27 and 28 of 30): the frame as it is without one class of draws, so that what each costs
   the chip is what the frame loses: 10 the fighters' vertex-program draws (program 0 and its layers), 11 the stage's
   (program 4), 12 the other vertex-program draws (program 6, the stage's fans), 13 the plain draws (2D, the HUD, text,
   shadows and effects drawn as sprites). */
/* Kinds 14 to 16 (frames 1, 2 and 4 of 30) split the plain draws of 13: 14 without those that take a frame buffer as their
   texture (the game's own blurs, glare and cross-fades drawn as sprites), 15 without those that cover more than a
   quarter of the 512 x 448 picture (big sprites: fills, smoke, auras), 16 without those into a target other than the
   one shown (work buffers, shadow and reflection maps). */
static int lab_frame(void);
/* The box of a plain draw on the picture as a share of the 512 x 448 picture (0 when it cannot be worked out). */
static float lab_plain_share(const GsDraw *d) {
    if (d->count >= 3 && d->first + d->count <= gsVertCount) {
        const Vtx *v = &gsVerts[d->first];
        float x0 = v[0].x, x1 = v[0].x, y0 = v[0].y, y1 = v[0].y;
        uint32_t i;

        for (i = 1; i < d->count; i++) {
            x0 = v[i].x < x0 ? v[i].x : x0;
            x1 = v[i].x > x1 ? v[i].x : x1;
            y0 = v[i].y < y0 ? v[i].y : y0;
            y1 = v[i].y > y1 ? v[i].y : y1;
        }
        return (x1 - x0) * (y1 - y0) / ((float)GS_W * (float)GS_H * (float)SCALE * (float)SCALE);
    }
    return 0.0f;
}
/* Kinds 17 to 20 (frames 6, 7, 9 and 11 of 30) split the plain draws further, to see what the part of them that does not
   sample a frame buffer is made of: 17 without the untextured ones (fills, bars, fades), 18 without the tiny ones (under
   2% of the picture: text, icons, particles), 19 without the small ones (2% to 8%), 20 without the medium ones (8% to 25%).
   (A textured draw samples GS memory or a frame buffer; those that sample a frame buffer stay, kind 14 has them.) */
static int lab_skip_plain_raw(const GsDraw *d);
static struct { uint32_t key; int mode; unsigned n; float share; } sLabSk[8]; /* what the lab frame left out, by pipeline key and texture mode */
static unsigned sLabSkClasses, sLabSkDraws;
static float sLabSkShare;
static int lab_skip_plain(const GsDraw *d) {
    int skip = lab_skip_plain_raw(d);

    if (skip) {
        uint32_t key = d->pipeline >= 0 ? sPipes[d->pipeline].key : 0u;
        unsigned c;
        float share = lab_plain_share(d);

        for (c = 0; c < sLabSkClasses && !(sLabSk[c].key == key && sLabSk[c].mode == d->mode[0]); c++) {}
        if (c == sLabSkClasses && c < 8) { sLabSk[c].key = key; sLabSk[c].mode = d->mode[0]; sLabSk[c].n = 0; sLabSk[c].share = 0.0f; sLabSkClasses++; }
        if (c < 8) { sLabSk[c].n++; sLabSk[c].share += share; }
        sLabSkDraws++;
        sLabSkShare += share;
    }
    return skip;
}
static int lab_skip_plain_raw(const GsDraw *d) {
    int k = lab_frame();
    float share;

    if (d->native != 0 || d->vu != 0 || k < 14 || k > 20) {
        return 0;
    }
    if (k == 14) {
        return d->tex_is_target;
    }
    if (k == 16) {
        return d->target >= 0 && gsTargets[d->target].fbp != (uint32_t)gGsMainFbp;
    }
    if (k == 17) {
        return d->mode[0] == 0;
    }
    share = lab_plain_share(d);
    if (k == 15) {
        return share > 0.25f;
    }
    if (d->tex_is_target || share <= 0.0f) {
        return 0;
    }
    return k == 18 ? share < 0.02f : k == 19 ? (share >= 0.02f && share < 0.08f) : (share >= 0.08f && share <= 0.25f);
}
static int lab_frame(void) { /* 1: scissors cut to one pixel (frame 25 of 30); 2: no draw call at all, the passes kept (frame 20);
                                3: as 2 and no pass loads or stores its attachments (frame 10): what is left is the fixed cost of a pass;
                                4: nothing replayed (frame 5): the uploads; 5: as 3 and no native operation either: no copies, blits or effects (frame 0) */
    return time_probe_on() ? (gGsFrame % 30 == 25 ? 1 : gGsFrame % 30 == 20 ? 2 : gGsFrame % 30 == 10 ? 3 : gGsFrame % 30 == 5 ? 4 : gGsFrame % 30 == 0 ? 5 : gGsFrame % 30 == 3 ? 6 : gGsFrame % 30 == 8 ? 7 : gGsFrame % 30 == 12 ? 8 : gGsFrame % 30 == 18 ? 9 : gGsFrame % 30 == 22 ? 10 : gGsFrame % 30 == 23 ? 11 : gGsFrame % 30 == 27 ? 12 : gGsFrame % 30 == 28 ? 13 : gGsFrame % 30 == 1 ? 14 : gGsFrame % 30 == 2 ? 15 : gGsFrame % 30 == 4 ? 16 : gGsFrame % 30 == 6 ? 17 : gGsFrame % 30 == 7 ? 18 : gGsFrame % 30 == 9 ? 19 : gGsFrame % 30 == 11 ? 20 : 0) : 0;
}
/* Kind 6 (frame 3 of 30, gpu-lab-zraster): the frame as it is, but the draws that write depth take the fragment shader
   without a depth output (bit 23: the rasterizer's own depth), which an early depth test can reject hidden pixels before
   shading. What it saves against gpu-alone is the most a "depth from the rasterizer" option could win; the picture of
   that frame is not quite right (the depth is not rounded to whole numbers). */
static int pipe_get(uint32_t key);
static int lab_zpipe(int p) {
    uint32_t k = sPipes[p].key;
    int q;
    if (!(k & (1u << 12)) || (k & (1u << 23)) || (k & (1u << 22)) || (k & (1u << 24))) { return p; }
    q = pipe_get(k | 1u << 23);
    return q >= 0 && sPipes[q].key == (k | 1u << 23) ? q : p;
}
/* Native Vulkan path: use rasterizer depth for depth-writing draws.
   This code is only used by the Vulkan renderer; OpenGL ES keeps its own depth path. */
static int raster_depth_on(void) {
    return 1;
}
static int lab_nodraw(void) { int k = lab_frame(); return k == 2 || k == 3 || k == 5; }
static void lab_dontcare(SDL_GPUColorTargetInfo *c, int n, SDL_GPUDepthStencilTargetInfo *d) {
    int i;
    if (lab_frame() != 3 && lab_frame() != 5) { return; }
    for (i = 0; i < n; i++) { c[i].load_op = SDL_GPU_LOADOP_DONT_CARE; c[i].store_op = SDL_GPU_STOREOP_DONT_CARE; }
    d->load_op = SDL_GPU_LOADOP_DONT_CARE; d->store_op = SDL_GPU_STOREOP_DONT_CARE;
}
static unsigned sDiscardN, sClearAreaN; /* passes that skipped the depth store / cleared only an area, in 30 frames */
static uint64_t sAloneNs, sAloneSubmitNs;
static unsigned sAloneN, sAloneDone;


/* Where a draw (or native) writes the alpha bytes of its target, as a box at SCALE, a little wider than the vertices (the
   margin GsDraw_DateRegion uses); 0 when it writes nothing. Draws placed by a vertex program or drawn anew count as their
   scissor, anything not known as the whole buffer: the box only ever errs on the large side. */
static int draw_alpha_box(const GsDraw *d, int *b) {
    int W = GS_W * SCALE, H = GS_H * SCALE;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    uint32_t j;

    b[0] = 0, b[1] = 0, b[2] = W, b[3] = H;
    if (d->native != 0) { return 1; }
    if (d->vu || d->wall) {
        if (d->scissor[2] <= 0 || d->scissor[3] <= 0) { return 0; }
        b[0] = d->scissor[0], b[1] = d->scissor[1], b[2] = d->scissor[0] + d->scissor[2], b[3] = d->scissor[1] + d->scissor[3];
        return 1;
    }
    if (d->count == 0 || d->first + d->count > gsVertCount) { return 1; }
    for (j = 0; j < d->count; j++) {
        const Vtx *v = &gsVerts[d->first + j];
        if (!(v->x == v->x) || !(v->y == v->y)) { return 1; }
        if (v->x < x0) { x0 = v->x; }
        if (v->x > x1) { x1 = v->x; }
        if (v->y < y0) { y0 = v->y; }
        if (v->y > y1) { y1 = v->y; }
    }
    x0 = (x0 - 2.0f) * (float)SCALE, y0 = (y0 - 2.0f) * (float)SCALE;
    x1 = (x1 + 2.0f) * (float)SCALE, y1 = (y1 + 2.0f) * (float)SCALE;
    if (x1 < 0.0f || y1 < 0.0f || x0 > (float)W || y0 > (float)H) { return 0; }
    b[0] = x0 < 0.0f ? 0 : (int)x0;
    b[1] = y0 < 0.0f ? 0 : (int)y0;
    b[2] = x1 > (float)W ? W : (int)x1 + 1;
    b[3] = y1 > (float)H ? H : (int)y1 + 1;
    return 1;
}
/* Pass merge (always on in the Android build; the draws are rescheduled by dependency): the frame's draws alternate between a dozen targets
   (about 40 passes of a fight frame), and each pass costs the chip a fixed amount. Between two barriers (a native
   effect or copy, a draw that samples a frame buffer as texture) no draw reads what another target holds, so the draws
   of one target keep their order and the runs are regrouped by target: the same pictures, in fewer passes. The target
   that the barrier before the run belongs to stays first (what follows a copy of its bytes is found by position). */
static int pass_merge_on(void) {
    static int on = -1;
    if (on < 0) { on = opt_setting("gpu_pass_merge", "BT3_GPU_PASS_MERGE"); }
    return on;
}
static unsigned long long sNatSum[8], sDateSkipped, sDateSkippedArea; /* natives per kind (1..6, 7 = pictures), summed over 30 frames */
static unsigned sMergeBefore, sMergeAfter, sMergeFrames;
/* The colour of which target a draw samples (tex_is_target), -1: none, -2: something not known (a barrier). */
static int merge_reads(const GsDraw *d) {
    int t;
    if (!d->tex_is_target) { return -1; }
    for (t = 0; t < MAX_TARGETS && t < gsTargetCount; t++) {
        if (d->tex == (GsTex)(uintptr_t)sTgCol[t]) { return t; }
    }
    return -2;
}
/* Glare chain trim (experimental, setting gpu_glare_chain: 0 off, 1 (the default) keeps about 3 passes, 2 about half). The game
   averages the scene into a colour with a chain of tiny passes (a 64 x 64 target and its twin, ~14 draws a picture, one
   quad each, each reading the corner of what the one before wrote): a pass of the chip costs the same however small it
   is. A run of such draws keeps its first ones and its last; the last reads the twin the kept one wrote (the number
   kept is chosen so that the buffers match), so every later reader finds its colour where it always was, a little less
   settled than after the whole chain. */
static int glare_chain_level(void) {
    extern int Port_Setting(const char *name, int def);
    return Port_Setting("gpu_glare_chain", 1); /* (read every picture: the launcher can change it while the game waits) */
}
static unsigned sGlareTrimmed, sGlareFrames;
static int glare_link(const GsDraw *d, int prevTarget) { /* a chain draw: one quad into a tiny target from the twin the draw before wrote */
    int src;
    if (d->native || d->vu || d->count != 6 || !d->tex_is_target || d->scissor[2] > 64 || d->scissor[3] > 64 || d->scissor[2] <= 0) { return 0; }
    src = merge_reads(d);
    return src >= 0 && src != d->target && src == prevTarget;
}
static void glare_chain_trim(void) {
    int level = glare_chain_level();
    uint32_t i = 0, o = 0;

    if (level <= 0 || gsDrawCount < 8) { return; }
    while (i < gsDrawCount) {
        uint32_t j = i + 1;
        if (i > 0 && glare_link(&gsDraws[i], gsDraws[i - 1].target) && !gsDraws[i - 1].native) {
            uint32_t len;
            while (j < gsDrawCount && glare_link(&gsDraws[j], gsDraws[j - 1].target)) { j++; }
            len = j - i;
            if (len >= 6) {
                uint32_t want = level >= 2 ? len / 2 : 3, kept;
                if (want < 2) { want = 2; }
                kept = want - 1;                 /* the ones before the last */
                if (((len - 1) & 1u) != (kept & 1u)) { kept++; } /* the last reads the twin the kept one wrote */
                if (kept + 1 < len) {
                    uint32_t k;
                    for (k = 0; k < kept; k++) { gsDraws[o++] = gsDraws[i + k]; }
                    gsDraws[o++] = gsDraws[j - 1];
                    sGlareTrimmed += len - kept - 1;
                    i = j;
                    continue;
                }
            }
        }
        gsDraws[o++] = gsDraws[i];
        i++;
    }
    gsDrawCount = o;
    if (++sGlareFrames % 120 == 0) {
        fprintf(stderr, "gpu: glare chain trim level %d: %.1f draws left out per frame\n", level, (double)sGlareTrimmed / 120.0);
        sGlareTrimmed = 0;
    }
}
static void pass_merge(void) {
    GsDraw *tmp = sPassMergeTmp;
    signed char *rd = sPassMergeReads;
    uint8_t *done = sPassMergeDone;
    uint32_t cap = sPassMergeCapacity;
    uint32_t i = 0, o = 0, before = 0, after = 0;
    int last = -1;
    if (gsDrawCount < 2) { return; }
    if (cap < gsDrawCount) {
        GsDraw *newTmp;
        signed char *newReads;
        uint8_t *newDone;
        size_t drawCount = (size_t)gsDrawCount;

        /* Grow the three scratch arrays as one transaction. A partial growth
           must not leave the cached capacity out of sync with its buffers. */
        if (drawCount > SIZE_MAX / sizeof(*newTmp)) { return; }
        newTmp = (GsDraw *)malloc(drawCount * sizeof(*newTmp));
        if (newTmp == NULL) { return; }
        newReads = (signed char *)malloc(drawCount * sizeof(*newReads));
        if (newReads == NULL) {
            free(newTmp);
            return;
        }
        newDone = (uint8_t *)malloc(drawCount * sizeof(*newDone));
        if (newDone == NULL) {
            free(newReads);
            free(newTmp);
            return;
        }

        free(tmp);
        free(rd);
        free(done);
        tmp = newTmp;
        rd = newReads;
        done = newDone;
        sPassMergeTmp = tmp;
        sPassMergeReads = rd;
        sPassMergeDone = done;
        cap = gsDrawCount;
        sPassMergeCapacity = cap;
    }
    while (i < gsDrawCount) {
        const GsDraw *d = &gsDraws[i];
        uint32_t j, k, left;
        int t, cur;
        uint32_t head[MAX_TARGETS], rhead[MAX_TARGETS];
        int ntg = MAX_TARGETS;
        rd[i] = (signed char)merge_reads(d);
        if (d->native || rd[i] == -2 || d->target < 0 || d->target >= MAX_TARGETS) {
            if (d->target != last) { before++; after++; }
            last = d->target;
            tmp[o++] = *d;
            i++;
            continue;
        }
        /* the window: up to the next barrier */
        for (j = i; j < gsDrawCount; j++) {
            const GsDraw *e = &gsDraws[j];
            rd[j] = (signed char)merge_reads(e);
            if (e->native || rd[j] == -2 || e->target < 0 || e->target >= MAX_TARGETS) { break; }
            done[j] = 0;
            if (j > i && e->target != gsDraws[j - 1].target) { before++; }
        }
        before++;
        left = j - i;
        cur = d->target;
        for (t = 0; t < ntg; t++) { head[t] = rhead[t] = j; }
        for (k = j; k-- > i;) { head[gsDraws[k].target] = k; if (rd[k] >= 0 && rd[k] != gsDraws[k].target) { rhead[rd[k]] = k; } }
        while (left > 0) {
            int pick = -1;
            uint32_t pickIdx = 0xFFFFFFFFu;
            for (t = 0; t < ntg; t++) {
                uint32_t h = head[t];
                int ready;
                if (h >= j) { continue; }
                ready = 1;
                if (rd[h] >= 0 && rd[h] != t && head[rd[h]] < h) { ready = 0; } /* what it samples is still being drawn earlier */
                if (rhead[t] < h) { ready = 0; }                                 /* an earlier draw still samples what it would overwrite */
                if (!ready) { continue; }
                if (t == cur) { pick = t; break; }
                if (h < pickIdx) { pickIdx = h; pick = t; }
            }
            if (pick < 0) { /* (cannot happen: the first draw left has nothing before it to wait for) */
                for (t = 0; t < ntg; t++) { if (head[t] < j && head[t] < pickIdx) { pickIdx = head[t]; pick = t; } }
            }
            {
                uint32_t h = head[pick];
                if (pick != last) { after++; }
                last = pick;
                cur = pick;
                tmp[o++] = gsDraws[h];
                done[h] = 1;
                left--;
                /* next head of the target, and next unscheduled sampler of each target */
                for (k = h + 1; k < j && gsDraws[k].target != pick; k++) { }
                head[pick] = k;
                for (t = 0; t < ntg; t++) {
                    if (rhead[t] == h) {
                        for (k = h + 1; k < j; k++) { if (!done[k] && rd[k] == t && gsDraws[k].target != t) { break; } }
                        rhead[t] = k;
                    }
                }
            }
        }
        i = j;
    }
    if (o != gsDrawCount) { return; }
    memcpy(gsDraws, tmp, sizeof(GsDraw) * (size_t)gsDrawCount);
    sMergeBefore += before;
    sMergeAfter += after;
    if (++sMergeFrames % 120 == 0) {
        fprintf(stderr, "gpu: pass merge: target runs per frame %.1f -> %.1f\n", (double)sMergeBefore / 120.0, (double)sMergeAfter / 120.0);
        sMergeBefore = sMergeAfter = 0;
    }
}
static void render_areas(int w[MAX_TARGETS], int h[MAX_TARGETS]);
/* Nothing after the pass begun at draw n reads the depth of its target in this frame: the rest of its run holds no
   native operation (they sample the depth, and end the pass), no second pass (a stencil shadow start, a frame clear),
   and no later draw of the frame is on the same target. */
static int depth_dead_after(uint32_t n);
static void render_areas(int w[MAX_TARGETS], int h[MAX_TARGETS]) {
    uint32_t i;
    int t;
    for (t = 0; t < MAX_TARGETS; t++) { w[t] = h[t] = 0; }
    for (i = 0; i < gsDrawCount; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->native) { continue; } /* (copies, and effects in passes of their own) */
        if (d->scissor[0] + d->scissor[2] > w[d->target]) { w[d->target] = d->scissor[0] + d->scissor[2]; }
        if (d->scissor[1] + d->scissor[3] > h[d->target]) { h[d->target] = d->scissor[1] + d->scissor[3]; }
    }
}
static int depth_dead_after(uint32_t n) {
    uint32_t m, k;
    int t = gsDraws[n].target;
    float depth;
    for (m = n; m < gsDrawCount && gsDraws[m].target == t; m++) {
        if (gsDraws[m].native) { return 0; }
        if (m > n && ((sPipes[gsDraws[m].pipeline].key & (1u << 24)) != 0 || clear_draw(&gsDraws[m], &depth))) { return 0; }
    }
    for (k = m; k < gsDrawCount; k++) {
        if (gsDraws[k].target == t) { return 0; }
    }
    return 1;
}

/* Present thread (on for Mali only, see sPresentAllowed). SDL_SubmitGPUCommandBuffer does the
   queue submit and the present, and on the tested phone the present alone held the thread for 15-25 ms with the CPU
   idle. With the setting on, a thread of its own makes that call, and this thread starts preparing the next frame; the
   frame is flushed (submitted, in order) before the next swapchain image is asked for, and before anything else
   submits or waits for the chip, so what reaches the driver is the same, in the same order. SDL takes its own locks
   for this (command buffers may be submitted from a different thread). */
static SDL_Thread *sPresentThread;
static SDL_Mutex *sPresentMu;
static SDL_Condition *sPresentCv;
static SDL_GPUCommandBuffer *sPresentCmd;
static int sPresentBusy, sPresentQuit;
static uint64_t sPresentSubmitNs, sPresentFlushNs;
static unsigned sPresentFrames;

/* Capture SDL submission failures at the call site. SDL errors are thread-local; read them immediately. */
static int gpu_submit_checked(SDL_GPUCommandBuffer *cmd, const char *where) {
    SDL_ClearError();
    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        const char *error = SDL_GetError();
        fprintf(stderr, "bt3: gpu-submit-failed path=%s error=%s\n",
                where != NULL ? where : "unknown",
                error != NULL && error[0] != '\0' ? error : "(no SDL error)");
        return 0;
    }
    return 1;
}

static SDL_GPUFence *gpu_submit_fence_checked(SDL_GPUCommandBuffer *cmd, const char *where) {
    SDL_ClearError();
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == NULL) {
        const char *error = SDL_GetError();
        fprintf(stderr, "bt3: gpu-submit-fence-failed path=%s error=%s\n",
                where != NULL ? where : "unknown",
                error != NULL && error[0] != '\0' ? error : "(no SDL error)");
    }
    return fence;
}

static int SDLCALL present_main(void *arg) {
    (void)arg;
    SDL_LockMutex(sPresentMu);
    for (;;) {
        SDL_GPUCommandBuffer *c;
        uint64_t t0, dt;
        while (sPresentCmd == NULL && !sPresentQuit) {
            SDL_WaitCondition(sPresentCv, sPresentMu);
        }
        if (sPresentCmd == NULL) {
            break;
        }
        c = sPresentCmd;
        sPresentCmd = NULL;
        sPresentBusy = 1;
        SDL_UnlockMutex(sPresentMu);
        t0 = gpu_now();
        gpu_submit_checked(c, "present-thread");
        dt = gpu_now() - t0;
        SDL_LockMutex(sPresentMu);
        sPresentSubmitNs += dt;
        sPresentFrames++;
        sPresentBusy = 0;
        SDL_BroadcastCondition(sPresentCv);
    }
    SDL_UnlockMutex(sPresentMu);
    return 0;
}

static int present_thread_on(void) {
    static int on = -1;
    if (on < 0) {
        on = 0;
        {
            extern int Port_Setting(const char *name, int def);
            if (sPresentAllowed) { /* on for Mali only (see sPresentAllowed) */
                sPresentMu = SDL_CreateMutex();
                sPresentCv = SDL_CreateCondition();
                if (sPresentMu != NULL && sPresentCv != NULL) {
                    sPresentThread = SDL_CreateThread(present_main, "bt3-present", NULL);
                }
                on = sPresentThread != NULL;
                fprintf(stderr, "bt3: present thread %s\n", on ? "on" : "could not be started");
            }
        }
    }
    return on;
}

/* Everything handed to the thread has been submitted (a no-op with the thread off). */
static void present_flush(void) {
    if (sPresentThread == NULL) {
        return;
    }
    uint64_t t0 = gpu_now();
    SDL_LockMutex(sPresentMu);
    while (sPresentCmd != NULL || sPresentBusy) {
        SDL_WaitCondition(sPresentCv, sPresentMu);
    }
    SDL_UnlockMutex(sPresentMu);
    sPresentFlushNs += gpu_now() - t0;
}

/* Download transfers need only a 64 KiB-aligned allocation, not a power-of-two bucket.
   This avoids reserving almost twice the image size for common framebuffer dimensions. */
static int download_xfer_capacity(Uint32 required, Uint32 *capacity) {
    uint64_t aligned;
    if (required == 0 || capacity == NULL) return 0;
    aligned = ((uint64_t)required + 65535ull) & ~65535ull;
    if (aligned > UINT32_MAX) return 0;
    *capacity = (Uint32)aligned;
    return 1;
}

/* Reuse a download buffer for game-thread framebuffer reads. */
static int readback_xfer_ensure(Uint32 required) {
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_GPUTransferBuffer *next;
    Uint32 capacity;
    if (!download_xfer_capacity(required, &capacity)) return 0;
    if (sReadbackXfer != NULL && required <= sReadbackXferSize) return 1;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    ti.size = capacity;
    next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    if (next == NULL) return 0;
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (sReadbackXfer != NULL) SDL_ReleaseGPUTransferBuffer(sDev, sReadbackXfer);
    sReadbackXfer = next;
    sReadbackXferSize = capacity;
    return 1;
}

/* Diagnostic screenshots use a separate renderer-thread buffer. */
static int shot_xfer_ensure(Uint32 required) {
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_GPUTransferBuffer *next;
    Uint32 capacity;
    if (!download_xfer_capacity(required, &capacity)) return 0;
    if (sShotXfer != NULL && required <= sShotXferSize) return 1;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    ti.size = capacity;
    next = SDL_CreateGPUTransferBuffer(sDev, &ti);
    if (next == NULL) return 0;
    present_flush();
    gpu_wait_idle_checked("gpu-idle");
    if (sShotXfer != NULL) SDL_ReleaseGPUTransferBuffer(sDev, sShotXfer);
    sShotXfer = next;
    sShotXferSize = capacity;
    return 1;
}

/* The frame's command buffer goes to the thread (the one before it was flushed before this frame's swapchain image). */
static void present_hand_over(SDL_GPUCommandBuffer *c) {
    SDL_LockMutex(sPresentMu);
    while (sPresentCmd != NULL) {
        SDL_WaitCondition(sPresentCv, sPresentMu);
    }
    sPresentCmd = c;
    SDL_SignalCondition(sPresentCv);
    SDL_UnlockMutex(sPresentMu);
}

/* The chip probe (the frame log's frame, one in 30): its fence is kept and asked again at the start and the end of the
   next frame, with the times, to tell how long the chip really worked on it: the line "chip-probe" in the log. */
/* Estimated memory traffic of the main passes (bytes a tile-based chip moves at their start and end: colour 4, aux 1,
   depth 4 per pixel of the pass's area), a count and a sum over 30 frames; printed in the "gpu-passes" line. Not a
   measurement of time: it says how much the passes ask of the memory, per kind. */
static unsigned long long sPassN[3], sPassPixels[3]; /* 0: clear, 1: load, 2: load limited to a render area */
/* Why each main pass was opened (the "gpu-pass-causes" line, summed over 30 frames; diagnostic, no cost to speak of):
   0 the frame's first pass, 1 the draw before was a native operation (copy, effect, table pass), 2 a shadow batch's
   start, 3 the draws moved to another target; and from which target to which (the busiest pairs are listed). */
static unsigned long long sPassCause[4], sPassPair[MAX_TARGETS][MAX_TARGETS];
static int sPassPrev = -1; /* the target of the last main pass opened this frame */
static SDL_GPUFence *sProbeFence;
static uint64_t sProbeReturnT;
static void probe_ask(const char *where) {
    if (sProbeFence != NULL) {
        int done = SDL_QueryGPUFence(sDev, sProbeFence) ? 1 : 0;
        fprintf(stderr, "chip-probe: %s: %.1f ms after the submit returned, chip %s\n", where, (double)(gpu_now() - sProbeReturnT) / 1e6, done ? "done" : "still working");
        if (done || strcmp(where, "before the next submit") == 0) {
            SDL_ReleaseGPUFence(sDev, sProbeFence);
            sProbeFence = NULL;
        }
    }
}

static void frame_discard(void) {
    int i;
    for (i = 0; i < gsTargetCount; i++) {
        gsTargets[i].draws = 0;
    }
    gsVertCount = 0;
    gsVuVertCount = 0;
    gsVuIdxCount = 0;
    gsVuUniCount = 0;
    gsDrawCount = 0;
    gsAnchor = 0;
    gsSkipped = 0;
    gsNative = 0;
}

/* Tells the Core runtime (core_runtime.c) what SDL reports about the app and its window: observation only. */
static void core_runtime_feed(const SDL_Event *ev) {
    switch ((int)ev->type) {
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESTORED:
        CoreRuntime_Surface(1, "window shown");
        break;
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_MINIMIZED:
        CoreRuntime_Surface(0, "window hidden");
        break;
    case SDL_EVENT_LOW_MEMORY:
        CoreRuntime_MemoryPressure(2);
        break;
    case SDL_EVENT_TERMINATING:
        CoreRuntime_Stop("terminating (the system)");
        break;
    default:
        break;
    }
}

static void vk_frame_end(void) {
    /* Recover a failed overlay setup before acquiring this frame's GPU command buffer. */
    (void)Ui_RetryInit();
    sVuUniformSlot = gGsFrame % 3; /* separate SSBO destinations for up to three frames in flight */
    probe_ask("at the next frame's start");
    fx_frame();
    pipelines_save_pending();
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUCopyPass *copy;
    SDL_GPURenderPass *pass = NULL;
    SDL_GPUTexture *swap = NULL;
    SDL_Event ev;
    Uint32 sw = 0, sh = 0;
    int cur = -1, best = -1, bound = -1, i, feedbackFailed = 0;
    bool acquired;
    uint64_t sEndT[6]; /* (the end of the frame in parts; [5]: the driver has it) */
    uint64_t presentFlushNs = 0, swapchainAcquireNs = 0, waitMark;
    uint64_t uploadDetail[14] = {0}, uploadMark = 0;
    static int uploadTiming = -1;
    uint32_t uploadBytes = 0;
    int uploadItems = 0;
    int texUploadReady = 1, textureUploadsMapped = 0;
    int lastPipe = -1, lastUni = -1, lastSampler = -1, haveFu = 0, haveScissor = 0, haveDateSampler = 0, haveIndexBuffer = 0, haveVuStorage = 0, pipe, split; /* what the pass has set (the replay loop) */
    uint32_t frameVuDraws = 0, frameVuIndices = 0;
    uint32_t geomVuVertOffset = 0, geomVuIdxOffset = 0, geomVuUniformOffset = 0, geomVuIndexOffset = 0;
    uint32_t geomRequired = 0;
    SDL_GPUTexture *lastTex = NULL;
    struct { int32_t mode[4]; float misc[4]; float rect[4]; float orig[4]; float extra[4]; } lastFu;
    int lastScissor[4];
    float lastBlend = -1.0f;
    uint32_t n;
    unsigned stat[11] = {0}; /* per-frame Vulkan command/state changes */
    static uint64_t statSum[11];
    int areaW[MAX_TARGETS], areaH[MAX_TARGETS];
    static unsigned statFrames;
    /* Sample Vulkan-facing SDL calls without timing every draw (which would distort this hot path). */
    static int apiLog = -1;
    uint64_t apiNs[8] = {0}, submitNs = 0;
    unsigned apiCount[8] = {0}, apiSamples[8] = {0};
    if (uploadTiming < 0) {
        const char *detail = getenv("BT3_UPLOAD_DETAIL");
        uploadTiming = detail != NULL && atoi(detail) > 0;
    }
    /* Classify this submitted picture from the actual VU draw records, not from
       the FX pass classifier (which intentionally groups several render targets). */
    for (i = 0; i < gsDrawCount; i++) {
        if (gsDraws[i].vu) {
            frameVuDraws++;
            frameVuIndices += gsDraws[i].count;
        }
    }
    /* Diagnostic (time probe on): which kinds of draw the picture's area goes to. Every drawing draw adds its scissor
       (an upper bound of its fill: a draw's own primitives may cover less) to a class by blend / depth test and write /
       colour mask / vertex program / reads a frame buffer / main picture or work buffer. The 30-frame line below
       lists the largest classes: what a half resolution for the big additive layers would have to cover. */
    if (time_probe_on()) {
        for (i = 0; i < (int)gsDrawCount; i++) {
            const GsDraw *fd = &gsDraws[i];
            uint32_t fk;
            unsigned c;
            if (fd->native != 0) { continue; }
            fk = (sPipes[fd->pipeline].key & 0x1FFFu) | (sPipes[fd->pipeline].key & 0xF0000u) |
                 (fd->vu ? 0x100000u : 0u) | (fd->tex_is_target ? 0x200000u : 0u) |
                 ((gsTargets[fd->target].fbp == 0x000 || gsTargets[fd->target].fbp == 0x070) ? 0x400000u : 0u);
            for (c = 0; c < sFillClasses && sFillKey[c] != fk; c++) {}
            if (c == sFillClasses) {
                if (sFillClasses == 48) { continue; }
                sFillKey[sFillClasses] = fk;
                sFillPx[sFillClasses] = 0.0;
                sFillN[sFillClasses] = 0;
                sFillBig[sFillClasses] = 0;
                sFillClasses++;
            }
            sFillPx[c] += (double)fd->scissor[2] * (double)fd->scissor[3];
            sFillN[c]++;
            if ((double)fd->scissor[2] * (double)fd->scissor[3] >= 0.4 * (double)(GS_W * SCALE) * (double)(GS_H * SCALE)) { sFillBig[c]++; }
            if (!fd->vu) { /* plain draws by pipeline key, texture mode, source and size of their box (diagnostic line gpu-plain) */
                float share = lab_plain_share(fd);
                uint32_t pk = (sPipes[fd->pipeline].key & 0x1FFFu) | (sPipes[fd->pipeline].key & 0xF0000u);
                unsigned bucket = share < 0.02f ? 0u : share < 0.08f ? 1u : share < 0.25f ? 2u : 3u, q;
                int src = fd->tex_is_target ? 2 : fd->mode[0] == 0 ? 0 : 1;
                for (q = 0; q < sPlainClasses && !(sPlainKey[q] == pk && sPlainSrc[q] == src && sPlainBucket[q] == bucket); q++) {}
                if (q == sPlainClasses && q < 48) {
                    sPlainKey[q] = pk; sPlainSrc[q] = src; sPlainBucket[q] = bucket; sPlainN[q] = 0; sPlainShare[q] = 0.0;
                    sPlainClasses++;
                }
                if (q < 48) { sPlainN[q]++; sPlainShare[q] += (double)share; }
            }
        }
    }
    /* Measure the interval between pictures handed to the Vulkan backend. This is
       output pacing, not a claim about GPU execution time. Keep 2D and 3D samples apart. */
    {
        static uint64_t previousFrameNs;
        static uint64_t intervalSum[2], intervalMin[2], intervalMax[2];
        static unsigned intervalCount[2];
        uint64_t now = gpu_now();
        if (previousFrameNs != 0 && now > previousFrameNs) {
            unsigned scene = frameVuDraws != 0 ? 1u : 0u;
            uint64_t interval = now - previousFrameNs;
            if (intervalCount[scene] == 0 || interval < intervalMin[scene]) intervalMin[scene] = interval;
            if (intervalCount[scene] == 0 || interval > intervalMax[scene]) intervalMax[scene] = interval;
            intervalSum[scene] += interval;
            if (++intervalCount[scene] == 60) {
                double averageMs = (double)intervalSum[scene] / 60.0e6;
                fprintf(stderr, "frame-pacing: %s @ frame %u: 60 backend intervals, avg %.2f ms (%.1f FPS), min %.2f, max %.2f ms\n",
                        scene ? "3D" : "2D/other", gGsFrame, averageMs, averageMs > 0.0 ? 1000.0 / averageMs : 0.0,
                        (double)intervalMin[scene] / 1.0e6, (double)intervalMax[scene] / 1.0e6);
                intervalSum[scene] = intervalMin[scene] = intervalMax[scene] = 0;
                intervalCount[scene] = 0;
            }
        }
        previousFrameNs = now;
    }
    if (apiLog < 0) {
        /* Per-call API timing is diagnostic: leave it off in normal Android play.
           BT3_GPU_API_LOG=1 enables it explicitly; BT3_DRAW_LOG also enables it for a unified
           slow-frame report, sampling one in 64 calls. */
        const char *apiEnv = getenv("BT3_GPU_API_LOG");
        const char *drawEnv = getenv("BT3_DRAW_LOG");
        apiLog = (apiEnv != NULL && atoi(apiEnv) != 0) ||
                 (drawEnv != NULL ? atoi(drawEnv) > 0 :
                  1); /* Android emits slow-frame draw diagnostics by default. */
    }
#define BT3_API_CALL(slot, ...) do { \
        if (apiLog) { \
            unsigned apiSeq = ++apiCount[(slot)]; \
            if ((apiSeq & 63u) == 0) { \
                uint64_t apiT0 = gpu_now(); \
                __VA_ARGS__; \
                apiNs[(slot)] += gpu_now() - apiT0; \
                apiSamples[(slot)]++; \
            } else { __VA_ARGS__; } \
        } else { __VA_ARGS__; } \
    } while (0)

    GsGpu_TitlePoll();
    if (sVsyncPending >= 0) {
        vsync_apply(sVsyncPending);
        sVsyncPending = -1;
    }
    {   /* "Low input lag" (plat_stub.c): no more than one picture may be on its way to the screen at a time (the
           library allows two by default, which is a picture more of delay whenever the graphics chip or V-sync
           is what paces the game). BT3_FRAMES_IN_FLIGHT=<1..3> overrides. */
        extern int Port_LateInput(void);
        static int have = -1;
        static int envFrames = -2; /* -2: not read; -1: use the runtime input-lag setting */
        int want;
        if (envFrames == -2) {
            const char *value = getenv("BT3_FRAMES_IN_FLIGHT");
            envFrames = value != NULL ? atoi(value) : -1;
        }
        want = envFrames >= 0 ? envFrames : Port_LateInput() ? 1 : 2;
        want = want < 1 ? 1 : want > 3 ? 3 : want;
        if (want != have) {
            have = want;
            SDL_SetGPUAllowedFramesInFlight(sDev, (Uint32)want);
        }
    }
    { extern void Port_LagMark(int what); Port_LagMark('E'); }
    while (SDL_PollEvent(&ev)) {
        core_runtime_feed(&ev);
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_AC_BACK && !ev.key.repeat) { /* the phone's Back, as SDL gets it */
            extern int Port_AndroidToggleSettings(void);
            Port_AndroidToggleSettings();
            continue;
        }
        if (ev.type == SDL_EVENT_QUIT) {
            CoreRuntime_Stop("SDL quit");
            exit(0);
        }
        { extern void PortA11y_Event(const SDL_Event *ev); PortA11y_Event(&ev); } /* a11y.c: the repeat key and button */
        {
            int hotkey = PortInput_Hotkey(&ev);
            if (hotkey == 1) { /* F1 or the configured settings-window button */
                Ui_Toggle();
                continue;
            }
            if (hotkey == 2) { /* START + SELECT: the independent custom menu, not the battle pause menu */
                Ui_StartSelectToggle();
                continue;
            }
        }
        if (Ui_Event(&ev)) { /* the settings window is open and used it (Esc closes it) */
            continue;
        }
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE) {
            if (!ev.key.repeat && !Ui_QuitAsk()) { CoreRuntime_Stop("Escape"); exit(0); } /* (asks first) */
        }
    }
    if (GS_VERBOSE_ENABLED && gGsFrame % 30 == 0) {
        fprintf(stderr, "gpu: frame %u: %u draws, %u vertices, %d targets, %d textures, %d pipelines, %u primitives of PS2-only passes dropped, %u native effects; VU1 geometry %u draws/%u indices (%u vertices, %u uniform blocks)\n",
                gGsFrame, gsDrawCount, gsVertCount + gsVuVertCount, gsTargetCount, gsTexCount, sPipeCount, gsSkipped, gsNative,
                frameVuDraws, frameVuIndices, gsVuVertCount, gsVuUniCount);
    }
    if (getenv("BT3_GPU_CUT") != NULL && (int)gGsFrame == atoi(getenv("BT3_GPU_CUT")) && strchr(getenv("BT3_GPU_CUT"), ':') != NULL) {
        /* BT3_GPU_CUT=<frame>:<n>: only the first n draws of that frame (finding the draw that spoils a picture) */
        uint32_t n = (uint32_t)atoi(strchr(getenv("BT3_GPU_CUT"), ':') + 1);
        fprintf(stderr, "cut: frame %u has %u draws, keeping %u\n", gGsFrame, gsDrawCount, n < gsDrawCount ? n : gsDrawCount);
        if (n < gsDrawCount) {
            const GsDraw *d = &gsDraws[n];
            fprintf(stderr, "cut: first dropped draw: native %d target %d (fbp %03x) vu %d count %u tex_is_target %d mode %d %d %d %d\n", d->native,
                    d->target, d->target >= 0 ? gsTargets[d->target].fbp : 0, d->vu, d->count, d->tex_is_target, d->mode[0], d->mode[1], d->mode[2], d->mode[3]);
            gsDrawCount = n;
        }
    }
    if (getenv("BT3_GPU_DUMP") != NULL && (int)gGsFrame == atoi(getenv("BT3_GPU_DUMP")) && strchr(getenv("BT3_GPU_DUMP"), ':') != NULL) {
        /* BT3_GPU_DUMP=<frame>:<n>: every vertex of that frame's draw n (one the game transformed itself) */
        uint32_t k = (uint32_t)atoi(strchr(getenv("BT3_GPU_DUMP"), ':') + 1), j;
        if (k < gsDrawCount && !gsDraws[k].native && !gsDraws[k].vu) {
            const GsDraw *d = &gsDraws[k];
            fprintf(stderr, "dump: draw %u: %u vertices, pipeline key %08x, mode %d %d %d %d\n", k, d->count, sPipes[d->pipeline].key, d->mode[0], d->mode[1], d->mode[2], d->mode[3]);
            for (j = 0; j < d->count; j++) {
                const Vtx *v = &gsVerts[d->first + j];
                fprintf(stderr, "dump: %3u (%.2f, %.2f) z %.9f st %.4f %.4f q %.5f rgba %u %u %u %u\n", j, v->x, v->y, v->z, v->s, v->t, v->q, v->r, v->g, v->b, v->a);
            }
        }
    }
    if (getenv("BT3_GPU_TAIL") != NULL && (int)gGsFrame == atoi(getenv("BT3_GPU_TAIL"))) { /* the frame's last draws */
        uint32_t k;
        for (k = gsDrawCount > 14 ? gsDrawCount - 14 : 0; k < gsDrawCount; k++) {
            const GsDraw *d = &gsDraws[k];
            fprintf(stderr, "tail: draw %u native %d target %d vu %d first %u count %u pipeline key %08x mode %d %d %d %d misc %.0f %.0f %.0f %.0f x %.1f..\n",
                    k, d->native, d->target, d->vu, d->first, d->count, d->native ? 0 : sPipes[d->pipeline].key, d->mode[0], d->mode[1], d->mode[2],
                    d->mode[3], d->misc[0], d->misc[1], d->misc[2], d->misc[3], d->native || d->vu ? 0.0f : gsVerts[d->first].x);
            if (!d->native && !d->vu && d->count <= 12 && k + 3 >= gsDrawCount) {
                uint32_t j;
                for (j = 0; j < d->count; j++) {
                    const Vtx *v = &gsVerts[d->first + j];
                    fprintf(stderr, "tail:    (%.1f, %.1f) z %.6f st %.4f %.4f q %.3f rgba %u %u %u %u\n", v->x, v->y, v->z, v->s, v->t, v->q, v->r, v->g, v->b, v->a);
                }
            }
        }
    }
    sEndT[0] = gpu_now();
    uploadItems = sPendingCount;
    /* Prepare any larger texture staging allocation before acquiring this frame's command buffer. */
    texUploadReady = tex_upload_xfer_ensure();
    if (!texUploadReady && sPendingCount != 0) {
        fprintf(stderr, "bt3: texture staging growth failed; pending texture uploads remain queued\\n");
    }
    /* A frame-wide 16-bit index stream is valid only when every VU vertex index fits. */
    sVuIndex16 = gsVuVertCount <= 65536u && !sForce32BitVuIndices;
    /* Pack only the streams used by this frame. Keep each region 16-byte aligned for GPU copies. */
    geomVuVertOffset = (gsVertCount * (uint32_t)sizeof(Vtx) + 15u) & ~15u;
    geomVuIdxOffset = (geomVuVertOffset + gsVuVertCount * 48u + 15u) & ~15u;
    geomVuUniformOffset = (geomVuIdxOffset +
        gsVuIdxCount * (sVuIndex16 ? (uint32_t)sizeof(uint16_t) : (uint32_t)sizeof(uint32_t)) + 15u) & ~15u;
    geomVuIndexOffset = (geomVuUniformOffset + gsVuUniCount * (uint32_t)sizeof(Vu0Uniform) + 15u) & ~15u;
    geomRequired = geomVuIndexOffset;
    (void)geom_gpu_buffers_ensure(gsVertCount, gsVuVertCount, gsVuIdxCount, gsVuUniCount);
    if (sVuStorageOn && gsVuUniCount != 0 && !sVuIndexUploaded) {
        geomRequired += MAX_VU_UNIFORMS * (uint32_t)sizeof(uint32_t);
    }
    if (geomRequired != 0 && !geom_xfer_resize(geomRequired)) {
        fprintf(stderr, "bt3: geometry staging buffer growth failed (%u bytes); this frame's geometry upload is skipped\\n", geomRequired);
    }
    uploadMark = upload_now(uploadTiming);
    cmd = SDL_AcquireGPUCommandBuffer(sDev);
    uploadDetail[0] = upload_now(uploadTiming) - uploadMark;
    if (cmd == NULL) {
        frame_discard();
        return;
    }
    uploadMark = upload_now(uploadTiming);
    /* uploads: this frame's vertices and the textures decoded for it */
    copy = SDL_BeginGPUCopyPass(cmd);
    if (copy == NULL) {
        gpu_submit_checked(cmd, "auxiliary");
        frame_discard();
        return;
    }
    uploadDetail[1] = upload_now(uploadTiming) - uploadMark;
    uploadMark = upload_now(uploadTiming);
    if ((gsVertCount != 0 || gsVuVertCount != 0 || gsVuIdxCount != 0 || (sVuStorageOn && gsVuUniCount != 0)) &&
        geomRequired <= sGeomXferSize && sGeomXfer != NULL) {
        const uint32_t vuVertOffset = geomVuVertOffset;
        const uint32_t vuIdxOffset = geomVuIdxOffset;
        const uint32_t vuUniformOffset = geomVuUniformOffset;
        const uint32_t vuIndexOffset = geomVuIndexOffset;
        SDL_GPUTransferBufferLocation src;
        SDL_GPUBufferRegion dst;
        uint64_t geomStep = upload_now(uploadTiming);
        uint8_t *p = (uint8_t *)SDL_MapGPUTransferBuffer(sDev, sGeomXfer, true);
        uploadDetail[9] = upload_now(uploadTiming) - geomStep;
        if (p != NULL) {
            geomStep = upload_now(uploadTiming);
            if (gsVertCount != 0) {
                memcpy(p, gsVerts, gsVertCount * sizeof(Vtx));
            }
            if (gsVuVertCount != 0) {
                memcpy(p + vuVertOffset, gsVuVerts, gsVuVertCount * 48);
            }
            if (gsVuIdxCount != 0) {
                if (sVuIndex16) {
                    uint16_t *idx = (uint16_t *)(void *)(p + vuIdxOffset);
                    uint32_t i;
                    for (i = 0; i < gsVuIdxCount; i++) {
                        idx[i] = (uint16_t)gsVuIdx[i];
                    }
                } else {
                    memcpy(p + vuIdxOffset, gsVuIdx, gsVuIdxCount * sizeof(uint32_t));
                }
            }
            if (sVuStorageOn && gsVuUniCount != 0) {
                memcpy(p + vuUniformOffset, gsVuUni, gsVuUniCount * sizeof(Vu0Uniform));
                if (!sVuIndexUploaded) {
                    memcpy(p + vuIndexOffset, sVuUniformIndices, MAX_VU_UNIFORMS * sizeof(uint32_t));
                }
            }
            uploadDetail[10] = upload_now(uploadTiming) - geomStep;
            geomStep = upload_now(uploadTiming);
            SDL_UnmapGPUTransferBuffer(sDev, sGeomXfer);
            uploadDetail[11] = upload_now(uploadTiming) - geomStep;
            geomStep = upload_now(uploadTiming);
            if (gsVertCount != 0 && gsVertCount * (uint32_t)sizeof(Vtx) <= sVbufCapacity) {
                src.transfer_buffer = sGeomXfer;
                src.offset = 0;
                dst.buffer = sVbuf;
                dst.offset = 0;
                dst.size = gsVertCount * sizeof(Vtx);
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
            }
            if (gsVuVertCount != 0 && gsVuVertCount * 48u <= sVuVbufCapacity) {
                src.transfer_buffer = sGeomXfer;
                src.offset = vuVertOffset;
                dst.buffer = sVuVbuf;
                dst.offset = 0;
                dst.size = gsVuVertCount * 48;
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
            }
            if (gsVuIdxCount != 0 && gsVuIdxCount * (uint32_t)sizeof(uint32_t) <= sVuIbufCapacity) {
                src.transfer_buffer = sGeomXfer;
                src.offset = vuIdxOffset;
                dst.buffer = sVuIbuf;
                dst.offset = 0;
                dst.size = gsVuIdxCount * (sVuIndex16 ? sizeof(uint16_t) : sizeof(uint32_t));
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
            }
            if (sVuStorageOn && gsVuUniCount != 0 &&
                gsVuUniCount * (uint32_t)sizeof(Vu0Uniform) <= sVuUniformCapacity[sVuUniformSlot]) {
                src.transfer_buffer = sGeomXfer;
                src.offset = vuUniformOffset;
                dst.buffer = sVuUniformBuf[sVuUniformSlot];
                dst.offset = 0;
                dst.size = gsVuUniCount * sizeof(Vu0Uniform);
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
                if (!sVuIndexUploaded) {
                    src.offset = vuIndexOffset;
                    dst.buffer = sVuIndexVbuf;
                    dst.offset = 0;
                    dst.size = MAX_VU_UNIFORMS * sizeof(uint32_t);
                    SDL_UploadToGPUBuffer(copy, &src, &dst, true);
                    sVuIndexUploaded = 1;
                }
            }
            uploadDetail[12] = upload_now(uploadTiming) - geomStep;
        } else {
            fprintf(stderr, "bt3: geometry upload map failed: %s\n", SDL_GetError());
        }
    }
    uploadDetail[13] = upload_now(uploadTiming) - uploadMark;
    uploadMark = upload_now(uploadTiming); /* (the textures' own parts from here) */
    if (sPendingCount != 0) {
        /* Texture levels share one frame staging buffer, mapped once with cycle=true. */
        uint32_t at = 0;
        SDL_GPUTransferBuffer *tb = sTexUploadXfer;
        uint8_t *p;
        for (i = 0; i < sPendingCount; i++) {
            uint32_t bytes = sPending[i].bytes ? sPending[i].bytes : sPending[i].w * sPending[i].h * 4u;
            uploadBytes += bytes;
        }
        uploadDetail[2] = upload_now(uploadTiming) - uploadMark;
        uploadMark = upload_now(uploadTiming);
        p = texUploadReady && tb != NULL && sTexUploadXferSize != 0 ? SDL_MapGPUTransferBuffer(sDev, tb, true) : NULL;
        if (p != NULL) textureUploadsMapped = 1;
        else if (sPendingCount != 0) {
            static unsigned mapFailures;
            unsigned n = ++mapFailures;
            if (n <= 8 || (n % 64u) == 0) {
                fprintf(stderr, "[media][gpu] texture staging map failed pending=%u bytes=%u failures=%u frame=%u error=%s\n",
                        sPendingCount, sTexUploadXferSize, n, gGsFrame, SDL_GetError());
            }
        }
        uploadDetail[3] = upload_now(uploadTiming) - uploadMark;
        for (i = 0; i < sPendingCount; i++) {
            uint32_t bytes = sPending[i].bytes ? sPending[i].bytes : sPending[i].w * sPending[i].h * 4;
            if (p != NULL) {
                SDL_GPUTextureTransferInfo src;
                SDL_GPUTextureRegion dst;
                uint64_t uploadStep = upload_now(uploadTiming);
                memcpy(p + at, sPending[i].px, bytes);
                uploadDetail[4] += upload_now(uploadTiming) - uploadStep;
                uploadStep = upload_now(uploadTiming);
                SDL_zero(src);
                src.transfer_buffer = tb;
                src.offset = at;
                SDL_zero(dst);
                dst.texture = sPending[i].tex;
                dst.mip_level = sPending[i].level;
                dst.w = sPending[i].w;
                dst.h = sPending[i].h;
                dst.d = 1;
                SDL_UploadToGPUTexture(copy, &src, &dst, false);
                uploadDetail[5] += upload_now(uploadTiming) - uploadStep;
                at += (bytes + 15) & ~15u;
            }
            if (p != NULL && sPending[i].owns) { free(sPending[i].px); }
        }
        if (p != NULL) {
            uploadMark = upload_now(uploadTiming);
            SDL_UnmapGPUTransferBuffer(sDev, tb);
            uploadDetail[6] = upload_now(uploadTiming) - uploadMark;
        }
    }
    if (sPendingCount == 0 || textureUploadsMapped) sPendingCount = 0;
    uploadMark = upload_now(uploadTiming);
    /* A picture the game uploaded straight into a display buffer (a movie frame): from GS memory into a 512 x 448
       texture here, then scaled into that buffer's texture before the frame's draws (a fade goes on top). */
    for (i = 0; i < 2; i++) {
        SDL_GPUTransferBufferCreateInfo ti;
        SDL_GPUTextureTransferInfo src;
        SDL_GPUTextureRegion dst;
        SDL_GPUTransferBuffer *tb;
        uint32_t *px, x, y, fbp = i ? 0x70 : 0;
        if (!(gGsFbUploads & (1u << i))) {
            continue;
        }
        if (sFbTex[i] == NULL) {
            SDL_GPUTextureCreateInfo ci;
            SDL_zero(ci);
            ci.type = SDL_GPU_TEXTURETYPE_2D;
            ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            ci.width = GS_W;
            ci.height = GS_H;
            ci.layer_count_or_depth = 1;
            ci.num_levels = 1;
            sFbTex[i] = SDL_CreateGPUTexture(sDev, &ci);
        }
        if (sFbTex[i] == NULL) {
            fb_upload_failed((int)i, "framebuffer-texture-create");
            continue;
        }
        tb = sFbXfer[i];
        if (tb == NULL) {
            SDL_zero(ti);
            ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            ti.size = GS_W * GS_H * 4;
            tb = SDL_CreateGPUTransferBuffer(sDev, &ti);
            sFbXfer[i] = tb;
        }
        if (tb == NULL) {
            fb_upload_failed((int)i, "transfer-buffer-create");
            continue;
        }
        /* Cycle the persistent transfer buffer instead of allocating and releasing one for every movie frame. */
        px = (uint32_t *)SDL_MapGPUTransferBuffer(sDev, tb, true);
        if (px == NULL) {
            fb_upload_failed((int)i, "transfer-buffer-map");
            continue;
        }
        for (y = 0; y < GS_H; y++) {
            for (x = 0; x < GS_W; x++) {
                px[y * GS_W + x] = Gs_VramRead(fbp * 32, 8, 0, x, y) | 0xFF000000u;
            }
        }
        SDL_UnmapGPUTransferBuffer(sDev, tb);
        SDL_zero(src);
        src.transfer_buffer = tb;
        SDL_zero(dst);
        dst.texture = sFbTex[i];
        dst.w = GS_W;
        dst.h = GS_H;
        dst.d = 1;
        SDL_UploadToGPUTexture(copy, &src, &dst, false);
        sFbUploadFrames[i]++;
        if (sFbUploadFrames[i] == 1 || (sFbUploadFrames[i] % 120u) == 0) {
            fprintf(stderr, "[media][gpu] movie framebuffer upload queued buffer=%u count=%u frame=%u\n",
                    i, sFbUploadFrames[i], gGsFrame);
        }
    }
    uploadDetail[7] = upload_now(uploadTiming) - uploadMark;
    uploadMark = upload_now(uploadTiming);
    SDL_EndGPUCopyPass(copy);
    uploadDetail[8] = upload_now(uploadTiming) - uploadMark;
    gGsFbUploads = 0;
    sEndT[1] = gpu_now();
    /* replay the frame */
    lastPipe = lastUni = lastSampler = -1;
    {
        uint32_t q;
        for (q = 0; q < gsDrawCount; q++) {
            int k = gsDraws[q].native;
            if (k > 0) { sNatSum[k >= 100 ? 7 : k < 7 ? k : 0]++; }
        }
    }
    glare_chain_trim(); /* (before the merge: the chain's draws are still next to each other) */
    if (pass_merge_on()) {
        pass_merge();
    }
    if (aux_plan_on()) {
        aux_plan();
    }
    if (render_area_on() || clear_area_on()) {
        render_areas(areaW, areaH);
    }
    /* sDateCopy holds a part of one target's alpha bytes (dateTgt, dateRect); while no draw or native writes that
       target's bytes (auxDirty), a later copy of a part inside it would copy the same bytes again, so it is left out:
       and with it the break of the render pass that a copy needs. */
    int dateTgt = -1, dateRect[4] = {0, 0, 0, 0}, dateVu = 0; /* (dateVu: the run that took the copy was drawn by vertex programs, the stage's layers) */
    uint8_t auxDirty[MAX_TARGETS];
    int dirtyBox[4] = {0, 0, 0, 0}, dirtyAny = 0; /* where the draws since the last copy (on dateTgt) wrote the alpha bytes: x0 y0 x1 y1 at SCALE */
    memset(auxDirty, 1, sizeof(auxDirty));
    sPassPrev = -1;
    for (n = 0; n < (lab_frame() == 4 ? 0u : gsDrawCount); n++) { /* (gpu-lab-uploads: nothing replayed) */
        const GsDraw *d = &gsDraws[n];
        SDL_GPUBufferBinding vb;
        SDL_GPUTextureSamplerBinding ts;
        SDL_FColor bc;
        struct { int32_t mode[4]; float misc[4]; float rect[4]; float orig[4]; float extra[4]; } fu;
        int shadowStart;

        if (lab_frame() == 5 && d->native != 0 && d->native != 7) { continue; } /* keep required feedback copies */
        /* Kinds 7 to 9 (frames 8, 12 and 18 of 30): the frame as it is without one kind of native operation, which costs
           what each of them takes out: 7 the date copies, 8 the table passes, 9 the rest (effects, aux copies, grading). */
        if (d->native == 0) {
            int k = lab_frame();
            if ((k == 10 && d->vu == 1) || (k == 11 && d->vu == 2) || (k == 12 && d->vu == 3) || (k == 13 && d->vu == 0)) { continue; }
        }
        if (lab_skip_plain(d)) { continue; }
        if (lab_frame() == 7 && d->native == 5) { continue; }
        if (lab_frame() == 8 && d->native == 3) { continue; }
        if (lab_frame() == 9 && (d->native == 1 || d->native == 2 || d->native == 4 || d->native == 6)) { continue; }
        if (d->native == 0 && ((!d->vu && gsVertCount * (uint32_t)sizeof(Vtx) > sVbufCapacity) ||
            (d->vu && (gsVuVertCount * 48u > sVuVbufCapacity ||
                       gsVuIdxCount * (sVuIndex16 ? (uint32_t)sizeof(uint16_t) : (uint32_t)sizeof(uint32_t)) > sVuIbufCapacity ||
                       (sVuStorageOn && gsVuUniCount * (uint32_t)sizeof(Vu0Uniform) >
                        sVuUniformCapacity[sVuUniformSlot]))))) {
            continue; /* This stream could not be grown safely; never draw from an undersized GPU buffer. */
        }
        if (d->target >= 0 && d->target < MAX_TARGETS) {
            if (d->native == 0 ? ((sPipes[d->pipeline].key >> 16) & 8u) != 0 : (d->native != 4 && d->native != 5 && d->native != 7)) {
                auxDirty[d->target] = 1;
                if (d->target == dateTgt) {
                    int bx[4];
                    if (draw_alpha_box(d, bx)) {
                        if (!dirtyAny) { memcpy(dirtyBox, bx, sizeof(dirtyBox)); dirtyAny = 1; }
                        else {
                            if (bx[0] < dirtyBox[0]) { dirtyBox[0] = bx[0]; }
                            if (bx[1] < dirtyBox[1]) { dirtyBox[1] = bx[1]; }
                            if (bx[2] > dirtyBox[2]) { dirtyBox[2] = bx[2]; }
                            if (bx[3] > dirtyBox[3]) { dirtyBox[3] = bx[3]; }
                        }
                    }
                }
            }
        }
        if (d->native >= 100) { /* a picture uploaded into this display buffer (GsGpu_FbUpload): scaled into its texture */
            SDL_GPUBlitInfo bl;
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            SDL_zero(bl);
            bl.source.texture = sFbTex[d->native - 100];
            bl.source.w = GS_W;
            bl.source.h = GS_H;
            bl.destination.texture = sTgCol[d->target];
            bl.destination.w = GS_W * SCALE;
            bl.destination.h = GS_H * SCALE;
            bl.load_op = SDL_GPU_LOADOP_DONT_CARE;
            bl.filter = SDL_GPU_FILTER_LINEAR;
            if (sFbTex[d->native - 100] != NULL) {
                SDL_BlitGPUTexture(cmd, &bl);
                gsTargets[d->target].cleared = 1;
            }
            continue;
        }
        if (d->native == 7) { /* the colour as it is now, for the immediately following self-feedback draw */
            SDL_GPUCopyPass *cp;
            SDL_GPUTextureLocation from, to;
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (d->target < 0 || d->target >= MAX_TARGETS) {
                feedback_copy_failed("target-index", d->target);
                feedbackFailed = 1;
                continue;
            }
            if (!gsTargets[d->target].cleared) {
                gsTargets[d->target].stale = 1;
                feedback_copy_failed("target-not-cleared", d->target);
                feedbackFailed = 1;
                continue;
            }
            if (sTgCol[d->target] == NULL) {
                gsTargets[d->target].stale = 1;
                feedback_copy_failed("target-color-missing", d->target);
                feedbackFailed = 1;
                continue;
            }
            if (!feedback_texture_ensure()) {
                gsTargets[d->target].stale = 1;
                feedback_copy_failed("scratch-unavailable", d->target);
                feedbackFailed = 1;
                continue;
            }
            cp = SDL_BeginGPUCopyPass(cmd);
            if (cp == NULL) {
                gsTargets[d->target].stale = 1;
                feedback_copy_failed("copy-pass-unavailable", d->target);
                feedbackFailed = 1;
                continue;
            }
            SDL_zero(from);
            SDL_zero(to);
            from.texture = sTgCol[d->target];
            to.texture = sFeedbackCopy;
            SDL_CopyGPUTextureToTexture(cp, &from, &to, GS_W * SCALE, GS_H * SCALE, 1, false);
            SDL_EndGPUCopyPass(cp);
            feedbackFailed = 0;
            continue;
        }
        if (d->native == 5) { /* the alpha bytes as they are now, for the draws that test them (TEST.DATE) */
            SDL_GPUCopyPass *cp;
            SDL_GPUTextureLocation from, to;
            int rx, ry, rw, rh;
            if (pass_merge_on() && gsTargets[d->target].cleared && d->target < MAX_TARGETS && dateTgt == d->target &&
                GsDraw_DateRegion(n, &rx, &ry, &rw, &rh) && rx >= dateRect[0] && ry >= dateRect[1] &&
                rx + rw <= dateRect[2] && ry + rh <= dateRect[3] &&
                (!auxDirty[d->target] || (date_share_on() && dateVu && n + 1 < gsDrawCount && gsDraws[n + 1].vu) ||
                 (!dirtyAny || rx >= dirtyBox[2] || rx + rw <= dirtyBox[0] || ry >= dirtyBox[3] || ry + rh <= dirtyBox[1]))) {
                sDateSkipped++;
                if (auxDirty[d->target]) { sDateSkippedArea++; } /* (left out only because what was written since lies elsewhere) */
                continue; /* the same bytes are in the copy already: the pass goes on */
            }
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (!gsTargets[d->target].cleared) {
                continue;
            }
            if (!GsDraw_DateRegion(n, &rx, &ry, &rw, &rh)) { /* only what the draws that follow read (gs_draw.c) */
                continue;
            }
            if (d->target < MAX_TARGETS) {
                dateTgt = d->target;
                dateVu = n + 1 < gsDrawCount && gsDraws[n + 1].vu;
                dateRect[0] = rx, dateRect[1] = ry, dateRect[2] = rx + rw, dateRect[3] = ry + rh;
                auxDirty[d->target] = 0;
                dirtyAny = 0;
            }
            cp = SDL_BeginGPUCopyPass(cmd);
            SDL_zero(from);
            SDL_zero(to);
            from.texture = sTgAux[d->target];
            from.x = to.x = (Uint32)rx;
            from.y = to.y = (Uint32)ry;
            to.texture = sDateCopy;
            SDL_CopyGPUTextureToTexture(cp, &from, &to, (Uint32)rw, (Uint32)rh, 1, false);
            SDL_EndGPUCopyPass(cp);
            continue;
        }
        if (d->native == 4) { /* the ids as they are now (GfxPost_CopyAlphaToDepth): kept for the passes that index them */
            SDL_GPUCopyPass *cp;
            SDL_GPUTextureLocation from, to;
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (!gsTargets[d->target].cleared || !copy_texture_ensure(&sAuxCopy)) {
                continue;
            }
            cp = SDL_BeginGPUCopyPass(cmd);
            if (cp == NULL) {
                continue;
            }
            SDL_zero(from);
            SDL_zero(to);
            from.texture = sTgAux[d->target];
            to.texture = sAuxCopy;
            {
                int rx, ry, rw, rh;
                if (aux_region(n, &rx, &ry, &rw, &rh)) { /* only what the passes reading it read */
                    from.x = to.x = (Uint32)rx;
                    from.y = to.y = (Uint32)ry;
                    SDL_CopyGPUTextureToTexture(cp, &from, &to, (Uint32)rw, (Uint32)rh, 1, false);
                } else {
                    SDL_CopyGPUTextureToTexture(cp, &from, &to, GS_W * SCALE, GS_H * SCALE, 1, false);
                }
            }
            SDL_EndGPUCopyPass(cp);
            continue;
        }
        if (d->native == 3) { /* a table pass: both attachments, no depth; reads the depth texture or the alpha copy */
            SDL_GPUColorTargetInfo cts[2];
            SDL_GPUTextureSamplerBinding fs[3];
            SDL_FColor bc;
            SDL_Rect sc = { d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3] };
            float params[4] = {(float)d->src, d->misc[0], 0.0f, 0.0f};
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (!gsTargets[d->target].cleared || !copy_texture_ensure(&sAuxCopy)) {
                continue;
            }
            SDL_zero(cts);
            cts[0].texture = sTgCol[d->target];
            cts[0].load_op = SDL_GPU_LOADOP_LOAD;
            cts[0].store_op = SDL_GPU_STOREOP_STORE;
            cts[1] = cts[0];
            cts[1].texture = sTgAux[d->target];
            BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, cts, 2, NULL));
            BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, pipe_ptr(d->pipeline)));
            bc.r = bc.g = bc.b = bc.a = d->blendc;
            BT3_API_CALL(5, SDL_SetGPUBlendConstants(pass, bc));
            fs[0].texture = sTgDep[d->target];
            fs[0].sampler = sSamplers[6];
            fs[1].texture = sAuxCopy;
            fs[1].sampler = sSamplers[6];
            fs[2].texture = (SDL_GPUTexture *)(uintptr_t)d->tex;
            fs[2].sampler = sSamplers[6];
            BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, fs, 3));
            BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params)));
            BT3_API_CALL(5, SDL_SetGPUScissor(pass, &sc));
            BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0));
            BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
            pass = NULL;
            continue;
        }
        if (d->native == 6) { /* a script mod's look: the picture copied, then drawn back over itself, changed */
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (sGradePipe != NULL && gsTargets[d->target].cleared) {
                Uint32 w = GS_W * SCALE, h = GS_H * SCALE;
                if (sGradeCopy == NULL || sGradeW != w || sGradeH != h) {
                    SDL_GPUTextureCreateInfo tci;
                    Uint32 m = w > h ? w : h;
                    if (sGradeCopy != NULL) { SDL_ReleaseGPUTexture(sDev, sGradeCopy); }
                    for (sGradeLevels = 1; (m >> sGradeLevels) > 0; sGradeLevels++) {
                    }
                    SDL_zero(tci);
                    tci.type = SDL_GPU_TEXTURETYPE_2D;
                    tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                    tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
                    tci.width = w;
                    tci.height = h;
                    tci.layer_count_or_depth = 1;
                    tci.num_levels = sGradeLevels; /* (the blur of the energy light and the scene's average) */
                    sGradeCopy = SDL_CreateGPUTexture(sDev, &tci);
                    if (sGradeCopy != NULL) {
                        sGradeW = w;
                        sGradeH = h;
                    } else {
                        sGradeW = sGradeH = sGradeLevels = 0;
                    }
                }
                if (sGradeCopy != NULL) {
                    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
                    SDL_GPUTextureLocation from, to;
                    SDL_GPUColorTargetInfo ft;
                    SDL_GPUTextureSamplerBinding fs[3];
                    float params[16 + GS_LIGHTS * 8];
                    SDL_zero(from);
                    SDL_zero(to);
                    from.texture = sTgCol[d->target];
                    to.texture = sGradeCopy;
                    SDL_CopyGPUTextureToTexture(cp, &from, &to, w, h, 1, false);
                    SDL_EndGPUCopyPass(cp);
                    SDL_GenerateMipmapsForGPUTexture(cmd, sGradeCopy);
                    {   /* the scene's average into the slow one (the first time: taken as it is) */
                        SDL_GPUColorTargetInfo bt;
                        SDL_GPUTextureSamplerBinding bs;
                        SDL_FColor k;
                        /* a level where the picture (512 x 448 GS pixels of the 1024 x 1024 buffer) is ~8 texels across */
                        float lod[4] = {6.0f, 512.0f / (float)GS_W, 448.0f / (float)GS_H, 0.0f};
                        for (float sc3 = SCALE; sc3 > 1.0f; sc3 *= 0.5f) { lod[0] += 1.0f; }
                        SDL_zero(bt);
                        bt.texture = sBalance;
                        bt.load_op = sBalanceFresh ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
                        bt.store_op = SDL_GPU_STOREOP_STORE;
                        BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, &bt, 1, NULL));
                        BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, sAvgPipe));
                        k.r = k.g = k.b = k.a = sBalanceFresh ? 1.0f : 0.06f;
                        BT3_API_CALL(5, SDL_SetGPUBlendConstants(pass, k));
                        bs.texture = sGradeCopy;
                        bs.sampler = sGradeSampler;
                        BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, &bs, 1));
                        BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, lod, sizeof(lod)));
                        BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0));
                        BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                        pass = NULL;
                        sBalanceFresh = 0;
                    }
                    SDL_zero(ft);
                    ft.texture = sTgCol[d->target];
                    ft.load_op = SDL_GPU_LOADOP_LOAD;
                    ft.store_op = SDL_GPU_STOREOP_STORE;
                    BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, &ft, 1, NULL));
                    BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, sGradePipe));
                    fs[0].texture = sGradeCopy;
                    fs[0].sampler = sGradeSampler; /* (level 0 at its own size; the blurs from the mipmaps) */
                    fs[1].texture = sTgDep[d->target]; /* (the ambient shadows read the depth) */
                    fs[1].sampler = sSamplers[6];
                    fs[2].texture = sBalance;
                    fs[2].sampler = sSamplers[6];
                    BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, fs, 3));
                    memcpy(params, d->misc, sizeof(float) * 4);
                    memcpy(params + 4, d->rect, sizeof(float) * 4);
                    memcpy(params + 8, d->orig, sizeof(float) * 4);
                    params[12] = d->blendc;                  /* (the depth buffer's maximum / 65536) */
                    params[13] = (float)d->mode[0] / 100.0f; /* balance */
                    params[14] = (float)d->mode[1] / 100.0f; /* energy light */
                    {   /* the frame's energy lights (gs_draw.c light_add) */
                        int set = d->src >= 0 && d->src < GS_LIGHT_SETS ? d->src : 0, n = gsGradeLightCount[set];
                        params[15] = (float)n;
                        for (int li = 0; li < GS_LIGHTS; li++) {
                            const GsLight *l = &gsGradeLights[set][li];
                            float *o = params + 16 + li * 8;
                            if (li >= n) { memset(o, 0, sizeof(float) * 8); continue; }
                            o[0] = l->x; o[1] = l->y; o[2] = l->rad; o[3] = l->z;
                            o[4] = l->r; o[5] = l->g; o[6] = l->b; o[7] = l->w;
                        }
                    }
                    BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params)));
                    BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0));
                    BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                    pass = NULL;
                }
            }
            continue;
        }
        if (d->native) { /* a native full-screen effect: its own pass on the colour texture alone, reading the alpha copy */
            SDL_GPUColorTargetInfo ft;
            SDL_GPUTextureSamplerBinding fs;
            SDL_Rect sc;
            float params[4];
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                pass = NULL;
            }
            cur = -1;
            if (!gsTargets[d->target].cleared) {
                continue;
            }
            SDL_zero(ft);
            ft.texture = sTgCol[d->target];
            ft.load_op = SDL_GPU_LOADOP_LOAD;
            ft.store_op = SDL_GPU_STOREOP_STORE;
            BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, &ft, 1, NULL));
            BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, d->native == 2 ? sKeyPipe : sOutlinePipe));
            fs.texture = sAuxCopy; /* the ids as copied by the game, not the live alpha (later passes overwrite it) */
            fs.sampler = sSamplers[6]; /* nearest, clamped */
            BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, &fs, 1));
            extern int Port_PageAspectMilli(void); /* plat_stub.c: the shape of the page shown now */
            params[0] = 1333.333f / (float)Port_PageAspectMilli() / (float)GS_W; /* one PS2 pixel across, as wide as at 4:3 (outline.frag) */
            params[1] = 1.0f / (float)GS_H;
            params[2] = 100.0f / 255.0f; /* the dark rectangle's 0x64 */
            params[3] = getenv("BT3_FX_DEBUG") != NULL ? 1.0f : 0.0f;
            BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params)));
            sc = (SDL_Rect){ d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3] };
            BT3_API_CALL(5, SDL_SetGPUScissor(pass, &sc));
            BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0));
            BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
            pass = NULL;
            continue;
        }
        if (feedbackFailed && d->native == 0) {
            feedbackFailed = 0;
            continue; /* the copy could not be recorded: never sample an older scratch image */
        }
        {
            float clearDepth;
            if (clear_draw(d, &clearDepth)) { /* the frame's clear: the render pass clears instead (clear_draw) */
                SDL_GPUColorTargetInfo cts[2];
                SDL_GPUDepthStencilTargetInfo dt;
                if (pass != NULL) {
                    BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
                }
                SDL_zero(cts);
                SDL_zero(dt);
                cts[0].texture = sTgCol[d->target];
                cts[0].load_op = SDL_GPU_LOADOP_CLEAR;
                cts[0].store_op = SDL_GPU_STOREOP_STORE;
                cts[1] = cts[0];
                cts[1].texture = sTgAux[d->target];
                dt.texture = sTgDep[d->target];
                dt.load_op = SDL_GPU_LOADOP_CLEAR;
                dt.store_op = SDL_GPU_STOREOP_STORE;
                dt.clear_depth = clearDepth;
                dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
                dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
                if (depth_discard_on() && depth_dead_after(n)) { dt.store_op = SDL_GPU_STOREOP_DONT_CARE; sDiscardN++; }
                gsTargets[d->target].cleared = 1;
                if (clear_area_on() && areaW[d->target] > 0 && areaH[d->target] > 0) {
                    char area[32];
                    snprintf(area, sizeof(area), "%dx%d", (areaW[d->target] + 63) & ~63, (areaH[d->target] + 63) & ~63);
                    SDL_SetHint("BT3_VULKAN_RENDER_AREA", area);
                    lab_dontcare(cts, 2, &dt);
                    BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, cts, 2, &dt));
                    SDL_ResetHint("BT3_VULKAN_RENDER_AREA");
                    sClearAreaN++;
                } else {
                    lab_dontcare(cts, 2, &dt);
                    BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, cts, 2, &dt));
                }
                stat[9]++;
                if (sShadowStencil) { SDL_SetGPUStencilReference(pass, 0); }
                cur = d->target;
                bound = -1;
                haveIndexBuffer = 0;
                lastPipe = lastUni = lastSampler = -1;
                lastTex = NULL;
                haveFu = haveScissor = haveDateSampler = 0;
                lastBlend = -1.0f;
                continue;
            }
        }
        shadowStart = (sPipes[d->pipeline].key & (1u << 24)) != 0 &&
            (n == 0 || gsDraws[n - 1].native || gsDraws[n - 1].target != d->target ||
             (sPipes[gsDraws[n - 1].pipeline].key & (1u << 24)) == 0);
        if (shadowStart && pass != NULL) {
            BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
            pass = NULL;
            cur = -1;
        }
        if (d->target != cur) {
            SDL_GPUColorTargetInfo ct, cts[2];
            stat[10]++; /* count target switches separately from passes (native operations split them) */
            sPassCause[sPassPrev < 0 ? 0 : shadowStart ? 2 : (n > 0 && gsDraws[n - 1].native) ? 1 : 3]++;
            if (sPassPrev >= 0 && sPassPrev < MAX_TARGETS && d->target < MAX_TARGETS) { sPassPair[sPassPrev][d->target]++; }
            sPassPrev = d->target;
            if (areaW[d->target] > 0 && areaW[d->target] <= 64 && areaH[d->target] > 0 && areaH[d->target] <= 64) {
                static unsigned small; /* the first few passes into a target of at most 64 x 64: what do they draw? */
                if (small < 40 && gGsFrame > 600) {
                    uint32_t e = n, src = 0;
                    int srcFbp = -1, t2;

                    while (e < gsDrawCount && !gsDraws[e].native && gsDraws[e].target == d->target) { e++; }
                    if (d->tex_is_target) {
                        for (t2 = 0; t2 < MAX_TARGETS && t2 < gsTargetCount; t2++) {
                            if (d->tex == (GsTex)(uintptr_t)sTgCol[t2]) { srcFbp = (int)gsTargets[t2].fbp; src = 1; }
                        }
                    }
                    fprintf(stderr, "gpu-small-pass: frame %u: fbp %u area %dx%d, %u draws, first draw: vu %d, %u vertices, samples %s fbp %d, mode %d %d %d %d, scissor %d,%d %dx%d\n",
                            (unsigned)gGsFrame, (unsigned)gsTargets[d->target].fbp, areaW[d->target], areaH[d->target], (unsigned)(e - n),
                            d->vu, (unsigned)d->count, src ? "a target:" : "texture", srcFbp, d->mode[0], d->mode[1], d->mode[2], d->mode[3],
                            d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3]);
                    if (!d->vu && d->first + d->count <= gsVertCount) { /* the quad itself: where it is on the target and what it reads */
                        uint32_t vi;

                        fprintf(stderr, "gpu-small-pass:   pipeline key 0x%08x, blend constant %.3f; vertices (x y, s t q, rgba):", (unsigned)sPipes[d->pipeline].key, d->blendc);
                        for (vi = 0; vi < d->count && vi < 12; vi++) {
                            const Vtx *v = &gsVerts[d->first + vi];

                            fprintf(stderr, " [%.1f %.1f, %.3f %.3f %.3f, %02x%02x%02x%02x]", v->x, v->y, v->s, v->t, v->q, v->r, v->g, v->b, v->a);
                        }
                        fprintf(stderr, "\n");
                    }
                    small++;
                }
            }
            SDL_GPUDepthStencilTargetInfo dt;
            if (pass != NULL) {
                BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
            }
            SDL_zero(ct);
            SDL_zero(dt);
            ct.texture = sTgCol[d->target];
            ct.load_op = gsTargets[d->target].cleared ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
            ct.store_op = SDL_GPU_STOREOP_STORE;
            cts[1] = ct;
            cts[1].texture = sTgAux[d->target];
            if (getenv("BT3_GPU_MAGENTA") != NULL) { ct.clear_color.r = 1.0f; ct.clear_color.b = 1.0f; ct.clear_color.a = 1.0f; }
            dt.texture = sTgDep[d->target];
            dt.load_op = gsTargets[d->target].cleared ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
            dt.store_op = SDL_GPU_STOREOP_STORE;
            /* Shadow batches stay in this pass. The mask has no use after it, so avoid
               loading or storing stencil on all the other render passes. */
            dt.stencil_load_op = shadowStart ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_DONT_CARE;
            dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            if (depth_discard_on() && depth_dead_after(n)) { dt.store_op = SDL_GPU_STOREOP_DONT_CARE; sDiscardN++; }
            gsTargets[d->target].cleared = 1;
            cts[0] = ct;
            {
                int clearLimit = clear_area_on() && ct.load_op != SDL_GPU_LOADOP_LOAD;
                int limit = ((render_area_on() && ct.load_op == SDL_GPU_LOADOP_LOAD) || clearLimit) && areaW[d->target] > 0 && areaH[d->target] > 0;
                if (limit && clearLimit) { sClearAreaN++; }
                if (limit) {
                    char area[32];
                    snprintf(area, sizeof(area), "%dx%d", (areaW[d->target] + 63) & ~63, (areaH[d->target] + 63) & ~63);
                    SDL_SetHint("BT3_VULKAN_RENDER_AREA", area);
                }
                {
                    int kind = ct.load_op != SDL_GPU_LOADOP_LOAD ? (limit ? 2 : 0) : limit ? 2 : 1;
                    unsigned long long full = (unsigned long long)(GS_W * SCALE) * (unsigned long long)(GS_H * SCALE);
                    sPassN[kind]++;
                    sPassPixels[kind] += limit ? (unsigned long long)((areaW[d->target] + 63) & ~63) * (unsigned long long)((areaH[d->target] + 63) & ~63) : full;
                }
                lab_dontcare(cts, 2, &dt);
                BT3_API_CALL(7, pass = SDL_BeginGPURenderPass(cmd, cts, 2, &dt));
                if (limit) { SDL_ResetHint("BT3_VULKAN_RENDER_AREA"); }
                stat[9]++;
            }
            if (sShadowStencil) { SDL_SetGPUStencilReference(pass, 0); }
            cur = d->target;
            bound = -1;
            haveIndexBuffer = 0;
            haveVuStorage = 0;
            lastPipe = lastUni = lastSampler = -1; /* a new pass: everything is set again */
            lastTex = NULL;
            haveFu = haveScissor = haveDateSampler = 0;
            lastBlend = -1.0f;
        }
        if (bound != (d->vu != 0)) {
            vb.buffer = d->vu ? sVuVbuf : sVbuf;
            vb.offset = 0;
            BT3_API_CALL(6, SDL_BindGPUVertexBuffers(pass, 0, &vb, 1));
            stat[0]++;
            if (d->vu && !haveIndexBuffer) {
                SDL_GPUBufferBinding ib;
                ib.buffer = sVuIbuf;
                ib.offset = 0;
                BT3_API_CALL(6, SDL_BindGPUIndexBuffer(pass, &ib, sVuIndex16 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT));
                haveIndexBuffer = 1;
            }
            if (d->vu && sVuStorageOn) {
                SDL_GPUBufferBinding instanceVb;
                instanceVb.buffer = sVuIndexVbuf;
                instanceVb.offset = 0;
                BT3_API_CALL(6, SDL_BindGPUVertexBuffers(pass, 1, &instanceVb, 1));
                stat[0]++;
            }
            bound = d->vu != 0;
        }
        /* Only what changed since the previous draw is set again: most of a frame's 2,000 draws differ from their
           neighbour in one thing (the matrix, or the texture), and each call below costs time in the graphics
           driver (a texture binding makes the library write a new descriptor set). */
        /* Uniform blocks are immutable for this frame. Different draw records can carry identical bytes,
           so compare their contents rather than their allocation indices before pushing another block. */
        if (d->vu && !sVuStorageOn && (lastUni < 0 ||
            (d->uniform != lastUni && memcmp(&gsVuUni[d->uniform], &gsVuUni[lastUni], sizeof(Vu0Uniform)) != 0))) {
            BT3_API_CALL(2, SDL_PushGPUVertexUniformData(cmd, 0, &gsVuUni[d->uniform], sizeof(Vu0Uniform)));
            stat[1]++;
            lastUni = (int)d->uniform;
        }
        /* the alpha bytes: kept where they are read later, left alone elsewhere (aux_plan) */
        pipe = (int)d->pipeline;
        split = 0;
        if (aux_plan_on() && (sPipes[pipe].key >> 16 & SDL_GPU_COLORCOMPONENT_A)) {
            const int16_t *r = sAuxNeed[n];
            if (r[2] <= r[0]) {
                pipe = pipe_no_aux(pipe);
            } else if (!d->vu && (r[0] > d->scissor[0] || r[1] > d->scissor[1] || r[2] < d->scissor[0] + d->scissor[2] ||
                                  r[3] < d->scissor[1] + d->scissor[3]) && pipe_no_aux(pipe) != pipe) {
                split = 1; /* (a vertex program's draw is not split: its vertices would be worked out again) */
            }
        }
        if (lab_frame() == 6 || raster_depth_on()) { pipe = lab_zpipe(pipe); }
        if (pipe != lastPipe) {
            BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, pipe_ptr(pipe)));
            stat[2]++;
            lastPipe = pipe;
        }
        if (d->vu && sVuStorageOn && !haveVuStorage) {
            SDL_GPUBuffer *storage = sVuUniformBuf[sVuUniformSlot];
            BT3_API_CALL(6, SDL_BindGPUVertexStorageBuffers(pass, 0, &storage, 1));
            haveVuStorage = 1;
        }
        if (!haveDateSampler) {
            SDL_GPUTextureSamplerBinding dateBinding;
            dateBinding.texture = sDateCopy;
            dateBinding.sampler = sSamplers[6];
            BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 1, &dateBinding, 1));
            stat[8]++;
            haveDateSampler = 1;
        }
        if ((SDL_GPUTexture *)(uintptr_t)d->tex != lastTex || (int)d->sampler != lastSampler) {
            SDL_GPUTextureSamplerBinding one;
            lastTex = (SDL_GPUTexture *)(uintptr_t)d->tex;
            lastSampler = (int)d->sampler;
            one.texture = lastTex;
            one.sampler = sSamplers[d->sampler];
            BT3_API_CALL(1, SDL_BindGPUFragmentSamplers(pass, 0, &one, 1));
            stat[3]++;
        }
        {
            /* Compare the recorded draw directly with the last uniform first. Most adjacent draws share these
               values; do not clear and rebuild an 80-byte structure on every draw just to discover that. Keep
               the comparisons byte-exact (including signed zero / NaN payloads), as the old whole-struct test. */
            float extra0 = d->vu ? (gsVuUni[d->uniform].misc[2] > 0.0f ? gsVuUni[d->uniform].misc[2] : 0.0f) : gsZMax;
            float extra1 = (sPipes[d->pipeline].key & (1u << 9)) ? 1.0f : 0.0f;
            int same = haveFu && memcmp(d->mode, lastFu.mode, sizeof(d->mode)) == 0 &&
                       memcmp(d->misc, lastFu.misc, sizeof(d->misc)) == 0 &&
                       memcmp(d->rect, lastFu.rect, sizeof(d->rect)) == 0 &&
                       memcmp(d->orig, lastFu.orig, sizeof(d->orig)) == 0 &&
                       memcmp(&extra0, &lastFu.extra[0], sizeof(extra0)) == 0 &&
                       memcmp(&extra1, &lastFu.extra[1], sizeof(extra1)) == 0;
            if (!same) {
                memset(&fu, 0, sizeof(fu));
                memcpy(fu.mode, d->mode, sizeof(fu.mode));
                memcpy(fu.misc, d->misc, sizeof(fu.misc));
                memcpy(fu.rect, d->rect, sizeof(fu.rect));
                memcpy(fu.orig, d->orig, sizeof(fu.orig));
                fu.extra[0] = extra0;
                fu.extra[1] = extra1;
                BT3_API_CALL(3, SDL_PushGPUFragmentUniformData(cmd, 0, &fu, sizeof(fu)));
                stat[4]++;
                memcpy(&lastFu, &fu, sizeof(fu));
                haveFu = 1;
            }
        }
        if (d->blendc != lastBlend) {
            bc.r = bc.g = bc.b = bc.a = d->blendc;
            BT3_API_CALL(5, SDL_SetGPUBlendConstants(pass, bc));
            stat[5]++;
            lastBlend = d->blendc;
        }
        if (!haveScissor || memcmp(d->scissor, lastScissor, sizeof(d->scissor)) != 0) {
            SDL_Rect r = { d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3] };
            if (lab_frame() == 1) { r.x = 0; r.y = 0; r.w = 1; r.h = 1; }
            BT3_API_CALL(5, SDL_SetGPUScissor(pass, &r));
            stat[6]++;
            memcpy(lastScissor, d->scissor, sizeof(lastScissor));
            haveScissor = 1;
        }
        if (fx_measure(d)) {
            continue;
        }
        if (d->vu) {
            stat[7]++;
            if (!lab_nodraw()) {
                if (((sPipes[d->pipeline].key >> 13) & 3u) == 2u) {
                    BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, d->count, 1, d->first, sVuStorageOn ? d->uniform : 0));
                } else {
                    BT3_API_CALL(4, SDL_DrawGPUIndexedPrimitives(pass, d->count, 1, d->first, 0, sVuStorageOn ? d->uniform : 0));
                }
            }
        } else if (split) {
            /* inside the part read later with the byte, the rest of its scissor without: four bands around it */
            const int16_t *r = sAuxNeed[n];
            int sx0 = d->scissor[0], sy0 = d->scissor[1], sx1 = sx0 + d->scissor[2], sy1 = sy0 + d->scissor[3], b;
            SDL_Rect in = { r[0], r[1], r[2] - r[0], r[3] - r[1] }, out[4];
            out[0] = (SDL_Rect){ sx0, sy0, sx1 - sx0, r[1] - sy0 };
            out[1] = (SDL_Rect){ sx0, r[3], sx1 - sx0, sy1 - r[3] };
            out[2] = (SDL_Rect){ sx0, r[1], r[0] - sx0, r[3] - r[1] };
            out[3] = (SDL_Rect){ r[2], r[1], sx1 - r[2], r[3] - r[1] };
            BT3_API_CALL(5, SDL_SetGPUScissor(pass, &in));
            stat[6]++;
            stat[7]++;
            if (!lab_nodraw()) { BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, d->count, 1, d->first, 0)); }
            lastPipe = pipe_no_aux(pipe);
            BT3_API_CALL(0, SDL_BindGPUGraphicsPipeline(pass, pipe_ptr(lastPipe)));
            for (b = 0; b < 4; b++) {
                if (out[b].w > 0 && out[b].h > 0) {
                    BT3_API_CALL(5, SDL_SetGPUScissor(pass, &out[b]));
                    stat[6]++;
                    stat[7]++;
                    if (!lab_nodraw()) { BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, d->count, 1, d->first, 0)); }
                }
            }
            haveScissor = 0;
        } else {
            stat[7]++;
            if (!lab_nodraw()) { BT3_API_CALL(4, SDL_DrawGPUPrimitives(pass, d->count, 1, d->first, 0)); }
        }
    }
    if (pass != NULL) {
        BT3_API_CALL(7, SDL_EndGPURenderPass(pass));
    }
    /* Show the frame's own buffer: the one sceGsSwapDBuff set up for this frame. (Guessing "the buffer with the most
       draws" showed the shadow buffer, a grey fighter on black, on frames where it happened to receive more.) */
    best = gGsMainFbp >= 0 ? GsDraw_TargetGet((uint32_t)gGsMainFbp, 0) : -1;
    for (i = 0; best < 0 && i < gsTargetCount; i++) {
        best = i;
    }
    sEndT[2] = gpu_now();
    waitMark = gpu_now();
    present_flush(); /* the frame before is submitted before this frame asks for its swapchain image (SDL pairs them by count) */
    presentFlushNs = gpu_now() - waitMark;
    waitMark = gpu_now();
    acquired = SDL_WaitAndAcquireGPUSwapchainTexture(cmd, sWindow, &swap, &sw, &sh);
    swapchainAcquireNs = gpu_now() - waitMark;
    sEndT[3] = gpu_now();
    if (acquired && swap != NULL && best >= 0 && gsTargets[best].cleared) {
        SDL_GPUBlitInfo bl;
        SDL_zero(bl);
        bl.source.texture = sTgCol[best];
        bl.source.w = 512 * SCALE;
        bl.source.h = 448 * SCALE;
        bl.destination.texture = swap;
        {
            /* The picture keeps its shape whatever the window's: 4:3, or 16:9 in widescreen, centred, the rest
               black. (The 512 x 448 buffer is not square-pixelled: it always fills a 4:3 or 16:9 screen.) */
            extern int Port_PageAspectMilli(void); /* plat_stub.c: 4:3 while the menus run, if asked for */
            float want = (float)Port_PageAspectMilli() / 1000.0f;
            Uint32 w = sw, h = sh;
            if ((float)sw > (float)sh * want) {
                w = (Uint32)((float)sh * want + 0.5f);
            } else {
                h = (Uint32)((float)sw / want + 0.5f);
            }
            bl.destination.x = (sw - w) / 2;
            bl.destination.y = (sh - h) / 2;
            bl.destination.w = w;
            bl.destination.h = h;
            bl.clear_color.a = 1.0f;
        }
        bl.load_op = SDL_GPU_LOADOP_CLEAR;
        bl.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(cmd, &bl);
        gUiPresentX = (int)bl.destination.x; /* the stage-name overlay maps game pixels through this rectangle */
        gUiPresentY = (int)bl.destination.y;
        gUiPresentW = (int)bl.destination.w;
        gUiPresentH = (int)bl.destination.h;
        Ui_Draw(cmd, swap);
        {   /* BT3_UI_SHOT=<frame>:<file.ppm>: the window's picture with the settings window on it, for checking
                the settings window without a person or a screen capture (drawn a second time into a texture) */
            static int frame = -1;
            static const char *file;
            if (frame < 0) {
                frame = 0;
                if (getenv("BT3_UI_SHOT") != NULL && (file = strchr(getenv("BT3_UI_SHOT"), ':')) != NULL) {
                    frame = atoi(getenv("BT3_UI_SHOT"));
                    file++;
                }
            }
            if (frame > 0 && gGsFrame >= (unsigned)frame) {
                SDL_GPUTextureCreateInfo ci;
                SDL_GPUTransferBuffer *tb;
                SDL_GPUTextureRegion src;
                SDL_GPUTextureTransferInfo dst;
                SDL_GPUCommandBuffer *c2;
                SDL_GPUCopyPass *cp;
                SDL_GPUFence *fence;
                SDL_GPUTexture *tex;
                SDL_GPUTextureFormat fmt = SDL_GetGPUSwapchainTextureFormat(sDev, sWindow);
                int bgr = fmt == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM || fmt == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
                uint64_t required = (uint64_t)sw * sh * 4u;
                uint8_t *px;
            int gpuReady = 0;
                FILE *fp;
                Uint32 x, y;

                frame = 0;
                if (required <= UINT32_MAX && shot_xfer_ensure((Uint32)required)) {
                    tb = sShotXfer;
                    SDL_zero(ci);
                    ci.type = SDL_GPU_TEXTURETYPE_2D;
                    ci.format = fmt;
                    ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
                    ci.width = sw;
                    ci.height = sh;
                    ci.layer_count_or_depth = 1;
                    ci.num_levels = 1;
                    tex = SDL_CreateGPUTexture(sDev, &ci);
                    if (tex != NULL) {
                        c2 = SDL_AcquireGPUCommandBuffer(sDev);
                        if (c2 != NULL) {
                            bl.destination.texture = tex;
                            SDL_BlitGPUTexture(c2, &bl);
                            Ui_DrawAgain(c2, tex);
                            SDL_zero(src);
                            src.texture = tex;
                            src.w = sw;
                            src.h = sh;
                            src.d = 1;
                            SDL_zero(dst);
                            dst.transfer_buffer = tb;
                            cp = SDL_BeginGPUCopyPass(c2);
                            if (cp != NULL) {
                                SDL_DownloadFromGPUTexture(cp, &src, &dst);
                                SDL_EndGPUCopyPass(cp);
                                fence = gpu_submit_fence_checked(c2, "screenshot");
                                if (fence != NULL) {
                                    gpuReady = gpu_wait_fences_checked(&fence, 1, "screenshot-readback");
                                    SDL_ReleaseGPUFence(sDev, fence);
                                } else {
                                    gpuReady = gpu_wait_idle_checked("screenshot-idle-fallback");
                                }
                                px = gpuReady ? SDL_MapGPUTransferBuffer(sDev, tb, false) : NULL;
                                fp = px != NULL ? fopen(file, "wb") : NULL;
                                if (fp != NULL) {
                                    fprintf(fp, "P6\n%u %u\n255\n", sw, sh);
                                    for (y = 0; y < sh; y++) {
                                        for (x = 0; x < sw; x++) {
                                            const uint8_t *q = &px[(y * sw + x) * 4];
                                            uint8_t rgb[3] = {q[bgr ? 2 : 0], q[1], q[bgr ? 0 : 2]};
                                            fwrite(rgb, 1, 3, fp);
                                        }
                                    }
                                    fclose(fp);
                                }
                                if (px != NULL) SDL_UnmapGPUTransferBuffer(sDev, tb);
                            }
                        }
                        SDL_ReleaseGPUTexture(sDev, tex);
                    }
                }
            }
        }
    }
    sEndT[4] = gpu_now();
    probe_ask("before the next submit");
    if (getenv("BT3_LAG_LOG") != NULL || (time_probe_on() && (gGsFrame % 30 == 15 || lab_frame() != 0))) { present_flush(); }
    if (getenv("BT3_LAG_LOG") != NULL) { /* (and when the graphics chip has finished it: lag_fence) */
        uint64_t submitT0 = gpu_now();
        SDL_GPUFence *f = gpu_submit_fence_checked(cmd, "readback-or-lag-probe");
        submitNs = gpu_now() - submitT0;
        extern void Port_LagMark(int what);
        Port_LagMark('S');
        lag_fence(f);
    } else if (time_probe_on() && (gGsFrame % 30 == 15 || lab_frame() != 0)) {
        /* Setting "gpu_time_probe": the chip is made idle first, so this frame runs alone on it. The time from the submit
           until its fence signals is then the frame's chip time, unless the fence was already signalled when the submit
           returned (the present waited for it): then it is only known to be shorter than the submit call. */
        uint64_t t0, t1;
        SDL_GPUFence *f;
        gpu_wait_idle_checked("gpu-idle");
        t0 = gpu_now();
        f = gpu_submit_fence_checked(cmd, "readback-or-lag-probe");
        t1 = gpu_now();
        submitNs = t1 - t0;
        if (f != NULL) {
            int done = SDL_QueryGPUFence(sDev, f) ? 1 : 0;
            if (!done) { gpu_wait_fences_checked(&f, 1, "fence-wait"); }
            if (!lab_frame()) {
                sAloneNs += gpu_now() - t0;
                sAloneSubmitNs += submitNs;
                sAloneDone += done;
                sAloneN++;
            }
            SDL_ReleaseGPUFence(sDev, f);
            fprintf(stderr, "%s: frame %u: %.2f ms from submit to the chip's end (submit call %.2f ms, %s at its return)\n",
                    lab_frame() == 1 ? "gpu-lab (scissors cut to 1 pixel)" : lab_frame() == 2 ? "gpu-lab-nodraw (no draw calls, passes kept)" : lab_frame() == 3 ? "gpu-lab-nopass (no draws, no attachment loads/stores)" : lab_frame() == 4 ? "gpu-lab-uploads (nothing replayed: uploads only)" : lab_frame() == 5 ? "gpu-lab-nonative (no draws, no loads/stores, no copies or effects)" : lab_frame() == 7 ? "gpu-lab-nodate (no date copies)" : lab_frame() == 8 ? "gpu-lab-notable (no table passes)" : lab_frame() == 9 ? "gpu-lab-noother (no effects, aux copies or grading)" : lab_frame() == 6 ? "gpu-lab-zraster (depth-writing draws with the rasterizer's depth)" : lab_frame() == 10 ? "gpu-lab-nofighters (no vertex-program-0 draws)" : lab_frame() == 11 ? "gpu-lab-nostage (no vertex-program-4 draws)" : lab_frame() == 12 ? "gpu-lab-nofans (no vertex-program-6 draws)" : lab_frame() == 13 ? "gpu-lab-no2d (no plain draws: 2D, HUD, text, sprites)" : lab_frame() == 14 ? "gpu-lab-nofbtex (no plain draws that sample a frame buffer)" : lab_frame() == 15 ? "gpu-lab-nobig (no plain draws over a quarter of the picture)" : lab_frame() == 16 ? "gpu-lab-nowork (no plain draws into targets other than the shown one)" : lab_frame() == 17 ? "gpu-lab-nountextured (no untextured plain draws: fills, bars, fades)" : lab_frame() == 18 ? "gpu-lab-notiny (no plain draws under 2% of the picture)" : lab_frame() == 19 ? "gpu-lab-nosmall (no plain draws of 2% to 8% of the picture)" : lab_frame() == 20 ? "gpu-lab-nomedium (no plain draws of 8% to 25% of the picture)" : "gpu-alone", (unsigned)gGsFrame, (double)(gpu_now() - t0) / 1e6, (double)submitNs / 1e6, done ? "chip already done: so at most this" : "chip still working");
            if (lab_frame() >= 14 && lab_frame() <= 20 && sLabSkDraws != 0) {
                unsigned c;
                fprintf(stderr, "gpu-lab-skipped: kind %d: %u draws left out, %.2f pictures of box area in all; by pipeline key / texture mode:", lab_frame(), sLabSkDraws, (double)sLabSkShare);
                for (c = 0; c < sLabSkClasses; c++) {
                    fprintf(stderr, " [key %08x mode %d: %u draws, %.2f pictures]", sLabSk[c].key, sLabSk[c].mode, sLabSk[c].n, (double)sLabSk[c].share);
                }
                fprintf(stderr, "\n");
            }
            sLabSkClasses = sLabSkDraws = 0; sLabSkShare = 0.0f;
        }
        { extern void Port_LagMark(int what); Port_LagMark('S'); }
    } else if (present_thread_on()) {
        uint64_t submitT0 = gpu_now();
        present_hand_over(cmd); /* the thread submits and presents it; this one goes on with the next frame */
        submitNs = gpu_now() - submitT0;
        { extern void Port_LagMark(int what); Port_LagMark('S'); }
    } else {
        uint64_t submitT0 = gpu_now();
        gpu_submit_checked(cmd, "frame-or-auxiliary");
        submitNs = gpu_now() - submitT0;
        { extern void Port_LagMark(int what); Port_LagMark('S'); }
    }
    sEndT[5] = gpu_now(); /* before the lines below are written: "handing over" is the submit, not the log */
    if (apiLog && gGsFrame % 30 == 0) {
        static const char *apiNames[8] = {"pipeline", "sampler", "vu-uniform", "fu-uniform", "draw", "dynamic", "vertex-buffer", "render-pass"};
        int k;
        fprintf(stderr, "vk-api: frame %u sampled 1/64; submit/handover %.2f ms", gGsFrame, (double)submitNs / 1e6);
        for (k = 0; k < 8; k++) {
            fprintf(stderr, "; %s %u calls/%u samples ~%.2f ms", apiNames[k], apiCount[k], apiSamples[k],
                    (double)apiNs[k] * 64.0 / 1e6);
        }
        fprintf(stderr, "; no synchronous fence probe (normal present path)");
        fputc('\n', stderr);
    }
#undef BT3_API_CALL
    {   /* BT3_DRAW_LOG=<ms>: each picture whose drawing took longer, from the start of its list to the driver, in parts:
           to find what makes a drawing slow now and then (a laptop: 1 in 10 took 10 to 20 ms instead of 2) */
        static int limit = -1;
        extern uint64_t gDrawStartNs, gDrawTexNs, gDrawPipeNs, gDrawUpBytes, gDrawImgNs, gDrawLookNs, gDrawVuNs, gDrawXferNs;
        extern uint64_t gDrawXferMaxNs;
        extern uint32_t gDrawXferMaxBytes, gDrawXferMaxPsm, gDrawXferMaxW, gDrawXferMaxH;
        extern uint64_t gDrawVuStateNs, gDrawVuUniformNs, gDrawVuIndexNs, gDrawVuRecordNs;
        extern unsigned gDrawVuStateCalls, gDrawVuStateSame;
        extern unsigned gDrawVuStripMergeCandidates, gDrawVuSameStateDifferentUniform;
        extern unsigned gDrawVu4Strips, gDrawVu4Merged;
        extern uint64_t gDrawVu4IndicesAvoided;
        extern uint64_t gDrawVu4StateNs, gDrawVu4UniformNs, gDrawVu4RecordNs;
        extern unsigned gDrawVu4StateCalls;
        extern unsigned gDrawTexLookups, gDrawTexLastHits, gDrawTexBucketLookups, gDrawTexBucketHits, gDrawTexDecodes;
        extern uint64_t gDrawTexPageChecks;
        extern unsigned gDrawNewTex, gDrawImgMade, gDrawImgFreed, gDrawImgPooled, gGsFrame;
        extern int gDrawTexProfileActive;
        extern uint64_t gDrawTexPageHashNs, gDrawTexClutHashNs, gDrawTexBucketNs, gDrawTexBuildNs;
        extern uint64_t gDrawTexDecodeNs, gDrawTexCreateNs, gDrawTexUploadNs;
        extern uint64_t gGsPageHashCacheHits, gGsPageHashCacheMisses;
        extern unsigned gDrawTexPageHashCalls, gDrawTexPageHashPages, gDrawTexPageFastHits;
        extern unsigned gDrawTexClutHits, gDrawTexClutMisses, gDrawTexClutCollisions;
        extern unsigned gDrawTexBucketLookups, gDrawTexBucketHits, gDrawTexBucketMisses, gDrawTexBucketProbes, gDrawTexBucketMaxProbes;
        extern int gDrawLogged;
        if (limit < 0) {
            limit = getenv("BT3_DRAW_LOG") != NULL ? atoi(getenv("BT3_DRAW_LOG")) :
                    25; /* report only slow frames by default on Android */
        }
        if (limit > 0 && !gDrawLogged && gDrawStartNs != 0) {
            uint64_t now = gpu_now(), total = sEndT[5] - gDrawStartNs;
            int sample = !GS_VERBOSE_ENABLED || gGsFrame % 30 == 0, report = sample && total >= (uint64_t)limit * 1000000ull;
            /* a stutter between two samples: 80 ms or more, at most one line a second */
            static uint64_t lastHitch;
            if (!sample && total >= 80000000ull && now - lastHitch >= 1000000000ull) {
                lastHitch = now;
                report = 1;
            }
            gDrawLogged = 1;
            if (report) {
                uint64_t walk = sEndT[0] > gDrawStartNs ? sEndT[0] - gDrawStartNs : 0;
                fprintf(stderr, "draw: frame %u: %.1f ms: the list %.1f (of it vertex programs %.1f, pictures into GS memory %.1f, texture lookups %.1f, %u new textures decoded %.1f, pipelines made %.1f), "
                                "uploads %.1f, issuing the draws %.1f, waiting for previous present %.1f, acquiring screen buffer %.1f, showing %.1f, handing over %.1f; "
                                "images made %u (%.1f ms) and %u spares taken, released %u, uploaded %u KB\n",
                        gGsFrame, (double)total / 1e6, (double)walk / 1e6, (double)gDrawVuNs / 1e6, (double)gDrawXferNs / 1e6, (double)gDrawLookNs / 1e6, gDrawNewTex, (double)gDrawTexNs / 1e6, (double)gDrawPipeNs / 1e6,
                        (double)(sEndT[1] - sEndT[0]) / 1e6, (double)(sEndT[2] - sEndT[1]) / 1e6,
                         (double)presentFlushNs / 1e6, (double)swapchainAcquireNs / 1e6,
                        (double)(sEndT[4] - sEndT[3]) / 1e6, (double)(sEndT[5] - sEndT[4]) / 1e6, gDrawImgMade, (double)gDrawImgNs / 1e6, gDrawImgPooled, gDrawImgFreed,
                        (unsigned)(gDrawUpBytes / 1024));
                fprintf(stderr, "draw-gs-image: frame %u: total %.2f ms; slowest IMAGE %.2f ms, %u bytes, PSM 0x%02x, rectangle %ux%u\n",
                        gGsFrame, (double)gDrawXferNs / 1e6, (double)gDrawXferMaxNs / 1e6,
                        gDrawXferMaxBytes, gDrawXferMaxPsm, gDrawXferMaxW, gDrawXferMaxH);
                if (gDrawTexProfileActive) {
                    fprintf(stderr, "draw-tex-profile: frame %u sampled 1/30: page-hash %.3f ms (%u calls, %u pages; page-cache %llu hits/%llu misses; last-texture fast hits %u), CLUT %.3f ms (%u hits, %u misses, %u memo collisions), bucket %.3f ms (%u lookups, %u hits, %u misses, %u probes, max %u), build total %.3f ms; decode %.3f, GPU create %.3f, upload %.3f ms (%u new textures)\n",
                            gGsFrame, (double)gDrawTexPageHashNs / 1e6,
                            gDrawTexPageHashCalls, gDrawTexPageHashPages,
                            (unsigned long long)gGsPageHashCacheHits, (unsigned long long)gGsPageHashCacheMisses,
                            gDrawTexPageFastHits,
                            (double)gDrawTexClutHashNs / 1e6, gDrawTexClutHits, gDrawTexClutMisses,
                            gDrawTexClutCollisions,
                            (double)gDrawTexBucketNs / 1e6, gDrawTexBucketLookups, gDrawTexBucketHits,
                            gDrawTexBucketMisses, gDrawTexBucketProbes, gDrawTexBucketMaxProbes,
                            (double)gDrawTexBuildNs / 1e6, (double)gDrawTexDecodeNs / 1e6,
                            (double)gDrawTexCreateNs / 1e6, (double)gDrawTexUploadNs / 1e6, gDrawNewTex);
                }
                fprintf(stderr, "draw-vu: frame %u: VU0 draw_state %.2f ms (of VU programs %.2f ms); %u state calls, %u merged, %u strip merge candidates, %u same-state/different-uniform; %u total draws, %u indices, %u uniform blocks\n",
                        gGsFrame, (double)gDrawVuStateNs / 1e6, (double)gDrawVuNs / 1e6, gDrawVuStateCalls, gDrawVuStateSame, gDrawVuStripMergeCandidates, gDrawVuSameStateDifferentUniform, gsDrawCount, gsVuIdxCount, gsVuUniCount);
                {
                    extern unsigned gDrawVuLayerDraws[8], gDrawVuLayerVerts[8];
                    fprintf(stderr, "draw-vu-layers: frame %u: recorded VU0 draws/vertices by layer (1 shading, 2 DATE, 4 debris, 6 rim, others as the game sends): 0:%u/%u 1:%u/%u 2:%u/%u 3:%u/%u 4:%u/%u 5:%u/%u 6:%u/%u 7:%u/%u\n", gGsFrame,
                            gDrawVuLayerDraws[0], gDrawVuLayerVerts[0], gDrawVuLayerDraws[1], gDrawVuLayerVerts[1], gDrawVuLayerDraws[2], gDrawVuLayerVerts[2],
                            gDrawVuLayerDraws[3], gDrawVuLayerVerts[3], gDrawVuLayerDraws[4], gDrawVuLayerVerts[4], gDrawVuLayerDraws[5], gDrawVuLayerVerts[5],
                            gDrawVuLayerDraws[6], gDrawVuLayerVerts[6], gDrawVuLayerDraws[7], gDrawVuLayerVerts[7]);
                }
                fprintf(stderr, "draw-vu-prep: frame %u: VU0 uniform %.2f ms, geometry/index %.2f ms, record/merge %.2f ms (state %.2f ms; diagnostic timers)\n",
                        gGsFrame, (double)gDrawVuUniformNs / 1e6, (double)gDrawVuIndexNs / 1e6,
                        (double)gDrawVuRecordNs / 1e6, (double)gDrawVuStateNs / 1e6);
                fprintf(stderr, "draw-vu4: frame %u: %u strips, %u merged, %llu triangle-list indices avoided\n",
                        gGsFrame, gDrawVu4Strips, gDrawVu4Merged, (unsigned long long)gDrawVu4IndicesAvoided);
                fprintf(stderr, "draw-vu4-prep: frame %u: state %.2f ms, uniform %.2f ms, record/merge %.2f ms (%u state calls; diagnostic timers)\n",
                        gGsFrame, (double)gDrawVu4StateNs / 1e6, (double)gDrawVu4UniformNs / 1e6,
                        (double)gDrawVu4RecordNs / 1e6, gDrawVu4StateCalls);
                fprintf(stderr, "upload-detail: frame %u items %d bytes %u KB; acquire %.2f ms, begin %.2f, geom-map %.2f, geom-memcpy %.2f, geom-unmap %.2f, geom-enqueue %.2f, geom-total %.2f, transfer-create %.2f, map %.2f, memcpy %.2f, enqueue %.2f, unmap %.2f, framebuffer %.2f, end-copy %.2f ms\n",
                        gGsFrame, uploadItems, uploadBytes / 1024,
                        (double)uploadDetail[0] / 1e6, (double)uploadDetail[1] / 1e6,
                        (double)uploadDetail[9] / 1e6, (double)uploadDetail[10] / 1e6,
                        (double)uploadDetail[11] / 1e6, (double)uploadDetail[12] / 1e6,
                        (double)uploadDetail[13] / 1e6, (double)uploadDetail[2] / 1e6,
                        (double)uploadDetail[3] / 1e6, (double)uploadDetail[4] / 1e6,
                        (double)uploadDetail[5] / 1e6, (double)uploadDetail[6] / 1e6,
                        (double)uploadDetail[7] / 1e6, (double)uploadDetail[8] / 1e6);
            }
        }
    }
    {   /* spare images for coming bursts, when this picture left time (the drawing from its list's start) */
        extern uint64_t gDrawStartNs;
        pool_refill(gDrawStartNs != 0 ? gpu_now() - gDrawStartNs : ~0ull);
        targets_refill(gDrawStartNs != 0 ? gpu_now() - gDrawStartNs : ~0ull); /* (and spare render targets) */
        {   /* Report after refill so these counters are not cleared at the next list start. */
            extern int gDrawLogged;
            extern unsigned gDrawPoolRequests, gDrawPoolEligible, gDrawPoolHits, gDrawPoolMisses;
            extern unsigned gDrawPoolOff, gDrawPoolFormat, gDrawPoolLevels, gDrawPoolSize, gDrawPoolDimensions, gDrawPoolTableFull;
            extern unsigned gDrawPoolRefillCalls, gDrawPoolRefillMade, gDrawPoolRefillDisabled, gDrawPoolRefillBusy;
            extern unsigned gDrawPoolRefillBudget, gDrawPoolRefillMemory, gDrawPoolRefillFailed;
            extern uint64_t gDrawPoolRefillNs;
            if (gDrawLogged) {
                int poolIndex;
                fprintf(stderr, "draw-tex-pool: frame %u: requests %u eligible %u hits %u misses %u; excluded off %u format %u levels %u size %u dimensions %u table-full %u; refill calls %u made %u skipped disabled %u busy %u time-budget %u memory-cap %u failed %u; refill %.3f ms\n",
                        gGsFrame, gDrawPoolRequests, gDrawPoolEligible, gDrawPoolHits, gDrawPoolMisses,
                        gDrawPoolOff, gDrawPoolFormat, gDrawPoolLevels, gDrawPoolSize, gDrawPoolDimensions, gDrawPoolTableFull,
                        gDrawPoolRefillCalls, gDrawPoolRefillMade, gDrawPoolRefillDisabled, gDrawPoolRefillBusy,
                        gDrawPoolRefillBudget, gDrawPoolRefillMemory, gDrawPoolRefillFailed, (double)gDrawPoolRefillNs / 1e6);
                for (poolIndex = 0; poolIndex < sPoolCount; poolIndex++) {
                    if (sPool[poolIndex].listGs + sPool[poolIndex].listClut + sPool[poolIndex].listPack +
                        sPool[poolIndex].listOther + sPool[poolIndex].listMade != 0) {
                        fprintf(stderr, "draw-tex-pool-size: frame %u: %ux%u gs %u clut %u pack %u other %u hits %u misses %u made %u reserve %d/%d demand %u/256\n",
                                gGsFrame, sPool[poolIndex].w, sPool[poolIndex].h, sPool[poolIndex].listGs,
                                sPool[poolIndex].listClut, sPool[poolIndex].listPack, sPool[poolIndex].listOther,
                                sPool[poolIndex].listHits, sPool[poolIndex].listMisses, sPool[poolIndex].listMade,
                                sPool[poolIndex].count, sPool[poolIndex].want, sPool[poolIndex].demandQ8);
                    }
                }
            }
        }
    }
    {   /* BT3_GS_VERBOSE: once a second, where the end of the frame spends its time */
        static uint64_t sum[5];
        static int count;
        sum[0] += sEndT[1] - sEndT[0];
        sum[1] += sEndT[2] - sEndT[1];
        sum[2] += sEndT[3] - sEndT[2];
        sum[3] += sEndT[4] - sEndT[3];
        sum[4] += sEndT[5] - sEndT[4];
        if (++count == 60) {
            if (GS_VERBOSE_ENABLED) {
                fprintf(stderr, "time:   of ending the frame: uploads %.2f ms, issuing the draws %.2f, waiting for the screen's buffer %.2f, "
                                "showing %.2f, handing over to the driver %.2f\n",
                        (double)sum[0] / 60e6, (double)sum[1] / 60e6, (double)sum[2] / 60e6, (double)sum[3] / 60e6, (double)sum[4] / 60e6);
            }
            count = 0;
            memset(sum, 0, sizeof(sum));
        }
    }
    {   /* Average state-change counts over 30 frames; cheap counters, no per-draw logging. */
        int k;
        for (k = 0; k < 11; k++) { statSum[k] += stat[k]; }
        if (++statFrames == 30) {
            if (GS_VERBOSE_ENABLED) {
                fprintf(stderr, "natives: avg/30f: 1:%llu 2:%llu 3:%llu 4:%llu(aux copies) 5:%llu(date copies) 6:%llu pictures:%llu, date copies skipped %llu (%llu of them for the area only)\n",
                        sNatSum[1] / 30, sNatSum[2] / 30, sNatSum[3] / 30, sNatSum[4] / 30, sNatSum[5] / 30, sNatSum[6] / 30, sNatSum[7] / 30, sDateSkipped / 30, sDateSkippedArea / 30);
                if (sFillClasses != 0) { /* the five classes with most scissor area, per frame */
                    unsigned used[5] = {0}, r, c;
                    double tot = 0.0;
                    for (c = 0; c < sFillClasses; c++) { tot += sFillPx[c]; }
                    for (r = 0; r < 5; r++) {
                        int best = -1;
                        for (c = 0; c < sFillClasses; c++) {
                            unsigned q, taken = 0;
                            for (q = 0; q < r; q++) { if (used[q] == c) { taken = 1; } }
                            if (!taken && (best < 0 || sFillPx[c] > sFillPx[best])) { best = (int)c; }
                        }
                        if (best < 0) { break; }
                        used[r] = (unsigned)best;
                        fprintf(stderr, "gpu-fill: class %u: blend %03x depth %u/%u mask %x %s%s%s: %.2f MP/frame of %.2f, %u draws/frame (%u of them over 40%% of the picture)\n",
                                r + 1, sFillKey[best] & 0x3FFu, (sFillKey[best] >> 10) & 3u, (sFillKey[best] >> 12) & 1u,
                                (sFillKey[best] >> 16) & 15u, (sFillKey[best] & 0x100000u) ? "vu " : "gs ",
                                (sFillKey[best] & 0x200000u) ? "reads-buffer " : "", (sFillKey[best] & 0x400000u) ? "main" : "work",
                                sFillPx[best] / 30.0 / 1e6, tot / 30.0 / 1e6, sFillN[best] / 30, sFillBig[best] / 30);
                    }
                    sFillClasses = 0;
                }
                if (sPlainClasses != 0) { /* the plain draws (2D, HUD, text, sprites, shadows) by what they are: five largest by box area */
                    unsigned used[6] = {0}, r, c;
                    static const char *const sizes[4] = {"<2%", "2-8%", "8-25%", ">25%"};
                    static const char *const srcs[3] = {"untextured", "GS memory", "frame buffer"};
                    for (r = 0; r < 6; r++) {
                        int best = -1;
                        for (c = 0; c < sPlainClasses; c++) {
                            unsigned q, taken = 0;
                            for (q = 0; q < r; q++) { if (used[q] == c) { taken = 1; } }
                            if (!taken && (best < 0 || sPlainShare[c] > sPlainShare[best])) { best = (int)c; }
                        }
                        if (best < 0) { break; }
                        used[r] = (unsigned)best;
                        fprintf(stderr, "gpu-plain: class %u: key %05x, %s, boxes %s: %.1f draws/frame, %.2f pictures of box area/frame\n",
                                r + 1, sPlainKey[best], srcs[sPlainSrc[best]], sizes[sPlainBucket[best]],
                                (double)sPlainN[best] / 30.0, sPlainShare[best] / 30.0);
                    }
                    sPlainClasses = 0;
                }
                fprintf(stderr, "vk-state: avg/30f: vertex %llu, vu-uniform %llu, pipeline %llu, texture %llu, fu-uniform %llu, blend %llu, scissor %llu, draws %llu, date-sampler %llu, passes %llu, target-switches %llu; pipe-cache hit %llu miss %llu, backend hit %llu miss %llu checks %llu\n",
                        (unsigned long long)statSum[0] / 30, (unsigned long long)statSum[1] / 30,
                        (unsigned long long)statSum[2] / 30, (unsigned long long)statSum[3] / 30,
                        (unsigned long long)statSum[4] / 30, (unsigned long long)statSum[5] / 30,
                        (unsigned long long)statSum[6] / 30, (unsigned long long)statSum[7] / 30,
                        (unsigned long long)statSum[8] / 30, (unsigned long long)statSum[9] / 30,
                        (unsigned long long)statSum[10] / 30,
                        (unsigned long long)gPipeCacheHits / 30, (unsigned long long)gPipeCacheMisses / 30,
                        (unsigned long long)gPipeBackendHits / 30, (unsigned long long)gPipeBackendMisses / 30,
                        (unsigned long long)gPipeLinearChecks / 30);
            }
            if ((GS_VERBOSE_ENABLED || mobile_profile_on()) && sPresentThread != NULL) {
                unsigned n = sPresentFrames != 0 ? sPresentFrames : 1;
                fprintf(stderr, "present-thread: avg/30f: submit+present in the thread %.2f ms a frame, this thread waited for it %.2f ms a frame\n",
                        (double)sPresentSubmitNs / n / 1e6, (double)sPresentFlushNs / 30 / 1e6);
                sPresentSubmitNs = sPresentFlushNs = 0;
                sPresentFrames = 0;
            }
            if (GS_VERBOSE_ENABLED) {
                /* what the main passes ask of the memory, per frame: loads and stores of colour + aux + depth (9 bytes a pixel) */
                {   /* why the passes were opened and between which targets (fbp = the GS frame buffer address of each) */
                    int r, a, b, ba = -1, bb = -1;
                    unsigned long long bestN;
                    char list[320];
                    size_t len = 0;

                    list[0] = 0;
                    for (r = 0; r < 6; r++) {
                        bestN = 0;
                        for (a = 0; a < MAX_TARGETS; a++) {
                            for (b = 0; b < MAX_TARGETS; b++) {
                                if (sPassPair[a][b] > bestN) { bestN = sPassPair[a][b]; ba = a; bb = b; }
                            }
                        }
                        if (bestN == 0) { break; }
                        len += (size_t)snprintf(list + len, sizeof(list) - len, " %u->%u:%llu(%dx%d)", (unsigned)gsTargets[ba].fbp,
                                                (unsigned)gsTargets[bb].fbp, bestN / 30, areaW[bb], areaH[bb]);
                        sPassPair[ba][bb] = 0;
                        if (len >= sizeof(list) - 24) { break; }
                    }
                    fprintf(stderr, "gpu-pass-causes: avg/30f: first %llu, after a native operation %llu, shadow batch %llu, target change %llu; busiest fbp->fbp:%s\n",
                            sPassCause[0] / 30, sPassCause[1] / 30, sPassCause[2] / 30, sPassCause[3] / 30, list);
                    memset(sPassCause, 0, sizeof(sPassCause));
                    memset(sPassPair, 0, sizeof(sPassPair));
                }
                fprintf(stderr, "gpu-passes: avg/30f: clear %llu passes (%.1f MP), load %llu (%.1f MP), load in a render area %llu (%.1f MP); about %.0f MB stored and %.0f MB loaded a frame\n",
                        sPassN[0] / 30, (double)sPassPixels[0] / 30e6, sPassN[1] / 30, (double)sPassPixels[1] / 30e6,
                        sPassN[2] / 30, (double)sPassPixels[2] / 30e6,
                        (double)(sPassPixels[0] + sPassPixels[1] + sPassPixels[2]) * 9.0 / 30e6,
                        (double)(sPassPixels[1] + sPassPixels[2]) * 9.0 / 30e6);
            }
            if (depth_discard_on() || clear_area_on()) {
                fprintf(stderr, "gpu-options: avg/30f: %u passes without the depth store, %u clears in an area\n", sDiscardN / 30, sClearAreaN / 30);
            }
            sDiscardN = sClearAreaN = 0;
            memset(sPassN, 0, sizeof(sPassN));
            memset(sPassPixels, 0, sizeof(sPassPixels));
            gPipeCacheHits = gPipeCacheMisses = 0;
            gPipeBackendHits = gPipeBackendMisses = gPipeLinearChecks = 0;
            memset(statSum, 0, sizeof(statSum));
            statFrames = 0;
            memset(sNatSum, 0, sizeof(sNatSum));
            sDateSkipped = sDateSkippedArea = 0;
        }
    }
    /* BT3_SHOT=<n>: every n frames, read the shown buffer back and write port/build/shots/gpu_NNNNN.ppm */
    {
        static int every = -1;
        if (every < 0) {
            every = getenv("BT3_SHOT") != NULL ? atoi(getenv("BT3_SHOT")) : 0;
        }
        {   /* BT3_SHOT_VBLANK=<n>: one screenshot at the first frame shown at or after that vertical blank (the
                clock of the headless traces, so a console save state's tick can be matched) */
            extern unsigned gPortVBlanks;
            static int done;
            if (!done && getenv("BT3_SHOT_VBLANK") != NULL && gPortVBlanks >= (unsigned)atoi(getenv("BT3_SHOT_VBLANK"))) {
                done = 1;
                every = 1;
                fprintf(stderr, "bt3: screenshot at vertical blank %u = frame %u\n", gPortVBlanks, gGsFrame);
            } else if (getenv("BT3_SHOT_VBLANK") != NULL) {
                every = 0;
            }
        }
        /* BT3_SHOT_FROM / BT3_SHOT_TO limit the frames */
        if (every > 0 && gGsFrame % (unsigned)every == 0 && best >= 0 && gsTargets[best].cleared &&
            (getenv("BT3_SHOT_FROM") == NULL || (int)gGsFrame >= atoi(getenv("BT3_SHOT_FROM"))) &&
            (getenv("BT3_SHOT_TO") == NULL || (int)gGsFrame <= atoi(getenv("BT3_SHOT_TO")))) {
            SDL_GPUTransferBuffer *tb;
            SDL_GPUTextureRegion src;
            SDL_GPUTextureTransferInfo dst;
            SDL_GPUCommandBuffer *c2;
            SDL_GPUCopyPass *cp;
            SDL_GPUFence *fence;
            Uint32 w = 512 * SCALE, h = 448 * SCALE, x, y;
            uint64_t required = (uint64_t)w * h * 4u;
            int gpuReady = 0;
            uint8_t *px;
            char name[600];
            FILE *fp;
            SDL_zero(src);
            src.texture = getenv("BT3_SHOT_AUX") != NULL ? sTgAux[best] : sTgCol[best];
            if (required <= UINT32_MAX && src.texture != NULL && shot_xfer_ensure((Uint32)required)) {
                tb = sShotXfer;
                present_flush();
                c2 = SDL_AcquireGPUCommandBuffer(sDev);
                if (c2 != NULL) {
                    cp = SDL_BeginGPUCopyPass(c2);
                    if (cp != NULL) {
                        src.w = w;
                        src.h = h;
                        src.d = 1;
                        SDL_zero(dst);
                        dst.transfer_buffer = tb;
                        SDL_DownloadFromGPUTexture(cp, &src, &dst);
                        SDL_EndGPUCopyPass(cp);
                        fence = gpu_submit_fence_checked(c2, "screenshot-or-capture");
                        if (fence != NULL) {
                            gpuReady = gpu_wait_fences_checked(&fence, 1, "screenshot-capture");
                            SDL_ReleaseGPUFence(sDev, fence);
                        } else {
                            gpuReady = gpu_wait_idle_checked("screenshot-capture-idle-fallback");
                        }
                        {
                            px = gpuReady ? SDL_MapGPUTransferBuffer(sDev, tb, false) : NULL;
                            if (getenv("BT3_SHOT_DIR") != NULL) {
                                /* BT3_SHOT_DIR=<folder>: include the vertical blank for paired captures. */
                                extern unsigned gPortVBlanks;
                                snprintf(name, sizeof(name), "%s/gpu_%05u_v%06u.ppm", getenv("BT3_SHOT_DIR"), gGsFrame, gPortVBlanks);
                            } else {
                                snprintf(name, sizeof(name), "port/build/shots/gpu_%05u.ppm", gGsFrame);
                            }
                            fp = px != NULL ? fopen(name, "wb") : NULL;
                            if (fp != NULL) {
                                fprintf(fp, "P6\n%u %u\n255\n", w, h);
                                for (y = 0; y < h; y++) {
                                    for (x = 0; x < w; x++) {
                                        if (getenv("BT3_SHOT_AUX") != NULL) {
                                            uint8_t g = (uint8_t)(px[y * w + x] * 16), t[3] = {g, g, px[y * w + x]};
                                            fwrite(t, 1, 3, fp);
                                        } else {
                                            fwrite(&px[(y * w + x) * 4], 1, 3, fp);
                                        }
                                    }
                                }
                                fclose(fp);
                            }
                            if (px != NULL) SDL_UnmapGPUTransferBuffer(sDev, tb);
                        }
                    }
                }
            }
        }
    }
    frame_discard();
}

/* Target i's picture, reduced to the GS's 512 x 448 (the nearest pixel of each: the cross-fade it is for is a
   half-second blend). A copy from the card, waited for: a few times in a fight's intro. */
static int vk_target_read_locked(int i, uint8_t *rgba) {
    SDL_GPUTransferBuffer *tb;
    SDL_GPUTextureRegion src;
    SDL_GPUTextureTransferInfo dst;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUCopyPass *cp;
    SDL_GPUFence *fence;
    Uint32 w = 512 * SCALE, h = 448 * SCALE, x, y; /* (the picture's part of the target, as the screenshot's) */
    const uint8_t *px;
    uint64_t required = (uint64_t)w * h * 4u;

    if (sDev == NULL || sTgCol[i] == NULL || required > UINT32_MAX ||
        !readback_xfer_ensure((Uint32)required)) {
        return 0;
    }
    tb = sReadbackXfer;
    present_flush();
    cmd = SDL_AcquireGPUCommandBuffer(sDev);
    if (cmd == NULL) return 0;
    cp = SDL_BeginGPUCopyPass(cmd);
    if (cp == NULL) {
        gpu_submit_checked(cmd, "frame-or-auxiliary");
        return 0;
    }
    SDL_zero(src);
    src.texture = sTgCol[i];
    src.w = w;
    src.h = h;
    src.d = 1;
    SDL_zero(dst);
    dst.transfer_buffer = tb;
    SDL_DownloadFromGPUTexture(cp, &src, &dst);
    SDL_EndGPUCopyPass(cp);
    fence = gpu_submit_fence_checked(cmd, "readback-or-lag-probe"); { extern void Port_LagMark(int what); Port_LagMark('S'); }
    if (fence == NULL) {
        gpu_wait_idle_checked("gpu-idle");
        return 0;
    }
    if (!gpu_wait_fences_checked(&fence, 1, "target-readback")) {
        SDL_ReleaseGPUFence(sDev, fence);
        return 0;
    }
    SDL_ReleaseGPUFence(sDev, fence);
    px = SDL_MapGPUTransferBuffer(sDev, tb, false);
    if (px != NULL) {
        for (y = 0; y < 448; y++) {
            for (x = 0; x < 512; x++) {
                memcpy(rgba + (y * 512 + x) * 4, px + ((size_t)((y + 0.5f) * SCALE) * w + (size_t)((x + 0.5f) * SCALE)) * 4, 4);
            }
        }
        SDL_UnmapGPUTransferBuffer(sDev, tb);
    }
    return px != NULL;
}

/* Serialize the game-thread readback with renderer-thread memory trimming. */
static int vk_target_read(int i, uint8_t *rgba) {
    int result;
    pthread_mutex_lock(&sReadbackLock);
    result = vk_target_read_locked(i, rgba);
    pthread_mutex_unlock(&sReadbackLock);
    return result;
}

static void vk_target_copy(int src, int dst) {
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUBlitInfo bl;
    if (sDev == NULL || sTgCol[src] == NULL || sTgCol[dst] == NULL) {
        return;
    }
    present_flush();
    cmd = SDL_AcquireGPUCommandBuffer(sDev);
    if (cmd == NULL) {
        return;
    }
    SDL_zero(bl);
    bl.source.texture = sTgCol[src];
    bl.source.w = GS_W * SCALE;
    bl.source.h = GS_H * SCALE;
    bl.destination.texture = sTgCol[dst];
    bl.destination.w = GS_W * SCALE;
    bl.destination.h = GS_H * SCALE;
    bl.load_op = SDL_GPU_LOADOP_DONT_CARE;
    bl.filter = SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(cmd, &bl);
    gpu_submit_checked(cmd, "frame-or-auxiliary"); { extern void Port_LagMark(int what); Port_LagMark('S'); }
}

/* Failed initialization has not started the frame/present or lag-waiter threads. SDL_DestroyGPUDevice
   owns teardown of its child GPU objects, including partially-created shaders, buffers and targets. */
static void vk_destroy(void) {
    int i;

    /* Keep sDev alive until the diagnostic worker has consumed and released every queued fence. */
    lag_waiter_stop();

    if (sPresentThread != NULL) {
        present_flush();
        if (sDev != NULL) gpu_wait_idle_checked("gpu-idle");
        SDL_LockMutex(sPresentMu);
        sPresentQuit = 1;
        SDL_BroadcastCondition(sPresentCv);
        SDL_UnlockMutex(sPresentMu);
        SDL_WaitThread(sPresentThread, NULL);
        sPresentThread = NULL;
    }
    if (sPresentThread == NULL && sDev != NULL) {
        gpu_wait_idle_checked("gpu-idle");
    }
    if (sPresentCv != NULL) {
        SDL_DestroyCondition(sPresentCv);
        sPresentCv = NULL;
    }
    if (sPresentMu != NULL) {
        SDL_DestroyMutex(sPresentMu);
        sPresentMu = NULL;
    }
    sPresentCmd = NULL;
    sPresentBusy = sPresentQuit = 0;

    /* The UI renderer owns GPU objects too; shut it down only after queued work is idle. */
    Ui_Quit();

    for (i = 0; i < sPendingCount; i++) {
        if (sPending[i].owns) free(sPending[i].px);
        sPending[i].px = NULL;
        sPending[i].tex = NULL;
        sPending[i].owns = 0;
    }
    sPendingCount = 0;
    memset(sPending, 0, sizeof(sPending));

    free(sPassMergeTmp); sPassMergeTmp = NULL;
    free(sPassMergeReads); sPassMergeReads = NULL;
    free(sPassMergeDone); sPassMergeDone = NULL;
    sPassMergeCapacity = 0;

    if (sDev != NULL) {
        if (sWindowClaimed && sWindow != NULL) {
            SDL_ReleaseWindowFromGPUDevice(sDev, sWindow);
        }
        SDL_DestroyGPUDevice(sDev);
        sDev = NULL;
    }
    sWindowClaimed = 0;
    if (sWindow != NULL) {
        GsDraw_WindowDestroy();
        sWindow = NULL;
    }

    memset(sSamplers, 0, sizeof(sSamplers));
    memset(sTgCol, 0, sizeof(sTgCol));
    memset(sTgAux, 0, sizeof(sTgAux));
    memset(sTgDep, 0, sizeof(sTgDep));
    memset(sSpareCol, 0, sizeof(sSpareCol));
    memset(sSpareAux, 0, sizeof(sSpareAux));
    memset(sSpareDep, 0, sizeof(sSpareDep));
    memset(sFbTex, 0, sizeof(sFbTex));
    memset(sFbXfer, 0, sizeof(sFbXfer));
    memset(sVuUniformBuf, 0, sizeof(sVuUniformBuf));
    sVs = sFs = sFsNz = sFsWb = sFsAny = NULL;
    sVu0Vs = sVu4Vs = sVu6Vs = NULL;
    sVu0SsboVs = sVu4SsboVs = sVu6SsboVs = NULL;
    sFxVs = sDclutFs = NULL;
    sWhite = NULL;
    sOutlinePipe = sKeyPipe = sGradePipe = sAvgPipe = NULL;
    sGradeCopy = sBalance = sDateCopy = sAuxCopy = sFeedbackCopy = NULL;
    sGradeSampler = NULL;
    sVbuf = sVuVbuf = sVuIbuf = sVuIndexVbuf = NULL;
    sGeomXfer = sTexUploadXfer = sReadbackXfer = sShotXfer = NULL;
    sGeomXferSize = sTexUploadXferSize = sReadbackXferSize = sShotXferSize = 0;
    sVbufCapacity = sVuVbufCapacity = sVuIbufCapacity = 0;
    memset(sVuUniformCapacity, 0, sizeof(sVuUniformCapacity));
    sTargetSpareBytes = sPoolBytes = 0;
    sTargetRefillDemand = 0;
    sTargetPeak = -1;
    sSpareCount = sPoolCount = 0;
    sPoolNext = 0;
    memset(sPool, 0, sizeof(sPool));
    sPipeCount = sPipeKeysPendingCount = 0;
    memset(sPipes, 0, sizeof(sPipes));
    memset(sPipeHash, 0, sizeof(sPipeHash));
    sPresentAllowed = 0;
}

GsBackend sVulkanBackend = {
    "vulkan",
    vk_init,
    vk_destroy,
    vk_frame_end,
    scale_changed,
    white_tex,
    tex_create,
    tex_format_supported,
    tex_upload,
    tex_upload_borrowed,
    tex_destroy,
    tex_slots_left,
    tex_uploads_pending,
    target_ensure,
    target_drop,
    target_color,
    target_aux,
    target_depth,
    pipe_get,
    vk_target_read,
    vk_target_copy,
    feedback_tex,
};

/* The capture side of the GPU back ends: what a frame records (draws, vertices, textures, targets), the
 * GsBackend interface each back end implements, and the state both sides share. gs_draw.c owns the
 * recording; gs_gpu.c (SDL3 GPU / Vulkan) and gs_gl.c (OpenGL) own the GPU objects, the replay of the list
 * at the end of the frame, the present, the settings window and the screenshots. gs_core.c only ever sees
 * the GsGpu_* entry points and the gGpu* counters, exactly as before the split. */
#ifndef GS_DRAW_H
#define GS_DRAW_H
#include <stdint.h>

/* Internal resolution in quarter steps through 4x, then whole-number steps: 1=0.25x, 4=1x, 16=4x, 20=5x, 32=8x.
   BT3_SCALE keeps its legacy integer meaning; BT3_SCALE_Q accepts quarter-step units. */
extern int gsScale;
#define SCALE ((float)gsScale / 4.0f)
#define GS_W 1024
#define GS_H 1024

#define MAX_VERTS (1 << 20)
#define MAX_DRAWS (1 << 16)
#define MAX_TARGETS 24
#define MAX_VU_VERTS (1 << 19)
#define MAX_VU_IDX (1 << 20)
#define MAX_VU_UNIFORMS 8192
#define MAX_TEX 8192
#define TEX_BUCKETS 32768 /* a power of two, four times MAX_TEX */
#define MAX_CLUTS 64
/* Strength of glare and glow in percent of what the game's passes give (BT3_GLOW=<percent>; F6 / F7 change
   it by 10). Default 60: the user's choice on 2026-10-06 (100 looked too strong at the glare's peaks). */
#define GLOW_DEFAULT 60

/* A vertex of a draw list, interleaved the way every back end receives it. */
typedef struct Vtx {
    float x, y, z;
    uint8_t r, g, b, a;
    float s, t, q;
} Vtx;

/* A texture or a frame-buffer attachment inside a back end. What a draw samples from is stored as this:
   the Vulkan back end keeps its SDL_GPUTexture * in it, the OpenGL back end its GLuint. 0 = none (the
   callers fall back to the white texture). */
typedef uintptr_t GsTex;

/* std140 layout of the uniform block the vertex programs take (shaders/vu0.vert and friends). */
typedef struct Vu0Uniform {
    float boneA[16], boneB[16], pivotA[4], pivotB[4], screen[16], light[4], color0[4], color1[4], misc[4];
    float light2[4]; /* program 1: the y components of 10..13 (the second texture coordinate of its layer 1) */
    float target[4]; /* x: GS pixels per texel of the target (SCALE for a work buffer at the PS2's resolution, target_lowres; 0 = 1) */
    float environment[4]; /* rgb: ambient multiplier; w: environment enabled */
    float fogColor[4];    /* rgb: scene fog colour */
    float fogRange[4];    /* x/y: view-depth start/end; z: density; w: enabled */
    float sunColor[4];    /* rgb: directional sunlight colour; w: enabled */
    float sunDirection[4]; /* xyz: normalized direction from surface toward light */
} Vu0Uniform;

/* The shared side of a render target: everything that is GS state (which frame-buffer address it is,
   whether it holds a picture, when it was last used). The colour / aux / depth attachments are the back
   end's, in arrays parallel to gsTargets[]. */
typedef struct GsTarget {
    uint32_t fbp;
    int cleared;
    unsigned draws; /* this frame */
    uint32_t gen;   /* upload generation of its first page when it was last drawn to */
    int stale;      /* a pass that should have filled it was dropped: its contents are not what the game expects */
    unsigned last;  /* frame it was last asked for */
    int lowres;     /* drawn at the PS2's own resolution, one texel per GS pixel in the corner of its texture (the glow's
                       work buffers: gs_draw.c target_lowres) */
} GsTarget;

/* One recorded primitive. Everything inside is GS state or a handle a back end made (`tex`, `pipeline`); a
   back end replays the list by rebuilding its passes around the current target and calling the pipeline. */
extern float gsZMax; /* gs_draw.c */

/* An energy light of the frame (gs_draw.c light_add, a script mod's bt3.look energy_light): where on the screen (GS
   pixels), how far it reaches, its depth (the game's / 65536) and colour, how strong. The grade pass (native effect
   6, shaders/grade.frag) lights what is round it. A frame's lights are a set of their own, so a back end drawing an
   earlier frame reads that frame's. */
#define GS_LIGHTS 16
#define GS_LIGHT_SETS 8
typedef struct GsLight { float x, y, rad, z, r, g, b, w; } GsLight;
extern GsLight gsGradeLights[GS_LIGHT_SETS][GS_LIGHTS];
extern int gsGradeLightCount[GS_LIGHT_SETS];

typedef struct GsDraw {
    int vu;      /* 1, 2, 3: vertex programs' vertices (gsVuVerts, uniform block at `uniform`); 0: gsVerts */
    int uniform;
    int native; /* 0: primitives; otherwise a native full-screen effect (PORT_FX_*) at this point of the frame;
                   3: a table pass (dclut.frag) with `tex` = its table and `src` = which byte indexes it */
    int src;
    uint32_t first, count;
    int target;
    GsTex tex;
    int tex_is_target;
    int sampler;
    int pipeline; /* the back end's pipeline index (GsBackend.pipeGet) */
    int32_t mode[4];
    float misc[4];
    float rect[4];  /* a frame buffer as texture: the part of it the GS would address (u0, v0, u1, v1 in its uv);
                       a texture pack's replacement drawn as 2D art: the piece's own rectangle of the sheet */
    float orig[4];  /* a texture pack's replacement: xy = the original texture's size in texels, z = its largest alpha */
    float blendc;
    int scissor[4]; /* x, y, width, height, at SCALE */
    int wall;       /* triangles of the wall at the edge of the map (gs_draw.c, Port_WallMesh): in-between pictures draw it anew */
    int strip;      /* a vertex program's draw kept as a triangle strip: `first`/`count` are a range of gsVuVerts, not of gsVuIdx */
    uint32_t object_id; /* VU4 stage object (one MSCALF); zero for other draws */
    uint32_t cell_token; /* owning MAIN octree cell from VIF MARK; zero when ambiguous or unregistered */
    uint8_t occlusion_proxy; /* query-only cube: colour and depth writes are masked */
    uint8_t view_id; /* GS context (0/1) that emitted this VU4 draw; used to isolate camera views */
    uint8_t object_unsafe; /* this VU4 object used the interpreter for at least one batch */
} GsDraw;

/* The formats a texture pack's replacement can be in (matches gs_texpack.h's TexPackImage.format). */
#define GS_TEXFMT_RGBA8 0
#define GS_TEXFMT_BC1 1
#define GS_TEXFMT_BC2 2
#define GS_TEXFMT_BC3 3

/* The frame being recorded. A back end's frameEnd reads these, uploads the vertices, replays the list and
   clears the counters for the next frame. */
extern GsDraw *gsDraws;        /* grows on demand up to MAX_DRAWS */
extern uint32_t gsDrawCount;
extern Vtx *gsVerts;            /* grows on demand up to MAX_VERTS */
extern uint32_t gsVertCount;
extern float *gsVuVerts;        /* 12 floats per vertex; grows on demand up to MAX_VU_VERTS */
extern uint32_t gsVuVertCount;
/* The triangles of the vertex programs' draws: three indices into gsVuVerts each. A draw's `first` and `count`
   are a range of these. (A strip's vertices are stored once; as a list of whole triangles they were stored three
   times, 11 MB a frame in a two-player fight, built here and copied to the graphics card.) */
extern uint32_t *gsVuIdx;       /* grows on demand up to MAX_VU_IDX */
extern uint32_t gsVuIdxCount;
extern Vu0Uniform *gsVuUni;     /* grows on demand up to MAX_VU_UNIFORMS */
extern uint32_t gsVuUniCount;
extern GsTarget gsTargets[MAX_TARGETS];
extern int gsTargetCount;
extern int gsTexCount;          /* textures in the shared decode cache */
extern GsTex gsWhite;           /* the back end's 1x1 white texture */
extern int gsPendingScale;      /* the user asked for a new SCALE: applied between two frames */
extern unsigned gsFxOff;        /* effects the user can switch off (BT3_FX_OFF, or F1..F5 while running) */
extern int gsGlowPercent, gsGlarePercent, gsSharpBlur;
extern int gsAnchor;            /* widescreen: which part of the screen the 2D pieces being drawn belong to */
extern int gsDepthByteIsFog;    /* the top byte of the depth page as the game last left it */
extern unsigned gsNative;       /* native effect markers seen this frame */
extern unsigned gsSkipped;      /* primitives of PS2-only passes dropped this frame */
extern int gGsMainFbp;          /* the frame buffer the game shows (gs_sony.c), -1 before the first swap */
/* created / spent since the front end last cleared them (gs_core.c's slow-frame report) */
extern unsigned gGpuNewTex, gGpuNewTexPixels, gGpuNewPipes;
extern unsigned gGpuTexReplaced; /* textures taken from a texture pack so far */
extern uint64_t gGpuTexNs, gGpuPipeNs, gGpuEndNs;

/* The colour write mask FRAME.FBMSK turns into, in the bit values every back end's masks use (R=1, G=2,
   B=4, A=8: the SDL_GPU_COLORCOMPONENT_* values, and the same bits behind GL's glColorMask). */
#define GS_CC_R 1u
#define GS_CC_G 2u
#define GS_CC_B 4u
#define GS_CC_A 8u

/* The interface a back end implements (gs_gpu.c today, gs_gl.c in time). All GPU state stays the back
   end's: the shared layer only hands it handles and asks for the few numbers it must know (whether it can
   still take a texture this frame, a target's attachments). */
typedef struct GsBackend {
    const char *name;                     /* "vulkan", "opengl" */
    int (*init)(void);                    /* window + device + fixed pipelines + white texture; 0 = failed */
    void (*destroy)(void);                /* release resources after a failed/aborted init, on the owning thread */
    void (*frameEnd)(void);               /* events, uploads, replay the list, present, UI, screenshots */
    void (*scaleChanged)(void);           /* gsScale just changed: wait idle, drop and rebuild what is sized */
    GsTex (*whiteTex)(void);              /* the 1x1 white texture made in init */
    GsTex (*texCreate)(uint32_t w, uint32_t h, int format, int levels); /* 0 = at capacity / unsupported */
    int (*texFormatSupported)(int format); /* replacement texture format; false keeps the original GS texture */
    int (*texUpload)(GsTex tex, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes); /* takes ownership of px; 0 = dropped */
    int (*texUploadBorrowed)(GsTex tex, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes); /* does not take ownership; data valid through frameEnd */
    void (*texDestroy)(GsTex tex);
    int (*texSlotsLeft)(void);            /* how many more textures it can take this frame */
    int (*texUploadsPending)(void);        /* uploads retained for a later frame if staging could not be mapped */
    int (*targetEnsure)(int i);           /* create the attachments of shared target i; 0 = allocation failed */
    void (*targetDrop)(int i);            /* release them */
    GsTex (*targetColor)(int i);
    GsTex (*targetAux)(int i);
    GsTex (*targetDepth)(int i);
    int (*pipeGet)(uint32_t key);         /* the back end's pipeline for a key, creating it if new */
    int (*targetRead)(int i, uint8_t *rgba); /* target i's picture as 512 x 448 RGBA, top row first; 0 = not read */
    void (*targetCopy)(int src, int dst);    /* the colour of target src into target dst, as it is now */
} GsBackend;

extern GsBackend sVulkanBackend; /* gs_gpu.c */
extern GsBackend sGlBackend;     /* gs_gl.c */

/* gs_draw.c: deterministic per-frame selection for the octree occlusion measurement proxies. */
int GsGpu_OcclusionProbeShouldSample(uint32_t cell_token);
void GsGpu_OcclusionResultStore(uint32_t cell_token, uint32_t issue_frame, uint32_t completed_frame, uint32_t view_id, int visible);
int GsGpu_OcclusionResultFind(uint32_t cell_token, uint32_t view_id, uint32_t current_frame, uint32_t max_age, uint32_t *issue_frame, uint32_t *completed_frame, int *visible);
void GsGpu_OcclusionResultsClear(void);
void GsGpu_OcclusionSceneBegin(uint32_t first_frame);

/* gs_draw.c: the shared target table's entry for a frame-buffer address (create: one is made if absent,
   with the back end's attachments through GsBackend.targetEnsure). */
int GsDraw_TargetGet(uint32_t fbp, int create);
int GsDraw_DateRegion(uint32_t k, int *x, int *y, int *w, int *h); /* what the snapshot at draw k has to cover (0: nothing) */

void GsDraw_WindowDestroy(void); /* gs_draw.c: release the shared window after backend rollback */
void GsGpu_Quit(void); /* gs_draw.c: stop the active backend on its owning thread */
void GsGpu_TitlePoll(void); /* gs_draw.c */

#endif

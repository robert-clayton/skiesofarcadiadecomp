/*
 * The runtime inside another program: the C API of a host build (SOA_HOST,
 * tools/recompile.py --split --host). The program that loads
 * libsoa_runtime.so owns the window, the input and the sound -- a game
 * engine's editor, say -- and the runtime owns the game, on threads of its
 * own. A host build is a split build with this file's backend, host.c, in
 * place of SDL's window and sound; everything else, the self test among it,
 * is the split build's.
 *
 * Nothing here calls back into the host. The host pulls what the run makes
 * (the newest frame, the sound, the motor) and pushes what the player does
 * (the pads, pause, mute), each from whichever of its threads suits it, so
 * the guest's thread never runs host code and the host never runs guest code.
 *
 * Every function is safe before soa_host_start and from any thread.
 */
#ifndef SOA_HOST_H
#define SOA_HOST_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_MSC_VER)
#define SOA_HOST_API
#else
#define SOA_HOST_API __attribute__((visibility("default")))
#endif

/* Bumped when anything below changes meaning; the host checks soa_host_abi()
 * against the number it was built with before calling anything else. ABI 24
 * added functions only (the clock and native events, at the end); no layout
 * moved. Strict mode (the last section) was added within ABI 24, functions
 * and a struct only, nothing before it changed: a host that wants it looks its
 * functions up by name (soa_host_set_strict) and does without when they are
 * not there. */
#define SOA_HOST_ABI 24u

/* One controller in the game's own terms, as si.c reads it.
 *
 * buttons: A 0x0100, B 0x0200, X 0x0400, Y 0x0800, START 0x1000, Z 0x0010,
 *          R 0x0020, L 0x0040, D-pad up 0x0008, down 0x0004, left 0x0001,
 *          right 0x0002. L and R are the triggers' digital clicks.
 * stick, cstick: x then y, 0 to 255 with 128 the centre; y 255 is up.
 * trig: L then R, 0 to 255. */
typedef struct {
    uint16_t buttons;
    uint8_t stick[2];
    uint8_t cstick[2];
    uint8_t trig[2];
} SoaHostPad;

typedef struct {
    uint32_t abi;     /* SOA_HOST_ABI */
    const char* game; /* the game library, libsoa_game.so, from the same build */
    const char* disc; /* the extracted directory or the disc image; NULL: soa.ini's, else "extracted" */
    const char* root; /* the port root: soa.ini, the memory card, logs; NULL: settings.c's own rule */
} SoaHostStart;

enum { SOA_HOST_IDLE, SOA_HOST_RUNNING, SOA_HOST_ENDED };

SOA_HOST_API unsigned soa_host_abi(void);

/* Optional native-memory bridge, with the host core's signature. The full
 * runtime routes SOA_POKE word stores through write_word; read_word is unused.
 * NULL clears the hook. Install before soa_host_start; one run per process. */
SOA_HOST_API void soa_core_set_memory(
    uint32_t (*read_word)(const uint8_t*, uint32_t),
    void (*write_word)(uint8_t*, uint32_t, uint32_t, const char*, uint32_t));

/* Loads and checks the game library on the calling thread, then starts the
 * run on a thread of its own and returns 0; or returns nonzero with why in
 * `why`, the run not started. One run per process: the runtime's state is
 * static, so a second start is refused. `root`, when given, also places the
 * memory card (<root>/build/cards/slotA.raw) unless SOA_CARD names one.
 *
 * Most of the ways a run ends leave the process, as they do in the launcher:
 * a fatal error in the guest exits. The ones that return are reported by
 * soa_host_state. */
SOA_HOST_API int soa_host_start(const SoaHostStart* start, char* why, size_t cap);

/* SOA_HOST_IDLE, _RUNNING, or _ENDED with the run's return code in *rc. */
SOA_HOST_API int soa_host_state(int* rc);

/* The number of frames the renderer has copied out so far; a new number is a
 * new frame. *rgba is the newest: RGBA, *w by *h pixels, rows *stride bytes
 * apart. Its alpha is the frame buffer's, not opacity, so treat it as opaque.
 * The renderer copies the next frame into the same memory on the guest's
 * thread, so read it promptly; a read that overlaps a copy tears, as the
 * launcher's window does. */
SOA_HOST_API long soa_host_frame(const uint8_t** rgba, int* w, int* h, int* stride);

/* What controller port 1 or 2 holds now; NULL unplugs it. Port 1 is the
 * game's, merged with SOA_PAD's script as the launcher's keyboard is; port 2
 * is for mods (P10a). Read at each of the game's polls. */
SOA_HOST_API void soa_host_set_pad(unsigned port, const SoaHostPad* pad);

/* Up to `frames` stereo frames of the game's sound, interleaved left/right
 * signed 16-bit in host byte order, taken from the queue; returns how many.
 * *rate is the sample rate (the game's, 32000 or 48000), or 0 before the game
 * has made any sound. The queue holds what the launcher's device would, about
 * 0.77 s at 32 kHz, and drops blocks when it is full. */
SOA_HOST_API unsigned soa_host_audio(int16_t* lr, unsigned frames, unsigned* rate);

/* The rumble the game asks of port 1 now: 0 off, up to 65535. */
SOA_HOST_API unsigned soa_host_motor(void);

/* ---- the game's models (ABI 2; the lists in each record since 3, GX's state and the lights since 4,
 * ---- the draw mode and the order since 5) ----------------------------------------------------------
 * The chunk models Sega's Ninja library draws (runtime/ninja.h), so a host
 * can rebuild the scene with its own renderer: per frame, each time the
 * game handed a model to a drawer -- culled or not -- with its matrices and
 * the textures its chunks selected. The host reads the model data and the
 * images themselves with soa_host_read: the layouts are Ninja's, described
 * in soa-ue5's docs/ninja-models.md. Off until soa_host_watch_models(1); it
 * costs a copy of two matrices per model drawn.
 *
 * A model is usually handed over twice a frame, at the same place: once
 * for its opaque strips and once for the ones that use alpha (`mode`). The
 * second kind the game does not draw then but records and draws later, in
 * its own order, so the records come in the order the drawers ran and
 * `order` says when each one's strips were really drawn. */
#define SOA_HOST_NOT_SENT 0xFFFFFFFFu

typedef struct {
    uint32_t model;         /* the NJS_CNK_MODEL's guest address: vlist, plist, centre, radius */
    uint32_t drawer;        /* which of Ninja's four drawers took it (0-3) */
    uint32_t vlist, plist;  /* its vertex and polygon chunk lists when it was drawn: what identifies
                               the model, since one struct can be refilled for piece after piece */
    uint32_t first_texture; /* its textures: [first_texture, first_texture + textures) of the frame's */
    uint32_t textures;
    float modelview[12];    /* 3x4, rows: the model's space to the game's view space */
    float camera[12];       /* 3x4, rows: the view matrix, world to view space (Ninja's stack level 1) */
    uint32_t mode;          /* which of its strips the drawer was set to draw: 1 all, 2 the opaque ones, 3 the
                               ones that use alpha (a strip chunk's flag 0x08), 4 those twice (culled the
                               other way round, then the usual way), 5 and 6 the first and the second of
                               those passes alone; anything else, none */
    uint32_t strip_and;     /* Ninja's constant attribute: each strip chunk's flags are and-ed with strip_and */
    uint32_t strip_or;      /* and or-ed with strip_or before the mode is applied, so 0x08 in strip_or makes
                               every strip one that uses alpha (a model being faded). 0xFF and 0 when off */
    uint32_t drawn;         /* 0: the drawer's clip test dropped it */
    uint32_t strips;        /* how many strips it sent the GPU this frame: 0 for a model that was culled, had
                               none of the mode's kind, or was recorded into a list the game never called */
    uint32_t order;         /* its place among the frame's records in the order their strips reached the GPU,
                               from 0: the order translucent ones were laid over each other.
                               SOA_HOST_NOT_SENT when strips is 0 */
    /* How GX was set to shade it, as its last strip left the registers.
     * Set only when strips is not 0. */
    uint32_t channels;      /* GXSetNumChans: colour channels in use (0: no colour reaches the combiner) */
    uint32_t chan_colour;   /* GXSetChanCtrl for COLOR0 (XF 0x100E): bit 0 material from the vertex colour
                               (else the register), bit 1 lighting on, bits 2-5 and 11-14 the lights
                               (0-3, 4-7), bit 6 ambient from the vertex colour, bits 7-8 the diffuse
                               function (0 none, 1 signed, 2 clamped), bits 9-10 attenuation (1 specular,
                               3 spot and distance, else none) */
    uint32_t chan_alpha;    /* the same for ALPHA0 (XF 0x1010) */
    uint32_t ambient;       /* GXSetChanAmbColor, RGBA */
    uint32_t material;      /* GXSetChanMatColor, RGBA */
    uint32_t tev_stages;    /* GXSetNumTevStages */
    uint32_t tev_colour;    /* stage 0's colour combiner (BP 0xC0): d in bits 0-3, c 4-7, b 8-11, a 12-15
                               (GX_CC_*: 8 the texture, 10 the rasterised colour, 15 zero), bias 16-17,
                               subtract 18, clamp 19, scale 20-21 (x1, x2, x4, x1/2), destination 22-23 */
    uint32_t tev_alpha;     /* stage 0's alpha combiner (BP 0xC1) */
    uint32_t fog[5];        /* GXSetFog, as BP 0xEE to 0xF2 hold it: A; B's mantissa; B's shift; C in the low
                               20 bits, with bit 20 an orthographic projection and bits 21-23 the type (0
                               off, 2 linear, 4 exponential, 5 its square, 6 and 7 those backwards); and the
                               colour, RGB. A and C are 20-bit floats: sign, 8 bits of exponent, 11 of
                               mantissa. Under a perspective projection a pixel's fog is the type's curve
                               of A / (B - its screen depth) - C */
    uint32_t first_light;   /* the lights chan_colour names: [first_light, first_light + lights) of the */
    uint32_t lights;        /* frame's, in the order of their GX indices */
    uint32_t depth;         /* GX's depth mode as its last strip left it (BP 0x40): bit 0 the test is on, bits
                               1-3 its function (3 less or equal), bit 4 the strip writes its depth. A
                               see-through strip that does hides what is drawn later behind it. Set only
                               when strips is not 0 (ABI 9) */
    uint32_t tints;         /* for a model drawn with more than one combiner stage (ABI 10): what the whole */
    uint32_t tint_vertices; /* combiner makes of each vertex with the model's own texture white, RGBA:
                               [tints, tints + tint_vertices) of the frame's (soa_host_model_tints), a vertex
                               for a vertex in the order its strips reached the GPU, both passes of a mode
                               that has two. The model's texture times that is the strip's colour, whatever
                               the stages were: other textures looked up at the vertex, a second light, a
                               doubling. 0 for a model drawn with one stage */
    uint32_t tint_offsets;  /* how many of those vertices have a colour with the model's texture black too:
                               there the texture is more than a multiplier and the tint alone is short */
    uint32_t solid_strips;  /* how many of its strips were solid, and how many belonged to the see-through */
    uint32_t alpha_strips;  /* phase and were handed over there (soa_host_alpha_draws, ABI 11). A strip's flag
                               says which it should be; GX's state when it is drawn says which it is. ABI 13:
                               a solid strip drawn after a see-through layer that is part clear and wrote
                               depth, under the same projection, counts with the second kind and is handed
                               over in order: it may lie behind that layer, which then hides it */
    uint32_t vertices;      /* its vertex list as it was when the drawer took it, for a list the game refills */
    uint32_t vertices_bytes; /* for one model after another (a shape it works out afresh): [vertices,
                               vertices + vertices_bytes) of the frame's kept bytes (soa_host_model_bytes),
                               the bytes guest memory held at vlist then. 0 for every other model, whose
                               list stays as it is and is read at vlist */
    float near_clip, far_clip; /* ABI 12. How far along the view the near and far planes of the projection
                               its strips were drawn under are; 0 for one that can't be worked out. A frame
                               has several projections (a sky's reaches far past the scene's), and GX's fog
                               goes by the depth the strip's own gives */
} SoaHostModel;

/* One GX light as a model's draws had it (GXInitLight*), in the game's view
 * space. A directional light is a position far away: the direction to it
 * is `position`, normalised. */
typedef struct {
    uint32_t index;         /* which of GX's eight */
    uint32_t colour;        /* RGBA */
    float a[3];             /* angle attenuation (spot): a0 + a1 cos + a2 cos^2 */
    float k[3];             /* distance attenuation: 1 / (k0 + k1 d + k2 d^2) */
    float position[3];
    float direction[3];
} SoaHostLight;

typedef struct {
    uint32_t id;            /* the texture id the model's chunks name */
    uint32_t image;         /* the image's guest address; a palettized one (C4, C8) starts with its
                               palette, 16 or 256 two-byte entries, and its texels follow */
    uint32_t format;        /* the GX format: 14 CMPR, 5 RGB5A3, 6 RGBA8, 4 RGB565, 8 C4, 9 C8 ... */
    uint32_t palette;       /* a palette's colour format: 0 IA8, 1 RGB565, 2 RGB5A3 */
    uint16_t width, height;
    char name[24];          /* the texture list's name for it */
    uint8_t levels;         /* ABI 12. How many levels of detail the model's draws sample: 1 for the image
                               alone; more when GX's filter for a texture seen small is a mipmapped one.
                               The smaller levels follow the image in memory, each half the last a side
                               (never under one texel) and laid out as an image of its own size is */
    int8_t lod_bias;        /* added to the level GX works out, in 32nds of a level */
    uint8_t min_lod, max_lod; /* the levels it keeps between, in 16ths */
} SoaHostTexture;

SOA_HOST_API void soa_host_watch_models(int on);

/* The newest whole frame's models: up to max_models of them, max_textures of
 * their textures and max_lights of their lights into the arrays given, how
 * many in *n_models, *n_textures and *n_lights, and the GX projection they
 * were drawn with in projection[7] (GXSetProjection's six parameters, then
 * 0; or 1 when the frame drew under no perspective projection). Returns that
 * frame's number, or -1 before the first. */
SOA_HOST_API long soa_host_models(SoaHostModel* models, unsigned max_models, unsigned* n_models, SoaHostTexture* textures,
                                  unsigned max_textures, unsigned* n_textures, SoaHostLight* lights, unsigned max_lights,
                                  unsigned* n_lights, float projection[7]);

/* The vertex lists the newest whole frame's models name in `vertices` (ABI
 * 7): up to max bytes into out, how many in *n. Returns that frame's number
 * as soa_host_models does, or -1; when the two differ a frame was published
 * between the calls, and both want asking again. */
SOA_HOST_API long soa_host_model_bytes(uint8_t* out, unsigned max, unsigned* n);

/* The tints the newest whole frame's models name: up to max of them into
 * out, how many in *n; the frame's number as soa_host_models gives it. */
SOA_HOST_API long soa_host_model_tints(uint32_t* out, unsigned max, unsigned* n);

/* ---- what the game draws over the whole screen (ABI 6) ----------------------------------------
 * After the models the game draws on the frame itself, with quads that
 * cover the screen: a glow added to every pixel, a fade, and the last step
 * of its shadows, which multiplies the picture down where a mask says so. A
 * host that draws the scene itself needs them to end with the game's
 * picture. Each is one blend of a source colour over what is there:
 *
 *     new = source x src_factor + old x dst_factor     (old - source when subtract)
 *
 * with GX's factors: 0 zero, 1 one, 4 the source's alpha, 5 one less it, and
 * for dst_factor also 2 the source's colour and 3 one less it. The source is
 * the quad's own colour through its combiner, given at the screen's four
 * corners and shaded evenly between them. A quad with a texture has one
 * colour all over where the texture is black (the corners) and another where
 * it is white. The shadow mask is such a texture: an 8-bit copy of the frame
 * buffer, in guest memory at `image`, which the combiner compares with a
 * number instead of mixing by it.
 *
 * Only quads drawn after the frame's first model are reported, in the order
 * they were drawn, and only ones whose blend doesn't read the frame buffer
 * and whose combiner is one stage: `skipped` counts the rest. */
typedef struct {
    uint32_t src_factor, dst_factor, subtract;
    uint32_t colour[4];     /* the source at the top left, top right, bottom left and bottom right, RGBA: with
                               the texture black, or with none */
    uint32_t white;         /* with a texture: the source where it is white */
    uint32_t step;          /* with a texture: 0 when the source runs evenly from black's to white's; else the
                               texel value, 1 to 255, under which it is black's and from which it is white's */
    uint32_t image;         /* the texture's guest address; 0 for a quad without one */
    uint32_t format;        /* its GX format: 1 I8, ... */
    uint16_t width, height;
    float rect[4];          /* ABI 12. Where the quad's corners are: left, top, right, bottom, 0 to 1 across
                               and down the screen. It covers the screen and may reach past it, and its
                               corners' colours are out where they are */
    uint32_t split;         /* ABI 12. How GX cut it into two triangles, each shaded between its own three
                               corners: 1 from the bottom left to the top right, 2 from the top left to the
                               bottom right; 0 when it can't be told (shade it evenly between the four) */
} SoaHostScreenPass;

/* The screen passes of the newest whole frame: up to max of them into the
 * array, how many in *n, and in *skipped how many screen-filling quads were
 * left out. Returns that frame's number, the one soa_host_models gives for
 * the same frame, or -1 before the first. Watched with the models. */
SOA_HOST_API long soa_host_screen_passes(SoaHostScreenPass* passes, unsigned max, unsigned* n, unsigned* skipped);

/* ---- the see-through phase (ABI 11) -----------------------------------------------------------
 * The draws that aren't solid, in the order they reached the GPU: strips
 * that use alpha, glows, a sky that fades at its rim, and the few 3D draws
 * no model makes (a sea of cloud). The game blends them in that order and
 * they test and write depth as they go, so one drawn early hides what is
 * drawn later behind it, and what was drawn before it shows through. A
 * host that draws them some other way gets a different picture, so they
 * are handed over ready to draw: triangles, the ones the game's culling
 * left, in the game's view space (x right, y up, looking down -z), each
 * vertex with its lit colour. A pixel is what the draw's combiner makes of
 * that colour, shaded across the triangle, and the draw's texture:
 * `stages` of them from first_stage on, each GX's
 *
 *     result = (d + ((1 - c) x a + c x b, taken away when `subtract`) + bias) x scale
 *
 * for the colour and again for the alpha, into one of four registers
 * (0 the result so far, which the last stage leaves the pixel in). It is
 * dropped unless it passes the alpha test, fogged as `fog` says, blended
 * as a screen pass is (src_factor, dst_factor, subtract), and tested
 * against and written to the depth buffer as `depth` says.
 *
 * A combiner that reads more than the draw's own texture and one vertex
 * colour (a second texture looked up somewhere of its own, GX's second
 * colour, a stage that compares) can't be handed over that way. Then
 * `stages` is 0 and each vertex has what the whole combiner made of it with
 * the texture white instead:
 *
 *     colour = texel x vertex colour        alpha = texel's alpha x vertex alpha
 *                                           (the vertex alpha alone when texture_alpha is 0) */
typedef struct {
    uint32_t colour;        /* the colour's sum: d in bits 0-3, c 4-7, b 8-11, a 12-15 (GX_CC_*: 0 the result so
                               far, 2 4 6 registers 1 to 3, and 1 3 5 7 their alphas; 8 the texel, 9 its alpha;
                               10 the vertex colour, 11 its alpha; 12 one, 13 a half, 14 the stage's constant,
                               15 zero); bias 16-17 (1 add a half, 2 take it away), subtract 18, clamp to 0..1
                               19 (else to -4..4), scale 20-21 (x1, x2, x4, x1/2), the register written 22-23 */
    uint32_t alpha;         /* the alpha's, laid out the same (GX_CA_*: 0 the result so far, 1 2 3 the
                               registers, 4 the texel's alpha, 5 the vertex's, 6 the constant's, 7 zero) */
    uint32_t konst;         /* the stage's constant, RGBA */
    uint32_t flags;         /* bit 0 the stage samples a texture, bit 1 it takes the vertex colour, bit 2
                               (ABI 12) the vertex's second colour: a stage that does none sees what the
                               last one that did saw. ABI 12: bit 3 the texture is the draw's second
                               (texture1), bits 4-5 which of the vertex's places it samples at (0 u v,
                               1 u1 v1, 2 u2 v2); bits 8-15 which of the texel's channels the stage sees
                               as its red, green, blue and alpha, two bits each (0 red ... 3 alpha: GX's
                               swap table; 0 1 2 3 is the texel as it is), bits 16-23 the same for the
                               vertex colour it takes */
} SoaHostAlphaStage;

typedef struct {
    float x, y, z;          /* in the game's view space */
    float u, v;             /* over the texture: 0 to 1 */
    uint32_t colour;        /* RGBA */
    uint32_t colour1;       /* ABI 12. GX's second lit colour of the vertex, for a stage that takes it */
    float u1, v1, u2, v2;   /* ABI 12. Two more places on a texture, for a combiner whose stages sample at
                               more than one: a stage says which of the three it reads */
} SoaHostAlphaVertex;

/* How GX makes a coordinate a texture is sampled at (GXSetTexCoordGen). */
typedef struct {
    uint32_t info;          /* XF's word for it: bit 2, three numbers go in (else two and a one); bits 4-6 the
                               kind (0 a matrix's); bits 7-11 what it starts from: 0 the vertex's place, 1 its
                               normal, 5 the first coordinate the game sent for it, 6 the second, 7 the third */
    float rows[2][4];       /* the matrix: each coordinate is a row times (x, y, z or 1, 1) */
    uint32_t second;        /* bit 0: GX's second transform follows; bit 8: with what the first made, and a 1
                               after it, brought to length one before it */
    float second_rows[2][4]; /* the second's matrix: a row times (what the first made, 1, 1) */
    float scale[2];         /* and then times this, which puts it in the texture's own 0 to 1 */
} SoaHostTexGen;

typedef struct {
    uint32_t first_vertex;  /* its triangles: [first_vertex, first_vertex + vertices) of the frame's, three each */
    uint32_t vertices;
    uint32_t model;         /* which of the frame's models it is a strip of, or 0xFFFFFFFF for none */
    uint32_t src_factor, dst_factor, subtract;
    uint32_t texture;       /* 0 for none; else as a 2D draw's, for soa_host_flat_texture */
    uint32_t texture_gen;
    uint16_t width, height;
    uint8_t wrap_s, wrap_t; /* past its edge: 0 clamp, 1 repeat, 2 mirror */
    uint8_t linear;
    uint8_t texture_alpha;  /* 1: the texture's alpha multiplies the vertex's */
    uint8_t depth;          /* bit 0 the depth test is on, bits 1-3 its function (GX_COMPARE: 3 less or equal),
                               bit 4 a pixel that is drawn writes its depth */
    uint8_t alpha_comp0, alpha_comp1; /* the alpha test: alpha comp0 ref0, joined by alpha_logic (0 and, 1 or, */
    uint8_t alpha_logic;              /* 2 xor, 3 xnor) to alpha comp1 ref1; GX_COMPARE: 0 never, 1 less, 2 equal, */
    uint8_t alpha_ref0, alpha_ref1;   /* 3 less or equal, 4 greater, 5 not equal, 6 greater or equal, 7 always */
    uint8_t levels;         /* as SoaHostTexture's four (ABI 12): the texture's levels of detail this draw */
    int8_t lod_bias;        /* samples, which soa_host_flat_texture hands over together */
    uint8_t min_lod, max_lod;
    uint8_t passes_before;  /* ABI 13. How many of the frame's screen passes were drawn before it: the shadows'
                               darkening comes after the solid scene and before the see-through phase, and a
                               host that draws these in order darkens between the same two draws */
    uint8_t pad;
    uint32_t fog[5];        /* as SoaHostModel's */
    uint32_t offsets;       /* stages 0: how many of its vertices have a colour with the texture black too */
    uint32_t first_stage;   /* its combiner: [first_stage, first_stage + stages) of the frame's stages */
    uint32_t stages;        /* (soa_host_alpha_stages); 0 when it can't be given, see above */
    int16_t registers[4][4]; /* what the four registers hold going in, RGBA, 255 to one */
    float near_clip, far_clip; /* how far along the view its projection's near and far planes are: GX draws
                               nothing of it nearer or farther. A frame's draws don't all share a projection
                               (0 for a plane that can't be worked out) */
    uint16_t strip;         /* ABI 14. Which of its model's strips it is: the nth strip of the visit to reach
                               the GPU, from 0, solid ones counted too. With the visit's draw mode that
                               names a strip of the model's polygon list, so a host that has the model
                               can draw the strip from it */
    uint16_t strip_vertices; /* how many vertices that strip has */
    uint8_t cull;           /* GX's cull mode for it: 0 none, 1 front faces, 2 back faces, 3 all */
    uint8_t plain;          /* 1: a host that has the model can make its vertices: a strip, each place on a
                               texture made as `gen` says from one of the first three coordinates the game
                               sent for the vertex, its place or its normal, its stages reading the first
                               lit colour only. (The game's second and third coordinates are the bytes of
                               the vertex's colour in its file: blue and green, red and alpha, as 256ths.
                               A table of colours is looked up with them.) */
    uint8_t not_plain;      /* ABI 16. What goes into a vertex beyond the strip's own, a bit each. These make
                               it not plain: 1 not a model's, 2 not a strip, 4 a combiner that can't be handed
                               over, 16 its stages read the second lit colour, 32 a place generated from a lit
                               colour, 64 a place projected, or from a coordinate past the third. These
                               don't: 8 more than one place, 128 a place not the strip's own coordinate as
                               it is (from another, the vertex's place or normal, or through a matrix or a
                               second transform that changes it) */
    uint8_t places;         /* ABI 16. How many places its stages sample at (u v, u1 v1, u2 v2 of a vertex, in
                               that order), each made as gen[] says */
    uint32_t chan_colour;   /* GX's lighting when it was drawn, as SoaHostModel's four (which are as the
                               model's last strip left them): the lights are the model's */
    uint32_t chan_alpha;
    uint32_t ambient;
    uint32_t material;
    uint32_t texture1;      /* ABI 12. A second texture its stages sample (a table of colours looked up by
                               the light, say), as `texture` and the fields after it; 0 for none */
    uint32_t texture1_gen;
    uint16_t width1, height1;
    uint8_t wrap1_s, wrap1_t, linear1, levels1;
    int8_t lod_bias1;
    uint8_t pad1[3];
    uint32_t texels;        /* ABI 15. Where the texels `texture` was decoded from are in guest memory (the
                               first level's; a palettized image's palette is the bytes just before, as
                               the game keeps them), so a host that has the image from elsewhere, the
                               disc say, can know it. 0 when the image is not memory's: a copy of the
                               frame buffer, or one a mod put in its place */
    uint32_t texels1;       /* the same for `texture1` */
    uint8_t format;         /* GX's format for them: 14 CMPR, 8 C4, 5 RGB5A3 ... */
    uint8_t palette;        /* a palette's colour format: 0 IA8, 1 RGB565, 2 RGB5A3 */
    uint8_t format1, palette1;
    SoaHostTexGen gen[3];   /* ABI 16 */
} SoaHostAlphaDraw;

/* The see-through draws of the newest whole frame and their vertices, as
 * soa_host_flat_draws gives the 2D layer's; `skipped` counts the draws left
 * out (a blend that reads the frame buffer's alpha, a logic operation, a
 * texture too large to hand over). */
SOA_HOST_API long soa_host_alpha_draws(SoaHostAlphaDraw* draws, unsigned max_draws, unsigned* n_draws, SoaHostAlphaVertex* vertices,
                                       unsigned max_vertices, unsigned* n_vertices, unsigned* skipped);
SOA_HOST_API long soa_host_alpha_stages(SoaHostAlphaStage* stages, unsigned max, unsigned* n);

/* ---- the game's 2D layer (ABI 8) -----------------------------------------------------------------
 * Text, the HUD, a minimap, a dialogue box: flat draws on the screen, made
 * after the scene. A host that draws the scene itself lays them over its
 * picture in the order given. Each is triangles with one texture or none,
 * blended like a screen pass (above) with the source
 *
 *     colour0 x (1 - texel) + the vertex's colour x texel      per channel
 *
 * which is what the game's one-stage combiners come to: a texture times the
 * vertex colour (colour0 zero), or text, a register times the glyph plus
 * another. Without a texture the source is the vertex's colour.
 *
 * Reported from a frame's first such draw after its first model, until the
 * frame ends; a screen-filling quad among them (a fade over everything) is
 * one of them and not a screen pass. A frame with no model at all (a menu,
 * the title) is published too, with zero models, and then every draw on
 * the screen is one of these, from the frame's first. Left out and counted in `skipped`:
 * more than one combiner stage, a blend that reads the frame buffer's
 * alpha, a logic operation, and a textured draw whose colour0 differs from
 * vertex to vertex. The alpha test and the depth test are not applied: the
 * depth test is the host's to honour (depth_test, depth_write, depth). */
typedef struct {
    float x, y;             /* on the game's screen: 0 to 1 across and down its 640 by 480 */
    float u, v;             /* over the texture: 0 to 1 */
    uint32_t colour;        /* RGBA */
} SoaHostFlatVertex;

typedef struct {
    uint32_t first_vertex;  /* its triangles: [first_vertex, first_vertex + vertices) of the frame's, three each */
    uint32_t vertices;
    uint32_t src_factor, dst_factor, subtract;
    uint32_t colour0;       /* RGBA */
    uint32_t texture;       /* 0 for none; else which of the game's textures, for soa_host_flat_texture */
    uint32_t texture_gen;   /* moves whenever that texture's image changes */
    uint16_t width, height; /* the image's */
    uint8_t wrap_s, wrap_t; /* past its edge: 0 clamp, 1 repeat, 2 mirror */
    uint8_t linear;         /* filtered between texels */
    uint8_t passes_before;  /* how many of the frame's screen passes were drawn before it */
    uint8_t depth_test;     /* 1: drawn only where nothing nearer has written its depth (GX's less, or less
                               or equal): the 2D layer is laid out in depth, and a piece drawn early can
                               stay on top of one drawn later */
    uint8_t depth_write;    /* 1: it writes its depth, where its alpha is over 0 */
    uint8_t under;          /* ABI 12. 1: drawn before the frame's first model, so it lies under the scene
                               and shows only where the scene leaves the screen bare: a backdrop */
    uint8_t pad;
    float depth;            /* GX's screen depth of its first vertex, 0 (near) to 1 */
    float scissor[4];       /* left, top, right, bottom, as x and y above: nothing is drawn outside */
    uint32_t fog_colour;    /* ABI 17. GX's fog on it, as it is on anything drawn: after its texture, each
                               pixel's colour goes fog_amount of the way to this one (RGB; its alpha stays).
                               A minimap in a foggy place is hazed by it */
    float fog_amount;       /* 0 (none) to 1, at the depth of its first vertex */
} SoaHostFlatDraw;

/* The 2D draws of the newest whole frame and their vertices, as
 * soa_host_models gives its arrays; the frame's number, or -1. */
SOA_HOST_API long soa_host_flat_draws(SoaHostFlatDraw* draws, unsigned max_draws, unsigned* n_draws, SoaHostFlatVertex* vertices,
                                      unsigned max_vertices, unsigned* n_vertices, unsigned* skipped);

/* A draw's texture, decoded: width x height RGBA bytes, rows from the top,
 * into out. `texture` and `gen` are the draw's: the runtime keeps the last
 * few images each texture has held, since the game may have put another
 * there by the time a published frame's draws are looked at. Returns 0 when
 * that image is no longer kept, or max_bytes is too few. After the image
 * come its smaller levels of detail (ABI 12), when the draw that named it
 * samples them: *levels in all, each half the last a side and never under
 * one texel, so a third as many bytes again at most. */
SOA_HOST_API int soa_host_flat_texture(uint32_t texture, uint32_t gen, uint8_t* out, unsigned max_bytes, unsigned* width, unsigned* height,
                                       unsigned* levels);

/* bytes of the game's memory at a guest address (0x80000000 up), as the
 * game sees them -- big-endian -- into out; 0 for a range outside MEM1, or
 * before the game has drawn a model. The game may be writing there as it
 * is read: models and images stay put while they are in use. */
SOA_HOST_API int soa_host_read(uint32_t address, void* out, unsigned bytes);

/* ---- the game's memory as a frame ends, and writes into it (ABI 18) ----------------
 * soa_host_read copies memory as it stands while the game runs on, so what it
 * returns may be part one frame and part the next. A host that holds the
 * game's state to a frame names the ranges it wants, and the runtime copies
 * them as each frame ends, with the frame's models: soa_host_memory then
 * gives them as of the frame soa_host_models last returned.
 *
 * soa_host_watch_memory replaces the list (64 ranges and 128 KB in all at
 * most; a range outside MEM1, or past the limit, is kept in its place in the
 * list with nothing copied). soa_host_memory copies range `index` of the
 * list into out and returns the frame it is of, or -1 if no frame has been
 * copied with this list yet, or the range was not kept; *n is how many bytes.
 *
 * soa_host_write queues bytes for a guest address (1,024 at a time, 32 writes
 * a frame at most; 0 if it is not queued). They are written at the end of the
 * frame the game is in, after that frame's ranges are copied, so the next
 * frame begins with them.
 *
 * soa_host_hold(1) has the game wait at each frame's end that has something
 * to show, after it is published and before the queued writes are written,
 * until soa_host_go names that frame or a later one, or half a second has
 * passed: a host that works something out from one frame's memory and writes
 * it back before the next frame begins. The wait is no time of the game's:
 * its clock leaves the span out, at whatever speed the run is. soa_host_hold(0)
 * lets it run on. */
typedef struct SoaHostRange {
    uint32_t address; /* guest, 0x80000000 up */
    uint32_t bytes;
} SoaHostRange;
SOA_HOST_API void soa_host_watch_memory(const SoaHostRange* ranges, unsigned n);
SOA_HOST_API long soa_host_memory(unsigned index, void* out, unsigned max, unsigned* n);
SOA_HOST_API int soa_host_write(uint32_t address, const void* data, unsigned bytes);
SOA_HOST_API void soa_host_hold(int on);
SOA_HOST_API void soa_host_go(long frame);

/* ---- A function of the game's, answered by the host (ABI 19) ----
 *
 * soa_host_replace names a function of the game's by its address and a
 * function of the host's to be called whenever the game calls it: on the
 * game's thread, before the game's own runs, with the game's memory and the
 * arguments it was called with. What the host's returns says what happens
 * next:
 *
 *   SOA_HOST_GAMES     the game's own runs, as if the host had not been asked
 *   SOA_HOST_ANSWERED  the host has done the function's work in the game's
 *                      memory; the game's own is not run, and gpr[0] is what
 *                      it returns
 *   SOA_HOST_BOTH      the game's own runs, and the host is called once more
 *                      when it has (after is 1, gpr[0] its result): to hold
 *                      its own answer to the game's, or to see what the
 *                      function wrote
 *
 * Any function of the game's can be named (ABI 23; docs/SWAP.md): every
 * translated function begins with a guard that is one byte read until a
 * replacement is set for it. soa_host_replace returns 1 when the function is
 * set and 0 for an address that starts no function of this program, or one
 * the runtime answers natively itself (config/hle.txt: the SDK's cache and
 * context calls, OSReport, the MSL string calls, VIGetRetraceCount). Before
 * soa_host_start it returns 1 and keeps the request (64 at most) until the
 * game library is loaded, when one that names no such function is refused
 * with a line in the log. A null function hands the address back to the game.
 * A replacement may be set or cleared from any thread at any time; a call the
 * guest is already inside finishes as it began, so a host that needs a frame
 * boundary does it while held (soa_host_hold).
 *
 * From inside its answer the host may call a function of the game's by its
 * address (the call's `game`, ABI 20), run the game's own translation of the
 * function it is answering on the live registers (`original`, ABI 23), or
 * call any function's translation even where it has a replacement
 * (`game_original`, ABI 23). Through `r` and `f` it reads and writes the
 * game's registers themselves, and answers with SOA_HOST_ANSWERED_LIVE when
 * it has left the function's results there (r3, r4, f1...) itself. Calls the
 * function makes, its recursion among them, meet the replacements as the
 * game's would.
 * The host's function must not block, and what it reads and writes of mem is
 * the game's own memory, big-endian, with no lock: nothing else touches it
 * while the game's thread is in the call.
 *
 * Replaced in soa-ue5 so far (the plugin's, not a list the runtime keeps):
 * 0x80096DA4, the field camera's task; and three of the
 * party's leader's walk: 0x801165C4 the frame's start, 0x8011660C the pad's
 * step (it answers the speed in f1), 0x8011753C the floor and the walls;
 * 0x80117BE4, the scan of what the leader's body touches or what is before it
 * at the A button (r3 which, r4 the leader's record, r5 the body; it answers
 * 0 or 1 in r3); and five of the party's ship's flight over the world map,
 * r3 the ship's record: 0x800CFDF0 the pad's step, 0x80115EAC the place
 * against the land and the bodies (r4 where the place is, r5 where the frame
 * began; it answers 0 or 1 in r3), 0x80117290 out of the bodies, 0x80114950
 * whether the ship may be where it is (0 or 1 in r3), 0x800D07F8 the floor
 * under it. */
#define SOA_HOST_GAMES 0
#define SOA_HOST_ANSWERED 1
#define SOA_HOST_BOTH 2
#define SOA_HOST_ANSWERED_LIVE 3 /* ABI 23: answered, the results left in the live registers (r, f) by the host */
typedef struct {
    double ps0, ps1; /* a floating-point register: a double, or a pair of singles */
} SoaHostPair;
typedef struct SoaHostCall {
    uint32_t address;   /* the function */
    uint32_t after;     /* 0 before the game's own; 1 after it, when the host asked for both */
    uint8_t* mem;       /* the game's memory: the byte at guest address a is mem[a & 0x01FFFFFF] */
    uint32_t mem_bytes; /* how much of it is the console's RAM: 24 MB, guest 0x80000000 up */
    uint32_t sp;        /* r1: the game's stack is below it */
    uint32_t gpr[8];    /* r3 to r10 as the function was called; after, gpr[0] is what it returned */
    long frame;         /* the frame being built */
    /* ABI 20. A function of the game's, called by the host from inside its
     * answer, on the game's thread: its arguments in r3 on (eight at most),
     * what it returns in *r3. Every register is put back after, so the
     * game sees nothing of the call but what the function did to memory
     * (soa_host_game_exact, at the end of this header, leaves them as the
     * function left them: f1, the volatile registers, the pairs' halves).
     * 0 when it is refused (not the start of a function of this program).
     * For what only the game's own code can do: a block of its heap. */
    int (*game)(struct SoaHostCall* call, uint32_t address, const uint32_t* args, unsigned n, uint32_t* r3);
    void* runtime;      /* the runtime's own */
    /* ABI 21. f1 to f8 as the function was called; fpr[0] is what a function
     * that answers in a float register returns: the host's to set when it
     * answers such a one, and the game's own after it has run. */
    double fpr[8];
    /* ABI 23. The game's registers themselves, r0 to r31 and f0 to f31, live:
     * what the host writes here the game sees (gpr and fpr above are copies).
     * r1, r2, r13 to r31 and f14 to f31 are the caller's, as the game's own
     * calling convention has them, and are left as they were. */
    uint32_t* r;
    SoaHostPair* f;
    /* ABI 23. The game's own translation of this function, now, on the live
     * registers, the host's replacement bypassed for this one call: what it
     * returns is then in r3 and f1, and copied to gpr[0] and fpr[0]. For a
     * host that wants the original's work before or around its own, and then
     * answers (SOA_HOST_ANSWERED_LIVE keeps what the original left). */
    void (*original)(struct SoaHostCall* call);
    /* ABI 23. As `game`, but the translation of the function at address even
     * where a replacement is set for it. */
    int (*game_original)(struct SoaHostCall* call, uint32_t address, const uint32_t* args, unsigned n, uint32_t* r3);
} SoaHostCall;
typedef int (*SoaHostAnswer)(void* user, SoaHostCall* call);
SOA_HOST_API int soa_host_replace(uint32_t address, SoaHostAnswer fn, void* user);

/* ---- How much of the game still runs translated (ABI 23; docs/SWAP.md) ----
 *
 * soa_host_functions is how many functions the program has, and in *native
 * (if given) how many of them the runtime answers natively itself. With
 * counting on (soa_host_count_calls(1), which also zeroes every count) every
 * call of every translated function is counted on the guest's thread, at the
 * cost of a call into the runtime each, until soa_host_count_calls(0), which
 * keeps the counts for reading. soa_host_call_counts copies one record a
 * function with any count, in address order, while they fit in `out`, and
 * returns how many there are. `calls` is the game's calls of it, `answered`
 * the ones a replacement answered, `translated` the runs of its translation
 * (for the game, or for a replacement through `original`); a function whose
 * `translated` stays 0 over a recorded play is one the game no longer needs
 * translated. Counts read while the guest runs may be a call behind. */
typedef struct {
    uint32_t address;
    uint32_t replaced; /* 1: a replacement is set for it now */
    uint64_t calls, answered, translated;
} SoaHostCallCount;
SOA_HOST_API unsigned soa_host_functions(unsigned* native);
SOA_HOST_API void soa_host_count_calls(int on);
SOA_HOST_API unsigned soa_host_call_counts(SoaHostCallCount* out, unsigned max);

/* The sound driver's voices, a tick at a time (ABI 22), for a host that mixes
 * them itself (soa-ue5's docs/audio-mix-cpp.md). The game's sound driver
 * hands the mixer a list of voice blocks every five milliseconds of sound: 160
 * frames at 32 kHz. With the watch on, each tick is kept as the runtime's own
 * mixer meets it:
 *
 *   every block on the list, in the list's order, as the driver left it and
 *   before the mixer has made a change in it or moved a word: its guest
 *   address (the same block's at every tick), its 192 bytes as memory has
 *   them (big-endian), for a stream (its word 8 not 0) the sixteen bytes of
 *   the console's sound memory from the frame its cursor is in, and how many
 *   of the tick's changes are its own;
 *   the changes, four bytes each as memory has them (a word's number, its
 *   value), the blocks' one after another;
 *   `back`: what the tick's command list added to left and right that is not
 *   this tick's voices (what came back from the game's effects), left's 160
 *   and then right's;
 *   `mixed`: what the runtime's mixer wrote for the tick, left, right, left,
 *   right, so a host can hold its own mix beside it.
 *
 * The runtime's mixer runs on whatever the host does: the game reads a
 * stream's cursor back from its block. soa_host_voices copies whole ticks,
 * oldest first, into `out` while they fit: a SoaHostVoiceTick, then its
 * `blocks` SoaHostVoiceBlock, then its `changes` times four bytes; it returns
 * the bytes written, and in `dropped` (if given) how many ticks were let go
 * unread since the last call, the queue holding 96 (about half a second). A
 * tick is whole in itself: one let go costs five milliseconds and nothing
 * after it. soa_host_watch_voices(0) stops the keeping and empties the queue. */
typedef struct {
    uint32_t id;         /* the block's guest address */
    uint8_t words[192];  /* as the driver left it */
    uint8_t under[16];   /* a stream's bytes under its cursor */
    uint16_t changes;    /* how many of the tick's changes are this block's */
    uint16_t stream;     /* 1: `under` is set */
} SoaHostVoiceBlock;     /* 216 bytes */
typedef struct {
    uint32_t tick, frame;      /* the tick's number since the start; the frames the game had ended by then */
    uint16_t blocks, changes;  /* how many of each follow */
    int32_t back[2][160];
    int16_t mixed[320];
} SoaHostVoiceTick;
SOA_HOST_API void soa_host_watch_voices(int on);
SOA_HOST_API unsigned soa_host_voices(uint8_t* out, unsigned max_bytes, unsigned* dropped);

/* Pause holds the guest at the end of a frame, and its clock with it (M19);
 * mute silences what soa_host_audio returns. */
SOA_HOST_API void soa_host_pause(int on);
SOA_HOST_API void soa_host_mute(int on);

/* Get to a frame fast (ABI 12): from the end of the frame the game is in
 * until it presents `frame`, its clock runs `speed` times the wall clock's
 * (0 for ten) and nothing is drawn, as SOA_SKIP_TO does from the start of a
 * run; then it is as it was. For a host that looks at one moment after
 * another of one run: the frames between, and what a pad script presses at
 * each, are the same ones. A frame already past is not a request. */
SOA_HOST_API void soa_host_skip_to(unsigned frame, unsigned speed);

/* ---- The guest's clock and work at a guest time (ABI 24; docs/CLOCK.md) ----
 *
 * Guest time is the console's timebase: SOA_HOST_TICKS_PER_SECOND ticks a
 * second, 675,000 a field at 60 Hz. soa_host_set_clock, before
 * soa_host_start, chooses its source: SOA_HOST_CLOCK_REAL (the default:
 * host time times SOA_SPEED, as SOA_CLOCK unset) or SOA_HOST_CLOCK_FIXED (as
 * SOA_CLOCK=fixed: moved by the guest's own work alone, so the same pad
 * input, card image and seed give the same frames and calls on every run and
 * every machine). It returns 0, changing nothing, once the run has started.
 * soa_host_guest_ticks is guest ticks now, from any thread (0 before the
 * guest first reads the clock).
 *
 * soa_host_schedule asks for `fn` to run on the guest's thread at guest tick
 * `at`, and with `period` not 0 every `period` ticks after (counted from the
 * tick it was due, so a 5 ms tick, 202,500 ticks, does not drift). It runs at
 * the first point at or after `at` where the runtime delivers interrupts --
 * the scheduler's idle loop, or a loop with interrupts enabled -- as an
 * interrupt handler: the game's registers are all put back after it,
 * interrupts are off while it runs, and if what it did woke a game thread the
 * scheduler runs next. `due` is the tick it was due at, `now` the tick it runs
 * at. Through `call` it has the game's memory, and `game` and
 * `game_original` call the game's functions (a sound driver's callback, say);
 * address is 0 and after is 0, and `original` does nothing. Like a
 * replacement it must not block. It returns the event's id, or 0 when 32 are
 * pending already or fn is NULL; soa_host_cancel(id) cancels it (1 when it
 * was pending).
 *
 * soa_host_raise marks interrupt `number` pending, a number of the OS's
 * interrupt table (5 AI, 6 ARAM, 7 DSP, 9-16 EXI, 18-19 PE, 20 SI, 21 DI, 24
 * VI): at the next delivery point the game's handler for it is called as
 * the device's interrupt would call it, once however many times it was
 * raised. 0 for a number past 31.
 *
 * With the fixed clock, an event that falls while the game is idle runs on
 * its tick exactly (the idle loop goes straight to the earliest deadline);
 * one that falls while it is busy runs at the next delivery point, and the
 * run's report gives the worst lateness. Events scheduled from the game's
 * thread (from a replacement, or from another event) repeat exactly run to
 * run; one scheduled from another thread lands where the game happens to be. */
#define SOA_HOST_TICKS_PER_SECOND 40500000u
#define SOA_HOST_CLOCK_REAL 0u
#define SOA_HOST_CLOCK_FIXED 1u
typedef void (*SoaHostEvent)(void* user, SoaHostCall* call, uint64_t due, uint64_t now);
SOA_HOST_API int soa_host_set_clock(unsigned mode);
SOA_HOST_API uint64_t soa_host_guest_ticks(void);
SOA_HOST_API int soa_host_schedule(uint64_t at, uint64_t period, SoaHostEvent fn, void* user);
SOA_HOST_API int soa_host_cancel(int id);
SOA_HOST_API int soa_host_raise(unsigned number);

/* Within ABI 24, a function to resolve by name (a runtime before it has
 * none). Under the fixed clock a guest read of the clock or the hardware
 * costs no time (docs/CLOCK.md), so a native answer moves nothing -- unless
 * the translation it stands for waits on a device: an SDK probe that polls a
 * status bit or the timebase until the hardware is done. Such an answer says
 * how long the wait was: soa_host_charge, from the guest's thread (inside an
 * answer or an event), moves guest time on `ticks`, and what came due is
 * delivered at the next delivery point. It returns 1 when the clock moved,
 * and 0 under the real clock (where the host's own time is the guest's), from
 * another thread, or for 0 ticks. */
SOA_HOST_API int soa_host_charge(uint64_t ticks);

/* Within ABI 24, a function to resolve by name (a runtime before it has none). soa_host_schedule_quiet is
 * soa_host_schedule for a deadline that is no news: under the fixed clock's quiet rule (docs/CLOCK.md) an event added
 * marks something due, so the next delivery point with interrupts enabled delivers -- and a back edge that delivers
 * forgets the loop states the wait finder keeps. The runtime's own retrace and decrementer mark nothing until they are
 * due. A host that keeps those itself (stage B's native field and alarm list) schedules their events with this one, so
 * every delivery point and every wait found is as it is with the runtime's. Due, the event runs as any other. */
SOA_HOST_API int soa_host_schedule_quiet(uint64_t at, uint64_t period, SoaHostEvent fn, void* user);

/* Within ABI 24, by name: soa_host_mark_due marks something due for the quiet rule, as a write to a device's register
 * or a raised line does (and nothing else): the next delivery point with interrupts enabled delivers what is due, and
 * a back edge there forgets the wait finder's loop states. For an event that does a handler's work natively where
 * the translation's handler wrote a device register (stage B's native field: the retrace's status cleared) or raised
 * a line it now runs itself (the sound tick's DSP mail). 1, or 0 when refused (strict mode, a host thread). */
SOA_HOST_API int soa_host_mark_due(void);

/* Within ABI 24, by name. A quiet event (soa_host_schedule_quiet) added inside a delivery -- by an event, or by an
 * answer a handler called -- is not run in that delivery but from the next, as the runtime's own decrementer, armed
 * again by its handler, fires at the next delivery and not in the one that ran it (its step is once a delivery,
 * before the events). soa_host_delivery is the delivery's number (counting from 1; 0 before the first), for a host
 * that keeps its own queue to the same rule. */
SOA_HOST_API uint64_t soa_host_delivery(void);

/* ---- Strict mode: a run that repeats under a host (within ABI 24; docs/CLOCK.md) ----
 *
 * The fixed clock makes the guest repeat; what a host does from its own
 * threads at its own times does not, since it lands wherever the guest
 * happens to be. soa_host_set_strict(SOA_HOST_STRICT_ON), before
 * soa_host_start, ties every act of the host to a guest frame boundary:
 *
 *   - the clock is fixed (soa_host_set_clock(SOA_HOST_CLOCK_FIXED));
 *   - the guest waits at the end of every frame, from the first, shown or
 *     not, until soa_host_go names that frame or a later one: no timeout.
 *     soa_host_held says which frame it waits at (-1 while it runs).
 *     soa_host_hold(0) ends the waiting, and with it the guarantee;
 *   - the pad: what the guest reads in frame F+1 is what was given while it
 *     was held at F's end -- soa_host_set_pad then means "from the next
 *     frame" -- or what soa_host_set_pad_at named for F+1 or before. It is
 *     latched at F's end, after the wait, and the guest reads the latch.
 *     Port 1 is there, neutral, from the start. A pad given while the guest
 *     ran is latched at the next frame end and counted late;
 *   - soa_host_write, soa_host_schedule, soa_host_cancel and soa_host_raise
 *     from a host thread are taken only while the guest is held (they return
 *     0 otherwise, counted as refused); from the guest's own thread -- inside
 *     a replacement or an event -- always. A write is made at the end of the
 *     frame held, after the pads are latched, as before.
 *
 * So a run is a function of what the host did at each held frame, the card,
 * the disc and the build, not of when it did it. SOA_HOST_STRICT_COUNT_CALLS
 * also counts every call from the start (as SOA_COUNT_CALLS=1), for
 * soa_host_call_counts at a held frame. soa_host_set_strict returns 1, or 0
 * once the run has started (or for an unknown flag). soa_host_strict_stats
 * says how many frame ends were held, pads latched, pads late and acts
 * refused: a host that never sees a late pad or a refusal ran repeatably.
 *
 * soa_host_set_pad_at works without strict mode too: the pad is put in the
 * port at the end of the frame before `frame`, for the game's next read. */
#define SOA_HOST_STRICT_ON 1u
#define SOA_HOST_STRICT_COUNT_CALLS 2u
typedef struct {
    uint64_t held;    /* frame ends the guest waited at */
    uint64_t pads;    /* pads latched */
    uint64_t late;    /* pads given while the guest ran or for a frame already begun, and writes queued too late
                         for the frame held: each took effect a frame end later than asked */
    uint64_t refused; /* writes, schedules, cancels and raises from a host thread while the guest ran */
} SoaHostStrictStats;
SOA_HOST_API int soa_host_set_strict(unsigned flags);
SOA_HOST_API long soa_host_held(void);
SOA_HOST_API int soa_host_set_pad_at(long frame, unsigned port, const SoaHostPad* pad);
SOA_HOST_API void soa_host_strict_stats(SoaHostStrictStats* out);

/* ---- Save states (within ABI 24; docs/SNAPSHOT.md) ----
 *
 * Functions only, to resolve by name: a runtime before them has none.
 *
 * A snapshot is the run's whole state -- the game's memory and registers, ARAM,
 * every device, the clock and its quiet rule, the card, the pads latched -- at
 * the start of a frame: the top of the game's main loop, where the last frame
 * has ended and the next has not begun. A run resumed from it in a fresh
 * process goes on as the run it was taken from did: the same frames, calls,
 * sound and card, under the fixed clock, given the same host acts from there.
 * The file is for this build and this disc only, and holds the game's memory:
 * keep it out of any repository.
 *
 * soa_host_snapshot(path) asks for one at the next frame's start, taken on the
 * game's thread: while held (strict mode, or soa_host_hold), at the frame
 * held, the snapshot is of the frame after it, held + 1, which a resumed run
 * presents first. It returns 1 when asked (0 before the start, or in strict
 * mode from a host thread while the game runs). soa_host_snapshot_status
 * gives 1 once written (with the frame in *frame), -1 if it failed (why in
 * `why`), 0 before.
 *
 * soa_host_resume(path, why, cap), before soa_host_start, names the snapshot
 * the run begins from: 0, or nonzero with why (no such file, damaged, another
 * build's). The host then sets the same replacements as the run it was taken
 * from (soa_host_replace) and the same strict mode and clock before it starts:
 * soa_host_start refuses a different set of replacements, and the run a
 * different clock. Events the host had scheduled come back by themselves when
 * their function and data lie in a module (the host's program or a library);
 * one whose user data is on the heap is given back with
 * soa_host_resume_event(id, fn, user), the id soa_host_schedule returned, or
 * soa_host_start refuses. soa_host_resumed_frame is the snapshot's frame, or -1.
 * The pads, writes and named pads a strict host had given for frames after the
 * snapshot come back with it; frame counts, call counts (when counting) and
 * the strict counts go on from the snapshot's.
 *
 * A host's own state at the same point: soa_host_set_snapshot_hook(fn, user)
 * is called on the game's thread as each snapshot is taken, and from it the
 * host puts sections of its own (soa_host_snapshot_put, a name of up to ten
 * characters); a resumed run's host reads them back before it starts
 * (soa_host_snapshot_get: the bytes, at most max into out, and the section's
 * size, or -1 when the snapshot has none of that name). */
SOA_HOST_API int soa_host_snapshot(const char* path);
SOA_HOST_API int soa_host_snapshot_status(long* frame, char* why, size_t cap);
SOA_HOST_API int soa_host_resume(const char* path, char* why, size_t cap);
SOA_HOST_API long soa_host_resumed_frame(void);
SOA_HOST_API int soa_host_resume_event(int id, SoaHostEvent fn, void* user);
SOA_HOST_API void soa_host_set_snapshot_hook(void (*fn)(void* user), void* user);
SOA_HOST_API int soa_host_snapshot_put(const char* name, const void* data, size_t bytes);
SOA_HOST_API long soa_host_snapshot_get(const char* name, void* out, size_t max);

/* ---- Exact calls into the game (within ABI 24; docs/SWAP.md) ----
 *
 * Functions only, to resolve by name: a runtime before them has none, and
 * nothing above changes. `game` puts every register back after the call, so
 * an answer sees only r3 (and the function's work in memory). An answer that
 * stands for code which goes on using what its callee left in the registers
 * -- f1 from a function that returns a float, r5-r12 for a following sprintf
 * that stores them, f0-f13, CR, CTR, XER, the second halves of f14-f31 that a
 * paired-single callee's psq_st/psq_l saves leave as singles -- calls it
 * exactly instead:
 *
 * soa_host_game_exact(call, address, lr, flags) calls the function at address
 * as the translation's own `bl` does, on the game's live registers (call->r,
 * call->f) and with nothing put back. The arguments are whatever the host has
 * put in r3 to r10 and f1 to f8 (both halves: f[k].ps0 and f[k].ps1), and r1
 * is the stack the callee's frame goes under. LR is `lr` at the call -- the
 * return address the game's call site leaves there, which a callee that keeps
 * LR saves at r1 + 4 -- or as it is when lr is 0. After it every register is
 * as the callee left it, as the translation has it after its `bl`: r3, r4 and
 * f1 its results, r0, r5-r12, f0, f2-f13, CR, CTR, XER, FPSCR and the GQRs
 * whatever it left there, r1, r2, r13-r31 and the first halves of f14-f31 as
 * its epilogue put them back, and the second halves of f14-f31 as its
 * epilogue left them (a psq_l of a psq_st's single: the half rounded to a
 * single; one it never saved, as it left it). SOA_HOST_EXACT_ORIGINAL calls
 * the function's translation even where a replacement is set for it, as
 * `game_original`. Returns 1, or 0 when refused: not on the game's thread in
 * an answer or event, an address that starts no function of this program, an
 * unknown flag, or r2 and r13 not the game's small-data bases (80350000,
 * 8034E720). The callee may sleep the thread, as with `game`.
 *
 * What it leaves is the game's state from then on: the answer reads the
 * results from call->r and call->f and puts back what its own code would
 * have, as the translation's epilogue does. The runtime does one thing for
 * it: when an answer has made an exact call, LR is put back as the answer
 * found it once the answer returns, as every function's epilogue leaves it.
 * An answer that returns SOA_HOST_ANSWERED still has r3 and f1 set from gpr[0]
 * and fpr[0]; SOA_HOST_ANSWERED_LIVE keeps what the callee left.
 *
 * soa_host_special(call, get, set) reads the game's CR, XER, LR, CTR and FPSCR
 * into *get (if not null) and then, if set is not null, writes all five from
 * *set (read them first and change what is wanted) -- for a callee that reads CR (a call with a variable argument list: the
 * caller's crclr 6 says no float arguments were passed in registers) and for
 * reading what an exact call left. 1, or 0 off the game's thread.
 *
 * Calls an exact call makes meet the replacements and the fixed clock's quiet
 * rule just as `game`'s do: it changes neither. */
#define SOA_HOST_EXACT_ORIGINAL 1u
typedef struct {
    uint32_t cr, xer, lr, ctr, fpscr;
} SoaHostSpecial;
SOA_HOST_API int soa_host_game_exact(SoaHostCall* call, uint32_t address, uint32_t lr, unsigned flags);
SOA_HOST_API int soa_host_special(SoaHostCall* call, SoaHostSpecial* get, const SoaHostSpecial* set);

/* ---- The graphics quantization registers (within ABI 24; docs/SWAP.md "The GQRs") ----
 *
 * A function to resolve by name, as soa_host_back_edge: a runtime without it changes nothing, and an answer that needs
 * it refuses its call before writing anything. soa_host_gqr(call, index, get, set) reads the game's GQR[index] (0 to 7,
 * the paired-single loads' and stores' quantization, cpu.h's psq_load and psq_store) into *get (if not null) and then,
 * if set is not null, writes *set into it: for a native answer of a function that sets a GQR, as Ninja's colour
 * conversions set GQR1 before their psq_st and psq_l, and leave it set. The register is the game's state: OSSaveContext
 * writes all eight into the thread's context in memory (threads.c, CTX_GQR) and OSLoadContext reads them back. Only on
 * the game's thread inside an answer or event. Returns 1, or 0 off the game's thread or for an index past 7. */
SOA_HOST_API int soa_host_gqr(SoaHostCall* call, unsigned index, uint32_t* get, const uint32_t* set);

/* ---- Interrupt delivery for a native answer's loops (within ABI 24; docs/SWAP.md) ----
 *
 * A function to resolve by name: a runtime before it has none, and nothing
 * above changes. The translation polls for interrupts at every back edge of
 * its loops (irq_poll): under the fixed clock's quiet rule that is where what
 * has come due is delivered, and where a loop that waits on what only an
 * interrupt can change is found by its repeated state and time moved on
 * (docs/CLOCK.md, "What moves the fixed clock"). An answer that does a loop's
 * work natively has neither, so a loop that waits on a flag an interrupt sets
 * -- a DMA's callback, the memory card's busy state -- would spin for ever.
 *
 * soa_host_back_edge(call, pc, flags) is that back edge, on the game's thread
 * inside an answer (or an event). With flags 0 it is the translation's own
 * irq_poll on the live registers: the host first makes them what the
 * translation has at that back edge (call->r, call->f, and CR, XER, LR, CTR
 * through soa_host_special), and gives the block's address the translation
 * keeps for it in `pc` (0: as it is, which is what a callee the answer called
 * exactly left there -- the translation's too, when no block began since).
 * Pending interrupts are then delivered there, in the same order and at the
 * same guest time as the translation's, the wait finder sees the same state,
 * and under the old rule the same back edge is counted. Every register comes
 * back as it was, as after the translation's poll, unless a handler woke a
 * thread that ran (the registers are then the thread's again when it is
 * resumed, as for the translation). The host reads them back as it does after
 * an exact call.
 *
 * SOA_HOST_EDGE_DUE is a back edge of a native loop whose registers are not
 * the translation's (the wait finder would take its work for a wait): under
 * the quiet rule what has come due is delivered and nothing more, otherwise as
 * with 0. SOA_HOST_EDGE_ENTRY is the entry of a function of the game's that an
 * answer runs natively instead of calling it: under the quiet rule what has
 * come due is delivered, as every translated function's entry does, and
 * otherwise nothing. Returns 1, or 0 when refused: not on the game's thread in
 * an answer or event, or an unknown flag (or both). */
#define SOA_HOST_EDGE_DUE 1u
#define SOA_HOST_EDGE_ENTRY 2u
SOA_HOST_API int soa_host_back_edge(SoaHostCall* call, uint32_t pc, unsigned flags);


/* ---- The OS service (within ABI 24; docs/SWAP.md "The OS service") ----
 *
 * A function to resolve by name, as soa_host_back_edge: a runtime without it changes nothing, and an answer that
 * needs it hands its call back before writing anything. Each operation is one the translation of an SDK OS function
 * makes and that a native answer cannot make itself, done exactly as the translation does it, at the block address
 * `pc` the translation keeps (0: as it is). Only on the game's thread, from inside the answer `call` is (not an
 * event, not another answer's call); the host makes the live registers the translation's first, as for an exact
 * call, and reads them back after.
 *
 *   SOA_HOST_OS_VERSION  *value = the service's version (1); any thread, call unused
 *   SOA_HOST_OS_TB_LO    mftb: *value = the timebase's low word, read as the translation's mftb reads it (the seed
 *                        pin at OSGetTick's pc, the recording's note, the fixed clock's read)
 *   SOA_HOST_OS_TB_HI    mftbu: *value = the high word, likewise
 *   SOA_HOST_OS_IDLE     one pass of SelectThread's idle loop (0x80237BA8): deliver, and under the fixed clock with
 *                        nothing delivered move guest time to the next deadline, as the translation's hook does
 *
 * Returns 1, or 0 when refused. (Operations 4 and 5 are kept free: a prototype used them for SelectThread's park and
 * resume, which a native scheduler on one thread never needs.) */
#define SOA_HOST_OS_VERSION 0u
#define SOA_HOST_OS_TB_LO 1u
#define SOA_HOST_OS_TB_HI 2u
#define SOA_HOST_OS_IDLE 3u
SOA_HOST_API int soa_host_os(SoaHostCall* call, unsigned op, uint32_t pc, uint64_t* value);

/* Graphics-register prototype: this deliberately adds no structure field and is
 * optional by symbol lookup, like soa_host_back_edge. Only on the guest thread,
 * before an answer, and only aligned CP/PE halfwords or PI FIFO words. PROBE
 * checks the entire request without an access; a caller preflights before any
 * RAM/pipe/OS side effect. Unknown flags/addresses/sizes leave Value unchanged.
 * Reads and writes use the same mmio_* path as translated loads and stores,
 * preserving the device model, accounting, recording and display-list hooks.
 * This service does not change gxData. The mmio wrappers retain their fixed-clock accounting. */
#define SOA_HOST_GX_WRITE 1u
#define SOA_HOST_GX_PROBE 2u
SOA_HOST_API int soa_host_gx_register(SoaHostCall* call, uint32_t address,
                                     unsigned size, unsigned flags, uint64_t* value);
/* With an optional translated block PC. Publish the port's GPR/FPR/special
 * registers first; pc==0 keeps the PC an exact callee left. PROBE/refusal
 * never changes PC, registers, clocks, the recorder or the device. */
SOA_HOST_API int soa_host_gx_register_at(SoaHostCall* call, uint32_t address,
                                        unsigned size, unsigned flags, uint64_t* value, uint32_t pc);

/* SOA_GX=off (soa-ue5's U4.1, "the no-FIFO mode"): the runtime's command-processor model (gx.c) and renderer (gxr)
 * are off, and the host answers natively what the game reads back of them. Optional by symbol lookup; each refuses
 * (returns 0, does nothing) without the switch.
 *   soa_host_gx_off: 1 when the run has SOA_GX=off (always, in a runtime built without GX).
 *   soa_host_gx_built: 1 when the runtime has gx.c and gxr (the full build), 0 when it is built without them
 *     (soa-ue5's U4.2: recompile.py --no-gx). Without them the host must answer GX natively, or the game waits for a
 *     draw-sync token nothing sends; a host that wants GX loads the full build (--no-gx links it as gx/ beside).
 *     Unlike the rest, it answers without the switch.
 *   soa_host_gx_native: the host's pixel engine and drawing, before the run starts: pe_pending(user) is asked where
 *     gx.c's own pending interrupts were (bit 0 a token, bit 1 a draw-done finish), so they are delivered in the
 *     same place and order; *drawn, which the host counts, is the bytes it would have sent down the gather pipe,
 *     which the fixed clock's wait finder takes for drawing where it took the pipe's bytes (a loop that drew
 *     something is not a wait). Either may be null.
 *   soa_host_gx_frame_end: the frame's end a display copy makes (gx.c's at a copy to the external frame buffer):
 *     the frame hook (the host's frame end, strict mode's hold, pokes and mods), the frame count, SOA_FRAMES's end.
 *     On the guest's thread, with its CpuState (an answer's call->runtime, or a pipe writer's first argument).
 *   soa_host_gx_charge: a CP or PE halfword's or a PI FIFO word's access the host answered, charged as the mmio
 *     wrappers charge one (the recorder told; under the fixed clock a read moves it, a write marks it) without a
 *     device access or an MMIO count. flags: SOA_HOST_GX_WRITE for a write; value: what was read or written. */
SOA_HOST_API int soa_host_gx_off(void);
SOA_HOST_API int soa_host_gx_built(void);
SOA_HOST_API int soa_host_gx_native(unsigned (*pe_pending)(void* user), void* user, const volatile uint64_t* drawn);
SOA_HOST_API int soa_host_gx_frame_end(void* runtime);
SOA_HOST_API int soa_host_gx_charge(void* runtime, uint32_t address, unsigned size, unsigned flags, uint64_t value);

/* SOA_AUDIO=off (soa-ue5's U3.3): the audio's device models -- AI's registers, the DSP's mailboxes and AI DMA, ARAM and
 * its DMA engine, the AX microcode's mixer, the output -- are off, for a host that answers the SDK's audio natively and
 * mixes the sound driver's voices itself. Optional by symbol lookup; each refuses (returns 0, does nothing) without the
 * switch.
 *   soa_host_audio_off: 1 when the run has SOA_AUDIO=off.
 *   soa_host_audio_charge: an access of the OS's interrupt masks (SetInterruptMask's DSP and AI groups) the host
 *     answered: the DSP interface's control register (a halfword at 0xCC00500A) or AI's control word (0xCC006C00),
 *     charged as soa_host_gx_charge charges one (the recorder told; under the fixed clock a read moves it, a write
 *     marks it) without a device access or an MMIO count. On the guest's thread, with its CpuState. flags:
 *     SOA_HOST_GX_WRITE for a write; value: what was read or written. */
SOA_HOST_API int soa_host_audio_off(void);
SOA_HOST_API int soa_host_audio_charge(void* runtime, uint32_t address, unsigned size, unsigned flags, uint64_t value);

/* soa-ue5's U5a: a host that answers main and every function the game calls (docs/SWAP.md, "A run without the game
 * library"; docs/SNAPSHOT.md). Optional by symbol lookup.
 *   soa_host_resume_answer(on), before soa_host_start: the host's answer of main takes a snapshot's resume, so the
 *     resume calls it (not main's translation, which enters past its guard) with the resume point handed over; the
 *     answer reads it at its entry with soa_host_resume_pc and goes on from there. An answer that hands the call back
 *     leaves it untaken and the translation resumes as before. 1 done, 0 after the start.
 *   soa_host_resume_pc(runtime): at main's answer's entry (its call->runtime), the resume point handed to it (main's
 *     safe point, 0x801DCB84), then 0; 0 when the entry is not a resume. Taking it clears the CpuState's resume word,
 *     as the translation's resume switch does.
 *   soa_host_without_game(), before soa_host_start: the run loads no game library (soa_host_start's game may be NULL):
 *     its table is made from the addresses replaced before the start and the functions the runtime answers itself;
 *     a call of any other address, an answer's hand-back or a request for a translation stops the run (exit 3) with
 *     the address and the guest's call chain. The executable, boot.bin and the file table are read from the image
 *     (with SOA_DVD=off as well; the drive's model stays off). A resume needs soa_host_resume_answer. 1 done; 0 after
 *     the start or in a build that is not split. */
/*   soa_host_mmio_charge(runtime, address, size, flags, value): a device register's access (0xCC000000-0xCCFFFFFF,
 *     size 1, 2, 4 or 8, aligned) the host answered natively, charged as soa_host_gx_charge charges one: the recorder
 *     told, under the fixed clock a read moves it (one of the clock's hardware reads) and a write marks it, with no
 *     device access and no MMIO count. On the guest's thread, with its CpuState; flags SOA_HOST_GX_WRITE for a write.
 *     1 charged, 0 refused. */
SOA_HOST_API int soa_host_mmio_charge(void* runtime, uint32_t address, unsigned size, unsigned flags, uint64_t value);
SOA_HOST_API int soa_host_resume_answer(unsigned on);
SOA_HOST_API uint32_t soa_host_resume_pc(void* runtime);
SOA_HOST_API int soa_host_without_game(void);
#ifdef __cplusplus
}
#endif
#endif

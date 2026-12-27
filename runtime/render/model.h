/* P11VK — formato propio p11m v1 (esquema en docs/p11m-formato.md).
 *
 * Estructuras del lector C del motor para los bloques que ya entiende: GEOM (1),
 * MATL (2) y TEX (3). Los demás bloques del formato universal (SKEL, MORPH, ANIM,
 * LOD, BOUNDS, META, SHADER) se saltan por tamaño; su carga en el motor está
 * pendiente de implementarse y validarse con datos de PES 2011.
 */
#ifndef PES11_MODEL_H
#define PES11_MODEL_H

#include <stddef.h>
#include <stdint.h>

#define P11M_MAGIC "P11M"
#define P11M_VERSION 1u
/* Cabecera flags: bit 5 = los MATL llevan el estado de muestreo GE en flags
 * (b0 clamp_u, b1 clamp_v, b2 linear, b3 min_linear, b4 mip, b5 mip_linear). */
#define P11M_FLAG_GE_TEX 32u
#define P11M_BBUF_BYTES (64u * 16u * sizeof(float) + 2u * 16u)

/* Tipos de bloque (docs/p11m-formato.md). El lector C solo usa GEOM/MATL/TEX. */
enum {
    P11M_BLK_GEOM   = 1,
    P11M_BLK_MATL   = 2,
    P11M_BLK_TEX    = 3,
    P11M_BLK_SKEL   = 4,
    P11M_BLK_MORPH  = 5,
    P11M_BLK_ANIM   = 6,
    P11M_BLK_LOD    = 7,
    P11M_BLK_BOUNDS = 8,
    P11M_BLK_META   = 9,
    P11M_BLK_SHADER = 10,
};

/* Sección GEOM: 8 x u32 del formato GEOM. */
typedef struct {
    uint32_t mat, first_index, index_count;
    uint32_t first_vertex, vertex_count, topo, slot, chunk;
} p11m_section;

/* Material MATL: <32s 9I 4f>. `tex` es el índice resuelto en p11m_model.tex. */
typedef struct {
    char name[32];
    uint32_t shader, blend, atest_ref, cull;
    int tex;                        /* índice en p11m_model.tex, -1 sin textura */
    uint32_t flags, src_tex_id, src_slot, src_chunk;
    float base_color[4];
} p11m_mat;

/* Nivel de mip de TEX: RGBA8 lineal (R,G,B,A). */
typedef struct {
    int w, h;
    uint8_t *data;
    size_t len;
} p11m_mip;

/* Textura TEX (fmt 0 = RGBA8 lineal, cadena completa de mips de w x h a 1 x 1). */
typedef struct {
    int w, h, fmt;
    uint32_t nmips;
    p11m_mip *mips;
} p11m_tex;

/* Hueso SKEL v1 (140 B en el archivo). inv_bind en column-major. */
typedef struct {
    char name[32];
    uint32_t parent;                /* 0xFFFFFFFF = raiz */
    float t[3], r[4], s[3];         /* TRS local de reposo; r = quat xyzw */
    float inv_bind[16];             /* 4x4 column-major */
} p11m_bone_skel;

/* Clip ANIM v2: pista PS2 original (prefijo + fotogramas 164 B + cola). */
typedef struct {
    char name[32];
    uint32_t flags, nframes, prefix_len;
    uint8_t *data;
    size_t len;
} p11m_clip;

/* Modelo cargado en memoria: GEOM/MATL/TEX (vfmt 0, 1 o 2) + SKEL + ANIM v2.
 * vfmt 0 sin normales; vfmt 2 estatico con normales; vfmt 1 con skin + normales.
 * Un archivo solo-animacion (tipo=animacion) trae SKEL+ANIM sin GEOM. */
typedef struct {
    uint32_t flags;                 /* cabecera P11M (P11M_FLAG_*) */
    uint32_t nv, nt, nsec;
    int vfmt;
    float *pos;                     /* nv * 3 */
    float *nrm;                     /* nv * 3 */
    float *uv;                      /* nv * 2 */
    uint8_t *rgba;                  /* nv * 4 */
    uint8_t *joints;                /* nv * 4 (solo vfmt 1) */
    uint16_t *weights;              /* nv * 4 (solo vfmt 1) */
    uint32_t *idx;                  /* nt * 3 */
    p11m_section *sec;

    uint32_t nmats;
    p11m_mat *mats;
    uint32_t ntex;
    p11m_tex *tex;

    uint32_t nbones;
    p11m_bone_skel *bones;
    uint32_t nclips;
    p11m_clip *clips;

    char source[128];               /* ruta del archivo o pack leído */
} p11m_model;

void p11m_model_free(p11m_model *m);

#endif

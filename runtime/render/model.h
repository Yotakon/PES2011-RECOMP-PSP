/* PES11PORT — formato propio p11m v1 (esquema en docs/p11m-formato.md).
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

/* Textura TEX (fmt 0 = RGBA8 lineal en data, R,G,B,A). Solo se guarda el mip 0. */
typedef struct {
    int w, h, fmt;
    uint8_t *data;
    size_t len;
} p11m_tex;

/* Modelo cargado en memoria (GEOM/MATL/TEX v1). */
typedef struct {
    uint32_t nv, nt, nsec;
    float *pos;                     /* nv * 3 */
    float *nrm;                     /* nv * 3 (hoy siempre 0: el formato no trae normales) */
    float *uv;                      /* nv * 2 */
    uint8_t *rgba;                  /* nv * 4 */
    uint32_t *idx;                  /* nt * 3 */
    p11m_section *sec;

    uint32_t nmats;
    p11m_mat *mats;
    uint32_t ntex;
    p11m_tex *tex;

    char source[128];               /* ruta del archivo o pack leído */
} p11m_model;

void p11m_model_free(p11m_model *m);

#endif

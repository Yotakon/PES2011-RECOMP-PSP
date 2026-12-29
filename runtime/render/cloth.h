/* P11VK — fisica de camiseta y pantaloneta (portada de runtime/common/p6mcloth.c
 * de PES 6, docs/86 de PES6-RECOMP-PSP). Mismos valores y mismo orden de operaciones:
 * subdivision por punto medio, peso por altura, muelle 1.7 Hz, amortiguacion 0.11,
 * alcance 14 cm, inercia 0.55, aire al correr, aleteo, gravedad y colision con la piel
 * (nodo 0x65). Vive en P11VK: runtime/render/cloth.c. */
#ifndef PES11_CLOTH_H
#define PES11_CLOTH_H

#include <stdint.h>
#include "model.h"

typedef struct p11m_cloth p11m_cloth;

/* Subdivide por punto medio las secciones de camiseta/pantaloneta (nodo 0x68 o 0x0,
 * cat 0, con y max > 150). Modifica el p11m en sitio y devuelve 1 si habia tela. */
int p11m_cloth_subdivide(p11m_model *m);

/* Construye la tela desde el p11m ya subdividido (copia pos/huesos/pesos; no retiene
 * punteros al modelo). NULL si no hay camiseta/pantaloneta. */
p11m_cloth *p11m_cloth_build(const p11m_model *m);

void p11m_cloth_free(p11m_cloth *c);

/* Avanza la simulacion con las matrices de piel (column-major, una 4x4 por hueso, las
 * mismas que usa P11VK en su UBO) al vblank dado (60 Hz). Devuelve 1 si ejecuto algun
 * paso (pose/tiempo nuevos), 0 si no habia que simular. */
int p11m_cloth_step(p11m_cloth *c, const float *pose, uint64_t vblank);

/* El mismo paso en dos partes, para ejecutarlo en la GPU (ge_tela_vk.h). */
#define P11M_CLOTH_PASOS 16
typedef struct {
    int cargar;                       /* q y qv salen de la CPU (primer paso o corte) */
    int pasos;                        /* subpasos */
    int asentar;                      /* tras un corte: SETTLE_STEPS subpasos amortiguados */
    float h, unit, winding, speed, air[3];
    float fase_aire[P11M_CLOTH_PASOS], fase_aleteo[P11M_CLOTH_PASOS];
} p11m_cloth_plan;
typedef struct {
    uint32_t nn, ne, nt, ncv, nct, gn, ngrid;
    const float *pos;                 /* reposo del modelo */
    const uint32_t *vert;             /* vertice de cada nodo */
    const float *wt, *nlin;           /* nodos; nlin: nn * 9 */
    const uint32_t *tri, *edge;       /* nt * 3, ne * 2 */
    const float *desde, *hasta, *acc; /* nn * 3 */
    const float *q, *qv;              /* nn * 3 */
    const float *cp, *tn, *td, *tlo, *thi;
    const uint32_t *ct;               /* nct * 3 */
    const int8_t *ct_sign, *cws;
    const int32_t *ghead, *gtri, *gnext;
} p11m_cloth_vista;
/* Antes de preparar: 1 si el jugador se dibujo en el cuadro del juego anterior. */
void p11m_cloth_seguido(p11m_cloth *c, int seguido);
/* Antes de preparar: 0 si en este cuadro ya no queda turno para asentar (se aplaza). */
void p11m_cloth_puede_asentar(p11m_cloth *c, int puede);
int p11m_cloth_preparar(p11m_cloth *c, const float *pose, uint64_t vblank, p11m_cloth_plan *plan);
void p11m_cloth_ejecutar(p11m_cloth *c, const p11m_cloth_plan *plan);   /* en CPU */
void p11m_cloth_ver(const p11m_cloth *c, p11m_cloth_vista *v);

/* Acceso para actualizar el buffer de vertices de P11VK. */
uint32_t p11m_cloth_nv(const p11m_cloth *c);               /* vertices del modelo (subdividido) */
uint32_t p11m_cloth_nodes(const p11m_cloth *c);
const float *p11m_cloth_base_pos(const p11m_cloth *c);     /* nv * 3, espacio bind */
const int32_t *p11m_cloth_node_of(const p11m_cloth *c);    /* nv: nodo o -1 */
const float *p11m_cloth_offsets(const p11m_cloth *c);      /* nodos * 3, espacio bind */

/* Diagnostico y pruebas. */
const float *p11m_cloth_q(const p11m_cloth *c);            /* nodos * 3, desplazamiento mundo */
const float *p11m_cloth_node_wt(const p11m_cloth *c);      /* peso de tela de cada nodo */
uint32_t p11m_cloth_node_vertex(const p11m_cloth *c, uint32_t i);
float p11m_cloth_unit(const p11m_cloth *c);                /* unidades de modelo por metro */
void p11m_cloth_colliders(const p11m_cloth *c, uint32_t *nv, uint32_t *nt);

#endif

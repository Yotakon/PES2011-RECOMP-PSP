/* P11VK — fisica de camiseta y pantaloneta (portada de runtime/common/p6mcloth.c de
 * PES6-RECOMP-PSP, docs/86). Mismos valores que PES 6: subdivision por punto medio,
 * peso de tela por altura, muelle 1.7 Hz, amortiguacion 0.11, alcance 14 cm, inercia
 * 0.55, aire solo de la velocidad del jugador, aleteo y gravedad; colision con los
 * triangulos de piel del mismo cuerpo (nodo 0x65).
 *
 * Adaptacion a P11VK:
 *  - cuerpo p11m vfmt 1 (posiciones bind Y arriba, joints u8x4, pesos u16x4 /4096);
 *  - mundo Y arriba: up = (0,1,0), la gravedad cae hacia -Y;
 *  - la camiseta de PES 2011 PS2 es la variante recogida (como loose=0 de PES 6):
 *    peso por altura clip((600-y)/130)*clip((y-445)/45)*clip((545-y)/50);
 *    la pantaloneta usa clip((top-25-y)/(top-25-bot));
 *  - las mangas (nodo 0x68 cat 3/4 y nodo 0x6b) y el cuello (cat 30) son rigidos a los
 *    huesos igual que las mangas wt=0 de PES 6 y no entran en la simulacion;
 *  - normales p11m hacia fuera con el winding (medido en los 73 cuerpos: dot(cross,
 *    nsum)>0 y radial>0), por eso ct_sign = +1 cuando dot>0 (en PES 6 era -1).
 */
#include "cloth.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

#define UNITS_PER_M 419.515f          /* escala de los cuerpos (docs/85 de PES 6) */
#define HZ          1.7f
#define ZETA        0.11f
#define RANGE_M     0.14f
#define INERTIA     0.55f
#define SUB_HZ      120.0f

/* PES11_TELA_FX=1: ajustes por defecto de Cloth FX 1.3.1 (mod de PES 2021 de Kris1982, sobre
 * cloth-render de Alex10), como referencia; no son datos de Konami. Alcance en m; "return speed"
 * se toma como Hz; amortiguacion = fraccion de velocidad perdida cada 1/60 s, pasada a zeta:
 * -ln(1-d)*60/(4*pi*Hz). Camiseta: 0.18, 2.5, gravedad 0.7; pantaloneta: 0.1, 1.0, gravedad 1;
 * inercia 1 en ambas. */
#define FX_CORTE_Y  439.5f            /* entre pantaloneta (<=434) y camiseta (>=445) */
typedef struct { float hz, zeta, range, inertia, grav; } tela_pr;
static tela_pr parametros(float y) {
    static int fx = -1;
    if (fx < 0) { const char *v = getenv("PES11_TELA_FX"); fx = v && *v == '1'; }
    if (!fx) return (tela_pr){ HZ, ZETA, RANGE_M, INERTIA, 1.0f };
    return y > FX_CORTE_Y ? (tela_pr){ 2.5f, 0.3790f, 0.08f, 1.0f, 0.7f }
                          : (tela_pr){ 1.0f, 0.5031f, 0.08f, 1.0f, 1.0f };
}
#define SETTLE_STEPS 60
#define PERNERA_Y   391.5f            /* por debajo solo hay pantaloneta (el faldon empieza en 392) */
#define TELEPORT_M  1.0f
#define STILL_M     0.001f            /* 1 mm */
#define MAX_CATCHUP 6u                /* vblanks; mas es un corte: se reinicia */
#define PI          3.14159265358979f
/* Colision de la tela con la piel del cuerpo por triangulos (nodo 0x65): rejilla espacial. */
#define COL_CELL 8.0f          /* con 32 cada nodo revisaba ~266 triangulos; con 8, ~25 */
#define COL_GRID    4096u
#define COL_MARGIN  0.75f

struct p11m_cloth {
    uint32_t nv, nbones;
    float *pos;                       /* copia de posiciones de reposo (nv * 3) */
    uint8_t *sb;                      /* nv * 4: hueso de cada peso valido, en orden k=0..3 */
    float *sw;                        /* nv * 4: peso /4096 como float, mismo orden */
    float *wsum;                      /* nv: suma de pesos validos (igual que el port) */
    uint8_t *sn;                      /* nv: huesos validos (0..4) */
    float *nlin;                      /* nn * 9: parte lineal de la piel por nodo (paso actual) */
    uint32_t nn, ne, nt, nshirt;      /* nodos, aristas, triangulos (primeros, camiseta) */
    uint32_t *vert;                   /* vertice del modelo de cada nodo de tela */
    float *wt;                        /* 0 = sigue al cuerpo */
    uint32_t (*edge)[2], (*tri)[3];
    int32_t *of_vertex;               /* vertice del modelo -> nodo, o -1 */
    uint32_t ncv, nct;                /* vertices y triangulos de colision */
    uint32_t *cv;                     /* indice en el modelo de cada vertice de colision */
    uint32_t (*ct)[3];                /* triangulos sobre cv */
    int8_t *ct_sign;                  /* +1: cross(a,b,c) es normal exterior */
    /* estado de la simulacion (una instancia por malla) */
    float (*q)[3], (*qv)[3];          /* desplazamiento y velocidad respecto al cuerpo (mundo) */
    float (*t)[3], (*vel)[3], (*acc)[3], (*x)[3], (*n)[3], (*push)[3], (*old)[3];
    float *len, *cnt;
    float (*off)[3];                  /* desplazamiento en reposo, por nodo */
    float (*from)[3];                 /* posiciones del paso anterior */
    uint64_t vblank, seen;
    int seguido;            /* dibujado en el cuadro del juego anterior (p11m_cloth_seguido) */
    int aplaza, pendiente;  /* sin turno para asentar en esta llamada; reinicio pendiente */
    double time;
    int live, moving, primed;
    float unit, winding;
    float (*cp)[3];                   /* posicion de mundo de los vertices de colision */
    int8_t *cws;                      /* signo del determinante de la piel */
    float (*tn)[3], *td;              /* normal exterior y plano de cada triangulo */
    float (*tlo)[3], (*thi)[3];       /* caja de cada triangulo (mundo) */
    int32_t *ghead;                   /* rejilla espacial (hash) de triangulos */
    int32_t *gtri, *gnext;
    uint32_t gn, gcap;
};

typedef struct { float h, unit, speed, winding, up[3], air[3], fase_aire, fase_aleteo; } cloth_env;

static int same_pos(const float *a, const float *b) {
    return fabsf(a[0] - b[0]) + fabsf(a[1] - b[1]) + fabsf(a[2] - b[2]) < 0.01f;
}
static float clip01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* Secciones de camiseta/pantaloneta de PES 2011 PS2: kit (nodo 0x68 o nodo 0x0 del
 * cuerpo 1193) categoria 0; se descartan piezas por debajo de la cintura (y <= 150,
 * p. ej. el trozo de pie que 1193 guarda tambien en nodo 0x0 cat 0). */
static int cloth_section(const p11m_model *m, const p11m_section *s) {
    /* 0x68 cat 8 es el faldon de la camiseta por fuera (y 392..439, por encima del pantalon) */
    if (!(((s->slot == 0x68u || s->slot == 0x0u) && s->chunk == 0u) || (s->slot == 0x68u && s->chunk == 8u))) return 0;
    if (s->first_vertex > m->nv || s->vertex_count > m->nv - s->first_vertex) return 0;
    float ymax = -INFINITY;
    for (uint32_t i = 0; i < s->vertex_count; i++) {
        const float y = m->pos[3u * (size_t)(s->first_vertex + i) + 1u];
        if (y > ymax) ymax = y;
    }
    return ymax > 150.0f;
}

/* ---- subdivision ----------------------------------------------------------- */

typedef struct { uint32_t a, b, v; } midp;

static uint32_t midpoint(p11m_model *m, midp *tab, uint32_t mask, uint32_t a, uint32_t b) {
    if (a > b) { const uint32_t x = a; a = b; b = x; }
    uint32_t h = (a * 2654435761u ^ b * 40503u) & mask;
    for (; tab[h].v; h = (h + 1) & mask)
        if (tab[h].a == a && tab[h].b == b) return tab[h].v - 1;
    const uint32_t v = m->nv++;
    for (int k = 0; k < 3; k++) m->pos[3u * (size_t)v + (uint32_t)k] =
        (m->pos[3u * (size_t)a + (uint32_t)k] + m->pos[3u * (size_t)b + (uint32_t)k]) * 0.5f;
    if (m->nrm) {
        float n[3], l = 0;
        for (int k = 0; k < 3; k++) {
            n[k] = m->nrm[3u * (size_t)a + (uint32_t)k] + m->nrm[3u * (size_t)b + (uint32_t)k];
            l += n[k] * n[k];
        }
        l = sqrtf(l);
        for (int k = 0; k < 3; k++) m->nrm[3u * (size_t)v + (uint32_t)k] =
            l > 0 ? n[k] / l : m->nrm[3u * (size_t)a + (uint32_t)k];
    }
    if (m->uv) for (int k = 0; k < 2; k++) m->uv[2u * (size_t)v + (uint32_t)k] =
        (m->uv[2u * (size_t)a + (uint32_t)k] + m->uv[2u * (size_t)b + (uint32_t)k]) * 0.5f;
    if (m->rgba) for (int k = 0; k < 4; k++) m->rgba[4u * (size_t)v + (uint32_t)k] =
        (uint8_t)((m->rgba[4u * (size_t)a + (uint32_t)k] + m->rgba[4u * (size_t)b + (uint32_t)k]) / 2);
    /* los cuatro huesos de mas peso de la media, normalizados a 4096 */
    uint8_t id[8];
    float w[8];
    int n = 0;
    const uint32_t ends[2] = { a, b };
    for (int e = 0; e < 2; e++)
        for (int k = 0; k < 4; k++) {
            const uint16_t wg = m->weights[4u * (size_t)ends[e] + (uint32_t)k];
            const uint8_t j = m->joints[4u * (size_t)ends[e] + (uint32_t)k];
            if (!wg) continue;
            int i = 0;
            while (i < n && id[i] != j) i++;
            if (i == n) { id[n] = j; w[n++] = 0; }
            w[i] += (float)wg * 0.5f;
        }
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && w[j] > w[j - 1]; j--) {
            const float tw = w[j]; w[j] = w[j - 1]; w[j - 1] = tw;
            const uint8_t ti = id[j]; id[j] = id[j - 1]; id[j - 1] = ti;
        }
    if (n > 4) n = 4;
    float tot = 0;
    for (int i = 0; i < n; i++) tot += w[i];
    int sum = 0;
    for (int k = 0; k < 4; k++) {
        int q = k < n && tot > 0 ? (int)(w[k] * 4096.0f / tot + 0.5f) : 0;
        if (q < 0) q = 0;
        if (q > 65535) q = 65535;
        m->joints[4u * (size_t)v + (uint32_t)k] = k < n ? id[k] : 0;
        m->weights[4u * (size_t)v + (uint32_t)k] = (uint16_t)q;
        sum += q;
    }
    if (n) m->weights[4u * (size_t)v] = (uint16_t)(m->weights[4u * (size_t)v] + 4096 - sum);
    tab[h].a = a; tab[h].b = b; tab[h].v = v + 1;
    return v;
}

int p11m_cloth_subdivide(p11m_model *m) {
    if (!m || !m->pos || !m->joints || !m->weights || m->vfmt != 1) return 0;
    uint32_t nsub = 0, total_in = 0;
    for (uint32_t s = 0; s < m->nsec; s++)
        if (m->sec[s].first_index == total_in) total_in += m->sec[s].index_count;
        else return 0;                /* secciones no contiguas: no se toca nada */
    if (total_in != m->nt * 3u) return 0;
    for (uint32_t s = 0; s < m->nsec; s++)
        if (cloth_section(m, &m->sec[s])) nsub += m->sec[s].index_count / 3;
    if (!nsub) return 0;
    const uint32_t onv = m->nv;
    const uint32_t nv = onv + 3 * nsub, ni = m->nt * 3 + 9 * nsub;
    uint32_t cap = 64;
    while (cap < nsub * 8) cap *= 2;
    midp *tab = calloc(cap, sizeof *tab);
    uint32_t *idx = malloc((size_t)ni * sizeof *idx);
#define GROW(f, k) do { if (m->f) { void *p = realloc(m->f, (size_t)nv * (k) * sizeof *m->f); \
                         if (!p) goto fail; m->f = p; } } while (0)
    if (!tab || !idx) goto fail;
    GROW(pos, 3);
    GROW(nrm, 3);
    GROW(uv, 2);
    GROW(rgba, 4);
    GROW(joints, 4);
    GROW(weights, 4);
#undef GROW
    {
        uint32_t o = 0;
        for (uint32_t s = 0; s < m->nsec; s++) {
            p11m_section *sec = &m->sec[s];
            const uint32_t first = o;
            const uint32_t *in = m->idx + sec->first_index;
            const int sub = cloth_section(m, sec);
            for (uint32_t i = 0; i + 2 < sec->index_count; i += 3) {
                const uint32_t a = in[i], b = in[i + 1], c = in[i + 2];
                if (!sub) { idx[o++] = a; idx[o++] = b; idx[o++] = c; continue; }
                const uint32_t ab = midpoint(m, tab, cap - 1, a, b),
                               bc = midpoint(m, tab, cap - 1, b, c),
                               ca = midpoint(m, tab, cap - 1, c, a);
                const uint32_t t[12] = { a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca };
                memcpy(idx + o, t, sizeof t);
                o += 12;
            }
            sec->first_index = first;
            sec->index_count = o - first;
        }
        if (o != ni) goto fail;
    }
    free(tab);
    free(m->idx);
    m->idx = idx;
    m->nv = nv;
    m->nt = ni / 3;
    return 1;
fail:
    free(tab); free(idx);
    return 0;
}

/* ---- construccion ---------------------------------------------------------- */
static void collide_update(p11m_cloth *c, const float *pose);
static void settle(p11m_cloth *c, float unit, float winding);
static void cloth_rest_init(p11m_cloth *c, const float *pose);

static uint32_t root(uint32_t *par, uint32_t a) {
    while (par[a] != a) { par[a] = par[par[a]]; a = par[a]; }
    return a;
}

static int build_colliders(p11m_cloth *c, const p11m_model *m) {
    int32_t *map = (int32_t *)malloc((size_t)(m->nv ? m->nv : 1) * sizeof *map);
    if (!map) return 0;
    for (uint32_t i = 0; i < m->nv; i++) map[i] = -1;
    uint32_t ncv = 0, capv = 0, nct = 0, capt = 0;
    uint32_t *cv = NULL;
    uint32_t (*ct)[3] = NULL;
    int8_t *sg = NULL;
    int ok = 1;
    for (uint32_t si = 0; si < m->nsec && ok; si++) {
        const p11m_section *sec = &m->sec[si];
        /* Solo piel del cuerpo (nodo 0x65): tronco/piernas/brazos/mini-inner. */
        /* y la polaina (0x71 cat 11), que cubre la misma altura que la piel de la rodilla */
        if (sec->slot != 0x65u && !(sec->slot == 0x71u && sec->chunk == 11u)) continue;
        if ((uint64_t)sec->first_index + sec->index_count > (uint64_t)m->nt * 3u) continue;
        for (uint32_t k = 0; k + 2 < sec->index_count; k += 3) {
            const uint32_t in[3] = { m->idx[sec->first_index + k], m->idx[sec->first_index + k + 1],
                                     m->idx[sec->first_index + k + 2] };
            if (in[0] >= m->nv || in[1] >= m->nv || in[2] >= m->nv) continue;
            if (in[0] == in[1] || in[1] == in[2] || in[0] == in[2]) continue;
            uint32_t v[3];
            for (int j = 0; j < 3; j++) {
                if (map[in[j]] < 0) {
                    if (ncv == capv) {
                        const uint32_t nc = capv ? capv * 2 : 256;
                        uint32_t *q = (uint32_t *)realloc(cv, (size_t)nc * sizeof *cv);
                        if (!q) { ok = 0; break; }
                        cv = q; capv = nc;
                    }
                    map[in[j]] = (int32_t)ncv;
                    cv[ncv++] = in[j];
                }
                v[j] = (uint32_t)map[in[j]];
            }
            if (!ok) break;
            if (nct == capt) {
                const uint32_t nc = capt ? capt * 2 : 256;
                uint32_t (*q)[3] = (uint32_t (*)[3])realloc(ct, (size_t)nc * sizeof *ct);
                if (!q) { ok = 0; break; }
                ct = q;
                int8_t *q2 = (int8_t *)realloc(sg, (size_t)nc * sizeof *sg);
                if (!q2) { ok = 0; break; }
                sg = q2; capt = nc;
            }
            const float *p0 = m->pos + 3u * (size_t)in[0], *p1 = m->pos + 3u * (size_t)in[1],
                        *p2 = m->pos + 3u * (size_t)in[2];
            const float u[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
            const float w[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
            const float cr[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2],
                                  u[0] * w[1] - u[1] * w[0] };
            const float len2 = cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2];
            if (len2 < 1e-8f) continue;
            ct[nct][0] = v[0]; ct[nct][1] = v[1]; ct[nct][2] = v[2];
            int8_t sign = 1;
            if (m->nrm) {
                const float *n0 = m->nrm + 3u * (size_t)in[0], *n1 = m->nrm + 3u * (size_t)in[1],
                            *n2 = m->nrm + 3u * (size_t)in[2];
                const float nsum[3] = { n0[0] + n1[0] + n2[0], n0[1] + n1[1] + n2[1], n0[2] + n1[2] + n2[2] };
                const float dot = cr[0] * nsum[0] + cr[1] * nsum[1] + cr[2] * nsum[2];
                /* PES 2011: normales hacia fuera y mismo sentido que el winding (medido);
                 * si un triangulo viniera al reves, se corrige con el signo. */
                if (dot < 0.0f) sign = -1;
            }
            sg[nct++] = sign;
        }
    }
    free(map);
    if (!ok || !ncv || !nct) { free(cv); free(ct); free(sg); return ok; }
    c->cv = cv; c->ct = ct; c->ct_sign = sg; c->ncv = ncv; c->nct = nct;
    return 1;
}

void p11m_cloth_free(p11m_cloth *c) {
    if (!c) return;
    free(c->pos); free(c->sb); free(c->sw); free(c->wsum); free(c->sn); free(c->nlin);
    free(c->vert); free(c->wt); free(c->edge); free(c->tri); free(c->of_vertex);
    free(c->cv); free(c->ct); free(c->ct_sign);
    free(c->q); free(c->qv); free(c->t); free(c->vel); free(c->acc); free(c->x); free(c->n);
    free(c->push); free(c->old); free(c->len); free(c->cnt); free(c->off); free(c->from);
    free(c->cp); free(c->cws); free(c->tn); free(c->td); free(c->tlo); free(c->thi);
    free(c->ghead); free(c->gtri); free(c->gnext);
    free(c);
}

p11m_cloth *p11m_cloth_build(const p11m_model *m) {
    if (!m || !m->pos || !m->joints || !m->weights) return NULL;
    const uint32_t nv = m->nv, nt = m->nt;
    uint32_t *weld = malloc((size_t)nv * sizeof *weld), *rep = malloc((size_t)nv * sizeof *rep);
    uint32_t *par = malloc((size_t)nv * sizeof *par), *node = malloc((size_t)nv * sizeof *node);
    uint32_t (*all)[3] = malloc((size_t)(nt ? nt : 1) * sizeof *all);
    uint32_t *cat = malloc((size_t)(nt ? nt : 1) * sizeof *cat);
    float *sumy = calloc(nv, sizeof *sumy), *wt = calloc(nv, sizeof *wt);
    uint32_t *num = calloc(nv, sizeof *num);
    uint8_t *mark = calloc(nv, 1);    /* 1 camiseta, 2 pantaloneta */
    p11m_cloth *c = calloc(1, sizeof *c);
    int ok = 0;
    if (!weld || !rep || !par || !node || !all || !cat || !sumy || !wt || !num || !mark || !c) goto done;
    c->nv = nv; c->nbones = m->nbones;
    c->pos = malloc((size_t)nv * 3 * sizeof *c->pos);
    c->sb = calloc((size_t)nv * 4, sizeof *c->sb);
    c->sw = calloc((size_t)nv * 4, sizeof *c->sw);
    c->wsum = calloc(nv, sizeof *c->wsum);
    c->sn = calloc(nv, sizeof *c->sn);
    if (!c->pos || !c->sb || !c->sw || !c->wsum || !c->sn) goto done;
    memcpy(c->pos, m->pos, (size_t)nv * 3 * sizeof *c->pos);
    /* Pesos validos compactados en el mismo orden que recorre el port (k=0..3); la suma se
     * hace con las mismas sumas float que hacia skin(), asi el resultado no cambia. */
    for (uint32_t v = 0; v < nv; v++) {
        uint32_t nw = 0;
        float sum = 0;
        for (int k = 0; k < 4; k++) {
            const uint16_t wg = m->weights[4u * (size_t)v + (uint32_t)k];
            const uint8_t b = m->joints[4u * (size_t)v + (uint32_t)k];
            if (!wg || b >= c->nbones) continue;
            const float w = (float)wg;
            c->sb[4u * (size_t)v + nw] = b;
            c->sw[4u * (size_t)v + nw] = w;
            sum += w;
            nw++;
        }
        c->sn[v] = (uint8_t)nw;
        c->wsum[v] = sum;
    }

    uint32_t nw = 0;
    for (uint32_t v = 0; v < nv; v++) {
        uint32_t w = 0;
        while (w < nw && !same_pos(m->pos + 3u * (size_t)rep[w], m->pos + 3u * (size_t)v)) w++;
        if (w == nw) rep[nw++] = v;
        weld[v] = w;
    }
    uint32_t n = 0;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p11m_section *sec = &m->sec[s];
        if (!cloth_section(m, sec)) continue;
        for (uint32_t i = 0; i + 2 < sec->index_count && n < nt; i += 3, n++) {
            for (int k = 0; k < 3; k++)
                all[n][k] = weld[m->idx[sec->first_index + i + (uint32_t)k]];
            cat[n] = sec->chunk;
        }
    }
    /* componentes conectadas: la camiseta queda arriba (y media > 430) y la pantaloneta abajo */
    for (uint32_t w = 0; w < nw; w++) par[w] = w;
    for (uint32_t i = 0; i < n; i++) {
        par[root(par, all[i][0])] = root(par, all[i][1]);
        par[root(par, all[i][1])] = root(par, all[i][2]);
    }
    for (uint32_t i = 0; i < n; i++) for (int k = 0; k < 3; k++) mark[all[i][k]] = 8;
    for (uint32_t w = 0; w < nw; w++)
        if (mark[w] == 8) {
            const uint32_t r = root(par, w);
            sumy[r] += m->pos[3u * (size_t)rep[w] + 1u];
            num[r]++;
            mark[w] = 0;
        }
    c->tri = malloc((size_t)(n ? n : 1) * sizeof *c->tri);
    if (!c->tri) goto done;
    for (int pass = 0; pass < 2; pass++) {             /* 0 camiseta, 1 pantaloneta */
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t r = root(par, all[i][0]);
            const float y = sumy[r] / (float)num[r];
            const int group = cat[i] == 8u ? 0 : y > 430 ? 0 : y > 150 ? 1 : -1;
            if (group != pass) continue;
            memcpy(c->tri[c->nt++], all[i], sizeof all[i]);
            for (int k = 0; k < 3; k++) mark[all[i][k]] |= (uint8_t)(cat[i] == 8u ? 4 : 1 << pass);
        }
        if (!pass) c->nshirt = c->nt;
    }
    if (!c->nshirt) goto done;
    float top = -INFINITY, bot = INFINITY;
    for (uint32_t w = 0; w < nw; w++)
        if (mark[w] & 2) {
            const float y = m->pos[3u * (size_t)rep[w] + 1u];
            if (y > top) top = y;
            if (y < bot) bot = y;
        }
    float ftop = -INFINITY, fbot = INFINITY;            /* faldon */
    for (uint32_t w = 0; w < nw; w++)
        if (mark[w] & 4) {
            const float y = m->pos[3u * (size_t)rep[w] + 1u];
            if (y > ftop) ftop = y;
            if (y < fbot) fbot = y;
        }
    for (uint32_t w = 0; w < nw; w++) {
        const float y = m->pos[3u * (size_t)rep[w] + 1u];
        if (mark[w] & 4) {
            /* faldon suelto: sujeto en su borde alto y libre en el bajo, como la pantaloneta */
            wt[w] = ftop > fbot ? clip01((ftop - y) / (ftop - fbot)) : 0;
        } else if (mark[w] & 1) {
            /* camiseta recogida (como loose=0 de PES 6) */
            const float body = clip01((600.0f - y) / 130.0f) * clip01((y - 445.0f) / 45.0f);
            wt[w] = body * clip01((545.0f - y) / 50.0f);
        } else if (mark[w] & 2) {
            wt[w] = clip01((top - 25.0f - y) / (top - 25.0f - bot));
        }
    }
    c->vert = malloc((size_t)nw * sizeof *c->vert);
    c->wt = malloc((size_t)nw * sizeof *c->wt);
    c->edge = malloc((size_t)c->nt * 3 * sizeof *c->edge);
    c->of_vertex = malloc((size_t)nv * sizeof *c->of_vertex);
    if (!c->vert || !c->wt || !c->edge || !c->of_vertex) goto done;
    for (uint32_t w = 0; w < nw; w++) {
        node[w] = UINT32_MAX;
        if (!(mark[w] & 7)) continue;
        node[w] = c->nn;
        c->vert[c->nn] = rep[w];
        c->wt[c->nn++] = wt[w];
    }
    for (uint32_t i = 0; i < c->nt; i++) {
        for (int k = 0; k < 3; k++) c->tri[i][k] = node[c->tri[i][k]];
        for (int k = 0; k < 3; k++) {
            uint32_t a = c->tri[i][k], b = c->tri[i][(k + 1) % 3];
            if (a > b) { const uint32_t x = a; a = b; b = x; }
            uint32_t e = 0;
            while (e < c->ne && (c->edge[e][0] != a || c->edge[e][1] != b)) e++;
            if (e == c->ne) { c->edge[c->ne][0] = a; c->edge[c->ne][1] = b; c->ne++; }
        }
    }
    for (uint32_t v = 0; v < nv; v++) c->of_vertex[v] = node[weld[v]] == UINT32_MAX ? -1 : (int32_t)node[weld[v]];
    /* dorsal, nombre, numeros y parches de camiseta/pantalon siguen al vertice de tela mas cercano */
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p11m_section *sec = &m->sec[s];
        if (sec->slot != 0x6Au && sec->slot != 0x79u && sec->slot != 0x7Cu && sec->slot != 0x6Du &&
            sec->slot != 0x6Eu && sec->slot != 0x7Du) continue;
        for (uint32_t i = 0; i < sec->index_count; i++) {
            const uint32_t v = m->idx[sec->first_index + i];
            if (v >= nv || c->of_vertex[v] >= 0) continue;
            float best = INFINITY;
            for (uint32_t j = 0; j < c->nn; j++) {
                float d = 0;
                for (int k = 0; k < 3; k++) {
                    const float x = m->pos[3u * (size_t)v + (uint32_t)k] -
                                    m->pos[3u * (size_t)c->vert[j] + (uint32_t)k];
                    d += x * x;
                }
                if (d < best) { best = d; c->of_vertex[v] = (int32_t)j; }
            }
        }
    }
    /* Solo se calcula lo que puede cambiar algo: aristas y triangulos con un punto de tela
     * libre y sus vecinos (mismo filtro y resultado que PES 6). */
    {
        uint32_t *to = malloc((size_t)(c->nn ? c->nn : 1) * sizeof *to);
        if (!to) goto done;
        for (uint32_t i = 0; i < c->nn; i++) to[i] = UINT32_MAX;
        uint32_t ne = 0, ntri = 0, nshirt = 0, nn = 0;
        for (uint32_t e = 0; e < c->ne; e++) {
            const uint32_t a = c->edge[e][0], b = c->edge[e][1];
            if (c->wt[a] <= 0.02f && c->wt[b] <= 0.02f) continue;
            c->edge[ne][0] = a; c->edge[ne++][1] = b;
        }
        for (uint32_t i = 0; i < c->nt; i++) {
            if (c->wt[c->tri[i][0]] <= 0.02f && c->wt[c->tri[i][1]] <= 0.02f &&
                c->wt[c->tri[i][2]] <= 0.02f) continue;
            if (i < c->nshirt) nshirt++;
            memmove(c->tri[ntri++], c->tri[i], sizeof c->tri[i]);
        }
        for (uint32_t i = 0; i < ntri; i++)
            for (int k = 0; k < 3; k++) to[c->tri[i][k]] = 0;
        for (uint32_t i = 0; i < c->nn; i++)
            if (to[i] != UINT32_MAX) {
                to[i] = nn;
                c->vert[nn] = c->vert[i];
                c->wt[nn++] = c->wt[i];
            }
        for (uint32_t e = 0; e < ne; e++) { c->edge[e][0] = to[c->edge[e][0]]; c->edge[e][1] = to[c->edge[e][1]]; }
        for (uint32_t i = 0; i < ntri; i++)
            for (int k = 0; k < 3; k++) c->tri[i][k] = to[c->tri[i][k]];
        for (uint32_t v = 0; v < nv; v++)
            if (c->of_vertex[v] >= 0)
                c->of_vertex[v] = to[c->of_vertex[v]] == UINT32_MAX ? -1 : (int32_t)to[c->of_vertex[v]];
        c->nn = nn; c->ne = ne; c->nt = ntri; c->nshirt = nshirt;
        free(to);
        if (!nn) goto done;
    }
    if (!build_colliders(c, m)) goto done;
    /* estado de la simulacion */
#define A(f) c->f = calloc(c->nn, sizeof *c->f)
    A(q); A(qv); A(t); A(vel); A(acc); A(x); A(n); A(push); A(old); A(cnt); A(off); A(from);
#undef A
    c->nlin = calloc((size_t)c->nn * 9u, sizeof *c->nlin);
    c->len = calloc(c->ne ? c->ne : 1, sizeof *c->len);
    if (c->ncv) {
        c->cp = calloc(c->ncv, sizeof *c->cp);
        c->cws = malloc(c->ncv * sizeof *c->cws);
        c->tn = calloc(c->nct, sizeof *c->tn);
        c->td = calloc(c->nct, sizeof *c->td);
        c->tlo = calloc(c->nct, sizeof *c->tlo);
        c->thi = calloc(c->nct, sizeof *c->thi);
        c->ghead = malloc(COL_GRID * sizeof *c->ghead);
    }
    if (!c->q || !c->qv || !c->t || !c->vel || !c->acc || !c->x || !c->n || !c->push || !c->old ||
        !c->cnt || !c->off || !c->len || !c->from || !c->nlin ||
        (c->ncv && (!c->cp || !c->cws || !c->tn || !c->td || !c->tlo || !c->thi || !c->ghead)))
        goto done;
    if (c->ghead) for (uint32_t i = 0; i < COL_GRID; i++) c->ghead[i] = -1;
    /* Asentar la tela en la postura de reposo (identidad) al cargar la malla: el primer paso
     * en escena ya parte del equilibrio en vez de gastar 60 subpasos en un cuadro. */
    {
        float *id = calloc((size_t)c->nbones * 16u, sizeof *id);
        if (!id) goto done;
        for (uint32_t b = 0; b < c->nbones; b++) {
            id[16u * b] = id[16u * b + 5u] = id[16u * b + 10u] = id[16u * b + 15u] = 1.0f;
        }
        cloth_rest_init(c, id);
        free(id);
    }
    ok = 1;
done:
    free(weld); free(rep); free(par); free(node); free(all); free(cat); free(sumy); free(wt); free(num); free(mark);
    if (!ok) { p11m_cloth_free(c); return NULL; }
    return c;
}

uint32_t p11m_cloth_nv(const p11m_cloth *c) { return c ? c->nv : 0; }
uint32_t p11m_cloth_nodes(const p11m_cloth *c) { return c ? c->nn : 0; }
const float *p11m_cloth_base_pos(const p11m_cloth *c) { return c ? c->pos : NULL; }
const int32_t *p11m_cloth_node_of(const p11m_cloth *c) { return c ? c->of_vertex : NULL; }
const float *p11m_cloth_offsets(const p11m_cloth *c) { return c ? &c->off[0][0] : NULL; }
const float *p11m_cloth_q(const p11m_cloth *c) { return c ? &c->q[0][0] : NULL; }
const float *p11m_cloth_node_wt(const p11m_cloth *c) { return c ? c->wt : NULL; }
uint32_t p11m_cloth_node_vertex(const p11m_cloth *c, uint32_t i) { return i < c->nn ? c->vert[i] : 0; }
float p11m_cloth_unit(const p11m_cloth *c) { return c ? c->unit : 0.0f; }
void p11m_cloth_colliders(const p11m_cloth *c, uint32_t *nv, uint32_t *nt) {
    if (nv) *nv = c ? c->ncv : 0;
    if (nt) *nt = c ? c->nct : 0;
}

/* ---- simulacion ------------------------------------------------------------ */

static inline float col_dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
static void col_cross3(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}
/* Saca p (mundo) fuera de los triangulos de piel cercanos; usa la normal y la caja ya
 * calculadas en collide_update. */
static void collide_project(const p11m_cloth *c, float p[3]) {
    if (!c->nct || !c->gn || !c->ghead) return;
    const float inv = 1.0f / COL_CELL;
    const int cx = (int)floorf(p[0] * inv), cy = (int)floorf(p[1] * inv), cz = (int)floorf(p[2] * inv);
    const uint32_t h = (((uint32_t)cx * 73856093u) ^ ((uint32_t)cy * 19349663u) ^
                        ((uint32_t)cz * 83492791u)) & (COL_GRID - 1u);
    for (int32_t e = c->ghead[h]; e >= 0; e = c->gnext[e]) {
        const uint32_t t = (uint32_t)c->gtri[e];
        const float *lo = c->tlo[t], *hi = c->thi[t];
        if (p[0] < lo[0] - COL_MARGIN || p[0] > hi[0] + COL_MARGIN ||
            p[1] < lo[1] - COL_MARGIN || p[1] > hi[1] + COL_MARGIN ||
            p[2] < lo[2] - COL_MARGIN || p[2] > hi[2] + COL_MARGIN) continue;
        const float *n = c->tn[t];
        const float sd = p[0] * n[0] + p[1] * n[1] + p[2] * n[2] + c->td[t];
        if (sd >= COL_MARGIN) continue;
        const uint32_t *tri = c->ct[t];
        const float *a = c->cp[tri[0]], *b = c->cp[tri[1]], *d = c->cp[tri[2]];
        float pr[3] = { p[0] - n[0] * sd, p[1] - n[1] * sd, p[2] - n[2] * sd };
        const float ea[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        const float eb[3] = { d[0] - b[0], d[1] - b[1], d[2] - b[2] };
        const float ec[3] = { a[0] - d[0], a[1] - d[1], a[2] - d[2] };
        const float qa[3] = { pr[0] - a[0], pr[1] - a[1], pr[2] - a[2] };
        const float qb[3] = { pr[0] - b[0], pr[1] - b[1], pr[2] - b[2] };
        const float qc[3] = { pr[0] - d[0], pr[1] - d[1], pr[2] - d[2] };
        float ca[3], cb[3], cc[3];
        col_cross3(ea, qa, ca); col_cross3(eb, qb, cb); col_cross3(ec, qc, cc);
        const float sgn = (float)(c->ct_sign[t] * c->cws[tri[0]]);
        if (sgn * col_dot3(ca, n) >= 0.0f && sgn * col_dot3(cb, n) >= 0.0f &&
            sgn * col_dot3(cc, n) >= 0.0f) {
            const float push = COL_MARGIN - sd;
            p[0] += n[0] * push; p[1] += n[1] * push; p[2] += n[2] * push;
            continue;
        }
        const float *vs[3] = { a, b, d };
        float best[3] = { 0, 0, 0 }, bd2 = INFINITY;
        for (int k = 0; k < 3; k++) {
            const float *v0 = vs[k], *v1 = vs[(k + 1) % 3];
            float ed[3] = { v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2] };
            const float ll = col_dot3(ed, ed);
            float u = 0;
            if (ll > 1e-12f) {
                const float ap[3] = { p[0] - v0[0], p[1] - v0[1], p[2] - v0[2] };
                u = col_dot3(ap, ed) / ll;
                if (u < 0) u = 0; else if (u > 1) u = 1;
            }
            float cp[3] = { v0[0] + ed[0] * u, v0[1] + ed[1] * u, v0[2] + ed[2] * u };
            const float dp[3] = { p[0] - cp[0], p[1] - cp[1], p[2] - cp[2] };
            const float d2 = col_dot3(dp, dp);
            if (d2 < bd2) { bd2 = d2; best[0] = cp[0]; best[1] = cp[1]; best[2] = cp[2]; }
        }
        if (bd2 < COL_MARGIN * COL_MARGIN) {
            const float dist = sqrtf(bd2);
            if (dist > 1e-6f) {
                const float k = (COL_MARGIN - dist) / dist;
                p[0] += (p[0] - best[0]) * k;
                p[1] += (p[1] - best[1]) * k;
                p[2] += (p[2] - best[2]) * k;
            } else {
                p[0] = best[0] + n[0] * COL_MARGIN;
                p[1] = best[1] + n[1] * COL_MARGIN;
                p[2] = best[2] + n[2] * COL_MARGIN;
            }
        }
    }
}

static void substep(p11m_cloth *c, const float (*x0)[3], const float (*acc)[3], const cloth_env *e) {
    memset(c->n, 0, c->nn * sizeof *c->n);
    for (uint32_t i = 0; i < c->nt; i++) {
        const uint32_t a = c->tri[i][0], b = c->tri[i][1], d = c->tri[i][2];
        float u[3], v[3];
        for (int k = 0; k < 3; k++) { u[k] = x0[b][k] - x0[a][k]; v[k] = x0[d][k] - x0[a][k]; }
        const float n[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
        for (int k = 0; k < 3; k++) { c->n[a][k] += e->winding * n[k]; c->n[b][k] += e->winding * n[k]; c->n[d][k] += e->winding * n[k]; }
    }
    for (uint32_t i = 0; i < c->nn; i++) {
        const float l = sqrtf(c->n[i][0] * c->n[i][0] + c->n[i][1] * c->n[i][1] + c->n[i][2] * c->n[i][2]);
        for (int k = 0; k < 3; k++) c->n[i][k] /= l > 1e-9f ? l : 1e-9f;
    }
    for (uint32_t j = 0; j < c->ne; j++) {
        const uint32_t a = c->edge[j][0], b = c->edge[j][1];
        float d = 0;
        for (int k = 0; k < 3; k++) d += (x0[a][k] - x0[b][k]) * (x0[a][k] - x0[b][k]);
        c->len[j] = sqrtf(d);
    }
    const float h = e->h, S = e->unit;
    const float run = e->speed / (4 * S) < 1 ? e->speed / (4 * S) : 1;
    for (uint32_t i = 0; i < c->nn; i++) {
        memcpy(c->old[i], c->q[i], sizeof c->old[i]);
        const float wt = c->wt[i];
        if (wt <= 0.02f) continue;
        const float *p0 = c->pos + 3u * (size_t)c->vert[i], *n = c->n[i];
        const tela_pr pr = parametros(p0[1]);
        const float om = 2 * PI * pr.hz;
        /* sin inercia en las perneras: las metia a traves de la pierna */
        const float inercia = p0[1] < PERNERA_Y ? 0.0f : pr.inertia;
        const float na = n[0] * e->air[0] + n[1] * e->air[1] + n[2] * e->air[2];
        const float buzz = 0.25f * fabsf(na) * sinf(e->fase_aire + p0[0] * 0.06f + p0[2] * 0.09f);
        const float flap = sinf(e->fase_aleteo + p0[1] * 0.045f + p0[0] * 0.05f) * run;
        for (int k = 0; k < 3; k++) {
            const float press = na * n[k] * 3.0f + e->up[k] * (buzz + flap * 1.6f * S - 9.81f * S * pr.grav) +
                                n[k] * (flap > 0 ? flap : 0) * 2.2f * S;
            c->qv[i][k] += h * (-acc[i][k] * inercia * wt + press * wt - om * om * c->q[i][k] -
                                2 * pr.zeta * om * c->qv[i][k]);
            c->q[i][k] += h * c->qv[i][k];
        }
    }
    for (int it = 0; it < 4; it++) {
        memset(c->push, 0, c->nn * sizeof *c->push);
        memset(c->cnt, 0, c->nn * sizeof *c->cnt);
        for (uint32_t j = 0; j < c->ne; j++) {
            const uint32_t a = c->edge[j][0], b = c->edge[j][1];
            float d[3], l = 0;
            for (int k = 0; k < 3; k++) { d[k] = x0[b][k] + c->q[b][k] - x0[a][k] - c->q[a][k]; l += d[k] * d[k]; }
            l = sqrtf(l);
            const float f = (l - c->len[j]) / (l > 1e-9f ? l : 1e-9f) * 0.5f * 0.45f;
            for (int k = 0; k < 3; k++) { c->push[a][k] += d[k] * f; c->push[b][k] -= d[k] * f; }
            c->cnt[a]++; c->cnt[b]++;
        }
        for (uint32_t i = 0; i < c->nn; i++) {
            float *q = c->q[i];
            const float *n = c->n[i];
            if (c->wt[i] > 0.02f)
                for (int k = 0; k < 3; k++) q[k] += 1.5f * c->push[i][k] / (c->cnt[i] > 1 ? c->cnt[i] : 1);
            const float in = q[0] * n[0] + q[1] * n[1] + q[2] * n[2];
            if (in < 0) for (int k = 0; k < 3; k++) q[k] -= in * n[k];
            const float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]), lim = parametros(c->pos[3u * (size_t)c->vert[i] + 1u]).range * S * c->wt[i];
            if (l > lim) for (int k = 0; k < 3; k++) q[k] *= lim / (l > 1e-9f ? l : 1e-9f);
        }
    }
    if (c->nct && c->gn) {
        for (uint32_t i = 0; i < c->nn; i++) {
            if (c->wt[i] <= 0.02f) continue;
            float *q = c->q[i];
            float pw[3] = { x0[i][0] + q[0], x0[i][1] + q[1], x0[i][2] + q[2] };
            collide_project(c, pw);
            for (int k = 0; k < 3; k++) q[k] = pw[k] - x0[i][k];
        }
    }
    for (uint32_t i = 0; i < c->nn; i++)
        if (c->wt[i] > 0.02f)
            for (int k = 0; k < 3; k++) c->qv[i][k] = (c->q[i][k] - c->old[i][k]) / h;
}

/* posicion de mundo y parte lineal (column-major) de la mezcla de huesos. Mismo orden y
 * mismas operaciones float que el port original: suma w*pose en orden k=0..3 y divide por la
 * suma. Atajo exacto para un solo hueso con peso 4096: multiplicar y dividir por 4096 es
 * exacto en binario, asi que la matriz es directamente la del hueso. */
static inline void skin(const p11m_cloth *c, const float *pose, uint32_t vi, float out[3], float lin[9]) {
    const uint8_t *jb = c->sb + 4u * (size_t)vi;
    const float *jw = c->sw + 4u * (size_t)vi;
    const int n = c->sn[vi];
    float M[12];
    if (n == 1 && jw[0] == 4096.0f) {
        const float *P = pose + 16u * (size_t)jb[0];
        M[0] = P[0]; M[1] = P[1]; M[2] = P[2];
        M[3] = P[4]; M[4] = P[5]; M[5] = P[6];
        M[6] = P[8]; M[7] = P[9]; M[8] = P[10];
        M[9] = P[12]; M[10] = P[13]; M[11] = P[14];
    } else {
        for (int q = 0; q < 12; q++) M[q] = 0;
        for (int k = 0; k < n; k++) {
            const float w = jw[k];
            const float *P = pose + 16u * (size_t)jb[k];
            M[0] += w * P[0]; M[1] += w * P[1]; M[2] += w * P[2];
            M[3] += w * P[4]; M[4] += w * P[5]; M[5] += w * P[6];
            M[6] += w * P[8]; M[7] += w * P[9]; M[8] += w * P[10];
            M[9] += w * P[12]; M[10] += w * P[13]; M[11] += w * P[14];
        }
        const float sum = c->wsum[vi];
        if (sum > 0)
            for (int q = 0; q < 12; q++) M[q] /= sum;
    }
    const float *p = c->pos + 3u * (size_t)vi;
    const float x = p[0], y = p[1], z = p[2];
    out[0] = M[0] * x + M[3] * y + M[6] * z + M[9];
    out[1] = M[1] * x + M[4] * y + M[7] * z + M[10];
    out[2] = M[2] * x + M[5] * y + M[8] * z + M[11];
    for (int q = 0; q < 9; q++) lin[q] = M[q];
}

/* d_reposo = lin^-1 * d_mundo (inversa exacta por cofactores) */
static int unskin(const float a[9], const float d[3], float out[3]) {
    const float c0[3] = { a[4] * a[8] - a[5] * a[7], a[5] * a[6] - a[3] * a[8], a[3] * a[7] - a[4] * a[6] };
    const float c1[3] = { a[7] * a[2] - a[8] * a[1], a[8] * a[0] - a[6] * a[2], a[6] * a[1] - a[7] * a[0] };
    const float c2[3] = { a[1] * a[5] - a[2] * a[4], a[2] * a[3] - a[0] * a[5], a[0] * a[4] - a[1] * a[3] };
    const float det = a[0] * c0[0] + a[1] * c0[1] + a[2] * c0[2];
    if (fabsf(det) < 1e-12f) return 0;
    out[0] = (c0[0] * d[0] + c0[1] * d[1] + c0[2] * d[2]) / det;
    out[1] = (c1[0] * d[0] + c1[1] * d[1] + c1[2] * d[2]) / det;
    out[2] = (c2[0] * d[0] + c2[1] * d[1] + c2[2] * d[2]) / det;
    return 1;
}

static void collide_update(p11m_cloth *c, const float *pose) {
    if (!c->nct || !c->cp || !c->ghead) return;
    for (uint32_t i = 0; i < c->ncv; i++) {
        float lin[9];
        skin(c, pose, c->cv[i], c->cp[i], lin);
        const float det = lin[0] * (lin[4] * lin[8] - lin[5] * lin[7]) -
                          lin[3] * (lin[1] * lin[8] - lin[2] * lin[7]) +
                          lin[6] * (lin[1] * lin[5] - lin[2] * lin[4]);
        c->cws[i] = det < 0.0f ? -1 : 1;
    }
    for (uint32_t i = 0; i < COL_GRID; i++) c->ghead[i] = -1;
    c->gn = 0;
    for (uint32_t t = 0; t < c->nct; t++) {
        const uint32_t *tr = c->ct[t];
        const float *a = c->cp[tr[0]], *b = c->cp[tr[1]], *d = c->cp[tr[2]];
        float lo[3], hi[3];
        int ok = 1;
        for (int k = 0; k < 3; k++) {
            lo[k] = fminf(fminf(a[k], b[k]), d[k]);
            hi[k] = fmaxf(fmaxf(a[k], b[k]), d[k]);
            c->tlo[t][k] = lo[k]; c->thi[t][k] = hi[k];
            if (!isfinite(lo[k]) || !isfinite(hi[k])) { ok = 0; break; }
        }
        if (!ok) continue;
        float e0[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        float e1[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
        float n[3];
        col_cross3(e0, e1, n);
        const float nl = sqrtf(col_dot3(n, n));
        if (nl < 1e-9f) continue;
        const float sg = (float)(c->ct_sign[t] * c->cws[tr[0]]);
        n[0] *= sg / nl; n[1] *= sg / nl; n[2] *= sg / nl;
        c->tn[t][0] = n[0]; c->tn[t][1] = n[1]; c->tn[t][2] = n[2];
        c->td[t] = -(a[0] * n[0] + a[1] * n[1] + a[2] * n[2]);
        for (int k = 0; k < 3; k++) { lo[k] -= COL_MARGIN; hi[k] += COL_MARGIN; }
        int x0 = (int)floorf(lo[0] / COL_CELL), x1 = (int)floorf(hi[0] / COL_CELL);
        int y0 = (int)floorf(lo[1] / COL_CELL), y1 = (int)floorf(hi[1] / COL_CELL);
        int z0 = (int)floorf(lo[2] / COL_CELL), z1 = (int)floorf(hi[2] / COL_CELL);
        if ((x1 - x0) > 64 || (y1 - y0) > 64 || (z1 - z0) > 64) continue;
        for (int z = z0; z <= z1; z++)
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++) {
                    if (c->gn == c->gcap) {
                        const uint32_t nc = c->gcap ? c->gcap * 2u : 2048u;
                        int32_t *qt = (int32_t *)realloc(c->gtri, (size_t)nc * sizeof *qt);
                        if (!qt) return;
                        c->gtri = qt;
                        int32_t *qn = (int32_t *)realloc(c->gnext, (size_t)nc * sizeof *qn);
                        if (!qn) return;
                        c->gnext = qn;
                        c->gcap = nc;
                    }
                    const uint32_t h = (((uint32_t)x * 73856093u) ^ ((uint32_t)y * 19349663u) ^
                                        ((uint32_t)z * 83492791u)) & (COL_GRID - 1u);
                    const uint32_t at = c->gn++;
                    c->gtri[at] = (int32_t)t;
                    c->gnext[at] = c->ghead[h];
                    c->ghead[h] = (int32_t)at;
                }
    }
}

/* Tras un corte la tela aparece ya caida por su peso: parte del equilibrio muelle-gravedad
 * y lo ajusta a las aristas y al cuerpo sin velocidad (mismo calculo que PES 6; gravedad
 * hacia -Y porque el mundo de P11VK es Y arriba). */
static void settle(p11m_cloth *c, float unit, float winding) {
    for (uint32_t i = 0; i < c->nn; i++) {
        const tela_pr pr = parametros(c->pos[3u * (size_t)c->vert[i] + 1u]);
        const float om = 2 * PI * pr.hz;
        if (c->wt[i] > 0.02f) c->q[i][1] = -9.81f * pr.grav * unit * c->wt[i] / (om * om);
    }
    const cloth_env e = { .h = 1.0f / SUB_HZ, .unit = unit, .winding = winding, .up = { 0, 1, 0 } };
    memset(c->acc, 0, c->nn * sizeof *c->acc);
    for (int j = 0; j < SETTLE_STEPS; j++) {
        substep(c, (const float (*)[3])c->t, (const float (*)[3])c->acc, &e);
        for (uint32_t i = 0; i < c->nn; i++)
            for (int k = 0; k < 3; k++) c->qv[i][k] *= 0.85f;
    }
}

/* Estado inicial ya asentado en postura de reposo: mismas formulas de settle() que el
 * reinicio de PES 6, pero hechas al construir la malla y no en el primer cuadro dibujado. */
static void cloth_rest_init(p11m_cloth *c, const float *pose) {
    for (uint32_t i = 0; i < c->nn; i++) {
        const float *p = c->pos + 3u * (size_t)c->vert[i];
        for (int k = 0; k < 3; k++) c->t[i][k] = c->x[i][k] = c->from[i][k] = p[k];
    }
    c->unit = UNITS_PER_M;
    c->winding = 1.0f;
    c->live = 1;
    collide_update(c, pose);
    settle(c, c->unit, c->winding);
    for (uint32_t i = 0; i < c->nn; i++) {
        if (c->wt[i] > 0.02f) memcpy(c->off[i], c->q[i], sizeof c->off[i]);
        else memset(c->off[i], 0, sizeof c->off[i]);
    }
    c->primed = 1;
}

static double cl_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

void p11m_cloth_seguido(p11m_cloth *c, int seguido) { c->seguido = seguido; }
void p11m_cloth_puede_asentar(p11m_cloth *c, int puede) { c->aplaza = !puede; }

int p11m_cloth_preparar(p11m_cloth *c, const float *pose, uint64_t vblank, p11m_cloth_plan *plan) {
    memset(plan, 0, sizeof *plan);
    if (!c || !pose || !c->nn) return 0;
    if (c->live && vblank == c->seen) return 0;
    const int cl_time = getenv("PES11_CLOTH_TIME") != NULL;
    const double t0 = cl_time ? cl_ms() : 0.0;
    /* La pose vive en memoria mapeada de Vulkan: leerla en cada skin es muy lento. Copia
     * unica a memoria normal (1.2 KB para 19 huesos) y se usa el resto del paso. */
    float local_pose[64 * 16];
    float *heap_pose = NULL;
    const float *pm = pose;
    if (c->nbones <= 64) {
        memcpy(local_pose, pose, (size_t)c->nbones * 16u * sizeof(float));
        pm = local_pose;
    } else if ((heap_pose = malloc((size_t)c->nbones * 16u * sizeof(float))) != NULL) {
        memcpy(heap_pose, pose, (size_t)c->nbones * 16u * sizeof(float));
        pm = heap_pose;
    }
    /* corte = el jugador dejo de dibujarse; una pausa (pose igual) no lo es. Un cuadro lento no es
     * un corte: si se dibujo en el cuadro anterior no se reinicia, pasen los vblanks que pasen
     * (reiniciar asienta 60 subpasos, alarga el cuadro y volvia a reiniciar el siguiente). */
    int reset = !c->live || c->pendiente || (!c->seguido && vblank - c->seen > MAX_CATCHUP), moved = 0;
    c->seguido = 0;
    uint64_t passed = c->live ? vblank - c->vblank : 0;
    if (c->primed) { reset = 0; passed = 1; moved = 1; }   /* ya asentada al cargar */
    float unit = 0, winding = 1;
    for (uint32_t i = 0; i < c->nn; i++) {
        float tg[3], lin_tmp[9];
        float *lin = (c->wt[i] > 0.02f || i == 0) ? c->nlin + 9u * i : lin_tmp;
        skin(c, pm, c->vert[i], tg, lin);
        if (i == 0) {
            unit = UNITS_PER_M * sqrtf(lin[0] * lin[0] + lin[1] * lin[1] + lin[2] * lin[2]);
            const float det = lin[0] * (lin[4] * lin[8] - lin[5] * lin[7]) - lin[3] * (lin[1] * lin[8] - lin[2] * lin[7]) +
                              lin[6] * (lin[1] * lin[5] - lin[2] * lin[4]);
            winding = det < 0 ? -1.0f : 1.0f;
        }
        float d2 = 0;
        for (int k = 0; k < 3; k++) d2 += (tg[k] - c->t[i][k]) * (tg[k] - c->t[i][k]);
        if (c->live && d2 > TELEPORT_M * TELEPORT_M * unit * unit) reset = 1;
        if (d2 > STILL_M * STILL_M * unit * unit) moved = 1;
        memcpy(c->x[i], tg, sizeof tg);
    }
    c->seen = vblank;
    c->unit = unit; c->winding = winding;
    /* sin turno: conserva la forma que tenia (va en coordenadas de reposo y sigue al cuerpo) y
     * asienta en un cuadro posterior, con el mismo calculo */
    const int aplazado = reset && c->live && c->aplaza;
    c->aplaza = 0;
    c->pendiente = aplazado;
    if (aplazado) { free(heap_pose); return 0; }
    if (!reset && !moved) { free(heap_pose); return 0; }
    plan->cargar = c->primed || reset;
    c->primed = 0;
    if (passed > MAX_CATCHUP) { passed = 2; c->moving = 0; }
    c->vblank = vblank;
    c->live = 1;
    const double t1 = cl_time ? cl_ms() : 0.0;
    collide_update(c, pm);
    const double t2 = cl_time ? cl_ms() : 0.0;
    if (reset) {
        memcpy(c->t, c->x, c->nn * sizeof *c->t);
        memcpy(c->from, c->x, c->nn * sizeof *c->from);
        memset(c->acc, 0, c->nn * sizeof *c->acc);
        c->moving = 0;
        c->time = (double)vblank / 60.0;
        memset(c->q, 0, c->nn * sizeof *c->q);
        memset(c->qv, 0, c->nn * sizeof *c->qv);
        for (uint32_t i = 0; i < c->nn; i++) {          /* partida de settle() */
            const tela_pr pr = parametros(c->pos[3u * (size_t)c->vert[i] + 1u]);
            const float om = 2 * PI * pr.hz;
            if (c->wt[i] > 0.02f) c->q[i][1] = -9.81f * pr.grav * unit * c->wt[i] / (om * om);
        }
        plan->asentar = 1; plan->pasos = SETTLE_STEPS; plan->h = 1.0f / SUB_HZ;
    } else {
        const float dt = (float)passed / 60.0f;
        float mean[3] = {0, 0, 0};
        for (uint32_t i = 0; i < c->nn; i++)
            for (int k = 0; k < 3; k++) {
                const float v = (c->x[i][k] - c->t[i][k]) / dt;
                c->acc[i][k] = c->moving ? (v - c->vel[i][k]) / dt : 0;
                c->vel[i][k] = v;
                mean[k] += v / (float)c->nn;
            }
        c->moving = 1;
        int steps = (int)(dt * SUB_HZ + 0.5f);
        if (steps < 1) steps = 1;
        if (steps > P11M_CLOTH_PASOS) steps = P11M_CLOTH_PASOS;
        const float h = dt / (float)steps;
        plan->pasos = steps; plan->h = h;
        plan->speed = sqrtf(mean[0] * mean[0] + mean[2] * mean[2]);
        for (int k = 0; k < 3; k++) plan->air[k] = -mean[k];
        memcpy(c->from, c->t, c->nn * sizeof *c->from);
        memcpy(c->t, c->x, c->nn * sizeof *c->t);
        for (int j = 0; j < steps; j++) {      /* fases ya reducidas: el seno de la GPU pierde precision lejos */
            c->time += h;
            const float t = (float)fmod(c->time, 3600.0);
            plan->fase_aire[j] = fmodf(17 * t, 2 * PI);
            plan->fase_aleteo[j] = fmodf(2 * PI * 3.2f * t, 2 * PI);
        }
    }
    plan->unit = unit; plan->winding = winding;
    if (cl_time) fprintf(stderr, "[cloth_t] prep=%.3f coll=%.3f ms\n", t1 - t0, t2 - t1);
    free(heap_pose);
    return 1;
}

void p11m_cloth_ejecutar(p11m_cloth *c, const p11m_cloth_plan *p) {
    float (*at)[3] = p->pasos && !p->asentar ? malloc(c->nn * sizeof *at) : NULL;
    if (p->asentar) settle(c, p->unit, p->winding);
    for (int j = 1; at && j <= p->pasos; j++) {
        const float f = (float)j / (float)p->pasos;
        for (uint32_t i = 0; i < c->nn; i++)
            for (int k = 0; k < 3; k++) at[i][k] = c->from[i][k] + (c->t[i][k] - c->from[i][k]) * f;
        const cloth_env e = { .h = p->h, .unit = p->unit, .speed = p->speed, .winding = p->winding,
                              .up = { 0, 1, 0 }, .air = { p->air[0], p->air[1], p->air[2] },
                              .fase_aire = p->fase_aire[j - 1], .fase_aleteo = p->fase_aleteo[j - 1] };
        substep(c, (const float (*)[3])at, (const float (*)[3])c->acc, &e);
    }
    free(at);
    for (uint32_t i = 0; i < c->nn; i++) {
        if (c->wt[i] <= 0.02f) { memset(c->off[i], 0, sizeof c->off[i]); continue; }
        if (!unskin(c->nlin + 9u * i, c->q[i], c->off[i])) memset(c->off[i], 0, sizeof c->off[i]);
    }
}

int p11m_cloth_step(p11m_cloth *c, const float *pose, uint64_t vblank) {
    p11m_cloth_plan plan;
    if (!p11m_cloth_preparar(c, pose, vblank, &plan)) return 0;
    p11m_cloth_ejecutar(c, &plan);
    return 1;
}

void p11m_cloth_ver(const p11m_cloth *c, p11m_cloth_vista *v) {
    memset(v, 0, sizeof *v);
    v->nn = c->nn; v->ne = c->ne; v->nt = c->nt; v->ncv = c->ncv; v->nct = c->nct;
    v->gn = c->gn; v->ngrid = COL_GRID;
    v->pos = c->pos; v->vert = c->vert; v->wt = c->wt; v->nlin = c->nlin;
    v->tri = &c->tri[0][0]; v->edge = &c->edge[0][0];
    v->desde = &c->from[0][0]; v->hasta = &c->t[0][0]; v->acc = &c->acc[0][0];
    v->q = &c->q[0][0]; v->qv = &c->qv[0][0];
    v->cp = c->cp ? &c->cp[0][0] : NULL;
    v->tn = c->tn ? &c->tn[0][0] : NULL; v->td = c->td;
    v->tlo = c->tlo ? &c->tlo[0][0] : NULL; v->thi = c->thi ? &c->thi[0][0] : NULL;
    v->ct = c->ct ? &c->ct[0][0] : NULL;
    v->ct_sign = c->ct_sign; v->cws = c->cws;
    v->ghead = c->ghead; v->gtri = c->gtri; v->gnext = c->gnext;
}

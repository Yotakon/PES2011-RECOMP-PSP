/* Fisica de camiseta y pantaloneta del cuerpo PS2 en partido (runtime/render/cloth.c, la de P11VK).
 * Se incluye desde ge_cuerpo.c. PES11_TELA=1.
 *
 * Plantilla: las piezas de piel (0x65) y de camiseta/pantaloneta (cat 0) que dibuja un jugador,
 * como p11m subdividido. Instancia: el estado de la tela de un jugador (nodo del juego) con una
 * plantilla. Los desplazamientos son en reposo (bind): se suman al vertice antes de mezclar huesos.
 * El mundo del juego tiene -Y hacia arriba: a la simulacion se le pasa girado 180 grados en X.
 * La simulacion va en la GPU (ge_tela_vk.h); en la CPU si no puede. */
#include "../render/cloth.c"

enum { TL_PLANTILLAS = 64, TL_INSTANCIAS = 96, TL_SECCIONES = 48 };
typedef struct {
    uint64_t clave;
    p11m_model m;
    p11m_section sec[TL_SECCIONES];
    int n, pieza[TL_SECCIONES], nueva[TL_SECCIONES];  /* pieza original y su version subdividida (-1) */
    uint32_t *mv[TL_SECCIONES];                       /* vertice del modelo de cada vertice de `nueva` */
} tl_plantilla;
static struct {
    int on, npl;
    tl_plantilla *pl;
    struct { uint32_t nodo; int pl; uint64_t uso, flip; p11m_cloth *c; } in[TL_INSTANCIAS];
    /* jugador que se esta dibujando */
    const tl_plantilla *actual;
    const p11m_cloth *c;
} TL;

static int tl_es_tela(const cp_pieza *p) { return (((p->nodo == 0x68 || p->nodo == 0) && p->cat == 0) || (p->nodo == 0x68 && p->cat == 8)) && !p->d; }

static int tl_crear(tl_plantilla *t) {
    uint32_t total = 0;
    for (int s = 0; s < t->n; s++) total += CP.p[t->pieza[s]].nverts;
    p11m_model *m = &t->m;
    m->vfmt = 1; m->nbones = 19; m->sec = t->sec; m->nsec = (uint32_t)t->n;
    m->pos = malloc((size_t)total * 3 * sizeof *m->pos);
    m->nrm = malloc((size_t)total * 3 * sizeof *m->nrm);
    m->uv = malloc((size_t)total * 2 * sizeof *m->uv);
    m->joints = malloc((size_t)total * 4);
    m->weights = malloc((size_t)total * 4 * sizeof *m->weights);
    m->idx = malloc((size_t)total * sizeof *m->idx);
    const cp_vert **orig = malloc((size_t)total * sizeof *orig);
    if (!m->pos || !m->nrm || !m->uv || !m->joints || !m->weights || !m->idx || !orig) return 0;
    uint32_t nv = 0, ni = 0;
    for (int s = 0; s < t->n; s++) {
        const cp_pieza *p = &CP.p[t->pieza[s]];
        p11m_section *sec = &t->sec[s];
        sec->slot = p->nodo; sec->chunk = p->cat;
        sec->first_index = ni; sec->first_vertex = nv;
        for (uint32_t k = 0; k < p->nverts; k++) {
            const cp_vert *v = &p->v[k];
            uint32_t q = sec->first_vertex;
            while (q < nv && memcmp(orig[q], v, sizeof *v)) q++;
            if (q == nv) {
                orig[nv] = v;
                memcpy(m->pos + nv * 3, v->p, 12);
                memcpy(m->nrm + nv * 3, v->n, 12);
                memcpy(m->uv + nv * 2, v->uv, 8);
                int suma = 0, mayor = 0;
                for (int j = 0; j < 4; j++) {
                    m->joints[nv * 4 + j] = v->j[j];
                    m->weights[nv * 4 + j] = (uint16_t)(v->w[j] * 4096.0f + 0.5f);
                    suma += m->weights[nv * 4 + j];
                    if (v->w[j] > v->w[mayor]) mayor = j;
                }
                m->weights[nv * 4 + mayor] = (uint16_t)(m->weights[nv * 4 + mayor] + 4096 - suma);
                nv++;
            }
            m->idx[ni++] = q;
        }
        sec->index_count = ni - sec->first_index;
        sec->vertex_count = nv - sec->first_vertex;
    }
    m->nv = nv; m->nt = ni / 3;
    const uint32_t originales = nv;
    int ok = p11m_cloth_subdivide(m);
    for (int s = 0; ok && s < t->n; s++) {
        t->nueva[s] = -1;
        const p11m_section *sec = &t->sec[s];
        const cp_pieza *p = &CP.p[t->pieza[s]];
        if (!tl_es_tela(p) || !cloth_section(m, sec) || CP.npiezas == CP_MAX) continue;
        cp_pieza n = *p;
        n.nverts = sec->index_count;
        n.v = calloc(n.nverts, sizeof *n.v);
        t->mv[s] = malloc((size_t)n.nverts * sizeof *t->mv[s]);
        if (n.nverts > 30000 || !n.v || !t->mv[s]) return 0;
        for (uint32_t k = 0; k < n.nverts; k++) {
            const uint32_t q = m->idx[sec->first_index + k];
            t->mv[s][k] = q;
            if (q < originales) { n.v[k] = *orig[q]; continue; }   /* los de partida, sin cambios */
            cp_vert *v = &n.v[k];
            memcpy(v->p, m->pos + q * 3, 12);
            memcpy(v->n, m->nrm + q * 3, 12);
            memcpy(v->uv, m->uv + q * 2, 8);
            for (int j = 0; j < 4; j++) {
                v->j[j] = m->joints[q * 4 + j];
                v->w[j] = (float)m->weights[q * 4 + j] / 4096.0f;
            }
        }
        CP.p[CP.npiezas] = n;
        t->nueva[s] = (int)CP.npiezas++;
    }
    free(orig);
    return ok;
}

/* Avanza la tela del jugador en curso con las piezas que pidio (CP.quiero) y sus huesos. */
static void tl_jugador(uint32_t nodo) {
    GF_FASE(GF_TELA);
    TL.actual = NULL;
    if (!TL.on) { const char *e = getenv("PES11_TELA"); TL.on = e && *e == '1' ? 1 : -1; }
    if (TL.on < 0 || !nodo || !G.on || !pull_wanted() || xf_wanted() < 2) return;
    if (!TL.pl && !(TL.pl = calloc(TL_PLANTILLAS, sizeof *TL.pl))) return;
    int piezas[TL_SECCIONES], n = 0, tela = 0;
    uint64_t clave = 1469598103934665603ull;
    for (uint32_t i = 0; i < CP.npiezas && n < TL_SECCIONES; i++) {
        if (!CP.quiero[i] || !(CP.p[i].nodo == 0x65 || (CP.p[i].nodo == 0x71 && CP.p[i].cat == 11) || tl_es_tela(&CP.p[i]))) continue;
        piezas[n++] = (int)i;
        tela |= tl_es_tela(&CP.p[i]);
        clave = (clave ^ (i + 1)) * 1099511628211ull;
    }
    if (!tela) return;
    int k = 0;
    while (k < TL.npl && TL.pl[k].clave != clave) k++;
    if (k == TL.npl) {
        if (k == TL_PLANTILLAS) return;
        tl_plantilla *t = &TL.pl[TL.npl++];
        t->clave = clave; t->n = n;
        memcpy(t->pieza, piezas, (size_t)n * sizeof *piezas);
        if (!tl_crear(t)) t->n = 0;
    }
    if (!TL.pl[k].n) return;
    const uint64_t vb = psp_display_vblanks();
    int x = 0, libre = 0, nueva = 0;
    for (; x < TL_INSTANCIAS && !(TL.in[x].c && TL.in[x].nodo == nodo && TL.in[x].pl == k); x++)
        if (!TL.in[x].c || (TL.in[libre].c && TL.in[x].uso < TL.in[libre].uso)) libre = x;
    if (x == TL_INSTANCIAS) {
        x = libre;
        nueva = 1;
        TGV.nchk = 0;
        p11m_cloth_free(TL.in[x].c);
        TL.in[x].c = p11m_cloth_build(&TL.pl[k].m);
        TL.in[x].nodo = nodo; TL.in[x].pl = k;
        if (!TL.in[x].c) return;
        fprintf(stderr, "[tela] jugador %08x plantilla %d: %u nodos\n", nodo, k, p11m_cloth_nodes(TL.in[x].c));
    }
    TL.in[x].uso = vb;
    /* cuadros del juego (cambios de imagen), no vblanks; margen 2: el GE va en otro hilo */
    const uint64_t flip = psp_display_flips();
    const int seguido = !nueva && flip - TL.in[x].flip <= 2u;
    TL.in[x].flip = flip;
    float pose[19 * 16];
    memset(pose, 0, sizeof pose);
    for (int b = 0; b < 19; b++) {
        float *m = pose + b * 16;
        if (!(CP.hay_hueso >> b & 1)) { m[0] = m[5] = m[10] = m[15] = 1.0f; continue; }
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) m[c * 4 + r] = (r ? -1.0f : 1.0f) * CP.hueso[b][r * 4 + c];
        m[15] = 1.0f;
    }
    static const int traza = 1;
    static unsigned veces;
    if (traza && getenv("PES11_TELA_LOG") && !(veces++ % 500))
        fprintf(stderr, "[tela] vb %llu nodo %08x huesos %05x cabeza y=%.1f raiz (%.1f %.1f %.1f)\n",
                (unsigned long long)vb, nodo, CP.hay_hueso, CP.hueso[16][7], CP.hueso[0][3], CP.hueso[0][7], CP.hueso[0][11]);
    p11m_cloth_plan plan;
    const uint64_t c0 = tlc_on() ? gl_now() : 0;
    p11m_cloth_seguido(TL.in[x].c, seguido);
    /* un asentado (60 subpasos) por cuadro del juego: tras un corte no se juntan todos */
    static uint64_t asentado_en = ~0ull;
    p11m_cloth_puede_asentar(TL.in[x].c, flip != asentado_en);
    if (!p11m_cloth_preparar(TL.in[x].c, pose, flip, &plan)) plan.pasos = 0;
    if (plan.asentar) asentado_en = flip;
    GP.tela_jugadores++;
    if (plan.asentar) GP.tela_reinicios++;
    GP.tela_subpasos += (uint32_t)plan.pasos;
    const uint64_t c1 = tlc_on() ? gl_now() : 0;
    g_pull_tela_inst = x;
    cp_tela_gpu = tgv_paso(x, nueva, TL.in[x].c, &plan);
    const uint64_t c2 = tlc_on() ? gl_now() : 0;
    if (!cp_tela_gpu && plan.pasos) p11m_cloth_ejecutar(TL.in[x].c, &plan);
    if (tlc_on()) {
        TLC.prep += c1 - c0; TLC.paso += c2 - c1; TLC.cpu += gl_now() - c2;
        if (plan.asentar) TLC.asentados++; else if (plan.pasos) TLC.pasos++;
    }
    TL.actual = &TL.pl[k];
    TL.c = TL.in[x].c;
}

/* Pieza que se dibuja en lugar de `i` y, si tiene tela, el vertice del modelo de cada uno. */
static uint32_t tl_pieza(uint32_t i, const uint32_t **mv) {
    *mv = NULL;
    for (int s = 0; TL.actual && s < TL.actual->n; s++)
        if (TL.actual->pieza[s] == (int)i && TL.actual->nueva[s] >= 0) {
            *mv = TL.actual->mv[s];
            return (uint32_t)TL.actual->nueva[s];
        }
    return i;
}

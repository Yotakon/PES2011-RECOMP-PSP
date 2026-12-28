/* Cuerpo PS2 en lugar del cuerpo PSP (se incluye desde ge.c; solo con Vulkan y P11VK 3D).
 *
 * PES11_CUERPO_PS2=fichero.p11c (tools/cuerpo_ps2_pack.py). Cada primitiva de jugador se
 * reconoce por sus bytes de vertice. Si el paquete tiene la pieza PS2 de ese (nodo, categoria),
 * la primitiva PSP no se dibuja y se anotan sus matrices de hueso; al terminar el jugador se
 * dibujan las piezas PS2 de lo que el juego pidio, con la textura y las luces de esa primitiva.
 * Lo que el juego no dibuja para un jugador (manos del portero) no se anade. En el portero, de la
 * entrada del puno hacia la mano solo van guante y puno: la piel que queda entera dentro no se dibuja.
 * Las demas primitivas con pesos del jugador (dorsales, escudo, cabeza) van sobre el cuerpo: se
 * retienen y se dibujan, en su orden, despues de las piezas PS2. */

enum { CP_NFORMAS = 9, CP_MARCAS = 256, CP_MARCA = 0xC50000, CP_CLASES = 4, CP_MANO = 0x100, CP_RETEN = 256, CP_MAX = 512, CP_PAL = CP_MAX / 64, CP_MODELOS = 128 };
/* Los dorsales y escudos copian vertices de la superficie PSP; la camiseta PS2, con otra
 * triangulacion y otros pesos, sobresale de ella en algunas poses (medido en partido: el 99,7 %
 * de los puntos por debajo de 24 unidades de modelo, ~2,7 mm cada una). Se adelantan esto y no
 * escriben profundidad; los brazos y demas piezas se dibujan despues y los siguen tapando. */
#define CP_SOBRESALE 24.0f

typedef struct {
    uint32_t nodo, cat, vtype, vsize, nverts, nslots, mano;
    struct { uint32_t hueso; float inv[12]; } slot[8];   /* inv: 3x4 por filas */
} cp_trozo;
typedef struct { float uv[2], n[3], p[3]; uint8_t j[4]; float w[4]; } cp_vert;
_Static_assert(sizeof(cp_vert) == 52, "formato de vertice del paquete");
/* d: CP_NFORMAS x nverts x (dx, dy, dz) en manos y guantes deformables; NULL en el resto. */
typedef struct { uint32_t nodo, cat, clase, nverts; cp_vert *v; float *d; } cp_pieza;

/* Pesos de mano del juego (9 por mano), anotados al construir la lista y leidos al dibujarla:
 * la marca NOP de la lista lleva la ranura. */
static float cp_marcas[CP_MARCAS][2 * CP_NFORMAS];
typedef struct { uint64_t h; uint64_t mask[CP_PAL]; } cp_hash;

static struct {
    int state;                         /* 0 sin cargar, 1 activo, -1 apagado */
    uint32_t nmodelos, ntrozos, npiezas;
    /* por [modelo de cuerpo][trozo]: posicion en su orden de dibujo (-1 = no lo lleva) y pieza PS2 */
    int16_t *orden, *mapa;
    cp_trozo *t;
    cp_pieza *p;
    cp_hash *tabla;
    uint32_t tabla_n;                  /* potencia de 2 */
    /* jugador en curso */
    int activo;                        /* hay un jugador a medias */
    /* modelos de cuerpo (cuello, etc.) compatibles con lo dibujado y la posicion de cada uno */
    uint8_t cabe[CP_MODELOS];
    int16_t ultimo[CP_MODELOS];
    uint8_t visto[CP_MAX];
    __typeof__(S) de_trozo[CP_MAX];
    uint8_t quiero[CP_MAX];               /* piezas a dibujar */
    float hueso[19][12];               /* bind mundial -> mundo, 3x4 por filas */
    uint32_t hay_hueso;
    int hay_clase[CP_CLASES];
    float puno;                        /* portero: |x| de bind donde empieza el guante; 0 = no lo es */
    __typeof__(S) estado[CP_CLASES], propio[CP_MAX];   /* por clase y por pieza */
    uint8_t hay_propio[CP_MAX];
    float pesos[2 * CP_NFORMAS];       /* del jugador en curso: hueso 17 y hueso 18 */
    struct { __typeof__(S) s; uint32_t arg; int calco; } ret[CP_RETEN];
    int nret, repitiendo;
} CP;

static uint64_t cp_fnv(const uint8_t *p, uint32_t n) {
    uint64_t h = 1469598103934665603ull ^ n;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h ? h : 1;
}

static cp_hash *cp_slot(uint64_t h) {
    for (uint32_t i = (uint32_t)h & (CP.tabla_n - 1);; i = (i + 1) & (CP.tabla_n - 1))
        if (!CP.tabla[i].h || CP.tabla[i].h == h) return &CP.tabla[i];
}

static int cp_leer(FILE *f, void *d, size_t n) { return fread(d, 1, n, f) == n; }

static int cp_cargar(const char *path) {
    FILE *f = fopen(path, "rb");
    char magia[4];
    if (!f || !cp_leer(f, magia, 4) || memcmp(magia, "P11F", 4) || !cp_leer(f, &CP.nmodelos, 4) ||
        !cp_leer(f, &CP.ntrozos, 4) || CP.nmodelos < 1 || CP.nmodelos > CP_MODELOS || CP.ntrozos > CP_MAX) goto mal;
    CP.tabla_n = 1u << 16;
    CP.tabla = calloc(CP.tabla_n, sizeof *CP.tabla);
    CP.t = calloc(CP.ntrozos, sizeof *CP.t);
    if (!CP.tabla || !CP.t) goto mal;
    uint32_t usados = 0;
    for (uint32_t k = 0; k < CP.ntrozos; k++) {
        cp_trozo *t = &CP.t[k];
        uint32_t h[7];
        if (!cp_leer(f, h, sizeof h)) goto mal;
        t->nodo = h[0]; t->cat = h[1]; t->vtype = h[2]; t->vsize = h[3]; t->nverts = h[4];
        t->nslots = h[5]; t->mano = h[6];
        if (t->nslots > 8 || !t->vsize || t->vsize > 64 || t->nverts > 4096) goto mal;
        for (uint32_t s = 0; s < t->nslots; s++)
            if (!cp_leer(f, &t->slot[s], sizeof t->slot[s]) || t->slot[s].hueso >= 19) goto mal;
        for (uint32_t i = 0; i < t->nverts; i++) {
            uint8_t raw[64];
            if (!cp_leer(f, raw, t->vsize)) goto mal;
            const uint64_t hv = cp_fnv(raw, t->vsize);
            cp_hash *e = cp_slot(hv);
            if (!e->h) { e->h = hv; if (++usados > CP.tabla_n / 2) goto mal; }
            e->mask[k >> 6] |= 1ull << (k & 63);
            /* posicion (int16 x3, al final del vertice): los dorsales y escudos la copian */
            const uint64_t hp = cp_fnv(raw + t->vsize - 6, 6);
            e = cp_slot(hp);
            if (!e->h) { e->h = hp; if (++usados > CP.tabla_n / 2) goto mal; }
        }
    }
    const size_t tabla_m = (size_t)CP.nmodelos * CP.ntrozos * sizeof *CP.mapa;
    CP.orden = malloc(tabla_m);
    CP.mapa = malloc(tabla_m);
    if (!CP.orden || !CP.mapa || !cp_leer(f, CP.orden, tabla_m) || !cp_leer(f, CP.mapa, tabla_m)) goto mal;
    if (!cp_leer(f, &CP.npiezas, 4) || CP.npiezas > CP_MAX) goto mal;
    CP.p = calloc(CP.npiezas, sizeof *CP.p);
    if (!CP.p) goto mal;
    for (uint32_t i = 0; i < CP.npiezas; i++) {
        cp_pieza *p = &CP.p[i];
        uint32_t h[5];
        if (!cp_leer(f, h, sizeof h) || h[2] >= CP_CLASES || h[3] > 30000 || h[3] % 3 ||
            (h[4] && h[4] != CP_NFORMAS)) goto mal;
        p->nodo = h[0]; p->cat = h[1]; p->clase = h[2]; p->nverts = h[3];
        p->v = malloc((size_t)p->nverts * sizeof *p->v);
        if (!p->v || !cp_leer(f, p->v, (size_t)p->nverts * sizeof *p->v)) goto mal;
        for (uint32_t k = 0; k < p->nverts; k++)
            for (int j = 0; j < 4; j++) if (p->v[k].j[j] >= 19) goto mal;
        if (h[4]) {
            const size_t n = (size_t)h[4] * p->nverts * 3 * sizeof *p->d;
            p->d = malloc(n);
            if (!p->d || !cp_leer(f, p->d, n)) goto mal;
        }
    }
    for (uint32_t i = 0; i < CP.nmodelos * CP.ntrozos; i++)
        if (CP.mapa[i] >= (int)CP.npiezas) goto mal;
    fclose(f);
    fprintf(stderr, "[cuerpo] %s: %u modelos, %u trozos PSP, %u piezas PS2\n", path, CP.nmodelos,
            CP.ntrozos, CP.npiezas);
    return 1;
mal:
    if (f) fclose(f);
    fprintf(stderr, "[cuerpo] paquete no valido o ilegible: %s (se deja el cuerpo PSP)\n", path);
    return 0;
}

static int cp_on(void) {
    if (!CP.state) {
        const char *e = getenv("PES11_CUERPO_PS2");
        CP.state = e && *e && cp_cargar(e) ? 1 : -1;
    }
    return CP.state > 0;
}

/* c = a * b (3x4 por filas, ultima fila 0 0 0 1). */
static void cp_mul(float c[12], const float a[12], const float b[12]) {
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 4; k++)
            c[r * 4 + k] = a[r * 4] * b[k] + a[r * 4 + 1] * b[4 + k] + a[r * 4 + 2] * b[8 + k] +
                           (k == 3 ? a[r * 4 + 3] : 0.0f);
}
/* Matriz del GE (12 floats por columnas) a 3x4 por filas. */
static void cp_filas(float o[12], const float *m) {
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 4; k++) o[r * 4 + k] = m[k * 3 + r];
}

static uint32_t cp_reg_f(float f) { uint32_t u; memcpy(&u, &f, 4); return u >> 8; }

/* Un calco (dorsal, escudo) es una primitiva cuyas posiciones son todas vertices del cuerpo PSP. */
static int cp_es_calco(const vformat *f, uint32_t vt, const uint8_t *ip, uint32_t count) {
    if ((vt >> 7 & 3) != 2 || f->morph != 1 || f->size > 64 || (f->idx && !ip)) return 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t idx = i;
        if (f->idx == 1) idx = ip[i];
        else if (f->idx == 2) idx = (uint32_t)rdu16(ip + i * 2);
        else if (f->idx) memcpy(&idx, ip + i * 4, 4);
        const uint8_t *v = ge_host_ptr(S.vaddr + idx * (uint32_t)f->size, (uint32_t)f->size);
        if (!v) return 0;
        const uint64_t h = cp_fnv(v + f->size - 6, 6);
        if (cp_slot(h)->h != h) return 0;
    }
    return count > 0;
}

/* Acerca el calco a la camara CP_SOBRESALE sin moverlo en pantalla (escala el espacio de vista). */
static void cp_adelantar(void) {
    int b = 0;
    while (b < 19 && !(CP.hay_hueso >> b & 1)) b++;
    if (b == 19) return;
    const float *h = CP.hueso[b];
    const float esc = sqrtf(h[0] * h[0] + h[4] * h[4] + h[8] * h[8]);
    float bm[12], wd[12], p[3], q[3];
    cp_filas(bm, S.bone);
    cp_filas(wd, S.world);
    float m[12];
    cp_mul(m, wd, bm);
    for (int r = 0; r < 3; r++) p[r] = m[r * 4 + 3];
    for (int r = 0; r < 3; r++)
        q[r] = S.view[r] * p[0] + S.view[3 + r] * p[1] + S.view[6 + r] * p[2] + S.view[9 + r];
    const float d = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
    if (d <= 0.0f) return;
    const float k = 1.0f - CP_SOBRESALE * esc / d;
    if (k <= 0.0f) return;
    for (int i = 0; i < 12; i++) S.view[i] *= k;
}

static void cp_pieza_dibujar(uint32_t i) {
    static uint8_t buf[30000 * 32];
    const cp_pieza *p = &CP.p[i];
    if (!CP.hay_propio[i] && !CP.hay_clase[p->clase]) return;
    uint32_t n = 0;
    for (uint32_t k = 0; k < p->nverts; k++) {
        const cp_vert *v = &p->v[k];
        if (CP.puno > 0.0f && p->clase == 0 && !(k % 3) && fabsf(v[0].p[0]) >= CP.puno &&
            fabsf(v[1].p[0]) >= CP.puno && fabsf(v[2].p[0]) >= CP.puno) {
            k += 2;                     /* triangulo de piel bajo el puno */
            continue;
        }
        float pos[3] = { v->p[0], v->p[1], v->p[2] };
        if (p->d) {                     /* como el juego: base + suma de peso x forma */
            int lado = 0;               /* los dos guantes van en una pieza: manda el hueso */
            for (int j = 0; j < 4; j++) if (v->w[j] > 0.0f && v->j[j] == 18) lado = 1;
            const float *w = CP.pesos + lado * CP_NFORMAS;
            for (int s = 0; s < CP_NFORMAS; s++) {
                if (w[s] == 0.0f) continue;
                const float *d = p->d + 3 * ((size_t)s * p->nverts + k);
                for (int e = 0; e < 3; e++) pos[e] += w[s] * d[e];
            }
        }
        float m[12] = { 0 };
        for (int j = 0; j < 4; j++) {
            if (v->w[j] == 0.0f || !(CP.hay_hueso >> v->j[j] & 1)) continue;
            for (int e = 0; e < 12; e++) m[e] += v->w[j] * CP.hueso[v->j[j]][e];
        }
        float out[8] = { v->uv[0], v->uv[1] };
        for (int r = 0; r < 3; r++) {
            out[2 + r] = m[r * 4] * v->n[0] + m[r * 4 + 1] * v->n[1] + m[r * 4 + 2] * v->n[2];
            out[5 + r] = m[r * 4] * pos[0] + m[r * 4 + 1] * pos[1] + m[r * 4 + 2] * pos[2] + m[r * 4 + 3];
        }
        const float l = sqrtf(out[2] * out[2] + out[3] * out[3] + out[4] * out[4]);
        if (l > 0.0f) for (int r = 2; r < 5; r++) out[r] /= l;
        memcpy(buf + n++ * 32, out, 32);
    }
    /* Estado del GE de la primitiva PSP de la pieza (o de su clase), con vertices en float ya en mundo. */
    S = CP.hay_propio[i] ? CP.propio[i] : CP.estado[p->clase];
    g_clut_gen++; g_state_ver++;
    static const float ident[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
    memcpy(S.world, ident, sizeof S.world);
    S.cmd[C_VTYPE] = 3u | 3u << 5 | 3u << 7;     /* uv, normal y posicion float */
    S.cmd[C_TEXSCALEU] = S.cmd[C_TEXSCALEV] = cp_reg_f(1.0f);
    S.cmd[C_TEXOFFSETU] = S.cmd[C_TEXOFFSETV] = 0;
    vformat f;
    vformat_decode(S.cmd[C_VTYPE], &f);
    draw_ctx c;
    if (f.size != 32 || !draw_setup(&c)) return;
    vshared sh;
    sh.su = sh.sv = 1.0f; sh.ou = sh.ov = 0.0f;
    sh.tw = (float)c.tex.w; sh.th = (float)c.tex.h;
    sh.ambient = (S.cmd[C_MATAMBIENT] & 0xFFFFFFu) | ((S.cmd[C_MATALPHA] & 0xFFu) << 24);
    sh.screen = 0;
    sh.fog = c.fog;
    sh.lit = (int)(S.cmd[C_LIGHTING] & 1) && !c.clear;
    if (sh.lit) vshared_lights(&sh);
    else {
        sh.nlights = 0; sh.mat_update = 0; sh.alpha = 0.0f; sh.nsign = 1.0f;
        for (int k = 0; k < 3; k++)
            sh.emissive[k] = sh.ambient_g[k] = sh.mat_amb[k] = sh.mat_dif[k] = 0.0f;
    }
    if (c.fog) {
        for (int k = 0; k < 4; k++)
            sh.fog_z[k] = S.view[2] * S.world[k * 3] + S.view[5] * S.world[k * 3 + 1] +
                          S.view[8] * S.world[k * 3 + 2] + (k == 3 ? S.view[11] : 0.0f);
        sh.fog_end = f24(S.cmd[C_FOGEND]);
        sh.fog_scale = f24(S.cmd[C_FOGSCALE]);
    }
    vshared_matrix(&sh);
    g_xf_prim = 0;
    g_xf_bone = -1;
    for (uint32_t k = 0; k < n; k++) vertex_transform(&f, buf + k * 32, &sh, c.textured, &g_verts[k]);
    gl_draw(&c, 3, n);
}

static void cp_retenida(int i) {
    S = CP.ret[i].s;
    if (CP.ret[i].calco) cp_adelantar();
    if (CP.ret[i].calco == 1) S.cmd[C_ZWRITEDISABLE] = 1;
    g_clut_gen++; g_state_ver++;
    pull_cache_drop();
    draw_prim(CP.ret[i].arg);
}

/* Dibuja las piezas pedidas del jugador en curso y lo cierra: camiseta y pantalon (0x68), sus
 * calcos, el resto de piezas y las demas primitivas retenidas. */
static void cp_flush(void) {
    if (!CP.activo) return;
    CP.activo = 0;
    static __typeof__(S) vuelta;
    vuelta = S;
    CP.repitiendo = 1;
    uint32_t modelo = 0;
    while (modelo + 1 < CP.nmodelos && !CP.cabe[modelo]) modelo++;
    for (uint32_t k = 0; k < CP.ntrozos; k++) {
        if (!CP.visto[k]) continue;
        const int pi = CP.mapa[modelo * CP.ntrozos + k];
        if (pi < 0) continue;
        const int cl = (int)CP.p[pi].clase;
        CP.quiero[pi] = 1;
        if (!CP.hay_clase[cl]) { CP.estado[cl] = CP.de_trozo[k]; CP.hay_clase[cl] = 1; }
        if (!CP.hay_propio[pi]) { CP.propio[pi] = CP.de_trozo[k]; CP.hay_propio[pi] = 1; }
    }
    CP.puno = 0.0f;
    for (uint32_t i = 0; i < CP.npiezas; i++) {
        if (!CP.quiero[i] || CP.p[i].nodo != 0x7B) continue;
        for (uint32_t k = 0; k < CP.p[i].nverts; k++) {
            const float x = fabsf(CP.p[i].v[k].p[0]);
            if (CP.puno == 0.0f || x < CP.puno) CP.puno = x;
        }
    }
    for (uint32_t i = 0; i < CP.npiezas; i++)
        if (CP.quiero[i] && CP.p[i].nodo == 0x68) cp_pieza_dibujar(i);
    for (int i = 0; i < CP.nret; i++)
        if (CP.ret[i].calco == 1) cp_retenida(i);
    for (uint32_t i = 0; i < CP.npiezas; i++)
        if (CP.quiero[i] && CP.p[i].nodo != 0x68) cp_pieza_dibujar(i);
    for (int i = 0; i < CP.nret; i++)
        if (CP.ret[i].calco != 1) cp_retenida(i);
    CP.nret = 0;
    CP.repitiendo = 0;
    S = vuelta;
    g_clut_gen++; g_state_ver++;
    pull_cache_drop();
}

/* 1 si la primitiva es un trozo del cuerpo PSP que se sustituye (no hay que dibujarla). */
static int cp_prim(uint32_t type, uint32_t count) {
    const uint32_t vt = S.cmd[C_VTYPE];
    if (vt >> 23 & 1) { cp_flush(); return 0; }              /* 2D */
    vformat f;
    vformat_decode(vt, &f);
    uint64_t mask[CP_PAL];
    memset(mask, 0xFF, sizeof mask);
    const uint32_t stride = (uint32_t)(f.size * f.morph);
    const uint8_t *ip = f.idx ? ge_host_ptr(S.iaddr, count * (f.idx == 1 ? 1u : f.idx == 2 ? 2u : 4u)) : NULL;
    int es = count >= 3 && count <= 4096 && f.morph == 1 && f.size <= 64 && (type == 3 || type == 4) &&
             (!f.idx || ip);
    for (uint32_t i = 0; es && i < count; i++) {
        uint32_t idx = i;
        if (f.idx == 1) idx = ip[i];
        else if (f.idx == 2) idx = (uint32_t)rdu16(ip + i * 2);
        else if (f.idx) memcpy(&idx, ip + i * 4, 4);
        const uint8_t *v = ge_host_ptr(S.vaddr + idx * stride, (uint32_t)f.size);
        if (!v) { es = 0; break; }
        const uint64_t h = cp_fnv(v, (uint32_t)f.size);
        const cp_hash *e = cp_slot(h);
        if (e->h != h) { es = 0; break; }
        uint64_t queda = 0;
        for (int w = 0; w < CP_PAL; w++) queda |= mask[w] &= e->mask[w];
        es = queda != 0;
    }
    /* Trozos con estos vertices y este formato: uno o varios (variantes entre modelos). */
    int cand[CP_MAX], ncand = 0;
    for (int w = 0; es && w < CP_PAL; w++)
        for (uint64_t m = mask[w]; m; m &= m - 1) {
            const int i = w * 64 + __builtin_ctzll(m);
            if (CP.t[i].vtype == vt) cand[ncand++] = i;
        }
    /* Cada modelo toma el siguiente en su orden de dibujo; sigue siendo posible si lo tiene. Si
     * ninguno puede continuar, empieza otro jugador. */
    int k = -1;
    int16_t elegido[CP_MODELOS];
    for (int intento = 0; k < 0 && ncand && intento < 2; intento++) {
        const int sigue = CP.activo && !intento;
        for (uint32_t m = 0; m < CP.nmodelos; m++) {
            const int16_t *o = CP.orden + (size_t)m * CP.ntrozos;
            elegido[m] = -1;
            if (sigue && !CP.cabe[m]) continue;
            for (int c = 0; c < ncand; c++) {
                const int i = cand[c];
                if (o[i] >= 0 && (!sigue || o[i] >= CP.ultimo[m]) &&
                    (elegido[m] < 0 || o[i] < o[elegido[m]])) elegido[m] = (int16_t)i;
            }
            if (elegido[m] >= 0 && k < 0) k = elegido[m];
        }
        if (k < 0 && sigue) cp_flush();
    }
    if (k < 0) {
        if (!(vt >> 9 & 3) || CP.nret == CP_RETEN) { cp_flush(); return 0; } /* el jugador termino */
        if (!CP.activo) return 0;
        CP.ret[CP.nret].s = S;
        CP.ret[CP.nret].calco = cp_es_calco(&f, vt, ip, count);
        CP.ret[CP.nret++].arg = type << 16 | count;
        return 1;
    }
    if (!CP.activo) {
        CP.activo = 1;
        memset(CP.cabe, 1, sizeof CP.cabe);
        memset(CP.visto, 0, sizeof CP.visto);
        memset(CP.quiero, 0, sizeof CP.quiero);
        memset(CP.hay_clase, 0, sizeof CP.hay_clase);
        memset(CP.hay_propio, 0, sizeof CP.hay_propio);
        CP.hay_hueso = 0;
    }
    const cp_trozo *t = &CP.t[k];
    for (uint32_t m = 0; m < CP.nmodelos; m++) {
        CP.cabe[m] = CP.cabe[m] && elegido[m] >= 0;
        if (CP.cabe[m]) CP.ultimo[m] = CP.orden[(size_t)m * CP.ntrozos + elegido[m]];
    }
    float world[12];
    cp_filas(world, S.world);
    for (uint32_t s = 0; s < t->nslots && (t->mano || s < (uint32_t)f.nweights); s++) {
        float a[12];
        if (t->mano) memcpy(a, world, sizeof a);
        else {
            float b[12];
            cp_filas(b, S.bone + s * 12);
            cp_mul(a, world, b);
        }
        cp_mul(CP.hueso[t->slot[s].hueso], a, t->slot[s].inv);
        CP.hay_hueso |= 1u << t->slot[s].hueso;
    }
    int con_pieza = 0;                           /* sin pieza PS2: queda la del juego */
    for (uint32_t m = 0; m < CP.nmodelos; m++) {
        if (!CP.cabe[m]) continue;
        const int i = elegido[m];
        if (CP.mapa[(size_t)m * CP.ntrozos + i] < 0) continue;
        con_pieza = 1;
        if (!CP.visto[i]) { CP.de_trozo[i] = S; CP.visto[i] = 1; }
    }
    if (!con_pieza) {
        /* Trozo sin pieza PS2 (bandera, brazalete): se mezcla con lo que tiene debajo, asi que se
         * dibuja al cerrar el jugador, sobre el cuerpo PS2 ya puesto, y adelantado como un calco. */
        if (CP.nret == CP_RETEN) return 0;
        CP.ret[CP.nret].s = S;
        CP.ret[CP.nret].calco = 2;
        CP.ret[CP.nret++].arg = type << 16 | count;
    }
    return 1;
}

/* Lado del juego: enganche "site" de tools/hooks.txt al empezar a dibujar un nodo (0x08824480, con
 * el nodo en $s1). Un jugador tiene 3 entradas de 28 bytes en nodo+24; la 1 y la 2 son las manos,
 * con el objeto de formas en +8 (pesos en +28) y el control de animacion en +24 (9 canales). */
static void cp_mano_marca(void) {
    const uint32_t nodo = psp_cpu.r[17];
    static unsigned n;
    static int on = -1;
    if (on < 0) { const char *e = getenv("PES11_CUERPO_PS2"); on = e && *e; }
    if (!on || (int8_t)psp_read8(nodo + 5) < 3) return;
    const uint32_t ent = psp_read32(nodo + 24);
    if (!ent) return;
    float w[2 * CP_NFORMAS];
    for (int m = 0; m < 2; m++) {
        const uint32_t e = ent + 28u * (uint32_t)(m + 1);
        const uint32_t obj = psp_read32(e + 8), ctl = psp_read32(e + 24);
        const uint32_t anim = ctl ? psp_read32(ctl) : 0;
        if (!obj || !anim || psp_read8(anim + 5) != CP_NFORMAS) return;
        const uint32_t pw = psp_read32(obj + 28);
        if (!pw) return;
        for (int k = 0; k < CP_NFORMAS; k++) w[m * CP_NFORMAS + k] = psp_read_f32(pw + 4u * (uint32_t)k);
    }
    /* NOP con la ranura en la lista del juego (contexto de sceGu: 0x08BB7E78+72, puntero en +8). */
    const uint32_t lista = psp_read32(0x08BB7EC0u);
    const uint32_t cur = lista ? psp_read32(lista + 8) : 0;
    if (!cur) return;
    const unsigned r = n++ % CP_MARCAS;
    memcpy(cp_marcas[r], w, sizeof w);
    psp_write32(cur, CP_MARCA | r);
    psp_write32(lista + 8, cur + 4);
}

/* Lado del dibujo: la marca cierra el jugador anterior y fija los pesos del siguiente. */
static void cp_marca(uint32_t arg) {
    if ((arg & 0xFF0000u) != CP_MARCA || !cp_on()) return;
    cp_flush();
    memcpy(CP.pesos, cp_marcas[arg & 0xFF], sizeof CP.pesos);
}

/* Generado por allegrexrecomp con tools/hooks.txt. */
void (*psp_site_mano_marca)(void) = cp_mano_marca;

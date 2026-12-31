/* Cuerpo PS2 en lugar del cuerpo PSP (se incluye desde ge.c; solo con Vulkan y P11VK 3D).
 *
 * PES11_CUERPO_PS2=assets/body, .p11m (tools/cuerpo_ps2_pack.py). Cada primitiva de jugador se
 * reconoce por sus bytes de vertice. Si el paquete tiene la pieza PS2 de ese (nodo, categoria),
 * la primitiva PSP no se dibuja y se anotan sus matrices de hueso; al terminar el jugador se
 * dibujan las piezas PS2 de lo que el juego pidio, con la textura y las luces de esa primitiva.
 * Lo que el juego no dibuja para un jugador (manos del portero) no se anade. En el portero, de la
 * entrada del puno hacia la mano solo van guante y puno: la piel que queda entera dentro no se dibuja.
 * Las demas primitivas con pesos del jugador (dorsales, escudo, cabeza) van sobre el cuerpo: se
 * retienen y se dibujan, en su orden, despues de las piezas PS2. */

#include <dirent.h>

enum { CP_NFORMAS = 9, CP_MARCAS = 256, CP_MARCA = 0xC50000, CP_MODELO = 0xC60000, CP_CLASES = 4, CP_MANO = 0x100, CP_RETEN = 256, CP_MAX = 512, CP_PAL = CP_MAX / 64, CP_MODELOS = 128 };
/* Los dorsales y escudos copian vertices de la superficie PSP; la camiseta PS2, con otra
 * triangulacion y otros pesos, sobresale de ella en algunas poses (medido en partido: el 99,7 %
 * de los puntos por debajo de 24 unidades de modelo, ~2,7 mm cada una). Se adelantan esto y no
 * escriben profundidad; los brazos y demas piezas se dibujan despues y los siguen tapando. */
#define CP_SOBRESALE 24.0f

typedef struct {
    uint32_t nodo, cat, vtype, vsize, nverts, nslots, mano;
    struct { uint32_t hueso; float inv[12]; } slot[8];   /* inv: 3x4 por filas */
} cp_trozo;
static float cp_alto;                            /* alto del modelo en reposo */
static int wx_clima(void);                       /* ge_clima.c */
typedef struct { float uv[2], n[3], p[3]; uint8_t j[4]; float w[4]; } cp_vert;
_Static_assert(sizeof(cp_vert) == 52, "formato de vertice del paquete");
/* d: CP_NFORMAS x nverts x (dx, dy, dz) en manos y guantes deformables; NULL en el resto. */
typedef struct { uint32_t nodo, cat, clase, nverts; cp_vert *v; float *d; } cp_pieza;

/* Pesos de mano del juego (9 por mano), anotados al construir la lista y leidos al dibujarla:
 * la marca NOP de la lista lleva la ranura. */
static float cp_marcas[CP_MARCAS][2 * CP_NFORMAS];
static uint32_t cp_nodos[CP_MARCAS];
typedef struct { uint64_t h; uint64_t mask[CP_PAL]; } cp_hash;

static struct {
    int state;                         /* 0 sin cargar, 1 activo, -1 apagado */
    uint32_t nmodelos, ntrozos, npiezas;
    /* por [modelo de cuerpo][trozo]: posicion en su orden de dibujo (-1 = no lo lleva) y pieza PS2 */
    int16_t *orden, *mapa;
    cp_trozo *t;
    uint32_t vtipos[CP_MAX], nvtipos;   /* formatos de vertice distintos de los trozos */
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
    uint32_t nodo;                     /* nodo del juego del jugador en curso (0 sin marca) */
    uint32_t modelo;                   /* modelo que el juego esta dibujando */
    struct { __typeof__(S) s; uint32_t arg; int calco; } ret[CP_RETEN];
    int nret, repitiendo;
} CP;

/* Resumen de 64 bits de un vertice: de 8 en 8 bytes y con mezcla final, para que los bits bajos (los que
 * eligen la casilla) no se amontonen. Solo se compara con resumenes hechos con esta misma funcion. */
static uint64_t cp_fnv(const uint8_t *p, uint32_t n) {
    uint64_t h = 1469598103934665603ull ^ n, w;
    for (; n >= 8; p += 8, n -= 8) {
        memcpy(&w, p, 8);
        h = (h ^ w) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    if (n) {
        w = 0;
        memcpy(&w, p, n);
        h = (h ^ w) * 0x9E3779B97F4A7C15ull;
    }
    h ^= h >> 32;
    h *= 0xD6E8FEB86659FD93ull;
    h ^= h >> 32;
    return h ? h : 1;
}

/* Un bit por resumen conocido (64 KiB): los vertices que no son de ningun trozo se descartan sin tocar la
 * tabla. No puede dar falsos negativos. */
static uint8_t cp_filtro[1 << 16];
static void cp_anotar(uint64_t h) { cp_filtro[h >> 48] |= (uint8_t)(1u << (h >> 45 & 7)); }
static int cp_quiza(uint64_t h) { return cp_filtro[h >> 48] >> (h >> 45 & 7) & 1; }

static cp_hash *cp_slot(uint64_t h) {
    for (uint32_t i = (uint32_t)h & (CP.tabla_n - 1);; i = (i + 1) & (CP.tabla_n - 1))
        if (!CP.tabla[i].h || CP.tabla[i].h == h) return &CP.tabla[i];
}

/* Lectura de los .p11m del cuerpo (tools/cuerpo_ps2_pack.py; docs/p11m-formato.md). */
typedef struct { const uint8_t *p; uint32_t n; } cp_bloque;
typedef struct {
    uint8_t *raw;
    cp_bloque geom, morph, pspm;
    int npiezas;
    cp_pieza piezas[64];
} cp_fichero;

static uint32_t cp_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float cp_f32(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

/* Secciones de GEOM (vfmt 1, una por pieza) a triangulos sueltos, con las formas de MORPH. */
static int cp_piezas(cp_fichero *f) {
    const uint8_t *g = f->geom.p;
    if (f->geom.n < 24 || cp_u32(g) != 1 || cp_u32(g + 4) != 44) return 0;
    const uint32_t nv = cp_u32(g + 8), ni = cp_u32(g + 12), largo = cp_u32(g + 16) ? 4 : 2, ns = cp_u32(g + 20);
    const uint64_t vb = (uint64_t)nv * 44, ib = ((uint64_t)ni * largo + 3) & ~3ull;
    if (nv > 100000 || ni > 100000 || ns > 64 || 24 + vb + ib + (uint64_t)ns * 32 != f->geom.n) return 0;
    const uint8_t *v = g + 24, *ix = v + vb, *sec = ix + ib;
    float *formas = NULL;
    if (f->morph.n) {
        const uint8_t *m = f->morph.p, *fin = m + f->morph.n;
        if (f->morph.n < 4 || cp_u32(m) != CP_NFORMAS || !(formas = calloc((size_t)CP_NFORMAS * nv * 3, 4))) return 0;
        m += 4;
        for (int k = 0; k < CP_NFORMAS; k++) {
            if (fin - m < 44 || cp_u32(m + 32) != 1) goto mal;
            const uint32_t n = cp_u32(m + 36);
            m += 44;
            if (n > nv || (uint64_t)(fin - m) < (uint64_t)n * 16) goto mal;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t q = cp_u32(m + i * 4);
                if (q >= nv) goto mal;
                memcpy(formas + ((size_t)k * nv + q) * 3, m + (size_t)n * 4 + (size_t)i * 12, 12);
            }
            m += (size_t)n * 16;
        }
    }
    for (uint32_t s = 0; s < ns; s++, sec += 32) {
        const uint32_t ini = cp_u32(sec + 4), n = cp_u32(sec + 8);
        cp_pieza *p = &f->piezas[s];
        p->nodo = cp_u32(sec + 24); p->cat = cp_u32(sec + 28); p->nverts = n;
        p->clase = p->nodo == 0x65 ? 0 : p->nodo == 0x70 ? 2 : p->nodo == 0x7B ? 3 : 1;
        if (!n || n > 30000 || n % 3 || (uint64_t)ini + n > ni) goto mal;
        p->v = calloc(n, sizeof *p->v);
        p->d = formas ? calloc((size_t)CP_NFORMAS * n * 3, sizeof *p->d) : NULL;
        if (!p->v || (formas && !p->d)) goto mal;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t q = largo == 4 ? cp_u32(ix + (size_t)(ini + i) * 4)
                                          : (uint32_t)(ix[(ini + i) * 2] | ix[(ini + i) * 2 + 1] << 8);
            if (q >= nv) goto mal;
            const uint8_t *a = v + (size_t)q * 44;
            cp_vert *o = &p->v[i];
            for (int k = 0; k < 3; k++) {
                int16_t c;
                memcpy(&c, a + 12 + k * 2, 2);
                o->p[k] = cp_f32(a + k * 4);
                o->n[k] = (float)c / 32767.0f;
            }
            o->uv[0] = cp_f32(a + 20); o->uv[1] = cp_f32(a + 24);
            float total = 0.0f;
            for (int j = 0; j < 4; j++) {
                uint16_t w;
                memcpy(&w, a + 36 + j * 2, 2);
                o->j[j] = a[32 + j];
                total += o->w[j] = (float)w;
                if (o->j[j] >= 19) goto mal;
            }
            for (int j = 0; j < 4 && total > 0.0f; j++) o->w[j] /= total;
            for (int k = 0; formas && k < CP_NFORMAS; k++)
                memcpy(p->d + ((size_t)k * n + i) * 3, formas + ((size_t)k * nv + q) * 3, 12);
        }
    }
    f->npiezas = (int)ns;
    float ymin = 1e9f, ymax = -1e9f;
    for (uint32_t i = 0; i < nv; i++) {
        const float y = cp_f32(v + (size_t)i * 44 + 4);
        if (y < ymin) ymin = y;
        if (y > ymax) ymax = y;
    }
    if (ymax - ymin > cp_alto) cp_alto = ymax - ymin;
    free(formas);
    return 1;
mal:
    free(formas);
    return 0;
}

static int cp_abrir(cp_fichero *f, const char *dir, const char *nombre) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, nombre);
    memset(f, 0, sizeof *f);
    FILE *h = fopen(path, "rb");
    long n = 0;
    if (h && !fseek(h, 0, SEEK_END)) n = ftell(h);
    int ok = h && n >= 16 && n < (32 << 20) && !fseek(h, 0, SEEK_SET) && (f->raw = malloc((size_t)n)) &&
             fread(f->raw, 1, (size_t)n, h) == (size_t)n && !memcmp(f->raw, "P11M", 4) && cp_u32(f->raw + 4) == 1;
    if (h) fclose(h);
    size_t o = 16;
    for (uint32_t b = 0; ok && b < cp_u32(f->raw + 12); b++) {
        if (o + 12 > (size_t)n || cp_u32(f->raw + o + 4) > (size_t)n - o - 12) { ok = 0; break; }
        const uint32_t tipo = cp_u32(f->raw + o), tam = cp_u32(f->raw + o + 4);
        const cp_bloque bl = { f->raw + o + 12, tam };
        if (tipo == 1) f->geom = bl;
        else if (tipo == 5) f->morph = bl;
        else if (tipo == 11) f->pspm = bl;
        o += 12 + (((size_t)tam + 3) & ~(size_t)3);
    }
    ok = ok && cp_piezas(f);
    if (!ok) fprintf(stderr, "[cuerpo] %s: p11m no valido o ilegible\n", path);
    return ok;
}

static int cp_tiene_pspm(const char *dir, const char *nombre, cp_fichero *f) {
    const int ok = cp_abrir(f, dir, nombre) && f->pspm.n >= 4;
    free(f->raw);
    for (int i = 0; i < f->npiezas; i++) { free(f->piezas[i].v); free(f->piezas[i].d); }
    return ok;
}

/* Guarda la pieza una sola vez y devuelve su numero (-1 si no cabe). */
static int cp_guardar(const cp_pieza *p) {
    for (uint32_t i = 0; i < CP.npiezas; i++) {
        const cp_pieza *q = &CP.p[i];
        if (q->nodo == p->nodo && q->cat == p->cat && q->nverts == p->nverts && !q->d == !p->d &&
            !memcmp(q->v, p->v, (size_t)p->nverts * sizeof *p->v) &&
            (!p->d || !memcmp(q->d, p->d, (size_t)CP_NFORMAS * p->nverts * 3 * sizeof *p->d)))
            return (int)i;
    }
    if (CP.npiezas == CP_MAX) return -1;
    CP.p[CP.npiezas] = *p;
    return (int)CP.npiezas++;
}

/* Guante o mano deformable seguidos del puno o banda del cuerpo (que no se deforma) en una sola pieza. */
static int cp_juntar(const cp_pieza *g, const cp_pieza *puno) {
    cp_pieza p = *g;
    p.nverts = g->nverts + puno->nverts;
    p.v = malloc((size_t)p.nverts * sizeof *p.v);
    p.d = calloc((size_t)CP_NFORMAS * p.nverts * 3, sizeof *p.d);
    if (!p.v || !p.d) return -1;
    memcpy(p.v, g->v, (size_t)g->nverts * sizeof *p.v);
    memcpy(p.v + g->nverts, puno->v, (size_t)puno->nverts * sizeof *p.v);
    for (int k = 0; k < CP_NFORMAS; k++)
        memcpy(p.d + (size_t)k * p.nverts * 3, g->d + (size_t)k * g->nverts * 3, (size_t)g->nverts * 3 * sizeof *p.d);
    return cp_guardar(&p);
}

static int cp_por_numero(const void *a, const void *b) { return (int)*(const uint32_t *)a - (int)*(const uint32_t *)b; }

/* dir (assets/body): ID.p11m por cuerpo, manos_deformables.p11m y guantes_portero_deformables.p11m.
 * Los .p11m sin bloque PSPM (p. ej. cuerpos sin preparar) se saltan. */
static int cp_cargar(const char *dir) {
    static cp_fichero manos, guantes, cuerpo;
    static struct { uint64_t h; uint32_t rep; } clave[CP_MAX];
    uint32_t numero[CP_MODELOS], usados = 0;
    DIR *d = opendir(dir);
    if (!d) goto mal;
    for (const struct dirent *e; (e = readdir(d));) {
        uint32_t n;
        char cola[8];
        if (sscanf(e->d_name, "%u.%7s", &n, cola) == 2 && !strcmp(cola, "p11m") && CP.nmodelos < CP_MODELOS)
        {
            static cp_fichero prueba;
            char nombre[24];
            snprintf(nombre, sizeof nombre, "%u.p11m", n);
            if (cp_tiene_pspm(dir, nombre, &prueba)) numero[CP.nmodelos++] = n;
        }
    }
    closedir(d);
    qsort(numero, CP.nmodelos, sizeof numero[0], cp_por_numero);
    if (!CP.nmodelos || !cp_abrir(&manos, dir, "manos_deformables.p11m") ||
        !cp_abrir(&guantes, dir, "guantes_portero_deformables.p11m") ||
        !guantes.npiezas || !guantes.piezas[0].d) goto mal;
    CP.tabla_n = 1u << 16;
    CP.tabla = calloc(CP.tabla_n, sizeof *CP.tabla);
    CP.t = calloc(CP_MAX, sizeof *CP.t);
    CP.p = calloc(CP_MAX, sizeof *CP.p);
    const size_t tabla_m = (size_t)CP.nmodelos * CP_MAX * sizeof *CP.mapa;
    CP.orden = malloc(tabla_m);
    CP.mapa = malloc(tabla_m);
    if (!CP.tabla || !CP.t || !CP.p || !CP.orden || !CP.mapa) goto mal;
    memset(CP.orden, 0xFF, tabla_m);
    memset(CP.mapa, 0xFF, tabla_m);
    for (uint32_t m = 0; m < CP.nmodelos; m++) {
        char nombre[24];
        snprintf(nombre, sizeof nombre, "%u.p11m", numero[m]);
        if (!cp_abrir(&cuerpo, dir, nombre) || cuerpo.pspm.n < 4) goto mal;
        const uint8_t *r = cuerpo.pspm.p, *fin = r + cuerpo.pspm.n;
        const uint32_t nr = cp_u32(r);
        r += 4;
        if (nr > CP_MAX) goto mal;
        static uint32_t visto[CP_MAX][3];
        for (uint32_t pos = 0; pos < nr; pos++) {
            if (fin - r < 36) goto mal;
            const uint32_t lib = cp_u32(r);
            const int32_t sec = (int32_t)cp_u32(r + 4);
            const uint8_t *reg = r + 8;
            const uint32_t nodo = cp_u32(reg), cat = cp_u32(reg + 4), vsz = cp_u32(reg + 12);
            const uint32_t nv = cp_u32(reg + 16), nslots = cp_u32(reg + 20);
            if (nslots > 8 || !vsz || vsz > 64 || nv > 4096) goto mal;
            const uint32_t largo = 28 + nslots * 52 + nv * vsz, paso = 8 + largo + (-(nv * vsz) & 3);
            if ((size_t)(fin - r) < paso) goto mal;
            visto[pos][0] = nodo; visto[pos][1] = cat; visto[pos][2] = 0;
            for (uint32_t q = 0; q < pos; q++)
                if (visto[q][0] == nodo && visto[q][1] == cat) visto[pos][2]++;
            /* el mismo trozo (bytes y repeticion dentro del cuerpo) vale para varios cuerpos */
            const uint64_t h = cp_fnv(reg, largo);
            uint32_t k = 0;
            while (k < CP.ntrozos && !(clave[k].h == h && clave[k].rep == visto[pos][2])) k++;
            if (k == CP.ntrozos) {
                if (k == CP_MAX) goto mal;
                cp_trozo *t = &CP.t[k];
                clave[k].h = h; clave[k].rep = visto[pos][2];
                t->nodo = nodo; t->cat = cat; t->vtype = cp_u32(reg + 8); t->vsize = vsz; t->nverts = nv;
                t->nslots = nslots; t->mano = cp_u32(reg + 24);
                for (uint32_t s = 0; s < nslots; s++) {
                    memcpy(&t->slot[s], reg + 28 + s * 52, sizeof t->slot[s]);
                    if (t->slot[s].hueso >= 19) goto mal;
                }
                for (uint32_t i = 0; i < nv; i++) {
                    const uint8_t *raw = reg + 28 + nslots * 52 + (size_t)i * vsz;
                    cp_hash *e = cp_slot(cp_fnv(raw, vsz));
                    cp_anotar(cp_fnv(raw, vsz));
                    if (!e->h) { e->h = cp_fnv(raw, vsz); if (++usados > CP.tabla_n / 2) goto mal; }
                    e->mask[k >> 6] |= 1ull << (k & 63);
                    /* posicion (int16 x3, al final del vertice): los dorsales y escudos la copian */
                    const uint64_t hp = cp_fnv(raw + vsz - 6, 6);
                    e = cp_slot(hp);
                    if (!e->h) { e->h = hp; if (++usados > CP.tabla_n / 2) goto mal; }
                }
                uint32_t x = 0;
                while (x < CP.nvtipos && CP.vtipos[x] != t->vtype) x++;
                if (x == CP.nvtipos) CP.vtipos[CP.nvtipos++] = t->vtype;
                CP.ntrozos++;
            }
            int pieza = -1;
            if (lib == 1) {
                if (sec < 0 || sec >= manos.npiezas) goto mal;
                pieza = cp_guardar(&manos.piezas[sec]);
            } else if ((lib & 0xFF) == 3) {          /* mano (indice en lib>>8) y banda de muneca */
                if ((int)(lib >> 8) >= manos.npiezas || !manos.piezas[lib >> 8].d ||
                    sec < 0 || sec >= cuerpo.npiezas) goto mal;
                pieza = cp_juntar(&manos.piezas[lib >> 8], &cuerpo.piezas[sec]);
            } else if (lib == 2) {
                if (sec >= cuerpo.npiezas) goto mal;
                pieza = sec < 0 ? cp_guardar(&guantes.piezas[0]) : cp_juntar(&guantes.piezas[0], &cuerpo.piezas[sec]);
            } else if (sec >= 0) {
                if (sec >= cuerpo.npiezas) goto mal;
                pieza = cp_guardar(&cuerpo.piezas[sec]);
            }
            CP.orden[(size_t)m * CP_MAX + k] = (int16_t)pos;
            CP.mapa[(size_t)m * CP_MAX + k] = (int16_t)pieza;
            r += paso;
        }
        free(cuerpo.raw);
    }
    /* de filas de CP_MAX a filas de ntrozos */
    for (uint32_t m = 1; m < CP.nmodelos; m++) {
        memmove(CP.orden + (size_t)m * CP.ntrozos, CP.orden + (size_t)m * CP_MAX, CP.ntrozos * sizeof *CP.orden);
        memmove(CP.mapa + (size_t)m * CP.ntrozos, CP.mapa + (size_t)m * CP_MAX, CP.ntrozos * sizeof *CP.mapa);
    }
    free(manos.raw);
    free(guantes.raw);
    fprintf(stderr, "[cuerpo] %s: %u cuerpos, %u trozos PSP, %u piezas PS2\n", dir, CP.nmodelos,
            CP.ntrozos, CP.npiezas);
    return 1;
mal:
    fprintf(stderr, "[cuerpo] modelos no validos o ilegibles: %s (se deja el cuerpo PSP)\n", dir);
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

static void cp_compartido(vshared *sh, const draw_ctx *c) {
    sh->su = sh->sv = 1.0f; sh->ou = sh->ov = 0.0f;
    sh->tw = (float)c->tex.w; sh->th = (float)c->tex.h;
    sh->ambient = (S.cmd[C_MATAMBIENT] & 0xFFFFFFu) | ((S.cmd[C_MATALPHA] & 0xFFu) << 24);
    sh->screen = 0;
    sh->fog = c->fog;
    sh->lit = (int)(S.cmd[C_LIGHTING] & 1) && !c->clear;
    if (sh->lit) vshared_lights(sh);
    else {
        sh->nlights = 0; sh->mat_update = 0; sh->alpha = 0.0f; sh->nsign = 1.0f;
        for (int k = 0; k < 3; k++)
            sh->emissive[k] = sh->ambient_g[k] = sh->mat_amb[k] = sh->mat_dif[k] = 0.0f;
    }
    if (c->fog) {
        for (int k = 0; k < 4; k++)
            sh->fog_z[k] = S.view[2] * S.world[k * 3] + S.view[5] * S.world[k * 3 + 1] +
                          S.view[8] * S.world[k * 3 + 2] + (k == 3 ? S.view[11] : 0.0f);
        sh->fog_end = f24(S.cmd[C_FOGEND]);
        sh->fog_scale = f24(S.cmd[C_FOGSCALE]);
    }
    vshared_matrix(sh);
}

/* Vertice para el vertex pull: formato del GE con 8 pesos, uv, normal y posicion en float; el
 * shader mezcla los huesos, ilumina y aplica la niebla. Una primitiva admite 8 huesos: la pieza
 * se parte en lotes, indexados. */
typedef struct { float w[8], uv[2], n[3], p[3]; } cp_gv;
#define CP_GVT (3u | 3u << 5 | 3u << 7 | 3u << 9 | 7u << 14 | 2u << 11)
typedef struct { uint32_t vert, nverts, idx, nidx; uint8_t nh, h[8]; } cp_lote;
typedef struct {
    int hecho, nl;
    cp_lote *l;
    cp_gv *v;
    uint32_t *origen;            /* vertice de la pieza del que sale cada uno (formas) */
    uint16_t *ix;
} cp_malla;
static cp_malla cp_mallas[CP_MAX][2];          /* [1]: sin los triangulos de piel bajo el puno */

static const cp_malla *cp_malla_de(uint32_t i) {
    const cp_pieza *p = &CP.p[i];
    const int bajo_puno = CP.puno > 0.0f && p->clase == 0;
    cp_malla *m = &cp_mallas[i][bajo_puno];
    if (m->hecho) return m;
    m->v = malloc((size_t)p->nverts * sizeof *m->v);
    m->origen = malloc((size_t)p->nverts * sizeof *m->origen);
    m->ix = malloc((size_t)p->nverts * sizeof *m->ix);
    m->l = malloc((size_t)(p->nverts / 3 + 1) * sizeof *m->l);
    if (!m->v || !m->origen || !m->ix || !m->l) return NULL;
    uint32_t nv = 0, ni = 0;
    cp_lote *l = NULL;
    for (uint32_t k = 0; k + 2 < p->nverts; k += 3) {
        const cp_vert *t = &p->v[k];
        if (bajo_puno && fabsf(t[0].p[0]) >= CP.puno && fabsf(t[1].p[0]) >= CP.puno &&
            fabsf(t[2].p[0]) >= CP.puno)
            continue;
        uint8_t nuevos[12];
        int nn = 0;
        for (int a = 0; a < 3; a++)
            for (int j = 0; j < 4; j++) {
                if (t[a].w[j] == 0.0f) continue;
                int ya = 0;
                for (int h = 0; l && h < l->nh; h++) ya |= l->h[h] == t[a].j[j];
                for (int h = 0; h < nn; h++) ya |= nuevos[h] == t[a].j[j];
                if (!ya) nuevos[nn++] = t[a].j[j];
            }
        if (l && !l->nidx && l->nh + nn > 8) return NULL;    /* un triangulo con mas de 8 huesos */
        if (!l || l->nh + nn > 8) {                  /* lote nuevo: se recuentan sus huesos */
            l = &m->l[m->nl++];
            l->vert = nv; l->idx = ni; l->nverts = l->nidx = 0; l->nh = 0;
            k -= 3;
            continue;
        }
        for (int h = 0; h < nn; h++) l->h[l->nh++] = nuevos[h];
        for (int a = 0; a < 3; a++) {
            const cp_vert *s = &t[a];
            cp_gv g;
            memset(&g, 0, sizeof g);
            for (int j = 0; j < 4; j++) {
                if (s->w[j] == 0.0f) continue;
                for (int h = 0; h < l->nh; h++)
                    if (l->h[h] == s->j[j]) g.w[h] += s->w[j];
            }
            memcpy(g.uv, s->uv, sizeof g.uv);
            memcpy(g.n, s->n, sizeof g.n);
            memcpy(g.p, s->p, sizeof g.p);
            uint32_t q = 0;
            for (; q < l->nverts; q++) {             /* mismo vertice y mismas formas */
                if (memcmp(&m->v[l->vert + q], &g, sizeof g)) continue;
                const uint32_t o = m->origen[l->vert + q];
                int igual = 1;
                for (int f = 0; p->d && f < CP_NFORMAS; f++)
                    igual &= !memcmp(p->d + 3 * ((size_t)f * p->nverts + o),
                                     p->d + 3 * ((size_t)f * p->nverts + k + a), 3 * sizeof *p->d);
                if (igual) break;
            }
            if (q == l->nverts) {
                m->v[nv] = g;
                m->origen[nv++] = k + (uint32_t)a;
                l->nverts++;
            }
            m->ix[ni++] = (uint16_t)q;
            l->nidx++;
        }
    }
    m->hecho = 1;
    return m;
}

/* El estado ya esta puesto (identidad como mundo). 0 si no se pudo por GPU. */
static int cp_dibujar_gpu(uint32_t i) {
    if (!G.on || !pull_wanted() || xf_wanted() < 2) return 0;
    static cp_gv formas[30000];
    const cp_pieza *p = &CP.p[i];
    const cp_malla *m = cp_malla_de(i);
    if (!m) return 0;
    S.cmd[C_VTYPE] = CP_GVT;
    vformat f;
    vformat_decode(S.cmd[C_VTYPE], &f);
    if (f.size != (int)sizeof(cp_gv)) return 0;
    for (int n = 0; n < m->nl; n++) {
        const cp_lote *l = &m->l[n];
        if (!l->nidx) continue;
        memset(S.bone, 0, sizeof S.bone);
        for (int h = 0; h < l->nh; h++) {
            if (!(CP.hay_hueso >> l->h[h] & 1)) continue;
            for (int r = 0; r < 3; r++)              /* 3x4 por filas a columnas del GE */
                for (int c = 0; c < 4; c++) S.bone[h * 12 + c * 3 + r] = CP.hueso[l->h[h]][r * 4 + c];
        }
        g_state_ver++;
        draw_ctx c;
        if (!draw_setup(&c)) return 1;
        vshared sh;
        cp_compartido(&sh, &c);
        pvw_matrix(g_xf_m);
        const cp_gv *v = m->v + l->vert;
        if (p->d) {                                  /* como el juego: base + suma de peso x forma */
            memcpy(formas, v, (size_t)l->nverts * sizeof *v);
            for (uint32_t q = 0; q < l->nverts; q++) {
                const uint32_t o = m->origen[l->vert + q];
                const cp_vert *s = &p->v[o];
                int lado = 0;                        /* los dos guantes van en una pieza: manda el hueso */
                for (int j = 0; j < 4; j++) if (s->w[j] > 0.0f && s->j[j] == 18) lado = 1;
                const float *w = CP.pesos + lado * CP_NFORMAS;
                for (int fo = 0; fo < CP_NFORMAS; fo++) {
                    if (w[fo] == 0.0f) continue;
                    const float *d = p->d + 3 * ((size_t)fo * p->nverts + o);
                    for (int e = 0; e < 3; e++) formas[q].p[e] += w[fo] * d[e];
                }
            }
            v = formas;
        }
        g_pull_host = (const uint8_t *)v;
        g_pull_pesos_float = 1;
        g_xf_prim = 0;
        g_xf_bone = -1;
        const int ok = gl_draw_pull(&c, 3, l->nidx, &f, &sh, 2, (const uint8_t *)(m->ix + l->idx));
        g_pull_host = NULL;
        g_pull_pesos_float = 0;
        pull_cache_drop();
        if (!ok) return 0;
    }
    return 1;
}

static void cp_estado(uint32_t i) {
    const cp_pieza *p = &CP.p[i];
    S = CP.hay_propio[i] ? CP.propio[i] : CP.estado[p->clase];
    g_clut_gen++; g_state_ver++;
    static const float ident[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
    memcpy(S.world, ident, sizeof S.world);
    S.cmd[C_TEXSCALEU] = S.cmd[C_TEXSCALEV] = cp_reg_f(1.0f);
    S.cmd[C_TEXOFFSETU] = S.cmd[C_TEXOFFSETV] = 0;
}

static void cp_pieza_dibujar(uint32_t i) {
    static uint8_t buf[30000 * 32];
    const cp_pieza *p = &CP.p[i];
    if (!CP.hay_propio[i] && !CP.hay_clase[p->clase]) return;
    cp_estado(i);
    if (cp_dibujar_gpu(i)) return;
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
    cp_estado(i);
    S.cmd[C_VTYPE] = 3u | 3u << 5 | 3u << 7;     /* uv, normal y posicion float */
    vformat f;
    vformat_decode(S.cmd[C_VTYPE], &f);
    draw_ctx c;
    if (f.size != 32 || !draw_setup(&c)) return;
    vshared sh;
    cp_compartido(&sh, &c);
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
static void cp_flush_(void);
/* Manchas de la ropa. Cada una es un punto del cuerpo en reposo (el que toco el cesped), asi que va pegada
 * a la tela en cualquier pose. Otra caida en el mismo sitio la oscurece; no salen de MG_MANCHAS. */
static float cp_radio(void) { return cp_alto * (wx_clima() ? 0.13f : 0.095f); }

static void cp_manchar(mg_jug *j, const float *p) {
    const float r = cp_radio();
    if (r <= 0.0f) return;
    for (int i = 0; i < j->nman; i++) {
        const float dx = p[0] - j->mp[i][0], dy = p[1] - j->mp[i][1], dz = p[2] - j->mp[i][2];
        if (dx*dx + dy*dy + dz*dz > r*r*0.5f) continue;
        if (j->mf[i] < 1.0f) { j->mf[i] = j->mf[i] + 0.2f > 1.0f ? 1.0f : j->mf[i] + 0.2f; j->verman++; }
        return;
    }
    if (j->nman == MG_MANCHAS) return;
    memcpy(j->mp[j->nman], p, sizeof j->mp[0]);
    j->mf[j->nman++] = 0.9f;
    j->verman++;
}

/* Malla de las manchas de un jugador: los triangulos cercanos, subdivididos, con la opacidad por vertice.
 * Se rehace solo cuando cambian las manchas o las piezas. */
typedef struct { float w[8], uv[2]; uint32_t col; float n[3], p[3]; } cp_mv;
#define CP_MVT (CP_GVT | 7u << 2)
#define CP_MV_MAX 24000
typedef struct { uint32_t vert, nverts; uint8_t nh, h[8]; } cp_mlote;
typedef struct { uint32_t nodo, firma; int nv, nl; cp_mv *v; cp_mlote l[96]; } cp_capa;
static cp_capa cp_capas[MG_JUG];

/* Opacidad en un punto en reposo: mancha irregular y difuminada, fija a la tela. */
static float cp_opacidad(const mg_jug *j, const float *p, float r) {
    const float e = 14.0f / r;
    const float grano = 0.55f * sinf(p[0]*e*1.7f + p[1]*e*0.9f + p[2]*e*1.3f) * sinf(p[1]*e*1.9f - p[0]*e*0.6f)
                      + 0.45f * sinf(p[2]*e*3.1f + p[0]*e*2.3f) * sinf(p[1]*e*2.7f + p[2]*e*0.8f);
    float o = 0.0f;
    for (int i = 0; i < j->nman; i++) {
        const float dx = p[0] - j->mp[i][0], dy = (p[1] - j->mp[i][1]) * 0.75f, dz = p[2] - j->mp[i][2];
        float d = sqrtf(dx*dx + dy*dy + dz*dz) / r + 0.2f * grano;
        if (d >= 1.0f) continue;
        float t = (1.0f - d) / 0.85f;                       /* borde ancho y suave */
        if (t > 1.0f) t = 1.0f;
        t = t * t * (3.0f - 2.0f * t) * j->mf[i] * (0.85f + 0.15f * grano);
        if (t > o) o = t;
    }
    return o;
}

static void cp_capa_hacer(cp_capa *c, const mg_jug *j, uint32_t npiezas) {
    const float r = cp_radio();
    const int mal = wx_clima() != 0;
    /* El color multiplica a la tela: blanco no cambia nada y el barro la oscurece hacia marron sin taparla. */
    /* Con lluvia o nieve, barro cafe y mas cargado; en seco, tierra con algo de verde y mas leve. R, G, B. */
    static const float tonos[2][3] = { { 0.56f, 0.52f, 0.32f }, { 0.48f, 0.37f, 0.27f } };
    const float *barro = tonos[mal];
    const float tope = mal ? 0.85f : 0.65f;
    c->nv = c->nl = 0;
    cp_mlote *l = NULL;
    for (uint32_t i = 0; i < npiezas; i++) {
        if (!CP.quiero[i] || CP.p[i].nodo == 0x7B || CP.p[i].clase == 3) continue;
        const cp_pieza *p = &CP.p[i];
        for (uint32_t k = 0; k + 2 < p->nverts; k += 3) {
            const cp_vert *t = &p->v[k];
            float lado = 0.0f;
            for (int a = 0; a < 3; a++) {
                const float *x = t[a].p, *y = t[(a + 1) % 3].p;
                const float d = sqrtf((x[0]-y[0])*(x[0]-y[0]) + (x[1]-y[1])*(x[1]-y[1]) + (x[2]-y[2])*(x[2]-y[2]));
                if (d > lado) lado = d;
            }
            int cerca = 0;
            for (int m = 0; m < j->nman && !cerca; m++) {
                float q = 0.0f;
                for (int e = 0; e < 3; e++) {
                    const float d = (t[0].p[e] + t[1].p[e] + t[2].p[e]) / 3.0f - j->mp[m][e];
                    q += d * d;
                }
                cerca = sqrtf(q) < r * 1.6f + lado;
            }
            if (!cerca) continue;
            uint8_t nuevos[12];
            int nn = 0;
            for (int pasada = 0; pasada < 2; pasada++) {
                nn = 0;
                for (int a = 0; a < 3; a++)
                    for (int h = 0; h < 4; h++) {
                        if (t[a].w[h] == 0.0f) continue;
                        int ya = 0;
                        for (int q = 0; l && q < l->nh; q++) ya |= l->h[q] == t[a].j[h];
                        for (int q = 0; q < nn; q++) ya |= nuevos[q] == t[a].j[h];
                        if (!ya) nuevos[nn++] = t[a].j[h];
                    }
                if (l && l->nh + nn <= 8 && l->nverts < 3000) break;
                if (c->nl == 96) return;
                l = &c->l[c->nl++];
                l->vert = (uint32_t)c->nv; l->nverts = 0; l->nh = 0;
            }
            if (nn > 8) continue;
            int div = (int)ceilf(lado / (r * 0.3f));
            div = div < 1 ? 1 : div > 6 ? 6 : div;
            if (c->nv + div * div * 3 > CP_MV_MAX) return;
            for (int h = 0; h < nn; h++) l->h[l->nh++] = nuevos[h];
            static cp_mv g[7][7];
            for (int f = 0; f <= div; f++)
                for (int q = 0; q <= div - f; q++) {
                    const float b[3] = { 1.0f - (float)(f + q) / (float)div, (float)f / (float)div, (float)q / (float)div };
                    cp_mv *o = &g[f][q];
                    memset(o, 0, sizeof *o);
                    for (int a = 0; a < 3; a++) {
                        for (int e = 0; e < 3; e++) { o->p[e] += b[a] * t[a].p[e]; o->n[e] += b[a] * t[a].n[e]; }
                        for (int h = 0; h < 4; h++)
                            for (int s = 0; s < l->nh; s++)
                                if (t[a].w[h] != 0.0f && l->h[s] == t[a].j[h]) o->w[s] += b[a] * t[a].w[h];
                    }
                    const float k = tope * cp_opacidad(j, o->p, r);
                    o->col = 0xFF000000u;
                    for (int e = 0; e < 3; e++) o->col |= (uint32_t)(255.0f * (1.0f - k * (1.0f - barro[e])) + 0.5f) << 8 * e;
                }
            for (int f = 0; f < div; f++)
                for (int q = 0; q < div - f; q++) {
                    const cp_mv *tri[6] = { &g[f][q], &g[f + 1][q], &g[f][q + 1],
                                            &g[f + 1][q], f + q + 2 <= div ? &g[f + 1][q + 1] : NULL, &g[f][q + 1] };
                    for (int s = 0; s < 6; s += 3) {
                        if (!tri[s + 1] || (tri[s]->col & tri[s + 1]->col & tri[s + 2]->col) == 0xFFFFFFFFu) continue;
                        for (int a = 0; a < 3; a++) c->v[c->nv++] = *tri[s + a];
                        l->nverts += 3;
                    }
                }
        }
    }
}

/* Se dibuja sobre la ropa y sus calcos: solo oscurece y el numero se sigue leyendo. */
static void cp_manchas(uint32_t nodo, uint32_t npiezas) {
    if (!nodo || !mg_on() || !G.on || !pull_wanted() || xf_wanted() < 2) return;
    mg_jug *j = mg_jugador(nodo, 0);
    if (!j || !j->nman) return;
    uint32_t base = 0;
    while (base < npiezas && !(CP.quiero[base] && CP.p[base].nodo == 0x68)) base++;
    if (base == npiezas) return;
    const int idx = (int)(j - MG.j);
    cp_capa *capa = &cp_capas[idx];
    uint32_t firma = 2166136261u ^ (uint32_t)j->verman ^ (uint32_t)(wx_clima() != 0) << 20;
    for (uint32_t i = 0; i < npiezas; i++) firma = (firma ^ (CP.quiero[i] ? i + 1u : 0u)) * 16777619u;
    if (!capa->v && !(capa->v = malloc(CP_MV_MAX * sizeof *capa->v))) return;
    if (capa->nodo != nodo || capa->firma != firma) {
        cp_capa_hacer(capa, j, npiezas);
        capa->nodo = nodo; capa->firma = firma;
    }
    static uint16_t ix[3072];
    for (int i = 0; i < 3072; i++) ix[i] = (uint16_t)i;
    cp_estado(base);
    S.cmd[C_VTYPE] = CP_MVT;
    S.cmd[C_LIGHTING] &= ~1u;                               /* el color del vertice tal cual: es un factor */
    S.cmd[C_FOGENABLE] &= ~1u;
    S.cmd[C_ZWRITEDISABLE] = 1;
    vformat f;
    vformat_decode(S.cmd[C_VTYPE], &f);
    if (f.size != (int)sizeof(cp_mv)) return;
    int adelantada = 0;
    for (int n = 0; n < capa->nl; n++) {
        const cp_mlote *l = &capa->l[n];
        if (!l->nverts) continue;
        memset(S.bone, 0, sizeof S.bone);
        for (int h = 0; h < l->nh; h++) {
            if (!(CP.hay_hueso >> l->h[h] & 1)) continue;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) S.bone[h * 12 + c * 3 + r] = CP.hueso[l->h[h]][r * 4 + c];
        }
        if (!adelantada) { cp_adelantar(); cp_adelantar(); adelantada = 1; }   /* por delante de los calcos */
        g_state_ver++;
        draw_ctx c;
        if (!draw_setup(&c)) return;
        c.textured = 0; c.atest = 0; c.zwrite = 0; c.gouraud = 1;
        c.blend = 1; c.blend_a = 0; c.blend_b = 10; c.blend_eq = 0; c.fix_b = 0;   /* tela x color */
        vshared sh;
        cp_compartido(&sh, &c);
        pvw_matrix(g_xf_m);
        g_pull_host = (const uint8_t *)(capa->v + l->vert);
        g_pull_pesos_float = 1;
        g_xf_prim = 0;
        g_xf_bone = -1;
        const int ok = gl_draw_pull(&c, 3, l->nverts, &f, &sh, 2, (const uint8_t *)ix);
        g_pull_host = NULL;
        g_pull_pesos_float = 0;
        pull_cache_drop();
        if (!ok) return;
    }
}

/* Vertices (uno de cada seis) que tocan el cesped: si el jugador avanza, marcan. */
static void cp_contacto(uint32_t nodo, uint32_t npiezas) {
    const uint32_t vb = psp_display_vblanks();
    mg_jug *j = mg_jugador(nodo, 1);
    if (!j || j->vblank == vb) return;
    j->vblank = vb;
    const float *g = g_campo;
    float Bx = 0, Bz = 0; int Bn = 0;
    float sx = 0, sz = 0, min = 1e9f, x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    int n = 0;
    const float *toca[MG_HUESOS] = { 0 };       /* de cada hueso, el vertice en reposo que mas toca */
    float toca_alto[MG_HUESOS];
    for (uint32_t i = 0; i < npiezas; i++) {
        if (!CP.quiero[i]) continue;
        for (uint32_t k = 0; k < CP.p[i].nverts; k += 6) {
            const cp_vert *v = &CP.p[i].v[k];
            int d = 0;
            for (int a = 1; a < 4; a++) if (v->w[a] > v->w[d]) d = a;
            const uint32_t b = v->j[d];
            if (b >= MG_HUESOS || !(CP.hay_hueso >> b & 1)) continue;
            const float *h = CP.hueso[b];
            float q[3];
            for (int r = 0; r < 3; r++) q[r] = h[r*4]*v->p[0] + h[r*4+1]*v->p[1] + h[r*4+2]*v->p[2] + h[r*4+3] - g[9+r];
            const float alto = -(g[3]*q[0] + g[4]*q[1] + g[5]*q[2]);
            Bx += g[0]*q[0] + g[1]*q[1] + g[2]*q[2]; Bz += g[6]*q[0] + g[7]*q[1] + g[8]*q[2]; Bn++;
            if (alto < min) min = alto;
            if (alto > MG_TOCA || MG_PIES >> b & 1) continue;
            if (CP.p[i].nodo != 0x7B && (!toca[b] || alto < toca_alto[b])) { toca[b] = v->p; toca_alto[b] = alto; }
            const float x = g[0]*q[0] + g[1]*q[1] + g[2]*q[2], z = g[6]*q[0] + g[7]*q[1] + g[8]*q[2];
            sx += x; sz += z; n++;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (z < z0) z0 = z;
            if (z > z1) z1 = z;
        }
    }
    if (!Bn) return;
    const float bx = Bx / (float)Bn, bz = Bz / (float)Bn;          /* centro del cuerpo en la cancha */
    /* La direccion la da el cuerpo, no el punto que roza (ese salta de una parte a otra). Se guarda donde
     * estaba antes de tocar el suelo, para contar con la carrera con la que entra. */
    if (!j->tocando) {
        const float ex = bx - j->ax, ez = bz - j->az;
        if (!j->muestras || ex*ex + ez*ez > 1600.0f) { j->px = j->ax = bx; j->pz = j->az = bz; j->muestras = 1; j->avb = vb; }
        else if (vb - j->avb >= 8) { j->px = j->ax; j->pz = j->az; j->ax = bx; j->az = bz; j->avb = vb; }
    }
    /* Una barrida es una sola raya recta. El contacto puede faltar unos cuadros (cambia la parte del
     * cuerpo que roza) sin que sea otra barrida. */
    if (!n || min < MG_HUNDIDO) { if (vb - j->visto > 8) j->tocando = 0; return; }
    const float x = sx / (float)n, z = sz / (float)n;
    const float e = x1 - x0 < z1 - z0 ? x1 - x0 : z1 - z0;
    const float sdx = x - j->x, sdz = z - j->z;
    if (!j->tocando || sdx*sdx + sdz*sdz > 1600.0f) {              /* empieza otra, o salto de toma */
        j->tocando = 1; j->marca = -1;
        j->ix = x; j->iz = z; j->ancho = 5.6f;
        j->bx0 = bx; j->bz0 = bz;
    }
    j->x = x; j->z = z; j->visto = vb;
    float ux = bx - j->px, uz = bz - j->pz;                        /* hacia donde se movio */
    const float ul = sqrtf(ux*ux + uz*uz);
    if (ul < 1.0f) return;
    ux /= ul; uz /= ul;
    const float largo = (bx - j->bx0) * ux + (bz - j->bz0) * uz;   /* cuanto se arrastro */
    if (largo < 8.0f) return;                                      /* sin recorrido no hay marca */
    if (j->marca < 0)                                              /* barrida nueva: se ensucia la ropa */
        for (int b = 0; b < MG_HUESOS; b++)
            if (toca[b]) cp_manchar(j, toca[b]);
    const float fx = j->ix + ux * largo, fz = j->iz + uz * largo;
    const float w = e < 8.0f ? 5.6f : e < 14.0f ? e * 0.7f : 9.8f;
    if (w > j->ancho) j->ancho = w;
    if (j->marca < 0) j->marca = mg_marcar(j->ix, j->iz, fx, fz, j->ancho);
    else MG.m[j->marca] = (mg_marca){ j->ix, j->iz, fx, fz, j->ancho };
}

static void cp_flush(void) {
    GF_FASE(GF_CUERPO);
    if (!CP.activo) return;
    if (!gp_on()) { cp_flush_(); return; }
    const uint64_t t0 = gl_now();
    cp_flush_();
    GP.cuerpo_ns += gl_now() - t0;
}

static void cp_flush_(void) {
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
    const uint32_t npiezas = CP.npiezas;
    const uint32_t nodo = CP.nodo;
    if (nodo && mg_campo_vale()) cp_contacto(nodo, npiezas);
    CP.nodo = 0;
    for (uint32_t i = 0; i < npiezas; i++)
        if (CP.quiero[i] && CP.p[i].nodo == 0x68) cp_pieza_dibujar(i);
    for (int i = 0; i < CP.nret; i++)
        if (CP.ret[i].calco == 1) cp_retenida(i);
    for (uint32_t i = 0; i < npiezas; i++)
        if (CP.quiero[i] && CP.p[i].nodo != 0x68) cp_pieza_dibujar(i);
    for (int i = 0; i < CP.nret; i++)
        if (CP.ret[i].calco != 1) cp_retenida(i);
    cp_manchas(nodo, npiezas);                 /* lo ultimo: el barro cae tambien sobre el numero */
    CP.nret = 0;
    CP.repitiendo = 0;
    S = vuelta;
    g_clut_gen++; g_state_ver++;
    pull_cache_drop();
}

/* Que trozos casan con una primitiva, ya resuelto. Buscar sus vertices uno a uno en la tabla (72 bytes por
 * casilla) fallaba la cache del procesador en cada jugador y cuadro; basta comprobar que los indices y el
 * tramo de vertices siguen siendo los mismos bytes (lectura seguida). */
typedef struct {
    uint32_t vt, count, min, n;      /* sin direcciones: el juego puede mover los datos de un cuadro a otro */
    uint64_t hi, hv, mask[CP_PAL];
} cp_memo;
static cp_memo cp_memos[4096];
/* Lo mismo, cuando el juego dice que modelo dibuja: basta el modelo, la direccion de los datos, el formato
 * y el primer vertice (por si el juego carga otro modelo en la misma direccion). */
typedef struct { uint32_t modelo, vaddr, vt, count; uint64_t h0, mask[CP_PAL]; } cp_id;
static cp_id cp_ids[16384];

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
    /* Solo los formatos de los trozos PSP pueden casar: el resto de la escena no se resume. */
    uint32_t x = 0;
    while (x < CP.nvtipos && CP.vtipos[x] != vt) x++;
    es = es && x < CP.nvtipos;
    const uint32_t largo_ix = f.idx ? count * (f.idx == 1 ? 1u : f.idx == 2 ? 2u : 4u) : 0;
    cp_memo *me = NULL;
    cp_id *id = NULL;
    uint64_t h0 = 0;
    int por_id = 0;
    uint64_t hi = 0;
    int sabido = 0;
    if (es && CP.modelo && f.idx != 4) {
        const uint32_t i0 = f.idx == 1 ? ip[0] : f.idx == 2 ? (uint32_t)rdu16(ip) : 0u;
        const uint8_t *v0 = ge_host_ptr(S.vaddr + i0 * stride, (uint32_t)f.size);
        if (v0) {
            h0 = cp_fnv(v0, (uint32_t)f.size);
            id = &cp_ids[(((uint64_t)CP.modelo << 32 ^ S.vaddr ^ h0 ^ count) * 0x9E3779B97F4A7C15ull) >> 50];
            por_id = id->modelo == CP.modelo && id->vaddr == S.vaddr && id->vt == vt && id->count == count && id->h0 == h0;
            if (por_id) { memcpy(mask, id->mask, sizeof mask); sabido = 1; }
        }
    }
    if (es && !por_id) {                        /* casilla: indices, formato y primer vertice */
        const uint32_t i0 = f.idx == 1 ? ip[0] : f.idx == 2 ? (uint32_t)rdu16(ip) : 0u;
        const uint8_t *v0 = f.idx == 4 ? NULL : ge_host_ptr(S.vaddr + i0 * stride, (uint32_t)f.size);
        if (v0) {
            hi = largo_ix ? cp_fnv(ip, largo_ix) : 0;
            me = &cp_memos[(cp_fnv(v0, (uint32_t)f.size) ^ hi ^ vt ^ count) & 4095u];
        }
    }
    if (!por_id && me && me->count == count && me->vt == vt && me->hi == hi) {
        const uint8_t *tramo = ge_host_ptr(S.vaddr + me->min * stride, me->n * stride);
        sabido = tramo && cp_fnv(tramo, me->n * stride) == me->hv;
        if (sabido) memcpy(mask, me->mask, sizeof mask);
    }
    uint32_t imin = ~0u, imax = 0;
    for (uint32_t i = 0; es && !sabido && i < count; i++) {
        uint32_t idx = i;
        if (f.idx == 1) idx = ip[i];
        else if (f.idx == 2) idx = (uint32_t)rdu16(ip + i * 2);
        else if (f.idx) memcpy(&idx, ip + i * 4, 4);
        const uint8_t *v = ge_host_ptr(S.vaddr + idx * stride, (uint32_t)f.size);
        if (!v) { es = 0; break; }
        const uint64_t h = cp_fnv(v, (uint32_t)f.size);
        const cp_hash *e = cp_quiza(h) ? cp_slot(h) : NULL;
        if (!e || e->h != h) { es = 0; break; }
        uint64_t queda = 0;
        for (int w = 0; w < CP_PAL; w++) queda |= mask[w] &= e->mask[w];
        es = queda != 0;
        if (idx < imin) imin = idx;
        if (idx > imax) imax = idx;
    }
    if (es && id && !por_id) {
        id->modelo = CP.modelo; id->vaddr = S.vaddr; id->vt = vt; id->count = count; id->h0 = h0;
        memcpy(id->mask, mask, sizeof mask);
    }
    if (es && me && !sabido && (uint64_t)(imax - imin + 1) * stride <= 0x10000u) {
        const uint32_t n = imax - imin + 1;
        const uint8_t *tramo = ge_host_ptr(S.vaddr + imin * stride, n * stride);
        if (tramo) {
            me->vt = vt; me->count = count;
            me->min = imin; me->n = n;
            me->hi = hi;
            me->hv = cp_fnv(tramo, n * stride);
            memcpy(me->mask, mask, sizeof mask);
        }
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
    cp_nodos[r] = nodo;
    psp_write32(cur, CP_MARCA | r);
    psp_write32(lista + 8, cur + 4);
}

/* El juego dice que modelo va a dibujar (enganches "site" en la llamada 0x08824A08 -> 0x088128EC, con el
 * modelo en $a0, y justo despues). Con eso cada primitiva se conoce sin recorrer sus vertices. */
static uint32_t cp_modelos_marca[CP_MARCAS];
static void cp_poner_modelo(uint32_t modelo) {
    static unsigned n;
    if (!cp_on()) return;
    const uint32_t lista = psp_read32(0x08BB7EC0u);
    const uint32_t cur = lista ? psp_read32(lista + 8) : 0;
    if (!cur) return;
    const unsigned r = n++ % CP_MARCAS;
    cp_modelos_marca[r] = modelo;
    psp_write32(cur, CP_MODELO | r);
    psp_write32(lista + 8, cur + 4);
}
static void cp_modelo_ini(void) { cp_poner_modelo(psp_cpu.r[PSP_REG_A0]); }
static void cp_modelo_fin(void) { cp_poner_modelo(0); }
void (*psp_site_modelo_marca)(void) = cp_modelo_ini;
void (*psp_site_modelo_fin)(void) = cp_modelo_fin;

/* Lado del dibujo: la marca cierra el jugador anterior y fija los pesos del siguiente. */
static void cp_marca(uint32_t arg) {
    if ((arg & 0xFF0000u) == CP_MODELO && cp_on()) { CP.modelo = cp_modelos_marca[arg & 0xFF]; return; }
    if ((arg & 0xFF0000u) != CP_MARCA || !cp_on()) return;
    cp_flush();
    memcpy(CP.pesos, cp_marcas[arg & 0xFF], sizeof CP.pesos);
    CP.nodo = cp_nodos[arg & 0xFF];
}

/* Generado por allegrexrecomp con tools/hooks.txt. */
void (*psp_site_mano_marca)(void) = cp_mano_marca;

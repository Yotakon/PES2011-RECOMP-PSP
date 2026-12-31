/* Cesped de PS2 por estadio (tools/estadio_ps2_cesped.py). El juego carga los estadios de PSP sin
 * cambios; aqui se reconoce el estadio por sus texturas (FNV-1a del nivel 0 tal como estan en RAM) y,
 * al subir la textura del cesped, se sube la de PS2 de ese estadio repetida 2x2 (sus UV son el doble
 * de las de PSP). PES11_CESPED_PS2 = ruta del cesped_ps2.p11m. Incluido desde ge.c. */
#define CS_MAX      6           /* cespedes de PS2 */
#define CS_LADO     256
#define CS_NIVELES  9           /* 256 .. 1 */
/* m: grupos de estadio en los que aparece la textura (bits); todo a cero = el cesped de PSP. */
typedef struct { uint64_t h, m[2]; } cs_huella;
#define CS_GRUPOS   111         /* estadios de PS2 (indice en PS2_IDS) */
#define CS_MASCARAS 4
#define CS_MASCARA  128         /* lado de la mascara del corte */
#define CS_CORTE    100         /* texture.cesped = CS_CORTE + mascara */
#define CS_NIEVE    200         /* texture.cesped = CS_NIEVE + textura de nieve */
#define CS_NTEX     8           /* texturas de nieve */
#define CS_CAPAS    4           /* capas de nieve, en orden de dibujo */
typedef struct { float x, y, z, u, v; uint32_t col; } cs_vert;      /* vertice del p11m (vfmt 0) */

static struct {
    int listo, n, nhuellas, actual;
    const uint8_t *mascara[CS_MASCARAS];                  /* cadena RGBA8 128..1 */
    const uint8_t *verts, *indices;                       /* malla del corte (GEOM) */
    int itam;
    struct { int clase, mascara; uint32_t fi, ni, mal_fi, mal_ni, seco_fi, seco_ni; } grupo[CS_GRUPOS];   /* corte y cespedes */
    uint8_t lim[2][2][2];                                 /* [estacion][mal tiempo]{lo, hi} del corte */
    uint8_t lv[3];                                        /* intensidad de cada grupo en este cuadro */
    struct { int tex; uint32_t fi, ni; } nieve[2][CS_CAPAS];   /* [dia / noche] */
    const uint8_t *tnieve[CS_NTEX];                       /* cadena RGBA8 128..1 */
    uint8_t *raw;
    const uint8_t *mips[CS_MAX];       /* cadena RGBA8 256..1 */
    cs_huella *huellas;                /* ordenadas por h */
    uint64_t cand[2];                  /* estadios compatibles con las texturas vistas */
} CS = { .actual = -1 };


static uint32_t cs_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static int cs_orden(const void *a, const void *b) {
    const uint64_t x = ((const cs_huella *)a)->h, y = ((const cs_huella *)b)->h;
    return x < y ? -1 : x > y;
}

static void cs_cargar(void) {
    CS.listo = -1;
    const char *ruta = getenv("PES11_CESPED_PS2");
    if (!ruta || !*ruta) return;
    FILE *f = fopen(ruta, "rb");
    long n = 0;
    if (f && !fseek(f, 0, SEEK_END)) n = ftell(f);
    const int leido = f && n >= 16 && n < (16 << 20) && !fseek(f, 0, SEEK_SET) && (CS.raw = malloc((size_t)n + 1)) &&
                      fread(CS.raw, 1, (size_t)n, f) == (size_t)n && !memcmp(CS.raw, "P11M", 4);
    if (f) fclose(f);
    size_t o = 16;
    for (int g = 0; g < CS_GRUPOS; g++) CS.grupo[g].clase = CS.grupo[g].mascara = -1;
    for (uint32_t b = 0; leido && b < cs_u32(CS.raw + 12); b++) {
        if (o + 12 > (size_t)n || cs_u32(CS.raw + o + 4) > (size_t)n - o - 12) break;
        const uint32_t tipo = cs_u32(CS.raw + o), tam = cs_u32(CS.raw + o + 4);
        const uint8_t *p = CS.raw + o + 12, *fin = p + tam;
        if (tipo == 1 && tam >= 24 && cs_u32(p) == 0) {                /* GEOM: la malla del corte */
            const uint32_t nv = cs_u32(p + 8), ni = cs_u32(p + 12), ns = cs_u32(p + 20);
            CS.itam = cs_u32(p + 16) ? 4 : 2;
            const size_t vb = (size_t)nv * sizeof(cs_vert), ib = ((size_t)ni * CS.itam + 3) & ~(size_t)3;
            if (24 + vb + ib + (size_t)ns * 32 <= tam) {
                CS.verts = p + 24; CS.indices = p + 24 + vb;
                for (uint32_t i = 0; i < ns; i++) {
                    const uint8_t *q = p + 24 + vb + ib + (size_t)i * 32;
                    const uint32_t m = cs_u32(q), fi = cs_u32(q + 4), c = cs_u32(q + 8), g = cs_u32(q + 24), chunk = cs_u32(q + 28);
                    if (fi > ni || c > ni - fi) continue;
                    if (chunk == 6) {                  /* el cesped de buen tiempo */
                        if (g < CS_GRUPOS) { CS.grupo[g].seco_fi = fi; CS.grupo[g].seco_ni = c; }
                        continue;
                    }
                    if (chunk >= 2) {
                        if (chunk < 2 + CS_CAPAS && g < 2 && m < CS_NTEX) {
                            CS.nieve[g][chunk - 2].tex = (int)m; CS.nieve[g][chunk - 2].fi = fi; CS.nieve[g][chunk - 2].ni = c;
                        }
                        continue;
                    }
                    if (g >= CS_GRUPOS || m >= CS_MASCARAS) continue;
                    if (chunk) { CS.grupo[g].mal_fi = fi; CS.grupo[g].mal_ni = c; }
                    else { CS.grupo[g].mascara = (int)m; CS.grupo[g].fi = fi; CS.grupo[g].ni = c; }
                }
            }
        } else if (tipo == 3 && tam >= 4) {                            /* TEX */
            const uint32_t nt = cs_u32(p);
            p += 4;
            for (uint32_t i = 0; i < nt && fin - p >= 24; i++) {
                const uint32_t id = cs_u32(p);
                const uint32_t w = cs_u32(p + 4), h = cs_u32(p + 8), nm = cs_u32(p + 16), clase = cs_u32(p + 20);
                p += 24;
                size_t bytes = 0;
                for (uint32_t l = 0; l < nm && l < 16; l++) bytes += (size_t)((w >> l) ? w >> l : 1) * ((h >> l) ? h >> l : 1) * 4;
                if ((size_t)(fin - p) < bytes) break;
                if (id == 0x2710 && w == CS_LADO && h == CS_LADO && nm == CS_NIVELES && clase < CS_MAX) { CS.mips[clase] = p; CS.n++; }
                if (id == 0x2718 && w == CS_MASCARA && h == CS_MASCARA && nm == 8 && clase < CS_MASCARAS) CS.mascara[clase] = p;
                if ((id == 0x2712 || id == 0x2713 || id == 0x273c || id == 0x273d) && w == CS_MASCARA && h == CS_MASCARA && nm == 8 && clase < CS_NTEX) CS.tnieve[clase] = p;
                p += bytes;
            }
        } else if (tipo == 9) {                                        /* META */
            char *t = (char *)p, *lim = (char *)fin;
            size_t lineas = 0;
            for (char *q = t; q < lim; q++) lineas += *q == '\n';
            CS.huellas = malloc((lineas + 1) * sizeof *CS.huellas);
            while (CS.huellas && t < lim) {
                char *nl = memchr(t, '\n', (size_t)(lim - t));
                if (!nl) break;
                char linea[80] = { 0 };
                memcpy(linea, t, (size_t)(nl - t) < sizeof linea - 1 ? (size_t)(nl - t) : sizeof linea - 1);
                unsigned long long h, ma, mb;
                int g, cl, lo, hi;
                if (sscanf(linea, "grupo=%d,%d", &g, &cl) == 2 && g >= 0 && g < CS_GRUPOS && cl >= 0 && cl < CS_MAX) CS.grupo[g].clase = cl;
                else if (sscanf(linea, "corte_lim=%d,%d,%d,%d", &g, &cl, &lo, &hi) == 4 && g >= 0 && cl >= 0 && g < 2 && cl < 2) {
                    CS.lim[g][cl][0] = (uint8_t)lo; CS.lim[g][cl][1] = (uint8_t)hi;
                }
                else if (sscanf(linea, "tex=%llx,%llx,%llx", &h, &ma, &mb) == 3) CS.huellas[CS.nhuellas++] = (cs_huella){ h, { mb, ma } };
                else if (sscanf(linea, "psp_cesped=%llx", &h) == 1) CS.huellas[CS.nhuellas++] = (cs_huella){ h, { 0, 0 } };
                t = nl + 1;
            }
        }
        o += 12 + (((size_t)tam + 3) & ~(size_t)3);
    }
    if (CS.n && CS.nhuellas) {
        qsort(CS.huellas, (size_t)CS.nhuellas, sizeof *CS.huellas, cs_orden);
        CS.listo = 1;
        fprintf(stderr, "[cesped] %d cespedes de PS2, %d texturas de estadio conocidas\n", CS.n, CS.nhuellas);
    } else {
        fprintf(stderr, "[cesped] %s: no valido\n", ruta);
    }
}

/* Tras el muestreo de tex_hash: anota el estadio y marca el cesped de PSP. La huella completa solo
 * se calcula la primera vez que aparece cada muestra. */
static void cs_textura(texture *t) {
    if (!CS.listo) cs_cargar();
    /* CLUT4 y CLUT8 con swizzle, y DXT1 (el cesped: el juego lo copia a VRAM y lo dibuja asi). */
    if (CS.listo < 0 || (t->fmt != 4 && t->fmt != 5 && t->fmt != 8) || (t->fmt != 8 && !t->swizzled) || t->w < 16 || t->h < 16) return;
    static struct { uint32_t muestra; int huella, visto; } memo[1024];
    const unsigned k = (t->sample * 2654435761u) >> 22;
    if (!memo[k].visto || memo[k].muestra != t->sample) {
        const size_t bytes = (size_t)t->w * (size_t)t->h / (t->fmt == 5 ? 1 : 2);
        uint64_t h = 1469598103934665603ull, v;
        for (size_t i = 0; i + 8 <= bytes; i += 8) { memcpy(&v, t->data + i, 8); h = (h ^ v) * 1099511628211ull; }
        const cs_huella clave = { h, { 0, 0 } };
        const cs_huella *r = bsearch(&clave, CS.huellas, (size_t)CS.nhuellas, sizeof *CS.huellas, cs_orden);
        memo[k].muestra = t->sample; memo[k].huella = r ? (int)(r - CS.huellas) : -1; memo[k].visto = 1;
    }
    if (memo[k].huella < 0) return;
    const cs_huella *r = &CS.huellas[memo[k].huella];
    if (!(r->m[0] | r->m[1])) {                           /* el cesped de PSP */
        const int clase = CS.actual >= 0 ? CS.grupo[CS.actual].clase : -1;
        if (clase >= 0 && CS.mips[clase]) {
            t->cesped = clase + 1;
            t->sample ^= 0x9E3779B1u * (uint32_t)(clase + 1);
        }
        return;
    }
    /* Se cruzan los conjuntos; si no queda ninguno, es otro estadio y se empieza de nuevo. */
    CS.cand[0] &= r->m[0]; CS.cand[1] &= r->m[1];
    if (!(CS.cand[0] | CS.cand[1])) { CS.cand[0] = r->m[0]; CS.cand[1] = r->m[1]; }
    if (__builtin_popcountll(CS.cand[0]) + __builtin_popcountll(CS.cand[1]) != 1) return;
    const int g = CS.cand[0] ? __builtin_ctzll(CS.cand[0]) : 64 + __builtin_ctzll(CS.cand[1]);
    if (g < CS_GRUPOS && g != CS.actual) {
        CS.actual = g;
        fprintf(stderr, "[cesped] estadio de PS2 %d: cesped %d, corte %d\n", g, CS.grupo[g].clase, CS.grupo[g].mascara);
    }
}

/* Niveles 512..4 (los 8 que admite la subida) del cesped (1..CS_MAX) repetido 2x2. */
#define CS_SUBIDA 8
static const uint32_t *cs_pixeles(int cesped, int *lado_tex) {
    static uint32_t px[512 * 512 * 4 / 3 + 64];
    if (cesped >= CS_NIEVE) {                              /* nieve: la textura tal cual, con sus mips */
        *lado_tex = CS_MASCARA;
        memcpy(px, CS.tnieve[cesped - CS_NIEVE], (size_t)(128 * 128 + 64 * 64 + 32 * 32 + 16 * 16 + 8 * 8 + 4 * 4 + 2 * 2 + 1) * 4);
        return px;
    }
    if (cesped >= CS_CORTE) {                              /* corte: negro, alfa segun la camara */
        const uint8_t *m = CS.mascara[cesped - CS_CORTE];
        uint32_t n = 0;
        for (; n < CS_MASCARA * CS_MASCARA; n++, m += 4) {
            uint32_t a = m[0] >= 1 && m[0] <= 3 ? ((uint32_t)m[3] * CS.lv[m[0] - 1]) >> 8 : 0;
            a *= 2;                                        /* GS: 128 = opaco */
            px[n] = (a > 255 ? 255u : a) << 24;
        }
        const uint32_t *p = px;
        for (int lado = CS_MASCARA / 2; lado >= 1; lado /= 2) {
            for (int y = 0; y < lado; y++)
                for (int x = 0; x < lado; x++) {
                    const uint32_t *q = p + (size_t)y * 4 * lado + 2 * x;
                    px[n++] = (((q[0] >> 24) + (q[1] >> 24) + (q[2 * lado] >> 24) + (q[2 * lado + 1] >> 24) + 2) / 4) << 24;
                }
            p += (size_t)lado * lado * 4;
        }
        *lado_tex = CS_MASCARA;
        return px;
    }
    *lado_tex = CS_LADO * 2;
    const uint8_t *src = CS.mips[cesped - 1];
    uint32_t *dst = px;
    for (int l = 0; l < CS_SUBIDA; l++) {
        const int lado = CS_LADO >> l;
        for (int y = 0; y < lado * 2; y++)
            for (int x = 0; x < 2; x++)
                memcpy(dst + (size_t)y * lado * 2 + (size_t)x * lado, src + (size_t)(y % lado) * lado * 4, (size_t)lado * 4);
        dst += (size_t)lado * lado * 4;
        src += (size_t)lado * lado * 4;
    }
    return px;
}


/* Intensidad de los tres grupos del corte (la funcion de la PS2 en 0x19E670 de PES 6): los dos
 * sentidos de las franjas siguen la direccion de la camara, el tercero son sus cruces. */
static void cs_niveles(const float dir[3], int estacion, int mal) {
    const float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    const int lo = CS.lim[estacion][mal][0], rango = CS.lim[estacion][mal][1] - lo;
    const int x = lo + (len > 0.0f ? (int)((float)rango * fabsf(dir[0]) / len) : 0);
    const int z = lo + (len > 0.0f ? (int)((float)rango * fabsf(dir[2]) / len) : 0);
    int cruce = (int)((float)(x + z) * 0.9f);
    if (cruce > 255) cruce = 255;
    CS.lv[0] = (uint8_t)x; CS.lv[1] = (uint8_t)z; CS.lv[2] = (uint8_t)cruce;
}

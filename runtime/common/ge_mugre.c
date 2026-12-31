/* Marcas de barrida en la cancha. El contacto se mide con el propio cuerpo que se dibuja: un vertice que
 * no sea del pie a la altura del cesped (barrida, caida o rodilla) deja marca si el jugador se desplaza.
 * Son de color tierra. Las marcas duran el partido. Incluido desde ge.c, tras ge_cesped.c. PES11_MUGRE=0 lo apaga. */
#define MG_JUG    64
#define MG_HUESOS 19
#define MG_MARCAS 2048
#define MG_MANCHAS 12                  /* manchas de ropa por jugador */
#define MG_PIES   (1u << 4 | 1u << 5 | 1u << 12 | 1u << 13)     /* siempre tocan: no cuentan */
/* Medido en partido, en coordenadas del campo (y hacia arriba): el vertice mas bajo de un jugador de pie
 * queda en -2.4 y la cabeza en 77. */
#define MG_TOCA     1.0f
#define MG_HUNDIDO (-14.0f)     /* por debajo, la matriz del campo no es la de este jugador */

typedef struct {
    uint32_t nodo, vblank, visto;
    float x, z;                         /* ultimo contacto */
    float ix, iz, ancho;                /* donde empezo la barrida en curso */
    float ax, az, px, pz;               /* centro del cuerpo: ultima y penultima muestra sin contacto */
    float bx0, bz0;                     /* centro del cuerpo al empezar el contacto */
    uint32_t avb;
    int muestras;
    int tocando, marca;
    /* ropa: puntos del cuerpo (en reposo) que tocaron el cesped; duran el partido */
    float mp[MG_MANCHAS][3], mf[MG_MANCHAS];
    int nman, verman;
} mg_jug;
typedef struct { float x0, z0, x1, z1, ancho; } mg_marca;

static struct {
    mg_jug j[MG_JUG]; int nj;
    mg_marca m[MG_MARCAS]; int nm, sig;
    uint32_t campo_vb;                  /* ultimo cuadro con cesped: g_campo es valida */
} MG;

static int mg_on(void) {
    static int v = -1;
    if (v < 0) { const char *e = getenv("PES11_MUGRE"); v = !e || *e != '0'; }
    return v;
}

static void mg_reset(void) { MG.nj = 0; MG.nm = MG.sig = 0; }     /* partido nuevo */

static int mg_campo_vale(void) { return mg_on() && psp_display_vblanks() - MG.campo_vb <= 2; }

static mg_jug *mg_jugador(uint32_t nodo, int crear) {
    for (int i = 0; i < MG.nj; i++)
        if (MG.j[i].nodo == nodo) return &MG.j[i];
    if (!crear || MG.nj == MG_JUG) return NULL;
    mg_jug *j = &MG.j[MG.nj++];
    memset(j, 0, sizeof *j);
    j->nodo = nodo;
    return j;
}

static int mg_marcar(float x0, float z0, float x1, float z1, float ancho) {
    const int i = MG.sig;
    MG.m[i] = (mg_marca){ x0, z0, x1, z1, ancho };
    MG.sig = (MG.sig + 1) % MG_MARCAS;
    if (MG.nm < MG_MARCAS) MG.nm++;
    return i;
}

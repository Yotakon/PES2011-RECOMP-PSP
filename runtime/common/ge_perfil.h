/* PES11_PERF=1: cada 5 s, resumen de en que se va el cuadro (GPU con marcas de tiempo). */
enum { GP_MARCAS = 64, GP_CUADROS = 512 };       /* 32 command buffers por cuadro en curso */
enum { GP_DIBUJO, GP_PRESENTA };
static struct {
    int on;                                       /* 0 sin mirar, 1, -1 */
    double ns;                                    /* ns por marca; 0 sin marcas */
    VkQueryPool pool[VK_NFRAMES];
    uint32_t n[VK_NFRAMES];
    uint8_t tipo[VK_NFRAMES][GP_MARCAS / 2];
    uint64_t gpu[2], tela_sim, tela_vert;         /* GPU, ns */
    uint64_t cuerpo_ns, ordenes, indices;
    uint32_t tela_jugadores, tela_subpasos, tela_reinicios;
    uint32_t cuadros, sin_marca;
    uint64_t flip, t_cuadro, t_ventana, ge_cpu0, ge_wait0, juego0;
    float ms[GP_CUADROS];
} GP;
static PFN_vkCreateQueryPool gp_crear;
static PFN_vkCmdResetQueryPool gp_reset;
static PFN_vkCmdWriteTimestamp gp_marca;
static PFN_vkGetQueryPoolResults gp_resultados;

static inline uint64_t gl_now(void);
static int gp_on(void) {
    if (!GP.on) { const char *e = getenv("PES11_PERF"); GP.on = e && *e == '1' ? 1 : -1; }
    return GP.on > 0;
}

static void gp_preparar(void) {
    static int hecho;
    if (hecho) return;
    hecho = 1;
    gp_crear = (PFN_vkCreateQueryPool)pf_gipa(G.inst, "vkCreateQueryPool");
    gp_reset = (PFN_vkCmdResetQueryPool)pf_gipa(G.inst, "vkCmdResetQueryPool");
    gp_marca = (PFN_vkCmdWriteTimestamp)pf_gipa(G.inst, "vkCmdWriteTimestamp");
    gp_resultados = (PFN_vkGetQueryPoolResults)pf_gipa(G.inst, "vkGetQueryPoolResults");
    VkPhysicalDeviceProperties pr;
    vkGetPhysicalDeviceProperties(G.phys, &pr);
    GP.ns = pr.limits.timestampComputeAndGraphics ? pr.limits.timestampPeriod : 0.0;
    VkQueryPoolCreateInfo qi = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = GP_MARCAS;
    for (int i = 0; i < VK_NFRAMES && GP.ns > 0; i++)
        if (gp_crear(G.dev, &qi, NULL, &GP.pool[i]) != VK_SUCCESS) GP.ns = 0;
    fprintf(stderr, "[perf] activo, marcas de GPU: %s, resolucion %dx\n", GP.ns > 0 ? "si" : "no", G.scale);
}

/* Al abrir y antes de cerrar cada command buffer del cuadro, fuera de un render pass. */
static void gp_inicio(VkCommandBuffer cb, int tipo) {
    if (!gp_on()) return;
    gp_preparar();
    const uint32_t f = G.fidx;
    if (GP.ns <= 0 || GP.n[f] + 2 > GP_MARCAS) { GP.sin_marca += GP.ns > 0; return; }
    gp_reset(cb, GP.pool[f], GP.n[f], 2);
    GP.tipo[f][GP.n[f] / 2] = (uint8_t)tipo;
    gp_marca(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, GP.pool[f], GP.n[f]++);
}
static void gp_fin(VkCommandBuffer cb) {
    const uint32_t f = G.fidx;
    if (GP.on > 0 && GP.n[f] & 1) gp_marca(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, GP.pool[f], GP.n[f]++);
}

/* La valla del cuadro ya paso. */
static void gp_leer(void) {
    const uint32_t f = G.fidx;
    if (GP.on <= 0 || !GP.n[f]) return;
    uint64_t t[GP_MARCAS];
    if (!(GP.n[f] & 1) &&
        gp_resultados(G.dev, GP.pool[f], 0, GP.n[f], sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
        for (uint32_t i = 0; i < GP.n[f]; i += 2) GP.gpu[GP.tipo[f][i / 2]] += (uint64_t)((double)(t[i + 1] - t[i]) * GP.ns);
    GP.n[f] = 0;
}

static int gp_menor(const void *a, const void *b) {
    const float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

/* En cada envio al GE: cuenta cuadros del juego (cambios de imagen) e informa cada 5 s. */
static void gp_envio(uint32_t ordenes, uint32_t indices) {
    if (!gp_on()) return;
    GP.ordenes += ordenes; GP.indices += indices;
    const uint64_t flip = psp_display_flips(), ahora = gl_now();
    if (flip == GP.flip) return;
    uint64_t cpu = 0, espera = 0;
    pes11_ge_thread_stats(&cpu, &espera);
    const uint64_t juego = atomic_load_explicit(&g_juego_cpu_ns, memory_order_relaxed);
    GP.flip = flip;
    if (!GP.t_ventana) { GP.t_ventana = GP.t_cuadro = ahora; GP.ge_cpu0 = cpu; GP.ge_wait0 = espera; GP.juego0 = juego; memset(gf_ns, 0, sizeof gf_ns); gf_cambios = 0; return; }
    if (GP.cuadros < GP_CUADROS) GP.ms[GP.cuadros] = (float)((double)(ahora - GP.t_cuadro) / 1e6);
    GP.cuadros++;
    GP.t_cuadro = ahora;
    if (ahora - GP.t_ventana < 5000000000ull) return;
    const uint32_t n = GP.cuadros, m = n < GP_CUADROS ? n : GP_CUADROS;
    const double seg = (double)(ahora - GP.t_ventana) / 1e9, d = 1e6 * n;
    qsort(GP.ms, m, sizeof GP.ms[0], gp_menor);
    fprintf(stderr, "[perf] %u cuadros, %.1f fps | cuadro ms: medio %.1f, p95 %.1f, max %.1f | CPU ms/cuadro: GE %.1f, espera GE %.1f | "
            "GPU ms/cuadro: dibujo %.2f (tela: simular %.2f, vertices %.2f), presentar %.2f%s\n",
            n, n / seg, seg * 1e3 / n, GP.ms[(m - 1) * 95 / 100], GP.ms[m - 1],
            (double)(cpu - GP.ge_cpu0) / d, (double)(espera - GP.ge_wait0) / d,
            (double)GP.gpu[GP_DIBUJO] / d, (double)GP.tela_sim / d, (double)GP.tela_vert / d,
            (double)GP.gpu[GP_PRESENTA] / d, GP.sin_marca ? " (incompleto)" : "");
    fprintf(stderr, "[perf] por cuadro: %.0f ordenes, %.0f indices, cuerpo PS2 CPU %.2f ms (tela incluida) | tela: %.1f jugadores, "
            "%.1f subpasos/jugador, %u reinicios\n",
            (double)GP.ordenes / n, (double)GP.indices / n, (double)GP.cuerpo_ns / d, (double)GP.tela_jugadores / n,
            GP.tela_jugadores ? (double)GP.tela_subpasos / GP.tela_jugadores : 0.0, GP.tela_reinicios);
    {   /* coste del propio perfilador: cambios de etapa por lo que tarda una lectura del reloj */
        static double reloj_ns;
        if (!reloj_ns) {
            const uint64_t a = gf_reloj();
            for (int i = 0; i < 2000; i++) (void)gf_reloj();
            reloj_ns = (double)(gf_reloj() - a) / 2001.0;
        }
        double s[GF_N], medido = 0;
        for (int i = 0; i < GF_N; i++) s[i] = (double)gf_ns[i] / d;
        for (int i = GF_PRIM; i <= GF_PRESENTA; i++) if (i != GF_ESPERA_GPU) medido += s[i];
        fprintf(stderr, "[perf] hilo de dibujo ms/cuadro: primitivas %.2f, estado %.2f, texturas %.2f, vertices %.2f, indices %.2f, "
                "cuerpo %.2f, tela %.2f, copia %.2f, grabar %.2f, envio %.2f, presentar %.2f, sin etapa %.2f | esperas de GPU y pantalla %.2f\n",
                s[GF_PRIM], s[GF_ESTADO], s[GF_TEXTURA], s[GF_VERTICES], s[GF_INDICES], s[GF_CUERPO], s[GF_TELA],
                s[GF_COPIA], s[GF_GRABA], s[GF_ENVIO], s[GF_PRESENTA], (double)(cpu - GP.ge_cpu0) / d - medido,
                s[GF_ESPERA_GPU]);
        fprintf(stderr, "[perf] hilo del juego: CPU %.2f ms/cuadro | coste del perfilador ~%.2f ms/cuadro\n",
                (double)(juego - GP.juego0) / d, (double)gf_cambios * reloj_ns / d);
        memset(gf_ns, 0, sizeof gf_ns);
        gf_cambios = 0;
        GP.juego0 = juego;
    }
    GP.gpu[0] = GP.gpu[1] = GP.tela_sim = GP.tela_vert = GP.cuerpo_ns = GP.ordenes = GP.indices = 0;
    GP.tela_jugadores = GP.tela_subpasos = GP.tela_reinicios = GP.cuadros = GP.sin_marca = 0;
    GP.t_ventana = ahora; GP.ge_cpu0 = cpu; GP.ge_wait0 = espera;
}

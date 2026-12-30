/* La tela (ge_tela.c) en la GPU: shaders/tela.comp. Se incluye desde ge_vk.c.
 *
 * Un solo buffer: una ranura fija por instancia (estado q/qv/normales/desplazamientos y topologia,
 * que pasan de un cuadro al siguiente) y una region por cuadro (tabla de trabajos, piel y rejilla).
 * Cada envio graba sus pasadas antes de dibujar; la 7 suma el desplazamiento a los vertices crudos.
 * PES11_TELA_CPU=1 simula en la CPU. PES11_TELA_CHECK=1 simula en las dos y compara. */
#include "../render/cloth.h"

enum { TGV_INST = 96, TGV_RANURA = 40000, TGV_CUADRO = 1 << 21, TGV_TRABAJOS = 128, TGV_PAL = 64,
       TGV_VERTS = 4096 };
typedef struct { uint32_t tabla, k; uint32_t b, c, n; } tgv_vert;
static struct {
    int estado;                                   /* 0 sin crear, 1 listo, -1 sin GPU */
    int check;
    VkDescriptorSetLayout dsl; VkPipelineLayout pl; VkPipeline pipe; VkDescriptorPool pool;
    VkDescriptorSet set[VK_NFRAMES]; VkBuffer atado[VK_NFRAMES];
    VkBuffer buf; VkDeviceMemory mem; uint32_t *map;
    uint32_t usado;                               /* palabras de la region del cuadro */
    uint32_t n, hechos;                           /* trabajos del cuadro, ya grabados */
    uint32_t nverts; tgv_vert v[TGV_VERTS];       /* pasadas 7 pendientes de este envio */
    struct { uint32_t nn, nt, ne, listo; int pendiente; } in[TGV_INST];
    struct { p11m_cloth *c; uint32_t off, nn; } chk[TGV_TRABAJOS];
    uint32_t nchk, comparados, fallos; float peor;
} TGV;
/* vertices que se van a copiar ahora (gl_draw_pull): nodo de tela de cada uno o -1 */
static const int32_t *g_pull_tela;
static int g_pull_tela_inst;

/* PES11_TELA_COSTE=1: coste del cuerpo PS2 y de la tela, una linea cada 600 vblanks. */
static struct {
    int on;                                       /* 0 sin mirar, 1, -1 */
    uint64_t prep, paso, cpu, cuerpo;             /* CPU, ns */
    uint64_t gpu_sim, gpu_asentar, gpu_vert;      /* GPU, ns */
    uint32_t pasos, asentados, cuadros, envios_asentar, envios_sim;
    uint64_t vb0, vbu;
} TLC;
static int tlc_on(void) {
    if (!TLC.on) { const char *e = getenv("PES11_TELA_COSTE"); TLC.on = (e && *e == '1') || gp_on() ? 1 : -1; }
    return TLC.on > 0;
}
static PFN_vkCreateQueryPool tgv_crear_consultas;
static PFN_vkCmdResetQueryPool tgv_reiniciar;
static PFN_vkCmdWriteTimestamp tgv_marca;
static PFN_vkGetQueryPoolResults tgv_leer;
enum { TGV_MARCAS = 24 };                         /* 3 por envio, 8 envios por cuadro */
static struct { VkQueryPool pool[VK_NFRAMES]; uint32_t n[VK_NFRAMES]; uint8_t asentar[VK_NFRAMES][8]; double ns; } TGQ;

static int tgv_crear(void) {
    VkDescriptorSetLayoutBinding b[2];
    memset(b, 0, sizeof b);
    for (int i = 0; i < 2; i++) {
        b[i].binding = (uint32_t)i; b[i].descriptorCount = 1;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = 2; li.pBindings = b;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li, NULL, &TGV.dsl));
    VkPushConstantRange r = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 24 };
    VkPipelineLayoutCreateInfo pi = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pi.setLayoutCount = 1; pi.pSetLayouts = &TGV.dsl; pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &r;
    VKOK(vkCreatePipelineLayout(G.dev, &pi, NULL, &TGV.pl));
    VkShaderModuleCreateInfo mi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    mi.codeSize = sizeof tela_comp_spv; mi.pCode = tela_comp_spv;
    VkShaderModule mod;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &mod));
    VkComputePipelineCreateInfo ci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module = mod; ci.stage.pName = "main"; ci.layout = TGV.pl;
    VKOK(vkCreateComputePipelines(G.dev, G.pcache, 1, &ci, NULL, &TGV.pipe));
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * VK_NFRAMES };
    VkDescriptorPoolCreateInfo dp = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dp.maxSets = VK_NFRAMES; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
    VKOK(vkCreateDescriptorPool(G.dev, &dp, NULL, &TGV.pool));
    for (int i = 0; i < VK_NFRAMES; i++) {
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = TGV.pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &TGV.dsl;
        VKOK(vkAllocateDescriptorSets(G.dev, &ai, &TGV.set[i]));
    }
    const VkDeviceSize bytes = ((VkDeviceSize)TGV_INST * TGV_RANURA + (VkDeviceSize)VK_NFRAMES * TGV_CUADRO) * 4u;
    void *m;
    if (vk_make_buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &TGV.buf, &TGV.mem, &m) != 0) return -1;
    TGV.map = m;
    tgv_cuadro_nuevo();                           /* el primer cuadro ya puede estar en marcha */
    if (tlc_on()) {
        tgv_crear_consultas = (PFN_vkCreateQueryPool)pf_gipa(G.inst, "vkCreateQueryPool");
        tgv_reiniciar = (PFN_vkCmdResetQueryPool)pf_gipa(G.inst, "vkCmdResetQueryPool");
        tgv_marca = (PFN_vkCmdWriteTimestamp)pf_gipa(G.inst, "vkCmdWriteTimestamp");
        tgv_leer = (PFN_vkGetQueryPoolResults)pf_gipa(G.inst, "vkGetQueryPoolResults");
        VkPhysicalDeviceProperties pr;
        vkGetPhysicalDeviceProperties(G.phys, &pr);
        TGQ.ns = pr.limits.timestampComputeAndGraphics ? pr.limits.timestampPeriod : 0.0;
        VkQueryPoolCreateInfo qi = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = TGV_MARCAS;
        for (int i = 0; i < VK_NFRAMES && TGQ.ns > 0; i++)
            if (tgv_crear_consultas(G.dev, &qi, NULL, &TGQ.pool[i]) != VK_SUCCESS) TGQ.ns = 0;
        fprintf(stderr, "[coste] marcas de tiempo de GPU: %s\n", TGQ.ns > 0 ? "si" : "no");
    }
    const char *e = getenv("PES11_TELA_CHECK");
    TGV.check = e ? atoi(e) : 0;     /* 2: cada paso parte del estado de la CPU */
    return 0;
}

static int tgv_listo(void) {
    if (!TGV.estado) {
        const char *e = getenv("PES11_TELA_CPU");
        TGV.estado = !(e && *e == '1') && G.on && tgv_crear() == 0 ? 1 : -1;
        fprintf(stderr, "[tela] simulacion en %s\n", TGV.estado > 0 ? "GPU" : "CPU");
    }
    return TGV.estado > 0;
}

/* La valla del cuadro ya paso: sus marcas se pueden leer. */
static void tgv_leer_marcas(void) {
    const int f = (int)G.fidx;
    if (TGQ.ns <= 0 || f >= VK_NFRAMES || !TGQ.n[f]) return;
    uint64_t t[TGV_MARCAS];
    if (tgv_leer(G.dev, TGQ.pool[f], 0, TGQ.n[f], sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
        for (uint32_t i = 0; i + 2 < TGQ.n[f]; i += 3) {
            const uint64_t sim = (uint64_t)((double)(t[i + 1] - t[i]) * TGQ.ns);
            if (TGQ.asentar[f][i / 3]) { TLC.gpu_asentar += sim; TLC.envios_asentar++; }
            else { TLC.gpu_sim += sim; TLC.envios_sim++; }
            TLC.gpu_vert += (uint64_t)((double)(t[i + 2] - t[i + 1]) * TGQ.ns);
            GP.tela_sim += sim; GP.tela_vert += (uint64_t)((double)(t[i + 2] - t[i + 1]) * TGQ.ns);
        }
    TGQ.n[f] = 0;
}
static void tgv_cuadro_nuevo(void) { tgv_leer_marcas(); TGV.usado = TGV_TRABAJOS * TGV_PAL; TGV.n = TGV.hechos = 0; TGV.nverts = 0; }
static void tgv_raw_cambiado(void) { if (G.fidx < VK_NFRAMES) TGV.atado[G.fidx] = VK_NULL_HANDLE; }

static uint32_t tgv_region(void) { return TGV_INST * TGV_RANURA + (uint32_t)G.fidx * TGV_CUADRO; }
static uint32_t tgv_pon(const void *p, uint32_t palabras) {
    const uint32_t at = tgv_region() + TGV.usado;
    if (palabras && p) memcpy(TGV.map + at, p, (size_t)palabras * 4u);
    TGV.usado += palabras;
    return at;
}

/* Ranura de la instancia: [0, nn*15 + nt*3 + ne*4) estado; detras pos+peso, tri, adyacencias, aristas. */
static uint32_t tgv_estado_base(int i) { return (uint32_t)i * TGV_RANURA; }
static uint32_t tgv_topo_base(int i) {
    return tgv_estado_base(i) + TGV.in[i].nn * 15u + TGV.in[i].nt * 3u + TGV.in[i].ne * 4u;
}
static uint32_t tgv_off(int i) { return tgv_estado_base(i) + TGV.in[i].nn * 12u; }

static int tgv_instancia(int x, const p11m_cloth_vista *v) {
    const uint32_t nn = v->nn, nt = v->nt, ne = v->ne;
    const uint32_t palabras = nn * 15u + nt * 3u + ne * 4u + nn * 4u + nt * 3u + (nn + 1u + nt * 3u) +
                              ne * 2u + (nn + 1u + ne * 2u);
    if (palabras > TGV_RANURA) return 0;
    gl_flush();
    vk_wait_idle();                               /* la ranura la leia otra instancia */
    TGV.in[x].nn = nn; TGV.in[x].nt = nt; TGV.in[x].ne = ne; TGV.in[x].listo = 1; TGV.in[x].pendiente = 0;
    memset(TGV.map + tgv_estado_base(x), 0, (size_t)(tgv_topo_base(x) - tgv_estado_base(x)) * 4u);
    uint32_t *w = TGV.map + tgv_topo_base(x);
    for (uint32_t i = 0; i < nn; i++, w += 4) {
        memcpy(w, v->pos + 3u * (size_t)v->vert[i], 12);
        memcpy(w + 3, &v->wt[i], 4);
    }
    memcpy(w, v->tri, (size_t)nt * 12u); w += nt * 3u;
    {   /* triangulos de cada nodo, en orden de triangulo */
        uint32_t *ini = w, *lista = w + nn + 1u;
        memset(ini, 0, (size_t)(nn + 1u) * 4u);
        for (uint32_t i = 0; i < nt * 3u; i++) ini[v->tri[i] + 1u]++;
        for (uint32_t i = 0; i < nn; i++) ini[i + 1u] += ini[i];
        uint32_t *lleno = calloc(nn, sizeof *lleno);
        if (!lleno) return 0;
        for (uint32_t i = 0; i < nt * 3u; i++) { const uint32_t a = v->tri[i]; lista[ini[a] + lleno[a]++] = i / 3u; }
        w = lista + nt * 3u;
        memcpy(w, v->edge, (size_t)ne * 8u); w += ne * 2u;
        ini = w; lista = w + nn + 1u;
        memset(ini, 0, (size_t)(nn + 1u) * 4u);
        for (uint32_t i = 0; i < ne * 2u; i++) ini[v->edge[i] + 1u]++;
        for (uint32_t i = 0; i < nn; i++) ini[i + 1u] += ini[i];
        memset(lleno, 0, (size_t)nn * sizeof *lleno);
        for (uint32_t i = 0; i < ne * 2u; i++) {
            const uint32_t a = v->edge[i];
            const int32_t j = (int32_t)(i / 2u) + 1;
            lista[ini[a] + lleno[a]++] = (uint32_t)(i & 1u ? -j : j);
        }
        free(lleno);
    }
    return 1;
}

/* Encola el paso de la instancia x. `nueva`: la ranura cambia de dueno. 0: no cabe (simular en CPU). */
static int tgv_paso(int x, int nueva, p11m_cloth *c, const p11m_cloth_plan *p) {
    if (x < 0 || x >= TGV_INST || !tgv_listo()) return 0;
    p11m_cloth_vista v;
    p11m_cloth_ver(c, &v);
    if ((nueva || !TGV.in[x].listo) && !tgv_instancia(x, &v)) { TGV.in[x].listo = 0; return 0; }
    if (!p->pasos) return 1;                      /* sin paso: valen los desplazamientos anteriores */
    if (TGV.in[x].pendiente) gl_flush();          /* dos pasos del mismo jugador no van en un despacho */
    vk_direct_begin();
    const uint32_t nn = v.nn, rejilla = v.nct && v.gn;
    const uint32_t cuadro = nn * 24u + (rejilla ? v.ncv * 3u + v.nct * 14u + v.ngrid + v.gn * 2u : 0u);
    if (TGV.n >= TGV_TRABAJOS || TGV.usado + cuadro > TGV_CUADRO) return 0;
    uint32_t j[TGV_PAL];
    memset(j, 0, sizeof j);
    j[0] = nn; j[1] = v.ne; j[2] = v.nt; j[3] = (uint32_t)p->pasos; j[4] = rejilla;
    memcpy(&j[5], &p->h, 4); memcpy(&j[6], &p->unit, 4); memcpy(&j[7], &p->winding, 4);
    memcpy(&j[8], &p->speed, 4); memcpy(&j[9], &p->air[0], 4);
    memcpy(&j[17], &p->air[1], 4); memcpy(&j[18], &p->air[2], 4);
    { const char *fx = getenv("PES11_TELA_FX"); j[63] = fx && *fx == '1'; }
    j[10] = tgv_estado_base(x);
    j[11] = tgv_pon(v.desde, nn * 3u);
    tgv_pon(v.hasta, nn * 3u);
    tgv_pon(v.acc, nn * 3u);
    tgv_pon(v.nlin, nn * 9u);
    tgv_pon(v.q, nn * 3u);
    tgv_pon(v.qv, nn * 3u);
    j[12] = tgv_topo_base(x);
    j[13] = j[12] + nn * 4u;
    j[14] = j[13] + v.nt * 3u;
    j[15] = j[14] + nn + 1u + v.nt * 3u;
    j[16] = j[15] + v.ne * 2u;
    if (rejilla) {
        j[19] = tgv_pon(v.cp, v.ncv * 3u);
        j[20] = tgv_region() + TGV.usado;
        for (uint32_t t = 0; t < v.nct; t++) {
            uint32_t *w = TGV.map + tgv_pon(NULL, 14u);
            const float sg = (float)(v.ct_sign[t] * v.cws[v.ct[t * 3u]]);
            memcpy(w, v.tn + t * 3u, 12); memcpy(w + 3, v.td + t, 4);
            memcpy(w + 4, v.tlo + t * 3u, 12); memcpy(w + 7, v.thi + t * 3u, 12);
            memcpy(w + 10, &sg, 4); memcpy(w + 11, v.ct + t * 3u, 12);
        }
        j[21] = tgv_pon(v.ghead, v.ngrid);
        j[22] = tgv_pon(v.gtri, v.gn);
        j[23] = tgv_pon(v.gnext, v.gn);
        j[24] = v.ngrid;
    }
    j[25] = (uint32_t)(p->cargar || TGV.check == 2);
    j[26] = (uint32_t)p->asentar;
    if (!p->asentar)
        for (int k = 0; k < p->pasos && k < P11M_CLOTH_PASOS; k++) {
            memcpy(&j[32 + k], &p->fase_aire[k], 4);
            memcpy(&j[48 + k], &p->fase_aleteo[k], 4);
        }
    memcpy(TGV.map + tgv_region() + TGV.n * TGV_PAL, j, sizeof j);
    TGV.n++;
    TGV.in[x].pendiente = 1;
    if (TGV.check && TGV.nchk < TGV_TRABAJOS) {
        p11m_cloth_ejecutar(c, p);
        TGV.chk[TGV.nchk].c = c; TGV.chk[TGV.nchk].off = tgv_off(x); TGV.chk[TGV.nchk++].nn = nn;
    }
    return 1;
}

/* gl_draw_pull acaba de copiar en `base` (palabra) los vertices [vmin, vmin + n). */
static void tgv_vertices(uint32_t base, uint32_t vmin, uint32_t n) {
    const int x = g_pull_tela_inst;
    if (TGV.nverts >= TGV_VERTS || TGV.usado + n > TGV_CUADRO || !TGV.in[x].listo) return;
    tgv_vert *v = &TGV.v[TGV.nverts++];
    v->tabla = base; v->k = 0; v->n = n;
    v->b = tgv_pon(g_pull_tela + vmin, n);
    v->c = tgv_off(x);
}

static void tgv_barrera(VkCommandBuffer cb, VkPipelineStageFlags destino, VkAccessFlags lee) {
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = lee;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, destino, 0, 1, &mb, 0, NULL, 0, NULL);
}

static void tgv_pasada(VkCommandBuffer cb, uint32_t pasada, uint32_t k, uint32_t tabla, uint32_t elems, uint32_t trabajos) {
    const uint32_t pc[6] = { pasada, k, tabla, 0, 0, 0 };
    vkCmdPushConstants(cb, TGV.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
    vkCmdDispatch(cb, (elems + 63u) / 64u, trabajos, 1);
    tgv_barrera(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
}

static void tgv_grabar(VkCommandBuffer cb) {
    const uint32_t nj = TGV.n - TGV.hechos;
    if (TGV.estado <= 0 || (!nj && !TGV.nverts)) return;
    vk_frame *f = &G.fr[G.fidx];
    if (TGV.atado[G.fidx] != f->rawbuf) {
        VkDescriptorBufferInfo bi[2] = { { TGV.buf, 0, VK_WHOLE_SIZE }, { f->rawbuf, 0, VK_WHOLE_SIZE } };
        VkWriteDescriptorSet w[2];
        memset(w, 0, sizeof w);
        for (int i = 0; i < 2; i++) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[i].dstSet = TGV.set[G.fidx];
            w[i].dstBinding = (uint32_t)i; w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w[i].pBufferInfo = &bi[i];
        }
        vkUpdateDescriptorSets(G.dev, 2, w, 0, NULL);
        TGV.atado[G.fidx] = f->rawbuf;
    }
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, TGV.pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, TGV.pl, 0, 1, &TGV.set[G.fidx], 0, NULL);
    const uint32_t fi = G.fidx;
    const int medir = TGQ.ns > 0 && TGQ.n[fi] + 3 <= TGV_MARCAS;
    if (medir) {
        if (!TGQ.n[fi]) tgv_reiniciar(cb, TGQ.pool[fi], 0, TGV_MARCAS);
        int as = 0;
        for (uint32_t i = 0; i < nj; i++) as |= TGV.map[tgv_region() + (TGV.hechos + i) * TGV_PAL + 26] != 0;
        TGQ.asentar[fi][TGQ.n[fi] / 3] = (uint8_t)as;
        tgv_marca(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, TGQ.pool[fi], TGQ.n[fi]++);
    }
    /* el estado lo escribio el envio anterior */
    tgv_barrera(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    if (nj) {
        const uint32_t tabla = tgv_region() + TGV.hechos * TGV_PAL;
        uint32_t nn = 0, ne = 0, nt = 0, pasos = 0;
        for (uint32_t i = 0; i < nj; i++) {
            const uint32_t *j = TGV.map + tabla + i * TGV_PAL;
            if (j[0] > nn) nn = j[0];
            if (j[1] > ne) ne = j[1];
            if (j[2] > nt) nt = j[2];
            if (j[3] > pasos) pasos = j[3];
        }
        tgv_pasada(cb, 0, 0, tabla, nn, nj);
        for (uint32_t k = 1; k <= pasos; k++) {
            tgv_pasada(cb, 1, k, tabla, nt > ne ? nt : ne, nj);
            tgv_pasada(cb, 2, k, tabla, nn, nj);
            for (int it = 0; it < 4; it++) {
                tgv_pasada(cb, 3, k, tabla, ne, nj);
                tgv_pasada(cb, 4, k, tabla, nn, nj);
            }
            tgv_pasada(cb, 5, k, tabla, nn, nj);
        }
        tgv_pasada(cb, 6, 1, tabla, nn, nj);
        TGV.hechos = TGV.n;
        for (int i = 0; i < TGV_INST; i++) TGV.in[i].pendiente = 0;
    }
    if (medir) tgv_marca(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, TGQ.pool[fi], TGQ.n[fi]++);
    for (uint32_t i = 0; i < TGV.nverts; i++) {
        const tgv_vert *v = &TGV.v[i];
        const uint32_t pc[6] = { 7, 0, v->tabla, v->b, v->c, v->n };
        vkCmdPushConstants(cb, TGV.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
        vkCmdDispatch(cb, (v->n + 63u) / 64u, 1, 1);
    }
    TGV.nverts = 0;
    if (medir) tgv_marca(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, TGQ.pool[fi], TGQ.n[fi]++);
    tgv_barrera(cb, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

/* PES11_TELA_CHECK=1: desplazamientos de la GPU contra los de cloth.c tras cada envio. */
static void tgv_comprobar(void) {
    if (!TGV.nchk) return;
    vk_wait_idle();
    for (uint32_t i = 0; i < TGV.nchk; i++) {
        const float *cpu = p11m_cloth_offsets(TGV.chk[i].c);
        const float *gpu = (const float *)(TGV.map + TGV.chk[i].off);
        float peor = 0;
        for (uint32_t k = 0; k < TGV.chk[i].nn * 3u; k++) {
            const float d = fabsf(cpu[k] - gpu[k]);
            if (!(d <= peor)) peor = d;
        }
        if (!(peor <= TGV.peor)) TGV.peor = peor;
        if (!(peor <= 0.5f)) {                    /* unidades de modelo: 0,5 = 1,2 mm */
            if (TGV.fallos++ < 8) {
                uint32_t peores = 0, kp = 0;
                for (uint32_t k = 0; k < TGV.chk[i].nn * 3u; k++) {
                    if (fabsf(cpu[k] - gpu[k]) > 0.5f) peores++;
                    if (fabsf(cpu[k] - gpu[k]) >= peor) kp = k;
                }
                fprintf(stderr, "[tela_check] dif %g en nodo %u eje %u (cpu %g gpu %g), %u componentes > 0.5\n",
                        peor, kp / 3u, kp % 3u, cpu[kp], gpu[kp], peores);
            }
        }
        if (!(++TGV.comparados % 1000))
            fprintf(stderr, "[tela_check] %u pasos, peor diferencia %g unidades, %u por encima de 0.5\n",
                    TGV.comparados, TGV.peor, TGV.fallos);
    }
    TGV.nchk = 0;
}

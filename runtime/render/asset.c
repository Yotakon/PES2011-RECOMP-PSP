/* PES11PORT — lector mínimo de .p11m para el motor gráfico propio (Fase 1, 3D).
 *
 * Lee la cabecera "P11M" y los bloques GEOM/MATL/TEX (ver docs/p11m-formato.md) y
 * llena un p11m_model con pos/uv/rgba/idx/secciones/materiales/texturas (nivel 0).
 * Sin huesos, morphs ni animaciones por ahora: hito 3D de estadios.
 */
#include "asset.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static int fail(char *err, size_t errlen, const char *fmt, ...) {
    if (err && errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static float rdf32(const uint8_t *p) {
    uint32_t v = rd32(p);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

void p11m_model_free(p11m_model *m) {
    if (!m) return;
    free(m->pos); free(m->nrm); free(m->uv); free(m->rgba); free(m->joints); free(m->weights);
    free(m->idx); free(m->sec); free(m->mats);
    for (uint32_t i = 0; i < m->ntex; i++) free(m->tex[i].data);
    free(m->tex);
    free(m->morph);
    free(m->bones);
    free(m->anims);
    memset(m, 0, sizeof *m);
}

typedef struct { uint32_t type, size, ver; const uint8_t *data; } blk_t;

static int load_raw(uint8_t *raw, size_t flen, const char *path, p11m_model *M,
                    char *err, size_t errlen) {
    memset(M, 0, sizeof *M);
    if (flen < 16 || memcmp(raw, "P11M", 4) != 0 || rd32(raw + 4) != 1u) {
        free(raw); return fail(err, errlen, "%s: no es P11M v1", path);
    }
    const uint32_t nblocks = rd32(raw + 12);
    if (nblocks > 64u) { free(raw); return fail(err, errlen, "%s: demasiados bloques", path); }
    blk_t blocks[64];
    size_t off = 16;
    uint32_t nb = 0;
    for (uint32_t i = 0; i < nblocks; i++) {
        if (off + 12 > (size_t)flen) { free(raw); return fail(err, errlen, "%s: bloque cortado", path); }
        uint32_t type = rd32(raw + off), size = rd32(raw + off + 4), ver = rd32(raw + off + 8);
        off += 12;
        if (size > (size_t)flen - off) { free(raw); return fail(err, errlen, "%s: bloque fuera", path); }
        blocks[nb].type = type; blocks[nb].size = size; blocks[nb].ver = ver; blocks[nb].data = raw + off;
        nb++;
        off += ((size_t)size + 3u) & ~3u;
    }
    const blk_t *bgeom = NULL, *bmatl = NULL, *btex = NULL;
    for (uint32_t i = 0; i < nb; i++) {
        if (blocks[i].type == 1u) bgeom = &blocks[i];
        else if (blocks[i].type == 2u) bmatl = &blocks[i];
        else if (blocks[i].type == 3u) btex = &blocks[i];
    }
    if (!bgeom || !bmatl || !btex || bgeom->size < 24 || bmatl->size < 4 || btex->size < 4) {
        free(raw); return fail(err, errlen, "%s: faltan GEOM/MATL/TEX", path);
    }

    /* ---- GEOM ---- */
    const uint8_t *g = bgeom->data;
    uint32_t vfmt = rd32(g), stride = rd32(g + 4), nv = rd32(g + 8), ni = rd32(g + 12);
    uint32_t itype = rd32(g + 16), nsec = rd32(g + 20);
    if (vfmt != 0u || stride != 24u) { free(raw); return fail(err, errlen, "%s: GEOM vertex_format/stride no soportado", path); }
    size_t p = 24;
    if (p + (size_t)nv * 24u > bgeom->size) { free(raw); return fail(err, errlen, "%s: GEOM vertices fuera", path); }
    M->nv = nv;
    M->pos = (float *)malloc((size_t)nv * 3u * sizeof(float));
    M->nrm = (float *)calloc((size_t)nv * 3u, sizeof(float));
    M->uv = (float *)malloc((size_t)nv * 2u * sizeof(float));
    M->rgba = (uint8_t *)malloc((size_t)nv * 4u);
    if (!M->pos || !M->nrm || !M->uv || !M->rgba) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
    for (uint32_t i = 0; i < nv; i++) {
        const uint8_t *v = g + p + (size_t)i * 24u;
        M->pos[3u * i + 0] = rdf32(v + 0);
        M->pos[3u * i + 1] = rdf32(v + 4);
        M->pos[3u * i + 2] = rdf32(v + 8);
        M->uv[2u * i + 0] = rdf32(v + 12);
        M->uv[2u * i + 1] = rdf32(v + 16);
        memcpy(M->rgba + 4u * i, v + 20, 4);
    }
    p += (size_t)nv * 24u;
    size_t isz = (itype == 0u) ? 2u : 4u;
    if (p + (size_t)ni * isz > bgeom->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: GEOM indices fuera", path); }
    M->nt = ni / 3u;
    M->idx = (uint32_t *)malloc((size_t)ni * sizeof(uint32_t));
    if (!M->idx) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
    for (uint32_t i = 0; i < ni; i++) {
        uint32_t ix = (itype == 0u) ? (uint32_t)g[p + 2u * i] | ((uint32_t)g[p + 2u * i + 1] << 8)
                                    : rd32(g + p + 4u * i);
        if (ix >= nv) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: indice %u >= %u", path, ix, nv); }
        M->idx[i] = ix;
    }
    p += ((size_t)ni * isz + 3u) & ~3u;
    M->nsec = nsec;
    M->sec = (p11m_section *)calloc(nsec ? nsec : 1u, sizeof *M->sec);
    if (!M->sec) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
    if (p + (size_t)nsec * 32u > bgeom->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: GEOM secciones fuera", path); }
    for (uint32_t i = 0; i < nsec; i++) {
        const uint8_t *s = g + p + (size_t)i * 32u;
        M->sec[i].mat = rd32(s + 0);
        M->sec[i].first_index = rd32(s + 4);
        M->sec[i].index_count = rd32(s + 8);
        M->sec[i].node = rd32(s + 24);
        M->sec[i].cat = 0;
        M->sec[i].flags = rd32(s + 28);
    }

    /* ---- TEX ---- */
    const uint8_t *tx = btex->data;
    uint32_t ntex = rd32(tx);
    if (ntex > 512u) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: demasiadas texturas", path); }
    M->ntex = ntex;
    M->tex = (p11m_tex *)calloc(ntex ? ntex : 1u, sizeof *M->tex);
    if (!M->tex) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
    size_t tp = 4;
    for (uint32_t i = 0; i < ntex; i++) {
        if (tp + 24 > btex->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: TEX cabecera %u", path, i); }
        uint32_t tid = rd32(tx + tp), w = rd32(tx + tp + 4), h = rd32(tx + tp + 8);
        uint32_t fmt = rd32(tx + tp + 12), nm = rd32(tx + tp + 16);
        (void)tid;
        tp += 24;
        if (fmt != 0u || !w || !h || w > 4096u || h > 4096u || nm == 0u) {
            free(raw); p11m_model_free(M); return fail(err, errlen, "%s: TEX %u invalida", path, i);
        }
        size_t mw = w, mh = h;
        for (uint32_t lv = 0; lv < nm; lv++) {
            size_t bytes = mw * mh * 4u;
            if (tp + bytes > btex->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: TEX %u mip fuera", path, i); }
            if (lv == 0) {
                M->tex[i].w = (int)w;
                M->tex[i].h = (int)h;
                M->tex[i].fmt = 0;
                M->tex[i].len = bytes;
                M->tex[i].data = (uint8_t *)malloc(bytes);
                if (!M->tex[i].data) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
                memcpy(M->tex[i].data, tx + tp, bytes);
            }
            tp += bytes;
            mw = mw > 1 ? mw / 2 : 1;
            mh = mh > 1 ? mh / 2 : 1;
        }
    }

    /* ---- MATL ---- */
    const uint8_t *mt = bmatl->data;
    uint32_t nmat = rd32(mt);
    if (nmat > 4096u || bmatl->size < 4u + (size_t)nmat * 84u) {
        free(raw); p11m_model_free(M); return fail(err, errlen, "%s: MATL invalido", path);
    }
    M->nmats = nmat;
    M->mats = (p11m_mat *)calloc(nmat ? nmat : 1u, sizeof *M->mats);
    if (!M->mats) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
    for (uint32_t i = 0; i < nmat; i++) {
        const uint8_t *s = mt + 4 + (size_t)i * 84u;
        p11m_mat *d = &M->mats[i];
        memcpy(d->name, s, 32);
        d->name[31] = 0;
        uint32_t shader = rd32(s + 32), blend = rd32(s + 36), atest_ref = rd32(s + 40);
        uint32_t tex_index = rd32(s + 48);
        uint32_t flags = rd32(s + 52);
        (void)shader; (void)flags;
        d->tex = (tex_index < ntex) ? (int)tex_index : -1;
        d->blend = (blend == 1u) ? 1 : 0;
        d->blend_a = 2; d->blend_b = 3; d->blend_eq = 0;   /* SRC_ALPHA / ONE_MINUS_SRC_ALPHA / ADD */
        d->atest = 0;
        d->atest_ref = (uint8_t)(atest_ref > 255u ? 255u : atest_ref);
        for (int k = 0; k < 4; k++) d->base_color[k] = rdf32(s + 68 + (uint32_t)k * 4u);
        d->uv_scale[0] = d->uv_scale[1] = 1.0f;
        d->uv_offset[0] = d->uv_offset[1] = 0.0f;
    }
    for (uint32_t i = 0; i < nsec; i++)
        if (M->sec[i].mat >= nmat) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: seccion con material %u >= %u", path, M->sec[i].mat, nmat); }
    snprintf(M->source, sizeof M->source, "%s", path);
    free(raw);
    return 0;
}

/* Carga un .p11m suelto o una entrada type=2 (modelo) de un pack .p11p v1. */
int render_asset_load_p11m(const char *path, long entry_id, p11m_model *M,
                           char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (!f) return fail(err, errlen, "no puedo abrir %s", path);
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return fail(err, errlen, "%s: seek", path); }
    long flen = ftell(f);
    if (flen < 16 || flen > (512L << 20)) { fclose(f); return fail(err, errlen, "%s: tamano invalido", path); }
    uint8_t *raw = (uint8_t *)malloc((size_t)flen);
    if (!raw) { fclose(f); return fail(err, errlen, "sin memoria"); }
    if (fseek(f, 0, SEEK_SET) != 0 || fread(raw, 1, (size_t)flen, f) != (size_t)flen) {
        free(raw); fclose(f); return fail(err, errlen, "%s: lectura", path);
    }
    fclose(f);
    if (flen >= 16 && memcmp(raw, "P11P", 4) == 0) {
        if (rd32(raw + 4) != 1u) { free(raw); return fail(err, errlen, "%s: P11P version no soportada", path); }
        uint32_t n = rd32(raw + 8);
        if (n > 65536u || 16u + (uint64_t)n * 32u > (uint64_t)flen) {
            free(raw); return fail(err, errlen, "%s: indice P11P invalido", path);
        }
        const uint8_t *found = NULL;
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t *e = raw + 16 + (size_t)i * 32u;
            uint32_t id = rd32(e), type = rd32(e + 4), off = rd32(e + 12), size = rd32(e + 16);
            if (type != 2u) continue;
            if (entry_id >= 0 && (long)id != entry_id) continue;
            if ((uint64_t)off + size > (uint64_t)flen) continue;
            found = e;
            break;
        }
        if (!found) { free(raw); return fail(err, errlen, "%s: sin modelo P11P%s", path, entry_id >= 0 ? " con ese ID" : ""); }
        uint32_t flags = rd32(found + 8), off = rd32(found + 12), size = rd32(found + 16);
        uint32_t crc = rd32(found + 20), reserved = rd32(found + 28);
        uint8_t *payload;
        size_t plen;
        if (flags & 1u) {
            if (!reserved || reserved > (64u << 20)) { free(raw); return fail(err, errlen, "%s: zlib P11P sin tamano", path); }
            payload = (uint8_t *)malloc(reserved);
            if (!payload) { free(raw); return fail(err, errlen, "sin memoria"); }
            uLongf dlen = reserved;
            if (uncompress(payload, &dlen, raw + off, size) != Z_OK) {
                free(payload); free(raw); return fail(err, errlen, "%s: zlib P11P malo", path);
            }
            plen = dlen;
        } else {
            payload = (uint8_t *)malloc(size);
            if (!payload) { free(raw); return fail(err, errlen, "sin memoria"); }
            memcpy(payload, raw + off, size);
            plen = size;
        }
        if (crc && (uint32_t)crc32(0L, payload, (uInt)plen) != crc) {
            free(payload); free(raw); return fail(err, errlen, "%s: CRC P11P malo", path);
        }
        free(raw);
        return load_raw(payload, plen, path, M, err, errlen);
    }
    return load_raw(raw, (size_t)flen, path, M, err, errlen);
}

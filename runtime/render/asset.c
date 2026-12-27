/* PES11PORT — lector nativo .p11m v1 / pack .p11p (GEOM/MATL/TEX/SKEL/ANIM v2). */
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
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static int16_t rds16(const uint8_t *p) { return (int16_t)rd16(p); }
static float rdf32(const uint8_t *p) { uint32_t v = rd32(p); float f; memcpy(&f, &v, 4); return f; }

void p11m_model_free(p11m_model *m) {
    if (!m) return;
    free(m->pos); free(m->nrm); free(m->uv); free(m->rgba);
    free(m->joints); free(m->weights); free(m->idx); free(m->sec);
    free(m->mats);
    for (uint32_t i = 0; i < m->ntex; i++) {
        for (uint32_t j = 0; j < m->tex[i].nmips; j++) free(m->tex[i].mips[j].data);
        free(m->tex[i].mips);
    }
    free(m->tex);
    free(m->bones);
    for (uint32_t i = 0; i < m->nclips; i++) free(m->clips[i].data);
    free(m->clips);
    memset(m, 0, sizeof *m);
}

typedef struct { uint32_t type, size, ver; const uint8_t *data; } blk_t;

static int load_raw(uint8_t *raw, size_t flen, const char *path, p11m_model *M,
                    char *err, size_t errlen) {
    memset(M, 0, sizeof *M);
    if (flen < 16 || memcmp(raw, "P11M", 4) != 0 || rd32(raw + 4) != 1u) {
        free(raw); return fail(err, errlen, "%s: no es P11M v1", path);
    }
    M->flags = rd32(raw + 8);
    const uint32_t nblocks = rd32(raw + 12);
    if (nblocks > 64u) { free(raw); return fail(err, errlen, "%s: demasiados bloques", path); }
    blk_t blocks[64];
    size_t off = 16;
    uint32_t nb = 0;
    for (uint32_t i = 0; i < nblocks; i++) {
        if (off + 12 > flen) { free(raw); return fail(err, errlen, "%s: bloque cortado", path); }
        uint32_t type = rd32(raw + off), size = rd32(raw + off + 4), ver = rd32(raw + off + 8);
        off += 12;
        if (size > flen - off) { free(raw); return fail(err, errlen, "%s: bloque fuera", path); }
        blocks[nb].type = type; blocks[nb].size = size; blocks[nb].ver = ver; blocks[nb].data = raw + off;
        nb++;
        off += ((size_t)size + 3u) & ~3u;
    }
    const blk_t *bg = NULL, *bm = NULL, *bt = NULL, *bsk = NULL, *ban = NULL;
    for (uint32_t i = 0; i < nb; i++) {
        if (blocks[i].type == 1u) bg = &blocks[i];
        else if (blocks[i].type == 2u) bm = &blocks[i];
        else if (blocks[i].type == 3u) bt = &blocks[i];
        else if (blocks[i].type == 4u) bsk = &blocks[i];
        else if (blocks[i].type == 6u && blocks[i].ver == 2u) ban = &blocks[i];
    }
    if (!bg && !(bsk && ban)) {
        free(raw); return fail(err, errlen, "%s: sin GEOM ni SKEL+ANIM v2", path);
    }

    /* ---- GEOM ---- */
    if (bg) {
        if (bg->size < 24) { free(raw); return fail(err, errlen, "%s: GEOM corto", path); }
        const uint8_t *g = bg->data;
        uint32_t vfmt = rd32(g), stride = rd32(g + 4), nv = rd32(g + 8), ni = rd32(g + 12);
        uint32_t itype = rd32(g + 16), nsec = rd32(g + 20);
        const uint32_t stride_esperado = vfmt == 0u ? 24u : (vfmt == 1u ? 44u : (vfmt == 2u ? 32u : 0u));
        if (stride_esperado == 0u || stride != stride_esperado) {
            free(raw); return fail(err, errlen, "%s: GEOM vfmt/stride no soportado", path);
        }
        size_t p = 24;
        if (p + (size_t)nv * stride > bg->size) { free(raw); return fail(err, errlen, "%s: GEOM vertices fuera", path); }
        M->vfmt = (int)vfmt;
        M->nv = nv;
        M->pos = (float *)malloc((size_t)nv * 3u * sizeof(float));
        M->nrm = (float *)calloc((size_t)nv * 3u, sizeof(float));
        M->uv = (float *)malloc((size_t)nv * 2u * sizeof(float));
        M->rgba = (uint8_t *)malloc((size_t)nv * 4u);
        if (vfmt == 1u) {
            M->joints = (uint8_t *)malloc((size_t)nv * 4u);
            M->weights = (uint16_t *)malloc((size_t)nv * 4u * sizeof(uint16_t));
        }
        if (!M->pos || !M->nrm || !M->uv || !M->rgba || (vfmt == 1u && (!M->joints || !M->weights))) {
            free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria");
        }
        for (uint32_t i = 0; i < nv; i++) {
            const uint8_t *v = g + p + (size_t)i * stride;
            M->pos[3u * i + 0] = rdf32(v + 0);
            M->pos[3u * i + 1] = rdf32(v + 4);
            M->pos[3u * i + 2] = rdf32(v + 8);
            if (vfmt == 0u) {
                M->uv[2u * i + 0] = rdf32(v + 12);
                M->uv[2u * i + 1] = rdf32(v + 16);
                memcpy(M->rgba + 4u * i, v + 20, 4);
            } else {
                /* vfmt 1 y vfmt 2 comparten prefijo: pos, normal i16x4, uv, rgba. */
                M->nrm[3u * i + 0] = rds16(v + 12) / 32767.0f;
                M->nrm[3u * i + 1] = rds16(v + 14) / 32767.0f;
                M->nrm[3u * i + 2] = rds16(v + 16) / 32767.0f;
                M->uv[2u * i + 0] = rdf32(v + 20);
                M->uv[2u * i + 1] = rdf32(v + 24);
                memcpy(M->rgba + 4u * i, v + 28, 4);
                if (vfmt == 1u) {
                    memcpy(M->joints + 4u * i, v + 32, 4);
                    for (int k = 0; k < 4; k++) M->weights[4u * i + (uint32_t)k] = rd16(v + 36 + 2 * k);
                }
            }
        }
        p += (size_t)nv * stride;
        size_t isz = (itype == 0u) ? 2u : 4u;
        if (p + (size_t)ni * isz > bg->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: GEOM indices fuera", path); }
        M->nt = ni / 3u;
        M->idx = (uint32_t *)malloc((size_t)ni * sizeof(uint32_t));
        if (!M->idx) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
        for (uint32_t i = 0; i < ni; i++) {
            uint32_t ix = (itype == 0u) ? (uint32_t)rd16(g + p + 2u * i) : rd32(g + p + 4u * i);
            if (ix >= nv) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: indice %u >= %u", path, ix, nv); }
            M->idx[i] = ix;
        }
        p += ((size_t)ni * isz + 3u) & ~3u;
        M->nsec = nsec;
        M->sec = (p11m_section *)calloc(nsec ? nsec : 1u, sizeof *M->sec);
        if (!M->sec) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
        if (p + (size_t)nsec * 32u > bg->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: GEOM secciones fuera", path); }
        for (uint32_t i = 0; i < nsec; i++) {
            const uint8_t *s = g + p + (size_t)i * 32u;
            M->sec[i].mat = rd32(s + 0);
            M->sec[i].first_index = rd32(s + 4);
            M->sec[i].index_count = rd32(s + 8);
            M->sec[i].first_vertex = rd32(s + 12);
            M->sec[i].vertex_count = rd32(s + 16);
            M->sec[i].topo = rd32(s + 20);
            M->sec[i].slot = rd32(s + 24);
            M->sec[i].chunk = rd32(s + 28);
        }
        /* MATL + TEX */
        if (!bm || !bt || bm->size < 4 || bt->size < 4) {
            free(raw); p11m_model_free(M); return fail(err, errlen, "%s: falta MATL/TEX", path);
        }
        const uint8_t *mt = bm->data;
        uint32_t nmat = rd32(mt);
        if (nmat > 4096u || bm->size < 4u + (size_t)nmat * 84u) {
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
            d->shader = rd32(s + 32);
            d->blend = rd32(s + 36);
            d->atest_ref = rd32(s + 40);
            d->cull = rd32(s + 44);
            uint32_t tex_index = rd32(s + 48);
            d->tex = ((int)tex_index < (int)0) ? -1 : (tex_index < 1000000u ? (int)tex_index : -1);
            d->flags = rd32(s + 52);
            d->src_tex_id = rd32(s + 56);
            d->src_slot = rd32(s + 60);
            d->src_chunk = rd32(s + 64);
            for (int k = 0; k < 4; k++) d->base_color[k] = rdf32(s + 68 + (uint32_t)k * 4u);
        }
        const uint8_t *tx = bt->data;
        uint32_t ntex = rd32(tx);
        if (ntex > 512u) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: demasiadas texturas", path); }
        M->ntex = ntex;
        M->tex = (p11m_tex *)calloc(ntex ? ntex : 1u, sizeof *M->tex);
        if (!M->tex) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
        size_t tp = 4;
        for (uint32_t i = 0; i < ntex; i++) {
            if (tp + 24 > bt->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: TEX cabecera %u", path, i); }
            uint32_t w = rd32(tx + tp + 4), h = rd32(tx + tp + 8);
            uint32_t fmt = rd32(tx + tp + 12), nm = rd32(tx + tp + 16);
            tp += 24;
            if (fmt != 0u || !w || !h || w > 4096u || h > 4096u || nm == 0u || nm > 16u) {
                free(raw); p11m_model_free(M); return fail(err, errlen, "%s: TEX %u invalida", path, i);
            }
            p11m_tex *T = &M->tex[i];
            T->w = (int)w; T->h = (int)h; T->fmt = 0; T->nmips = nm;
            T->mips = (p11m_mip *)calloc(nm, sizeof *T->mips);
            if (!T->mips) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
            size_t mw = w, mh = h;
            for (uint32_t lv = 0; lv < nm; lv++) {
                size_t bytes = mw * mh * 4u;
                if (tp + bytes > bt->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: TEX %u mip fuera", path, i); }
                T->mips[lv].w = (int)mw; T->mips[lv].h = (int)mh; T->mips[lv].len = bytes;
                T->mips[lv].data = (uint8_t *)malloc(bytes);
                if (!T->mips[lv].data) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
                memcpy(T->mips[lv].data, tx + tp, bytes);
                tp += bytes;
                mw = mw > 1 ? mw / 2 : 1;
                mh = mh > 1 ? mh / 2 : 1;
            }
        }
        for (uint32_t i = 0; i < nsec; i++)
            if (M->sec[i].mat >= nmat) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: seccion material %u >= %u", path, M->sec[i].mat, nmat); }
    }

    /* ---- SKEL ---- */
    if (bsk) {
        if (bsk->size < 8) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: SKEL corto", path); }
        uint32_t nb = rd32(bsk->data);
        if (nb > 64u || bsk->size != 8u + (size_t)nb * 140u) {
            free(raw); p11m_model_free(M); return fail(err, errlen, "%s: SKEL invalido", path);
        }
        M->nbones = nb;
        M->bones = (p11m_bone_skel *)calloc(nb ? nb : 1u, sizeof *M->bones);
        if (!M->bones) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
        for (uint32_t i = 0; i < nb; i++) {
            const uint8_t *s = bsk->data + 8 + (size_t)i * 140u;
            p11m_bone_skel *b = &M->bones[i];
            memcpy(b->name, s, 32); b->name[31] = 0;
            b->parent = rd32(s + 32);
            for (int k = 0; k < 3; k++) b->t[k] = rdf32(s + 36 + (uint32_t)k * 4);
            for (int k = 0; k < 4; k++) b->r[k] = rdf32(s + 48 + (uint32_t)k * 4);
            for (int k = 0; k < 3; k++) b->s[k] = rdf32(s + 64 + (uint32_t)k * 4);
            for (int k = 0; k < 16; k++) b->inv_bind[k] = rdf32(s + 76 + (uint32_t)k * 4);
        }
    }

    /* ---- ANIM v2 ---- */
    if (ban) {
        if (ban->size < 4) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: ANIM v2 corto", path); }
        const uint8_t *a = ban->data;
        uint32_t nc = rd32(a);
        if (nc > 8192u) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: demasiados clips", path); }
        M->nclips = nc;
        M->clips = (p11m_clip *)calloc(nc ? nc : 1u, sizeof *M->clips);
        if (!M->clips) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
        size_t p = 4;
        for (uint32_t i = 0; i < nc; i++) {
            if (p + 48 > ban->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: clip %u truncado", path, i); }
            const uint8_t *s = a + p;
            p11m_clip *c = &M->clips[i];
            memcpy(c->name, s, 32); c->name[31] = 0;
            c->flags = rd32(s + 32);
            c->nframes = rd32(s + 36);
            c->prefix_len = rd32(s + 40);
            uint32_t dlen = rd32(s + 44);
            p += 48;
            if (p + dlen > ban->size) { free(raw); p11m_model_free(M); return fail(err, errlen, "%s: clip %u datos fuera", path, i); }
            c->len = dlen;
            c->data = (uint8_t *)malloc(dlen ? dlen : 1u);
            if (!c->data) { free(raw); p11m_model_free(M); return fail(err, errlen, "sin memoria"); }
            if (dlen) memcpy(c->data, a + p, dlen);
            p += ((size_t)dlen + 3u) & ~3u;
        }
    }
    snprintf(M->source, sizeof M->source, "%s", path);
    free(raw);
    return 0;
}

/* Carga un .p11m suelto o una entrada type=2 (modelo/animacion) de un pack .p11p v1. */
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

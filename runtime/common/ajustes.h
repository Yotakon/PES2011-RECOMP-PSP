/* PES2011Recomp/ajustes.txt: el único archivo de configuración. Líneas clave=valor como las escribe
 * java.util.Properties (LauncherActivity); las claves PES11_* se aplican además al entorno. */
#ifndef PES11_AJUSTES_H
#define PES11_AJUSTES_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Deshace los escapes de Properties (\: \= \\ \uXXXX) y deja UTF-8. */
static inline void ajustes_texto(char *s) {
    char *d = s;
    while (*s) {
        if (*s != '\\' || !s[1]) { *d++ = *s++; continue; }
        unsigned u = 0;
        if (s[1] == 'u' && sscanf(s + 2, "%4x", &u) == 1 && strlen(s) >= 6) {
            s += 6;
            if (u < 0x80) *d++ = (char)u;
            else if (u < 0x800) { *d++ = (char)(0xC0 | u >> 6); *d++ = (char)(0x80 | (u & 63)); }
            else { *d++ = (char)(0xE0 | u >> 12); *d++ = (char)(0x80 | (u >> 6 & 63)); *d++ = (char)(0x80 | (u & 63)); }
        } else {
            *d++ = s[1] == 't' ? '\t' : s[1];
            s += 2;
        }
    }
    *d = 0;
}

/* Llama a `uso` con cada clave y valor. */
static inline void ajustes_recorrer(const char *root, void (*uso)(const char *, const char *, void *), void *ctx) {
    char path[1024], line[2096];
    snprintf(path, sizeof path, "%s/ajustes.txt", root);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (line[0] == '#' || line[0] == '!' || !eq) continue;
        *eq = 0;
        ajustes_texto(line);
        ajustes_texto(eq + 1);
        uso(line, eq + 1, ctx);
    }
    fclose(f);
}

struct ajuste_busca { const char *clave; char *out; size_t size; int hallado; };
static inline void ajuste_compara(const char *k, const char *v, void *ctx) {
    struct ajuste_busca *b = ctx;
    if (strcmp(k, b->clave) || !*v) return;
    snprintf(b->out, b->size, "%s", v);
    b->hallado = 1;
}

/* 1 si la clave existe y tiene valor. */
static inline int pes11_ajuste(const char *root, const char *clave, char *out, size_t size) {
    struct ajuste_busca b = { clave, out, size, 0 };
    ajustes_recorrer(root, ajuste_compara, &b);
    return b.hallado;
}
#endif

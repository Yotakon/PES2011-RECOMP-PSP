/* PES11_PERF=1: tiempo exclusivo de cada etapa del hilo de dibujo (al entrar en una etapa anidada,
 * la de fuera deja de contar, de modo que las etapas se pueden sumar). */
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
enum { GF_FUERA, GF_PRIM, GF_ESTADO, GF_TEXTURA, GF_VERTICES, GF_INDICES, GF_CUERPO,
       GF_COPIA, GF_GRABA, GF_ENVIO, GF_ESPERA_GPU, GF_PRESENTA, GF_N };
static int gf_activo = -1;
static uint64_t gf_ns[GF_N], gf_cambios;
static __thread int gf_actual;
static __thread uint64_t gf_desde;

static inline int gf_on(void) {
    if (gf_activo < 0) { const char *e = getenv("PES11_PERF"); gf_activo = e && *e == '1'; }
    return gf_activo;
}
/* En arm64 el contador del procesador: con clock_gettime el perfilador costaba 6-13 ms/cuadro en el
 * dispositivo (decenas de miles de cambios de etapa). Los tiempos se guardan en marcas y se pasan a ns al informar. */
static inline uint64_t gf_reloj(void) {
#ifdef __aarch64__
    uint64_t v;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
#endif
}
static inline double gf_ns_por_marca(void) {
#ifdef __aarch64__
    uint64_t f;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return 1e9 / (double)f;
#else
    return 1.0;
#endif
}
/* Pasa a la etapa `nueva` y devuelve la anterior. */
static inline int gf_pasa(int nueva) {
    if (!gf_on()) return 0;
    const uint64_t t = gf_reloj();
    const int antes = gf_actual;
    if (antes) gf_ns[antes] += t - gf_desde;
    gf_actual = nueva;
    gf_desde = t;
    gf_cambios++;
    return antes;
}
static inline void gf_vuelve(const int *antes) { if (gf_activo > 0) gf_pasa(*antes); }
/* En el bloque actual: etapa `f` hasta salir por cualquier camino. */
#define GF_FASE(f) __attribute__((cleanup(gf_vuelve))) const int gf_antes_ = gf_pasa(f)

#include "boot.h"
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "pes2011_funcs.h"
#include "overlays.h"
#include "ge.h"
#include "mpeg.h"

#define ENTRY 0x08A37EF8u   /* allegrexrecomp info */
#define GP    0x08B099E0u

static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int load_elf(const unsigned char *e, size_t n, uint32_t *end) {
    if (n < 52 || memcmp(e, "\177ELF", 4)) return -1;
    for (int i = 0; i < (e[44] | e[45] << 8); i++) {
        const size_t at = le32(e + 28) + (size_t)i * (e[42] | e[43] << 8);
        if (at + 32 > n) return -1;
        const unsigned char *ph = e + at;
        if (le32(ph) != 1) continue;
        const uint32_t off = le32(ph + 4), va = le32(ph + 8), fsz = le32(ph + 16), msz = le32(ph + 20);
        if ((size_t)off + fsz > n || psp_mem_write_block(va, e + off, fsz)) return -1;
        if (va + msz > *end) *end = va + msz;
    }
    return 0;
}

void psp_unimplemented(uint32_t addr, const char *what) {
    static int k;
    if (k++ < 40) fprintf(stderr, "unimplemented %s at 0x%08X\n", what, addr);
}

int pes2011_boot(const unsigned char *elf, size_t size, const char *root) {
    uint32_t module_end = 0;
    if (psp_mem_init() || load_elf(elf, size, &module_end)) return -1;
    psp_hle_init();
    pes6_mpeg_init();
    pes6_overlays_init();
    pes6_ge_init();
    psp_io_set_root(root);
    psp_sysmem_set_range((module_end + 0xFFu) & ~0xFFu, 0);
    psp_cpu_reset();
    psp_recomp_register();
    psp_cpu.r[PSP_REG_GP] = GP;
    psp_cpu.r[PSP_REG_SP] = 0x087FF000u;
    psp_cpu.r[PSP_REG_RA] = 0;
    psp_cpu.r[PSP_REG_K0] = 0x087F0000u;
    psp_cpu.r[PSP_REG_K1] = 0x087F1000u;
    return 0;
}

void pes2011_run(void) {
    psp_dispatch(ENTRY);
    psp_threadman_run();
}

/* El anfitrión presenta desde cada espera de vblank, y varios hilos del juego esperan vblank. Si
 * presentar tarda más que un fotograma, sin este freno el juego casi no avanza (pantalla en negro).
 * Solo si presentar tardó más de un fotograma (`c` µs) se espera 3·c (máximo 0,5 s) antes de volver a presentar. */
static uint64_t present_start, present_next;

static uint64_t host_usec(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

int pes2011_present_due(void) {
    const uint64_t now = host_usec();
    if (now < present_next) return 0;
    present_start = now;
    return 1;
}

void pes2011_present_done(void) {
    const uint64_t now = host_usec();
    const uint64_t cost = now - present_start;
    /* Con tope: el trabajo de dibujo se acumula mientras no se presenta, así que una espera sin límite
     * encarece la presentación siguiente y alarga a su vez la espera, hasta casi no mostrar nada. */
    const uint64_t wait = 3 * cost < 500000 ? 3 * cost : 500000;
    present_next = cost > 16683 ? now + wait : 0;   /* a ritmo normal no se salta nada */
}

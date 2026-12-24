/* Minimal PES 2011 (ULUS10553) host: load the ELF, run module_start and the scheduler. */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "pes2011_funcs.h"
#include "overlays.h"
#include "ge.h"

#define ENTRY 0x08A37EF8u   /* allegrexrecomp info */
#define GP    0x08B099E0u

static uint32_t module_end;
static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int load_elf(const char *path) {
    FILE *f = fopen(path, "rb");
    unsigned char eh[52], ph[32];
    if (!f || fread(eh, 1, sizeof eh, f) != sizeof eh || memcmp(eh, "\177ELF", 4)) return -1;
    for (int i = 0; i < (eh[44] | eh[45] << 8); i++) {
        fseek(f, le32(eh + 28) + i * (eh[42] | eh[43] << 8), SEEK_SET);
        if (fread(ph, 1, sizeof ph, f) != sizeof ph) return -1;
        if (le32(ph) != 1) continue;
        uint32_t off = le32(ph + 4), va = le32(ph + 8), fsz = le32(ph + 16), msz = le32(ph + 20);
        unsigned char *b = malloc(fsz);
        fseek(f, off, SEEK_SET);
        if (!b || fread(b, 1, fsz, f) != fsz || psp_mem_write_block(va, b, fsz)) return -1;
        free(b);
        if (va + msz > module_end) module_end = va + msz;
    }
    fclose(f);
    return 0;
}

void psp_unimplemented(uint32_t addr, const char *what) {
    static int n;
    if (n++ < 40) fprintf(stderr, "unimplemented %s at 0x%08X\n", what, addr);
}

static void on_end(int sig) {
    fprintf(stderr, "\n== signal %d ==\n", sig);
    psp_trace_dump();
    psp_threadman_dump(stderr);
    psp_hle_dump_recent(stderr);
    fprintf(stderr, "vblanks=%llu flips=%llu io_bytes=%llu fb=0x%08X\n",
            (unsigned long long)psp_display_vblanks(), (unsigned long long)psp_display_flips(),
            (unsigned long long)psp_io_bytes_read(), psp_display_framebuffer());
    pes6_ge_report(stderr);
    fprintf(stderr, "capture=%d\n", pes6_ge_capture("run/fb.ppm", psp_display_framebuffer(),
            psp_display_stride(), psp_display_format()));
    _exit(sig == SIGALRM ? 0 : 1);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s EBOOT.elf [seconds]\n", argv[0]); return 2; }
    if (psp_mem_init() || load_elf(argv[1])) { fprintf(stderr, "load failed\n"); return 1; }
    psp_hle_init();
    pes6_overlays_init();
    pes6_ge_init();
    psp_io_set_root("run");
    psp_sysmem_set_range((module_end + 0xFFu) & ~0xFFu, 0);
    psp_cpu_reset();
    psp_recomp_register();
    psp_cpu.r[PSP_REG_GP] = GP;
    psp_cpu.r[PSP_REG_SP] = 0x087FF000u;
    psp_cpu.r[PSP_REG_RA] = 0;
    psp_cpu.r[PSP_REG_K0] = 0x087F0000u;
    psp_cpu.r[PSP_REG_K1] = 0x087F1000u;
    signal(SIGALRM, on_end); signal(SIGSEGV, on_end); signal(SIGABRT, on_end);
    alarm(argc > 2 ? atoi(argv[2]) : 20);
    psp_dispatch(ENTRY);
    psp_threadman_run();
    fprintf(stderr, "scheduler returned\n");
    psp_hle_dump_recent(stderr);
    return 0;
}

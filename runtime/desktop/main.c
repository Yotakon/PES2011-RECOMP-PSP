/* Minimal PES 2011 (ULUS10553) host: load the ELF, run module_start and the scheduler. */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "boot.h"
#include "ge.h"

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
    static unsigned char elf[16u << 20];
    FILE *f = fopen(argv[1], "rb");
    size_t n = f ? fread(elf, 1, sizeof elf, f) : 0;
    if (f) fclose(f);
    if (pes2011_boot(elf, n, "run")) { fprintf(stderr, "load failed\n"); return 1; }
    signal(SIGALRM, on_end); signal(SIGSEGV, on_end); signal(SIGABRT, on_end);
    alarm(argc > 2 ? atoi(argv[2]) : 20);
    pes2011_run();
    fprintf(stderr, "scheduler returned\n");
    psp_hle_dump_recent(stderr);
    return 0;
}

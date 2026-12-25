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
#include "camera.h"
#include "ge.h"
#include "mode60.h"
#include "ps2pad.h"

/* Pruebas sin ventana. PES2011_PAD="vblank:botones,..." pulsa durante 8 vblanks cada entrada;
   PES2011_SHOTS=N guarda run/shot-<vblank>.ppm cada N vblanks. */
extern void (*psp_display_on_vblank)(void);
extern void (*psp_display_on_flip)(void);
static int g_gpu;
static void on_flip(void) {
#ifdef PES11_USE_VK
    if (g_gpu) {
        static uint32_t buf[1024 * 272];
        const uint32_t fb = psp_display_framebuffer();
        if (!pes11_ge_gl_present(fb, 0, 0) &&
            pes11_ge_read_rgba(buf, fb, psp_display_stride(), psp_display_format()) == 0)
            pes11_ge_gl_present_pixels(buf, 0, 0);
    }
#endif
}
static void on_vblank(void) {
    pes11_ge_pump();
    static const char *pad; static int every = -1; static unsigned long long next, until, held;
    if (every < 0) {
        pad = getenv("PES2011_PAD");
        const char *e = getenv("PES2011_SHOTS");
        every = e ? atoi(e) : 0;
    }
    const unsigned long long v = psp_display_vblanks();
    if (pad && *pad && !next) {
        char *q;
        next = strtoull(pad, &q, 0);
        held = *q == ':' ? strtoull(q + 1, &q, 0) : 0;
        pad = *q == ',' ? q + 1 : "";
    }
    if (next && v >= next) { psp_ctrl_set((uint32_t)held, 128, 128); until = v + 8; next = 0; }
    else if (until && v >= until) { psp_ctrl_set(0, 128, 128); until = 0; }
    if (every > 0 && v % every == 0) {
        char path[64];
        snprintf(path, sizeof path, "run/shot-%05llu.ppm", v);
        pes11_ge_capture(path, psp_display_framebuffer(), psp_display_stride(), psp_display_format());
    }
}

static void on_end(int sig) {
    fprintf(stderr, "\n== signal %d ==\n", sig);
    psp_trace_dump();
    psp_threadman_dump(stderr);
    psp_hle_dump_recent(stderr);
    fprintf(stderr, "vblanks=%llu flips=%llu io_bytes=%llu fb=0x%08X\n",
            (unsigned long long)psp_display_vblanks(), (unsigned long long)psp_display_flips(),
            (unsigned long long)psp_io_bytes_read(), psp_display_framebuffer());
    pes11_ge_report(stderr);
    fprintf(stderr, "capture=%d\n", pes11_ge_capture("run/fb.ppm", psp_display_framebuffer(),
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
    pes11_mode60_enable();
    pes11_ps2pad_enable();
    signal(SIGALRM, on_end); signal(SIGSEGV, on_end); signal(SIGABRT, on_end);
    alarm(argc > 2 ? atoi(argv[2]) : 20);
    psp_display_on_vblank = on_vblank;
    if (getenv("PES2011_REALTIME")) psp_threadman_set_realtime(1);
    int wide = getenv("PES11_WIDE") ? atoi(getenv("PES11_WIDE")) : 480;
    wide = wide < 480 ? 480 : wide > 1024 ? 1024 : wide & ~1;
    pes_camera_set_wide(wide);
#ifdef PES11_USE_VK
    /* Pruebas de escritorio con el rasterizador Vulkan (p. ej. lavapipe), sin ventana. */
    if (getenv("PES11_GPU")) {
        const int scale = getenv("PES11_GE_SCALE") ? atoi(getenv("PES11_GE_SCALE")) : 1;
        if (pes11_ge_gl_enable(scale)) { fprintf(stderr, "Vulkan no arrancó\n"); return 1; }
        pes11_ge_gl_configure(scale, 0, 1);
        pes11_ge_gl_set_wide_max(wide);
        pes11_ge_gl_set_wide(wide);
        g_gpu = 1;
        psp_display_on_flip = on_flip;
    }
#endif
    if (pes11_ge_thread_start(NULL) != 0) fprintf(stderr, "sin hilo del GE\n");   /* siempre en su hilo */
    pes2011_run();
    fprintf(stderr, "scheduler returned\n");
    psp_hle_dump_recent(stderr);
    return 0;
}

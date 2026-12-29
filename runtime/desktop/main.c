/* Minimal PES 2011 (ULUS10553) host: load the ELF, run module_start and the scheduler. */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include "boot.h"
#include "camera.h"
#include "ge.h"
#include "mode60.h"
#include "highlod.h"
#include "ps2pad.h"
#include "net.h"

/* Pruebas sin ventana. PES2011_PAD="vblank:botones,..." pulsa durante 8 vblanks cada entrada;
   PES2011_SHOTS=N guarda run/shot-<vblank>.ppm cada N vblanks.
   PES2011_BENCH_VBLANK=V (y opcionalmente PES2011_BENCH_SPLIT=S): al llegar al vblanco V imprime
   [bench] con tiempos, CPU del proceso/GE y el informe del GE, y termina. */
extern void (*psp_display_on_vblank)(void);
extern void (*psp_display_on_flip)(void);
static int g_gpu;
static unsigned long long g_bench_until, g_bench_split, g_bench_t0;
static uint64_t g_bench_split_us;
static uint64_t bench_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}
static void bench_done(unsigned long long v) {
    if (g_bench_split && !g_bench_split_us && v >= g_bench_split) {
        g_bench_split_us = bench_now();
        fprintf(stderr, "[split] vblanks=%llu flips=%llu sec=%.3f\n",
                v, (unsigned long long)psp_display_flips(), (double)(g_bench_split_us - g_bench_t0) / 1e6);
        pes11_ge_report(stderr);                   /* totales en el punto de partida */
        fflush(stderr);
    }
    if (!g_bench_until || v < g_bench_until) return;
    g_bench_until = 0;
    pes11_ge_report(stderr);                       /* drena el hilo del GE antes de medir */
    const double sec = (double)(bench_now() - g_bench_t0) / 1e6;
    const double part = g_bench_split_us ? (double)(bench_now() - g_bench_split_us) / 1e6 : sec;
    struct timespec c;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c);
    uint64_t gc = 0, gw = 0;
    pes11_ge_thread_stats(&gc, &gw);
    fprintf(stderr, "[bench] vblanks=%llu flips=%llu sec=%.3f part_sec=%.3f proc_cpu=%.3f ge_cpu=%.3f ge_wait=%.3f\n",
            v, (unsigned long long)psp_display_flips(), sec, part,
            (double)c.tv_sec + (double)c.tv_nsec / 1e9, (double)gc / 1e9, (double)gw / 1e9);
    fflush(stderr);
    _exit(0);
}
static int g_frame_log = -1;
static int g_shot_flip_at = -1, g_shot_flip_done;
static uint64_t g_fl_last, g_fl_gc, g_fl_gw, g_fl_cpu, g_fl_n;
static uint64_t bench_cpu_ns(void) {
    struct timespec c;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c);
    return (uint64_t)c.tv_sec * 1000000000ull + (uint64_t)c.tv_nsec;
}
static void on_flip(void) {
#ifdef PES11_USE_VK
    if (g_gpu) {
        if (g_frame_log < 0) g_frame_log = getenv("PES11_FRAME_LOG") ? 1 : 0;
        const uint64_t t = bench_now();
        if (g_frame_log) {
            uint64_t gc = 0, gw = 0;
            pes11_ge_thread_stats(&gc, &gw);
            const uint64_t pc = bench_cpu_ns();
            if (g_fl_n)
                fprintf(stderr, "[frame] n=%llu v=%llu ms=%.2f cpu=%.2f ge_cpu=%.2f ge_wait=%.2f\n",
                        (unsigned long long)g_fl_n, (unsigned long long)psp_display_vblanks(),
                        (double)(t - g_fl_last) / 1000.0,
                        (double)(pc - g_fl_cpu) / 1e6,
                        (double)(gc - g_fl_gc) / 1e6, (double)(gw - g_fl_gw) / 1e6);
            g_fl_last = t; g_fl_gc = gc; g_fl_gw = gw; g_fl_cpu = pc; g_fl_n++;
        }
        static uint32_t buf[1024 * 272];
        const uint32_t fb = psp_display_framebuffer();
        if (!pes11_ge_gl_present(fb, 0, 0) &&
            pes11_ge_read_rgba(buf, fb, psp_display_stride(), psp_display_format()) == 0)
            pes11_ge_gl_present_pixels(buf, 0, 0);
        /* PES11_SHOT_FLIP_AT=vblanco + PES11_SHOT_FLIP_PATH=ruta: captura el target
         * inmediatamente despues del present de ese flip (referencia exacta del cuadro
         * que se acaba de dibujar, sin esperar al siguiente vblank). */
        if (g_shot_flip_at > 0 && !g_shot_flip_done &&
            (unsigned long long)g_shot_flip_at <= psp_display_vblanks()) {
            const char *sp = getenv("PES11_SHOT_FLIP_PATH");
            if (!sp || !*sp) sp = "run/shot-flip.ppm";
            const int rc = pes11_ge_capture(sp, fb, psp_display_stride(), psp_display_format());
            fprintf(stderr, "[shots] flip capturado en vblank %llu -> %s (rc=%d)\n",
                    (unsigned long long)psp_display_vblanks(), sp, rc);
            g_shot_flip_done = 1;
        }
    }
#endif
}
static unsigned long long g_ctl_until;
static int g_ctl_on = -1;
/* PES11_CTL=1 (o ruta): control en vivo por archivo para pruebas de escritorio. Se deja una
 * orden por línea en la ruta (p. ej. run/ctl) y el host la consume:
 *   press 0x4000        pulsa esos botones durante 8 vblancos
 *   shot  nombre.png    captura el cuadro actual en run/nombre.png (PPM; extensión libre)
 *   quit                termina el host
 * El archivo se borra al consumirlo; escribir antes en .tmp y renombrar evita leer a medias. */
static void ctl_poll(unsigned long long v) {
    if (g_ctl_on < 0) { const char *e = getenv("PES11_CTL"); g_ctl_on = e && *e && *e != '0' ? 1 : 0; }
    if (!g_ctl_on) return;
    const char *p = getenv("PES11_CTL");
    char path[256];
    if (p && *p && *p != '1') snprintf(path, sizeof path, "%s", p);
    else snprintf(path, sizeof path, "run/ctl");
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    if (!fgets(line, sizeof line, f)) { fclose(f); return; }
    fclose(f);
    remove(path);
    char *nl = strchr(line, '\n'); if (nl) *nl = 0;
    if (!strncmp(line, "press ", 6)) {
        psp_ctrl_set((uint32_t)strtoul(line + 6, NULL, 0), 128, 128);
        g_ctl_until = v + 8;
        fprintf(stderr, "[ctl] press %s\n", line + 6);
    } else if (!strncmp(line, "shot ", 5)) {
        char out[300];
        snprintf(out, sizeof out, "run/%s.ppm", line + 5);
        pes11_ge_capture(out, psp_display_framebuffer(), psp_display_stride(), psp_display_format());
        fprintf(stderr, "[ctl] shot %s\n", out);
    } else if (!strncmp(line, "quit", 4)) {
        fprintf(stderr, "[ctl] quit\n");
        fflush(stderr);
        _exit(0);
    }
}
static void on_vblank(void) {
    pes11_ge_pump();
    pes11_net_tick();
    static const char *pad; static int every = -1; static unsigned long long next, until, held;
    if (every < 0) {
        pad = getenv("PES2011_PAD");
        const char *e = getenv("PES2011_SHOTS");
        every = e ? atoi(e) : 0;
    }
    const unsigned long long v = psp_display_vblanks();
    ctl_poll(v);
    if (g_ctl_until && v >= g_ctl_until) { psp_ctrl_set(0, 128, 128); g_ctl_until = 0; }
    if (pad && *pad && !next) {
        char *q;
        next = strtoull(pad, &q, 0);
        held = *q == ':' ? strtoull(q + 1, &q, 0) : 0;
        pad = *q == ',' ? q + 1 : "";
    }
    if (next && v >= next) { psp_ctrl_set((uint32_t)held, 128, 128); until = v + 8; next = 0; }
    else if (until && v >= until) { psp_ctrl_set(0, 128, 128); until = 0; }
    const char *desde = getenv("PES2011_SHOTS_FROM");     /* para videos: no guardar lo anterior */
    if (every > 0 && v % every == 0 && (!desde || v >= strtoull(desde, NULL, 0))) {
        char path[64];
        snprintf(path, sizeof path, "run/shot-%05llu.ppm", v);
        pes11_ge_capture(path, psp_display_framebuffer(), psp_display_stride(), psp_display_format());
    }
    bench_done(v);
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
    pes11_highlod_enable();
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
    if (getenv("PES2011_BENCH_VBLANK")) g_bench_until = strtoull(getenv("PES2011_BENCH_VBLANK"), NULL, 0);
    if (getenv("PES11_SHOT_FLIP_AT")) g_shot_flip_at = atoi(getenv("PES11_SHOT_FLIP_AT"));
    if (getenv("PES2011_BENCH_SPLIT")) g_bench_split = strtoull(getenv("PES2011_BENCH_SPLIT"), NULL, 0);
    g_bench_t0 = bench_now();
    pes2011_run();
    fprintf(stderr, "scheduler returned\n");
    psp_hle_dump_recent(stderr);
    return 0;
}

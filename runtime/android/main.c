/* Host Android: NativeActivity sin Java. El juego corre en su propio hilo; cada vblank se presenta el
 * fotograma con Vulkan. Mando físico y botones táctiles. ISO en /sdcard/PES2011Recomp/. */
#include <aaudio/AAudio.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <psprecomp/hle.h>
#include <psprecomp/vfpu.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "audio.h"
#include "boot.h"
#include "camera.h"
#include <jni.h>
#include <stdatomic.h>
#include "ge.h"
#include "iso_eboot.h"
#include "mode60.h"
#include "highlod.h"
#include "ps2pad.h"
#include "mpeg.h"
#include "no_iso.h"
#include "osk.h"
#include "savemenu.h"
#include "lang.h"
#include "ui_layout.h"

#define ROOT "/sdcard/PES2011Recomp"
#define ISO  ROOT "/PES2011.iso"           /* la de siempre; "Datos" puede elegir otra */
static char g_iso[1024] = ISO;
#define ELF  ROOT "/EBOOT.elf"            /* se saca de la ISO; el APK no lleva datos del juego */
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "pes2011", __VA_ARGS__)

extern void (*psp_display_on_vblank)(void);
extern void (*psp_display_on_flip)(void);

/* Botones de PSP: solo para las pantallas propias (menú de partidas y teclado). */
enum { PSP_SELECT = 0x1, PSP_START = 0x8, PSP_UP = 0x10, PSP_RIGHT = 0x20, PSP_DOWN = 0x40,
       PSP_LEFT = 0x80, PSP_L = 0x100, PSP_R = 0x200, PSP_TRIANGLE = 0x1000, PSP_CIRCLE = 0x2000,
       PSP_CROSS = 0x4000, PSP_SQUARE = 0x8000 };
/* Botones de PS2: mapa interno que usa el juego (DualShock 2, pulsado = 1). */
enum { PAD_SELECT = 0x1, PAD_L3 = 0x2, PAD_R3 = 0x4, PAD_START = 0x8,
       PAD_UP = 0x10, PAD_RIGHT = 0x20, PAD_DOWN = 0x40, PAD_LEFT = 0x80,
       PAD_L2 = 0x100, PAD_R2 = 0x200, PAD_L1 = 0x400, PAD_R1 = 0x800,
       PAD_TRIANGLE = 0x1000, PAD_CIRCLE = 0x2000, PAD_CROSS = 0x4000, PAD_SQUARE = 0x8000 };
static uint32_t psp_buttons_from_pad(uint32_t b) {
    uint32_t p = b & ~(PAD_L2 | PAD_R2 | PAD_L1 | PAD_R1);
    if (b & PAD_L1) p |= PSP_L;
    if (b & PAD_R1) p |= PSP_R;
    return p;
}

/* ge_vk.c (Vulkan); conserva los nombres pes11_ge_gl_* de la interfaz del GE. */
void pes11_vk_set_window(void *w);
void pes11_vk_swap(void);
void pes11_vk_overlay(const void *verts, int n, int w, int h);
void pes11_vk_overlay_font(const uint8_t *r8, int w, int h);

int pes11_lang = PES11_LANG_EN;                     /* idioma de las pantallas propias (lang.h) */

/* La superficie es del hilo que dibuja: la interfaz solo pide el cambio y espera. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static ANativeWindow *g_want, *g_cur;
static int g_w, g_h, g_running, g_vk;
static uint32_t g_frame[480 * 272];
static atomic_uint g_touch, g_keys, g_hat;      /* botones PS2 pulsados por táctil, teclas y cruceta del mando */
static uint8_t g_ax = 128, g_ay = 128, g_rx = 128, g_ry = 128;   /* sticks del mando físico */
static atomic_uint g_axis_l2, g_axis_r2;        /* presión 0..255 de los gatillos analógicos */
static atomic_int g_tap, g_back;                  /* toque y botón Atrás, para el menú de partidas */
static _Atomic float g_tap_x, g_tap_y;
static struct android_app *g_app;

/* Botones táctiles con la forma y el mapa del mando de PS2 (DualShock 2), en unidades de 480x272;
 * x < 0 cuenta desde la derecha. hw x hh son los medios lados; shape es el de shaders/ov.frag; prm
 * es la proporción hw/hh o, en la cruceta, la dirección; label se dibuja encima (L1/L2/R1/R2...). */
static const struct { float x, y, hw, hh; uint32_t bit; int shape; float prm; const char *label; } BTN[] = {
    { 56, 86.5f, 17.5f, 17.5f, PAD_UP, 25, 0, 0 },    { 56, 137.5f, 17.5f, 17.5f, PAD_DOWN, 25, 2, 0 },
    { 30.5f, 112, 17.5f, 17.5f, PAD_LEFT, 25, 3, 0 }, { 81.5f, 112, 17.5f, 17.5f, PAD_RIGHT, 25, 1, 0 },
    { -58, 102, 18.5f, 18.5f, PAD_TRIANGLE, 1, 1, 0 }, { -58, 174, 18.5f, 18.5f, PAD_CROSS, 3, 1, 0 },
    { -94, 138, 18.5f, 18.5f, PAD_SQUARE, 4, 1, 0 },   { -22, 138, 18.5f, 18.5f, PAD_CIRCLE, 2, 1, 0 },
    { 45, 14, 32, 9, PAD_L1, 26, 32.0f / 9.0f, "L1" }, { 45, 38, 32, 9, PAD_L2, 26, 32.0f / 9.0f, "L2" },
    { -45, 14, 32, 9, PAD_R1, 26, 32.0f / 9.0f, "R1" }, { -45, 38, 32, 9, PAD_R2, 26, 32.0f / 9.0f, "R2" },
    { 135, 248, 18, 6, PAD_L3, 26, 18.0f / 6.0f, "L3" },
    { 205, 248, 19, 6, PAD_SELECT, 26, 19.0f / 6.0f, "SELECT" },
    { 255, 248, 19, 6, PAD_START, 26, 19.0f / 6.0f, "START" },
    { 325, 248, 18, 6, PAD_R3, 26, 18.0f / 6.0f, "R3" },
};
#define NBTN ((int)(sizeof BTN / sizeof BTN[0]))

/* Sticks analógicos (izquierdo y derecho): centro, radio de la base, radio del mando y dedo que los
 * tiene (-1: ninguno). x < 0 cuenta desde la derecha, como en BTN. */
#define NNUB 2
static const struct { float x, y, r, knob; } NUB[NNUB] = {
    { 56, 210, 27, 19 },
    { -50, 216, 23, 16 },
};
static atomic_int g_nub_id[NNUB] = { -1, -1 };
static _Atomic float g_nub_x[NNUB], g_nub_y[NNUB];   /* -1..1 */

typedef struct { float x, y, u, v, r, g, b, shape, pressed, aspect; } ov_vert;

static void draw_controls(void);

/* Botones táctiles, según "Controles": 0 se ocultan con un mando conectado, 1 siempre visibles,
 * 2 ocultos. */
static int g_controls_mode;
static int g_analog_triggers;       /* 0 por defecto: L2/R2 digitales; 1: ejes analógicos */
static atomic_int g_hide;

/* Con el GE en su hilo, solo él toca Vulkan: el del juego le pide cada cosa. */
static void set_window_job(void) { pes11_vk_set_window(g_cur); }

/* Aplica un cambio de ventana pedido por la interfaz. Con g_lock tomado. */
static void apply_window(void) {
    if (g_want == g_cur) return;
    g_cur = g_want;
    if (g_vk) pes11_ge_call(set_window_job);
    if (g_cur) { g_w = ANativeWindow_getWidth(g_cur); g_h = ANativeWindow_getHeight(g_cur); }
    pthread_cond_broadcast(&g_cond);
}

/* Lo elegido en "Gráficos" del menú (LauncherActivity). Sin elección: resolución según el alto de la
 * pantalla (hasta 3x) y pantalla completa si es más ancha que 16:9. */
static int g_full;        /* pantalla completa: cuadro ancho en vez de 480x272 */
static int g_wide, g_wide_max;
static int g_gpu_cap = 3; /* techo de resolución automática según la GPU (Tabla de PES 6, docs/32 §9) */
static int g_scale_auto = 1;

/* Techo de resolución automática por GPU: mismas clases medidas en PES 6
 * (Adreno 5xx 1x, 610-649 2x, 650+ 3x; Mali-G31/G51/G52 1x, G57/G68 por núcleos;
 * desconocida 2x). Una resolución manual no pasa por aquí. */
static int pes11_gpu_scale_cap(const char *renderer) {
    if (!renderer || !*renderer) return 2;
    const char *p;
    if ((p = strstr(renderer, "Adreno"))) {
        while (*p && (*p < '0' || *p > '9')) p++;
        const int n = atoi(p);
        if (n <= 0) return 2;
        return n < 610 ? 1 : n < 650 ? 2 : 3;
    }
    if ((p = strstr(renderer, "Mali"))) {
        if (strstr(p, "Mali-T") || strstr(p, "Mali-4")) return 1;
        const char *g = strstr(p, "-G");
        const int gen = g ? atoi(g + 2) : 0;
        const char *mc = strstr(p, "MC");
        const int cores = mc ? atoi(mc + 2) : 0;
        if (gen == 31 || gen == 51 || gen == 52) return 1;
        if (gen == 57) return cores && cores < 4 ? 2 : 3;
        if (gen >= 68) return cores && cores < 4 ? 2 : 3;
        return 2;
    }
    if (strstr(renderer, "Immortalis")) return 3;
    if (strstr(renderer, "PowerVR")) return strstr(renderer, "GE8") ? 1 : 2;
    return 2;
}

static int frame_wide(int full) {
    if (!full || g_w <= 0 || g_h <= 0 || (int64_t)g_w * 272 <= (int64_t)g_h * 480) return 480;
    int w = (int)(((long long)g_w * 272 + g_h) / (2LL * g_h)) * 2;
    if (w > 1024) w = 1024;
    return w < 480 ? 480 : w;
}

static int target_wide(void) { return frame_wide(g_full); }

/* Resolución automática: la del alto de pantalla (hasta 3x), sin superar el coste de píxeles de
 * 480x272 a 3x (1440x816): en un cuadro ancho baja de 3x a 2x en pantallas de 1080 de alto. */
static int auto_scale(int full) {
    int s = g_h / 272;
    if (s > 3) s = 3;
    if (s < 1) s = 1;
    if (full) {
        const int wide = frame_wide(1);
        while (s > 1 && (long long)wide * 272 * s * s > 1440LL * 816) s--;
    }
    if (s > g_gpu_cap) s = g_gpu_cap;
    return s;
}

static void wide_max_job(uint64_t w, uint64_t unused) {
    (void)unused;
    pes11_ge_gl_set_wide_max((int)w);
}

/* Ancho del cuadro si la ventana cambia de tamaño; se aplica en el hilo del GE. */
static void update_wide(void) {
    if (!g_vk) return;
    const int w = target_wide();
    if (w == g_wide) return;
    g_wide = w;
    pes_camera_set_wide(w);
    if (w != g_wide_max) { g_wide_max = w; pes11_ge_post(wide_max_job, (uint64_t)w, 0); }
    pes11_ge_gl_set_wide(w);
}

static void graphics_prefs(int *scale, int *full, int *auto_sel) {
    *full = (int64_t)g_w * 9 > (int64_t)g_h * 16;
    int s = 0, c = -1;
    char path[512];
    snprintf(path, sizeof path, "%s/graficos.txt", g_app->activity->internalDataPath);
    FILE *f = fopen(path, "r");
    if (f) {
        if (fscanf(f, "escala=%d completa=%d", &s, &c) >= 2 && (c == 0 || c == 1)) *full = c;
        fclose(f);
    }
    *auto_sel = !(s >= 1 && s <= 4);
    *scale = *auto_sel ? auto_scale(*full) : s;
}

static int vk_start(void) {
    if (g_vk) return 0;
    pes11_vk_set_window(g_cur);
    int scale, full, auto_sel;
    graphics_prefs(&scale, &full, &auto_sel);
    g_full = full;
    g_scale_auto = auto_sel;
    if (pes11_ge_gl_enable(scale)) { LOG("Vulkan no arrancó"); return -1; }
    g_gpu_cap = pes11_gpu_scale_cap(pes11_ge_gpu_name());
    fprintf(stderr, "gpu: %s -> automatic resolution up to x%d\n",
            pes11_ge_gpu_name()[0] ? pes11_ge_gpu_name() : "?", g_gpu_cap);
    if (g_scale_auto) scale = auto_scale(full);
    pes11_ge_gl_configure(scale, 0, 1);
    g_wide_max = g_wide = target_wide();
    pes11_ge_gl_set_wide_max(g_wide_max);
    pes_camera_set_wide(g_wide);
    pes11_ge_gl_set_wide(g_wide);
    fprintf(stderr, "[graficos] resolución %dx, %s (cuadro %d)\n", scale, full ? "pantalla completa" : "formato original", g_wide);
    LOG("[graficos] resolución %dx, %s (cuadro %d)", scale, full ? "pantalla completa" : "formato original", g_wide);
    g_vk = 1;
    return 0;
}

static uint8_t axis_u8(float v) {
    if (v < -1.0f) v = -1.0f;
    if (v > 1.0f) v = 1.0f;
    const int i = 128 + (int)(v * 128.0f + (v >= 0.0f ? 0.5f : -0.5f));
    return (uint8_t)(i < 0 ? 0 : i > 255 ? 255 : i);
}

static void update_pad(void) {
    const uint8_t lx = atomic_load(&g_nub_id[0]) >= 0 ? axis_u8(atomic_load(&g_nub_x[0])) : g_ax;
    const uint8_t ly = atomic_load(&g_nub_id[0]) >= 0 ? axis_u8(atomic_load(&g_nub_y[0])) : g_ay;
    const uint8_t rx = atomic_load(&g_nub_id[1]) >= 0 ? axis_u8(atomic_load(&g_nub_x[1])) : g_rx;
    const uint8_t ry = atomic_load(&g_nub_id[1]) >= 0 ? axis_u8(atomic_load(&g_nub_y[1])) : g_ry;
    const uint32_t buttons = atomic_load(&g_touch) | atomic_load(&g_keys) | atomic_load(&g_hat);
    uint8_t press[16];
    for (int i = 0; i < 16; i++) press[i] = 255;
    if (g_analog_triggers) {
        if (!(atomic_load(&g_keys) & PAD_L2) && !(atomic_load(&g_touch) & PAD_L2)) {
            const uint32_t p = atomic_load(&g_axis_l2);
            if (p) press[8] = (uint8_t)p;
        }
        if (!(atomic_load(&g_keys) & PAD_R2) && !(atomic_load(&g_touch) & PAD_R2)) {
            const uint32_t p = atomic_load(&g_axis_r2);
            if (p) press[9] = (uint8_t)p;
        }
    }
    psp_ctrl_set_ps2_port(0, buttons, lx, ly, rx, ry, press);
}

/* Se presenta una vez por fotograma entregado por el juego (cambio de framebuffer). */
static uint64_t g_last_present, g_presents, g_present_usec;

static uint64_t host_usec(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static uint64_t clock_ns(clockid_t id) {
    struct timespec t;
    clock_gettime(id, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

/* Escenas de partido/entrenamiento del juego (las mismas que usa camera.c). */
static int in_match(void) {
    const uint32_t sc = psp_read32(0x08B0A9FCu);
    return sc == 9 || sc == 15 || sc == 17;
}

/* ADPF (Android 13+): informar al sistema del trabajo por cuadro contra su objetivo de 60 Hz.
 * Sin esto, Android sube/baja frecuencias según los toques y un partido sin tocar cae de fps.
 * Se busca con dlsym porque la APK es para Android 11+. La espera activa del planificador solo
 * se activa a petición explícita (PES11_SPIN=1): como en PES 6, la automática calentaba el
 * dispositivo (un núcleo a plena frecuencia todo el partido) sin mejorar los fps. */
typedef struct APerformanceHintManager APerformanceHintManager;
typedef struct APerformanceHintSession APerformanceHintSession;
static struct {
    APerformanceHintSession *session;
    int (*report)(APerformanceHintSession *, int64_t);
    int (*target)(APerformanceHintSession *, int64_t);
    int64_t target_ns;
    int tried;
} g_hint;
static _Atomic int32_t g_ge_tid;
static int g_spin;

static void note_ge_tid(void) { atomic_store(&g_ge_tid, (int32_t)syscall(SYS_gettid)); }

static void hint_open(void) {
    g_hint.tried = 1;
    void *lib = dlopen("libandroid.so", RTLD_NOW);
    APerformanceHintManager *(*get)(void) = lib ? (APerformanceHintManager * (*)(void))dlsym(lib, "APerformanceHint_getManager") : NULL;
    APerformanceHintSession *(*create)(APerformanceHintManager *, const int32_t *, size_t, int64_t) =
        lib ? (APerformanceHintSession * (*)(APerformanceHintManager *, const int32_t *, size_t, int64_t))
                  dlsym(lib, "APerformanceHint_createSession") : NULL;
    g_hint.report = lib ? (int (*)(APerformanceHintSession *, int64_t))dlsym(lib, "APerformanceHint_reportActualWorkDuration") : NULL;
    g_hint.target = lib ? (int (*)(APerformanceHintSession *, int64_t))dlsym(lib, "APerformanceHint_updateTargetWorkDuration") : NULL;
    APerformanceHintManager *m = get ? get() : NULL;
    if (!m || !create || !g_hint.report) {
        fprintf(stderr, "[hint] no performance hints on this Android\n");
        return;
    }
    if (pes11_ge_thread_on()) pes11_ge_call(note_ge_tid);
    int32_t tids[2] = { (int32_t)syscall(SYS_gettid), atomic_load(&g_ge_tid) };
    g_hint.target_ns = 1000000000ll / 60;
    g_hint.session = create(m, tids, tids[1] ? 2 : 1, g_hint.target_ns);
    fprintf(stderr, "[hint] performance hint session %s (threads %d %d)\n",
            g_hint.session ? "on" : "refused", tids[0], tids[1]);
}

static void hint_frame(void) {
    static uint64_t seen, at;
    const uint64_t f = psp_display_flips();
    if (f == seen) return;
    seen = f;
    if (!g_hint.tried) hint_open();
    const uint64_t now = clock_ns(CLOCK_MONOTONIC);
    const int64_t want = 1000000000ll / 60;
    int64_t took = at ? (int64_t)(now - at) : 0;
    at = now;
    if (took > 4 * want) took = 0;              /* carga o pausa, no el trabajo de un cuadro */
    static int spin_env = -2;
    if (spin_env == -2) { const char *e = getenv("PES11_SPIN"); spin_env = e && *e ? atoi(e) : -1; }
    const int spin = in_match() && spin_env == 1;
    if (spin != g_spin) {
        g_spin = spin;
        psp_threadman_set_idle_spin(spin);
        fprintf(stderr, "[hint] cores kept busy between frames: %s\n", spin ? "on" : "off");
    }
    if (!g_hint.session || took <= 0) return;
    if (want != g_hint.target_ns && g_hint.target) { g_hint.target(g_hint.session, want); g_hint.target_ns = want; }
    g_hint.report(g_hint.session, took);
}

/* El video lo copia la CPU a la pantalla, sin listas de dibujo: entonces vale la memoria y no lo que
 * la GPU conserve de ese framebuffer. Corre en el hilo del GE, detrás de lo que el juego ya dibujó. */
#define VSHOW_SLOTS 3                              /* copias de vídeo en vuelo (la memoria guest se reescribe) */
static atomic_int g_shows;                        /* imágenes pedidas y sin mostrar */
static atomic_int g_vshow_busy[VSHOW_SLOTS];
static uint32_t g_vshow[VSHOW_SLOTS][480 * 272];
static uint64_t g_movie_lists;                    /* listas GE vistas en la última presentación */
static uint32_t g_vframe[480 * 272];              /* copia del framebuffer de vídeo para el hilo GE */

static void present_pixels(const uint32_t *px) {
    const uint64_t t0 = host_usec();
    pes11_ge_gl_present_pixels(px, g_w, g_h);
    draw_controls();
    pes11_vk_swap();
    g_present_usec += host_usec() - t0;
    g_presents++;
}

static void show(uint32_t fb, uint32_t stride, int format) {
    const uint64_t t0 = host_usec();
    if (!pes11_ge_gl_present(fb, g_w, g_h) && pes11_ge_read_rgba(g_vframe, fb, stride, format) == 0)
        pes11_ge_gl_present_pixels(g_vframe, g_w, g_h);
    draw_controls();
    pes11_vk_swap();
    g_present_usec += host_usec() - t0;
    g_presents++;
}

static void show_job(uint64_t a, uint64_t b) {
    show((uint32_t)a, (uint32_t)(a >> 32), (int)b);
    atomic_fetch_sub(&g_shows, 1);
}

static void show_video_job(uint64_t slot, uint64_t unused) {
    (void)unused;
    present_pixels(g_vshow[slot]);
    atomic_store(&g_vshow_busy[slot], 0);
    atomic_fetch_sub(&g_shows, 1);
}

static void present(void) {
    static uint64_t movie_frames;
    const uint64_t frames = pes11_mpeg_frames(), posted = pes11_ge_lists_posted();
    const uint32_t fb = psp_display_framebuffer(), stride = psp_display_stride();
    const int format = psp_display_format(), video = frames != movie_frames;
    const int movie = video && format == 3 && posted == g_movie_lists;
    movie_frames = frames;
    g_movie_lists = posted;
    g_last_present = host_usec();
    if (atomic_load(&g_shows) >= 2) return;              /* la GPU va dos imágenes atrás: no bloquear al guest */
    if (movie) {
        const uint8_t *mem = stride ? psp_mem_ptr(fb, stride * 272u * 4u) : NULL;
        int slot = -1;
        for (int i = 0; mem && i < VSHOW_SLOTS; i++)
            if (!atomic_exchange(&g_vshow_busy[i], 1)) { slot = i; break; }
        if (slot < 0) return;
        for (int y = 0; y < 272; y++) memcpy(g_vshow[slot] + y * 480, mem + (size_t)y * stride * 4, 480 * 4);
        atomic_fetch_add(&g_shows, 1);
        pes11_ge_post(show_video_job, (uint64_t)slot, 0);
        return;
    }
    atomic_fetch_add(&g_shows, 1);
    pes11_ge_post(show_job, (uint64_t)fb | (uint64_t)stride << 32, (uint64_t)format);
}

static void frame_pacing_reset(void);

static void wait_window(void) {
    int waited = 0;
    pthread_mutex_lock(&g_lock);
    apply_window();
    while (!g_cur) {                                  /* en segundo plano: pausa */
        waited = 1;
        pthread_cond_wait(&g_cond, &g_lock);
        apply_window();
    }
    g_w = ANativeWindow_getWidth(g_cur);
    g_h = ANativeWindow_getHeight(g_cur);
    pthread_mutex_unlock(&g_lock);
    if (waited) { frame_pacing_reset(); fflush(stderr); }
}

/* ---- salida de sonido (AAudio), como en la base upstream ------------------ */

static AAudioStream *g_audio;
static atomic_int g_audio_lost;          /* Android cerró la salida (auriculares): abrir otra */

/* "Ajustes del juego": volumen general (0..100) y salida mono, sobre la mezcla final. */
static atomic_int g_volume = 100, g_mono;

static void apply_sound(int16_t *pcm, int32_t frames) {
    const int volume = atomic_load(&g_volume), mono = atomic_load(&g_mono);
    for (int32_t i = 0; i < frames; i++) {
        int l = pcm[2 * i], r = pcm[2 * i + 1];
        if (mono) l = r = (l + r) / 2;
        pcm[2 * i] = (int16_t)(l * volume / 100);
        pcm[2 * i + 1] = (int16_t)(r * volume / 100);
    }
}

static aaudio_data_callback_result_t on_audio(AAudioStream *s, void *user, void *data, int32_t frames) {
    (void)s; (void)user;
    pes11_audio_pull((int16_t *)data, frames);
    static int peak, count;                  /* cada 5 s, el pico: dice si sale sonido */
    const int16_t *pcm = data;
    for (int i = 0; i < frames * 2; i++) { const int v = pcm[i] < 0 ? -pcm[i] : pcm[i]; if (v > peak) peak = v; }
    if ((count += frames) >= 44100 * 5) { LOG("[audio] pico %d de 32767", peak); peak = count = 0; }
    apply_sound(data, frames);                       /* después: el pico es el del juego */
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static void on_audio_error(AAudioStream *s, void *user, aaudio_result_t error) {
    (void)s; (void)user;
    LOG("[audio] salida perdida: %s", AAudio_convertResultToText(error));
    atomic_store(&g_audio_lost, 1);      /* no se puede cerrar desde aquí: lo hace audio_watch */
}

static void audio_start(void) {
    AAudioStreamBuilder *b = NULL;
    atomic_store(&g_audio_lost, 0);
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) { atomic_store(&g_audio_lost, 1); return; }
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setSampleRate(b, 44100);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setDataCallback(b, on_audio, NULL);
    AAudioStreamBuilder_setErrorCallback(b, on_audio_error, NULL);
    /* Ruta mmap de AAudio (API 28+, como PPSSPP): mismo búfer con menos latencia; se busca con
     * dlsym para no exigirla en Android 11 y se apaga con PES11_AUDIO_MMAP=0. */
    {
        int (*set_mmap)(AAudioStreamBuilder *, int32_t) =
            (int (*)(AAudioStreamBuilder *, int32_t))dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setMMapPolicy");
        const char *mm = getenv("PES11_AUDIO_MMAP");
        if (set_mmap && !(mm && *mm == '0')) {
            if (set_mmap(b, 1) == AAUDIO_OK) LOG("[audio] AAudio mmap: auto");
        }
    }
    AAudioStream *stream = NULL;
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &stream);
    AAudioStreamBuilder_delete(b);
    if (r == AAUDIO_OK) {
        /* Las ráfagas en cola protegen la callback del dispositivo de un cuadro lento (la cola del
         * juego es la de audio.c); 2 por defecto y PES11_AUDIO_BURSTS=N las ajusta (2/4/8). */
        const int32_t burst = AAudioStream_getFramesPerBurst(stream);
        const int32_t cap = AAudioStream_getBufferCapacityInFrames(stream);
        int mult = 2;
        const char *bs = getenv("PES11_AUDIO_BURSTS");
        if (bs && *bs && atoi(bs) > 0) mult = atoi(bs);
        if (burst > 0) {
            int32_t want = burst * mult;
            if (cap > 0 && want > cap) want = cap;
            AAudioStream_setBufferSizeInFrames(stream, want);
        }
        const int32_t bufsz = AAudioStream_getBufferSizeInFrames(stream);
        pes11_audio_flush();
        r = AAudioStream_requestStart(stream);
        if (r == AAUDIO_OK) {
            g_audio = stream;
            pes11_audio_set_sink(1);
            LOG("[audio] salida abierta: %d Hz, ráfaga %d, búfer %d (%.0f ms), capacidad %d, xruns %d",
                AAudioStream_getSampleRate(stream), burst, bufsz, (double)bufsz * 1000.0 / 44100.0,
                cap, AAudioStream_getXRunCount(stream));
            return;
        }
        AAudioStream_close(stream);
    }
    LOG("[audio] no se pudo abrir la salida: %s", AAudio_convertResultToText(r));
    atomic_store(&g_audio_lost, 1);
}

static void audio_stop(void) {
    pes11_audio_set_sink(0);
    if (g_audio) { AAudioStream_requestStop(g_audio); AAudioStream_close(g_audio); g_audio = NULL; }
}

/* Abre la salida al arrancar y la reabre si se perdió (como mucho una vez por segundo). */
static void audio_watch(void) {
    static uint64_t last;
    static AAudioStream *watched;
    static int32_t xruns_last = -1;
    static uint64_t xruns_at;
    const uint64_t now = host_usec();
    if (g_audio && !atomic_load(&g_audio_lost)) {
        if (g_audio != watched) {
            watched = g_audio;
            xruns_last = AAudioStream_getXRunCount(g_audio);
            xruns_at = now;
        } else if (now - xruns_at >= 1000000u) {
            xruns_at = now;
            const int32_t x = AAudioStream_getXRunCount(g_audio);
            if (xruns_last >= 0 && x > xruns_last)
                fprintf(stderr, "[audio] xruns +%d (total %d)\n", (int)(x - xruns_last), (int)x);
            xruns_last = x;
        }
        return;
    }
    watched = NULL;
    xruns_last = -1;
    if (last && now - last < 1000000u) return;
    last = now;
    audio_stop();
    audio_start();
}

static atomic_int g_want_report;
static atomic_int g_game_cpu = -1;        /* último núcleo en el que corrió el hilo del juego */
static clockid_t g_game_clock;
static int g_have_game_clock;

/* Diagnóstico de cadencia: PES6 mide aquí el peor cuadro y los tirones >50 ms, y el watchdog de 5 s
 * dice cuánto costaron las texturas/pipelines y el anillo de vértices. Un tirón se registra con las
 * fases del cuadro y un límite de 12 líneas por ventana para no realimentar con el log. */
static int g_worst_ms, g_hitches, g_slow_ms = 40;
static int g_have_flip;
static uint64_t g_last_flip_ns, g_prev_game_ns, g_prev_ge_cpu, g_prev_ge_wait;
static uint64_t g_prev_vk_wait[8];
static unsigned g_slow_shown, g_slow_dropped;
static uint64_t g_pace_win_ns, g_pace_flips0, g_pace_ge_cpu0, g_pace_ge_wait0, g_pace_load0[4];
static unsigned g_pace_wrap0, g_pace_grow0, g_pace_cuts0;

static double rss_mb(void) {
    FILE *f = fopen("/proc/self/statm", "r");
    unsigned long size = 0, resident = 0;
    if (!f) return 0.0;
    const int n = fscanf(f, "%lu %lu", &size, &resident);
    fclose(f);
    (void)size;
    return n == 2 ? (double)resident * 4096.0 / (1024.0 * 1024.0) : 0.0;
}

static void frame_pacing_reset(void) {
    g_have_flip = 0;
    g_pace_win_ns = 0;
    g_last_flip_ns = 0;
    g_worst_ms = g_hitches = 0;
    g_slow_shown = g_slow_dropped = 0;
}

static void scene_audio_watch(void) {
    static uint32_t last_sc = 0xFFFFFFFFu;
    static int last_match;
    const uint32_t sc = psp_read32(0x08B0A9FCu);
    if (sc == last_sc) return;
    last_sc = sc;
    const int m = sc == 9 || sc == 15 || sc == 17;
    if (m && !last_match) pes11_audio_boost(5);
    last_match = m;
}

static void frame_pacing(void) {
    static int slow_env = -1;
    if (slow_env < 0) {
        const char *v = getenv("PES11_SLOW_MS");
        g_slow_ms = v && *v ? atoi(v) : 40;
        slow_env = 0;
    }
    const uint64_t now = clock_ns(CLOCK_MONOTONIC);
    struct timespec gc = { 0, 0 };
    uint64_t game_ns = 0;
    if (g_have_game_clock && clock_gettime(g_game_clock, &gc) == 0)
        game_ns = (uint64_t)gc.tv_sec * 1000000000ull + (uint64_t)gc.tv_nsec;
    uint64_t ge_cpu = 0, ge_wait = 0;
    pes11_ge_thread_stats(&ge_cpu, &ge_wait);
    uint64_t vkw[8] = { 0 };
#ifdef PES11_USE_VK
    pes11_vk_wait_stats(vkw);
#endif
    if (g_have_flip) {
        const uint64_t wall = now - g_last_flip_ns;
        const int ms = (int)(wall / 1000000ull);
        if (ms > g_worst_ms) g_worst_ms = ms;
        if (ms > 50) g_hitches++;
        if (ms >= g_slow_ms) {
            pes11_audio_boost(ms > 50 ? 3 : 2);
            if (g_slow_shown < 12) {
                g_slow_shown++;
                fprintf(stderr, "[slow] %.1f ms: juego %.1f, espera GE %.1f, GE %.1f (escena %u); "
                        "vk flush %.1f pic %.1f fence %.1f acq %.1f pres %.1f submit %.1f\n",
                        (double)wall / 1e6,
                        (double)(game_ns - g_prev_game_ns) / 1e6,
                        (double)(ge_wait - g_prev_ge_wait) / 1e6,
                        (double)(ge_cpu - g_prev_ge_cpu) / 1e6,
                        psp_read32(0x08B0A9FCu),
                        (double)(vkw[6] - g_prev_vk_wait[6]) / 1e6,
                        (double)(vkw[7] - g_prev_vk_wait[7]) / 1e6,
                        (double)(vkw[0] - g_prev_vk_wait[0]) / 1e6,
                        (double)(vkw[3] - g_prev_vk_wait[3]) / 1e6,
                        (double)(vkw[4] - g_prev_vk_wait[4]) / 1e6,
                        (double)(vkw[5] - g_prev_vk_wait[5]) / 1e6);
            } else g_slow_dropped++;
        }
    }
    g_last_flip_ns = now; g_prev_game_ns = game_ns; g_prev_ge_cpu = ge_cpu; g_prev_ge_wait = ge_wait;
    memcpy(g_prev_vk_wait, vkw, sizeof vkw);
    g_have_flip = 1;
    if (!g_pace_win_ns) {
        g_pace_win_ns = now;
        g_pace_flips0 = psp_display_flips();
        g_pace_ge_cpu0 = ge_cpu; g_pace_ge_wait0 = ge_wait;
        g_pace_cuts0 = pes11_audio_underruns();
#ifdef PES11_USE_VK
        pes11_vk_vb_stats(&g_pace_wrap0, &g_pace_grow0);
        pes11_vk_load_stats(g_pace_load0);
#endif
        return;
    }
    if (now - g_pace_win_ns < 5000000000ull) return;
    const double dt = (double)(now - g_pace_win_ns) / 1e9;
    const uint64_t flips = psp_display_flips();
    unsigned wrap = 0, grow = 0;
    uint64_t load[4] = { 0, 0, 0, 0 };
#ifdef PES11_USE_VK
    pes11_vk_vb_stats(&wrap, &grow);
    pes11_vk_load_stats(load);
#endif
    const unsigned cuts = pes11_audio_underruns();
    fprintf(stderr, "[fps] %.1f (escena %u) peor %d ms, %d >50 ms; GE %.0f%%, espera GE %.1f ms/cuadro; rss %.0f MB\n",
            (double)(flips - g_pace_flips0) / dt, psp_read32(0x08B0A9FCu), g_worst_ms, g_hitches,
            (double)(ge_cpu - g_pace_ge_cpu0) / (dt * 1e7),
            flips != g_pace_flips0 ? (double)(ge_wait - g_pace_ge_wait0) / 1e6 / (double)(flips - g_pace_flips0) : 0.0,
            rss_mb());
    if (load[0] != g_pace_load0[0] || load[2] != g_pace_load0[2]) {
        fprintf(stderr, "[load] %llu texturas %.0f ms, %llu pipelines %.0f ms\n",
                (unsigned long long)(load[0] - g_pace_load0[0]), (double)(load[1] - g_pace_load0[1]) / 1000.0,
                (unsigned long long)(load[2] - g_pace_load0[2]), (double)(load[3] - g_pace_load0[3]) / 1000.0);
        memcpy(g_pace_load0, load, sizeof g_pace_load0);
    }
    if (wrap != g_pace_wrap0 || grow != g_pace_grow0) {
        fprintf(stderr, "[vb] anillo de vértices: %u vueltas, %u crecimientos\n", wrap - g_pace_wrap0, grow - g_pace_grow0);
        g_pace_wrap0 = wrap; g_pace_grow0 = grow;
    }
    if (cuts != g_pace_cuts0) {
        fprintf(stderr, "[audio] cortes: %u en 5 s, %u en total\n", cuts - g_pace_cuts0, cuts);
        g_pace_cuts0 = cuts;
    }
    if (g_slow_dropped) {
        fprintf(stderr, "[slow] %u más omitidos\n", g_slow_dropped);
        g_slow_dropped = 0;
    }
    g_worst_ms = g_hitches = 0;
    g_slow_shown = 0;
    g_pace_win_ns = now;
    g_pace_flips0 = flips;
    g_pace_ge_cpu0 = ge_cpu; g_pace_ge_wait0 = ge_wait;
}

/* PES11_VFPU_LOG=1: cada 60 cuadros, cuántas operaciones VFPU de cada tipo ejecuta el juego; es
 * la medida para decidir la siguiente reescritura (NEON/copias) sin adivinar. */
static void vfpu_log(void) {
    static int on = -1;
    static uint64_t last[PSP_VFPU_OP_KINDS], last_f;
    if (on < 0) on = getenv("PES11_VFPU_LOG") != NULL;
    if (!on) return;
    const uint64_t f = psp_display_flips();
    uint64_t now[PSP_VFPU_OP_KINDS];
    psp_vfpu_op_counts(now);
    if (f - last_f >= 60) {
        static const char *const N[] = { "add", "sub", "mul", "dot", "scl", "vtfm", "vhtfm", "mmul",
                                         "mscl", "v4", "lv.q", "sv.q" };
        uint64_t total = 0;
        for (int i = 0; i < PSP_VFPU_OP_KINDS; i++) total += now[i] - last[i];
        const uint64_t per = f - last_f ? f - last_f : 1;
        fprintf(stderr, "[vfpu] %llu ops/frame:", (unsigned long long)(total / per));
        for (int i = 0; i < PSP_VFPU_OP_KINDS; i++)
            if (now[i] != last[i])
                fprintf(stderr, " %s %llu", N[i], (unsigned long long)((now[i] - last[i]) / per));
        fputc('\n', stderr);
        memcpy(last, now, sizeof last);
        last_f = f;
    }
}

/* Núcleo actual del hilo (syscall getcpu; bionic no declara sched_getcpu sin _GNU_SOURCE). */
static int current_cpu(void) {
    unsigned cpu = 0;
    return syscall(SYS_getcpu, &cpu, NULL, NULL) == 0 ? (int)cpu : -1;
}

static void on_flip(void) {
    atomic_store(&g_game_cpu, current_cpu());
    scene_audio_watch();
    frame_pacing();
    vfpu_log();
    {
        static int hint = -1;
        if (hint < 0) { const char *h = getenv("PES11_HINT"); hint = !(h && *h == '0'); }
        if (hint) hint_frame();
    }
    pes11_ge_pump();
    audio_watch();
    wait_window();
    update_wide();
    if (atomic_exchange(&g_want_report, 0)) pes11_ge_report(stderr);
    present();
}

/* Sin fotogramas nuevos (pantalla fija) solo se refresca cada 0,1 s: presentar en cada espera de
 * vblank, con varios hilos esperando, deja al juego sin tiempo en una GPU lenta. */
static void on_vblank(void) {
    atomic_store(&g_game_cpu, current_cpu());
    pes11_ge_pump();
    audio_watch();
    wait_window();
    update_wide();
    if (host_usec() - g_last_present >= 100000) present();
    static uint64_t last_flush;
    const uint64_t now = host_usec();
    if (now - last_flush >= 5000000u) { fflush(stderr); last_flush = now; }   /* una escritura cada 5 s */
}

/* ---- menú de partidas (savemenu.c, tomado de la base upstream) ------------ */

#define UI_W (UI_CELL_COLS * UI_CELL_W)
static ov_vert g_ui[6 * 1200];
static int g_nui;

static void ui_quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1,
                    float r, float g, float b, float shape, float a) {
    static const float X[6] = { 0, 1, 0, 1, 1, 0 }, Y[6] = { 0, 0, 1, 0, 1, 1 };
    if (g_nui + 6 > (int)(sizeof g_ui / sizeof g_ui[0])) return;
    for (int k = 0; k < 6; k++)
        g_ui[g_nui++] = (ov_vert){ x + X[k] * w, y + Y[k] * h, X[k] ? u1 : u0, Y[k] ? v1 : v0,
                                   r, g, b, shape, 0, a };
}

static void ui_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    ui_quad(x, y, w, h, 0, 0, 0, 0, r, g, b, 17, a);      /* 17: rectángulo liso (ov.frag) */
}

static void ui_cell(int cell, float x, float y, float w, float h, float k, float r, float g, float b, float a) {
    const float u0 = (float)(cell % UI_CELL_COLS * UI_CELL_W) / UI_W;
    const float v0 = (float)(cell / UI_CELL_COLS * UI_CELL_H) / UI_ATLAS_H;
    ui_quad(x, y, w * k, h * k, u0, v0, u0 + w / UI_W, v0 + h / UI_ATLAS_H, r, g, b, 13, a);   /* 13: letra */
}

/* Texto con `cap` píxeles de alto de mayúscula desde (x, y); los códigos 1..8 son botones. */
static float ui_text(float x, float y, float cap, const char *s, float r, float g, float b, float a) {
    const float k = cap / UI_FONT_CAP;
    float pen = x;
    while (*s) {
        const unsigned cp = ui_next(&s);
        if (cp >= 1 && cp <= 8) {
            const float ik = 1.6f * cap / (2.2f * UI_ICON_R);
            const float cx = pen + 0.5f * UI_ICON_ADV * cap, cy = y + 0.5f * cap;
            for (int l = 0; l < 3; l++)
                ui_cell(UI_GLYPH_COUNT + ui_icon_cell((int)cp, l), cx - 0.5f * UI_CELL_W * ik,
                        cy - 0.5f * UI_CELL_H * ik, UI_CELL_W, UI_CELL_H, ik,
                        l == 1 ? 0.941f : 0.0f, l == 1 ? 0.843f : 0.0f, l == 1 ? 0.196f : 0.0f, a);
            pen += UI_ICON_ADV * cap;
            continue;
        }
        const int i = ui_index(cp);
        const ui_glyph *q = &UI_GLYPHS[i];
        if (q->w) ui_cell(i, pen + (float)q->ox * k, y + cap + (float)q->oy * k, q->w, q->h, k, r, g, b, a);
        pen += q->adv * k;
    }
    return pen - x;
}

static void ui_font(void) {
    static int done;
    if (done) return;
    unsigned char *a = calloc(UI_W, UI_ATLAS_H);
    if (!a) return;
    ui_atlas(a, UI_W);
    pes11_vk_overlay_font(a, UI_W, UI_ATLAS_H);
    free(a);
    done = 1;
}

static void draw_controls(void) {
    if (atomic_load(&g_hide)) return;
    const float k = (float)g_h / 272.0f;
    ui_font();
    g_nui = 0;
    for (int i = 0; i < NBTN; i++) {
        const float x = BTN[i].x, y = BTN[i].y, hw = BTN[i].hw, hh = BTN[i].hh;
        const int pressed = (atomic_load(&g_touch) & BTN[i].bit) != 0;
        const float cx = x < 0 ? (float)g_w + x * k : x * k, cy = y * k;
        const float px = hw * k * 1.08f, py = hh * k * 1.08f, u = 1.08f * hw / hh, v = 1.08f;
        ui_quad(cx - px, cy - py, 2 * px, 2 * py, -u, -v, u, v, 0.886f, 0.898f, 0.922f,
                (float)BTN[i].shape, BTN[i].prm);
        for (int j = g_nui - 6; j < g_nui; j++) g_ui[j].pressed = pressed ? 1.0f : 0.0f;
    }
    for (int n = 0; n < NNUB; n++) {              /* 27: base del stick; 28: su mando */
        const int held = atomic_load(&g_nub_id[n]) >= 0;
        const float cx0 = NUB[n].x < 0 ? (float)g_w + NUB[n].x * k : NUB[n].x * k;
        const float cy0 = NUB[n].y * k;
        const float move = NUB[n].r - NUB[n].knob;
        const float kx = cx0 + (held ? atomic_load(&g_nub_x[n]) * move * k : 0.0f);
        const float ky = cy0 + (held ? atomic_load(&g_nub_y[n]) * move * k : 0.0f);
        const float rad[2] = { NUB[n].r, NUB[n].knob };
        const float cxs[2] = { cx0, kx }, cys[2] = { cy0, ky };
        for (int q = 0; q < 2; q++) {
            const float px = rad[q] * k * 1.08f, v = 1.08f;
            ui_quad(cxs[q] - px, cys[q] - px, 2 * px, 2 * px, -v, -v, v, v,
                    0.886f, 0.898f, 0.922f, q == 0 ? 27.0f : 28.0f, 1.0f);
            for (int j = g_nui - 6; j < g_nui; j++) g_ui[j].pressed = held ? 1.0f : 0.0f;
        }
    }
    for (int i = 0; i < NBTN; i++) {
        if (!BTN[i].label) continue;
        const char *s = BTN[i].label;
        const float cap = (BTN[i].hh >= 8 ? 10.0f : 6.0f) * k;
        const float cx = BTN[i].x < 0 ? (float)g_w + BTN[i].x * k : BTN[i].x * k;
        const float cy = BTN[i].y * k;
        ui_text(cx - 0.5f * ui_width(s, cap), cy - 0.5f * cap, cap, s, 0.886f, 0.898f, 0.922f, 1.0f);
    }
    pes11_vk_overlay(g_ui, g_nui, g_w, g_h);
}

/* Dedo sobre un stick: su posición respecto al centro, recortada al círculo. */
static void nub_move(int n, float x, float y, float k) {
    const float cx = NUB[n].x < 0 ? (float)g_w + NUB[n].x * k : NUB[n].x * k;
    const float cy = NUB[n].y * k;
    float dx = (x - cx) / (NUB[n].r * k), dy = (y - cy) / (NUB[n].r * k);
    const float l = sqrtf(dx * dx + dy * dy);
    if (l > 1.0f) { dx /= l; dy /= l; }
    atomic_store(&g_nub_x[n], dx);
    atomic_store(&g_nub_y[n], dy);
}

static uint32_t buttons_now(void) {
    return psp_buttons_from_pad(atomic_load(&g_touch) | atomic_load(&g_keys) | atomic_load(&g_hat));
}

static const uint32_t *g_menu_base;
static void menu_show(void) {
    pes11_ge_gl_present_pixels(g_menu_base, g_w, g_h);
    pes11_vk_overlay(g_ui, g_nui, g_w, g_h);
    pes11_vk_swap();
}

/* El juego pide una lista de partidas: queda detenido aquí, con su última imagen detrás, hasta que el
 * jugador carga, guarda, borra o vuelve. */
static int save_menu_run(int kind, const char *prefix, const char *file, const char (*names)[21], int n,
                         char pick[21]) {
    static pes11_savemenu m;
    static uint32_t base[480 * 272];
    wait_window();
    ui_font();
    if (pes11_ge_read_rgba(base, psp_display_framebuffer(), psp_display_stride(), psp_display_format()))
        memset(base, 0, sizeof base);
    pes11_savemenu_open(&m, kind, prefix, file, names, n);
    psp_threadman_set_realtime(0);                /* el tiempo del juego no corre en el menú */
    uint32_t was = buttons_now();                 /* lo ya pulsado no cuenta */
    atomic_store(&g_tap, 0);
    atomic_store(&g_back, 0);
    int state = SM_OPEN;
    fprintf(stderr, "[partidas] menú abierto (tipo %d, %d filas)\n", kind, m.rows);
    while (state == SM_OPEN) {
        wait_window();
        const uint32_t now = buttons_now() | (atomic_exchange(&g_back, 0) ? PSP_CIRCLE : 0);
        const uint32_t pressed = now & ~was;
        was = now;
        if (pressed) state = pes11_savemenu_input(&m, pressed);
        if (atomic_exchange(&g_tap, 0) && state == SM_OPEN)
            state = pes11_savemenu_tap(&m, g_tap_x, g_tap_y, g_w, g_h);
        const ml_dev_ui ui = { ui_rect, ui_text, ui_width, g_w, g_h };
        g_nui = 0;
        pes11_savemenu_draw(&m, &ui);
        g_menu_base = base;
        pes11_ge_call(menu_show);
        usleep(16000);
    }
    while (buttons_now()) usleep(16000);          /* los botones que cerraron el menú no llegan al juego */
    psp_threadman_set_realtime(1);
    fprintf(stderr, "[partidas] menú cerrado (%d, \"%s\")\n", state, m.chosen);
    if (state == SM_CHOSEN) {
        snprintf(pick, 21, "%s", m.chosen);
        return PSP_SAVEDATA_PICKED;
    }
    if (kind == SM_DELETE && m.deleted) return PSP_SAVEDATA_DONE;
    return kind == SM_LOAD && !m.rows ? PSP_SAVEDATA_EMPTY : PSP_SAVEDATA_CANCELLED;
}

/* ---- teclado (osk.c) ------------------------------------------------------ */

static void JNICALL osk_done(JNIEnv *env, jclass cls, jboolean ok, jstring text) {
    (void)cls;
    uint16_t buf[128];
    int len = 0;
    if (text) {
        len = (int)(*env)->GetStringLength(env, text);
        if (len > 128) len = 128;
        (*env)->GetStringRegion(env, text, 0, len, (jchar *)buf);
    }
    fprintf(stderr, "[teclado] respuesta: %d, %d caracteres\n", ok == JNI_TRUE, len);
    pes11_osk_answer(ok == JNI_TRUE, buf, len);
}

/* UTF-8 (BMP) a cadena de Java. */
static jstring jstr(JNIEnv *env, const char *s) {
    jchar w[512];
    int n = 0;
    while (*s && n < 512) w[n++] = (jchar)ui_next(&s);
    return (*env)->NewString(env, w, n);
}

static void osk_dialog(const char *title, const char *initial, int max_chars) {
    JNIEnv *env;
    JavaVM *vm = g_app->activity->vm;
    jobject activity = g_app->activity->clazz;
    if ((*vm)->AttachCurrentThread(vm, &env, NULL)) { pes11_osk_answer(0, NULL, 0); return; }
    static jclass cls;
    if (!cls) {
        jclass act = (*env)->GetObjectClass(env, activity);
        jobject loader = (*env)->CallObjectMethod(env, activity,
            (*env)->GetMethodID(env, act, "getClassLoader", "()Ljava/lang/ClassLoader;"));
        jclass lc = (*env)->FindClass(env, "java/lang/ClassLoader");
        jclass c = (jclass)(*env)->CallObjectMethod(env, loader,
            (*env)->GetMethodID(env, lc, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;"),
            (*env)->NewStringUTF(env, "com.yotakon.pes2011recomp.TextPrompt"));
        static const JNINativeMethod done = { "done", "(ZLjava/lang/String;)V", (void *)osk_done };
        if (!c || (*env)->ExceptionCheck(env) || (*env)->RegisterNatives(env, c, &done, 1) != 0) {
            (*env)->ExceptionDescribe(env);
            (*env)->ExceptionClear(env);
            fprintf(stderr, "[osk] no está TextPrompt en el APK\n");
            pes11_osk_answer(0, NULL, 0);
            return;
        }
        cls = (*env)->NewGlobalRef(env, c);
    }
    (*env)->CallStaticVoidMethod(env, cls,
        (*env)->GetStaticMethodID(env, cls, "show", "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;I)V"),
        activity, jstr(env, title), jstr(env, initial), max_chars);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
        pes11_osk_answer(0, NULL, 0);
    }
}

/* El juego llama a osk_show desde la pila propia de uno de sus hilos (threadman.c) y ART solo admite
 * JNI desde la pila del hilo real: llamarlo desde allí cierra la app. Como en el port de PES 2011, el
 * diálogo lo abre un hilo aparte. */
static pthread_mutex_t g_osk_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_osk_cv = PTHREAD_COND_INITIALIZER;
static char g_osk_title[400], g_osk_initial[400];
static int g_osk_max, g_osk_req;

static void *osk_thread(void *unused) {
    (void)unused;
    for (;;) {
        char title[400], initial[400];
        pthread_mutex_lock(&g_osk_mu);
        while (!g_osk_req) pthread_cond_wait(&g_osk_cv, &g_osk_mu);
        g_osk_req = 0;
        memcpy(title, g_osk_title, sizeof title);
        memcpy(initial, g_osk_initial, sizeof initial);
        const int max = g_osk_max;
        pthread_mutex_unlock(&g_osk_mu);
        osk_dialog(title, initial, max);
    }
    return NULL;
}

static void osk_show(const char *title, const char *initial, int max_chars) {
    pthread_mutex_lock(&g_osk_mu);
    snprintf(g_osk_title, sizeof g_osk_title, "%s", title);
    snprintf(g_osk_initial, sizeof g_osk_initial, "%s", initial);
    g_osk_max = max_chars;
    g_osk_req = 1;
    pthread_cond_signal(&g_osk_cv);
    pthread_mutex_unlock(&g_osk_mu);
}

/* Prueba del CI (archivo probar_menus): abre el menú de partidas y el teclado al arrancar. */
static void menu_test(void) {
    static const char names[1][21] = { "PRUEBA" };
    char pick[21] = "";
    mkdir(ROOT "/SAVEDATA", 0775);
    mkdir(ROOT "/SAVEDATA/TESTPRUEBA", 0775);
    FILE *f = fopen(ROOT "/SAVEDATA/TESTPRUEBA/DATA.BIN", "wb");
    if (f) { fputc(0, f); fclose(f); }
    save_menu_run(SM_LOAD, ROOT "/SAVEDATA/TEST", "DATA.BIN", names, 1, pick);
    osk_show("Nombre del archivo", "PES2011", 16);
    sleep(20);
}

/* Diagnóstico: cada 15 s anota en log.txt en qué está el juego (lectura sin bloqueo, solo informativa). */
static void *watchdog(void *arg) {
    (void)arg;
    for (;;) {
        sleep(15);
        fprintf(stderr, "\n[estado] vblanks=%llu flips=%llu io_bytes=%llu fb=0x%08X\n",
                (unsigned long long)psp_display_vblanks(), (unsigned long long)psp_display_flips(),
                (unsigned long long)psp_io_bytes_read(), psp_display_framebuffer());
        static uint64_t flips0, presents0, usec0;
        const uint64_t flips = psp_display_flips(), n = g_presents - presents0;
        static uint64_t game0, ge0, wait0;
        struct timespec gc = { 0, 0 };
        uint64_t ge_ns = 0, wait_ns = 0;
        if (g_have_game_clock) clock_gettime(g_game_clock, &gc);
        const uint64_t game_ns = (uint64_t)gc.tv_sec * 1000000000u + (uint64_t)gc.tv_nsec;
        pes11_ge_thread_stats(&ge_ns, &wait_ns);
        const double per = flips > flips0 ? (double)(flips - flips0) * 1e6 : 1e6;
        fprintf(stderr, "[cpu] por fotograma: juego %.1f ms, GE %.1f ms (%s), espera al GE %.1f ms, juego en cpu %d\n",
                (double)(game_ns - game0) / per, (double)(ge_ns - ge0) / per,
                pes11_ge_thread_on() ? "en su hilo" : "en el del juego", (double)(wait_ns - wait0) / per,
                atomic_load(&g_game_cpu));
        game0 = game_ns; ge0 = ge_ns; wait0 = wait_ns;
        fprintf(stderr, "[rendimiento] %.1f fps del juego, %.1f imágenes/s, %.1f ms por imagen\n",
                (double)(flips - flips0) / 15.0, (double)n / 15.0, n ? (double)(g_present_usec - usec0) / 1000.0 / (double)n : 0.0);
        flips0 = flips; presents0 = g_presents; usec0 = g_present_usec;
        static unsigned cuts0;                    /* canal de sonido que se quedó sin datos */
        const unsigned cuts = pes11_audio_underruns();
        fprintf(stderr, "[audio] cortes: %u en 15 s, %u en total\n", cuts - cuts0, cuts);
        cuts0 = cuts;
        psp_threadman_dump(stderr);
        psp_hle_dump_recent(stderr);
        atomic_store(&g_want_report, 1);      /* el informe del GE lo pide el hilo del juego */
        pes11_mpeg_report(stderr);
    }
    return NULL;
}

/* Fija el hilo actual (y los que cree después, como el del GE) a los núcleos grandes del SoC,
 * según cpu_capacity (o la frecuencia máxima si no existe). Sin ellos, no toca nada. */
static int read_sys_int(const char *path) {
    char b[32];
    const int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    const ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return -1;
    b[n] = 0;
    return atoi(b);
}

static void pin_big_cores(void) {
    int cap[24], ncpu = 0, maxc = 0;
    for (int c = 0; c < 24; c++) {
        char p[96];
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpu_capacity", c);
        int v = read_sys_int(p);
        if (v <= 0) {
            snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
            v = read_sys_int(p);
        }
        cap[c] = v > 0 ? v : 0;
        if (cap[c] > 0) { ncpu = c + 1; if (cap[c] > maxc) maxc = cap[c]; }
    }
    if (ncpu < 2 || maxc <= 0) return;
    unsigned long mask[2] = { 0, 0 };               /* hasta 128 núcleos */
    int nbig = 0;
    char list[64] = "", *q = list;
    for (int c = 0; c < ncpu && c < 128; c++) {
        if (cap[c] * 4 >= maxc * 3) {                /* dentro del 75 % del núcleo más rápido */
            mask[c / 64] |= 1UL << (c % 64);
            q += snprintf(q, sizeof list - (size_t)(q - list), "%s%d", nbig ? "," : "", c);
            nbig++;
        }
    }
    if (nbig == 0 || nbig == ncpu) return;
    if (syscall(SYS_sched_setaffinity, 0, sizeof mask, mask) == 0)
        fprintf(stderr, "[cpu] hilos del juego y del GE en los %d núcleos grandes (%s) de %d\n", nbig, list, ncpu);
    else
        fprintf(stderr, "[cpu] no se pudo fijar la afinidad a %s (errno %d)\n", list, errno);
}

static void *game_thread(void *arg) {
    struct android_app *app = arg;
    pin_big_cores();
    static unsigned char elf[4u << 20];
    FILE *f = fopen(ELF, "rb");
    const size_t n = f ? fread(elf, 1, sizeof elf, f) : 0;
    if (f) fclose(f);
    if (pes2011_boot(elf, n, ROOT)) {
        LOG("no se pudo cargar el EBOOT");
        ANativeActivity_finish(app->activity);
        return NULL;
    }
    pes11_mode60_enable();
    pes11_highlod_enable();
    pes11_ps2pad_enable();
    pthread_mutex_lock(&g_lock);
    apply_window();
    const int bad = !g_cur || vk_start();
    pthread_mutex_unlock(&g_lock);
    if (bad) { ANativeActivity_finish(app->activity); return NULL; }
    /* El GE (listas, vértices, texturas y Vulkan) siempre en su propio hilo. */
    if (pes11_ge_thread_start(note_ge_tid) != 0) LOG("sin hilo del GE: sigue en el del juego");
    g_have_game_clock = !pthread_getcpuclockid(pthread_self(), &g_game_clock);
    psp_display_on_vblank = on_vblank;
    psp_display_on_flip = on_flip;
    psp_threadman_set_realtime(1);
    { pthread_t osk; pthread_create(&osk, NULL, osk_thread, NULL); }
    psp_savedata_chooser = save_menu_run;
    pes11_osk_show = osk_show;
    if (!access(ROOT "/probar_menus", F_OK)) menu_test();
    LOG("arranca el juego");
    pthread_t wd;
    pthread_create(&wd, NULL, watchdog, NULL);
    pes2011_run();
    LOG("el juego terminó");
    fflush(stderr);
    ANativeActivity_finish(app->activity);
    return NULL;
}

/* Abre el ajuste "acceso a todos los archivos" de esta app (Android 11+). */
static void ask_storage(struct android_app *app) {
    JNIEnv *e;
    JavaVM *vm = app->activity->vm;
    if ((*vm)->AttachCurrentThread(vm, &e, NULL)) return;
    jclass env = (*e)->FindClass(e, "android/os/Environment");
    jmethodID is = (*e)->GetStaticMethodID(e, env, "isExternalStorageManager", "()Z");
    if (is && !(*e)->CallStaticBooleanMethod(e, env, is)) {
        jclass uri = (*e)->FindClass(e, "android/net/Uri");
        jobject u = (*e)->CallStaticObjectMethod(e, uri,
            (*e)->GetStaticMethodID(e, uri, "parse", "(Ljava/lang/String;)Landroid/net/Uri;"),
            (*e)->NewStringUTF(e, "package:com.yotakon.pes2011recomp"));
        jclass in = (*e)->FindClass(e, "android/content/Intent");
        jobject i = (*e)->NewObject(e, in,
            (*e)->GetMethodID(e, in, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V"),
            (*e)->NewStringUTF(e, "android.settings.MANAGE_APP_ALL_FILES_ACCESS_PERMISSION"), u);
        jclass act = (*e)->GetObjectClass(e, app->activity->clazz);
        (*e)->CallVoidMethod(e, app->activity->clazz,
            (*e)->GetMethodID(e, act, "startActivity", "(Landroid/content/Intent;)V"), i);
    }
    if ((*e)->ExceptionCheck(e)) (*e)->ExceptionClear(e);
    (*vm)->DetachCurrentThread(vm);
}

static void show_message(const unsigned char *bits) {   /* la interfaz es quien dibuja */
    pthread_mutex_lock(&g_lock);
    apply_window();
    if (g_cur && !vk_start()) {
        for (int i = 0; i < 480 * 272; i++) g_frame[i] = (bits[i / 8] >> (7 - i % 8)) & 1 ? 0xFFFFFFFFu : 0xFF000000u;
        pes11_ge_gl_present_pixels(g_frame, g_w, g_h);
        pes11_vk_swap();
    }
    pthread_mutex_unlock(&g_lock);
}

/* "Controles > Mapear botones": la tecla de Android de cada botón de PS2 (mando.txt, en este orden).
 * Los 12 primeros mantienen el orden de antes para leer los mando.txt ya guardados. */
#define NMAP 16
static const uint32_t MAP_BIT[NMAP] = { PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_CROSS, PAD_CIRCLE,
                                        PAD_SQUARE, PAD_TRIANGLE, PAD_L1, PAD_R1, PAD_START, PAD_SELECT,
                                        PAD_L2, PAD_R2, PAD_L3, PAD_R3 };
static int g_map[NMAP] = { AKEYCODE_DPAD_UP, AKEYCODE_DPAD_DOWN, AKEYCODE_DPAD_LEFT, AKEYCODE_DPAD_RIGHT,
                           AKEYCODE_BUTTON_A, AKEYCODE_BUTTON_B, AKEYCODE_BUTTON_X, AKEYCODE_BUTTON_Y,
                           AKEYCODE_BUTTON_L1, AKEYCODE_BUTTON_R1, AKEYCODE_BUTTON_START, AKEYCODE_BUTTON_SELECT,
                           AKEYCODE_BUTTON_L2, AKEYCODE_BUTTON_R2, AKEYCODE_BUTTON_THUMBL, AKEYCODE_BUTTON_THUMBR };

/* Una línea de un archivo que deja el menú (LauncherActivity) en la carpeta interna de la app. */
static int menu_file(const char *name, char *line, size_t size) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", g_app->activity->internalDataPath, name);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    const int ok = fgets(line, (int)size, f) != NULL;
    fclose(f);
    if (ok) line[strcspn(line, "\r\n")] = 0;
    return ok && line[0];
}

static void menu_choices(void) {
    char line[1024];
    snprintf(g_iso, sizeof g_iso, "%s", menu_file("iso.txt", line, sizeof line) ? line : ISO);
    g_controls_mode = 0;
    g_analog_triggers = 0;
    if (menu_file("controles.txt", line, sizeof line)) {
        const int n = sscanf(line, "tactiles=%d analogicos=%d", &g_controls_mode, &g_analog_triggers);
        if (n < 1) g_controls_mode = 0;
        if (n < 2) g_analog_triggers = 0;
    }
    if (menu_file("mando.txt", line, sizeof line)) {
        int m[NMAP], n = 0, used = 0;
        const char *q = line;
        while (n < NMAP && sscanf(q, "%d%n", &m[n], &used) == 1) { q += used; n++; }
        if (n >= 12) for (int i = 0; i < n; i++) g_map[i] = m[i];
    }
    int volume = 100, mono = 0;
    if (menu_file("sonido.txt", line, sizeof line)) sscanf(line, "volumen=%d mono=%d", &volume, &mono);
    atomic_store(&g_volume, volume < 0 ? 0 : volume > 100 ? 100 : volume);
    atomic_store(&g_mono, mono == 1);
}

/* ¿Hay un mando? Se pregunta a Android (InputDevice); el teclado virtual no cuenta. */
static int gamepad_connected(struct android_app *app) {
    JNIEnv *e;              /* se pide cada vez: ask_storage suelta este hilo */
    if ((*app->activity->vm)->AttachCurrentThread(app->activity->vm, &e, NULL) != JNI_OK) return 0;
    if ((*e)->PushLocalFrame(e, 64)) return 0;
    int found = 0;
    const jclass c = (*e)->FindClass(e, "android/view/InputDevice");
    const jintArray ids = (*e)->CallStaticObjectMethod(e, c, (*e)->GetStaticMethodID(e, c, "getDeviceIds", "()[I"));
    const jmethodID get = (*e)->GetStaticMethodID(e, c, "getDevice", "(I)Landroid/view/InputDevice;");
    const jmethodID sources = (*e)->GetMethodID(e, c, "getSources", "()I");
    const jmethodID virt = (*e)->GetMethodID(e, c, "isVirtual", "()Z");
    const jsize n = ids ? (*e)->GetArrayLength(e, ids) : 0;
    for (jsize i = 0; i < n && !found; i++) {
        jint id = 0;
        (*e)->GetIntArrayRegion(e, ids, i, 1, &id);
        const jobject d = (*e)->CallStaticObjectMethod(e, c, get, id);
        if (!d) continue;
        found = !(*e)->CallBooleanMethod(e, d, virt) &&
                ((*e)->CallIntMethod(e, d, sources) & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD;
        (*e)->DeleteLocalRef(e, d);
    }
    if ((*e)->ExceptionCheck(e)) (*e)->ExceptionClear(e);
    (*e)->PopLocalFrame(e, NULL);
    return found;
}

static void update_hidden(struct android_app *app) {
    static uint64_t last;
    const uint64_t now = host_usec();
    if (last && now - last < 1000000) return;
    last = now;
    atomic_store(&g_hide, g_controls_mode == 2 || (g_controls_mode == 0 && gamepad_connected(app)));
}

/* Optional <files>/env.txt: KEY=VALUE lines applied to the environment before the runtime reads
 * its switches (PES11_SLOW_MS, PES11_AUDIO_MMAP, PES11_VFPU_LOG, ...), as in PES 6. */
static void load_env(const char *dir) {
    char path[768], line[2096];
    snprintf(path, sizeof path, "%s/env.txt", dir);
    FILE *f = fopen(path, "r");
    if (!f) {
        f = fopen(path, "w");
        if (f) {
            fputs("# PES11Recomp: una CLAVE=VALOR por línea; quita # para activarla.\n"
                  "#PES11_SLOW_MS=40\n#PES11_VFPU_LOG=1\n#PES11_AUDIO_MMAP=0\n"
                  "#PES11_AUDIO_BURSTS=4\n#PES11_HINT=0\n"
                  "#PES11_SPIN=1\n#PES11_GL_TIMING=1\n#PES11_SLOW_LOG=1\n", f);
            fclose(f);
        }
        return;
    }
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '#' || !line[0]) continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        setenv(line, eq + 1, 1);
        fprintf(stderr, "env: %s\n", line);
    }
    fclose(f);
}

static void start(struct android_app *app) {
    if (g_running || !g_want) return;
    mkdir(ROOT, 0775);
    static char logbuf[1 << 16];
    if (freopen(ROOT "/log.txt", "w", stderr)) setvbuf(stderr, logbuf, _IOFBF, sizeof logbuf);
    static int env_loaded;
    if (!env_loaded) {
        env_loaded = 1;
        if (app->activity->internalDataPath) load_env(app->activity->internalDataPath);
    }
    menu_choices();
    if (access(g_iso, R_OK)) {
        show_message(NO_ISO);
        static int asked;
        if (!asked++) ask_storage(app);
        return;
    }
    if (!pes11_iso_eboot_valid(ELF)) {
        const int fd = open(g_iso, O_RDONLY);
        const int rc = fd < 0 ? ISO_EBOOT_READ : pes11_iso_eboot(fd, ELF);
        if (fd >= 0) close(fd);
        fprintf(stderr, "[iso] %s\n", pes11_iso_eboot_message(rc));
        if (rc != ISO_EBOOT_OK) { show_message(BAD_ISO); return; }
    }
    g_running = 1;
    setenv("PES11_DISC_ISO", g_iso, 1);
    setenv("PES11_AUDIO_LOG", "1", 1);             /* cada corte de sonido queda en log.txt, con su momento */
    if (!access(ROOT "/volcar_video", F_OK)) setenv("PES11_MPEG_DUMP", ROOT, 1);   /* prueba del CI */
#ifdef PES11_USE_VK
    if (app->activity->internalDataPath) {
        char cache_dir[512], cache_file[560];
        snprintf(cache_dir, sizeof cache_dir, "%s/cache", app->activity->internalDataPath);
        mkdir(cache_dir, 0755);
        snprintf(cache_file, sizeof cache_file, "%s/pipeline_cache.bin", cache_dir);
        pes11_vk_set_cache(cache_file);
    }
#endif
    pthread_attr_t at;
    pthread_t th;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 16u << 20);
    pthread_create(&th, &at, game_thread, app);
}

static void on_cmd(struct android_app *app, int32_t cmd) {
    if (cmd == APP_CMD_INIT_WINDOW && app->window) {
        pthread_mutex_lock(&g_lock);
        g_want = app->window;
        pthread_cond_broadcast(&g_cond);
        pthread_mutex_unlock(&g_lock);
        if (!g_running) { pthread_mutex_lock(&g_lock); apply_window(); pthread_mutex_unlock(&g_lock); }
        start(app);
    } else if (cmd == APP_CMD_GAINED_FOCUS) {
        start(app);                                   /* al volver del ajuste de permisos */
    } else if (cmd == APP_CMD_TERM_WINDOW) {
        pthread_mutex_lock(&g_lock);
        g_want = NULL;
        if (!g_running) apply_window();
        while (g_cur) pthread_cond_wait(&g_cond, &g_lock);   /* la superficie debe soltarse antes de volver */
        pthread_mutex_unlock(&g_lock);
    }
}

static uint32_t key_bit(int code) {
    for (int i = 0; i < NMAP; i++)
        if (g_map[i] == code) return MAP_BIT[i];
    return 0;
}

static int32_t on_input(struct android_app *app, AInputEvent *ev) {
    (void)app;
    if (AInputEvent_getType(ev) == AINPUT_EVENT_TYPE_KEY) {
        if (AKeyEvent_getKeyCode(ev) == AKEYCODE_BACK) {
            if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_UP) atomic_store(&g_back, 1);
            return 1;
        }
        const uint32_t bit = key_bit(AKeyEvent_getKeyCode(ev));
        if (!bit) return 0;
        if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_DOWN) g_keys |= bit; else g_keys &= ~bit;
        update_pad();
        return 1;
    }
    if (AInputEvent_getType(ev) != AINPUT_EVENT_TYPE_MOTION) return 0;
    if ((AInputEvent_getSource(ev) & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK) {
        const float x = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_X, 0);
        const float y = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_Y, 0);
        float rx = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_Z, 0);
        float ry = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RZ, 0);
        const float ax = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RX, 0);
        const float ay = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RY, 0);
        /* El stick derecho va en Z/RZ o en RX/RY segun el mando: elegir el par con mas recorrido,
         * sin mezclar un eje de cada par (eso deformaba las diagonales). */
        if (ax * ax + ay * ay > rx * rx + ry * ry) { rx = ax; ry = ay; }
        const float hx = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HAT_X, 0);
        const float hy = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HAT_Y, 0);
        g_ax = axis_u8(x); g_ay = axis_u8(y);
        g_rx = axis_u8(rx); g_ry = axis_u8(ry);
        /* La cruceta y los gatillos que llegan como ejes pasan por el mismo mapeo que las teclas. */
        const float lt = fmaxf(0.0f, fminf(1.0f, fmaxf(
                AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_LTRIGGER, 0),
                AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_BRAKE, 0))));
        const float rt = fmaxf(0.0f, fminf(1.0f, fmaxf(
                AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RTRIGGER, 0),
                AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_GAS, 0))));
        atomic_store(&g_axis_l2, (uint32_t)(lt * 255.0f + 0.5f));
        atomic_store(&g_axis_r2, (uint32_t)(rt * 255.0f + 0.5f));
        /* Cruceta y gatillos por ejes usan los bits PS2 directamente: mando.txt
         * sólo remapea las teclas, no la cruceta ni los ejes analógicos. */
        /* Digital L2/R2 from trigger axes above half; with analog triggers enabled, any
         * pressure above rest activates the button so the pressure value reaches the game. */
        const float l2_on = g_analog_triggers ? 0.0f : 0.5f;
        const float r2_on = g_analog_triggers ? 0.0f : 0.5f;
        atomic_store(&g_hat,
                (uint32_t)((hx < -0.5f ? PAD_LEFT : hx > 0.5f ? PAD_RIGHT : 0) |
                (hy < -0.5f ? PAD_UP : hy > 0.5f ? PAD_DOWN : 0) |
                (lt > l2_on ? PAD_L2 : 0) | (rt > r2_on ? PAD_R2 : 0)));
        update_pad();
        return 1;
    }
    const int action = AMotionEvent_getAction(ev), what = action & AMOTION_EVENT_ACTION_MASK;
    const size_t up = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
    if (g_h <= 0) return 0;
    const float k = (float)g_h / 272.0f;
    if (what == AMOTION_EVENT_ACTION_DOWN) {
        g_tap_x = AMotionEvent_getX(ev, 0);
        g_tap_y = AMotionEvent_getY(ev, 0);
        atomic_store(&g_tap, 1);
    }
    if (what == AMOTION_EVENT_ACTION_DOWN) { atomic_store(&g_nub_id[0], -1); atomic_store(&g_nub_id[1], -1); }
    if (what == AMOTION_EVENT_ACTION_DOWN || what == AMOTION_EVENT_ACTION_POINTER_DOWN) {
        const int pid = AMotionEvent_getPointerId(ev, up);
        const float px = AMotionEvent_getX(ev, up), py = AMotionEvent_getY(ev, up);
        for (int n = 0; n < NNUB; n++) {
            if (atomic_load(&g_nub_id[n]) >= 0) continue;
            const float cx = NUB[n].x < 0 ? (float)g_w + NUB[n].x * k : NUB[n].x * k;
            const float dx = px - cx, dy = py - NUB[n].y * k, r = NUB[n].r * k * 1.2f;
            if (dx * dx + dy * dy <= r * r) { atomic_store(&g_nub_id[n], pid); break; }
        }
    }
    atomic_store(&g_touch, 0);
    int nub_held[NNUB] = { 0, 0 };
    if (atomic_load(&g_hide)) {                   /* sin botones en pantalla no se toca nada */
        atomic_store(&g_nub_id[0], -1); atomic_store(&g_nub_id[1], -1);
        update_pad();
        return 1;
    }
    for (size_t p = 0; p < AMotionEvent_getPointerCount(ev); p++) {
        if (what == AMOTION_EVENT_ACTION_CANCEL ||
            ((what == AMOTION_EVENT_ACTION_UP || what == AMOTION_EVENT_ACTION_POINTER_UP) && p == up)) continue;
        const float x = AMotionEvent_getX(ev, p), y = AMotionEvent_getY(ev, p);
        const int pid = AMotionEvent_getPointerId(ev, p);
        int nub = -1;
        for (int n = 0; n < NNUB; n++) if (atomic_load(&g_nub_id[n]) == pid) nub = n;
        if (nub >= 0) { nub_move(nub, x, y, k); nub_held[nub] = 1; continue; }
        for (int i = 0; i < NBTN; i++) {
            const float cx = BTN[i].x < 0 ? (float)g_w + BTN[i].x * k : BTN[i].x * k;
            const float dx = fabsf(x - cx), dy = fabsf(y - BTN[i].y * k);
            int hit;
            if (BTN[i].hw > BTN[i].hh) {          /* barras y píldoras: rectángulo */
                hit = dx <= BTN[i].hw * k * 1.15f && dy <= fmaxf(BTN[i].hh * 1.3f, 12.0f) * k;
            } else {
                const float r = BTN[i].hh * k * 1.3f;
                hit = dx * dx + dy * dy <= r * r;
            }
            if (hit) atomic_fetch_or(&g_touch, BTN[i].bit);
        }
    }
    for (int n = 0; n < NNUB; n++) if (!nub_held[n]) atomic_store(&g_nub_id[n], -1);
    update_pad();
    return 1;
}

void android_main(struct android_app *app) {
    g_app = app;
    char lang[2] = { 0, 0 };
    AConfiguration_getLanguage(app->config, lang);
    pes11_lang = lang[0] == 'e' && lang[1] == 's' ? PES11_LANG_ES : PES11_LANG_EN;
    app->onAppCmd = on_cmd;
    app->onInputEvent = on_input;
    ANativeActivity_setWindowFlags(app->activity, 0x00000080 | 0x00000400, 0);   /* encendida y completa */
    for (;;) {
        int events;
        struct android_poll_source *src;
        if (ALooper_pollOnce(1000, NULL, &events, (void **)&src) >= 0 && src) src->process(app, src);
        update_hidden(app);
        if (app->destroyRequested) { fflush(stderr); _exit(0); }      /* los hilos del juego no se pueden detener */
    }
}

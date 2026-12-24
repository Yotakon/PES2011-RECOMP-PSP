/* Host Android: NativeActivity sin Java. El juego corre en su propio hilo; cada vblank se presenta el
 * fotograma con Vulkan. Mando físico y botones táctiles. ISO en /sdcard/PES2011Recomp/. */
#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <psprecomp/hle.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "boot.h"
#include "ge.h"
#include "iso_eboot.h"
#include "mpeg.h"
#include "no_iso.h"

#define ROOT "/sdcard/PES2011Recomp"
#define ISO  ROOT "/PES2011.iso"
#define ELF  ROOT "/EBOOT.elf"            /* se saca de la ISO; el APK no lleva datos del juego */
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "pes2011", __VA_ARGS__)

extern void (*psp_display_on_vblank)(void);
extern void (*psp_display_on_flip)(void);

enum { PSP_SELECT = 0x1, PSP_START = 0x8, PSP_UP = 0x10, PSP_RIGHT = 0x20, PSP_DOWN = 0x40,
       PSP_LEFT = 0x80, PSP_L = 0x100, PSP_R = 0x200, PSP_TRIANGLE = 0x1000, PSP_CIRCLE = 0x2000,
       PSP_CROSS = 0x4000, PSP_SQUARE = 0x8000 };

/* ge_vk.c (Vulkan); los nombres pes6_ge_gl_* son compartidos con el backend GL. */
void pes6_vk_set_window(void *w);
void pes6_vk_swap(void);
void pes6_vk_overlay(const void *verts, int n, int w, int h);

/* La superficie es del hilo que dibuja: la interfaz solo pide el cambio y espera. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static ANativeWindow *g_want, *g_cur;
static int g_w, g_h, g_running, g_vk;
static uint32_t g_frame[480 * 272];
static uint32_t g_touch, g_keys, g_hat, g_stick;
static uint8_t g_ax = 128, g_ay = 128;

/* Botones táctiles en unidades PSP (alto 272); x < 0 cuenta desde la derecha.
 * shape y dir son los de shaders/ov.frag. */
static const struct { int x, y, r; uint32_t bit; int shape, dir; } BTN[] = {
    { 52, 170, 17, PSP_UP, 11, 0 },      { 52, 234, 17, PSP_DOWN, 11, 2 },
    { 20, 202, 17, PSP_LEFT, 11, 3 },    { 84, 202, 17, PSP_RIGHT, 11, 1 },
    { -52, 170, 17, PSP_TRIANGLE, 1, 0 }, { -52, 234, 17, PSP_CROSS, 3, 0 },
    { -84, 202, 17, PSP_SQUARE, 4, 0 },   { -20, 202, 17, PSP_CIRCLE, 2, 0 },
    { 30, 24, 18, PSP_L, 5, 1 },         { -30, 24, 18, PSP_R, 6, 1 },
    { 30, 100, 12, PSP_SELECT, 7, 0 },   { -30, 100, 12, PSP_START, 8, 0 },
};
#define NBTN ((int)(sizeof BTN / sizeof BTN[0]))

typedef struct { float x, y, u, v, r, g, b, shape, pressed, aspect; } ov_vert;

static void draw_controls(void) {
    static const float C[6][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    static ov_vert v[NBTN * 6];
    const float k = (float)g_h / 272.0f;
    for (int i = 0; i < NBTN; i++) {
        const float cx = BTN[i].x < 0 ? (float)g_w + BTN[i].x * k : BTN[i].x * k, cy = BTN[i].y * k;
        const float r = BTN[i].r * k * 1.08f;
        for (int j = 0; j < 6; j++)
            v[i * 6 + j] = (ov_vert){ cx + C[j][0] * r, cy + C[j][1] * r, C[j][0] * 1.08f, C[j][1] * 1.08f,
                                      1, 1, 1, (float)BTN[i].shape, (g_touch & BTN[i].bit) ? 1.0f : 0.0f,
                                      (float)BTN[i].dir };
    }
    pes6_vk_overlay(v, NBTN * 6, g_w, g_h);
}

/* Aplica un cambio de ventana pedido por la interfaz. Con g_lock tomado. */
static void apply_window(void) {
    if (g_want == g_cur) return;
    g_cur = g_want;
    if (g_vk) pes6_vk_set_window(g_cur);
    if (g_cur) { g_w = ANativeWindow_getWidth(g_cur); g_h = ANativeWindow_getHeight(g_cur); }
    pthread_cond_broadcast(&g_cond);
}

static int vk_start(void) {
    if (g_vk) return 0;
    pes6_vk_set_window(g_cur);
    int scale = g_h / 272;
    scale = scale > 3 ? 3 : scale < 1 ? 1 : scale;
    if (pes6_ge_gl_enable(scale)) { LOG("Vulkan no arrancó"); return -1; }
    pes6_ge_gl_configure(scale, 0, 1);
    g_vk = 1;
    return 0;
}

static void update_pad(void) { psp_ctrl_set(g_touch | g_keys | g_hat | g_stick, g_ax, g_ay); }

/* Se presenta una vez por fotograma entregado por el juego (cambio de framebuffer). */
static uint64_t g_last_present, g_presents, g_present_usec;

static uint64_t host_usec(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* El video lo copia la CPU a la pantalla, sin listas de dibujo: entonces vale la memoria y no lo que
 * la GPU conserve de ese framebuffer. */
static void present(void) {
    static uint64_t movie_frames, ge_lists;
    const uint64_t t0 = host_usec(), frames = pes6_mpeg_frames(), lists = pes6_ge_lists();
    const int movie = frames != movie_frames && lists == ge_lists && psp_display_format() == 3;
    movie_frames = frames;
    ge_lists = lists;
    const uint32_t fb = psp_display_framebuffer();
    const uint8_t *mem = movie ? psp_mem_ptr(fb, psp_display_stride() * 272 * 4) : NULL;
    if (mem) {
        for (int y = 0; y < 272; y++) memcpy(g_frame + y * 480, mem + (size_t)y * psp_display_stride() * 4, 480 * 4);
        pes6_ge_gl_present_pixels(g_frame, g_w, g_h);
    } else if (!pes6_ge_gl_present(fb, g_w, g_h) &&
               pes6_ge_read_rgba(g_frame, fb, psp_display_stride(), psp_display_format()) == 0) {
        pes6_ge_gl_present_pixels(g_frame, g_w, g_h);
    }
    draw_controls();
    pes6_vk_swap();
    g_last_present = host_usec();
    g_present_usec += g_last_present - t0;
    g_presents++;
}

static void wait_window(void) {
    pthread_mutex_lock(&g_lock);
    apply_window();
    while (!g_cur) {                                  /* en segundo plano: pausa */
        pthread_cond_wait(&g_cond, &g_lock);
        apply_window();
    }
    g_w = ANativeWindow_getWidth(g_cur);
    g_h = ANativeWindow_getHeight(g_cur);
    pthread_mutex_unlock(&g_lock);
}

static void on_flip(void) {
    wait_window();
    present();
}

/* Sin fotogramas nuevos (pantalla fija) solo se refresca cada 0,1 s: presentar en cada espera de
 * vblank, con varios hilos esperando, deja al juego sin tiempo en una GPU lenta. */
static void on_vblank(void) {
    wait_window();
    if (host_usec() - g_last_present >= 100000) present();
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
        fprintf(stderr, "[rendimiento] %.1f fps del juego, %.1f imágenes/s, %.1f ms por imagen\n",
                (double)(flips - flips0) / 15.0, (double)n / 15.0, n ? (double)(g_present_usec - usec0) / 1000.0 / (double)n : 0.0);
        flips0 = flips; presents0 = g_presents; usec0 = g_present_usec;
        psp_threadman_dump(stderr);
        psp_hle_dump_recent(stderr);
        pes6_ge_report(stderr);
        pes6_mpeg_report(stderr);
    }
    return NULL;
}

static void *game_thread(void *arg) {
    struct android_app *app = arg;
    static unsigned char elf[4u << 20];
    FILE *f = fopen(ELF, "rb");
    const size_t n = f ? fread(elf, 1, sizeof elf, f) : 0;
    if (f) fclose(f);
    if (pes2011_boot(elf, n, ROOT)) {
        LOG("no se pudo cargar el EBOOT");
        ANativeActivity_finish(app->activity);
        return NULL;
    }
    pthread_mutex_lock(&g_lock);
    apply_window();
    const int bad = !g_cur || vk_start();
    pthread_mutex_unlock(&g_lock);
    if (bad) { ANativeActivity_finish(app->activity); return NULL; }
    psp_display_on_vblank = on_vblank;
    psp_display_on_flip = on_flip;
    psp_threadman_set_realtime(1);
    LOG("arranca el juego");
    pthread_t wd;
    pthread_create(&wd, NULL, watchdog, NULL);
    pes2011_run();
    LOG("el juego terminó");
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
        pes6_ge_gl_present_pixels(g_frame, g_w, g_h);
        pes6_vk_swap();
    }
    pthread_mutex_unlock(&g_lock);
}

static void start(struct android_app *app) {
    if (g_running || !g_want) return;
    mkdir(ROOT, 0775);
    freopen(ROOT "/log.txt", "w", stderr);
    setvbuf(stderr, NULL, _IOLBF, 0);
    if (access(ISO, R_OK)) {
        show_message(NO_ISO);
        static int asked;
        if (!asked++) ask_storage(app);
        return;
    }
    if (!pes6_iso_eboot_valid(ELF)) {
        const int fd = open(ISO, O_RDONLY);
        const int rc = fd < 0 ? ISO_EBOOT_READ : pes6_iso_eboot(fd, ELF);
        if (fd >= 0) close(fd);
        fprintf(stderr, "[iso] %s\n", pes6_iso_eboot_message(rc));
        if (rc != ISO_EBOOT_OK) { show_message(BAD_ISO); return; }
    }
    g_running = 1;
    setenv("PES6_DISC_ISO", ISO, 1);
    if (!access(ROOT "/volcar_video", F_OK)) setenv("PES6_MPEG_DUMP", ROOT, 1);   /* prueba del CI */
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
    switch (code) {
    case AKEYCODE_DPAD_UP: return PSP_UP;
    case AKEYCODE_DPAD_DOWN: return PSP_DOWN;
    case AKEYCODE_DPAD_LEFT: return PSP_LEFT;
    case AKEYCODE_DPAD_RIGHT: return PSP_RIGHT;
    case AKEYCODE_BUTTON_A: return PSP_CROSS;
    case AKEYCODE_BUTTON_B: return PSP_CIRCLE;
    case AKEYCODE_BUTTON_X: return PSP_SQUARE;
    case AKEYCODE_BUTTON_Y: return PSP_TRIANGLE;
    case AKEYCODE_BUTTON_L1: return PSP_L;
    case AKEYCODE_BUTTON_R1: return PSP_R;
    case AKEYCODE_BUTTON_START: return PSP_START;
    case AKEYCODE_BUTTON_SELECT: return PSP_SELECT;
    default: return 0;
    }
}

static int32_t on_input(struct android_app *app, AInputEvent *ev) {
    (void)app;
    if (AInputEvent_getType(ev) == AINPUT_EVENT_TYPE_KEY) {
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
        const float hx = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HAT_X, 0);
        const float hy = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HAT_Y, 0);
        g_ax = (uint8_t)(128 + (int)(x * 127.0f));
        g_ay = (uint8_t)(128 + (int)(y * 127.0f));
        g_hat = (hx < -0.5f ? PSP_LEFT : hx > 0.5f ? PSP_RIGHT : 0) | (hy < -0.5f ? PSP_UP : hy > 0.5f ? PSP_DOWN : 0);
        update_pad();
        return 1;
    }
    const int action = AMotionEvent_getAction(ev), what = action & AMOTION_EVENT_ACTION_MASK;
    const size_t up = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
    if (g_h <= 0) return 0;
    const float k = (float)g_h / 272.0f;
    g_touch = 0;
    for (size_t p = 0; p < AMotionEvent_getPointerCount(ev); p++) {
        if (what == AMOTION_EVENT_ACTION_CANCEL ||
            ((what == AMOTION_EVENT_ACTION_UP || what == AMOTION_EVENT_ACTION_POINTER_UP) && p == up)) continue;
        const float x = AMotionEvent_getX(ev, p), y = AMotionEvent_getY(ev, p);
        for (int i = 0; i < NBTN; i++) {
            const float cx = BTN[i].x < 0 ? (float)g_w + BTN[i].x * k : BTN[i].x * k;
            const float dx = x - cx, dy = y - BTN[i].y * k, r = BTN[i].r * k * 1.3f;
            if (dx * dx + dy * dy <= r * r) g_touch |= BTN[i].bit;
        }
    }
    update_pad();
    return 1;
}

void android_main(struct android_app *app) {
    app->onAppCmd = on_cmd;
    app->onInputEvent = on_input;
    ANativeActivity_setWindowFlags(app->activity, 0x00000080 | 0x00000400, 0);   /* encendida y completa */
    for (;;) {
        int events;
        struct android_poll_source *src;
        if (ALooper_pollOnce(-1, NULL, &events, (void **)&src) >= 0 && src) src->process(app, src);
        if (app->destroyRequested) _exit(0);      /* los hilos del juego no se pueden detener */
    }
}

/* PES11PORT — Graphics Engine (GE): display-list interpreter + software
 * rasterizer.
 *
 * The PSP's GPU is driven by display lists: streams of 32-bit commands (8-bit
 * opcode, 24-bit argument) that set state and kick primitives. This module
 * executes those lists against guest memory and draws into the guest's own
 * framebuffer in VRAM, in the framebuffer's native pixel format -- so what the
 * game later reads back, block-transfers or hands to sceDisplaySetFrameBuf is
 * exactly what it would find on hardware.
 *
 * It replaces the toolkit's placeholder sceGe list handling (which counts
 * commands and fills flat rectangles). Platform-independent C: the desktop and
 * Android hosts both present the framebuffer this writes.
 */
#ifndef PES11_GE_H
#define PES11_GE_H

#include <stdint.h>
#include <stdio.h>

/* Take over the sceGe list calls. Call once, after psp_hle_init(). */
void pes11_ge_init(void);

typedef struct {
    uint64_t lists, commands, prims, vertices, pixels;
    uint64_t textured_prims, transfers, unknown_cmds;
    uint64_t prims_by_type[8];
    uint64_t skipped_prims;      /* kicked but not drawable yet (lines, patches, ...) */
} pes11_ge_stats;

void pes11_ge_report(FILE *out);

/* Convert a guest framebuffer (address, stride in pixels, GE pixel format
 * 0=565 1=5551 2=4444 3=8888) to 480x272 RGB and write it as a binary PPM.
 * Returns 0 on success. */
int pes11_ge_capture(const char *path, uint32_t addr, uint32_t stride, int format);

/* Same conversion into a 480x272 buffer of 0xAABBGGRR pixels (R in the low
 * byte), for a host window. Returns 0 on success. */
uint64_t pes11_ge_lists(void);   /* listas de dibujo ejecutadas */
uint64_t pes11_ge_lists_posted(void);   /* listas puestas en cola (hilo guest) */
int pes11_ge_read_rgba(uint32_t *out, uint32_t addr, uint32_t stride, int format);

/* GPU rasterization on Vulkan (PES11_USE_VK=1; see ge_vk.c). pes11_ge_gl_enable sends
 * every primitive to the GPU from then on, at `scale` x 480x272. Each vblank the host
 * calls pes11_ge_gl_present with the displayed buffer's address; if it returns 0 the
 * GPU does not hold that buffer and the host passes its pixels (480x272 RGBA) to
 * pes11_ge_gl_present_pixels instead. The frame can be wider than 480 PSP pixels:
 * pes11_ge_gl_set_wide_max fixes the widest target and pes11_ge_gl_set_wide its current
 * width (both even, 480..1024). */
int  pes11_ge_gl_enable(int scale);
const char *pes11_ge_gpu_name(void);
/* Caché de pipelines por hash de shaders+versión; se lee en el hilo principal al arrancar. */
void pes11_vk_set_cache(const char *path);
void pes11_vk_load_stats(uint64_t out[4]);   /* texturas subidas/ms, pipelines creados/ms */
void pes11_vk_vb_stats(unsigned *wraps, unsigned *grows);
void pes11_vk_wait_stats(uint64_t out[8]);   /* ns: frame, up, idle, acquire, present, submit, flush, pic */
void pes11_ge_gl_configure(int scale, int smooth_textures, int smooth_present);
void pes11_ge_gl_set_wide_max(int max);
void pes11_ge_gl_set_wide(int w);
int  pes11_ge_gl_present(uint32_t display_addr, int win_w, int win_h);
void pes11_ge_gl_present_pixels(const uint32_t *rgba, int win_w, int win_h);

/* The GE on a thread of its own. From pes11_ge_thread_start on, that thread owns the
 * GL context -- the caller must have released it, and on_thread, run there first, takes it -- and
 * everything the host used to do with GL it asks through these:
 *   pes11_ge_post   queues fn(a, b) behind what the game has drawn, and returns;
 *   pes11_ge_call   the same, and waits until it has run.
 * Both run fn on the spot when there is no thread. They are for one caller: the game's thread. */
typedef void (*pes11_ge_job)(uint64_t a, uint64_t b);
int  pes11_ge_thread_start(void (*on_thread)(void));
int  pes11_ge_thread_on(void);
void pes11_ge_post(pes11_ge_job fn, uint64_t a, uint64_t b);
void pes11_ge_call(void (*fn)(void));
/* Entrega en el hilo guest los callbacks que dejó el hilo GE (vblank, flip o llamada GE). */
void pes11_ge_pump(void);
/* The GE thread's CPU so far, and how long the game has waited for it. */
void pes11_ge_thread_stats(uint64_t *cpu_ns, uint64_t *wait_ns);

#endif

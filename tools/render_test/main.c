/* PES11PORT — render_test: primer hito del motor gráfico propio (docs/motor-3d.md).
 *
 * Carga un p11m o una entrada p11m de un p11p, lo encuadra automáticamente, lo dibuja con
 * el motor Vulkan propio (sin GE ni ventana) y escribe un PPM.
 *
 *   render_test <modelo.p11m|pack.p11p> <salida.ppm> [--entry ID] [--width N] [--height N]
 *               [--yaw GRADOS] [--pitch GRADOS] [--fov GRADOS] [--dist FACTOR] [--light 0..1]
 *               [--quad] [--frames N] [--no-readback]
 *               [--cara PATH] [--pelo PATH] [--hueso N] [--escala F] [--offset x,y,z]
 *               [--centro x,y,z] [--radio R] [--anim-file P] [--anim-track N] [--anim-time S]
 *               [--anim-frames N] [--anim-dt S] [--cloth] [--no-cloth]
 *               [--mvp-file F] [--fondo R,G,B[,A]]
 *               [--ge-dither R0,R1,R2,R3]
 *               (con --cara/--pelo carga el cuerpo y monta las piezas en el hueso, P11VK;
 *                --centro/--radio fijan el encuadre en vez del automatico; --anim-frames
 *                avanza animacion y fisica de tela N cuadros de --anim-dt segundos)
 */
#include "render.h"

#include <math.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

static void mat4_mul(float out[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}

static void mat4_view(float m[16], const float center[3], float yaw_deg, float pitch_deg, float dist) {
    const float yaw = yaw_deg * 3.14159265358979323846f / 180.0f;
    const float pitch = pitch_deg * 3.14159265358979323846f / 180.0f;
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    /* Cámara de prueba: mira a -Z, Y arriba (no es la cámara de PES 2011).
     * Base dextrógira: r0 x r1 = r2 (det +1). Antes r0 llevaba signo opuesto
     * (det -1) y la previa salía en espejo horizontal respecto al GS. */
    const float r0[3] = { -cy, 0.0f, -sy };
    const float r1[3] = { sp * sy, cp, -sp * cy };
    const float r2[3] = { cp * sy, -sp, -cp * cy };
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    for (int k = 0; k < 3; k++) {
        tx -= r0[k] * center[k];
        ty -= r1[k] * center[k];
        tz -= r2[k] * center[k];
    }
    memset(m, 0, 16 * sizeof(float));
    m[0] = r0[0]; m[1] = r1[0]; m[2] = r2[0]; m[3] = 0.0f;
    m[4] = r0[1]; m[5] = r1[1]; m[6] = r2[1]; m[7] = 0.0f;
    m[8] = r0[2]; m[9] = r1[2]; m[10] = r2[2]; m[11] = 0.0f;
    m[12] = tx; m[13] = ty; m[14] = tz - dist; m[15] = 1.0f;
}

static void mat4_proj_vk(float m[16], float fov_deg, float aspect, float near, float far) {
    const float f = 1.0f / tanf(fov_deg * 3.14159265358979323846f / 360.0f);
    memset(m, 0, 16 * sizeof(float));
    m[0] = f / aspect;
    m[5] = f;
    m[10] = far / (near - far);
    m[11] = -1.0f;
    m[14] = (far * near) / (near - far);
}

static void usage(FILE *f) {
    fprintf(f,
            "uso: render_test <modelo.p11m|pack.p11p> <salida.ppm> [opciones]\n"
            "  --entry ID      id de entrada p11p (por defecto, la primera malla type=2)\n"
            "  --width N       ancho del target (640)\n"
            "  --height N      alto del target (480)\n"
            "  --yaw GRADOS    giro horizontal (35)\n"
            "  --pitch GRADOS  inclinacion (-20)\n"
            "  --fov GRADOS    campo de vision (55)\n"
            "  --dist FACTOR   distancia / tamano del modelo (2.4)\n"
            "  --light 0..1    fuerza de la luz direccional (0 por defecto; color horneado)\n"
            "  --cara PATH     cara .p11m vfmt 2 montada en el hueso (P11VK)\n"
            "  --pelo PATH     pelo .p11m vfmt 2 montado en el hueso (P11VK)\n"
            "  --hueso N       hueso de montaje para --cara/--pelo (16)\n"
            "  --escala F      escala local de cara/pelo (1.0; identidad medida en el juego)\n"
            "  --offset x,y,z  desplazamiento local de cara/pelo (0,0,0)\n"
            "  --centro x,y,z  centro de camara fijo (por defecto, centro de la caja del modelo)\n"
            "  --radio R       radio de encuadre fijo (por defecto, mayor lado de la caja)\n"
            "  --anim-file P   .p11m de animacion (ANIM v2) a aplicar a la malla\n"
            "  --anim-track N  clip/pista a aplicar (0)\n"
            "  --anim-time S   tiempo del clip en segundos (0)\n"
            "  --anim-frames N cuadros de animacion/tela a simular (1)\n"
            "  --anim-dt S     segundos entre cuadros de animacion (1/60)\n"
            "  --cloth         fuerza la fisica de camiseta/pantaloneta en P11VK (encendida por defecto)\n"
            "  --no-cloth      apaga la fisica de camiseta/pantaloneta\n"
            "  --quad          dibuja dos quads 2D encima (prueba de la capa 2D)\n"
            "  --frames N      repite el cuadro N veces y mide ms/cuadro (1)\n"
            "  --no-readback   no copia pixeles a CPU (prueba de rendimiento; no guarda PPM)\n"
            "  --mvp-file P    usa esta matriz MVP de 16 floats (column-major) en vez de la camara de prueba\n"
            "  --fondo R,G,B[,A] color de fondo (por defecto 0.07,0.09,0.13,1)\n"
            "  --ge-dither R0,R1,R2,R3  activa dither+5551 del GE (registros C_DITHER, base 0),\n"
            "                           con la orientacion de la imagen PPM de salida\n"
            "  --help          esta ayuda\n");
}

int main(int argc, char **argv) {
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) { usage(stdout); return 0; }
    if (argc < 3) { usage(stderr); return 2; }
    const char *asset = argv[1], *out = argv[2];
    long entry = -1;
    int width = 640, height = 480, frames = 1;
    float yaw = 35.0f, pitch = -20.0f, fov = 55.0f, dist = 2.4f, light = 0.0f;
    int add_quads = 0, no_readback = 0;
    const char *anim_file = NULL;
    const char *face_path = NULL, *hair_path = NULL;
    int mount_bone = 16;
    float mount_scale = 1.0f, mount_off[3] = { 0.0f, 0.0f, 0.0f };
    float fixed_center[3] = { 0.0f, 0.0f, 0.0f }, fixed_rad = 0.0f;
    int has_center = 0;
    int anim_track = 0;
    float anim_time = 0.0f;
    int anim_frames = 1;
    float anim_dt = 1.0f / 60.0f;
    int use_cloth = 0, no_cloth = 0;
    const char *mvp_file = NULL;
    int has_bg = 0;
    float bg[4] = { 0.07f, 0.09f, 0.13f, 1.0f };
    int has_dither = 0;
    uint32_t dither_rows[4] = { 0, 0, 0, 0 };
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--entry") && i + 1 < argc) entry = strtol(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) width = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) height = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--yaw") && i + 1 < argc) yaw = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--pitch") && i + 1 < argc) pitch = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--fov") && i + 1 < argc) fov = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--dist") && i + 1 < argc) dist = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--light") && i + 1 < argc) light = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--anim-file") && i + 1 < argc) anim_file = argv[++i];
        else if (!strcmp(argv[i], "--cara") && i + 1 < argc) face_path = argv[++i];
        else if (!strcmp(argv[i], "--pelo") && i + 1 < argc) hair_path = argv[++i];
        else if (!strcmp(argv[i], "--hueso") && i + 1 < argc) mount_bone = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--escala") && i + 1 < argc) mount_scale = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--offset") && i + 1 < argc) {
            if (sscanf(argv[++i], "%f,%f,%f", &mount_off[0], &mount_off[1], &mount_off[2]) != 3) {
                fprintf(stderr, "render_test: --offset necesita x,y,z\n"); return 2;
            }
        }
        else if (!strcmp(argv[i], "--centro") && i + 1 < argc) {
            if (sscanf(argv[++i], "%f,%f,%f", &fixed_center[0], &fixed_center[1], &fixed_center[2]) != 3) {
                fprintf(stderr, "render_test: --centro necesita x,y,z\n"); return 2;
            }
            has_center = 1;
        }
        else if (!strcmp(argv[i], "--radio") && i + 1 < argc) fixed_rad = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--anim-track") && i + 1 < argc) anim_track = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--anim-time") && i + 1 < argc) anim_time = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--anim-frames") && i + 1 < argc) anim_frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--anim-dt") && i + 1 < argc) anim_dt = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--mvp-file") && i + 1 < argc) mvp_file = argv[++i];
        else if (!strcmp(argv[i], "--fondo") && i + 1 < argc) {
            const int n = sscanf(argv[++i], "%f,%f,%f,%f", &bg[0], &bg[1], &bg[2], &bg[3]);
            if (n < 3) { fprintf(stderr, "render_test: --fondo necesita R,G,B[,A]\n"); return 2; }
            if (n == 3) bg[3] = 1.0f;
            has_bg = 1;
        }
        else if (!strcmp(argv[i], "--ge-dither") && i + 1 < argc) {
            char *p = argv[++i], *q = NULL;
            for (int k = 0; k < 4; k++) {
                unsigned long v = strtoul(p, &q, 0);
                if (q == p) { fprintf(stderr, "render_test: --ge-dither necesita R0,R1,R2,R3\n"); return 2; }
                dither_rows[k] = (uint32_t)v;
                if (k < 3) { if (*q != ',') { fprintf(stderr, "render_test: --ge-dither necesita 4 valores\n"); return 2; } p = q + 1; }
            }
            has_dither = 1;
        }
        else if (!strcmp(argv[i], "--cloth")) use_cloth = 1;
        else if (!strcmp(argv[i], "--no-cloth")) no_cloth = 1;
        else if (!strcmp(argv[i], "--quad")) add_quads = 1;
        else if (!strcmp(argv[i], "--no-readback")) no_readback = 1;
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else { fprintf(stderr, "render_test: opcion desconocida '%s'\n", argv[i]); usage(stderr); return 2; }
    }
    if (dist < 0.2f) dist = 0.2f;
    if (fov <= 1.0f || fov >= 170.0f) { fprintf(stderr, "render_test: fov invalido\n"); return 2; }
    if (frames < 1) frames = 1;
    if (anim_frames < 1) anim_frames = 1;
    if (anim_dt < 0.0f) anim_dt = 0.0f;
    if (no_cloth) setenv("PES11_NO_CLOTH", "1", 1);
    else if (use_cloth) { unsetenv("PES11_NO_CLOTH"); setenv("PES11_CLOTH", "1", 1); }

    char err[256] = "";
    render_engine *e = render_engine_create(width, height, err, sizeof err);
    if (!e) { fprintf(stderr, "render_test: %s\n", err); return 1; }
    if (no_readback) render_engine_set_readback(e, 0);
    if (has_bg) render_engine_set_clear_color(e, bg[0], bg[1], bg[2], bg[3]);
    if (has_dither) render_engine_set_ge_dither(e, 1, dither_rows, 1, 1, 1);
    render_mesh *m = NULL;
    if (face_path || hair_path) {
        render_mount parts[2];
        uint32_t np = 0;
        memset(parts, 0, sizeof parts);
        if (face_path) { parts[np].path = face_path; parts[np].entry_id = -1; parts[np].bone = (uint32_t)mount_bone; parts[np].scale = mount_scale; memcpy(parts[np].offset, mount_off, sizeof mount_off); np++; }
        if (hair_path) { parts[np].path = hair_path; parts[np].entry_id = -1; parts[np].bone = (uint32_t)mount_bone; parts[np].scale = mount_scale; memcpy(parts[np].offset, mount_off, sizeof mount_off); np++; }
        m = render_mesh_load_mounted(e, asset, entry, parts, np, err, sizeof err);
    } else {
        m = render_mesh_load(e, asset, entry, err, sizeof err);
    }
    if (!m) { fprintf(stderr, "render_test: %s\n", err); render_engine_destroy(e); return 1; }
    if (anim_file) {
        if (render_mesh_load_animation(m, anim_file, err, sizeof err) != 0) {
            fprintf(stderr, "render_test: %s\n", err);
            render_mesh_destroy(e, m); render_engine_destroy(e); return 1;
        }
        uint32_t nc = render_mesh_anim_count(m);
        if (anim_track < 0 || (uint32_t)anim_track >= nc) {
            fprintf(stderr, "render_test: pista %d fuera (hay %u)\n", anim_track, nc);
            render_mesh_destroy(e, m); render_engine_destroy(e); return 1;
        }
        fprintf(stderr, "render_test: anim %s pista %d (%s) t=%.3f (%d cuadros)\n", anim_file, anim_track,
                render_mesh_anim_name(m, (uint32_t)anim_track), anim_time, anim_frames);
    }
    if (render_mesh_has_cloth(m))
        fprintf(stderr, "render_test: tela P11VK activa: %u nodos\n", render_mesh_cloth_nodes(m));
    float lo[3], hi[3], center[3];
    render_mesh_bounds(m, lo, hi);
    float rad = 0.0f;
    for (int k = 0; k < 3; k++) {
        center[k] = 0.5f * (lo[k] + hi[k]);
        const float d = hi[k] - lo[k];
        if (d > rad) rad = d;
    }
    if (rad < 1e-5f) rad = 1.0f;
    if (has_center) for (int k = 0; k < 3; k++) center[k] = fixed_center[k];
    if (fixed_rad > 0.0f) rad = fixed_rad;
    const float eye_dist = dist * rad;
    const float near_z = eye_dist * 0.05f;
    const float far_z = eye_dist + rad * 10.0f;
    float view[16], proj[16], mvp[16];
    mat4_view(view, center, yaw, pitch, eye_dist);
    mat4_proj_vk(proj, fov, (float)width / (float)height, near_z, far_z);
    mat4_mul(mvp, proj, view);
    if (mvp_file) {
        FILE *mf = fopen(mvp_file, "r");
        int got = mf ? 0 : -1;
        if (mf) {
            got = 0;
            for (int k = 0; k < 16; k++) if (fscanf(mf, "%f", &mvp[k]) != 1) { got = -1; break; }
            fclose(mf);
        }
        if (got != 0) { fprintf(stderr, "render_test: no puedo leer 16 floats de %s\n", mvp_file); return 2; }
    }
    const float light_dir[3] = { 0.35f, 0.85f, 0.40f };
    render_instance inst;
    memset(&inst, 0, sizeof inst);
    inst.mesh = m;
    inst.model[0] = inst.model[5] = inst.model[10] = inst.model[15] = 1.0f;
    render_texture *tex2d = NULL;
    render_quad quads[2];
    uint32_t nquads = 0;
    if (add_quads) {
        static const uint8_t magenta[4 * 4] = {
            230, 40, 220, 255, 230, 40, 220, 255, 230, 40, 220, 255, 230, 40, 220, 255 };
        tex2d = render_texture_create(e, magenta, 2, 2, err, sizeof err);
        if (!tex2d) {
            fprintf(stderr, "render_test: %s\n", err);
            render_mesh_destroy(e, m); render_engine_destroy(e); return 1;
        }
        memset(quads, 0, sizeof quads);
        quads[0].tex = tex2d;
        quads[0].x = 0.0f; quads[0].y = 0.0f;
        quads[0].w = (float)width * 0.5f; quads[0].h = (float)height * 0.5f;
        quads[0].u1 = quads[0].v1 = 1.0f;
        quads[0].color[0] = quads[0].color[1] = quads[0].color[2] = quads[0].color[3] = 1.0f;
        quads[1].tex = NULL;
        quads[1].x = (float)width * 0.5f; quads[1].y = (float)height * 0.5f;
        quads[1].w = (float)width * 0.5f; quads[1].h = (float)height * 0.5f;
        quads[1].u1 = quads[1].v1 = 1.0f;
        quads[1].color[0] = 0.1f; quads[1].color[1] = 0.9f; quads[1].color[2] = 0.2f; quads[1].color[3] = 1.0f;
        nquads = 2;
    }
    struct timespec t0, t1;
    double frame_max_ms = 0.0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int af = 0; af < anim_frames; af++) {
        struct timespec f0, f1;
        if (anim_frames > 1 && af > 0) clock_gettime(CLOCK_MONOTONIC, &f0);
        if (anim_file) {
            const float t = anim_time + (float)af * anim_dt;
            if (render_mesh_pose_animation(m, (uint32_t)anim_track, t, err, sizeof err) != 0) {
                fprintf(stderr, "render_test: %s\n", err);
                render_texture_destroy(e, tex2d);
                render_mesh_destroy(e, m);
                render_engine_destroy(e);
                return 1;
            }
        }
        if (render_mesh_has_cloth(m))
            render_mesh_cloth_step(m, (uint64_t)(af + 1));
        for (int fi = 0; fi < frames; fi++)
            if (render_frame_scene_quads(e, &inst, 1, mvp, light_dir, light, quads, nquads, err, sizeof err) != 0) {
                fprintf(stderr, "render_test: %s\n", err);
                render_texture_destroy(e, tex2d);
                render_mesh_destroy(e, m);
                render_engine_destroy(e);
                return 1;
            }
        if (anim_frames > 1 && af > 0) {
            clock_gettime(CLOCK_MONOTONIC, &f1);
            const double fm = ((double)(f1.tv_sec - f0.tv_sec) * 1000.0 +
                               (double)(f1.tv_nsec - f0.tv_nsec) / 1e6) / (double)frames;
            if (fm > frame_max_ms) frame_max_ms = fm;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double total_ms = ((double)(t1.tv_sec - t0.tv_sec) * 1000.0 +
                             (double)(t1.tv_nsec - t0.tv_nsec) / 1e6);
    if (!no_readback && render_engine_save_ppm(e, out, err, sizeof err) != 0) {
        fprintf(stderr, "render_test: %s\n", err);
        render_texture_destroy(e, tex2d);
        render_mesh_destroy(e, m);
        render_engine_destroy(e);
        return 1;
    }
    fprintf(stderr, "render_test: %dx%d, %d frames (%d anim), %.3f ms/frame, peor %.3f ms, %llu draw calls -> %s\n",
            width, height, frames * anim_frames, anim_frames,
            total_ms / (double)(frames * anim_frames),
            frame_max_ms > 0.0 ? frame_max_ms : total_ms / (double)(frames * anim_frames),
            (unsigned long long)render_engine_draw_calls(e), out);
    render_texture_destroy(e, tex2d);
    render_mesh_destroy(e, m);
    render_engine_destroy(e);
    return 0;
}

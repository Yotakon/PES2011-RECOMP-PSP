/* Lluvia, nieve y salpicaduras de PES 2011: la logica es la de kitserver11/src/clima.h (tomada de PES 2011
 * PS2: nieve 0x0017FC10/0x0017FF00, lluvia 0x00180760/0x00180D50), que el port dibuja antes de la ultima
 * lista de cada cuadro (la del marcador). Incluido desde ge.c.
 * PES11_CLIMA = lluvia | nieve | despejado fuerza el clima; sin ella manda el ajuste del juego. */
#include "clima_copo_tex.h"
#include "clima_salp_tex.h"

#define WX_SNOW_N 42
#define WX_RAIN_N 72
#define WX_MAX_N  72
#define WX_SPL_N  12
#define WX_SNOW_BOX_XZ  1600.0f
#define WX_SNOW_BOX_Y    900.0f
#define WX_SNOW_HALF_XZ  800.0f
#define WX_SNOW_HALF_Y   450.0f
#define WX_SNOW_LAYER   2200.0f
#define WX_BALL_GROUND  (-42.0f)

#define WX_ADDR_TYPE    0x08B6300Cu   /* tipo final: 0 despejado, 1 lluvia, 2 nieve */
#define WX_ADDR_MENU    0x08B536C3u   /* ajuste Clima del menu */
#define WX_ADDR_SCENE   0x08B0A9FCu
#define WX_ADDR_VIEW    0x08B02080u   /* matriz de vista */
#define WX_ADDR_VPROJ   0x08B02100u   /* vista x proyeccion en pixeles (centro 2048) */
#define WX_ADDR_BALL    0x08AEBF74u   /* puntero a la pelota */
#define WX_ADDR_RATE    0x08A2F5FCu   /* 30 o 60 */
#define WX_ADDR_WIND    0x08B63010u
#define WX_ADDR_SEASON  0x08B6301Cu   /* 0 verano, 1 invierno */
#define WX_SCENE_TRAINING 15u
#define WX_ADDR_TEMP    0x08B63004u   /* temperatura del partido (float, grados C) */
#define WX_ADDR_HUM     0x08B63008u   /* humedad del partido (float, %) */
#define WX_ADDR_RAIN    0x08B13A36u   /* marca de lluvia de la escena cargada */

static float   wx_sx[WX_SNOW_N], wx_sy[WX_SNOW_N], wx_sz[WX_SNOW_N];
static uint8_t wx_delay[WX_MAX_N];
static float   wx_wind_x[4], wx_wind_z[4];
static float   wxr_P[WX_RAIN_N][3];
static uint8_t wxr_gnd[WX_RAIN_N];
static float   wxr_A[3], wxr_B[3];
static int     wxr_init, wx_vis = WX_RAIN_N, wx_target = WX_RAIN_N, wx_cnt, wx_timer, wx_mode = 1;
static float   wx_step_acc;
static float   wx_vp_right[2];
static float   wx_cam[3], wx_fwd[3], wx_cam_off[3], wx_cam_off_prev[3];
static int     wx_have_off, wx_init, wx_kind, wx_match;
static uint32_t wx_rng = 0x2545F491u;
static float   spl_x[WX_SPL_N], spl_z[WX_SPL_N], spl_scale[WX_SPL_N], spl_life[WX_SPL_N];
static float   spl_vx[WX_SPL_N], spl_vz[WX_SPL_N];
static int     spl_gap, wx_ball_have;
static float   wx_ball_vy;

static uint32_t wx_rand(void) { wx_rng ^= wx_rng << 13; wx_rng ^= wx_rng >> 17; wx_rng ^= wx_rng << 5; return wx_rng; }
static float wx_frand(void) { return (float)(wx_rand() & 0xFFFFFFu) / 16777216.0f; }
static float wx_clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float wx_rdf(uint32_t a) { const uint32_t u = psp_read32(a); float f; memcpy(&f, &u, 4); return f; }
static int wx_forzado(void) {
    static int v = -2;
    if (v == -2) {
        const char *e = getenv("PES11_CLIMA");
        v = !e ? -1 : !strcmp(e, "lluvia") ? 1 : !strcmp(e, "nieve") ? 2 : !strcmp(e, "despejado") ? 0 : -1;
    }
    return v;
}
/* El clima del partido son los estados del juego, sin reglas del port: el tipo final (0x08B6300C: 1 lluvia,
 * 2 nieve) y, si esta en 0, la marca de lluvia con la que el juego carga la escena (0x08B13A36). La linea del
 * registro deja todos los estados a la vista, con la estacion, para cualquier modo de juego. */
static int wx_clima(void) {
    if (wx_forzado() >= 0) return wx_forzado();
    const int tipo = psp_read8(WX_ADDR_TYPE), marca = psp_read8(WX_ADDR_RAIN);
    const int c = tipo == 1 || tipo == 2 ? tipo : marca == 1 ? 1 : 0;
    static int antes = -1;
    const int invierno = psp_read8(WX_ADDR_SEASON) == 1;
    const int estado = tipo | marca << 8 | invierno << 16 | (int)psp_read8(WX_ADDR_MENU) << 24;
    if (estado != antes) {
        antes = estado;
        fprintf(stderr, "[clima] estado: tipo %d, marca de lluvia %d, %s, menu %d, %.1f C, humedad %.0f %% -> %s\n",
                tipo, marca, invierno ? "invierno" : "verano", psp_read8(WX_ADDR_MENU), wx_rdf(WX_ADDR_TEMP),
                wx_rdf(WX_ADDR_HUM), c == 2 ? "nieve" : c == 1 ? "lluvia" : "despejado");
    }
    return c;
}
/* PES 2011 PS2 copia al partido el clima de entrada que pide cada modo (sb a2,1(a0) en su funcion de
 * 0x002873C0); la de PSP (0x08915BD0) escribe cero en su lugar (0x08915C98, sb zero,1(a0)) y por eso siempre
 * sale despejado. Justo despues se restaura la copia de PS2; el calculo del juego hace el resto. */
void (*psp_site_clima_entrada)(void);
static void wx_entrada_hook(void) {
    const uint32_t ent = psp_cpu.r[PSP_REG_A1], sal = psp_cpu.r[PSP_REG_A0];
    psp_write8(sal + 1u, psp_read8(ent + 1u));
    fprintf(stderr, "[clima] entrada del juego: %d\n", psp_read8(ent + 1u));
}
/* PES11_CLIMA impone el tipo justo antes de que 0x08914A44 lo lea (lbu a1,1(a1)). */
void (*psp_site_clima_tipo)(void);
static void wx_tipo_hook(void) {
    mg_reset();                                          /* partido nuevo: sin marcas de barrida */
    if (wx_forzado() >= 0) psp_write8(psp_cpu.r[PSP_REG_A1] + 1u, (uint8_t)wx_forzado());
}

/* punto del mundo -> pixel de la pantalla PSP; devuelve w (<= 50: detras de la camara). */
static float wx_vp[16], wx_focal_px;
static float wx_project(const float *p, float *px, float *py) {
    float x = p[0] * wx_vp[0] + p[1] * wx_vp[4] + p[2] * wx_vp[8]  + wx_vp[12];
    float y = p[0] * wx_vp[1] + p[1] * wx_vp[5] + p[2] * wx_vp[9]  + wx_vp[13];
    float w = p[0] * wx_vp[3] + p[1] * wx_vp[7] + p[2] * wx_vp[11] + wx_vp[15];
    if (w <= 50.0f) { *px = 240.0f; *py = 136.0f; return w; }
    *px = x / w - 2048.0f + 240.0f;
    *py = y / w - 2048.0f + 136.0f;
    return w;
}
static void wx_read_cam(void) {
    float m[16];
    for (int i = 0; i < 16; i++) { m[i] = wx_rdf(WX_ADDR_VIEW + 4u * (uint32_t)i); wx_vp[i] = wx_rdf(WX_ADDR_VPROJ + 4u * (uint32_t)i); }
    for (int i = 0; i < 3; i++) {
        wx_cam[i] = -(m[12] * m[i * 4] + m[13] * m[i * 4 + 1] + m[14] * m[i * 4 + 2]);
        wx_fwd[i] = m[i * 4 + 2];
        wx_cam_off[i] = wx_cam[i] + WX_SNOW_LAYER * wx_fwd[i];
    }
    wx_vp_right[0] = m[0]; wx_vp_right[1] = m[8];
    /* pixeles por unidad a profundidad 1: columna y de la matriz sin la parte del centro */
    float s = 0.0f;
    for (int r = 0; r < 3; r++) { const float v = wx_vp[r * 4 + 1] - 2048.0f * wx_vp[r * 4 + 3]; s += v * v; }
    wx_focal_px = sqrtf(s);
}
static float wx_rate_scale(void) { return psp_read32(WX_ADDR_RATE) == 60u ? 0.5f : 1.0f; }
static int wx_ball_read(float *cur, float *prev) {
    const uint32_t a = psp_read32(WX_ADDR_BALL);
    if (a < 0x08800000u || a > 0x09FFFFC0u || (a & 3u)) return 0;
    for (int k = 0; k < 3; k++) {
        cur[k] = wx_rdf(a + 0x10u + 4u * (uint32_t)k); prev[k] = wx_rdf(a + 0x20u + 4u * (uint32_t)k);
        if (!(fabsf(cur[k]) < 100000.0f) || !(fabsf(prev[k]) < 100000.0f)) return 0;
    }
    return 1;
}
/* Rampa de intensidad de la lluvia de PS2 (0x00181370): 72 particulas visibles, una mas o una menos
 * cada 60 PASOS hacia el objetivo (0 o 72). Modo 1 (rand(3) != 0: 2 de cada 3 partidos): cada
 * 3600*(rand(2)+2) pasos el objetivo pasa de 72 a 0 o de 0 a 72; modo 0: constante.
 * Un paso es un paso de logica de PS2 (30 Hz): con el motor a 60 Hz se avanza una vez cada dos cuadros. */
static void wx_ramp_reset(void)
{
   wx_vis = WX_RAIN_N; wx_target = WX_RAIN_N; wx_cnt = 0; wx_timer = 0; wx_step_acc = 0.0f;
   wx_mode = (wx_rand() % 3u) ? 1 : 0;
}
static void wx_ramp_step(float dt)
{
   wx_step_acc += dt;
   while (wx_step_acc >= 1.0f) {
      wx_step_acc -= 1.0f;
      if (wx_mode == 1 && --wx_timer < 0) {
         wx_timer = 3600 * (int)(2u + (wx_rand() & 1u));
         wx_target = wx_vis ? 0 : WX_RAIN_N;
      }
      if (wx_vis != wx_target) {
         if (wx_cnt < 60) wx_cnt++;
         else { wx_cnt = 0; wx_vis += wx_target < wx_vis ? -1 : 1; }
      }
   }
}

/* Lluvia de PS2 (0x00180760 / 0x00180D50): las gotas viven en el MUNDO; cada paso avanzan (8,160,8)
 * y la cola esta en cabeza + (-9,-180,-9). Dos cajas siguen a la camara: A (mitad 4000,3800,4000) centrada en
 * camara + 7000*adelante y B (mitad 1500,1300,1500) en camara + 2000*adelante, con adelante.y recortado a <= 0.
 * Por gota y paso (rand(4) == 0 es 1 de cada 4):
 *   dentro de A y en el aire (y < 0): dentro de B avanza; fuera de B renace si rand(4) == 0, si no avanza;
 *   fuera de A o en el suelo: renace si rand(4) == 0; si no, en el aire avanza y en el suelo se queda en y = 0 (cola = cabeza).
 * Renacer: x, z al azar en B y arriba de B (y = B.y - 1300); rand(1) vale siempre 0, asi que la caja A nunca se usa para nacer. */
static const float WXR_HA[3] = { 4000.0f, 3800.0f, 4000.0f }, WXR_HB[3] = { 1500.0f, 1300.0f, 1500.0f };
static const float WXR_V[3] = { 8.0f, 160.0f, 8.0f }, WXR_T[3] = { -9.0f, -180.0f, -9.0f };
static int wxr_in_box(const float *p, const float *c, const float *h)
{
   int k;
   for (k = 0; k < 3; k++) { float d = p[k] - c[k]; if (d < 0.0f) d = -d; if (d > h[k]) return 0; }
   return 1;
}
static void wxr_respawn(int i)
{
   wxr_P[i][0] = wxr_B[0] + WXR_HB[0] * (2.0f * wx_frand() - 1.0f);
   wxr_P[i][2] = wxr_B[2] + WXR_HB[2] * (2.0f * wx_frand() - 1.0f);
   wxr_P[i][1] = wxr_B[1] - WXR_HB[1];
   wxr_gnd[i] = 0;
}
/* rand(4) == 0 por paso de PS2; con el motor a 60 Hz (dt = 0,5) se tira 1 de cada 8 por cuadro. */
static int wx_roll4(float dt) { return dt < 0.75f ? ((wx_rand() & 7u) == 0) : ((wx_rand() & 3u) == 0); }
static void wxr_frame_cam(void)
{
   float f[3];
   int k;
   f[0] = wx_fwd[0]; f[1] = wx_fwd[1] > 0.0f ? 0.0f : wx_fwd[1]; f[2] = wx_fwd[2];
   for (k = 0; k < 3; k++) { wxr_A[k] = wx_cam[k] + 7000.0f * f[k]; wxr_B[k] = wx_cam[k] + 2000.0f * f[k]; }
}
static void wxr_first(void)
{
   int i, k;
   for (i = 0; i < WX_RAIN_N; i++) {   /* 0x00180A60: A - 2*mitad + mitad*rand(2.0), tal cual el original */
      for (k = 0; k < 3; k++) wxr_P[i][k] = wxr_A[k] - 2.0f * WXR_HA[k] + WXR_HA[k] * 2.0f * wx_frand();
      wxr_gnd[i] = 0;
   }
}
static void wxr_step(float dt)
{
   int i, k;
   for (i = 0; i < WX_RAIN_N; i++) {
      float *p = wxr_P[i];
      int air = p[1] < 0.0f, roll = wx_roll4(dt), adv = 0;
      if (wxr_in_box(p, wxr_A, WXR_HA) && air) {
         if (wxr_in_box(p, wxr_B, WXR_HB) || !roll) adv = 1; else wxr_respawn(i);
      } else if (roll) wxr_respawn(i);
      else if (air) adv = 1;
      else { p[1] = 0.0f; wxr_gnd[i] = 1; }
      if (adv) { for (k = 0; k < 3; k++) p[k] += WXR_V[k] * dt; wxr_gnd[i] = 0; }
   }
}
static void wx_reset_particles(int snow)
{
   int i, k;
   for (i = 0; i < WX_MAX_N; i++) {
      wx_delay[i] = (uint8_t)(wx_rand() % 60u + 1u);
      if (i < WX_SNOW_N) {
         wx_sx[i] = wx_frand() * WX_SNOW_BOX_XZ;
         wx_sy[i] = wx_frand() * WX_SNOW_BOX_Y;
         wx_sz[i] = wx_frand() * WX_SNOW_BOX_XZ;
      }
   }
   for (k = 0; k < 4; k++) {
      wx_wind_x[k] = wx_frand() * 3.0f - 1.5f;
      wx_wind_z[k] = wx_frand() * 3.0f - 1.5f;
   }
   for (i = 0; i < WX_SPL_N; i++) spl_life[i] = 0.0f;
   spl_gap = 0; wx_ball_have = 0; wx_ball_vy = 0.0f;
   wx_have_off = 0;
   if (!snow) { wx_ramp_reset(); wxr_init = 0; }
   wx_init = 1; wx_kind = snow ? 2 : 1;

}

/* Movimiento de la nieve de PS2 (0x1845E0): viento por vector (i&3), caida 2,5 + (i&3) y
 * paralaje (offset_anterior - offset_nuevo) * (0,3; 0,6; 0,3) dentro de la caja 1600 x 900 x 1600. */
static void wx_snow_step(void)
{
   int i;
   float dx = 0.0f, dy = 0.0f, dz = 0.0f;
   if (wx_have_off) {
      dx = wx_cam_off_prev[0] - wx_cam_off[0];
      dy = wx_cam_off_prev[1] - wx_cam_off[1];
      dz = wx_cam_off_prev[2] - wx_cam_off[2];
      /* un corte de camara (> 3000 unidades) no arrastra los copos, como en el plugin de PES 6. */
      if (dx > 3000.0f || dx < -3000.0f || dy > 3000.0f || dy < -3000.0f || dz > 3000.0f || dz < -3000.0f)
         dx = dy = dz = 0.0f;
   }
   {
      float dt = wx_rate_scale();
      for (i = 0; i < WX_SNOW_N; i++) {
         if (wx_delay[i]) continue;
         wx_sx[i] += (dx * 0.3f + wx_wind_x[i & 3]) * dt;
         wx_sy[i] += (dy * 0.6f + 2.5f + (float)(i & 3)) * dt;
         wx_sz[i] += (dz * 0.3f + wx_wind_z[i & 3]) * dt;
      if (wx_sx[i] < 0.0f) wx_sx[i] += WX_SNOW_BOX_XZ;
      if (wx_sx[i] >= WX_SNOW_BOX_XZ) wx_sx[i] -= WX_SNOW_BOX_XZ;
         if (wx_sz[i] < 0.0f) wx_sz[i] += WX_SNOW_BOX_XZ;
         if (wx_sz[i] >= WX_SNOW_BOX_XZ) wx_sz[i] -= WX_SNOW_BOX_XZ;
         if (wx_sy[i] < 0.0f) wx_sy[i] += WX_SNOW_BOX_Y;
         if (wx_sy[i] >= WX_SNOW_BOX_Y) wx_sy[i] -= WX_SNOW_BOX_Y;
      }
   }
   for (i = 0; i < 3; i++) wx_cam_off_prev[i] = wx_cam_off[i];
   wx_have_off = 1;
}

static void wx_splash_spawn(float x, float z, float vx, float vz, float scale, int gap)
{
   int i, w = 0;
   for (i = 1; i < WX_SPL_N; i++) if (spl_life[i] < spl_life[w]) w = i;
   spl_x[w] = x; spl_z[w] = z; spl_vx[w] = vx; spl_vz[w] = vz;
   spl_scale[w] = scale; spl_life[w] = 1.0f; spl_gap = gap;
}

/* Regla de PS2 (0x186470 / disparo del balon): balon pegado al suelo y con desplazamiento horizontal;
 * escala = |(dx, 2dy, dz)| / 51, tope 1,8, se descarta por debajo de 0,3. El segundo caso (bote) usa
 * la inversion de la velocidad vertical (cae y sube) y el mismo tipo de salpicadura.
 * Medido en volcados de PES 2011 PSP (y negativa = arriba): el balon rueda con el centro en y = -33..-37, asi que
 * "pegado al suelo" es y > -42 (el umbral -28 de la primera version no se cumplia nunca) y el bote se detecta
 * con vy anterior > 1 (cayendo) y vy actual < -1 (subiendo), no al reves. */
#define WX_BALL_GROUND  (-42.0f)
static void wx_splash_trigger(float dt)
{
   float cur[3], prev[3], dx, dy, dz, sc = 0.0f;
   int bounce, gap = dt < 0.75f ? 4 : 2;
   if (spl_gap > 0) spl_gap--;
   if (!wx_match || !wx_ball_read(cur, prev)) { wx_ball_have = 0; return; }
   dx = cur[0] - prev[0]; dy = cur[1] - prev[1]; dz = cur[2] - prev[2];
   if (dt < 0.75f) { dx *= 2.0f; dy *= 2.0f; dz *= 2.0f; }   /* las reglas de PS2 son por paso de 30 Hz; con el parche de 60 FPS el desplazamiento por cuadro es la mitad */
   sc = __builtin_sqrtf(dx * dx + 4.0f * dy * dy + dz * dz) / 51.0f;
   if (sc >= 1.8f || 2.0f * dy >= 36.0f) sc = 1.8f;
   if (2.0f * dy < 12.0f) sc = 0.9f * sc - (12.0f - 2.0f * dy) / 15.0f;
   bounce = wx_ball_have && wx_ball_vy > 1.0f && dy < -1.0f && cur[1] > -70.0f;
   if (bounce) {
      sc = wx_clampf(sc, 0.3f, 1.5f);
      if (spl_gap == 0) wx_splash_spawn(cur[0], cur[2], dx, dz, sc, gap);
   } else if (spl_gap == 0 && cur[1] > WX_BALL_GROUND && (dx * dx + dz * dz) > 0.0f && sc >= 0.3f) {
      wx_splash_spawn(cur[0], cur[2], dx, dz, sc, gap);
   }
   wx_ball_vy = dy; wx_ball_have = 1;
}


/* Un cuadro de triangulos 2D: copos, gotas y salpicaduras, en ese orden. */
typedef struct { float x, y, u, v; uint32_t col; } wx_v;
#define WX_COPIAS 5             /* la gota y hasta 4 copias a los lados (pantalla 16:9) */
#define WX_MAXV (6 * WX_RAIN_N * WX_COPIAS + 18 * WX_SPL_N)
typedef struct { int n_copo, n_gota, n_salp; wx_v v[WX_MAXV]; } wx_cuadro;
static wx_cuadro wx_q[4];

static wx_v *wx_quad(wx_v *o, const float *x, const float *y, const float *u, const float *v, uint32_t col) {
    static const int ix[6] = { 0, 1, 2, 1, 3, 2 };
    for (int k = 0; k < 6; k++) { const int i = ix[k]; *o++ = (wx_v){ x[i], y[i], u[i], v[i], col }; }
    return o;
}

/* Como el port de PES 6: PS2 genera la lluvia para una imagen 4:3; en la de PSP, mas ancha, la misma caja
 * cercana se repite a los lados (simulacion, tamanos y densidad no cambian). off[] recibe los desplazamientos
 * x, z con los que dibujar la gota p: siempre ninguno, mas las copias que caen en las bandas laterales. */
static int wx_copias(const float *p, float off[WX_COPIAS][2]) {
    const float wide = (480.0f / 272.0f) / (4.0f / 3.0f), half = WXR_HB[0];
    off[0][0] = off[0][1] = 0.0f;
    int n = 1;
    float rx = wx_vp_right[0], rz = wx_vp_right[1];
    const float len = sqrtf(rx * rx + rz * rz);
    if (len <= 0.0f) return n;
    rx /= len; rz /= len;
    for (int a = -2; a <= 2 && n < WX_COPIAS; a++)
        for (int b = -2; b <= 2 && n < WX_COPIAS; b++) {
            if (!a && !b) continue;
            const float dx = (float)a * 2.0f * half, dz = (float)b * 2.0f * half;
            const float x = p[0] + dx - wxr_B[0], z = p[2] + dz - wxr_B[2];
            const float side = fabsf(x * rx + z * rz), ahead = fabsf(z * rx - x * rz);
            if (side <= half || side > half * wide || ahead > half) continue;
            off[n][0] = dx; off[n][1] = dz; n++;
        }
    return n;
}

static int wx_armar(wx_cuadro *q, int kind) {
    const int snow = kind == 2;
    const float dt = wx_rate_scale();
    const int leve = psp_read8(WX_ADDR_WIND) * 3 <= 30;
    wx_v *o = q->v;
    q->n_copo = q->n_gota = q->n_salp = 0;
    if (!wx_init || wx_kind != kind) wx_reset_particles(snow);
    wx_read_cam();
    if (snow) {
        const int n = leve ? 21 : WX_SNOW_N;
        wx_snow_step();
        for (int i = 0; i < n; i++) {
            float p[3], px, py;
            if (wx_delay[i]) { wx_delay[i]--; continue; }
            p[0] = wx_cam_off[0] - WX_SNOW_HALF_XZ + wx_sx[i];
            p[1] = wx_cam_off[1] - WX_SNOW_HALF_Y  + wx_sy[i];
            p[2] = wx_cam_off[2] - WX_SNOW_HALF_XZ + wx_sz[i];
            const float w = wx_project(p, &px, &py);
            if (w <= 50.0f) continue;
            const float h = 0.5f * (12.0f + 2.0f * (float)(i & 3)) * wx_focal_px / w;
            const float x[4] = { px - h, px + h, px - h, px + h }, y[4] = { py - h, py - h, py + h, py + h };
            static const float u[4] = { 0, 32, 0, 32 }, v[4] = { 0, 0, 32, 32 };
            o = wx_quad(o, x, y, u, v, 0xC8FFFFFFu);
        }
        q->n_copo = (int)(o - q->v);
    } else {
        wx_ramp_step(dt);
        int n = wx_vis;
        if (leve && n > 16) n = 16;
        float f[3] = { wx_fwd[0], wx_fwd[1] > 0.0f ? 0.0f : wx_fwd[1], wx_fwd[2] };
        for (int k = 0; k < 3; k++) { wxr_A[k] = wx_cam[k] + 7000.0f * f[k]; wxr_B[k] = wx_cam[k] + 2000.0f * f[k]; }
        if (!wxr_init) { wxr_first(); wxr_init = 1; } else wxr_step(dt);
        for (int i = 0; i < n; i++) {
            float t[3], px, py, qx, qy;
            if (wxr_gnd[i]) continue;
            float off[WX_COPIAS][2];
            const int nc = wx_copias(wxr_P[i], off);
            for (int k = 0; k < nc; k++) {
                const float c[3] = { wxr_P[i][0] + off[k][0], wxr_P[i][1], wxr_P[i][2] + off[k][1] };
                for (int e = 0; e < 3; e++) t[e] = c[e] + WXR_T[e];
                if (wx_project(c, &px, &py) <= 50.0f || wx_project(t, &qx, &qy) <= 50.0f) continue;
                /* trazo de 1 px entre la cabeza y la cola proyectadas */
                const float dx = qx - px, dy = qy - py, l = sqrtf(dx * dx + dy * dy);
                if (!(l > 0.5f && l < 400.0f)) continue;
                const float nx = -dy / l * 0.5f, ny = dx / l * 0.5f;
                const float x[4] = { px - nx, px + nx, qx - nx, qx + nx }, y[4] = { py - ny, py + ny, qy - ny, qy + ny };
                static const float z[4] = { 0, 0, 0, 0 };
                o = wx_quad(o, x, y, z, z, 0xA0DBDBDBu);
            }
        }
        q->n_gota = (int)(o - q->v);
        /* salpicaduras: estrella hexagonal de 0x18DBB0 */
        static const float hx[6] = { 0.0f, -0.8660254f, -0.8660254f, 0.0f, 0.8660254f, 0.8660254f };
        static const float hz[6] = { 1.0f, 0.5f, -0.5f, -1.0f, -0.5f, 0.5f };
        wx_v *const ini = o;
        for (int i = 0; i < WX_SPL_N; i++) if (spl_life[i] > 0.0f) { spl_life[i] -= 0.0614f * dt; if (spl_life[i] < 0.0f) spl_life[i] = 0.0f; }
        wx_splash_trigger(dt);
        for (int i = 0; i < WX_SPL_N; i++) {
            wx_v c[7];
            int ok = 1;
            if (spl_life[i] <= 0.0f) continue;
            int a = (int)(spl_life[i] * 230.0f); if (a > 255) a = 255;
            for (int k = 0; k < 7 && ok; k++) {
                float p[3] = { spl_x[i], 0.0f, spl_z[i] };
                if (k) {
                    const float r = wx_clampf(50.0f + spl_vx[i] * hx[k - 1] + spl_vz[i] * hz[k - 1], 0.0f, 100.0f) * spl_scale[i];
                    p[0] += hx[k - 1] * r; p[2] += hz[k - 1] * r;
                }
                c[k].u = k ? 32.0f + hx[k - 1] * 32.0f : 32.0f;
                c[k].v = k ? 16.0f + hz[k - 1] * 16.0f : 16.0f;
                c[k].col = (uint32_t)(k ? a / 3 : a) << 24 | 0x00F0F0F0u;
                ok = wx_project(p, &c[k].x, &c[k].y) > 50.0f;
            }
            if (ok) for (int k = 0; k < 6; k++) { *o++ = c[0]; *o++ = c[k + 1]; *o++ = c[(k + 1) % 6 + 1]; }
        }
        q->n_salp = (int)(o - ini);
    }
    return o != q->v;
}

/* Hilo de dibujo: los triangulos, mezclados por alfa sobre el buffer en curso y sin profundidad. */
static void wx_lote(const wx_v *v, int n, const uint32_t *tex, int tw, int th) {
    draw_ctx c;
    if (!n || !draw_setup(&c)) return;
    c.textured = tex != NULL;
    if (tex) {
        memset(&c.tex, 0, sizeof c.tex);
        c.tex.data = (const uint8_t *)tex;
        c.tex.w = c.tex.bufw = tw; c.tex.h = th; c.tex.fmt = 3;
        c.tex.clamp_u = c.tex.clamp_v = 1;
        c.nmip = 0;
    }
    for (int i = 0; i < n; i++) {
        svert *s = &g_verts[i];
        memset(s, 0, sizeof *s);
        s->x = v[i].x; s->y = v[i].y; s->iw = 1.0f; s->u = v[i].u; s->v = v[i].v; s->col = v[i].col; s->fog = 1.0f;
    }
    if (G.on) gl_draw(&c, 3, (uint32_t)n);
    else raster_parallel(&c, 3, (uint32_t)n);
}

static void wx_dibujar(uint64_t i, uint64_t b) {
    (void)b;
    const wx_cuadro *q = &wx_q[i];
    uint32_t cmd[256];
    if (G.on && CP.state > 0) cp_flush();
    memcpy(cmd, S.cmd, sizeof cmd);
    S.cmd[C_VTYPE] = 0x80011Eu;                       /* 2D (through) */
    S.cmd[C_CLEARMODE] = 0;
    S.cmd[C_TEXENABLE] = 0;
    S.cmd[C_BLENDENABLE] = 1; S.cmd[C_BLENDMODE] = 0x32;
    S.cmd[C_ZTESTENABLE] = 0; S.cmd[C_ZWRITEDISABLE] = 1;
    S.cmd[C_ATESTENABLE] = 0; S.cmd[C_FOGENABLE] = 0;
    S.cmd[0x22] = S.cmd[0x24] = S.cmd[0x27] = S.cmd[0x28] = 0;   /* recorte de color, plantilla, logica */
    S.cmd[C_MASKRGB] = S.cmd[C_MASKALPHA] = 0;
    S.cmd[C_SHADEMODE] = 1;
    S.cmd[C_TEXFUNC] = 0x100; S.cmd[C_TEXFILTER] = 0x101;
    S.cmd[C_SCISSOR1] = 0; S.cmd[C_SCISSOR2] = (271u << 10) | 479u;
    g_state_ver++;
    pull_cache_drop();
    wx_lote(q->v, q->n_copo, wx_flake_tex, 32, 32);
    wx_lote(q->v + q->n_copo, q->n_gota, NULL, 0, 0);
    wx_lote(q->v + q->n_copo + q->n_gota, q->n_salp, wx_splash_tex, 64, 32);
    memcpy(S.cmd, cmd, sizeof cmd);
    g_state_ver++;
    pull_cache_drop();
}

/* Hilo del juego, antes de encolar cada lista: la ultima del cuadro es el marcador y su numero varia, asi
 * que se dibuja antes de la que haga el minimo de los tres cuadros anteriores. */
static void wx_antes_de_lista(void) {
    static uint64_t frame = ~0ull;
    static int idx, prev[3], drawn, slot;
    const uint64_t f = psp_display_flips();
    if (f != frame) { prev[2] = prev[1]; prev[1] = prev[0]; prev[0] = idx; idx = 0; drawn = 0; frame = f; }
    idx++;
    const uint32_t scene = psp_read32(WX_ADDR_SCENE);
    if (scene != 9 && scene != 10 && scene != WX_SCENE_TRAINING && scene != 17) { wx_init = 0; wx_match = 0; return; }
    wx_match = scene == 9;
    int target = prev[0];
    for (int k = 1; k < 3; k++) if (prev[k] > 0 && prev[k] < target) target = prev[k];
    if (target < 2) target = 2;
    if (drawn || idx < target) return;
    const int kind = wx_clima();
    if (kind != 1 && kind != 2) return;
    drawn = 1;
    slot = (slot + 1) & 3;
    if (!wx_armar(&wx_q[slot], kind)) return;
    static int log;
    if (!log) { log = 1; fprintf(stderr, "[clima] %s, lista %d de %d\n", kind == 2 ? "nieve" : "lluvia", idx, prev[0]); }
    pes11_ge_post(wx_dibujar, (uint64_t)slot, 0);
}

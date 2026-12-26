# Optimizaciones de PES 6 Recomp que faltan en PES 2011 (25/12/2026)

Comparación contra `~/PES6-RECOMP-PSP` (commit `21087fc`). Lo que ya existe en
PES 2011: GE en hilo propio, VFPU inline en el emisor (incluidos `bvt/bvf` y
`vhtfm` con `w`), `tex_hash`/memo de textura, bandas paralelas del rasterizador
software, `PSP_GPU_XFORM`, `GPU_PULL`/compute de texturas, afinidad de hilos a
núcleos grandes, caché de pipelines sin `vkGetPipelineCacheData` en caliente y
sin dependencias de `debuggable` en el manifiesto.

## Faltan

- **`PSP_MEM_FAST`**: PES 6 lo activa en `runtime/desktop/CMakeLists.txt` y
  `runtime/android/CMakeLists.txt`. En PES 2011 el código está en `mem.h`/`mem.c`
  y `ge.c`, pero **ningún** build lo define (`tools/build.sh` y
  `runtime/android/CMakeLists.txt` no lo añaden), así que todos los accesos a RAM
  del juego pasan por funciones con comprobaciones. En PES 6 los accesos son
  máscara + suma en línea y la RAM es una reserva `mmap`.
- **Log de Android con búfer**: PES 6 usa búfer de 64 KB para `stderr` con
  `fflush` cada 5 s y limita `[slow]`; PES 2011 usa `_IOLBF` y además activa
  `PES11_AUDIO_LOG=1` (líneas por segundo, canal y watchdog). Con `/storage`
  lento (FUSE) cada línea es un `write` que bloquea el hilo del juego/GE.
- **Avisos de rendimiento ADPF**: PES 6 crea una sesión `APerformanceHint`
  (Android 13+, vía `dlsym`) con el hilo del juego y el del GE, informa cada
  cuadro y aplica el objetivo 60/30 fps; como respaldo puede usar espera activa
  (`psp_threadman_set_idle_spin`) tras tres ventanas lentas. PES 2011 no tiene
  `hint_open`/`hint_frame` ni ese respaldo.
- **Tope de resolución automática según la GPU**: PES 6 tiene
  `pes6_gpu_scale_cap(GL_RENDERER)` en `runtime/common/settings.c` (Adreno
  <610→1x, 610–649→2x, 650+→3x; Mali-G31/G51/G52→1x, G57 MC<4→2x, etc.) y lo
  aplica a `Auto` respetando la resolución manual. PES 2011 solo limita `Auto`
  por presupuesto de píxeles (`1440x816`) en `runtime/android/main.c`.

## Ya está en PES 2011

- GE en hilo aparte y presentación desde ese hilo.
- Emisor VFPU con registros resueltos y aritmética inline; corrección de
  `bvt/bvf/bvtl/bvfl` y de `vhtfm` (`emit.c`, `vfpu.c`).
- `tex_hash` una vez por dibujo, memo de textura y paleta por generación.
- Rasterizador software por bandas (`PES11_GE_THREADS`, aunque el predeterminado
  es el backend Vulkan).
- `PES11_GPU_XFORM` y decodificación de vértices/texturas en GPU (vertex pull y
  compute shader), no presente en PES 6.
- Afinidad de los hilos del juego y del GE a los núcleos grandes.
- Sin `vkGetPipelineCacheData` en el hilo del GE (ya en `ge_vk.c` de PES 2011).

# Estado (25/12/2026)

## EBOOT ULUS10553
- SHA-256 `0aa2997321e35c435095367df3563eb1f5f19149f80580c685552b7a12e8f6b6`
- Módulo `pes2010_psp`, entrada `0x08A37EF8`, gp `0x08B099E0`.
- 25.167 funciones emitidas, 302 importaciones de firmware.
- 4 instrucciones VFPU se emiten como trampa (detienen el programa si se ejecutan).

## Alcanzado
Arranca en escritorio y muestra la selección de idioma (probado 30 s, sin mando).

## Cómo está montado
- Overlays de `OVER.cpk`: `tools/overlays_cpk.py` los extrae y `tools/ovl_recomp.py` los recompila
  (28 con código). En PES 2011 los tamaños de la cabecera MWo3 cuentan desde `+0x40`.
- Puntos de entrada: `tools/seeds.py` (referencias desde overlays) y `tools/seeds_runtime.txt`
  (direcciones vistas solo al ejecutar).
- Gráficos: `runtime/common/ge.c` y `ge_vk.c`, tomados de la base upstream y sin las partes
  ligadas a la versión anterior (mods, P6M, rec, overlays y swap retirados).
- Mutex y LwMutex: solo caminos de éxito; un error sin verificar detiene el programa. La contención
  entre hilos no está probada y al liberar se despiertan todos (no respeta orden FIFO).

## Android (objetivo del port)
- `runtime/android/`: NativeActivity con GE en Vulkan (`runtime/common/ge_vk.c`, de la base upstream),
  botones táctiles y mando. ISO en `/sdcard/PES2011Recomp/PES2011.iso`; la app saca de ella el EBOOT
  (`iso_eboot.c` y `third_party/pspdecrypt`, GPL-3). El APK no lleva archivos del juego.
- Se compila con `tools/gen.sh` y `tools/android_build.sh` (`.github/workflows/apk.yml`; necesita el secreto `PRIVATE_REPO_TOKEN`).
  Sin probar todavía en un dispositivo real.

## Pantalla completa (25/12/2026)
- `runtime/common/camera.c` engancha `projection_update` (`0x08808CFC`): en las escenas de partido y
  entrenamiento (`0x08B0A9FC` = 9, 15 o 17) cambia temporalmente `SCREEN_W/H` (`0x08B01F54/58`) al
  ancho del cuadro (`pes_camera_set_wide`) y al alto de PS2 (384) si la cámara PS2 está activa, o a
  272 si es la de PSP. La función original rehace la proyección GE (`0x08B02180`: `P0 = 2f/ancho`,
  `P5 = -2f/alto`) y las matrices en píxeles (`0x08B02000`/`0x08B02100`, centro 2048); estas dos se
  escalan por `272/alto` para mantener indicadores y nombres en su sitio. La focal está en
  `0x08B01F40` y las escenas de menú siguen en 480x272.
- `runtime/common/ge_vk.c` tiene destinos del ancho máximo (`pes11_ge_gl_set_wide_max`) y un ancho
  actual (`pes11_ge_gl_set_wide`, aplicado en el hilo del GE). `ge.c` ensancha el viewport solo si la
  proyección tiene la forma del cuadro (`vp_xscale`), centra el 2D de 480 en el medio y estira solo
  el 2D que ocupa toda la pantalla. Sin `set_stretch`: la imagen no se deforma. El estirado se decide
  sobre el comando ya fusionado (el juego parte algunas capas en varias primitivas con el mismo
  estado) y se aplica a los vértices antes de subirlos a la GPU; así no se deforman mallas como los
  paneles de selección de uniforme.
- Android: "Pantalla completa" calcula el ancho del cuadro como el par más cercano a
  `272·anchoVentana/altoVentana` (`480..1024`); "Original (PSP)" mantiene 480x272. El ancho se
  actualiza al cambiar la ventana y se aplica también a `camera.c`. La resolución automática no
  supera el presupuesto de píxeles de 480x272 a 3x (`1440x816`): en un cuadro ancho de 1080p baja
  de 3x a 2x; las resoluciones manuales se respetan.
- Pruebas de escritorio sin ventana: `PES11_GPU=1` con `-DPES11_USE_VK -DPES11_VK_HEADLESS` (lavapipe)
  y `PES11_WIDE=<ancho>`; `PES2011_SHOTS` captura el cuadro ancho y `PES11_CAPTURE_FULL=1` la
  resolución interna. Comprobado en escritorio (Vulkan/lavapipe) a 604x272: menús (incluida la
  selección de uniforme) y secuencia 3D previa al partido (estadio, túnel y alineaciones) a todo el
  ancho sin deformarse. Falta probar el partido en juego y el dispositivo.
- Comparación A/B (Adreno 650 sin ventana, binario de escritorio -O0): Original 480 a 3x y pantalla
  completa 574 a 3x dieron el mismo número de flips, primitivas y draw calls en la escena pesada
  (segmento 18000→22000 vblancos: 92,3 s frente a 90,9 s; límite CPU del binario -O0, no sirve para
  medir relleno GPU). En el log del Adreno 610 las caídas a 30–37 fps coinciden con escenas de
  partido/entrada de ~276–390 draw calls y 3–5 mil primitivas por cuadro, con el modo 60 Hz activo:
  el +20 % de píxeles del cuadro ancho a 3x no explica por sí solo la caída. Para aislarlo falta el
  A/B en el dispositivo con `[graficos]` y la resolución real en el log.


## Avance 2026-12-25: mando nativo de PS2

- El EBOOT de PSP conserva el módulo de mando de PS2 (estado de 88 B por puerto en `0x08B09CE4`,
  procesado `0x08821B8C` = PS2 `0x00150240`, repetición `0x08AA9B04` = PS2 `0x003FEA20`), pero el
  adaptador `0x08A3891C` solo convierte 12 botones PSP y un stick, y genera L2/R2 con los extremos
  del nub. Detalle y direcciones en `docs/mando_ps2.md`.
- `runtime/common/ps2pad.c` sustituye `0x08A3891C` por la entrada nativa de PS2 (16 botones, dos
  sticks, presiones 0/255) y ajusta con hooks de sitio los dos umbrales que PSP cambió en el
  procesado: zona muerta 38 (PSP 65) y bit analógico >0x60 (PSP ≥129). Sin opción de menú.
- Mando táctil Android con botones PS2 (L1/L2/R1/R2, L3/R3, SELECT/START, cruceta y acciones) y dos
  sticks; mapeo físico de 16 botones con L2/R2 (teclas/ejes) y stick derecho. `mando.txt` de 12
  botones sigue siendo compatible. La tabla de reloj queda `{60,50}` como en PS2 y el mando se
  actualiza a 60 Hz.
- Host: compilado y probado con el arnés de escritorio (pendiente: prueba en partido/dispositivo).

## Avance 2026-12-25: latencia de audio

- El registro del dispositivo con la versión anterior mostraba los canales de audio con 5.5–10 k
  muestras en cola (125–225 ms), además del búfer de AAudio a 4 ráfagas; por eso la locución y los
  efectos llegaban tarde respecto al partido. No es que la lógica narre a 30 Hz: el hilo de sonido
  del juego se acompasa por `sceAudioOutputBlocking` a 44.1 kHz y el retraso estaba en el colchón
  del mezclador del host.
- `runtime/common/audio.c`: `PREBUFFER` baja de 6144 (139 ms) a **1536 muestras (35 ms)**; si un
  canal se queda seco, su colchón se duplica (hasta 6144) para absorber el tirón y se reinicia al
  reservar/cortar el canal (cambios de escena).
- `runtime/android/main.c`: el búfer de AAudio pasa de 4 a **2 ráfagas** y el arranque anota
  frecuencia, ráfaga y búfer en ms.
- Probado en host: `build/test_audio_latency` comprueba que un canal de 256 muestras no suena con
  1280 en cola y sí con 1536; el binario de escritorio arranca con el nuevo audio sin errores.
  Falta probar en partido/dispositivo.

## Avance 2026-12-25: decodificación en GPU (vértices y texturas)

- **Vertex pull (Vulkan 1.1)**: `ge_pull.vert` decodifica los vértices PSP en bruto (posición, UV,
  color, normal y pesos) y hace skinning, luces, niebla y proyección, como `ge.vert`. El CPU (`ge.c`
  `draw_prim` → `ge_vk.c` `gl_draw_pull`) ya no decodifica ni expande líneas de triángulos: copia los
  vértices usados con paso compacto (primer objetivo de morph) al buffer de vértices del cuadro y
  genera un índice `u32` por esquina (desplazamiento de byte relativo a la base del draw); las
  primitivas con el mismo estado se siguen fusionando en una sola llamada (no aumenta el número de
  draw calls). El bloque de transformación pasa a 1280 B y lleva los metadatos del formato; los push
  constants ocupan 128 B (base de los vértices en bruto). El pipeline de pull no declara atributos
  de vértice (`PROG_PULL`). El bloque de transformación se crea después de resolver la textura/estado
  y de un posible flush, evitando índices de bloque obsoletos en subidas de textura. Respaldo: ruta
  CPU completa (`PES11_GPU_PULL=0`, o si el rango no se puede copiar/validar).
- **Decodificación de texturas (swizzle/CLUT) en compute shader**: `ge_tex.comp` convierte la
  superficie PSP en bruto (formatos 0–8, incluido DXT1, swizzle 16 B y CLUT 4/8/16/32 bits) a RGBA8
  en el staging del cuadro; después se copia a la imagen Vulkan (una sola subida de staging para
  todos los niveles). El CPU ya no ejecuta `tex_fetch` por texel: copia la superficie y la paleta y,
  para conservar la optimización de opacidad (`GLX_OPAQUE`), comprueba solo el alfa en bruto por
  formato. `PES11_GPU_TEX=0` vuelve al bucle CPU (`vk_upload_mips`). El set 0 queda solo con la
  textura y el set 1 lleva el bloque de transformación (offset dinámico) y el buffer de vértices en
  bruto (SSBO); se eliminan las escrituras de descriptores por textura que repetían el UBO.
- **Vulkan 1.1**: la instancia sigue siendo `VK_API_VERSION_1_1`; los shaders se compilan con
  `--target-env=vulkan1.1` (SPIR-V 1.3) y el log muestra “Vulkan 1.1 (driver X.Y)”. No se usa
  ninguna característica ni extensión posterior a 1.1 (solo `VK_KHR_swapchain` además de la superficie).
- **Pruebas**: `llvmpipe` (API Vulkan 1.1, SPIR-V 1.3), 3000 vblancos: 8 subidas de textura por
  GPU, capturas 1500/3000 idénticas píxel a píxel a la ruta CPU. Adreno 650 sin ventana, 480x272,
  escala 1, 22000 vblancos con el mismo guardado/PAD: 6.401.853 primitivas por vertex pull
  (125.682.930 índices, 3.416.867.586 B de vértices en bruto) y 326 texturas decodificadas en GPU
  (0 subidas CPU); capturas en 3000, 6000, 9000, 12000, 15000, 18000 y 21000 idénticas a la ruta de
  texturas CPU; frente a `PES11_GPU_PULL=0`, todo idéntico salvo 2 píxeles con diferencia máxima 8
  en 15000. Coste con `PES11_SLOW_LOG`: en partido `[dibujo]` baja de ~26–27 a ~20 ms/cuadro
  (escenario 17,4→14,7 ms, jugadores 9,3→6,1 ms en el último tramo); `ge_cpu` acumulado baja de
  34,83 a 27,75 s (−20,4 %) y `ge_wait` de 27,49 a 20,39 s en 22000 vblancos. El tiempo total de la
  prueba headless no cambia (~199 vs 203 s; el binario de escritorio del juego va a `-O0` y el ritmo
  lo marca el hilo del juego). Falta probar en el dispositivo (Adreno 610) y en partido a escala 3.
- Capacidades del driver consultadas con `tools/vk_caps.c`: el Adreno 650 de esta sesión declara
  API 1.1 y 95 extensiones (descriptor indexing, extended/vertex-input dynamic state, push
  descriptor, timeline semaphore, synchronization2, buffer device address, scalar block layout,
  shader float16/int8, subgroup size control, etc.; todas con bits activos). Lista y ausencias en
  `docs/vulkan-capacidades.md`.

## Avance 2026-12-25: comentarios MSOUND (identificación y medición)

- **Contenido de los CPK de sonido**: `MSOUND.cpk` tiene 5388 entradas, todas voz
  (RIFF WAVE ATRAC3plus mono 44,1 kHz, bloque de 192 B, `fact` de 12 B) con 5,04 h en total
  (0,405 s mín, 2,00 s mediana, 14,99 s máx); `0SOUND.cpk` tiene 622 entradas estéreo (música,
  ambiente y público), 0 de voz, 7,54 h en total (mediana 30,5 s). Ambos son CRI CPK v7 con solo
  ITOC (`ItocOffset=2048`, `TocOffset=0`); los IDs de `MSOUND` van de 0 a 5387 sin huecos.
- **Herramientas**: `tools/msound_index.py` lista el índice TSV de cualquier CPK de sonido
  (`id offset size codec channels rate block samples first duration_s data_off data_size hash64`,
  hash FNV-1a 64 del RIFF completo) y `tools/msound_report.py` cruza el log del juego con ese
  índice y mide frases iniciadas, terminadas (`fin`), cortadas antes de `fin` (muestras y ms sin
  decodificar), solapes y, si están en el log, liberaciones de canal con cola, underruns y
  pérdidas del anillo. Detalle en `docs/comentarios_msound.md`.
- **Instrumentación**: `runtime/common/atrac.c` registra en `log.txt` `[voz] ev=inicio|fin|libera|reset`
  para cada clip de voz (mono 44,1 kHz/192) con hash, duración, muestras, resto, muestras
  decodificadas, llamadas y otras voces activas; `PES11_MSOUND_LOG=0` lo apaga.
  `runtime/common/audio.c` registra también la liberación de `Output2` con cola pendiente.
- **Prueba host** con `clip0.at3` (ID 0, hash `0701a1e0d27aadcb`, 215925 muestras, 4,896 s):
  decodificar 2 bloques y liberar da 1 frase cortada con 4807,6 ms sin decodificar; decodificar
  hasta `fin` da 106 llamadas, 0 muestras restantes y el informe la resuelve a ID 0.
- **Log antiguo del dispositivo (30 Hz)**: en partido solo `ch4` y `ch8` reciben muestras
  (220 416 por 5 s = 44,1 kHz; picos 24–45 % y 45–60 %), con 5,5–6,5 k muestras en cola
  (120–130 ms con el colchón de 6144) y underruns en `ch4`; `ch5`, `ch6` y `ch7` están
  reservados con 0 muestras. En el EBOOT recompilado, `sceAudioOutput2OutputBlocking` solo se
  llama desde el hilo `Mp3 Sound Thread` (`0x088D7934`), y `sceAudioOutputBlocking`/`PannedBlocking`
  desde el motor de ondas (`0x08A34xxx`–`0x08A36xxx`) en `ch4`–`ch7`.
- **Límite del host**: `runtime/desktop` no abre salida de audio (`pes11_audio_set_sink` solo se
  usa en Android), así que en host no hay anillo, cola, `cut_tail`, underruns ni WAV de mezcla;
  solo `[voz]` y las muestras que entrega el juego por canal. En Android `[voz]` y `[audio]`
  quedan en `log.txt` por defecto.
- **Captura de partido en host** (amistoso Austria–Austria, primeros ~60 s de juego, PAD de
  `tools/partido.sh` a 60 Hz): 8 frases MSOUND iniciadas, 7 terminadas completas (`dec = muestras`,
  `resto = 0`, 0 muestras sin decodificar) y 1 congelada por la pausa (sin `fin`); 0 solapes y
  0 pares con decodificación simultánea. IDs por hash: 4530, 4551, 4777, 4645, 379, 3545 y 3601
  (este último en streaming, resuelto con el hash de `fin`), más una de 9,31 s entre 2871 y 2873
  por resolver con `ev=carga`. Cada frase se decodifica a ritmo real (125 095 muestras en 2,819 s
  de juego), acompasada por `sceAudioOutputBlocking`; el `Release` del ATRA llega 0,03–1,35 s
  después de `fin`, sin pérdida. El PAD de `tools/partido.sh` está en vblancos de 30 Hz: con el
  reloj de 60 Hz se pasa por `PAD=...`.
- **Verificación en PPSSPPHeadless** (`tools/partido.sh original` con `PP_REALTIME=1 PP_LOG=d
  PP_DUMP_AUDIO=out.wav` y `tools/pp_atrac_report.py`), partido de 301 s emulados: 20 streams
  ATRAC, de ellos 14 voces MSOUND; 14/14 con `finish=1` y todas las muestras decodificadas, 0
  liberadas antes de acabar y 0 solapes entre voces (ids 4414, 4426, 4402, 4470, 4524, 4006, 4053,
  1621, 1520, 1164, 1549 y dos duraciones repetidas). El original se comporta igual que el recomp:
  las frases se decodifican enteras y una tras otra; las pistas estéreo de `0SOUND` son las que
  se cortan al cambiar de música/escena. Sin `--realtime` los hilos de audio de PPSSPP se
  desacoplan del reloj y el registro no sirve para medir cortes.
- **Registro del dispositivo (port v0.39, Adreno 610, 2278x1080, escala 3x, 105 s)** con
  `tools/msound_report.py`: 3 frases MSOUND en partido (IDs 4530, 1755 y 4081), 3/3 completas
  (`fin`, todas las muestras) y 0 solapes. Rendimiento por bloques de 15 s: 45,9 / 29,8 / 45,5 /
  31,7 / 51,0 / 27,6 fps (en partido 31,7 → 51,0 → 27,6); CPU juego/GE/espera GE: 13,4/2,9/0,1,
  8,7/15,9/14,9, 10,2/10,8/3,9 y 11,8/10,9/2,1 ms en los bloques lentos. Audio: 34 underruns
  reales, 350 ms de muestras sin rellenar (ch8 20 = 212 ms, ch4 8 = 98 ms, ch5 4 = 27 ms, ch6 2 =
  13 ms), con el colchón ya en 6144 (139 ms); en partido 6 (ch5 4, ch8 2). Los tramos a ~30 fps
  coinciden con los underruns: el juego entrega ~40,7 k muestras/s (< 44,1 k) y el anillo se vacía.
  El `release with` de ch8 (9504 frames = 215,5 ms) es el corte de la música al pasar a la película.
  Los bajones no vienen del camino MSOUND (3/3 frases intactas) sino del coste por cuadro (GE 10–16
  ms y juego 9–13 ms frente a 16,7 ms de presupuesto a 60 Hz) y del audio que deja de producirse a
  ritmo al caer los fps; subir más el colchón aumentaría la latencia.
- **Desglose de rendimiento del mismo log** (por bloques de 15 s; `[cpu]` es CPU por cuadro y
  `ms/imagen` la presentación en el hilo GE; los contadores `ge:` son acumulados y se restan):

  | t (s) | escena | fps | prims | draw calls | juego ms | GE ms | espera GE ms | present ms |
  |---:|---|---:|---:|---:|---:|---:|---:|---:|
  | 0–15 | logos/menú | 45,9 | 9 314 | 1 919 | 5,1 | 3,3 | 4,8 | 4,5 |
  | 15–30 | vídeo `PES2011.pmf` | 29,8 | 68 (no usa GE) | 68 | 13,4 | 2,9 | 0,1 | 3,8 |
  | 30–45 | menús | 45,5 | 123 794 | 22 674 | 9,8 | 3,1 | 2,2 | 3,4 |
  | 45–60 | previa | 31,7 | 847 989 | 49 579 | 8,7 | 15,9 | 14,9 | 13,0 |
  | 60–75 | partido | 51,0 | 1 749 123 | 190 781 | 10,2 | 10,8 | 3,9 | 3,8 |
  | 75–90 | partido | 27,6 | — | — | 11,8 | 10,9 | 2,1 | 4,4 |

  - El patrón es pérdida de vblank: cuando `juego + espera al GE` o el GE solo rozan los 16,7 ms,
    el cuadro se pasa del tick y duerme hasta el siguiente (33,4 ms = 30 fps), de ahí los tramos
    alternos de ~45–51 y ~28–31 fps. En el partido el tramo de 51 fps mueve 2 286 prims, 249
    draws y 19 246 vértices por cuadro con juego 10,2 ms y GE 10,8 ms; en el de 27,6 fps, juego
    11,8 ms y GE 10,9 ms con 36,2 ms por cuadro: el trabajo del guest (todos sus hilos en el
    hilo del juego) y el del GE, más la espera, dejan sin margen el tick.
  - El tramo del vídeo a 29,8 fps es decodificación en CPU (juego 13,4 ms; `swscaler` sin
    aceleración en el log); la previa a 31,7 fps es del GE (15,9 ms por cuadro con 1 781 prims,
    104 draws y 9 420 vértices; espera 14,9 ms y presentación 13,0 ms).
  - Bajar la escala de 3x (1440x816) reduce GPU y presentación (3,8–4,4 ms en partido y el pico de
    13 ms de la previa), pero no el coste CPU de preparar los draws del GE ni el del hilo del
    juego; para 60 fps estables hay que bajar el trabajo por cuadro de `juego` (10–12 ms) y del
    GE (10–16 ms) o el número de draws (249–346 por cuadro).
- **Segundo registro del dispositivo (port v0.40, 110 s)**: 6 frases MSOUND (5 completas: IDs
  4526, 1886, 1770, 4286 y 1614; la 6.ª, ID 1518 de 10,48 s, en curso con dos `ev=carga` al cortarse
  el log), 0 cortadas y 0 solapes. Rendimiento: 47,3 / 37,8 / 34,7 / **51,6 / 54,7 / 55,6** / 45,3
  fps por bloques de 15 s (el partido sube de 31,7–51,0 a 51,6–55,6 fps frente a v0.39; CPU en el
  partido: juego 9,9–12,6 ms, GE 8,3–10,5 ms, espera 1,0–3,5 ms). Siguen lentos el vídeo (37,8 fps,
  juego 12,2 ms) y la previa (34,7 fps, GE 11,6 ms, espera 10,4 ms, presentación 8,4 ms) y el
  tramo final (45,3 fps, juego 12,6 ms). Underruns: 33 (ch8 14 = 135 ms, ch4 11 = 106 ms, ch5 6 =
  60 ms, ch6 2 = 10 ms), 24 antes del partido (t=15–45, vídeo/menús) y 8 en partido; el margen del
  partido es corto (11,7–11,9 ms de juego + 8,3–8,4 de GE + 1,0–1,3 de espera). A t=104–106 s la
  mezcla supera el fondo de escala (pico 150 %) y el limitador comprime el 100 % de las muestras
  ~2 s (ch5 al 100 %, ch8 al 86 %), sin clipping duro (`over full scale 0`).
- **Optimización de rendimiento: afinidad a los núcleos grandes**: `runtime/android/main.c`
  fija el hilo del juego (y los que crea después, entre ellos el del GE) a los núcleos grandes del
  SoC al arrancar, leyendo `cpu_capacity` (o `cpufreq/cpuinfo_max_freq` si no existe) e incluyendo
  los que están dentro del 75 % del máximo; si no hay diferencia de núcleos o no se puede leer, no
  toca nada. En este Retroid (8 núcleos: 0–3 con capacidad 351, 4–6 con 871, 7 con 1024) la máscara
  resultante es 4–7. El `[cpu]` del vigilante anota además el núcleo del juego (`juego en cpu N`).
  Las pruebas de `yuv2rgb` NEON para el vídeo se descartaron: swscale de FFmpeg ya usa NEON en
  aarch64 (0,19 ms por cuadro 480x272 frente a 0,33 ms del conversor propio). Falta medir el efecto
  de la afinidad en el dispositivo.

## Avance 2026-12-25: subidas y draws unificados, menos esperas de GPU

- **Subida de texturas unificada**: `vk_tex_prepare` (imagen y sets), `vk_tex_barrier_in/out` y
  `vk_tex_copy_levels` son comunes a la subida CPU (`vk_upload_mips`, respaldo) y a la decodificación
  GPU (`vk_upload_mips_gpu`, compute). El command buffer de subidas deja de enviarse en un submit
  aparte: `gl_flush` cierra ambos y hace **un solo `vkQueueSubmit`** por cuadro (subidas antes que
  draws); el fence y `vk_up_wait` solo quedan para reciclar el anillo de staging a mitad de cuadro
  o una textura enorme.
- **Menos esperas de GPU en el camino normal**: se quitó `vkQueueWaitIdle` al crecer el buffer de
  vértices en el primer flush del cuadro (el fence del slot ya lo garantiza) y al reciclar el staging
  una vez esperado su fence de subida; en el wrap del tirón se mantiene solo si hay un flush anterior
  del mismo cuadro en vuelo. El informe del GE añade la línea `ge gpu waits: fence_frame ...,
  fence_up ..., idle ..., submits ...` para medir cada espera.
- **Commit y opacidad unificados**: `gl_cmd_push` y `gl_settle_opaque` son un solo camino para los
  draws decodificados por CPU y por vertex pull (el pull pasa `vopaque` sin recorrer vértices).
- **Pruebas**: llvmpipe, 3000 vblancos: capturas 1500/3000 idénticas píxel a píxel; 590 submits,
  9 con subidas, 0 submits de subida solos, 0 ms de espera de fence/up. Adreno 650 sin ventana,
  480x272, escala 1, 22000 vblancos: mismas 6.953.483 primitivas/661.751 draws, 6.400.853 por pull
  y 326 texturas GPU; capturas 3000–21000 idénticas a la pasada anterior; informe de esperas:
  `fence_frame 0,0 ms (3), fence_up 12,6 ms (1), idle 24,1 ms (1427), submits 4779 (47 con subidas,
  1 de subida sola)` (los 1427 idle son wraps de staging/vértices del modo headless, que no reinicia
  el slot como Android). Pasada única: 190,7 s, `ge_cpu` 24,58 s, `ge_wait` 21,63 s (frente a
  202,6/27,75/20,39 s de la pasada previa; puede incluir variación del dispositivo). Falta probar
  en el dispositivo (Adreno 610).

## Avance 2026-12-25: índices UINT16 en vertex pull y arreglo del banco headless

- **Índices UINT16/UINT32 por comando**: `gl_draw_pull` guarda los índices (desplazamientos de byte
  al slice en bruto) en `g_idx16` si el rango del comando cabe en 64 KiB y en `g_idx32` si no;
  la fusión con el comando anterior solo se hace si el índice combinado sigue cabiendo en su tipo
  (si un grupo u16 alcanza 64 KiB se abre otro comando; +2,2 % de draws en la prueba). Los nuevos
  comandos u16 empiezan en índice par (offset de binding alineado a 4 B); `vkCmdDrawIndexed` usa
  `firstIndex` con el binding fijo por flush. `PES11_PULL_U16=0` fuerza UINT32 para A/B y
  `PES11_PULL_CHECK=1` valida rangos de índices antes de enviar.
- **Camino sin índice directo**: las primitivas no indexadas (listas, tiras y abanicos) ya no
  rellenan el array temporal `g_corners` ni calculan mínimo/máximo: el rango es 0..n-1 y los
  índices se escriben directamente en el orden de triángulos canónico; solo las indexadas pasan
  por `g_corners`.
- **Fuga del banco headless corregida** (importante para las pruebas): en `PES11_VK_HEADLESS`,
  `pes11_ge_gl_present` hacía `vkQueueWaitIdle` pero no marcaba `f->ready = 0`; al reutilizar un
  slot no se reiniciaban su command pool ni `dcb_n`, así que se acumulaban command buffers hasta
  que `vulkan.adreno.so` caía con SIGSEGV cerca del vblanco 21970 en pruebas largas. Android ya
  pone `ready=0` en `pes11_vk_swap`. Con el arreglo la prueba completa de 22000 vblancos pasa a
  ~97 s (antes 190–202 s con la fuga) y las esperas `idle` bajan de 1427 a 40; por tanto el salto
  de tiempo de esa prueba es del banco, no del puerto Android.
- **Pruebas**: Adreno 650 sin ventana, 480x272, escala 1, 22000 vblancos: 6.953.483 primitivas,
  6.400.853 por pull, 125.682.930 índices todos UINT16 (0 UINT32), 326 texturas GPU; capturas
  3000–21000 idénticas píxel a píxel a la pasada anterior; `PES11_PULL_CHECK=1` recorrió la pasada
  sin errores. A/B con el mismo banco ya corregido (`PES11_PULL_U16=0`): UINT16 96,87 s,
  `proc_cpu` 94,26 s, `ge_cpu` 31,41 s, `ge_wait` 23,48 s y 676.331 draws; UINT32 98,24 s,
  95,44 s, 31,47 s, 23,55 s y 661.751 draws; `[dibujo]` del último tramo 6,1+14,0 ms frente a
  6,0+13,6 ms (el +2,2 % de draws compensa parte del ahorro de ancho de banda; la mejora total es
  pequeña, ~1,4 % en pared). Llvmpipe 3000 vblancos con capturas idénticas. Falta medir en el
  dispositivo (Adreno 610).

## Avance 2026-12-25: menos trabajo por primitiva en vertex pull

- **Copia de vértices**: en primitivas sin índice y sin morph los vértices son contiguos y se copian
  con un solo `memcpy` (antes un `memcpy` por vértice); en el resto se usan copias fijas en línea
  para los tamaños comunes (8–64 B) y el escaneo de alfa de `gl_settle_opaque` se hace durante la
  misma copia, y solo si el estado (blend/atest/textura) lo necesita.
- **Relleno de índices**: bucles especializados `UINT16`/`UINT32` con base relativa precalculada,
  sin la rama por índice ni la resta por esquina; las primitivas no indexadas siguen sin pasar por
  `g_corners`. `gl_texture` tiene memo de una textura (evita hash/probing si se repite la misma
  textura y contenido); se eliminó `mx[16]` sin uso de `gl_state` (64 B menos por `memset`/copia/
  `memcmp` de estado); `xf_block_new` solo pone a cero las luces/niebla que no se escriben en vez
  de 108 floats por primitiva.
- **Pruebas**: Adreno 650 sin ventana, 480x272, escala 1, 22000 vblancos: mismas 6.953.483
  primitivas, 676.331 draws, 6.400.853 por pull, 125.682.930 índices UINT16 y 326 texturas GPU;
  capturas 3000–21000 idénticas píxel a píxel. Frente a la pasada anterior (mismo banco corregido):
  85,22 s frente a 96,87 s (−12,0 %), `proc_cpu` 78,83 frente a 94,26 s (−16,4 %), `ge_cpu` 22,94
  frente a 31,41 s (−27,0 %) y `ge_wait` 18,38 frente a 23,48 s; en el último bloque de partido
  `[dibujo]` baja a 4,8+10,8 ms frente a 6,1+14,0 ms. Falta probar en el Adreno 610 y confirmar los
  fps del dispositivo con el APK nuevo.

## Avance 2026-12-26: modo High LOD (de PES-PSP)

- En la rama `PES2011PSP` de PES-PSP (kitserver11, `EBOOT_Ultimate.BIN`) el modo High LOD es un
  parche de datos del EBOOT: la tabla de 6 punteros de nivel de detalle en `0x08AD67A0` (seguida
  del float `0x3D656042`) pasa de `0884F140 0884EFD0 0884EE60 0884ED0C 0884EBC8 0884EA84` a las
  6 entradas en `0x0884F140` (`tools/patch_camara_pes2011.py --lod`). Con eso todos los jugadores
  usan siempre la malla y la piel 256x128 (comprobado en `kitserver11/HALLAZGOS.md`: todos los PRIM
  de cuerpo con la textura de LOD alto).
- `runtime/common/highlod.c` aplica ese parche en la memoria del EBOOT al arrancar, después de
  `pes2011_boot` (en Android y en escritorio, junto a `mode60` y `ps2pad`). Antes de tocar nada
  comprueba que la tabla sea la del EBOOT original (md5 `c10b048b923d95a5ef9c0b90116cd400`) o que ya
  esté aplicada; si es otra, avisa y no la modifica. En el log deja
  `[highlod] activo: 6/6 entradas de 0x08AD67A0 al LOD alto (0x0884F140)`.
- Pruebas en host: `build/test_highlod` con el `ULUS10553_EBOOT.BIN` real (segmentos ELF cargados
  en la memoria emulada) lee la tabla original, la deja en 6/6 `0x0884F140`, la segunda llamada la
  reconoce y con una entrada ajena avisa y no toca nada; el binario de escritorio arranca con
  `[highlod] activo` seguido de `[mando]` y llega al `SIGALRM` sin errores. Falta probarlo en
  partido/dispositivo.

## Avance 2026-12-26: caché de pipelines, tirones y audio

- **Caché de pipelines Vulkan** (`runtime/common/ge_vk.c`): un solo `G.pcache` por ejecución,
  creado con `vkCreatePipelineCache` y usado por pipelines gráficos, overlay y compute (estos dos
  conservan sus campos/tablas propios). Archivo en almacenamiento interno
  `cache/pipeline_cache.bin.<hash>` con hash FNV de los seis shaders SPIR-V y la versión del
  formato de `vk_key`; se lee en el hilo principal al arrancar (`pes11_vk_set_cache`, antes de
  lanzar el hilo del juego) y nunca se llama a `vkGetPipelineCacheData` en el hilo GE. La lista
  `.keys` se escribe en un hilo aparte (`vk_keys_thread`) y `vk_warm_thread` compila en segundo
  plano los estados de sesiones anteriores para que no aparezcan en frío en mitad del partido.
- **Telemetría de tirones** (`runtime/android/main.c` y `ge_vk.c`): cada 5 s `[fps]` con peor
  cuadro, hitches >50 ms, % del hilo GE, espera por cuadro y RSS; `[slow]` por cuadro con fases
  (juego, espera GE, GE) limitado a 12 líneas por ventana (`PES11_SLOW_MS`, 40 ms por defecto);
  `[load]` con texturas/pipelines y ms; `[vb]` con vueltas/crecimientos del anillo de vértices;
  `[audio] cortes` cada 5 s; `[audio] xruns` con `AAudioStream_getXRunCount`. La sonda de audio
  imprime «sin mezcla» en vez del centinela `4294967295` cuando no hay canales activos.
- **Audio**: `pes11_audio_boost` expuesto y aplicado al iniciar o recuperar un stream (también
  tras un underrun, `need = cushion`), nunca corta una música activa; en PES 2011 la música de
  selección de uniforme sigue sonando y es el propio juego el que la termina en la pantalla de
  carga antes de entrar al partido. Se llama en cuadros lentos/hitches (>40 ms / >50 ms) y al
  entrar a escena de partido. No se añadió ningún `cut` por cambio de escena.
- **Prueba headless CI**: run `51893163484` (`d8efc32`, 3m31s) OK con `highlod` incluido en el
  workflow (corrige el enlace de `pes11_highlod_enable` que faltaba en `headless.yml`):
  `llvmpipe (LLVM 20.1.2, 256 bits), Vulkan 1.1`, `[highlod] activo`,
  `ge_vk: pipeline cache on (0 bytes loaded)`, 86.594 primitivas en 3.800 draw calls, 3.000
  vblancos en 1,646 s (`proc_cpu` 4,304 s, `ge_cpu` 0,108 s, `ge_wait` 0,026 s). El APK arm64
  v0.44-alfa compiló en CI (run `51893163398`). Falta probar en dispositivo el efecto de la
  caché/warm-up, los tirones, los underruns y que la música de selección de uniforme no se corte.

## Avance 2026-12-26: through/2D en vertex pull, topologías nativas y reutilización del estado de dibujo

- **Through/2D por vertex pull** (`ge_pull.vert`, `gl_draw_pull`): el bit `through` del `VTYPE` y el
  modo 0 del bloque hacen que el shader dé por buenas las coordenadas de pantalla y las UV en
  téxeles, sin transformación, piel, luces ni niebla (igual que la ruta CPU de 2D). El 2D ancho
  (`G.wide > 480`, que estira paneles) sigue por la ruta CPU; el resto de 2D/menús/marcador se
  decodifica ya en GPU. En la pasada de 22000 vblancos eso pasa ~256.000 primitivas más al pull.
- **Topologías nativas para tiras y abanicos** (`ge_vk.c`): las tiras (`type 4`) y abanicos
  (`type 5`) van como `TRIANGLE_STRIP`/`TRIANGLE_FAN` con el orden de vértices tal cual; ya no se
  expanden en triángulos en la CPU (n índices en vez de 3·(n-2)). Al fusionar primitivas del
  mismo estado se inserta el índice de reinicio (`0xFFFF` con UINT16 —el pull solo elige UINT16 si
  el desplazamiento máximo es ≤ 65534— o `0xFFFFFFFF` con UINT32), con `primitiveRestartEnable`.
  Con sombreado plano se conserva la expansión antigua en lista porque el provoker `flat` de la
  lista no es el de la tira; el sombreado normal del partido sí usa la topología nativa. Culling y
  winding se validaron en el banco sintético (tira no-through con culling) y en las capturas.
- **Reutilización exacta del estado entre PRIM consecutivas** (`ge.c`, `ge_vk.c`): en una lista, ~10
  PRIM seguidas comparten estado GE (el log de `draws` lo refleja). `g_state_ver` sube solo cuando
  un registro `S.cmd` o una matriz cambia de valor de verdad (comparación antes de escribir), y
  junto a `clut_gen`, `tex_epoch`, `flush_seq`, `G.tick`, ancho/escala/tipo y el destino válido
  decide si la primitiva puede reutilizar el `draw_ctx`, `vformat`, estado `vsh` y bloque de
  transformación de la anterior. No guarda fotogramas, píxeles ni texturas: se invalida en cada
  lista (`tex_epoch`), flush, cambio de destino o cualquier cambio real de registro/matriz. Guarda
  el estado ya resuelto para `vopaque=0/1` y, si la primitiva anterior dejó el mismo comando y
  variante, fusiona sin `memcmp`; el resto de primitivas sigue haciendo la ruta normal. En la
  pasada de 22000 vblancos: 6.184.655 aciertos frente a 773.959 frescas (88,9 %).
- **Copia e índices**: con `morph == 1` los vértices son contiguos también cuando la primitiva es
  indexada, así que se copian con un solo `memcpy` (antes iban vértice a vértice); los morfos
  siguen con la copia compacta por vértice. El pull indexado usa un bucle u16 cerrado y el relleno
  de índices evita multiplicar cuando no hay lista de esquinas. Contadores nuevos en el informe:
  `ge gpu pull2` (indexadas, morph1, morph-muchos) y aciertos/frescas en `ge gpu pull`.
- **Herramientas locales**: `tools/split_funcs.py` divide `build/gen/pes2011_funcs.c` (90 MB, un
  solo TU) por funciones en trozos con la tabla de despacho aparte; `tools/build_vk_headless.sh`
  compila shaders Vulkan 1.1, trozos y overlays en caché `build/vkobj` (con `--gen-only`,
  `--force-gen`, `--jobs`, `--parts`, `--obj`, `--out`, `--no-pin`, `--help`) con nice 19 y
  `taskset -c 0-3`. La compilación local de las 98 fuentes recompiladas bajó a ~13 min en los
  núcleos pequeños; reconstruir sólo el runtime es cuestión de segundos.
- **Pruebas sintéticas (llvmpipe, Vulkan 1.1)**: un mismo cuadro con tiras planas y Gouraud, dos
  tiras fusionadas con reinicio, abanico, lista, textura, cambio de estado, tira no-through con
  culling, traslación por matriz e índice u16; `PES11_GPU_PULL=1` frente a `0` y UINT16 frente a
  UINT32 idénticos salvo 3 píxeles con diferencia máxima 1 en un borde interior de tira indexada
  (redondeo de interpolación de llvmpipe); `PES11_PULL_CHECK=1` sin errores.
- **A/B real en Adreno 650** (sin ventana, 480x272, escala 1, 22000 vblancos, mismo guardado/PAD,
  tareas en 0-3, nice 19, `PES11_SLOW_LOG=1`): base = `50eebb4` (HEAD con High LOD/caché de
  pipelines) y nuestra pasada, mismo estado de juego. Ambas: 7.254.919 primitivas; base 725.735
  draws, 6.702.289 por pull, 138.113.406 índices, 3.641.241.938 B de vértices; nuestra 737.842
  draws (+1,7 % por separar tiras/abanicos), 6.958.614 por pull, **67.937.558 índices (−50,8 %)**,
  3.663.427.682 B. Base: `ge_cpu` 27,013 s, `proc_cpu` 77,744 s, `ge_wait` 21,604 s, pared 84,160 s;
  última ventana de partido `[dibujo]` jugadores 5,0 ms + escenario 11,9 ms = 16,9 ms. Nuestra:
  `ge_cpu` **18,224 s (−32,5 %)**, `proc_cpu` 71,284 s (−8,3 %), `ge_wait` 13,715 s (−36,5 %),
  pared 79,366 s (−5,7 %); última ventana 3,0 + 6,6 = **9,6 ms (−43 %)**. Capturas en 3000–21000:
  **7/7 idénticas píxel a píxel** (máx. 0, 0 píxeles distintos). Desglose interno medido con
  contador de ciclos: copia de vértices ~2,4 ms/cuadro (el mayor coste restante), índice/preparación
  ~2,2 ms, estado fresco ~2 ms; el `morph` era 1 en el 100 % de las primitivas y el 86 % eran
  indexadas. Falta probar en el Adreno 610 y medir con el APK; el pull de sprites `type 6` sigue
  en la ruta CPU.

## Avance 2026-12-26: fuera la espera activa automática del planificador (temperatura)

- **Revisión de PES 6**: en `PES6-RECOMP-PSP`, `runtime/android/main.c` dejó la espera activa
  (`psp_threadman_set_idle_spin`) solo para `PES6_SPIN=1`; el comentario del propio código dice que
  «la espera activa entre cuadros calienta más el teléfono de lo que ayuda». Antes entraba sola en
  partidos a 60 Hz o por respaldo; `docs/32-optimizacion.md` §13 lo cuantifica: el busy-wait dejaba
  un núcleo a plena frecuencia todo el partido (46 °C con CPU al 22 %, mismo calor con OpenGL,
  Vulkan o sin High LOD), y `docs/43-vulkan.md` ya había quitado la espera al vsync con present
  `MAILBOX` (en PES 2011 el present por defecto también es `MAILBOX`/`IMMEDIATE`, `PES11_VK_PRESENT=fifo`
  vuelve a FIFO). Quedaba en PES 2011 la activación automática de la espera activa.
- **Cambio en PES 2011** (`runtime/android/main.c`, `hint_frame`): se elimina `g_spin_auto` y su
  disparo tras tres ventanas de 5 s por debajo de 57 fps; `spin = in_match() && spin_env == 1`, de
  modo que la espera activa solo se enciende con `PES11_SPIN=1` (y se apaga en el resto, incluido
  por defecto). ADPF (`APerformanceHint`) sigue informando el trabajo por cuadro y el modo `MAILBOX`
  no cambia; `docs/estado.md` no tenía aún medición de temperatura del dispositivo tras este cambio.
- Falta comprobar en el Adreno 610/650 con el APK: temperatura y `[fps]` sin `PES11_SPIN` frente a
  `PES11_SPIN=1`, y confirmar que no reaparecen underruns de audio al desaparecer el núcleo ocupado.

## Bajón de 5 cuadros en v0.46 (Adreno 650, 3x, High LOD)

- **Log**: Adreno 650, Vulkan 1.1, formato original 3x (1440x816), present `MAILBOX`, `[highlod]`
  activo, `[hint] performance hint session refused (threads 30846 30857)`. Estable a 59,7–59,9 fps
  hasta t≈110,7 s; entonces 5 cuadros seguidos de 51,2 / 78,9 / 56,7 / 66,8 / 66,8 ms:
  `juego` 2,9–3,2 ms, `GE` 2,8–3,4 ms y `espera GE` 46,4 / 69,8 / 8,8 / 48,9 / 60,1 ms; la ventana
  siguiente da 57,1 fps (5 >50 ms) y el log termina en t=116,9 s sin más avisos.
- **No es coste de CPU de juego ni del GE**: ambos hilos consumen ~3 ms en cada uno de esos cuadros
  (el GE al 19–24 % en la ventana) y el hilo del juego se pasa casi todo el resto dentro de
  `ge_drain` esperando al hilo del GE; éste no ejecuta CPU, está bloqueado en espera de pared. En
  la ventana del bajón no hay cargas (`[load] 1 texturas 0 ms, 0 pipelines`), ni vueltas ni
  crecimientos del anillo de vértices, ni pipelines nuevos. Hasta t≈105 s las esperas acumuladas
  eran pequeñas: `fence_frame` 62,8 ms en 6016 cuadros, `idle` 10,7 ms en 143 y `fence_up` 17,2 ms
  en 2. Alrededor coinciden underruns de audio (17 → 22) y el fin de una voz.
- **Instrumentación añadida** (`runtime/common/ge_vk.c`, `ge.h`, `runtime/android/main.c`): tiempos
  de las esperas Vulkan en el hilo del GE —`fence_frame`, `fence_up`, `idle`, `acquire` de imagen,
  `vkQueuePresentKHR`, `vkQueueSubmit`, `gl_flush` y `vk_present_picture`— expuestos por
  `pes11_vk_wait_stats`; `[slow]` añade sus incrementos por cuadro (`vk flush … pic … fence … acq …
  pres … submit …`) y `ge gpu waits` los totales con sus recuentos. Sin cambiar el comportamiento;
  falta reproducir el bajón con esta versión para distinguir espera de GPU (`fence`), de compositor
  (`acq`/`pres`) o de otro bloqueo del hilo del GE.

## Avance 2026-12-26: mejoras portables de Android (env.txt, AAudio, perfilado)

- **Perfilado/pantalla**: la APK queda no depurable y con `<profileable android:shell="true"/>` para
  ART/simpleperf; el refresco de 60 Hz sigue siendo el modo 0 nativo de `mode60.c`, tomado de PS2
  (no se usa `ANativeWindow_setFrameRate`).
- **Audio**: AAudio pide la ruta mmap (`AAudioStreamBuilder_setMMapPolicy`, por `dlsym`,
  `PES11_AUDIO_MMAP=0` la apaga) y el número de ráfagas en cola es configurable con
  `PES11_AUDIO_BURSTS` (2 por defecto, como la latencia reducida de v0.42); al abrir se registran
  frecuencia, ráfaga, búfer, capacidad y xruns. Sin cortes nuevos: la música sigue el flujo del
  juego.
- **Diagnóstico/CPU**: `env.txt` (hoy en `PES2011Recomp/`) aplica líneas `CLAVE=VALOR` (`PES11_*`) al
  arrancar; `PES11_GBOX` se lee una sola vez fuera del bucle por vértice (como el commit `e6457d6`
  de PES 6); `PES11_VFPU_LOG=1` imprime cada 60 cuadros el conteo de operaciones VFPU por tipo con
  `psp_vfpu_op_counts`. `[slow]` y el informe del GE ya incluyen el desglose de esperas Vulkan de
  `a0f233a`.
- **Prueba headless CI**: run `51898619853` (`588a31a`) OK con `[highlod]`,
  `ge_vk: pipeline cache on (0 bytes loaded)` y 3.000 vblancos en ~2,1 s. Falta probar en
  dispositivo `env.txt`, mmap/ráfagas y el perfilado VFPU.

## Tercer log del dispositivo (v0.41 Alfa, Adreno 610, 3x original)

- **Entorno**: `Adreno (TM) 610`, Vulkan 1.1 (driver 1.1), resolución 3x (1440x816) en formato
  original (cuadro 480), hilos de juego y GE fijados a los núcleos grandes 4–7 de 8; 100 s de log.
- **Audios/voces**: MSOUND 8 inicios, 8 fines (`resto=0`, `dec=muestras`), 2 recargas intermedias
  y 8 liberaciones, sin frases cortadas; 36 underruns (ch8 17, ch4 10, ch5 8, ch6 1), 3–4 por
  bloque de 15 s; el limitador llega a 108 % pero `over full scale 0`.
- **Rendimiento por bloques de 15 s** (`juego`, `GE`, `espera al GE`, presentación):
  47,7 fps (4,6 / 2,8 / 3,0 ms, 3,5 ms); 48,8 (8,4 / 2,5 / 1,3, 2,3); 29,3 (10,3 / 16,1 / 14,2,
  11,7); 47,8 (9,8 / 11,6 / 5,0, 4,6); **57,1** (11,7 / 9,2 / 0,2, 3,0); **41,2** (15,2 / 12,1 /
  1,9, 3,7). El mejor bloque de partido llega a 57,1 fps y el siguiente cae a 41,2: sigue sin
  sostener 60; el coste es CPU de juego+GE, no esperas de GPU.
- **GE/Vulkan al final**: 6.607.777 primitivas en 704.695 draws, 6.293.330 por vertex pull,
  108.860.145 índices (todos UINT16, 0 UINT32), 526 texturas decodificadas en GPU, 28 pipelines;
  buffers de vértices 36 MB (creció a 16 MB por slot una vez), texturas 39 MB, bloques 1 MB.
  Esperas acumuladas en 4.107 presentaciones: `fence_frame` 76,2 ms, `fence_up` 21,7 ms (2),
  `idle` 56,7 ms (47), 4.050 submits (106 con subidas, 2 de subida solas) → ~0,02 ms/cuadro:
  Vulkan ya no es el cuello. Las 2 subidas sueltas confirman que el enlace de subidas+draws es el
  camino normal.

## Prueba headless en CI (PSP_MEM_FAST y Vulkan)

- **Método**: `.github/workflows/headless.yml` (sin compilación local) baja
  `ULUS10553_EBOOT.BIN`, `OVER.cpk` y la ISO; ejecuta `tools/gen.sh` con `PSP_MEM_FAST` en
  `psprecomp` y compila el escritorio con `-DPSP_MEM_FAST -DPES11_USE_VK -DPES11_VK_HEADLESS`,
  shaders con `glslangValidator` (SPIR-V 1.3, Vulkan 1.1) y lo ejecuta sin ventana con
  lavapipe (`PES11_GPU=1`, `PES2011_BENCH_VBLANK=3000`, captura en el vblanco 3000). El job
  exige salida 0, `psp_mem_base` enlazado, `[60fps]`, informe Vulkan con primitivas y draws,
  captura iluminada y ausencia de accesos malos, deadlock o SIGSEGV.
- **Resultado (run 51889054023, `2af6cef`, 3m21s)**: OK. `llvmpipe (LLVM 20.1.2, 256 bits),
  Vulkan 1.1 (driver 1.4)`; 86.594 primitivas en 3.800 draw calls, 6 subidas de textura
  decodificadas en GPU, 590 submits y 589 presents; 3.000 vblancos en 1,684 s (`proc_cpu`
  4,269 s, `ge_cpu` 0,107 s, `ge_wait` 0,026 s). Captura 480x272 con 7,88 % de píxeles
  iluminados (756 colores). Log y captura en la release `registros` (`headless.log`,
  `headless-03000.png`).
- **Alcance**: confirma `PSP_MEM_FAST`, arranque, modo 60 Hz y render Vulkan headless. El log
  con búfer, ADPF y el tope de resolución por GPU son de Android: el APK v0.42 compiló en CI
  y quedan pendientes de probar en el dispositivo.

## Log del dispositivo v0.42 (Adreno 650, 3x original)

- **Entorno**: `Adreno (TM) 650`, Vulkan 1.1 (driver 1.1), pantalla 1920x1080, resolución
  automática 3x (1440x816) en formato original (cuadro 480), hilos del juego y GE en los núcleos
  grandes 4–7 de 8; 571,9 s de registro. El tope por GPU registra
  `gpu: Adreno (TM) 650 -> automatic resolution up to x3` y `[graficos] resolución 3x, formato
  original (cuadro 480)`.
- **Rendimiento en partido** (t≈104–345 s, 16 bloques de 15 s): 58,9–60,0 fps, con 15 de los 16
  bloques a 59,7–60,0 fps (mediana 59,9); por fotograma: juego 3,0–3,4 ms, GE 2,9–4,5 ms,
  espera al GE 0,9–2,4 ms, presentación 1,3–1,8 ms. Antes del partido: vídeos a 29,7–30,0 fps
  (esperado), menús a 59,4 fps y carga de entrada a 56,1 fps. El registro anterior (v0.41) era
  de un Adreno 610, así que no es comparable directamente; en este Adreno 650 sobran ~6–8 ms de
  presupuesto a 60 Hz.
- **Bajones puntuales**: el refresco sostenido es 899 flips por 15 s (59,93 fps); los bloques
  lentos son pausas aisladas de carga, no coste sostenido. En el bloque de entrada al partido
  (t≈101–104 s, 56,1 fps) faltan ~54 cuadros (~0,90 s) y coinciden 4 underruns de audio, 3
  crecimientos del buffer de vértices (12→48 MB) y la carga de texturas/pipelines (105→280
  subidas, 7→16 pipelines); en el primer bloque de partido (t≈105–120 s) faltan ~6 cuadros; en
  t≈120–135 s (58,9 fps) faltan ~15 y coinciden un underrun de ch8 (t=123,5 s), 3 pipelines
  nuevos (17→20) y texturas 18→19 MB; en t≈210–225 s (59,7 fps) faltan ~4 con un pipeline
  nuevo (20→21). El resto de bloques da 899–900 flips/15 s sin cuadros perdidos y las esperas
  de GPU son 10–12 ms por bloque (`idle` <0,2 ms). Los 29,7–30,0 fps son los vídeos a 30 fps,
  39,0 la transición vídeo→menú, y 9,3/0,0 la pantalla apagada/segundo plano.
- **GE/Vulkan**: al terminar el partido (t=345 s) 22.314.081 primitivas en 3.896.467 draw calls,
  21.175.422 primitivas por vertex pull con 464.430.870 índices (todos UINT16, 0 UINT32) y
  21,3 GB de vértices en bruto, 353 texturas decodificadas en GPU, 21 pipelines; esperas
  `fence_frame` 226,1 ms en 18.775 cuadros, `fence_up` 0, `idle` 1,8 ms (282), 17.004 submits
  (93 con subidas, 0 de subida solas); memoria: texturas 21 MB, vértices 48 MB, bloques 1 MB.
- **Audio**: 10 underruns en total; 9 en arranque/vídeos/carga y entrada al partido (hasta
  t=123,5 s) y 1 al pausar (t=347,5 s); ninguno entre t=124 y t=347 s. En partido la cola mínima
  queda en 152–189 ms, el limitador no actúa (`0.0 %`, sin muestras sobre escala) y el pico
  queda en 0–33 %. Al quedar la app en segundo plano (t≈348–572 s, vblanks congelados en 84.820)
  la sonda imprime `least queued 4294967295 frames` porque `g_probe_minq` conserva el centinela
  `UINT32_MAX` cuando no hay mezcla; es solo diagnóstico.
- **ADPF**: `[hint] performance hint session refused (threads 4568 4579)`; el dispositivo expone
  la API pero `APerformanceHint_createSession` devuelve nulo, así que no hay sesión de avisos.
  La espera activa automática no se activó porque el partido no bajó de 57 fps (no hay línea
  `[hint] cores kept busy`). No hubo eventos `[voz]` en este registro, por lo que no permite
  validar MSOUND.

## Pendiente
- Último dispositivo (v0.41 Alfa, Adreno 610, 3x original): 57,1 fps máximo en partido y 41,2 en el
  bloque final con juego 15,2 ms + GE 12,1 ms; esperas Vulkan ~0,02 ms/cuadro; 36 underruns de
  audio; MSOUND 8/8 completas. Falta reducir el coste CPU de juego y GE y los underruns; el log
  antiguo (v0.39) queda en las secciones anteriores.
- Reproducido en dispositivo (v0.39, Adreno 610 a 3x): 27–51 fps en partido y 34 underruns de
  audio (350 ms). El coste por cuadro (GE 10–16 ms, juego 9–13 ms) impide sostener 60 fps; falta
  reducirlo. Las frases MSOUND ya están medidas en host, PPSSPPHeadless y dispositivo (completas,
  sin solapes).
- Probar controles más allá del primer menú; audio, vídeo y guardado.
- Firmware sin implementar visto al ejecutar: `0x469989AD` (scePower), `sceImposeSetLanguageMode`,
  `sceUtilityLoadModule`, `sceMp3InitResource`, `__sceSasGetOutputmode`. La lista inicial completa
  está en `firmware-faltante-inicial.txt`.

## Versiones

- `0.x-alfa`: una por cada compilación que pasa la prueba (tras 0.9 sigue 0.10).
- `1.0`: solo cuando el juego original esté completo en la app. No se publica automáticamente.

## Avance 2026-12-24

- PC: llega a dificultad, nombre y nacionalidad. Los videos avanzan en negro (falta FFmpeg).
- Android: la pantalla negra era el coste de presentar en cada espera de vblank; corregido con un freno (ver `boot.c`), probado en PC con GPU lenta simulada. Falta verlo en el emulador.

## Avance 2026-12-25: 60 fps nativos

- **60 fps nativos siempre activos** (sin opción en el menú): engancha `0x088FD868` para pedir el modo 0 (60 Hz) del propio juego, salta el limitador (`0x08810D44`, rama de `0x08810D48`) y deja la tabla de pasos `0x08AA92B4` = `{60, 50}`, como la de PS2 `0x003FD838`. Un paso de lógica y una lectura de mando por vblank, sin doble paso.
- Referencia PS2 (`SLUS_219.42`, Ghidra): `0x0026E5B0` llama a `0x0026E4A0` con modo 0 = 60 Hz; el mando se actualiza una vez por bucle (`0x0014FA70` -> `0x00150150` -> `0x00150240`) y su tabla de repetición `0x003FEA20` coincide con la PSP `0x08AA9B04` (14/4 cuadros en el perfil 1); a 60 Hz el mando se lee una vez por cuadro (16,7 ms), como en PS2.
- Probado en host: el arranque con savedata llama al reloj real y el hook registra `modo 2 -> modo 0`; llamada directa a `0x088FD868` con modo 2 -> `Hz=60`, factor `1.0`, divisor `256`; el site hook del limitador queda enlazado. Sin probar en partido (el arranque con savedata tiene un `bad write32` en 0x0 que también ocurre con el modo anterior de 30 Hz).

## Avance 2026-12-26: control de partido PS2 (instantánea, R1, L2 y puertos)

- **Instantánea de entrada**: localizadas las equivalentes PS2/PSP: PS2 `game.ovl` `0x00A113D0`
  (instantánea 8 × 24 B en `0x00D2F580`, tabla de 28 bits en `0x00D11870`, llamada desde EBOOT
  `0x00264E20`) y PSP `0x08FA5258` (instantánea en `0x092B58A0`, tabla en `0x09298F98`).
  `tools/ovl_recomp.py` admite ahora ganchos versionados de overlay en `tools/hooks_ovl/`;
  `game.ovl` engancha `0x08FA5258` (`ps2_snapshot`) y el sitio `0x08FA5B20` (`ps2_no_r1_convert`).
- **L2**: la tabla PSP mapeaba el bit de acción 8 desde SELECT; la PS2 lo mapea desde L2 (bit 8).
  El hook `ps2_snapshot` deja la tabla PS2 completa en `0x09298F98`, con lo que L2 recupera el
  tratamiento de estrategia/nivel de las funciones de partido.
- **R1 repetido**: PS2 `0x00A119E0` no convierte R1; el estado con balón PS2 `0x00B25E74` (PSP
  `0x090B7B78`) sube `[+0x50]` con cada R1 pulsado (máx. 3) y ese contador entra en la velocidad
  de avance. Se anula la conversión PSP R1→R2 del bloque `0x08FA5B0C..0x08FA5BE4` forzando `$t0=0`
  en `0x08FA5B20`; el resto de la función queda igual.
- **8 puertos y presiones**: HLE guarda estado y presiones por puerto (`psp_ctrl_set_ps2_port` /
  `psp_ctrl_get_ps2_port`); el hook traduce `(a0=s4>>2, a1=s4&3)` con la inversa de `0x08AA9B1C`.
  `0x088220EC` conserva las presiones de L1/R1/L2/R2 (bytes +16..+19 del paquete); el hook las
  rellena. Android manda L2/R2 por eje con su presión 0..255 y la cruceta/gatillos por eje ya no
  dependen de `mando.txt`.
- **Pruebas**: `game.ovl` recompilado con los ganchos; `build/test_ps2pad` pasa (tabla PS2 en
  `0x09298F98`, sitio `0x08FA5B20` deja `$t0=0`, puerto lógico 1 con botones/ejes/presiones
  propios y puerto 2 sin pulsar, compatibilidad `psp_ctrl_set`); el binario headless arranca 8 s
  sin errores y enlaza `psp_orig_ps2_snapshot` y los dos hooks. R1 confirmado en partido headless
  el 2026-12-26 (ver la sección siguiente); queda pendiente la prueba en dispositivo.

## 2026-12-26: predicción del balón de PES 2011 PS2 verificada (no se escala a 60 Hz)

- **Modo 60 Hz**: en PS2 (`SLUS_219.42`) `0x0026E4A0` escribe el factor `60/Hz` en
  `*(gp-0x7f0c)`: para el modo 0 (60 Hz) queda `1.0` (`0x0026E530..0x0026E55C`). En PSP
  `0x088FD868` hace lo mismo en `0x08AE7A08`; el hook de `mode60.c` traduce la petición 2 (30 Hz)
  a modo 0, así que en partido el factor es también `1.0` y la tabla de pasos es `{60, 50}`.
- **Predictor**: PSP `0x08905A18`/`0x08905B14` recorre las 224 muestras de `ball+0x47C`
  (x), `ball+0x7FC` (y) y `ball+0xB7C` (z) con `dt = factor/60` (`mul.s $f12,$f1,$f0` en
  `0x08905B60`, factor leído en `0x08905B44..0x08905B54`); `0x08929DFC` divide el número de
  pasos por el factor: 112 pasos a 30 Hz (factor 2) o 224 a 60 Hz (factor 1), de modo que el
  horizonte total (112·2/60 = 224·1/60 = 3,73 s) no cambia. PS2 tiene el mismo predictor:
  `0x002764F0..0x00276508` fija las bases `ball+0x47C/0x7FC/0xB7C`, `0x00276550..0x0027656C`
  lee `*(gp-0x7f0c)` y multiplica `dt` por ese factor, y el llamador `0x002782A4` pasa 224 a
  `0x0029BFA0`, que solo divide por el factor si no es `1.0` (igual que `0x08929DFC`).
- **Índices fijos**: en `game.ovl` PS2 (`031.bin`, base `0x0099C000`) las lecturas fijas usan
  los mismos desplazamientos que PSP, sin duplicar: p. ej. `0x00A8A230..0x00A8A238` carga el
  puntero del balón con `lw $v0,-0x7e60($gp)` y lee `0x480($v0)` (x[1]) y `0xB80($v0)` (z[1]);
  `0x00A3B0B4..0x00A3B0C8` hace lo mismo con índice dinámico `y[0]` (`lw` del puntero, `addu`,
  `lwc1 0x7FC`). El recuento bruto de `lwc1` PS2 en `0x480` es 57 (x[1]), igual que las 57
  lecturas fijas x[1] del `game.ovl` PSP; PS2 no tiene un conjunto equivalente en `0x488` (x[2]).
  En total el `game.ovl` PSP tiene 145 lecturas `lwc1` no-stack con desplazamiento fijo en x/y/z
  (57 x[1], 48 z[1], 10 y[1], y 20 con índices 2/6/8/10/16/32 y -1/-2).
- **Conclusión**: a 60 Hz con modo 0 la PSP ya usa el mismo `dt` (1/60 s) y los mismos índices
  fijos que PES 2011 PS2; no necesita escalado. Se eliminó la mecánica heredada de PES 6
  (`ALLEGREX_MEM_SCALE` en `emit.c`, variable `pes11_match_at_60` en `mode60.c` y su variable de
  entorno en `ovl_recomp.py`): duplicaría el índice fijo (2/60 s) y daría el doble de horizonte
  que PS2. Los accesos con base precalculada (`addiu base,balón,0x47C/0x7FC/0xB7C` + índice
  dinámico, `lwc1` con desplazamiento 0) no se tocan. Queda pendiente la confirmación en
  partido/dispositivo.

## 2026-12-26: objetivo motor nativo propio y Fase 0 (juego base)

- **Objetivo fijado (en `AGENTS.md`):** sustituir el motor por uno propio en orden **GPU → CPU → audio**. Fase GPU: motor gráfico y assets propios (`.p11m`/`.p11p`), partido/menús nativos, mallas de jugador de mayor poligonía convertidas desde PES 2011/2013 PC y PES 2021 (caras/cuerpos), texturas de jugador hasta 512x512, estadios PS2 con texturas originales, sombras, lluvia/nieve y pasto simple interactivo con pies/balón; calidad escalable (Adreno 610 mínimo, 650 con margen). Después CPU nativa (IA/física/animación) y por último audio propio.
- **Fase 0 (base):** inventariado `0TEXT.cpk` de `ULUS10553.iso` (232 660 802 B; SHA-256 `39432e…ce6cef`): **9110 entradas**, 223 350 200 B almacenados, 265 528 076 B desempaquetados medidos; 7756 zlib, 404 crudos, 940 contenedores anidados sin identificar, 10 cortos. Resumen y rangos en `docs/fase0-base.md`; datos y TSV en `assets/` (ignorado por git).
- **Herramientas:** `tools/cpk.py` ahora lee CPK con ITOC (solo ID, como `0TEXT.cpk`) y extrae por ID; nueva `tools/inventario_0text.py` (inventario + `--tsv`/`--resumen`) probada con `0TEXT.cpk`. Especificación inicial de `.p11m`/`.p11p` en `docs/p11m-formato.md`.
- **Siguiente (Fase 1):** conversor de modelos/texturas base (cuerpo 1218/1220, cara 1534, pelo 3601, piel 6416, estadio 8885) a `.p11m` y validador; resolver los 940 contenedores anidados y nodo→hueso de dedos/animación raíz.

## 2026-12-26: Fase 1 — estadios base a `.p11m`

- **Conversor de estadios** (`tools/estadio_a_p11m.py` + `tools/p11m.py`): 52/52 estadios de `0TEXT.cpk` convertidos y validados (107,0 MB en `assets/stadiums`, ignorado por git); recuentos de vértices/triángulos coinciden con `psp_resumen.csv` (8885: 19 785 v / 15 404 t). Detalle en `docs/fase1-estadios.md`.
- **Formato y texturas:** bloques GEOM/MATL/TEX/BOUNDS/META implementados en `docs/p11m-formato.md`; texturas PSP 4/8 bits con swizzle decodificadas a RGBA8 con mips; texturas auxiliares de `0TEXT` 8837/8838 (`0x2778`) y 9038/9039 (`0x2745`/`0x2748`); variantes de `0x2749`/`0x274b` en bloques 4/5/6 conservadas. 49/52 estadios sin texturas pendientes; faltan `0x27d9` (8921) y `0x4266`/`0x4267` (9029/9032) en piezas mínimas, pendientes de Ghidra junto con el significado de los flags `+0x40` y la elección de variantes.
- **Estructura de assets:** `tools/estructura_assets.py` crea/verifica el arbol `assets/` (`stadiums/`, `players/{faces,hair,bodies,kits}/`, `textures/`, `balls/`, `audio/`, `packs/`, `source/{cpk,extractions,inventory}/`, `reference/{ge,textures}/`), documentado en `docs/estructura-assets.md`; los 52 `.p11m` estan en `assets/stadiums/`.
## 2026-12-26: escudos y banderas en 0TEXT

- **Encontrado el banco completo:** entradas **566** (32×32: 142 banderas + 209 escudos, 123 880 B) y **570** (64×64: 142 banderas + 207 escudos, 250 376 B); subconjuntos **567/568** (banderas/escudos 32×32), **571/572** (64×64) y **569/573** (sin imágenes, 1,8/2,2 KB). Cabecera `03 05 00 00`; registros con prefijo de 32 B + zlib que descomprime a 1024/4096 B de índices 8 bits. Pendiente descifrar prefijo/paleta para exportar PNG. Detalle en `docs/escudos-banderas.md`.

- **Escudos y banderas decodificados (2026-12-26):** `tools/escudos_0text.py` extrae las 8 entradas 566–573; 566/570 dan 142 banderas + 209/207 escudos + 12 plantillas con 3 paletas RGBA al final (0 banderas, 1 escudos, 2 plantillas) y flujos zlib de índices 8 bits; exportados 724 PNG a `assets/textures/escudos/`. Detalle en `docs/escudos-banderas.md`.

- **Máscaras 569/573 resueltas (2026-12-26):** 12 flujos binarios por entrada (patrones de estilo de bandera: franjas, cruz, aspa, rombo, ajedrezado...); exportadas a PNG gris 0/255 en `assets/textures/escudos/{32,64}_masks/`. `escudos_0text.py extract --todos` deja 748 PNG. Vista previa en `assets/reference/textures/preview_escudos_banderas_64.png`.

- **Color de escudos/banderas corregido (2026-12-26):** subconjuntos 567/568/571/572 usan una sola paleta al final (ya no pisan mal a 566/570) y el alfa de estas paletas es de 7 bits (0x80 = opaco): `escudos_0text.py` escala el alfa x2; regenerados los 748 PNG de `assets/textures/escudos/` con color opaco correcto.
- **Paleta CSM1 de escudos/banderas (2026-12-26):** la causa del color morado/arcoíris era no deshacer el reorden CSM1 (grupos de 32: bloques 8..15 ↔ 16..23), además del alfa 7 bits ×2; `escudos_0text.py` ya lo aplica y regenera los 748 PNG con color correcto (North London rojo).
- **Oráculo PPSSPP para escudos/banderas (2026-12-26):** volcado GE en el selector de equipos: 38/41 texturas 64×64 T8 coinciden píxel a píxel con la entrada 570; las 3 restantes son fondo de menú y los escudos licenciados de Arsenal (`09DA42C0`) y Chelsea (`09DA1610`), que el juego carga de otra fuente: option file y UI (indicado por el usuario). El juego reduce 64→32 con varias pasadas alfa; `escudos_0text.py preview` genera vistas suavizadas (promedio 2×2 de 4 pasadas). Detalle en `docs/escudos-banderas.md`.

## 2026-12-26: motor gráfico propio, hito 3D (portado de PES 6 a p11m)

- **Motor 3D propio** en `runtime/render/` (`render.c|h`, `asset.c|h`, shaders, `CMakeLists.txt`) adaptado de PES 6 y a nuestro `.p11m` v1; herramienta `tools/render_test/main.c` (`render_test modelo.p11m salida.ppm`). Probado en local con lavapipe/Vulkan 1.4 sobre `assets/stadiums/8885.p11m`: 19785 v, 15404 tri, 225 secciones -> 36 draw calls, 36 materiales, 34 texturas, PPM 640x480 (`assets/reference/render_8885.ppm/png`). Detalle en `docs/motor-3d.md`. El host aún no usa el motor; falta swapchain/Android, mips/flags/LOD, skinning/morphs/animación, 2D/UI/vídeo e integración con el juego.

- **`.p11m` universal y pack `.p11p` (2026-12-26):** `tools/p11m.py` añade bloques SKEL(4), MORPH(5), ANIM(6) y LOD(7) con construccion/parseo/validacion; `tools/p11p.py` empaqueta/valida/extrae packs nativos y genera `assets/packs/base.p11p` con los 52 estadios (IDs `0x02000000|ID`, 108 MB, valido). Falta lector C de `.p11p` en el motor y convertir los demas modelos (cuerpos/caras/pelo/manos/balones) a `.p11m`.

- **Motor 3D lee `.p11p` (2026-12-26):** `runtime/render/asset.c` detecta packs P11P (entrada tipo 2, zlib/CRC) además de `.p11m` sueltos; `render_test assets/packs/base.p11p ... --entry 0x020022B5` produce un PPM idéntico bit a bit al de `assets/stadiums/8885.p11m`. Probado en Termux/lavapipe.


## 2026-12-26: R1 confirmado en partido headless y ventana de mapeo

- **R1 en partido real (host headless, `PES11_GE_NODRAW=1`, savedata y PAD de `tools/partido.sh`)**:
  la instantánea `0x08FA5258` empieza en el vblank 48317; tras pulsar X en el 49200 para entrar
  en juego, la actualización de jugador `0x08FA5830` escribe `+0xB0`/`+0xB4` con `0x01000810`
  para R1+ARRIBA (bit R1 `0x800`; el `0x01000000` extra lo añade el remapeo `0x089328B4`). El
  contador `+0x50` leído en `0x090B7B78` toma los valores 0,1,2 y 3 con R1 pulsado. En las
  pulsaciones dobles a 9 vblancos no aparece el bit R2 `0x200` en ningún registro de partida.
- **Bypass R1→R2 comprobado en aislado**: con el hook `ps2_no_r1_convert` desactivado, dos
  pulsaciones de R1 dentro de la ventana convierten `+0xB0`/`+0xB4` de `0x800` a `0x200` en el
  frame de la segunda pulsación; con el hook activo (`$t0=0` en `0x08FA5B20`) se quedan en
  `0x800`. Método: llamada directa a `0x08FA5830` con la instantánea preparada y la tabla de
  jugador en cero. El PAD del host usa `psp_ctrl_set` (PSP R `0x200` -> PS2 R1 `0x800`), el mismo
  camino que el mando táctil/físico de Android (`PAD_R1=0x800`).
- **Menú**: la casilla `MODS` de `LauncherActivity.java` pasa a **Online** (ES/EN); su descripción
  indica multijugador solo entre usuarios de este Recomp (próximamente) y todavía no abre panel.
  Objetivo y plan inicial del online propio en `docs/online.md` (por ahora solo misma red local,
  sin servidor externo).
- **Ventana de mapeo**: `LauncherActivity.java` dibuja el panel de `MAPPING` en `x=140..1540`
  (las demás pantallas conservan `236..1436`) para contener la rejilla 4×4 de botones
  (`x=178..1504`, columnas de 318 px); comprobado con `javac` contra `android-34`. El APK se
  compila en CI al subir el cambio.

- **Supuestos del motor 3D anotados (2026-12-26):** lista explícita en `docs/motor-3d.md` ("Supuestos implementados"): semántica PES 6 heredada, lector p11m solo GEOM/MATL/TEX y mip 0, materiales sin atest/cull/flags, normales cero/light 0, culling desactivado, cámara de test, swapchain/2D/skinning sin probar, IDs de pack y texturas de estadio sin resolver. Todo lo heredado de PES 6 es supuesto a validar contra PES 2011, no verdad establecida.

- **Limpieza de código ajeno en el motor 3D (2026-12-26):** eliminado de `runtime/render` lo específico de PES 6 o sin respaldo: rig vivo (`t1_NN`/`t2_NN`, 19 matrices, `/2048`), skinning/morphs/animación del motor (SKEL/MORPH/ANIM, UBO de huesos, `--morph`/`--anim`), filtro de categorías `cat`, selectores `blend_a/b/eq` y `uv_scale/offset/atest` inventados, y el `model.h` falso renombrado de P6M (sustituido por estructuras reales GEOM/MATL/TEX). Verificado que `8885.p11m` y `base.p11p --entry 0x020022B5` dan el mismo PPM; deudas pendientes listadas en `docs/motor-3d.md` ("Pendiente de verificar").

- **Verificación de cobertura de estadios (2026-12-26):** 52/52 `assets/stadiums/*.p11m` cargan y renderizan con `render_test` en lavapipe, y los recuentos del lector C coinciden con `tools/p11m.py` en los 52 (0 discrepancias). Queda pendiente la comparación visual contra el render real de PES 2011.


## 2026-12-26: stick derecho y gatillos analógicos opcionales (Android)

- **Stick derecho**: en `runtime/android/main.c`, el respaldo por eje `if (rx==0) rx=ax;/if (ry==0) ry=ay` podía mezclar `Z/RZ` con `RX/RY` en cuanto un eje quedaba a 0 (o con gatillos en esos ejes), deformando diagonales y combinaciones con R2/L2; ahora se elige el par completo con mayor magnitud (`Z/RZ` o `RX/RY`) y `axis_u8` mapea -1..1 a 0..255 con centro 128 simétrico. En partido headless con stick derecho en (218,38) la instantánea da direcciones `B5 B3` y el jugador `+252=1FC0`, `+256=08` (ángulo 45° y magnitud máxima); la cadena de procesado PSP/PS2 ya coincidía. Pendiente confirmar en dispositivo diagonales y fintas.
- **Gatillos analógicos**: modelo único y nativo sin opción ni configuración externa: el resto de botones son digitales y solo R2/L2 envían presión 0..255 desde los ejes `LTRIGGER/BRAKE` y `RTRIGGER/GAS`; el bit digital L2/R2 se activa con cualquier presión mayor que cero (además de tecla/botón táctil). `controles.txt` conserva solo `tactiles=N`. `ps2_pad_read_hook` fuerza L1/R1 digitales (0/255) y deja L2/R2 con la presión del puerto; `build/test_ps2pad` actualizado pasa.

- **Estadios PES 2011 PS2 a `.p11m` (2026-12-26):** nueva herramienta `tools/estadio_ps2_a_p11m.py` (`--help`, `--lista`, `--todos`, `--strict`) lee `0_text.afs` (2011PS2) y convierte los 101 estadios principales con geometria VIF (pos/normal/UV/ADC), texturas PS2 8b/4b con paleta PS2 y auxiliares 9817/9818. 101/101 validados en `assets/stadiums_ps2/` (431,6 MB), triangulos identicos a `ps2_resumen.csv`; render_test en lavapipe OK (8914, 8923, 9814). Faltan texturas `0x2747`/`0x2b03`/`0x4266`/`0x4267`, color/luz VU1 (se emite blanco) y los 8 bloques auxiliares de cada grupo. Detalle en `docs/fase1-estadios-ps2.md`.

- **Jugadores y animaciones PES 2011 PS2 a `.p11m` (2026-12-26):** `p11m.py` añade GEOM `vertex_format=1` (44 B: pos, normal i16, uv, rgba, joints, pesos u16), admite `TEX` vacío y modelos `tipo=animacion` (SKEL+ANIM). `tools/jugador_ps2_a_p11m.py` convierte 73/73 cuerpos reales PS2 (LOD alto, 11,2 MB) con SKEL de 19 huesos e `inv_bind`, pesos y bind verificados contra la malla PSP 1220; `tools/anim_ps2_a_p11m.py` convierte 212 entradas de animacion (2972 pistas, 2860 validas, 310283 fotogramas, 120,2 MB) con raiz `q0*FLIP` y `(x,-y,z)`, error <1e-4 frente a la formula PS2 directa. Pendientes: texturas de kit/piel, material PS2, LOD bajo, caras/pelo y lectura en el motor. Detalle en `docs/ps2-jugadores.md`.

- **Animaciones PS2 sin convertir en `ANIM v2` (2026-12-26):** `tools/anim_ps2_a_p11m.py` reempaqueta las 212 entradas con las **2972 pistas originales exactas** (prefijo+fotogramas 164 B+cola+relleno; 2860 validas, 42 RAW conservadas, 70 vacias; 310283 fotogramas; 53,6 MB) en `assets/players_ps2/animations/`, bloque `ANIM v2` (sin FLIP, sin -y, sin normalizar ni re-muestrear; el runtime aplica la convencion PS2 nativamente). Verificado byte a byte contra `0_text.afs` en 124/497/742/1174/1178; 212/212 validados.

- **Verificacion modelo+animaciones PS2 (2026-12-26):** `tools/verificar_ps2_jugador.py`: 73/73 cuerpos y 212/212 animaciones validos, todos con el mismo SKEL byte a byte (19 huesos); 2860 pistas validas, 310283 fotogramas revisados (cuaterniones unitarios, posicion finita) y pose evaluada en 3 fotogramas por pista (raiz q0*FLIP, (x,-y,z)): 0 errores. El modelo contiene todos sus trozos/categorias (67/57 en 1187); LOD bajo pendiente.

- **Motor 3D lee cuerpos y animaciones PS2 nativos (2026-12-26):** `runtime/render` soporta `.p11m` `vfmt 1` (normales/joints/pesos), `SKEL`, `ANIM v2` (pistas PS2 exactas), `TEX` vacio y archivos solo-animacion; skinning en GPU por UBO de huesos y `render_mesh_load_animation`/`render_mesh_pose_animation` con convencion PS2 (raiz q0*FLIP, (x,-y,z), slerp). `render_test --anim-file --anim-track --anim-time`: 1187 en reposo y con 124 pista 0 (celebracion) renderizados en lavapipe; estadio 8885 sigue con PPM identico bit a bit.

- **Previa animacion PS2 modelo 0 (2026-12-26):** `tools/previa_anim_ps2.py` (hoja PNG + GIF con `render_test`); modelo 0 = cuerpo PS2 1185 + animacion 124 pista 0 (181 fotogramas, 6 s) -> `assets/reference/previa_ps2_model0_anim124_t0.png/.gif` (61 fotogramas a 10 fps).

- **Ghidra PS2 (SLUS_219.42, 2026-12-26):** localizados tabla AFS `0x420AE0`/init `0x17D370`, decodificador K `0x1B1140` (XOR de cabecera + zlib) y carga de sus 3 texturas en `0x1B1BA0` (512x256/256x128/64x32); las mallas estan en `0_text.afs`. Montaje del cuerpo por (nodo,categoria) aun sin localizar (posible overlay). Detalle en `docs/ps2-jugadores.md`.

- **Revision integridad estadios + motor (2026-12-26):** 52/52 PSP y 101/101 PS2 validos (1 132 006 / 1 568 908 vertices; 854 643 / 918 829 triangulos; 1602 / 3304 texturas); PSP 3 y PS2 96 materiales sin textura; PS2 todo blanco sin normales, flags `0x6/0x1000006/0x3000006/0x4000006/0x2000006` crudos. Deudas motor: mips (solo mip 0, sampler maxLod 0), alpha test/cull/blend/shader reales, LOD/BOUNDS/culling, camara del juego, 2D/swapchain integrados, texturas kit/piel PS2. Detalle en `docs/motor-3d.md`.

- **CI Ghidra game.ovl ok (2026-12-26):** workflow `ghidra_ps2.yml` run 51980317128 (3m13s), 4272 funciones; callgraph descargado en `build/ci_ghidra/game_callgraph.tsv`. No hay llamada directa a 0x1B1140/0x1B1BA0 desde game.ovl; exportado tambien callgraph EBOOT (`build/eboot_callgraph.tsv`, 9402 funciones) para cruzar APIs graficas. Detalle en `docs/ps2-jugadores.md`.

- **Ghidra local tras CI (2026-12-26):** decompilados 0x395EA0/0x1F9850/0x1B19F0/0x1B1AE0: gestores de ranuras de textura/GS, no montaje de malla; siguiente busqueda en game.ovl por xrefs a 0x5613F0/0x5CCB74. Detalle en docs/ps2-jugadores.md.

- **EBOOT local (2026-12-26):** `0x1F9FA0` = escena/partido (camara 0x1A5400/0x1A56E0 + callbacks game.ovl 0xA09430/0xA1D990/0xBA82A0/0xBD5F40/0xBF2500); `0x1F9C50` usa las ranuras de textura 0x1F9850. Candidatos a montaje en game.ovl. Detalle en docs/ps2-jugadores.md.

## 2026-12-26: online LAN propio (Ad hoc) verificado en partido

- **HLE de red propio** (`runtime/common/net.c|h`, protocolo UDP `P11N2`, sin servidor externo):
  `sceNet`, `sceWlanDrv`, `sceNetAdhocctl`, PDP, `sceNetAdhocMatching` y stubs de Inet/Apctl/PTP;
  descubrimiento por difusión/difusión dirigida y `PES11_NET_PEERS`, grupos `LOBBY`→`GAME%03X`,
  matching con `optlen` 1172 exacto y `GetMembers` con la propia consola primero y lista enlazada.
  `pes11_net_tick()` en cada vblank entrega los callbacks de red sin depender de otra API.
- **Flujo completo entre dos instancias** (host de escritorio, Vulkan/lavapipe, `PES11_NET_PORT`
  27620/27621): Partido → Ad hoc → Crear sala/Buscar salón → organizador → sala 2/4 → Siguiente
  partido → Configuración personal → equipo/uniforme → Config. generales → `GAME9C7` + PDP 3658 →
  partido en juego sincronizado (Austria 0-0 North London, reloj y posiciones coincidentes).
  Detalle y secuencia de paquetes en `docs/online.md`.
- **Leyendas**: menú y submenús verificados; sus modos exigen un jugador del modo Ser una Leyenda
  asociado en la tarjeta. Es el mismo online Ad hoc (`LOBBY`/`GAME...`/PDP), con los pasos
  `MOD_ADHOC_STEP_LEGENDS_*` del EBOOT; no necesita red distinta ni código adicional.
- **Lanzador**: la casilla Online abre un panel con instrucciones LAN y botón Iniciar juego;
  `LauncherActivity.java` compilado con `javac` contra android-34. `PES11_CTL` añade control en
  vivo al host de escritorio para pruebas (pulsaciones y capturas).
- **Pendiente**: probar con la APK firmada en dos dispositivos de la misma WiFi; `sceNetAdhocPtp*`
  / `sceNetInet*` no se usaron en este flujo.
\n- **GS dumps PES 2011 PS2 + parser STQ corregido (2026-12-26):** `gsdump_inspect.py` (`0b7bacc` en PES6) lee el bloque STQ como 4 float32 (S,T,Q,extra); con S/Q las UV coinciden con los cuerpos. Kits K = mips 512x256/256x128/64x32 con paleta compartida (K 6685=rojo; indices 1.0 contra GS). Entrada **6383** = piel global 256x128 (id 0x3e8, match exacto GS 3980) + 12 paletas + img0 0x41a. Botin nodo 0x70 usa UV Ux2 y textura 256x256 con paletas por jugador; VRAM solapada con mip del kit (pendiente plantilla AFS). Overlays de numero/nombre = trozos con UV fuera de 0..1 + fuentes 6410-6421/6422-6426; caras/pelo son entradas 1501-3100 / 3568+ aparte. Detalle en `docs/ps2-jugadores.md`.\n- **Botin GS correcto (2026-12-26):** el frame trae 119 bloques IMAGE intercalados (datos lineales + BITBLTBUF); el snapshot de VRAM mezcla subidas. Botin: un solo modelo 3D (nodo 0x70) y el juego solo carga un botin simple (usuario); en la escena `IMG65` DBP20E0/paleta3D8C e `IMG89` DBP2160/paleta3C28 suben payload 65536 B y paleta 1024 B identicos byte a byte; preview en `assets/reference/botin_ps2_gs_upload.png`. Entradas AFS 6255-6375 (121, 119 unicas, 256x256+64x64) son botines de versiones anteriores que el juego ya no carga; no coinciden exacto (mejor 6255 73,6%, alfa opaca 37194 vs 33664). Falta localizar de donde carga el botin simple activo. Detalle en `docs/ps2-jugadores.md`.

- **Mapa UV unico de kit PS2 (2026-12-26, usuario):** PES 2011 PS2 usa un solo tipo de textura de kit con un unico mapa UV; todas las equipaciones comparten UV y orden de elementos (512x256 + mips 256x128/64x32). Cambiar kit = cambiar textura/paleta, no el mapeo de piezas. Detalle en `docs/ps2-jugadores.md`.

## 2026-12-26: configuración LAN en el lanzador y nombre de dispositivo (P11N2)

- **Casilla Online real en el bitmap**: `launcher_ui.png` decía «Mods» con puzle (las cadenas Java
  no se dibujaban). Reemplazada por «Online» con icono de globo terráqueo en la casilla 4.
- **Panel Configuración LAN**: título «CONFIGURACIÓN LAN», botón de nombre del dispositivo arriba
  a la derecha (`Nombre: <nombre>`, diálogo de texto, máx. 16 ASCII, guardado en prefs y
  `lan_nombre.txt`) y botones **Iniciar juego** / **Volver** de 420 px centrados (x 404 y 848)
  como **Actualizar** / **Volver** del panel de actualización.
- **Transporte P11N2**: el saludo de descubrimiento (35 B: magic, tipo, MAC, grupo de 8 y nombre
  de 16) lleva el nombre del dispositivo; Android lo pasa a `PES11_NET_NAME` al arrancar y en
  escritorio se puede fijar con `PES11_NET_NAME` o `lan_nombre.txt`. P11N2 no habla con P11N1
  (v0.62): misma versión obligatoria. Comprobado con dos instancias (`PruebaA`/`PruebaB`) hasta
  unión, sala, configuración personal, equipo/uniforme, configuración general, grupo `GAMEFBF` y
  PDP en ambos sentidos; el partido en juego se verificó con el mismo flujo en P11N1.
- **Fuente y tamaño del rótulo/icono**: «Online» está dibujado con **Barlow Bold 31,5 px** (la
  familia DIN del resto de rótulos del menú; anchos a menos de 1 px de «Audio», «Controles»,
  «Gráficos», «Datos», «Información», «Salir» e «Iniciar Juego»). El icono de globo ocupa la
  misma caja de 55x54 que tenía el antiguo puzle (x 62..116, y 593..646).

- **P11M vfmt 2 (normales estáticas) + motor con normales y mips (2026-12-26):** `tools/p11m.py` añade `vertex_format=2` (`<3f4h2f4B`, 32 B: pos, normal i16x4 /32767, uv, rgba; prefijo de vfmt 1 sin skin) con validación de normal no nula; `tools/estadio_ps2_a_p11m.py` escribe los estadios PS2 en vfmt 2 con normales VIF `V3-16` y las verifica contra la reconstrucción (`8914`: 17 004 v, 10 893 t, 4 118 564 B, `verificado=True`; barrido 101/101 con `sin_normal=0` y `sin_uv=0`). En `runtime/render`, `asset.c`/`model.h` leen vfmt 2 y guardan la cadena completa de mips de `TEX`; `render.c` crea imágenes con `mipLevels=nmips`, sube todos los niveles y muestrea trilineal (`mipmapMode=LINEAR`, `maxLod=16`). Prueba lavapipe: 8885 y 8914 vfmt 0 cargan; 8914 vfmt 2 con `--light 0` da PPM idéntico bit a bit al vfmt 0 y con `--light 1` difiere en 69 459 bytes (usa normales). Sigue pendiente luz/color VU1 real, flags `+0x40`, alpha/cull/blend, LOD/BOUNDS, texturas ausentes y bloques auxiliares. Detalle en `docs/fase1-estadios-ps2.md` y `docs/motor-3d.md`.

- **Colores VIF y alfa en estadios PS2 (2026-12-26):** corregido `vif_walk` (STMASK 0x20 ocupa 8 B, no 20) para leer el `UNPACK V1-16` oculto que indexa la tabla de colores `V4-8` por direccion; `tools/estadio_ps2_a_p11m.py` escribe ya el RGBA8 real por vertice (canales x2, PS2 0x80 = 1.0) en `GEOM vfmt 2` y pone `MATL.blend=1` en trozos con alfa PS2 < 0x80. En 8914: 299/299 trozos con mapeo V1-16 exacto, 79 colores, 35 materiales (12 con blend), 0 sin color; 9814 conserva normales `(0,0,0)` reales (vfmt 2 las admite). `--vif` muestra `color_idx=447 aux32_TODO_VERIFICAR=299 luz=299`. Anadida auxiliar 8907 (resuelve `0x2b03` en 4 estadios; su `0x2afb` invalido se omite en auxiliares) y `--tex-de DIR` (cache TEX, salida identica byte a byte probada en 8914). Pendiente: `0x2747`/`0x4266`/`0x4267` y texturas de bloques auxiliares, flags `+0x40` (solo byte +0x43 categoria), alpha test/cull, LOD/BOUNDS, camara real. Detalle en `docs/fase1-estadios-ps2.md`.

- **Estadios PS2 regenerados (2026-12-26):** 101/101 `.p11m` en `assets/stadiums_ps2/` reescritos con la nueva conversion (vfmt 2 + colores V4-8/V1-16 + `blend` por alfa) y validados: 1 568 908 vertices, 918 829 triangulos, 4 077 materiales (772 con `blend=1`), 3 308 texturas; 0/101 invalidos; `0x2b03` resuelto (queda `0x2747` en 96 y `0x4266`/`0x4267` en 4).

- **Mismo proceso en modelos de cuerpo (2026-12-26):** `tools/jugador_ps2_a_p11m.py` añade `--vif` (resumen paquetes por trozo, `--vif-detalle`, `--vif-hex`), `--obj` (1187: 3068 v, 3205 t, indices OK), `verificar_p11m()` contra la reconstruccion (GEOM vfmt 1, indices, secciones, SKEL, MATL, TEX, BOUNDS) y `escribir_p11m()` con relectura; 73/73 cuerpos regenerados y validados (219 873 v, 229 476 t, 3 707 mats; `verificar_ps2_jugador.py` OK con 212 animaciones). Normales negadas verificadas contra winding en 73 cuerpos (96,2 % dot>0). Opciones de texturas embebidas `--kit/--piel/--botin` probadas en 1187 (3 tex, valido). Pendiente: visibilidad/material/UV finos de overlays contra GS y caras/pelo/balon a `.p11m`; `--vif` ya inspecciona sus contenedores (1501, 3568, 42). Detalle en `docs/ps2-jugadores.md`.

- **Caras y pelos PS2 a `.p11m` (2026-12-26):** nueva herramienta `tools/cara_pelo_ps2_a_p11m.py` (`--vif`, `--obj`, `--lod 0|1`, `--todos`, verificacion binaria y relectura). Caras `1501-3100` (bloque 1 = LOD bajo decodificado: 158 v/241 t) y `8699-8779` (81), 1681/1681 validas (163,8 MB; 593 717 v, 566 497 t, 8 405 mats); pelos `3568-5167`, 1600/1600 validos (152,5 MB; 462 522 v, 531 870 t, 4 274 mats). Texturas 8b CSM1 128x128 con mip 64x64 real (cara al final del bloque 2; pelo en bloque 2 compartiendo o con paleta propia) + mips inferiores generados. Normales negadas (PS2 apunta hacia dentro). `verificar_ps2_jugador.py` ampliado: cuerpos 73/73, animaciones 212/212, caras 1681/1681, pelos 1600/1600. Pendiente: montaje en hueso 0x10, 5169-6247 sin textura, LOD bajo en el `.p11m` principal y validacion visual. Detalle en `docs/ps2-jugadores.md`.

- **Previa actual de modelos y caras (2026-12-26):** generadas con `render_test` en `assets/reference/`: `previa_actual_modelos_y_caras.png` (cuerpo 1187 con kit 6685 + piel 6 + botin sin overlays, caras 1501/1502/1597/3100, pelos 3568/3569/3601/5167), `previa_actual_cuerpo_1187.png`, `previa_actual_caras_1501_3100.png`, `previa_actual_pelos_3568_5167.png`, giros de 1501/3568 y `previa_actual_1187_anim124.png/.gif` (animacion 124 pista 0). Cuerpo con conversion temporal texturizada; cara/pelo aun sin montar en el hueso 0x10. Detalle en `docs/ps2-jugadores.md`.

- **Diagnostico PS2, GLB y camara dextrogira (2026-12-26):** nueva herramienta `tools/diagnostico_ps2_jugador.py` (por trozo: v/i/tri, bbox, NaN/cero, indices fuera de rango, UV, suma de pesos y winding con area firmada; contraste con `--p11m`, `--huesos`, `--json`). `73/73` cuerpos con 0 errores: secciones = trozos activos, mismos vertices/triangulos/BOUNDS, pesos 4093..4096, `rig` ~1e-13, winding 96,5..97,1 %; `1232` = 62/62 trozos, 3 034 v, 3 151 t. `jugador_ps2_a_p11m.py --glb` exporta puente GLB 2.0 con skin/huesos/primitivas/texturas y se verifica al releer (`1232`: 62 primitivas, 51 mats, 3 tex, `skin_err=3.6e-4`). Corregida `render_test` (`mat4_view` tenia `det=-1` y espejaba las texturas; ahora dextrogira, AON legible). Identificado que cara/pelo/ojos son entradas/draws aparte (`g150/g151/g152/g156`, pivote hueso 16) y overlays dinamicos; manos `g153/g155` aun sin variante. Detalle en `docs/ps2-jugadores.md` y `docs/motor-3d.md`.

- **Materiales de jugador según GS (2026-12-26):** el dump GS 130952 tiene un solo jugador de nivel 0 (cuerpo 1232, Rooney, grupos g138–g156: cara g150/g151/g152, manos g153/g155, pelo g156), que es el ejemplo. Todos sus draws usan `TEST ate=1 atst=GREATER aref=0 afail=KEEP`, `ALPHA=0x44` (src-over) y `TCC=1`; `TFX` 0 (modulate) o 3 (decal). `jugador_ps2_a_p11m.py` y `cara_pelo_ps2_a_p11m.py` escriben `blend=1` y `atest_ref=1`; `runtime/render/render.c` activa el alpha test de `mesh.frag` con `atest_ref != 0`. PPM de 1187 (320×240) cambia en 19 bytes y `8885` queda idéntico. Assets de jugadores PS2 regenerados. Detalle en `docs/motor-3d.md` y `docs/p11m-formato.md`.

- **Cara y pelo montados en hueso 16 (2026-12-26):** verificado contra GS 130952 (jugador nivel 0, cuerpo 1232 Rooney): correspondencias de los 8 vértices rígidos del hueso 16 ajustan la proyectiva 3×4 (0,035 px máx); la cara **1954** coincide con g150 (128×128, 87,2 % píxeles exactos con la textura GS) y el pelo **4021** con g156 (0,28 px medio). Montaje identidad en espacio local: `mundo_bind = inversa(inv_bind[16]) · local`, sin escala/offset. Nueva herramienta `tools/montar_jugador_ps2.py`; previa en `assets/reference/previa_rooney_1232_armado.png`. Detalle en `docs/ps2-jugadores.md`.

- **Integridad por piezas — botines (2026-12-26):** nueva herramienta `tools/verificar_botin_ps2.py`; sobre 1232 (kit 6685, piel 6, botín GS) pasa: 3 secciones, 229 v, 156 t, 2 materiales `n0070_c00/c37` con `blend=1`/`atest_ref=1`, textura 256×256 de 9 mips idéntica al PNG del GS y UV U×2 0.00342..0.65625 × 0.00391..0.99585 igual al draw GS g142. Previa `assets/reference/previa_botin_1232.png`. Detalle en `docs/ps2-jugadores.md`.

- **Forma de botines verificada (2026-12-26):** los trozos 0x70 son VIF1 (c42 2288 B, c43 912 B, c44 1968 B de código VIF); su forma coincide con el draw GS g142: 229/229 UVs presentes y 210/210 vértices rígidos a ≤0,062 px (1/16 px) del GS con proyectiva por hueso (residuo 0,019–0,024 px). Nueva herramienta `tools/exportar_pieza_obj.py`; OBJ/MTL+PNG en `assets/players_ps2/botin_1232.obj` y previa en `assets/reference/previa_botin_1232_obj.png`. Detalle en `docs/ps2-jugadores.md`.

- **Botines vs lector PES 6 (2026-12-26):** `pes6_ps2model.chunk_mesh/triangle_runs` sobre 1232 c42/43/44 da lo mismo que el conversor (164/44/128 índices, 101/32/96 direcciones, 19/9/32 tiras, 156 tri válidos). La forma "tubo" es real: pie en marco de huesos 12/13 + 19 vértices de caña en marco de espinilla 4/5 (y≈133), igual que PES 6 c51; GS g142 n=336, adc=180 → 156 tri. Detalle en `docs/ps2-jugadores.md`.

- **Botín 1232 solo pie (2026-12-26):** `exportar_pieza_obj.py --solo-rigidos` → 202 v, 122 tri, y 12.2..44.6, winding +114/−8/0; OBJ en `assets/players_ps2/botin_1232_pie.obj`, previa en `assets/reference/previa_botin_1232_pie.png`.

- **Previa completa de 1232 (2026-12-26):** `assets/reference/previa_rooney_1232_completo.png`: cuerpo 1232 (kit 6685, piel 6, botín GS, sin overlays) + cara 1954 + pelo 4021 en hueso 16 (2949 v, 3013 tri, 58 mat, 5 tex), vistas 0/35/90/180°, cabeza, piernas/botines, anim 124 t=0,5 s y captura GS. `montar_jugador_ps2.py` verifica por piezas con BOUNDS a 1e-3 y pesos 4093..4096 (como el dato PS2).

- **Corrección montaje cara/pelo (2026-12-26):** la identidad daba cabeza a la mitad y cuello largo; el montaje correcto es el medido en PSP: `local = 2*v + (0,71,0)` en hueso 16 (`mundo = W16_bind*local`). Cara 94 u / cuerpo 689 = 13,6 % coincide con GS g150 41,2/305 px = 13,5 %. `montar_jugador_ps2.py` usa `--escala 2.0 --offset 0,71,0` por defecto; previa completa regenerada en `assets/reference/previa_rooney_1232_completo.png`.

- **Previa PSP animada (2026-12-26):** `psp_malla.py` usaba el hueso `marco` de cada par de tabla 2 para animar (en vez del `padre`), deformando brazos/piernas solo al animar; corregido en PES-PSP (bind con Rb/Tb del marco, SM[padre]). Modelo PSP 1220 original (sin tacos; los tacos son el botín PS2 que kitsserver inyecta) con cara 1534 y pelo 3601 (escala 2, off 0,71,0), animación PSP 124.

- **Corrección de escala PS2 (/16, no /32) (2026-12-26):** el cuerpo PS2 se convertía con posiciones `/32`; el lector canónico del port PES6 (`vif_to_p6m.py`, `bodies_p6m.py`) usa `/16` y reproduce el cuerpo PES6 (body0996 bbox x±379.2, y −18..673.8, z −82.3..57.6; 1232 da exactamente lo mismo). Con `/32` el modelo salía estrecho/estirado (cuello largo). Corregido en `jugador_ps2_a_p11m.py` y `cara_pelo_ps2_a_p11m.py`; cara/pelo a `/16` + offset (0,71,0) en hueso 16 (`montar_jugador_ps2.py --escala 1.0` por defecto). Previa corregida: `assets/reference/previa_rooney_1232_corregido.png` (T-pose 0/35/90/180°, cabeza, botines, anim 124 t=0 y 0,2 s).

- **Cabeza sobre el cuello (2026-12-26):** con las mallas PS2 en `/16`, la cara/pelo van en el hueso 16 con offset `(0,0,0)` (el `(0,71,0)` era de la línea PSP con cuerpo `/32` y la hundía 71 u). El `montar_jugador_ps2.py` usa `--offset 0,0,0` por defecto; previa final `assets/reference/previa_rooney_1232_final.png` (cabeza sentada sobre el cuello/cuello de la camiseta, anim 124 sin deformar).

- **Previa cuerpo sin cabeza (2026-12-26):** `assets/reference/previa_rooney_1232_sin_cabeza.png` (1232 `/16`, kit 6685, piel 6, botín GS, sin overlays; 0/35/180° y anim 124 t=0,2 s). Cabeza retirada por indicación del usuario; pendiente bajarla un poco (~5,8 u: solape mentón-cuello en GS 9,1 u frente a 3,3 u actuales con offset 0).

- **Variantes excluyentes del cuerpo PS2 (2026-12-26):** el VIF trae piel/variantes de manga y media que atraviesan el kit si se dibujan todas. Opción nueva `jugador_ps2_a_p11m.py --ocultar NODO:CATS` (repetible). Para el 1232 con la config del GS 130952 (manga larga) se oculta `0x65:3,4,9,22,23,25` y `0x68:9`; previa sin cabeza limpia en `assets/reference/previa_rooney_1232_sin_cabeza.png.

- **Mangas cortas/interiores fuera (2026-12-26):** el cuerpo PS2 lleva además capas de manga corta/interior que hacían pliegues/cortes en el brazo (`0x68` cat 4 y `0x6b` cat 4). Se ocultan junto al resto: `--ocultar 0x65:3,4,9,22,23,25 --ocultar 0x68:9,4 --ocultar 0x6b:4`; queda la manga larga limpia de la config GS. Previa actualizada `assets/reference/previa_rooney_1232_sin_cabeza.png`.

- **Manga larga limpia (2026-12-26):** la manga larga usa `0x68 c03` (brazo derecho completo + antebrazo izquierdo) y `0x6b c03 + c20` (hombro/brazo izquierdo, espejo exacto del derecho salvo 0,09 u); `0x6b c21/c22/c23` son otras variantes que se superponían (anillos/desniveles) y se ocultan. Filtro final: `--ocultar 0x65:3,4,9,22,23,25 --ocultar 0x68:9,4 --ocultar 0x6b:4,21,22,23`; previa actualizada.

- **Previa manga corta (2026-12-26):** `assets/reference/previa_rooney_1232_manga_corta.png`: kit corto `0x68 c04` + `0x6b c04`, piel de brazos visible, ocultas manga larga (`0x68:3`, `0x6b:3,20,21,22,23`), media corta (`0x68:9`) y rodilla (`0x65:9`).

- **Manga corta completa (2026-12-26):** brazo derecho `0x68 c04`; izquierdo `0x6b c04 + c22` (espejo exacto del derecho, error ≤0,07 u; faltaba `c22`, 0x16). Filtro: `--ocultar 0x65:9 --ocultar 0x68:9,3 --ocultar 0x6b:3,20,21,23`. Previa corregida `assets/reference/previa_rooney_1232_manga_corta.png`.

- **Previa 3 tipos de media (2026-12-26):** `assets/reference/previa_medias_3_tipos_pes2021.png` con `default_body_socks_short/middle/long.p6m` del port PES6 (PES 2021): borde superior de media en y≈193 (corta), 214 (media) y 251 (larga). El 1232 PS2 solo trae media (c09, y217) y larga (c10, y257); la corta necesita fuente PES 2021 o generar piel de pantorrilla.

- **Medias PES 6 injertadas en 1232 (2026-12-26):** PES 6 PS2 `body0996` trae las 3 medias: cat 5 larga (y≈262), cat 6 media (y≈217) + piel rodilla `0x65` cat 6, cat 7 corta (y≈155) + piel pantorrilla `0x65` cat 7 (y 148..262), las 3 con 184 tri. Nueva herramienta `tools/injertar_media_pes6.py` (UV V invertida: PES6 v 0..0.25 → PES2011 v 0.74..1.0). Previa de los 3 tipos sobre 1232 en `assets/reference/previa_medias_3_tipos_1232.png`; modelo de media corta `r1232_media3.p11m` (1981 v/1758 tri, validado).

- **Media corta nativa 1232 (2026-12-26):** la pierna correcta en uniforme de media corta es la nativa `0x68 c09` (hasta y217) + piel de rodilla `0x65 c09` (y206..257) + muslo `0x65 c05`; la mezcla con piel PES6 cat7 (pantorrilla y148..262) abulta la rodilla porque el muslo es de 1232 y la pantorrilla de PES6. Filtro: `--ocultar 0x65:3,4,22,23,25 --ocultar 0x68:4,10 --ocultar 0x6b:4,21,22,23`. Previa `assets/reference/previa_rooney_1232_media_corta_nativa.png`.

- **V de piel PES6 (2026-12-26):** la piel `0x65` de PES 6 comparte orientación V con la textura 256x128 de PES 2011 (sin invertir); solo la media `0x68` invierte V. `injertar_media_pes6.py` corregido; previa de 3 tipos regenerada `assets/reference/previa_medias_3_tipos_1232.png` (pierna correcta, sin abultamiento).

- **Medias 1/2 nativas y corta PES6 corregida (2026-12-26):** el 1232 ya trae las medias larga (`0x68 c10`, y70..257) y media (`0x68 c09`, y70..217), con su orientación UV correcta (v 0,7422..0,9348; v alta = tobillo, zona rojo-arriba/negro-abajo del kit 6685). Solo falta la corta (tipo 3): se injerta `0x68 cat 7` (y70..155, 36 tri) + piel `0x65 cat 7` (y148..262, 148 tri) de PES 6 `body0996`, conservando muslo nativo `0x65 c05` y ocultando medias nativas y rodilla nativa `0x65 c09`. La media PES 6 se remapea linealmente al rectángulo UV nativo (u 0,7207..0,9473 → 0,6208..0,9958; v 0,0011..0,2461 → 0,7422..0,9348), sin invertir V. `injertar_media_pes6.py` actualizado (tipos 1/2 nativos; tipo 3 con P6M). Previa 3 tipos `assets/reference/previa_medias_3_tipos_1232.png`.

- **Media corta con recorte nativo (2026-12-26):** la media corta PES6 `0x68 cat 7` (solo 36 tri, 2 anillos) se veía como un tubo suelto frente a las nativas (94 tri); la corta ahora usa el **recorte de `n0068_c09` nativo** hasta su anillo de pantorrilla existente (`y<=156.1`: anillos de tobillo 70..74 y pantorrilla 151.9..156.1; 28 v/24 tri, sin vértices nuevos, conserva forma/pesos/esqueleto nativos). Las UV V del recorte se remapean del tramo nativo v 0,841..0,935 al atlas completo de media v 0,7422..0,9348 (mismo rango que PES6 cat 7; puño rojo arriba). La piel de pantorrilla/rodilla sigue siendo `0x65 cat 7` de PES 6 `body0996` (118 v/148 tri, UV sin cambios). `injertar_media_pes6.py` actualizado; previa 3 tipos regenerada (`assets/reference/previa_medias_3_tipos_1232.png`) y verificada a 0/90/180/270°.

- **Borde de la media corta soldado a la piel PES6 (2026-12-26):** la piel PES6 cat 7 es 1-2 u más ancha que el anillo superior de `n0068_c09`, y en vista lateral la piel asomaba por el borde de la media. El recorte nativo mapea sus 6 puntos por pierna del anillo `y>=140` a las coordenadas exactas del anillo inferior de la piel PES6 (mismos ángulos, 6 puntos/pierna), quedando el borde continuo; sin cambios en normales, UV (v remapeada) ni pesos. Verificado a 0/90/180/270°; previa regenerada.

- **Borde de media corta inclinado como puño nativo (2026-12-26):** el recorte por el anillo `y<=156` daba un borde casi horizontal (solo 4 u de desnivel y más bajo delante) que se veía como un corte. Ahora el borde de la media corta y el anillo inferior de la piel PES6 se inclinan con la pendiente del puño superior de `n0068_c09` (anillo de rodilla v<0,75/y>190: regresión y-z da k=0,178, más alto delante), quedando un arco que envuelve la pantorrilla; anclaje en el mismo anillo de 6 puntos/pierna (sin cambiar x/z). Verificado a 20/90/270°; previa 3 tipos regenerada.

- **Contorno continuo de la media corta (2026-12-26):** el anillo inferior real de la piel PES6 tiene un pico lateral (`x±67,2, y=148`, 4 u por debajo del resto) que producía recortes en punta. Se ajusta el plano mínimo-cuadrado del anillo (`y = 152,59 - 0,0622·z`, simétrico en x) y se aplica a la piel PES6 y al borde de la media corta (mismos 6 puntos/pierna, sin tocar x/z): borde continuo en un plano, sin picos. Vuelve a la forma plana anterior (no la inclinación del puño de rodilla de `57fccc3`). Verificado a 20/90/270°; previa regenerada; commit siguiente.

- **Media corta: aprobada provisionalmente (2026-12-26):** el usuario da por buena la media corta (recorte nativo c09 + piel PES6 cat 7 con borde en plano continuo). **Pendiente: `inner`** (camiseta interior / manga interior) sobre el cuerpo PS2; no implementado todavía.

- **Inventario de accesorios y configuraciones PS2 (2026-12-26):** herramienta `tools/listar_partes_ps2.py` (`--catalogo`, `--cuerpo ID`, `--familias`, `--todo`) sobre los 73 cuerpos reales (151 entradas: 78 vacias de 1632 B) y catalogo en `docs/ps2-accesorios-config.md`. Accesorios: brazalete capitan `0x6c c21/23`; polaina `0x71 c11` (geometria = muslo `0x65 c05`); muñequeras `0x71 c28/29`; cintas/vendaje muñeca `0x71 c33/34`; guantes portero `0x7b c01` + puños `c31`; botin `0x70 c00` + tacos `c37`. Config: manga larga `0x68 c03` + `0x6b c03+c20`, corta `0x68 c04` + `0x6b c04+c22` (c21/c23 variantes); medias `c10` larga / `c09` media + pie `c12/c24` duplicado UV; cuello `c30`; overlays `0x6a c06`, `0x79 c17`, `0x6d c15`, `0x6e c13/14`, `0x82 c03/04`, `0x41a c09/10` (insignia 32x32 img0 de 6383, GS g148); `0x7c/0x7d` solo en 7 cuerpos. 8 familias de cuerpos. No hay snood/cuello, vendaje cabeza/dedo, tobillera ni inner en PES 2011 PS2.

- **Banda del cuello desde PES 6 PS2 (2026-12-26):** PES 2011 PS2 no trae snood; se extrae de PES 6 PS2 `body0996` `0x71 c16` (45 v/51 tri, y 587..670, x±40.4, z -43.9..36, UV kit u 0.9395..0.998 v 0.2216..0.3078, mismo comportamiento que los accesorios 0x71 de PES 6). Nueva herramienta `tools/injertar_accesorio_pes6.py --tipo cuello`; probada sobre 1232 (34 secs, validado; previa local `assets/reference/previa_rooney_1232_cuello_pes6.png`). `jugador_ps2_a_p11m.py --accesorios` añade textura de kit a los nodos `0x71/0x6C` (polaina, muñequeras, cintas, brazalete). Guantes `0x7b c01/c31` confirmados como guantes para el frío/portero presentes en el cuerpo desde el inicio (c01 rígido a mano 17/18; c31 mezcla antebrazo 14/15 + mano). Manos del cuerpo 1232 `0x65 c02/c32` rígidas a hueso 17/18; las **manos deformables** son la entrada PS2 **6246** (4 bloques, 9 morphs; igual a PSP 6279) y la **mano fija** la 6245 (6 LODs), fuera del cuerpo.

- **Banda del cuello siempre negra (2026-12-26):** en PES 6 la UV de `0x71 c16` cae en una zona negra del kit; al aplicar el atlas de PES 2011 caía sobre tela del kit (rojo). `injertar_accesorio_pes6.py --tipo cuello` fuerza color negro (0.05) con la textura solo como sombreado; previa regenerada `assets/reference/previa_rooney_1232_cuello_pes6.png`.

- **Banda del cuello dentro del cuello/camisa (2026-12-26):** `injertar_accesorio_pes6.py --tipo cuello` calcula el perfil del borde de `n0068_c30` por sector de 15° (altura del borde y radio interior) y limita toda la banda a radio <= interior - 2.5: queda metida dentro del cuello/camisa y solo asoma por encima del borde, sin atravesarlo. Verificado con cara 1954/pelo 4021 a 0/25/45/70/90/180°. Guantes `0x7b` confirmados por el usuario como malla de guantes para el frío (siempre negros) sobre las manos normales; `jugador_ps2_a_p11m.py --accesorios` los pinta negros.

- **Guantes de frío y de portero son distintos (2026-12-26):** guantes para el frío = malla negra en el cuerpo, `0x7b c01` (manos, rígida a 17/18) + `c31` (puños, mezcla 14/15+17/18). Guantes de portero = entrada PS2 **6246 bloques 2 y 3** (modelo de mano deformable, nodo `0x7b cat 0`, una mano por bloque, 9 morphs; equivale a PSP 6279), fuera del cuerpo. Corregido en `docs/ps2-accesorios-config.md`, `tools/listar_partes_ps2.py` y comentario de `jugador_ps2_a_p11m.py`.

- **Reglas de guantes (2026-12-26):** portero = solo guantes de portero (entrada PS2 6246 bloques 2/3, nodo 0x7b cat 0); el portero NO carga los guantes para el frío del cuerpo (`0x7b c01/c31`). Jugadores de campo = guantes para el frío `0x7b c01/c31` (negros, sobre manos normales) según su configuración. Los de portero nunca en jugadores. Documentado en `docs/ps2-accesorios-config.md` y en la ayuda de `--accesorios`.

- **Guantes de portero solo a la posición de portero (2026-12-26):** únicamente el portero usa la entrada 6246 bloques 2/3 (nodo 0x7b cat 0) y no carga los guantes para el frío del cuerpo; los jugadores de campo usan 0x7b c01/c31 según configuración.

- **Cuerpos P6M en assets/bodies (2026-12-26):** decision del usuario: el motor grafico usara modelos **P6M** de cuerpos en `assets/bodies/` (copiados los 149 `bodyNNNN.p6m` de `PES6-RECOMP-PSP/tmp/bodies_p6m_pc`, 33 MB, ignorados por git). Anadido `bodies/` a `tools/estructura_assets.py` y `docs/estructura-assets.md`. Pendiente: lector P6M en `runtime/render` (portar/adaptar el de PES6) para SKEL/GEOM/TEX y visibilidad por categorias; los cuerpos PS2 `.p11m` de `assets/players_ps2/bodies` quedan como referencia/conversion.

- **Correccion assets/bodies: cuerpos PES 2011 PS2 en P6M (2026-12-26):** los 149 P6M de PES 6 PC se retiraron (no eran los pedidos). Nueva herramienta `tools/cuerpo_ps2_a_p6m.py` convierte los 73 cuerpos reales de PES 2011 PS2 (`0_text.afs` 1185-1335) a `assets/bodies/body<ID>.p6m` (19 huesos t1_00..t1_18 del SKEL PS2, GEOM vfmt skin con normales/UV/joints/pesos u8 suma 128, secciones por (nodo,categoria), material default sin texturas). 73/73 validados con `validate_p6m_layout` y relectura `p6m_lib`; 1232 = 3034 v / 3151 t / 62 secciones (188 592 B). Documentado en `docs/estructura-assets.md`.

- **Correccion formato de cuerpos: .p11m, no P6M (2026-12-26):** el proyecto usa `.p11m`/`.p11p`, no P6M. Retirados los P6M de `assets/bodies` y la herramienta `cuerpo_ps2_a_p6m.py`; `assets/bodies/` contiene ahora los 73 cuerpos PES 2011 PS2 en `.p11m` (`<ID>.p11m`, escala `/16`, 62 secciones y 3034 v en 1232; `assets/players_ps2/bodies` regenerado igual). `tools/estructura_assets.py` y `docs/estructura-assets.md` corregidos.

- **Cuerpos assets/bodies con piel 6 y kit Manchester United 6685 (2026-12-26):** 73/73 `assets/bodies/<ID>.p11m` regenerados con `--kit 6685 --piel 6 --botin assets/reference/botin_ps2_gs_upload.png --sin-overlays` y filtro manga larga/media larga (`--ocultar 0x65:3,4,9,22,23,25 --ocultar 0x68:9,4 --ocultar 0x6b:4,21,22,23`); previa `assets/reference/previa_cuerpo_p11m_mu_1232.png`.

- **Final de manga sin atravesar (2026-12-26):** en manga larga la piel de muñeca `0x65 c26/c27` (x 286..316) queda bajo el puño (la manga acaba en x≈299) y asomaba por el borde superior del puño; `0x65 c28/c29` empiezan en x≈299 (borde del puño). Filtro de manga larga corregido a `--ocultar 0x65:3,4,9,22,23,25,26,27 --ocultar 0x68:9,4 --ocultar 0x6b:4,21,22,23`; 73/73 `assets/bodies` regenerados y previa `assets/reference/previa_cuerpo_p11m_mu_1232.png` actualizada.

- **Reglas para el modelo PES 2011 PS2 (2026-12-26):** mismas reglas de configuracion y accesorios que el modelo anterior (mangas, 3 medias, botin/tacos, brazalete, polaina, muñequeras, cintas, guantes de frio 0x7b c01/c31 solo jugadores de campo segun config, guantes de portero 6246 bloques 2/3 solo posicion de portero y el portero sin guantes de frio, banda del cuello negra PES6 adaptada, insignia/overlays). **Inner:** se tomara de PES 6 pero adaptado (en PES 6 PC `add_inner.py` duplica piel de brazo 3/31 y muñeca 34/35 como cats 54/55 con offset radial; en PES 2011 PS2 hay que adaptarlo a sus categorias 0x65 y UV/kit); no puede pasar tal cual. Documentado en `docs/ps2-accesorios-config.md`.

- **Inner PES 6 adaptado al cuerpo PES 2011 PS2 (2026-12-26):** nueva herramienta `tools/injertar_inner_pes6.py` (puerto de `PES6 add_inner.py` + `runtime/common/inner.c`): `0x65 c54` (copia de brazos `0x65 c04`, max|x|>=140, offset radial -4..1.5), `0x65 c55` (copia de muñecas `0x65 c26/c27` cortada en |x|<=298), piel tras el puño `0x65 c28/c29` nativa (o `c56` generada en |x|>=298 si falta), UV cilíndricas por triángulo y textura 128x256 = color dominante de mangas del kit (#d62c31 en 6685) × `inner_shade` de PES 6. Aplicado a los 73 `assets/bodies/*.p11m` (73/73 con c54/c55); `jugador_ps2_a_p11m.py` mapea nodo 0x0 (1193) a kit. Previa demo manga corta+inner `assets/reference/previa_inner_1232.png`. Documentado en `docs/ps2-accesorios-config.md`.

- **Banda de frío y media corta adaptadas al cuerpo con inner (2026-12-26):** `injertar_accesorio_pes6.py --tipo cuello` verificado sobre los `assets/bodies/1232.p11m` actuales (con inner): sigue ajustando al perfil de `n0068_c30` y queda negro. `injertar_media_pes6.py --tipo 3` añade `--origen` para tomar `n0068_c09` del cuerpo completo cuando el destino no lo trae (config manga larga) y conserva texturas/inner; crea piel PES6 cat 7 (118 v/148 tri) + recorte nativo c09 (28 v/24 tri). Demo combinada manga corta + inner + banda + media corta en `assets/reference/previa_inner_cuello_media_corta_1232.png` (validada, render 1232).

- **Manos deformables y guantes de portero deformables PS2 (2026-12-26):** nueva herramienta `tools/manos_ps2_a_p11m.py`: entrada PS2 6246 → `assets/bodies/manos_deformables.p11m` (bloques 0/1: mano dcha 0x65 hueso 18, izq 0x65+0x71 hueso 17; 406 v/435 tri) y `assets/bodies/guantes_portero_deformables.p11m` (bloques 2/3: 0x7b cat0 huesos 18/17; 186 v/300 tri), con SKEL de 19 huesos de los cuerpos, bind mundial y peso 4096. Regla: jugadores de campo usan mano deformable y ocultan manos estáticas del cuerpo; porteros usan guantes de portero deformables (solo posición de portero) y no guantes de frío. Previa `assets/reference/previa_manos_deformables_vs_guantes_portero.png`.

- **Piel 0 en bodies/manos (2026-12-26):** las paletas 6..11 de 6383 son las 0..5 con la tira de guantes negra (u 0.14..0.26) y en las manos dejaban dedos de piel asomando; se regeneraron los 73 `assets/bodies/*.p11m` con `--piel 0` (kit 6685 + botin) + inner (73/73) y `manos_deformables.p11m` / `guantes_portero_deformables.p11m` con `--piel 0`. Previews `previa_cuerpo_p11m_mu_1232.png` y `previa_manos_deformables_vs_guantes_portero.png` actualizadas.

- **Guantes de portero con puño y guantes de frío completos (2026-12-26):** `manos_ps2_a_p11m.py` añade `--frio`: `guantes_portero_deformables.p11m` = bloques 2/3 + puños `0x7b c31` del cuerpo (268 v/370 tri, cubre muñeca); `guantes_frio.p11m` = `0x7b c01+c31` estáticos (256 v/280 tri; malla negra sobre mano y muñeca, dedos de piel como el original). Previa `assets/reference/previa_manos_deformables_vs_guantes_portero.png` (3 filas: manos deformables piel, guantes de frío, guantes de portero).

- **Guantes de frío = paleta de piel +6; 0x7b = guante de portero estático (2026-12-27):** corregido: los guantes para el frío no son malla; son los tonos 6..11 de la piel (tira negra de 6383) sobre las manos normales (`manos_deformables_frio.p11m`, `--piel 6`). `0x7b c01+c31` es el guante de portero estático (mismo contorno que 6246 bloques 2/3), renombrado `assets/bodies/guantes_portero_estaticos.p11m`; ya no se exporta como guantes_frio. Previa corregida `assets/reference/previa_guantes_frio_y_portero.png` (arriba paleta+6, abajo portero deformable+puños).

- **Integridad de manos/guantes deformables (2026-12-27):** fallo en `manos_ps2_a_p11m.py`: el indice de cada trozo se acumulaba entre rachas (`idx=[]` fuera del bucle `for run in runs`), cosiendo rachas consecutivas con triangulos falsos (435 tri en vez de 398; bordes no-manifold y triangulos de area cero en 0x71). Corregido: cada racha es una tira independiente con su paridad reiniciada (igual que `jugador_ps2_a_p11m.py` y `cara_pelo_ps2_a_p11m.py`). Regenerados: `manos_deformables.p11m` / `manos_deformables_frio.p11m` (406 v/350 tri; 48 degenerados omitidos), `guantes_portero_deformables.p11m` (268 v/304 tri: 234 de bloques 2/3 + 70 puños c31). Comprobado: 0 no-manifold, 0 triangulos degenerados/de area cero en todas las secciones, V-E+F = 2*componentes. Previa de frio corregida (cuerpo sin `--accesorios` para no superponer 0x7b): `assets/reference/previa_guantes_frio_y_portero.png` (3 filas: manos piel 0, frio paleta +6, portero deformable + puños).

- **Inner original y guante de portero 6246 bloques 2/3 sin puño estático (2026-12-27):** revertido el recorte/limite del inner (`injertar_inner_pes6.py` igual que antes: `INNER_CUFF=298`, c54 372 v/124 t, c55 120 v/40 t; 73/73 `assets/bodies/*.p11m` regenerados). El error era el guante: `guantes_portero_deformables.p11m` vuelve a ser solo 6246 bloques 2/3 (186 v/234 tri, 2 secs) SIN el puño estático `0x7b c31` del cuerpo (ese puño se añadió mal y solapaba inner/manga). Bloques 2/3 empiezan en x≈307.6, después del inner (x<=298) y de la manga (x≈299.3): queda visible la banda de piel de muñeca `0x65 c28/c29` (≈299.3..307.6) antes del guante, como la referencia; `guantes_portero_estaticos.p11m` (0x7b c01+c31) queda solo como exportación estática opcional. Previa `assets/reference/previa_guantes_frio_y_portero.png` (manga larga + inner, manos/frío/portero) y `previa_inner_guante_portero_1232.png`.

- **Guante de portero como el modelo PSP original (2026-12-27):** siguiendo `PES-PSP/kitserver11/docs/manos_fijas.md` §16-17 (`mano_muneca_portero.py`/`mano_pieza_muneca.py`), el guante de portero deformable (6246 bloques 2/3) va acompañado de la pieza del guante estático del cuerpo (`0x7b c31`, anillo de muñeca/puño) para cubrir la muñeca; `guantes_portero_deformables.p11m` vuelve a 268 v/304 tri (bloques 2/3 + c31). El inner queda en su versión original (`INNER_CUFF=298`, 73/73 cuerpos sin cambios). Previas `assets/reference/previa_guantes_frio_y_portero.png` y `previa_inner_guante_portero_1232.png` actualizadas.

- **Correccion: sin reglas de visibilidad inventadas para el inner (2026-12-27):** PES 2011 PS2 original no trae inner; `0x65 c54/c55` es una capa derivada de PES 6 (`add_inner.py`: duplicado de la piel `0x65 c04/c26/c27` con offset radial -4..+1.5 y corte c55 en |x|<=298), no una malla original PS2, asi que su forma con inner no es "la forma original del brazo" de PES 2011 PS2 (la forma original del brazo es la piel nativa c04/c26/c27). Retiradas de la documentacion las reglas inventadas de ocultar el inner en manga larga o c55 con el puno (no salen de ningun dato original); `injertar_inner_pes6.py` queda con el algoritmo PES 6 exacto (sin clamp ni recorte) y 73/73 `assets/bodies/*.p11m` con ese inner. El puño/guante sigue como el modelo PSP original (6246 bloques 2/3 + pieza estatica 0x7b c31). Pendiente resolver el cruce c55-puño solo con evidencia del modelo original.

- **Inner = duplicado exacto de la piel con la forma PES 2011 (2026-12-27):** `injertar_inner_pes6.py` ya no aplica el desplazamiento radial de PES 6 (-4..+1.5); c54/c55 son copia exacta de la piel nativa `0x65 c04/c26/c27` de PES 2011 (misma posicion/normal/pesos; c55 cortada en |x|<=298), con UV cilindricas y textura inner. Asi el inner no deforma el brazo ni sobresale del puño del guante (`0x7b c31`: margen minimo -1.27 u, 0 muestras fuera; antes 6/80 fuera hasta 0.40 u). 73/73 `assets/bodies/*.p11m` regenerados; previas `previa_guantes_frio_y_portero.png` y `previa_inner_guante_portero_1232.png` actualizadas.

- **Forma original del brazo y corte de c55 en el anillo nativo c28/c29 (2026-12-27):** verificado en el cuerpo 1232: el brazo original de manga corta es `0x65 c04` + `0x65 c26/c27` (el anillo final de c04 coincide exacto con el inicial de c26/c27: distancia 0.0), y `0x65 c28/c29` son el duplicado del tramo final de c26/c27 que usa la manga larga (empiezan en +298.892/-298.960, a <=0.02 de c27/c26). La imagen con muñeca "retorcida" sale de dibujar a la vez las variantes solapadas c26/c27 y c28/c29 (no es la forma ensamblada original). El inner sigue siendo copia exacta de c04+c26/c27 (posiciones/normales/pesos identicos, diff 0), pero c55 se corta ahora en el anillo nativo de c28/c29 derivado del cuerpo (1232: +298.892/-298.960; si no hay c28/c29, 298/-298) en vez de 298 fijo: c55 132 v/44 t, continuidad exacta con la piel nativa. 73/73 `assets/bodies/*.p11m` regenerados; previas de manga corta + inner actualizadas.

- **Previa original PSP 1220 manga corta vs modelo actual (2026-12-27):** nueva herramienta `tools/psp_cuerpo_previa.py` (lee la entrada 1220 extraida de `0TEXT.cpk` con `pes6_models`/`psp_malla` de PES-PSP, calcula bind world por CALL/slots con escala int16/32768*1024 y genera `.p11m` con colores planos por nodo para comparar geometria; config manga corta = camiseta 0x68 c00/c30/c04, mangas 0x82 c04 y 0x6b c04+c22, piel 0x65, pantalon/cintas, botin 0x70, manos fijas chunks 12/17 con huesos 17/18; 2026-12-28: antes estaban cruzadas). Previa `assets/reference/previa_psp_original_vs_este.png`: PSP 1220 original (1141 v/1550 t seleccionados) es una malla mas delgada y baja (brazo PSP y 596..615 vs PS2 567..630; manga corta PSP termina en x≈129.8 vs PS2 178.8; mano PSP x≈±331 vs PS2 ±379); el inner no existe en PSP. Sirve para contrastar la forma PS2 1232 + inner actual con la forma original PSP.

- **Correccion de escala en previa PSP 1220 (2026-12-27):** la primera previa con `posiciones int16/32768*1024` (raw/32) deformaba el cuerpo PSP a la mitad de anchura; `tools/psp_cuerpo_previa.py` usa ahora `int16/32768*2048` (raw/16, misma escala que PS2): bounds PSP 1220 (-365.4,-1.3,-76.0)..(364.9,673.8,57.6), equivalentes a PS2 1232. Previa `assets/reference/previa_psp_original_vs_este.png` regenerada: PSP original tiene hombros/brazos algo mas estrechos y baja poligonía (1141 v/1550 t seleccionados), manga corta termina antes y mano algo mas corta; el resto de proporciones coincide con PS2 1232 + inner.

- **Confirmacion modelo PS2 y corte del inner (2026-12-27):** el cuerpo PS2 1232 es la forma valida; el inner (`0x65 c54/c55`) duplica la piel nativa `0x65 c04/c26/c27` con sus mismas posiciones/normales/pesos (respetando las arrugas del modelo PS2, diff 0 en triangulos internos) y c55 se corta en el anillo de `c28/c29` (+298.892 / -298.960), antes de terminar la muñeca (la piel nativa llega a ±316).

- **Inner copia las arrugas de la piel PS2 y corte antes de la muñeca (2026-12-27):** confirmado que el cuerpo PS2 1232 es valido y no se deforma; `0x65 c54/c55` duplica exactamente `0x65 c04/c26/c27` (mismas posiciones/normales/pesos, diff 0 en triangulos completos, conservando las arrugas) y c55 se corta en el anillo nativo de c28/c29 (+298.892/-298.960), antes de terminar la muñeca. `guantes_portero_deformables.p11m` vuelve a solo 6246 bloques 2/3 (186 v/234 tri, sin el puño estatico 0x7b c31): manga/inner terminan en ~298-299, se ve la piel de muñeca c28/c29 (~299..307.6) antes del guante (empieza ~307.6), igual que la referencia. Previas `previa_guantes_frio_y_portero.png` y `previa_inner_guante_portero_1232.png` actualizadas.

- **Inner copia completa de c04 (sin borde puntiagudo) (2026-12-27):** retirado el filtro `max|x|>=140` de `injertar_inner_pes6.py`: c54 copia los 131 triangulos completos de `0x65 c04` (393 v/131 t; antes 124 t), con lo que el inicio de la manga corta no queda con borde recortado/puntiagudo; c55 132 v/44 t cortada en el anillo c28/c29 antes de terminar la muñeca. 73/73 `assets/bodies/*.p11m` regenerados; previa antigua de manga corta `previa_inner_guante_portero_1232.png` sustituida por la actual (manga larga + inner + portero 6246 bloques 2/3, piel visible antes del guante).

- **Brazo completo en el inner: incluir c22/c23 (2026-12-27):** el hueco/pico flotante de la manga corta era una pieza de piel que faltaba: la piel del brazo en 1232 es `0x65 c04` + `0x65 c22` + `0x65 c23` (c22/c23 completan el brazo); `injertar_inner_pes6.py` duplica ahora las tres secciones en c54 (507 v/169 t) ademas de c55 (132 v/44 t) y el corte en c28/c29. Verificado contra la piel PS2 original completa (misma silueta, sin hueco ni pico); 73/73 cuerpos regenerados; previas `previa_inner_1232_actual.png` y `previa_inner_vs_piel_original_1232.png` actualizadas.

- **Reorganizacion de assets: `assets/body` y `assets/animations/body` (2026-12-27):** `assets/bodies/` pasa a `assets/body/` (73 cuerpos PS2 con texturas + inner anterior + 4 piezas de manos/guantes); las 212 animaciones PS2 salen de `assets/players_ps2/animations/` y pasan a `assets/animations/body/` (solo `.p11m` tipo animacion: SKEL + ANIM v2, sin geometria). `assets/players_ps2/bodies/` sigue como cuerpos PS2 sin texturas. Actualizados `tools/estructura_assets.py`, `tools/verificar_ps2_jugador.py --anims`, `tools/psp_cuerpo_previa.py --skel` y la documentacion de estructura/motor/jugadores.

## 2026-12-27: menos CPU en el GE (índices por paso en shader, display list en línea)

- **Índices como número de vértice y paso en el shader (`ge_pull.vert`, `ge_vk.c`)**: los trozos crudos de `g_raw` se alinean al mínimo común de 4 y el tamaño de vértice (`vsz`), los comandos guardan `raw_stride` y el índice es un número de vértice relativo a la base del comando; `ge_pull.vert` calcula `voff = pc.raw.x + gl_VertexIndex * pc.raw.y`. El CPU deja de multiplicar cada esquina por el paso; en `u16` indexado nativo (el caso dominante) con sesgo 0 se copia el índice con `memcpy` y con sesgo distinto se suma en un bucle sobre `uint16_t` alineado. El índice `u16` depende ahora del número de vértices de la fusión, no de los bytes de la malla (los draws bajan 3,4 %).
- **Sin `g_corners` en primitivas indexadas nativas (`ge_vk.c`)**: se lee el buffer de índice dos veces (mín./máx. y relleno) en vez de escribir y releer `g_corners`; solo las tiras/abanicos planos expandidos conservan la lista temporal. En `draw_prim` la cache de estado evita `vformat_decode` en los aciertos.
- **Camino caliente en línea (`ge.c`, `ge_vk.c`)**: `rd32` de la display list lee con `PSP_HOST` bajo `PSP_MEM_FAST` (32 M comandos en la prueba), `ge_host_ptr` hace la comprobación de región de RAM/VRAM/scratch en línea para framebuffer, texturas y vértices, `matrix_data` compara bits sin `memcmp`/float y el histograma de opcodes solo se cuenta con `PES11_GE_OPHIST` (informe `ge texture memo` sigue igual: 174 594 reutilizadas / 223 467 resueltas en 12 000 vblancos).
- **Diagnóstico**: con `PES11_GL_TIMING=1` el informe del GE incluye ahora `ge vk timing: copy …, record+submit …, gpu wait …` cuando termina el host (también en headless).
- **A/B real en Adreno 650, headless local** (EBOOT, ISO y savedata del dispositivo; `PES11_VK_LIB=/system/lib64/libvulkan.so`, 480x272, escala 1, PAD que entra en amistoso, `taskset -c 0-3`, `nice -n 19`, 22 000 vblancos, mismo estado de juego, capturas cada 3 000):
  - Base (HEAD `95404b4`) y cambio: 13 452 763 primitivas en los dos; draws 1 161 057 → 1 121 818 (−3,4 %); 325 subidas de textura, 24 pipelines y 6 952 presents iguales.
  - `ge_cpu` 23,881 → 20,787 s (−13,0 %), `ge_wait` 13,127 → 11,380 s (−13,3 %), `proc_cpu` 97,537 → 92,606 s (−5,1 %), pared 106,069 → 101,707 s (−4,1 %); `flush` 11,995 → 11,419 ms y `submit` 909 → 826 ms (cambios de la misma pasada, no aislados).
  - Capturas en 3000, 6000, 9000, 12000, 15000, 18000 y 21000: **7/7 idénticas píxel a píxel**. `PES11_PULL_CHECK=1` en 12 000 vblancos sin errores de rango; 12 000 vblancos con `PES11_SHOTS=3000` dan las 4 capturas idénticas a la base.
  - Desglose medido por muestreo temporal antes de los cambios (12 000 vblancos): `gl_draw_pull_ex` ~3,4 s de los ~6,0 s del hilo GE con muestreo, de ellos ~1,6 s copia de vértices, ~0,7 s estado/bloques de transformación y ~0,9 s esquinas/índices; el resto (1,56 s con `PES11_GE_NODRAW=1`) es lectura de las listas y `matrix_data` (8,8 M de cambios en la prueba). Se probó una cache de vértices en GPU con verificación `memcmp` (16 MB, asignador buddy y LRU): el `memcmp` por primitiva costaba ~1,4 s y su ventaja no compensaba; se descartó.

## 2026-12-27: el motor gráfico propio se llama P11VK

- `runtime/render/` pasa a llamarse **P11VK**: será el motor gráfico propio del proyecto. Decisión: P11VK sustituye a GE en el juego para **caras, peinados y modelos PS2** (únicamente él los dibuja); GE deja de encargarse de esas piezas. P11VK ya lee `.p11m` con vfmt 0/1/2, SKEL, ANIM v2, TEX y skinning GPU; falta montar caras/pelo en runtime sobre el hueso 16 e integrarlo en el host retirando esos draws de GE.

## 2026-12-27: P11VK monta caras y pelo en runtime (hueso 16)

- `runtime/render/render.c|h`: nueva API `render_mesh_load_mounted`/`render_mount` para cargar un cuerpo PS2 vfmt 1 con SKEL y montar piezas vfmt 2 (cara, pelo) en un hueso con la transformación exacta de `montar_jugador_ps2.py` (doble precisión, normales i16, peso 4096 al hueso), fusionando geometría/materiales/texturas antes de subir la malla. `tools/render_test` admite `--cara`, `--pelo`, `--hueso`, `--escala`, `--offset`.
- Prueba lavapipe 320x240 con `assets/body/1232.p11m` + cara 1954 + pelo 4021 y animación 124 pista 0 t=0,5: 2993 v, 2505 t, 46 mats, 6 tex, 27 draw calls; PPM idéntico byte a byte al del montaje offline `montar_jugador_ps2.py`. Falta integrar P11VK en el host y retirar de GE los draws de caras, peinados y modelos.


## 2026-12-27: montaje de cara/pelo medido en el juego headless (identidad en hueso 16)

- **Volcado GE del juego real:** `runtime/common/ge.c` añade `PES11_GE_DUMP=archivo` (+ `PES11_GE_DUMP_AT`, `PES11_GE_DUMP_N`, `PES11_GE_DUMP_TEX=dir`): escribe cada primitiva dibujable de esos vblancos con vtype, vaddr/iaddr, textura, matrices de mundo/vista/proyección, las 8 matrices de hueso y los bytes crudos de los vértices. `tools/ge_drawdump.py` (nuevo) lo lee, decodifica con skinning y exporta a OBJ. Probado en los vblancos 15000 (túnel) y 21000 (alineación) del amistoso headless.
- **Medición:** en ambos vblancos (4 y 6 jugadores) la matriz de mundo de cada draw de cara (`vtype 0x001122`, textura 128x128) es exactamente igual (dif 0.0) a la matriz de paleta del hueso de cabeza que skinna el cuello del cuerpo, y pelo, ojos (8x8), piel de cabeza y cara comparten la misma matriz. En el juego las posiciones int16 se decodifican /32768 y las mallas locales usan `int16/16` (el chunk 0 del cuerpo 1220 coincide byte a byte con los vértices del volcado), así que los `.p11m` PS2 `/16` ya están en unidades de modelo y el montaje es la **identidad** en el hueso 16 (escala 1, offset 0).
- **Causa de la previa rechazada:** `assets/players_ps2/faces/*.p11m` y `hair/*.p11m` estaban generados con el conversor `/32` anterior (1954 medía 47,16 u en vez de 94,31 u; el cambio a `/16` del 26/12 no regeneró esos assets). Regenerados los 1 681 + 1 600 con `cara_pelo_ps2_a_p11m.py` `/16`: 1954 = 94,31 u, 4021 = 91,38 u; cara/cuerpo 13,7 % acorde al GS 130952 (13,5 %) y al juego real (cara 12,31 u / jugador 91,1 u = 13,5 %). `montar_jugador_ps2.py` y `runtime/render` mantienen escala 1 y offset 0; su docstring ya refleja la medición.
- **Herramientas:** `tools/render_test` añade `--centro x,y,z` y `--radio R` (encuadre fijo); `tools/previa_jugador_p11vk.py` (nuevo) genera la hoja de contactos P11VK (4 vistas + 2 de cabeza). Previa regenerada `assets/reference/previa_rooney_1232_p11vk_cara_pelo.png`; runtime y offline dan el mismo PPM (sha256 `3eaf2d0a…`, 320x240, anim 124 t=0,5). Pendiente: asignar a las secciones de piel de la cara (nodos `0x66/0x76/0x73/0x67`) la textura global de piel que usa el juego, en vez de la 128x128 embebida.

- **Previa sin textura y malla verde (2026-12-27):** `tools/previa_jugador_p11vk.py` añade `--sin-textura` (quita TEX y deja los materiales sin textura) y `--verde-piezas` (cara+pelo en verde, cuerpo en gris claro) para revisar geometría/posición sin textura; genera `assets/reference/previa_rooney_1232_p11vk_cara_pelo_verde.png` (1232+1954+4021, identidad en hueso 16); `--perfil-cercano` genera un único panel de cabeza de perfil (`previa_rooney_1232_p11vk_cara_pelo_verde_perfil.png`).

- **Inicio por cuerpos (2026-12-27):** `tools/previa_jugador_p11vk.py` permite ya cuerpo solo (`--cara/--pelo` opcionales) y genera `assets/reference/previa_cuerpo_1232_p11vk.png` (1232 con kit 6685, piel 6, botín e inner; frontal, 3/4, lateral y espalda; sin cabeza). Barrido P11VK con `render_test` de los 73 cuerpos de `assets/body/*.p11m`: 73/73 cargan y renderizan sin fallo.

- **Fisica de camiseta y pantaloneta en P11VK (2026-12-27):** `runtime/render/cloth.c|h` es un port de `p6mcloth.c` de PES 6 (mismos valores: 1.7 Hz, 0.11, 14 cm, 0.55, 120 Hz, 60 de asentado, colision por triangulos de piel 0x65 con margen 0.75 u) adaptado a p11m vfmt 1 y al mundo Y-arriba de P11VK; subdivide `0x68/0x0 cat 0` (camiseta recogida + pantaloneta, mangas/cuello rigidos), usa pesos u16/4096 y signo de colision +1 (normales p11m hacia fuera, medido 692/692). encendida por defecto (`PES11_NO_CLOTH=1` o `--no-cloth` la apaga; `PES11_CLOTH=0` tambien; la subdivision es solo en memoria y los assets no se tocan): `render_mesh_cloth_step(m, vblank)` actualiza los vertices antes del skinning; `PES11_CLOTH_LOG=1` registra max/exceso; `render_test` añade `--anim-frames`, `--anim-dt`, `--cloth` y `--no-cloth`. Pruebas con tela (por defecto): 73/73 cuerpos; 1232+anim 124 120 cuadros: 458 nodos, max 10,43 cm, 0 NaN; runtime y offline dan el mismo PPM con tela (`50f744bc…`) frente a `3eaf2d0a…` con `--no-cloth` (identico al de antes de la fisica); previa `assets/reference/previa_tela_p11vk_1232.png`. Pendiente: tela en GPU e integracion en el host.

- **Tacos de los botines (2026-12-27):** comprobado en los 73 cuerpos (`assets/body/*.p11m` y `assets/players_ps2/bodies/*.p11m`): el botin trae nodo `0x70 cat 0` (bota, 2 trozos) y `cat 37` (tacos: 96 v/32 tri, 16 triangulos por pie, y -16,7..3,5; un solo juego para todos los cuerpos, no los 4 de PES 6). La subdivision y colision de la tela (encendida por defecto) solo tocan `0x65/0x68/0x0` y no altera los tacos; `verificar_ps2_jugador.py` exige ahora botin y 32 triangulos de tacos en cada cuerpo.

- **Documento del proceso y forma del modelo (2026-12-27):** nuevo `docs/modelo-jugador-proceso.md`: fuentes PS2 (cuerpos 1185-1335, caras 1501-3100/8699-8779, pelos 3568-5167, botin 0x70 c00+c37), comandos de conversion `/16` + inner + montaje identidad en hueso 16, forma canonica de 1232 (2416 v/1913 t, caja x ±366,5 y −16,7..673,8 z −82,3..58,9; 73 cuerpos alto 690,5), proporciones de cara 1954 (94,3 u) y pelo 4021 (91,4 u) montados (y 657..756), inventario de nodos/categorias, ejes (+Y arriba, −Z delante), texturas y reglas (tela opcional en memoria, no deformar assets; tacos y mangas rigidos).

- **Piezas que lee el modelo por jugador (2026-12-27):** comprobado en 1232: la fuente PS2 tiene 51 pares nodo/categoria (62 trozos) y `assets/body/1232.p11m` 21 pares (19 de la fuente + inner c54/c55), tras `--sin-overlays` y `--ocultar`; faltan overlays (0x6a/0x6d/0x6e/0x79/0x82/0x41a), accesorios (0x6c/0x71/0x7b) y variantes de piel/manga/medias. P11VK carga todas las secciones del `.p11m` que recibe y solo monta cara/pelo si se pasan; no hay aun selector por jugador ni assets completos con variantes/overlays. Documentado en `docs/modelo-jugador-proceso.md` §4.

- **Vendajes en PES 2011 PS2 (2026-12-27):** si, los vendajes/cintas de muñeca son `0x71 c33` (izq) y `c34` (der), 12 tri cada uno, 70/73 cuerpos los traen (con muñequeras `0x71 c28/29` en 70/73 y polaina `c11` en 73/73); UV de kit u 0.986..0.998 v 0.160..0.216, x ±294..299, y 592..618. No hay snood/banda de cuello, vendaje de cabeza, dedo ni tobillera (eso era de PES 6 en `0x71 c16/c47/c48/c02`). No estan en `assets/body` actuales porque `--sin-overlays` descarta `0x71` sin `--accesorios`.

- **Accesorios medidos en assets convertidos (2026-12-27):** `0x71 c11` polaina/calzon de compresion = 36 v/32 tri (posiciones = muslo `0x65 c05`) en 73/73; `0x71 c28/29` muñequeras = 15 v/14 tri cada una en 70/73 (faltan 1188/1189/1191); `0x71 c33/34` cintas/vendaje de muñeca = 14 v/12 tri cada una en 70/73. Banda de cuello para el frio: no existe en PES 2011 PS2; solo PES 6 `body0996 0x71 c16` (45 v/51 tri), injertable con `injertar_accesorio_pes6.py --tipo cuello`.

- **Correccion: vendaje de tobillo y banda de cuello (2026-12-27):** la banda blanca sobre la bota es el **vendaje de tobillo** `0x68 c24` (60 v/52 t, misma geometria que `c12` pie de media 46 v/52 t; UV kit u 0.5955..0.9958 v 0.5642..0.9922 con la banda blanca, media RGB 109/max 222 frente a c12 media 36); ambos en 73/73 cuerpos. Queda corregido el 'no hay tobillera'. La **banda de cuello** ya estaba implementada desde PES 6 con `tools/injertar_accesorio_pes6.py --tipo cuello` (`body0996 0x71 c16`, 45 v/51 tri, negra 0.05; probada en 1232 `r1232_cuello.p11m`; previa `assets/reference/previa_rooney_1232_cuello_pes6.png`), no es nativa de PES 2011 PS2 y no esta en los `assets/body` actuales.

- **Banda de cuello e inner en los 73 modelos (2026-12-27):** inyectada la banda de cuello PES 6 (`0x71 c16`, 45 v/51 tri, negra 0.05) en los 73 `assets/body/*.p11m` manteniendo inner (`0x65 c54/c55`), botin y tacos (`0x70 c0/c37`); 73/73 validados con `p11m.validate` y las 4 piezas presentes. `injertar_accesorio_pes6.py` admite ya el cuerpo 1193 (kit y cuello en nodo `0x0`): busca textura de kit en nodos `0x68/0x6B/0` y el cuello por `(src_slot 0x68|0, src_chunk 30)`. P11VK carga y renderiza los 73 con banda (aun no consumida por jugador).

## 2026-12-27: rendimiento de P11VK en los 73 cuerpos y bajones del panorama de estadio

- **Física de tela: copia única de la pose y pesos compactos (`runtime/render/cloth.c`):** `p11m_cloth_step` leía las 19 matrices de piel directamente de la memoria mapeada de Vulkan (lenta) dentro de cada `skin()`: 458 nodos + 1152 vértices de colisión por cuadro. Ahora copia la pose una vez por paso a memoria normal (pila si `nbones<=64`, si no heap), compacta los pesos válidos en `sb/sw` con su suma precalculada (mismo orden y mismas sumas float que antes) y tiene atajo exacto para un hueso con peso 4096. Sin tocar el asentado, el PPM de `render_test` a 320x240, anim 124 t=0,5, 1 cuadro es **idéntico byte a byte** al anterior (`sha256 4570f918…` en ambos); con pose de piel los resultados de la física no cambian, solo el coste. Tiempos del paso con `PES11_CLOTH_TIME=1` (1232 + anim 124, 120 cuadros, 480x272, Adreno 650, `taskset -c 0-3`, `nice -n 19`): `prep` 1,85→0,09 ms, `coll` 2,7→0,23 ms, `unskin` 0,03 ms, `sub` 1,32 ms (de ellos 0,8–0,9 ms en las 4 iteraciones de aristas de los 2 subpasos), total 5,9→1,67 ms/cuadro. El paso `render_test` de 120 cuadros baja de 6,7 a 2,4 ms/cuadro.

- **Asentado al cargar la malla, sin pico en el primer cuadro:** el `settle()` de PES 6 (60 subpasos) se hacía al dibujar por primera vez la tela y costaba 38,6 ms en un solo cuadro (máximo total 45,9 ms). Ahora se hace una vez en `p11m_cloth_build` en postura de reposo (identidad), dejando `off` ya asentado; el primer `p11m_cloth_step` parte de ahí y hace un paso normal. Consecuencia medida: máximo del paso 2,17 ms (antes 45,9 ms); frente a la versión sin pre-asentado, a los 120 cuadros el PPM difiere en 168 de 76 800 píxeles (máx. 19/255, media 0,0017), por asentar en reposo en vez de en la pose del primer cuadro; a partir de ahí la simulación es la misma (mismos valores PES 6, 120 Hz). `1232` + anim 124 120 cuadros: 458 nodos, máximo 5,62 cm, exceso sobre tope 3,33 cm, 0 NaN; cuadro medio 2,409 ms y peor estable 2,907 ms (`render_test` 480x272, sin readback).

- **Barrido de los 73 cuerpos en headless (Adreno 650):** nuevo `tools/bench_cuerpos_p11vk.py` ejecuta `render_test --no-readback` con animación 124, 60 cuadros y 480x272 por cada `assets/body/*.p11m` (más las 4 piezas de manos/guantes: 77 ficheros). Con tela (por defecto): 73/73 cuerpos válidos (393–462 nodos), media 2,409 ms/cuadro, peor cuadro estable 3,774 ms (`1209.p11m`, 462 nodos); los 77 ficheros dan 2,308 ms de media y 3,774 ms de peor. Sin tela (`--no-cloth`): 0,597 ms de media y 3,492 ms de peor en los 77. La tela añade 1,7 ms de media y solo 0,28 ms al peor cuadro; `render_test` informa ya del `peor` excluyendo el primer cuadro (el primero compila pipelines: 8–12 ms con y sin tela).

- **Bajones de la cámara en el partido (headless, `PES11_FRAME_LOG=1`):** en el amistoso con `pad_mash` el tramo de vblancos 26 500–31 200 es el panorama de cámara del estadio con la alineación de 22 jugadores (capturas 26 000–31 000: techo/gradas y overlay de alineación; 32 000 ya es juego). Frente a 24–27 ms/cuadro del juego normal, este tramo da 34–49 ms de media y picos de 50–65 ms (340–353 cuadros >50 ms). No es una carga aislada: suben los dos hilos, `ge_cpu` 7,0→9,0–13,0 ms y `game_cpu` ~17–19→24–30 ms por cuadro (CPU total del proceso 24–27→43–50 ms); el número de primitivas dibujadas pasa de ~3–4 mil a ~7 mil por cuadro (`[dibujo]` con `PES11_SLOW_LOG=1`: jugadores 2,4–6,1 ms y escenario 6,4–9,0 ms de media, peor 16 ms). En un núcleo grande el presupuesto de 16,7 ms se cruza igualmente durante el panorama.

- **Desglose del GE en ese tramo (instrumentación temporal de ciclos `cntvct_el0`, tramo v=26 500..31 200, 6 646 581 llamadas a `gl_draw_pull_ex`):** `minmax` de índices 2,31 s; `state` 4,08 s; copia de vértices crudos (`raw`) 6,33 s; índices 2,89 s; `flush_copy` 1,86 s; `flush_rec` 2,77 s; `flush_sub` 0,21 s (total ~20,5 s de CPU en el tramo). La copia de ~600 B por primitiva desde la RAM guest domina: en microprueba sintética 6,65 M de `memcpy` de 600 B desde 64 MB aleatorios tardan 6,6 s (0,95 µs cada uno, ~600 MB/s) en el A55 en orden; con prefetch de todo el tramo baja a 3,4 s en la microprueba, pero en el juego real (A/B de 33 000 vblancos, con el cambio de índice u16 y el prefetch `pldl1keep`) `ge_cpu` solo baja de 40,94 a 40,59 s (−0,9 %) y el tramo lento de 12,90 a 12,69 ms/cuadro (−1,6 %, dentro del ruido), así que no se deja en el código. El coste grande es el propio volumen de geometría de estadio+22 jugadores del panorama (guest y GE), no una fuga, compilación de pipeline ni espera de GPU (`fence` 31 ms en 9421 cuadros). Mejoras pendientes para eliminarlo: copiar los vértices crudos directamente al buffer mapeado del slot (evita el segundo `memcpy` de `flush_copy`), copiar en paralelo en varios núcleos y/o portar la copia/decodificación a compute; y en el guest, reducir el trabajo de las listas de dibujo del panorama.

- **CI headless:** `.github/workflows/headless.yml` no compilaba `runtime/common/net.c` y el enlace fallaba (`pes11_net_tick`/`pes11_net_init` sin definir) desde que el host llama a la red; añadido `net` a la lista de fuentes comunes.

## 2026-12-27: GE por buffers directos, presentacion asincrona en headless y LOD original (lag del scroll)

- **Copia directa de vertices e indices al buffer del cuadro (`runtime/common/ge_vk.c`):** los vertices crudos y los indices ya no se acumulan en heap (`g_raw`/`g_idx16`/`g_idx32`) para copiarse otra vez en `gl_flush`; cada ranura de cuadro tiene `rawbuf`, `idx16buf` e `idx32buf` mapeados (crecen al vuelo conservando lo escrito), `set1` apunta al `rawbuf` y `gl_run` enlaza `idx16buf`/`idx32buf`. `pc.raw.x` queda fijo en 0 y el desplazamiento variable por primitiva va en `baseVertex` de `vkCmdDrawIndexed`. `minmax` u16 y la suma de sesgo de indices usan NEON en aarch64 (misma aritmetica exacta). A/B en headless (`pad_mash`, 33 000 vblancos, Adreno 650, 480x272, `taskset -c 0-3`, `nice -n 19`, con `PES11_VK_LIB=/system/lib64/libvulkan.so`, tramos de juego normal sin cuadros de captura): 26,2/24,3→24,3/22,3 ms/cuadro, `ge_cpu` 7,5/6,9→6,9/6,4 ms/cuadro y `ge vk timing copy` 7 654→826 ms; panorama 48,0→46,0 ms. Capturas 33/33 identicas píxel a píxel en la comparación con el mismo LOD.

- **Camino caliente del pull y estado:** `gl_state_of` escribe directo en la salida (sin copia local de `gl_state`), `gl_pull_cache` guarda los derivados de `c/f/type` (`flat_expand`, `topo`, `corner_list`, `direct_idx`, `raw_align`) y `tex_hash` lanza los 48 prefetch de sus muestras antes de leerlas (mismo hash). A/B sin presentacion asincrona (mismo savedata, 22 000 vblancos, sin cuadros de captura en el promedio): juego normal 26,4/25,6→25,2/24,2 ms/cuadro, `ge_cpu` 7,4/7,2→7,1/7,1 ms; capturas 22/22 identicas.

- **Perfilado CPU del GE (muestreo 1/256 con `CLOCK_THREAD_CPUTIME_ID`, 0..22 000 vblancos):** `draw_setup` 2,24 s (1,66 µs por primitiva fresca), `gl_draw_pull_ex` ~15,1 s (minmax 1,24, estado 5,52, copia cruda+alfa 5,02, indices 3,35), `gl_flush` 7,95 s (copia 0,42, grabacion Vulkan 6,70, submit 0,82). El cuello son la grabacion de ~2,1 M de draws y el estado/copia por primitiva; la GPU no (`gpu wait` 20,9 ms en 9421 cuadros, `fence_frame` 19,7 ms). El perfil completo y las cifras de ablacion (sin copia cruda: `ge_cpu` 37,0→32,8 s) quedan en esta seccion como referencia para siguientes cambios.

- **Presentacion asincrona en el anfitrion headless (`pes11_ge_gl_present`):** el APK ya presenta en el hilo del GE (`runtime/android/main.c present()` encola `show_job`), pero el anfitrion de escritorio llamaba a `gl_present` de forma sincrona en `on_flip` y serializaba guest+GE. Ahora, con `PES11_VK_HEADLESS` (o `PES11_VK_ASYNC_PRESENT=1`), `pes11_ge_gl_present` encola el `gl_flush`+espera de GPU en la misma cola del GE y vuelve; la cola del GE conserva el orden con las listas y `pes11_ge_capture`/`pes11_ge_report` drenan antes de leer. En headless normal el cuadro pasa de 25,2/24,2 ms a **13,7/12,8 ms** (73–78 FPS equivalentes, por debajo de 16,7 ms) y las capturas con el mismo LOD siguen siendo **31/31 identicas**; el APK ya tenia este solapamiento.

- **LOD original por defecto (`runtime/common/highlod.c`):** el parche de LOD alto forzado se aplicaba a los 6 niveles y en los planos de camara alejados (panorama del estadio, alineacion de 22 jugadores) multiplicaba primitivas y CPU de guest y GE. En v0.114 se desactivo por defecto para medir el coste; tras comprobar con volcados GE que la tabla solo afecta a dibujos de jugador (ver seccion siguiente), en v0.115 vuelve activo por defecto para los jugadores dejando el entorno en su LOD original; `PES11_HIGHLOD=0` lo desactiva. A/B async a 31 500 vblancos, mismo savedata: con LOD alto el panorama da 20,5/17,0/26,7 ms/cuadro y 9,0/8,1/13,1 ms de `ge_cpu` (tramos 26,5k–31,5k); con LOD original 13,0/11,1/22,7 ms y 5,4/5,3/11,1 ms de `ge_cpu`; en juego normal no cambia (13,6/12,6 ms, `ge_cpu` 6,8/6,3). En el total de 31 500 vblancos el LOD original reduce draws 2 104 162→1 871 503 (−11,1 %), primitivas pull 25 342 815→23 849 132 (−5,9 %), indices 246 079 778→221 330 536 (−10,1 %) y bytes crudos 14,715→13,649 GB (−7,2 %). El tramo mas pesado (29 500–31 500, transicion a juego con 22 jugadores) queda en **22,9 ms de media** (max 50,2 ms) en los nucleos pequenos; los otros dos tramos del panorama ya estan por debajo de 16,7 ms (13,1/11,3 ms). Capturas 23/33 identicas y 10/33 distintas exactamente en las escenas con jugadores lejanos (LOD original, revisadas en hoja de contactos); no hay corrupcion. Sigue pendiente perfilar el hilo guest en ese ultimo tramo y confirmar en el APK/telefono.

- **Siguiente paso:** el guest dentro de ese tramo (y en juego normal) consume ~10–19 ms/cuadro en los nucleos 0-3; se probo que sin dibujar (`PES11_GE_NODRAW=1`) el juego normal baja a 11,0 ms y el panorama a 14,1–18,0 ms, de modo que aun queda margen para perfilar funciones calientes del hilo guest. La copia cruda en hilo aparte y los intentos de prefetch de la copia cruda no se dejan: en A/B real no mejoraron (el hilo copiador anadio contencion y empeoro el panorama).

## 2026-12-27: experimento High LOD solo en jugadores (entorno intacto)

- **Que toca la tabla `0x08AD67A0`:** sus 6 punteros son los estados de dibujo de jugador (cuerpo, cara/pelo y accesorios segun distancia); no la usa el escenario. Comprobado con dos volcados GE del mismo cuadro (vblank 27 000, `PES11_GE_DUMP_AT=27000 PES11_GE_DUMP_N=1`, mismo savedata/pad) con `PES11_HIGHLOD=1` (jugadores a LOD alto) y `PES11_HIGHLOD=0` (LOD por distancia): 7 168 vs 4 696 primitivas; ignorando `vaddr`/`iaddr`/huesos, **3 991 primitivas son identicas** (todo el entorno: vtypes `0x119E/0x559E/0x959E/0x119F/0x119C`, estadio, HUD y sprites) y todas las diferencias son de jugador: con LOD alto aparecen `0x1122` (877), `0x19522` (722), `0x1D522` (494), `0x122` (457), `0x15522` (414), `0x9522` (76), `0x11522` (61), `0xD522` (57), `0x5522` (19) con texturas de piel/kit/cara de 512x256, 256x128, 128x128, etc.; con LOD original solo quedan las variantes de baja distancia (`0x15522`, `0x1D522`, `0x5522`, `0xD522`, `0x9522`, `0x1122`, `0x11522`) con texturas 16x8, 64x32, etc. Bytes crudos de vertices: 1 541 206 con LOD alto frente a 693 350 con LOD original; el entorno comun pesa lo mismo en los dos. Nuevo `tools/comparar_volcados_ge.py` (`--con-huesos` para comparacion estricta, `--json`, `--max`) hace la comparacion.

- **Modo por defecto (v0.115):** `runtime/common/highlod.c` activa por defecto los 6 estados de jugador a LOD alto (todos los jugadores con detalle y accesorios maximos a cualquier distancia) y deja el entorno con su LOD original; `PES11_HIGHLOD=0` desactiva el forzado y usa el LOD de jugador por distancia. Log: `[highlod] jugadores: 6/6 estados ... (solo jugadores; entorno con LOD original)` o `[highlod] desactivado...`. Coste medido en headless async con las optimizaciones del GE (nucleos 0-3): juego normal sin cambio (13,6/12,6 ms), panorama (tramos 26,5k-31,5k) 20,5/17,0/26,7 ms con jugadores a LOD alto frente a 13,0/11,1/22,7 ms con LOD por distancia; el estado de la GPU/entorno no cambia.

## 2026-12-27: prototipo de un jugador High LOD por P11VK desde volcado GE

- **Volcado GE v2 (`P11GEDM2`, `runtime/common/ge.c` + `tools/ge_drawdump.py`):** el registro pasa de 740 a 1052 B por primitiva y añade al estado que ya se volcaba el muestreo (`tex_flags`: clamp U/V, linear, min_linear, mip, mip_linear, tex_alpha), el material y las 3 luces direccionales (emissive, ambient global/material, mat_update, nsign, alfa, color ambiente), la niebla (`fog_end/scale/col`) y el dither (`dither_enable` + 4 registros `C_DITHER`). Las texturas se escriben por `(dirección, CLUT, ancho, alto, formato)` como `tex_<addr>_clut<clut>_<w>x<h>_f<fmt>.ppm/.rgba`: el mismo patrón de pelo/cara/botas usa distinta paleta por jugador (los 4 jugadores visibles comparten `0x85F18D0` pelo y `0x41F6BD0` cara con CLUT distinto; antes el nombre sin CLUT sobrescribía la paleta y salían pelo/ojos de otro jugador). El lector mantiene compatibilidad con `P11GEDMP` (v1) y decodifica el color iluminado por vértice (`color_vert`, misma fórmula que `light_vertex`/`ge_pull.vert`) y el factor de niebla (`fog_factor_vert`). `PES11_GE_DUMP_TEX` escribe los PPM/RGBA nuevos.

- **Jugador #5 aislado en el volcado (vblank 23999):** sus 190 primitivas son las secuencias GE 4550..4739 (2 639 vértices, 2 259 triángulos tras expandir tiras; 13 materiales/texturas con CLUT). El rango se identificó por bloques contiguos de jugador y por textura de número `0x84C5E00` (alfa con el dígito 5) y nombre `0x849F880` (FUCHS); los jugadores visibles son 4371..4549 (#15), 4550..4739 (#5), 3827..4010 (#17) y 4011..4186 (#11), y hay otros fuera de pantalla. Los prims del #5 usan FB 5551 (`fb_fmt=1`), dither activo con matriz `C_DITHER = 0x1d0c,0xf3e2,0x0c1d,0xe2f3`, mezcla alfa normal `(src_alpha, 1-src_alpha, ADD)`, alpha test `GREATER 0`, ztest GEQUAL (z invertida del GE), muestreo lineal sin mipmaps (`mip=0`), clamp sólo en número/nombre y repetición en el resto, 3 luces direccionales blancas y `mat_update=7`; el factor de niebla de todos sus vértices es 1.0 (sin niebla visible).

- **Prototipo P11VK (`tools/jugador_ge_a_p11m.py`, nuevo):** lee el volcado v2 y el directorio de texturas, decodifica con la misma cuantización que el shader GPU del GE (`ge_pull.vert`: pesos `round(w*128)/128` con tope 255, normales a 16 bits, skinning y proyección), hornea en el `.p11m` posiciones de mundo, UV finales `(u*TEXSCALE+TEXOFFSET)`, color RGBA8 iluminado por vértice y texturas con su CLUT; escribe también el MVP `T*proj*view` con `T=(x, y, 0.5z+0.5w, w)` (z para `LEQUAL` sobre fondo 1.0; Y directo porque `render_test` invierte filas al volcar el PPM). Usa `flags` de cabecera `P11M_FLAG_GE_TEX` (32) y por material el estado de muestreo GE; rechaza niebla <1, mipmaps, alpha test distinto de GREATER 0 y mezclas no soportadas. Verificado con `p11m.py validate` y renderizado en Adreno 650 (`PES11_VK_LIB=/system/lib64/libvulkan.so`).

- **Motor P11VK (`runtime/render`):** los materiales con `P11M_FLAG_GE_TEX` eligen sampler por material según sus bits GE (clamp/repeat U/V, lineal/nearest, `maxLod=0.25` sin mip o 8.0 con mip) mediante una caché de samplers; el bloque uniforme de huesos añade `ge_dither`/`ge_cfg` y `mesh.frag` aplica el dither + cuantización 5551 del GE (`C_DITHER` + `clamp(c*255+0.5)+d >>3` y expansión 5→8 bits) sólo a fragmentos opacos (`c.a > 254.5/255`) cuando el blend es alfa normal, igual que `ge.frag`; API `render_engine_set_ge_dither(e, enable, rows[4], opaque_only, flip_y, scale)` y `render_engine_set_clear_color`. `render_test` añade `--mvp-file`, `--fondo`, `--ge-dither R0,R1,R2,R3` (con `flip_y=1`, orientación del PPM de salida). Para el PPM de `render_test` la matriz de dither debe ir en filas invertidas internamente por `flip_y`; cuando P11VK comparta target con el GE se usa `flip_y=0`. La librería `libvulkan.so` del sistema (Adreno) es obligatoria para comparar píxeles: con llvmpipe el rasterizado difiere ~1 px en X y no sirve para paridad.

- **Captura GE exacta del cuadro (`PES11_SHOT_FLIP_AT/PATH`, `runtime/desktop/main.c`):** `PES2011_SHOTS` captura en `on_vblank`; en la línea de alineación el cuadro dibujado durante el vblank 23999 no se presenta hasta un flip posterior (el GE va en su hilo y la presentación es asíncrona), así que `shot-24000.ppm` era el cuadro anterior (al compararlo con P11VK el jugador salía desplazado ~0.75 px en X por la animación entre cuadros; `shot-23999` y `shot-24000` difieren en 67 448 píxeles). Añadido `PES11_SHOT_FLIP_AT=<vblank>` + `PES11_SHOT_FLIP_PATH=<ruta>`: captura el target inmediatamente después del present de ese flip (en la prueba, vblank 24003) y da la referencia exacta del mismo estado que el volcado 23999. Es la referencia usada para la paridad.

- **Paridad medida (480x272, Adreno 650, `taskset -c 0-3`, `nice -n 19`):** con el orden de secciones GE conservado (`P11M_FLAG_GE_TEX` dibuja las secciones en orden y solo fusiona contiguas del mismo material; 15 grupos en vez de 13, corrige que ojos/cara/piel se reordenaran por material), `j5_final.ppm` (P11VK con dither) frente a `flip-24000.ppm` (GE del mismo cuadro), máscara interior P11VK erosionada 2 px y `--solo-opacos-ge` (píxeles GE en rejilla 5551, fragmentos opacos con dither): **12 101 / 12 108 píxeles idénticos (99,9422 %)**, `mean_abs=0,0016/255`, 7 píxeles distintos (6 con diferencia 8 y 1 con 9, siempre en un solo canal). Los 7 están en camisa opaca (x191..203) donde el color pre-dither de P11VK cae 1/255 fuera del intervalo del bin 5551 del GE (p. ej. G=22 frente a 14..21): es redondeo float de interpolación/multiplicación del shader entre `ge_pull`/`ge_frag` y `mesh`, no geometría, capas, textura, luz ni estado; el cambio de orden eliminó el único píxel de diferencia grande (50) que era el ojo/cara (216,123). Sin filtrar opacos: 12 326 / 12 583 (97,96 %), el resto son bordes semitransparentes donde el P11VK está sobre negro y el GE sobre el estadio. El PPM sin dither + dither aplicado en Python coincide con el GE en 99,91 % de los píxeles opacos, lo que valida también la reconstrucción de color iluminado. `tools/comparar_render_ge.py` (nuevo) hace la comparación con máscara/box/erosion/`--solo-opacos-ge`/`--json`/`--min-exact`/`--diff`.

- **Pruebas y pendientes:** comandos exactos de la prueba en `docs/` (volcado con `PES11_GE_DUMP_AT=23999`, captura con `PES11_SHOT_FLIP_AT=24000`, conversión con `jugador_ge_a_p11m.py --desde 4550 --hasta 4739`, render `render_test ... --ge-dither 0x1d0c,0xf3e2,0x0c1d,0xe2f3`, comparación con `comparar_render_ge.py ... --solo-opacos-ge`). Pendiente: integrar el puente en el host por entidad (pose/huesos/cámara/color compartido con el GE), añadir niebla si un jugador la necesita, revisar los 7 píxeles residuales de redondeo 1/255 y empaquetar los assets finales en el APK; el prototipo no toca todavía el render del juego.

## 2026-12-27: capa 2D por P11VK desde volcado GE (rama `p11vk-2d`)

- `tools/ui_ge_a_p11m.py` convierte las primitivas through (sprites y tiras) de un volcado GE v2 a `.p11m` + MVP en píxeles; aborta ante estados no admitidos.
- Pantalla de selección de idioma (vblank 3000, lavapipe, 480x272): P11VK frente al GE Vulkan, **130 560/130 560 píxeles idénticos** (`.github/workflows/p11vk-2d.yml`; la referencia es `PES11_SHOT_FLIP_AT=3001`).
- Correcciones: `cloth.c` incluye `stdio.h` (no compilaba con glibc); `ge_drawdump.py` tenía dos funciones `f32` y fallaba con vértices en float.
- Pendiente: la herramienta es una conversión offline; la capa 2D en vivo se describe en la sección siguiente.

## 2026-12-27: capa 2D en vivo por P11VK (rama `p11vk-2d`)

- Las primitivas through del juego se rasterizan con los shaders de `runtime/render/shaders/ui2d*` sobre el dispositivo y target de `ge_vk.c`, en la misma cola de comandos (orden con el 3D sin cambios). El GE sigue interpretando las listas, gestionando texturas y estado fijo, y dibujando el 3D y los borrados.
- Activo por defecto; `PES11_P11VK_2D=0` lo apaga. Un estado no cubierto (función de textura distinta de modulate, mipmap, mezcla no alfa normal, alpha test distinto de GREATER) sigue por el GE y se cuenta en el informe `p11vk 2D`.
- Comparación GE contra P11VK en lavapipe x86_64 (arranque, menús y partido): 150/150 capturas idénticas; escala 2 y ancho 640 (recorrido inicial): 50/50 cada una. En el recorrido con partido no hubo primitivas 2D por el GE salvo borrados.
- Sin comprobar: compilación del APK y ejecución en Adreno/Mali.

## 2026-12-27: fase 1, 3D en vivo por P11VK (rama `p11vk-2d`)

- Las primitivas 3D del juego (salvo borrados) se rasterizan con `runtime/render/shaders/p3d*`; fases en
  `docs/motor-3d.md`. `PES11_P11VK_3D=0` lo apaga. No cambia la imagen ni el coste de CPU.
- **Manos y guantes por posicion (2026-12-28, regla del usuario):** portero = solo el guante deformable (6246 bloques 2/3), sin manos ni guantes de frio; jugador de campo = mano deformable (6246 bloques 0/1) y, si su ajuste lo pide, guantes de frio (paleta de piel +6). No se cargan las manos fijas del cuerpo (`0x65 c2/c32`) ni el guante estatico `0x7b c01/c31`.
- **Cuerpo PS2 en partido (2026-12-28, PC, opcional):** con `PES11_CUERPO_PS2=assets/body` (un `.p11m` por cuerpo mas `manos_deformables.p11m` y `guantes_portero_deformables.p11m`; `tools/cuerpo_ps2_pack.py`, datos del juego, no se versiona) `runtime/common/ge_cuerpo.c` dibuja las piezas PS2 en lugar de las PSP que pide el juego, con sus texturas. Se empaquetan 68 modelos (PSP 1218-1290, PS2 N-33; fuera 1221, 1222, 1225, 1226 y 1227, sin pareja PS2 verificada): el modelo de cada jugador sale de los trozos que dibuja el juego, con el orden de dibujo de cada modelo. Portero: la pieza PSP `0x7b c01` (guante con puno) se cambia por el guante deformable PS2 (6246 bloques 2/3, misma textura) mas el puno `0x7b c31` del cuerpo PS2 (la union coincide en posicion y pesos). En el portero no se dibuja la piel que queda entera de la entrada del puno hacia la mano (solo guante y puno). Dorsales y escudos copian vertices PSP: se dibujan tras camiseta/pantalon, adelantados 24 u y sin escribir profundidad. Probado en PC hasta la formacion (Manchester United - Austria), incluido el portero. Guantes de invierno: salen solos en la mano PS2 porque toma la textura que pone el juego (probado forzando el ajuste en el codigo generado, despues restaurado). Mano deformable: el juego mezcla 9 formas por mano (base + suma de peso x diferencia); un enganche de `tools/hooks.txt` en el dibujo de cada jugador (0x08824480), que deja en la lista un NOP con sus 18 pesos, y el motor aplica la misma suma a la mano PS2 (6246), con sus posiciones intermedias. Visto en PC en la salida al campo (gesto cambiando) y en el himno (mano plana fija). El guante deformable del portero (6246 bloques 2/3) se mezcla igual, cada mano con sus 9 pesos; los pesos llegan en partido, pero en las tomas probadas los guantes quedan casi ocultos y la deformacion se reviso dibujando sus 9 formas fuera del juego. Los trozos sin pieza PS2 (bandera, brazalete) se mezclan con lo que tienen debajo: se dibujan al cerrar el jugador, despues de las piezas PS2 y adelantados (antes salian antes que la camiseta y dejaban un borde oscuro); la bandera queda igual que en PSP. Linea del borde de las mangas: comparada con PSP, sale igual (viene de la textura del kit). Cuello: probado sin cuello (Austria) y con cuello (Manchester United); el PS2 coincide con el de PSP en los dos. Android: el enganche ya va en el generado y la app activa el cuerpo PS2 si encuentra sus `.p11m` en `PES2011Recomp/assets/body`; sin probar en telefono.
- **Cuerpo PS2 en GPU (2026-12-29):** se dibuja por el camino pull (`p3d_pull.vert` en P11VK 3D, `ge_pull.vert` en el GE); con la marca `vfmt2.z` usa pesos y normales float y mezcla las matrices en el mismo orden que la CPU. Profundidad D32 solo con el cuerpo PS2 activo (con D16 la piel atravesaba la ropa de lejos). Comparado con el dibujo por CPU en el cuadro 62000: 0 pixeles con diferencia >24 a 1440x816; sin cuerpo PS2, capturas identicas. Rendimiento sin medir en telefono.

## 2026-12-29: un solo archivo de configuración

`PES2011Recomp/ajustes.txt` sustituye a `mando.txt`, `graficos.txt`, `controles.txt`, `iso.txt`, `sonido.txt` y
`lan_nombre.txt`. `env.txt` (líneas `PES11_*=valor`) sigue aparte; `log.txt` es el registro.

## 2026-12-29: tela en partido (rama `p11vk-2d`)

- `PES11_TELA=1` (junto a `PES11_CUERPO_PS2`): `runtime/common/ge_tela.c` usa `runtime/render/cloth.c` sobre las
  piezas PS2 que dibuja cada jugador (camiseta y pantaloneta, colisión con la piel). Apagada por defecto.
- PC hasta el cuadro 55000 (túnel, salida e himno): 23 instancias, 0 accesos erróneos, dorsales y escudos sin
  cortes en las capturas revisadas. CPU del hilo GE en la corrida: 20,7 s sin tela, 113,1 s con tela.
- Falta: bajar el coste (tela en GPU), revisar juego y repeticiones, probar en teléfono.
- Las animaciones de PS2 no se incluyen (decisión del usuario, 2026-12-29).

## 2026-12-29: tela en la GPU (`ge_tela_vk.h`, `shaders/tela.comp`)
- `PES11_TELA=1` simula en compute; `PES11_TELA_CPU=1` en CPU; `PES11_TELA_CHECK=2` compara cada paso partiendo del mismo estado, `=1` acumulado.
- PC (lavapipe, hasta vb 41000): paso a paso, peor diferencia 0,10 unidades (0,24 mm), 0 por encima de 0,5. CPU del GE: 7,8 s sin tela, 37,8 s con tela en CPU, 9,0 s en GPU.
- Acumulado, GPU y CPU se separan en algunos nodos (hasta 27,7 unidades): la colision es discontinua; CPU contra CPU con q movido 1e-4 se separa mas (37,5).
- Tras un corte, los 60 pasos de asentado tambien van en GPU (660 despachos en ese cuadro).
- Los valores de la fisica vienen de PES 6 y no estan contrastados con PES 2011. Sin probar en telefono.

## 2026-12-29: coste de la tela (`PES11_TELA_COSTE=1`)
- PC x86, hasta vb 62000 (GPU emulada por lavapipe: sus ms no valen para el telefono).
- CPU por cuadro, planos cercanos (~14 jugadores): cuerpo PS2 sin tela 0,4-0,9 ms; con tela en GPU 1,7-2,9 ms; simulando en CPU 43-60 ms antes y 16-23 ms con la rejilla de 8.
- Por subpaso y jugador (CPU, celda 32): normales 8 us, muelle 14, aristas 42, colision 286. Celda 32 -> 8: de ~266 a ~25 triangulos por nodo.
- Rejilla de 8 contra fuerza bruta: 885 de 20 M nodos distintos (>0,05 u). GPU contra CPU: 1 paso de 6000 por encima de 0,5 u (14 u).
- Asentado tras corte: 60 subpasos en el mismo cuadro (hasta 105 jugadores en 600 vblanks): posible tiron. Sin resolver.
- Penetracion (829 muestras): la piel sola ya cruza 15,3 aristas-piel y 11,5 aristas-tela por muestra; con simulacion 11,8 y 13,0; la simulacion lleva 2,0 nodos a traves de piel y 1,7 a traves de tela. Sin corregir.

## 2026-12-29: PES 2011 PSP no tiene simulacion de tela
- En 20 000 dibujos de jugador (hasta vb 62000) la camiseta y la pantaloneta de PSP usan siempre los mismos 374 indices con vertices identicos a los del disco: solo las mueven los huesos.
- Por tanto no hay amortiguacion ni alcance de PSP que extraer; los de `cloth.c` son de PES 6. La tela sigue apagada por defecto (`PES11_TELA=1`).
- No comprobado: que ningun hueso reciba un ajuste por codigo ademas de la animacion.

## 2026-12-29: ajuste alternativo de tela (`PES11_TELA_FX=1`)

- Valores por defecto de Cloth FX 1.3.1 (mod de PES 2021 de Kris1982, sobre cloth-render de Alex10); detalle y conversiones en `runtime/render/cloth.c`. No son datos de Konami; la interpretacion de unidades es nuestra.
- PC: en nativa apenas se distingue del ajuste anterior; GPU/CPU en 34000 pasos, 1 por encima de 0.5 unidades (14.7). Sin probar en dispositivo.

## 2026-12-29: reinicios de la tela en dispositivo (Adreno 650)

- Logs del teléfono (con y sin FX): 8-9 fps, 603-776 reinicios por ventana de 600 vblanks, 96-115 ms de GPU por envío. Causa: un cuadro de más de 6 vblanks reiniciaba la tela y el reinicio alargaba el siguiente.
- Ahora un cuadro lento no reinicia si el jugador se dibujó en el anterior. PC, forzando el límite a 2 vblanks: 3978 asentados antes, 26 después.
- Tras un corte se asienta un jugador por cuadro (los pendientes conservan su forma). Los 60 subpasos se mantienen: con 30 la tela queda hasta 9 mm distinta.

## 2026-12-29: reloj de la tela y perfilador (`PES11_PERF=1`)

- `psp_display_vblanks()` cuenta llamadas a WaitVblank, no tiempo (~6 por cuadro en dispositivo): la tela simulaba de mas. Ahora usa cuadros del juego (1/60 s cada uno). PC: de 9,97 a 2 subpasos por jugador; GPU/CPU con 0 pasos por encima de 0,5 unidades; primer plano sin artefactos.
- `runtime/common/ge_perfil.h`: cada 5 s, fps, tiempo de cuadro (medio, p95, max), CPU y espera del GE, GPU por dibujo/tela/presentacion, ordenes, indices, cuerpo y tela. La presentacion no se mide en headless.

El perfilador separa además el hilo de dibujo por etapas (`ge_fases.h`, tiempo real y exclusivo de cada una): primitivas,
estado, texturas, vértices, índices, cuerpo PS2, tela, copia, grabar, envío, presentar y las esperas de GPU/pantalla,
más la CPU del hilo del juego (leída al publicar trabajo al GE) y el coste estimado del propio perfilador.
En PC: ~0,7 ms/cuadro de coste estimado; "presentar" y la espera de pantalla solo se miden en el dispositivo.

## 2026-12-29: faldón (camiseta por fuera) en la tela

La camiseta por fuera es la pieza `0x68 cat 8` (y 392..439, 23 triángulos); la tela solo tomaba `cat 0`. Ahora entra en la
simulación con peso lineal 0 (borde alto) a 1 (bajo): regla propia, igual en forma a la de la pantaloneta, no es dato de Konami.
En PC: el faldón pasa de 0 a ~5 cm de desplazamiento al correr (prueba con `cloth.c`, pose que solo traslada).
GPU/CPU (`PES11_TELA_CHECK=2`, 4000 pasos): 1 asentado difiere 4,5 cm en la zona de la cintura; sin colisión no difiere.
El cuerpo PS2 no tiene piel `0x65` entre las alturas 354 y 565 (muslos): la pantaloneta no tiene contra qué colisionar ahí.

## 2026-12-29: tacos en el cuerpo PS2 en partido

`cuerpo_ps2_pack.py` descartaba `0x70 c37` (PSP no tiene esa pieza): ahora va en la sección de la bota. Reempaquetado
`assets/body` (68 cuerpos, +32 triángulos, y mínima -16,7; nada más cambia). Android: hay que copiar los `.p11m` nuevos.

## 2026-12-29: la tela atravesaba la pierna

Con poses reales del partido (3 jugadores, 839 medidas): piel de rodilla/polaina por fuera de la pantaloneta en 15 puntos sin
tela y 440 con tela. La causa era la inercia (sin ella 73); la colisión apenas influía. Las perneras (y<391,5) quedan sin
inercia (CPU y GPU): 67 puntos; desplazamiento medio del bajo 31,6 -> 26,7 mm. Es un cambio propio sobre los valores de PES 6.
Quedan casos (máx. 46 mm). Sin ver en pantalla ni en dispositivo.

## 2026-12-29: física de ropa retirada

Decisión del usuario: se quitan la tela de camiseta y pantaloneta (motor, P11VK y `render_test`): `cloth.c`, `ge_tela*`,
`tela.comp` y las variables `PES11_TELA*` / `PES11_CLOTH*`. La ropa sigue solo a los huesos, como en PSP. Las secciones
anteriores sobre tela quedan como historia (el código está en git hasta `f08caa3`). Probado en PC hasta la formación
(capturas revisadas) y 75 000 vblanks; `render_test` compila y dibuja el cuerpo 1232. Android sin compilar aquí.

## 2026-12-29: fase 6, borrados por P11VK

Decisión del usuario: primero el motor con los datos propios de PSP; lo demás se añade después. Los borrados pasan por los
shaders de P11VK. PC hasta vb 52200 (formación): 13 capturas a 2x idénticas byte a byte a las de antes; 0 primitivas por
los shaders del GE. Sin probar en partido ni en Android.

## 2026-12-29: log del dispositivo (Adreno 650, 3x) y coste del perfilador

Log v0.122 con `PES11_PERF=1`: en ventanas de partido lentas (<50 fps) GE 18,7 ms/cuadro, GPU 9,6, juego 5,5; texturas
0,35 ms. El perfilador se estimaba a sí mismo en 6-13 ms/cuadro: el reparto y parte de las bajadas no son fiables. Ahora
usa `cntvct_el0` en arm64. Falta repetir la medida en el dispositivo.

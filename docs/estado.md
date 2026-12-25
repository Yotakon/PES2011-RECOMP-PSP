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

## Pendiente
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

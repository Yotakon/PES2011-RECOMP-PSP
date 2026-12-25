# Estado (24/12/2026)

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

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
- Gráficos: `runtime/common/ge*.c`, `inner.c`, `png.c`, tomados de PES6-RECOMP-PSP y sin las
  partes ligadas a direcciones de PES 6.
- Mutex y LwMutex: solo caminos de éxito; un error sin verificar detiene el programa. La contención
  entre hilos no está probada y al liberar se despiertan todos (no respeta orden FIFO).

## Pendiente
- Controles (no se ha pasado del primer menú), ventana, audio, vídeo, guardado y host Android.
- Firmware sin implementar visto al ejecutar: `0x469989AD` (scePower), `sceImposeSetLanguageMode`,
  `sceUtilityLoadModule`, `sceMp3InitResource`, `__sceSasGetOutputmode`. La lista inicial completa
  está en `firmware-faltante-inicial.txt`.

# Estado (24/12/2026)

## EBOOT ULUS10553
- SHA-256 `0aa2997321e35c435095367df3563eb1f5f19149f80580c685552b7a12e8f6b6`
- Módulo `pes2010_psp`, entrada `0x08A37EF8`, gp `0x08B099E0`.
- 691.615 palabras de código: 4 VFPU sin soporte, 0 desconocidas.
- 22.239 funciones emitidas y 302 importaciones de firmware (149 sin implementar al empezar,
  ver `firmware-faltante-inicial.txt`).

## Añadido al runtime
- `sceKernelVolatileMemTryLock`, `sceKernelMemcpy`, `sceKernelMemset`,
  `sceKernelSetCompiledSdkVersion603_605`.
- Mutex y LwMutex: solo caminos de éxito; un camino de error sin verificar detiene el programa.
  Probado únicamente con lo que ejecuta el arranque: la contención entre hilos no está probada.
  Al liberar se despiertan todos los que esperan (no respeta orden FIFO).

## Dónde se detiene
Llamada indirecta a `0x08A6EBD4`, que el recompilador no descubrió (semilla con `ALLEGREX_SEEDS`).

## Pendiente
- Semillas de funciones, `sceUtilityLoadModule`, `sceKernelWaitEventFlagCB`,
  `sceKernelGetSystemTimeWide`, scePower `0x469989AD`, `sceImposeSetLanguageMode`.
- Overlays de `OVER.cpk` (sin analizar), vídeo, audio, gráficos, controles y host Android.

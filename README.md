# PES2011-RECOMP-PSP

Recompilación estática de Pro Evolution Soccer 2011 (PSP, ULUS10553) a código nativo.

**Estado: el objetivo es Android con Vulkan (en preparación). En escritorio (Linux) llega a la selección de idioma. Todavía no es jugable.**

**Objetivo final (2026-12-26): motor nativo propio en orden GPU -> CPU -> audio. Fase 0 (inventario del juego base) en [`docs/fase0-base.md`](docs/fase0-base.md); formato de modelos propio en [`docs/p11m-formato.md`](docs/p11m-formato.md).**

```sh
tools/build.sh ULUS10553_EBOOT.BIN ULUS10553.iso OVER.cpk
```

El EBOOT debe estar descifrado y `OVER.cpk` es el de la ISO. El repositorio no contiene datos del juego.
Detalle y pendientes en [`docs/estado.md`](docs/estado.md).

## Licencia

Avisos y componentes de terceros en [`NOTICE`](NOTICE).

GPL-3.0 (`LICENSE`). `third_party/psprecomp` conserva su licencia MIT y viene de la copia
modificada en [PES6-RECOMP-PSP](https://github.com/Yotakon/PES6-RECOMP-PSP), que es un fork de
[PES6ANDROIDPORT](https://github.com/haveniiii/PES6ANDROIDPORT).

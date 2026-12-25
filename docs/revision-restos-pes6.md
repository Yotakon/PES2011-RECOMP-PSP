# Revisión de restos de PES 6 en PES 2011 (25/12/2026)

Comprobación de si el port arrastra archivos, formatos o lógica de PES 6 que no
correspondan a PES 2011 (`ULUS10553`).

## Sistemas de paquetes y archivos

- PES 6 usa archivos AFS (`0_text.afs`, `0_sound.afs`); PES 2011 usa CPK de CRI
  (`0SOUND.cpk`, `0TEXT.cpk`, `OVER.cpk`, etc.). El port no tiene lector AFS en
  ejecución: sirve los CPK como ficheros de la ISO mediante ISO9660
  (`third_party/psprecomp/src/hle/iofilemgr.c`) y las herramientas los tratan con
  `tools/cpk.py`, `tools/overlays_cpk.py` y `tools/ovl_recomp.py`.
- `OVER.cpk` se extrae por ITOC (`overlays_cpk.py`). En PES 2011 los tamaños de
  la cabecera MWo3 cuentan desde `+0x40` y el código/datos se cargan en
  `load+0x80`; está aplicado en `overlays_cpk.py` y en
  `runtime/desktop/overlays.c`.
- Guardado: PES 6 usaba `ULES004760013000`; PES 2011 usa
  `ULUS1055300008000` (`gameName` `ULUS10553` + `saveName` `00008000`). El
  `savemenu` del port no lleva el ID antiguo: deriva la carpeta de los
  parámetros de savedata. El Archivo de opciones usa modos directos de savedata
  (0 para autoload y 3 para guardar; la carga usa el mismo camino directo); el
  menú propio de partidas solo interviene en los modos de lista (4-6), donde el
  juego nombra las ranuras.
- EBOOT: el extraído de la ISO (`EBOOT.elf`, 3 146 744 B, FNV-1a 64
  `0xD4E8EE4A5FD4F877`) coincide con el comprobado en
  `runtime/android/CMakeLists.txt`. El fichero `ULUS10553_EBOOT.BIN` de
  `PES-PSP` tiene los mismos 3 146 744 B iniciales más 344 B finales.

## Direcciones y hooks

Los hooks de `tools/hooks.txt` para PES 2011 (`08808CFC`, `088FD868`,
`08810D44`) y las semillas de `tools/seeds_runtime.txt` se comprobaron contra el
EBOOT/funciones generadas de PES 2011; no son direcciones de PES 6. La semilla
`092B4480` es la función de inicio de `game.ovl` (`build/overlays/overlays.tsv`).

## Restos heredados eliminados o corregidos

- Eliminadas las APIs heredadas de la base PES 6 que el port de PES 2011 no
  usaba: `psp_io_disc_virtual`, `psp_io_disc_virtual_file`, `psp_io_disc_lbn`,
  `psp_io_disc_read`, `psp_io_disc_patch`, `psp_io_disc_extent`,
  `psp_io_disc_read_notify` y `psp_savedata_notify`, junto con sus tablas
  (`g_vext`, `g_patch`) y el gancho de patches en `do_read`/`do_open`.
- Implementado `sceIoMkdir` (`0x06A70004`), que PES 2011 importa y antes caía en
  el stub de llamada no implementada; crea la carpeta bajo la raíz del port y
  devuelve éxito si ya existe.
- `sceRtc`/reloj libc mantienen la fecha fija heredada de la base (2006-10-13)
  para que las ejecuciones sean reproducibles; PES 2011 no depende de esa
  fecha, se deja documentado.
- El menú de partidas (`savemenu.c`) viene de PES 6: cuando el juego nombra una
  sola ranura, ofrece 8 ranuras virtuales (`NAME`, `NAME_2`...). El Archivo de
  opciones no pasa por ahí (usa modos directos); queda pendiente verificar el
  guardado/carga de partidas de PES 2011 que usen modos de lista.

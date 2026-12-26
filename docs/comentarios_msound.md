# Comentarios (MSOUND): identificación y medición

## Qué hay en los CPK de sonido

`msound_index.py` lee la ITOC de los CPK de sonido de ULUS10553:

| CPK | Entradas | Contenido |
|---|---:|---|
| `MSOUND.cpk` | 5388 | **todo voz/comentario**: RIFF WAVE ATRAC3plus mono 44.1 kHz, bloque de 192 B (`fact` con `end_sample`, `first` y extra); 5,04 h en total; 0,405 s mín, 2,00 s mediana, 14,99 s máx |
| `0SOUND.cpk` | 622 | estéreo ATRAC3plus (música, ambiente y público); 7,54 h, mediana 30,5 s |

Los IDs de `MSOUND` van de 0 a 5387. No hay nombres de archivo en la ITOC; la
identificación de cada frase es por ID y hash FNV-1a 64 del RIFF completo.
Cada entrada de `MSOUND` pasa por `sceAtracSetDataAndGetID`/`sceAtracDecodeData`
del EBOOT (hilos CRI ADXATR) y se mezcla en la salida por `audio.c`.

## Herramientas

- `tools/msound_index.py MSOUND.cpk --out build/msound_index.tsv` (o
  `--summary`; `--voice` filtra solo voz) genera el índice TSV:
  `id offset size codec channels rate block samples first duration_s data_off data_size hash64`.
  También acepta `0SOUND.cpk` (y cualquier CPK con TOC/ITOC similar).
- `runtime/common/atrac.c` registra cada clip de voz (mono 44.1k/192) en el
  `log.txt`: `[voz] ev=inicio|carga|fin|libera|reset t=... aid=... hash=...
  dur=... muestras=... primer=... cur=... resto=... dec=... fin=... llam=...
  activas=...`. `carga` sale al añadir datos en streaming y actualiza el hash
  (el de `inicio` es parcial en esos clips); `activas` cuenta otras voces que
  aún no han terminado al empezar esta. Se apaga con `PES11_MSOUND_LOG=0`.
- `tools/msound_report.py log.txt --index build/msound_index.tsv` cruza los
  hashes con el índice y resume: frases iniciadas, terminadas (`fin`), cortadas
  antes de `fin` (muestras/ms que faltan por decodificar), solapes (por `activas`
  y por intervalos de decodificación) y repeticiones por ID. Si el log trae
  `[audio]`/`[canal]` añade liberaciones de canal con cola, underruns y pérdidas
  del anillo. `--verbose` lista todas las frases.
- El registro de audio (`PES11_AUDIO_LOG=1`, activo en Android) sigue midiendo
  por canal la cola, underruns, liberaciones con muestras pendientes y cortes.

## Prueba en host del instrumental

`clip0.at3` (MSOUND ID 0, hash `0701a1e0d27aadcb`, 215925 muestras, 4,896 s):

- Decodificar 2 bloques (3912 muestras) y liberar antes de terminar:
  `[voz] ev=libera ... resto=212013 dec=3912 fin=0` → el informe marca 1 frase
  cortada, 4807,6 ms sin decodificar.
- Decodificar hasta `fin`: 106 llamadas, `dec=215925`, `resto=0`; el informe la
  marca terminada y el hash resuelve `id=0`.
- `build/test_audio_latency` comprueba el colchón de 1536 muestras del mezclador.

## Verificación en PPSSPPHeadless (juego original)

`PP_REALTIME=1 PP_LOG=d PP_DUMP_AUDIO=out.wav tools/partido.sh original DATA.BIN SALIDA
PPSSPPHeadless` guarda en `log` las líneas `[Atrac]`, `[sceAtrac]` y `[sceAudio]` del emulador y
la mezcla en `out.wav`. `tools/pp_atrac_report.py pp.log --index build/msound_index.tsv
[--verbose]` reconstruye cada stream ATRAC (`SetDataAndGetID`, `GetSoundSample` =
`end_sample - 1`, `GetChannel`, `GetBitrate`, `DecodeData`, `AddStreamData`, `Release`) y empareja
cada voz (canal 1, bloque 192) con los IDs de MSOUND por su total de muestras.

Captura de 301 s emulados (amistoso Austria–Austria, PAD de `partido.sh` original):

- 20 streams ATRAC: 14 voces MSOUND y 6 pistas estéreo de `0SOUND` (música/ambiente).
  **14/14 voces con `finish=1`** y muestras decodificadas = declaradas (+1 por la convención de
  `soundSample`), 0 liberadas antes de acabar y **0 pares de voces abiertas a la vez** (0 solapes).
- IDs resueltos por duración: 4414 (4,89 s), 4426 (2,79 s), 4402 (7,69 s), 4470 (6,92 s),
  4524 (1,72 s), 4006 (2,62 s), 4053 (0,98 s), 1621 (1,08 s), 1520 (4,78 s), 1164 (5,32 s),
  1549 (8,06 s); ambiguos por duración repetida: 2896/4389 (8,24 s) y 7 candidatos para 1,58 s
  (el hash del recomp sí desempata). Las pistas estéreo sí se liberan sin `finish` al cambiar de
  música o escena, como es normal.
- Sin `--realtime`, PPSSPP desacopla los hilos de audio (decodifica en ráfagas y no completa las
  voces), así que ese registro no sirve para medir cortes. Con `--realtime`, aunque el render
  software del dispositivo no dé 60 fps, el audio va a ~1x (una voz de 1,72 s tardó 2,07 s en
  decodificarse) y el resultado coincide con el recomp: voces completas y en serie.
- `out.wav`: 301,03 s, 44,1 kHz, estéreo, 16 bits; es la mezcla completa (no se usó para separar
  voces).

## Medición en partido (recomp, host)

Captura de host (`build/partido_msound`, 900 s de alarma, PAD que entra a un
amistoso Austria–Austria y lo pausa a los ~180 s de juego; `PES11_MSOUND_LOG=1`,
`PES11_AUDIO_LOG=1`). El reloj `t=` de `[voz]` es el tiempo de juego
(`psp_time_usec`). Primeros ~60 s de partido, tras la previa:

- **8 frases iniciadas, 7 terminadas completas** (`dec = muestras`, `resto = 0`,
  0 muestras sin decodificar) y la octava congelada por la pausa (sin `fin`, no es
  un corte). 0 solapes (`activas=0` y 0 pares con decodificación simultánea).
- IDs de MSOUND identificados por hash: 4530 (2,84 s), 4551 (0,95 s), 4777
  (1,71 s), 4645 (1,01 s), 379 (0,96 s), 3545 (2,06 s), 3601 (4,55 s) y el
  último de 9,31 s entre 2871 y 2873 (misma cabecera y duración; se resuelve con
  el hash completo que añade `ev=carga` en streaming).
- Cada frase tarda en decodificarse lo que dura su audio (p. ej. 125095 muestras
  en 2,819 s de juego): el hilo CRI va acompasado por `sceAudioOutputBlocking`
  a 44,1 kHz. El `Release` del ATRA llega 0,03–1,35 s después de `fin`, sin
  repercusión audible porque la decodificación ya terminó.
- En host no hay sink (`pes11_audio_set_sink` solo se usa en Android): el anillo
  no se drena, no hay `[canal]`/`[audio] ... queued`/underrun ni WAV de mezcla.
  Esas colas, `cut_tail` y underruns en partido se miden con el `log.txt` de
  Android (`PES11_AUDIO_LOG=1` ya activo; `[voz]` va al mismo archivo).
- La emulación de escritorio va a ~29–46 vblancos/s (menos que 60), por lo que la
  previa del partido tarda varios minutos; el PAD de `tools/partido.sh` está en
  vblancos de 30 Hz y con el reloj de 60 Hz se pasa por `PAD=...` (secuencia
  usada: `X, X, START`, `X` cada 900, 16 botones de configuración cada 120,
  luego `X`/`START` cada 300).


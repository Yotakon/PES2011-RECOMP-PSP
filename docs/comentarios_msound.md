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

## Dispositivo (port v0.40)

Segundo `log.txt` de partido (mismo Retroid, 3x, 110 s):

- **MSOUND**: 6 frases, 5 completas (IDs 4526, 1886, 1770, 4286 y 1614) y la 6.ª (ID 1518,
  10,48 s, 462 256 muestras) en curso al cortarse el log (dos `ev=carga`, 153 416 muestras
  decodificadas); 0 cortadas y 0 solapes.
- **Rendimiento**: 47,3 / 37,8 / 34,7 / 51,6 / 54,7 / 55,6 / 45,3 fps por bloques de 15 s; el
  partido sube a 51,6–55,6 fps (v0.39: 31,7–51,0), con juego 9,9–12,6 ms y GE 8,3–10,5 ms.
  Vídeo (37,8 fps, juego 12,2 ms) y previa (34,7 fps, GE 11,6 + espera 10,4 + presentación 8,4 ms)
  siguen por debajo de 60.
- **Audio**: 33 underruns (ch8 14/135 ms, ch4 11/106 ms, ch5 6/60 ms, ch6 2/10 ms); 24 en
  t=15–45 (vídeo/menús) y 8 en partido. A t=104–106 s la mezcla llega al 150 % del fondo de
  escala y el limitador comprime el 100 % de las muestras ~2 s (sin clipping duro).

## Dispositivo (port v0.39)

`log.txt` de un partido en el Retroid (Adreno 610, 2278x1080, cuadro 480 a 3x, 105 s),
analizado con `msound_report.py --index build/msound_index.tsv`:

- **MSOUND**: 3 frases en partido (IDs 4530, 1755 y 4081); 3/3 con `fin` y todas las muestras
  decodificadas, 0 cortadas y 0 solapes. El flujo de comentarios no pierde ninguna.
- **Bajones de fps**: 45,9 / 29,8 / 45,5 / 31,7 / 51,0 / 27,6 fps por bloques de 15 s (en partido
  31,7 → 51,0 → 27,6). CPU por cuadro en los bloques lentos: juego 13,4 ms con GE 2,9 ms; juego
  8,7 ms con GE 15,9 ms (14,9 ms de espera); juego 10,2/GE 10,8; juego 11,8/GE 10,9. El
  presupuesto de 60 Hz es 16,7 ms.
- **Audio**: 34 underruns reales = 350 ms sin muestras: ch8 20 (212 ms), ch4 8 (98 ms), ch5 4
  (27 ms), ch6 2 (13 ms); en partido 6 (ch5 4, ch8 2). El colchón adaptativo ya estaba en 6144
  (139 ms) y aun así se vacía: en los tramos de ~30 fps el juego entrega ~40,7 k muestras/s en
  vez de 44,1 k. El `release with 9504 frames (215,5 ms)` de ch8 es el corte de la música al
  pasar del menú a la película, no un bajón.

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


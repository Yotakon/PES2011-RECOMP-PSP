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

## Medición en partido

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


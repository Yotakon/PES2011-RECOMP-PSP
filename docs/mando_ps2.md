# Mando nativo de PS2 en PES 2011 PSP (ULUS10553)

Referencias: PS2 `SLUS_219.42` (EBOOT) y `game.ovl` (`ps2_over/031.bin`, base `0x0099C000`);
PSP `ULUS10553_EBOOT.BIN` y `game.ovl` (base `0x08F31000`, código `0x08F31080`).

## 1. Módulo de mando de PS2

- Bucle principal (`0x0014FA70`) llama una vez por pasada a `0x00150150`: recorre los 8 puertos,
  lee el paquete con `0x00150DD0` y lo procesa con `0x00150240`.
- Estado por puerto: **88 bytes** en `0x0054C430 + puerto*88` (`0x54C430`..). Campos:
  - `+0x00`..`+0x13`: paquete de 20 bytes (botones crudos y presiones/ejes).
  - `+0x14` pulsados (flanco), `+0x18` soltados, `+0x1C` mantenidos, `+0x20` repetición.
  - `+0x24`/`+0x28`/`+0x2C`/`+0x30` y `+0x34`/`+0x38`: estados auxiliares.
  - `+0x40`..`+0x4F`: presiones procesadas de los 16 botones (0..255).
  - `+0x50`..`+0x57`: los 8 sentidos de los dos sticks (cada eje en negativo/positivo, 0..255).
- Getters: `0x00150050` mantenidos, `0x00150090` flanco, `0x00150010` repetición; `0x0014FD90`..`0x00150010`
  el resto. El valor por defecto de repetición está en `0x003FEA20` = `(1,1),(14,4),(14,1)`.
- Paquete crudo que consume `0x00150DD0` en `0x54C950`: `+0` estado (0 conectado), `+1` tipo
  (`0x73`/`0x79`), `+2..3` botones activos a bajo, `+4..7` cuatro ejes (derecho X/Y, izquierdo X/Y),
  `+8..19` presiones. `0x00150DD0` copia a la estructura: `+0..1` botones, `+2..5` ejes,
  `+6..17` presiones y `+18` estado.

### Mapa de botones procesado (bit = pulsado)

| Bit | Botón | Bit | Botón |
|---:|---|---:|---|
| 0 | SELECT | 8 | L2 |
| 1 | L3 | 9 | R2 |
| 2 | R3 | 10 | L1 |
| 3 | START | 11 | R1 |
| 4 | ARRIBA | 12 | TRIÁNGULO |
| 5 | DERECHA | 13 | CÍRCULO |
| 6 | ABAJO | 14 | CRUZ |
| 7 | IZQUIERDA | 15 | CUADRADO |

### Reloj / tabla de pasos

- `0x0026E5B0` guarda el modo y llama a `0x0026E4A0`: modo 0 = 60 Hz, 1 = 50 Hz, 2 = 30 Hz, 3 = 15 Hz.
- La tabla de pasos por segundo de PS2 está en **`0x003FD838` = `{60, 50}`** (bytes `3C 32`), usada por
  `0x001BFD30` y `0x001F6B50`/`0x001F6D70` con el índice de modo `0x001C96B0` (`uRam005D01A4`).
- En PSP la tabla equivalente es **`0x08AA92B4` = `{30, 25}`** (la mitad, porque el partido corre a
  30 Hz). Con el modo 60 Hz nativo se deja como en PS2: **`{60, 50}`**.

## 2. Diferencias reales PSP frente a PS2

El EBOOT de PSP conserva el mismo módulo de mando de PS2 (estado de 88 bytes en `0x08B09CE4`,
`0x08821AA4` recorre los 8 puertos, `0x088220EC` lee/adapta, `0x08821B8C` procesa, getters
`0x08821758`..`0x08821A0C` equivalentes a los de PS2, tabla de repetición `0x08AA9B04` = misma
`(1,1),(14,4),(14,1)`). Las diferencias están en el adaptador y en dos umbrales del procesado:

- `0x08A3891C` lee `sceCtrlReadBufferPositive` (mapa PSP de 12 botones y un stick) y construye el
  paquete de 20 bytes. Mapea L→L1 (`0x0400`) y R→R1 (`0x0800`); no genera L2/R2 (`0x0100`/`0x0200`),
  L3/R3 ni stick derecho (lo deja a 128). Además, en `0x08A38A74`..`0x08A38B20` convierte los
  extremos del nub izquierdo (`lx<48`/`lx≥209`, histéresis 64/193) en L2/R2.
- Procesado `0x08821B8C` frente a PS2 `0x00150240`:
  - zona muerta de los ejes **65** en PSP frente a **38 (`0x26`)** en PS2 (cuatro `slti` en
    `0x08821C34`, `0x08821C5C`, `0x08821C80`, `0x08821CA4`);
  - el bit analógico de los 8 sentidos se marca con presión **≥129** en PSP frente a **>0x60 (≥97)**
    en PS2 (`slti 129` en `0x08821F14`).
- El resto de constantes y el orden de cálculo coinciden con `0x00150240` (presiones, flancos,
  repetición 14/4, umbral del contador de repetición).

## 3. Cambios del port

- `third_party/psprecomp/src/hle/misc.c` / `hle.h`: estado de mando PS2
  (`psp_ctrl_set_ps2` / `psp_ctrl_get_ps2`: 16 botones del mapa PS2, sticks izquierdo y derecho).
  `psp_ctrl_set` (mapa PSP) sigue existiendo para las pantallas propias y convierte L/R→L1/R1; los
  mandos `mando.txt` antiguos de 12 botones se siguen leyendo.
- `runtime/common/ps2pad.c`: hook de función en `0x08A3891C` (`ps2_pad_read`), que construye el
  paquete crudo de 20 bytes con los botones PS2, los dos sticks y presiones 0/255 equivalentes a
  pulsación completa. Hooks de sitio `pad_deadzone` (los cuatro `slti`) y `pad_axis_active`
  (`0x08821F14`) aplican los umbrales de PS2. Todo se activa siempre; no hay opción de menú.
- `runtime/common/mode60.c`: tabla `0x08AA92B4` = `{60,50}` como `0x003FD838` de PS2. El bucle del
  mando se actualiza una vez por vblank a 60 Hz, como `0x0014FA70` en PS2; la repetición 14/4 dura
  233/67 ms.
- Android (`runtime/android/main.c`, `LauncherActivity.java`): botones táctiles con el mapa PS2
  (L1/L2/R1/R2 con etiquetas, L3/R3, SELECT/START y cruceta/acciones) y dos sticks táctiles; mapeo
  físico de 16 botones (`PAD_DEFAULT` extendido al final para conservar `mando.txt` anteriores),
  gatillos L2/R2 y sticks izquierdo/derecho del mando (`AXIS_Z/RZ`, con `RX/RY` si vienen así).
- `runtime/desktop/main.c`: activa el hook; `PES2011_PAD` sigue usando máscaras PSP y se convierten
  a PS2 (L/R→L1/R1) para el hook.

## 4. Comprobaciones

- [x] Análisis estático de PS2 (`SLUS_219.42`): módulo de mando, tabla `{60,50}` y umbrales.
- [x] Generación del C recompilado con los hooks (`tools/hooks.txt`): `ps2_pad_read` enganchado en
  `0x08A3891C`, `pad_deadzone` en los cuatro `slti`, `pad_axis_active` en `0x08821F14`.
- [x] Prueba de host (`build/test_ps2pad`, con `build/tk/libpsprecomp.a`): tabla `0x08AA92B4`
  = `{60,50}`; paquete crudo de 20 bytes con L2/R2/L1/R1/CUADRADO/ARRIBA y sticks asimétricos
  (`00 73 70EF 30 220 10 200`); zona muerta 38 y bit analógico ≥97; conversión `psp_ctrl_set`
  L/R→L1/R1 (`0x0C00`). El binario de escritorio arranca 5 s, llama al hook y registra
  `[mando] entrada PS2 nativa activa`, sin avisos de tabla ni fallos de escritura.
- [x] CI de Android (run `51817328910`, commit `431a42d`): compila el APK arm64 con Vulkan
  (`Recompilar a C`, `APK arm64-v8a` y publicación correctos).
- [ ] Prueba en partido en dispositivo: L2/R2, stick derecho y tiempos de pulsación (pendiente).

## 5. Sistema de control de partido PS2 frente a PSP (2026-12-26)

- **Instantánea de entrada**: PS2 `game.ovl` (`ps2_over/031.bin`, base `0x0099C000`) construye en
  `0x00A113D0` una instantánea por puerto en `0x00D2F580` (8 × 24 B): 4 palabras de máscaras
  (pulsado, soltado, mantenido, repetición) y 8 bytes de direcciones de sticks en `+0x10..+0x17`.
  La llama el paso de partido del EBOOT `0x00264E20` (tras `0x00264E10`). Su tabla de expansión de
  28 bits está en `0x00D11870`. PSP es equivalente en `0x08FA5258` (instantánea en `0x092B58A0`,
  tabla en `0x09298F98`, llamada desde `0x088F3E4C`).
- **Diferencia de mapa de botones**: la tabla PS2 `0xD11870` es
  `{0..15, 12,13,14,15, 13,14,15,12, 11,9,14,12}`; la PSP cambia el bit 8 para que salga de
  SELECT (bit 0) en vez de L2 (bit 8), el 25 de L1 en vez de R2 y los alias 20..23 de botones de
  acción a cruceta. El port escribe la tabla PS2 en `0x09298F98` mediante el hook de
  `0x08FA5258` (`ps2pad.c`, `ps2_snapshot`), de modo que **L2 (0x100)** vuelve a ser el bit de
  estrategia/nivel que comprueban las funciones de partido (p. ej. `0x08FA0910` y `0x08FA6250`).
- **R1 repetido**: la actualización de entrada de jugador PS2 `0x00A119E0` (PSP `0x08FA5830`) copia
  las máscaras de la instantánea en el objeto en `+0xB0` (mantenido) y `+0xB4` (pulsado), sin
  convertir R1. El estado de jugador con balón (PS2 `0x00B25E74`, PSP `0x090B7B78`) lee
  `[+0xB4] & 0x800` (R1 pulsado), incrementa `[+0x50]` y lo satura en 3; ese contador entra como
  `+0x50 << 10` en el cálculo de velocidad/avance del balón, por lo que pulsar R1 repetidamente
  acelera el avance sin cambiar de acción. La PSP añadió en `0x08FA5830` el bloque
  `0x08FA5B0C..0x08FA5BE4` que, con 2 pulsaciones de R1 en 16 pasos, **borra R1 (0x800) y pone
  R2 (0x200)**; por eso el port lo anula en el sitio `0x08FA5B20` (`ps2_no_r1_convert`, pone
  `$t0=0` para que el bucle sólo cuente el cuadro actual y nunca llegue a 2).
- **Puertos**: EBOOT PSP `0x088220EC` mapea el puerto lógico 0..7 a s4 con la tabla `0x08AA9B1C`
  = `{0,4,1,2,3,5,6,7}` y llama a `0x08A3891C(a0=s4>>2, a1=s4&3, a2=paquete)`. El hook invierte
  esa tabla para escribir el paquete de cada puerto lógico; HLE tiene 8 estados independientes
  (`psp_ctrl_set_ps2_port` / `psp_ctrl_get_ps2_port`).
- **Presiones**: `0x088220EC` sobrescribe las 8 presiones de RIGHT/LEFT/UP/DOWN/CÍRCULO/CUADRADO/
  TRIÁNGULO/CRUZ con 0/255 a partir de los bits digitales, pero conserva las cuatro presiones de
  L1/R1/L2/R2 en los bytes 16..19 del paquete de 32 B (`+16 L1, +17 R1, +18 L2, +19 R2`). El hook
  escribe ahí las presiones 0..255 del puerto; `0x08821B8C` las traslada al estado procesado.
- **Direcciones y sticks**: el paquete del puerto lleva `+4..5` stick derecho y `+6..7` izquierdo
  (X/Y, centro 128); el procesado PS2 `0x08821B8C` genera 8 bytes de dirección en `+0x50..+0x57`
  (izquierdo −/+, +, −/+, derecho −/+, +, −/+) con zona muerta 38 y bit analógico ≥97, y la
  instantánea los copia a `+0x10..+0x17`. El procesado de ángulos PS2 `0x00A124F0` (PSP
  `0x08FA6580`, llamado por el paso de partido) es el que consume esas direcciones por puerto.
- **Android**: la cruceta y los gatillos que llegan como ejes usan directamente los bits PS2 y ya
  no pasan por `mando.txt` (`key_bit`). Opción **Controles > Gatillos analógicos (R2/L2)**,
  desactivada por defecto: apagada, L2/R2 son digitales (eje > 0,5, tecla o botón táctil) y L1/R1
  siempre son digitales; encendida, solo R2/L2 envían presión 0..255 desde `LTRIGGER/BRAKE` y
  `RTRIGGER/GAS` (`controles.txt`: `tactiles=N analogicos=0/1`). El stick derecho elige el par de
  ejes con más recorrido entre `AXIS_Z/RZ` y `AXIS_RX/RY` (no mezcla un eje de cada par) y
  `axis_u8` convierte -1..1 a 0..255 con centro 128 de forma simétrica.

### Comprobado y pendiente
- [x] Host (`build/test_ps2pad`): tabla PS2 en `0x09298F98` (28 palabras), sitio `0x08FA5B20`
  deja `$t0=0`, puerto lógico 1 con botones/ejes/presiones propias, puerto lógico 2 sin pulsar,
  compatibilidad `psp_ctrl_set`. `game.ovl` recompilado con `ps2_snapshot` y
  `ps2_no_r1_convert`; arranque headless de 8 s sin errores.
- [x] Partido real en host headless (`PES11_GE_NODRAW=1`, savedata de `tools/partido.sh`):
  la instantánea `0x08FA5258` se ejecuta desde el vblank 48317 y, tras pulsar X en el 49200 para
  entrar en juego, la actualización de jugador `0x08FA5830` recibe R1+ARRIBA en `+0xB0`/`+0xB4`
  como `0x01000810` (bit R1 `0x800`; `0x01000000` lo añade el remapeo `0x089328B4`). El contador
  `+0x50` de `0x090B7B78` pasa por 0,1,2 y 3 con R1 pulsado. Doble pulsación de R1 a 9 vblancos:
  con el hook `ps2_no_r1_convert` activo `+0xB0`/`+0xB4` siguen en `0x800`; en el harness con el
  hook desactivado el bloque PSP los convierte a `0x200`. Ningún valor del partido contiene `0x200`.
- [ ] Prueba en dispositivo del avance con R1 repetido, L2 de estrategia/nivel, presiones y stick
  derecho. La predicción del balón PS2 2011 está verificada en binario: mismo predictor y factor
  `1.0` a 60 Hz que la PSP en modo 0, con índices fijos sin escalar (ver `docs/estado.md`).

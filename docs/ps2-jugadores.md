# Modelos de jugador y animaciones de PES 2011 PS2 → `.p11m` (26/12/2026)

Conversión offline desde `~/ps2work/0_text.afs` (release 2011PS2, SLUS_219.42) usando
el mapa de `PES-PSP/kitserver11/docs/mapa_0text_ps2.md` y los formatos medidos en
`kitserver11/docs/modelos_ps2_vif.md` y `animaciones_ps2.md`.

Herramientas (con `--help`, probadas con datos reales):

- `tools/jugador_ps2_a_p11m.py`: cuerpos de jugador (entradas 1185–1335).
- `tools/anim_ps2_a_p11m.py`: animaciones de cuerpo (pistas de 19 huesos).

```sh
python3 tools/jugador_ps2_a_p11m.py ~/ps2work/0_text.afs --lista
python3 tools/jugador_ps2_a_p11m.py ~/ps2work/0_text.afs 1187 salida.p11m
python3 tools/jugador_ps2_a_p11m.py ~/ps2work/0_text.afs --todos assets/players_ps2/bodies

python3 tools/anim_ps2_a_p11m.py ~/ps2work/0_text.afs --lista
python3 tools/anim_ps2_a_p11m.py ~/ps2work/0_text.afs 124 salida.p11m
python3 tools/anim_ps2_a_p11m.py ~/ps2work/0_text.afs --todos assets/animations/body
```

## Formato `.p11m` ampliado

- **GEOM `vertex_format=1` (44 B por vértice):** `pos f32x3` (mundo, bind pose),
  `normal i16x4` (normalizado /32767), `uv f32x2`, `rgba u8x4`, `joints u8x4`
  (índices a `SKEL`), `weights u16x4` (relativos, se normalizan al usar). `vfmt=0`
  (24 B, estadios) no cambia.
- **`TEX` vacío permitido** cuando ningún material referencia textura (cuerpos con
  texturas de kit/piel externas).
- **Modelos `tipo=animacion`:** `SKEL + ANIM + META` sin `GEOM/MATL/TEX`; el
  validador los acepta y valida huesos, canales, tiempos crecientes y valores.

## Cuerpos PS2 (`assets/players_ps2/bodies/`)

- De 1185–1335 hay **73 cuerpos reales** (2 bloques: LOD alto y bajo) y 78 plantillas
  de 546 B. Se convierte el **bloque 0 (LOD alto)** con su botín incluido; el bloque 1
  queda pendiente.
- 73/73 convertidos y validados (`11,2 MB`). Todos comparten la misma tabla 1 de 19
  matrices y la misma tabla de padres (`FFFF,0,1,1,2,3,0,6,6,7,8,6,4,5,9,10,11,14,15`),
  así que el `SKEL` es único.
- Trozo VIF: posiciones int16 `/32`, normales int16 `/32767`, UV u16 `/4096`, pesos
  12 bits (1..4 huesos, suma 4093..4096 por redondeo), rachas de triángulos con ADC y
  paridad global. Se omiten los triángulos degenerados (en 1187: 467 de 3672).
- Slots de hueso: tabla 1 `i` → hueso y marco `i`; tabla 2 `j` → par `(marco, padre)`
  de `+0x18`; se comprueba en cada modelo que `L_j · T1[k] = T1[marco]` con `k` único
  igual al padre. El vértice se pasa a bind con `M1[marco] · p_local` y se ata al
  hueso `padre` (mapea exactamente a skinning estándar con `inv_bind = inv(T1)`).
- `SKEL`: TRS local de reposo (descompuesto de las matrices de bind) e `inv_bind`
  column-major. Verificado `world_rest · inv_bind = I` (error máximo 3,6e-4) y que la
  caja en bind coincide con el cuerpo PSP 1220: PS2 1187 `x[-338.23,338.20]
  y[12.19,672.17] z[-35.06,30.03]` frente a PSP 1220 `x[-338.23,338.20]
  y[-20.91,672.17] z[-33.25,28.81]` (misma escala y ejes; diferencia de piezas).
- Normales: se niegan (en PES 6 PS2 es la opuesta a PSP; «comprobado en el botín»);
  pendiente de contrastar en PES 2011.
- Materiales: uno por `(nodo, categoría)` (p. ej. 57 en 1187), sin textura embebida
  (`tex_index = -1`), `flags` = bits bajos de `+0x40`; el estado de material PS2 y
  las texturas de kit/piel (entradas 6384+) están pendientes de empaquetar.
- Ejemplo 1187: 3068 vértices, 3205 triángulos, 67 secciones, 57 materiales,
  164 844 B.

## Animaciones PS2 (`assets/animations/body/`)

- **No se convierten ni transforman:** son las pistas originales de PES 2011 PS2 hechas
  para el esqueleto de 19 huesos de estos modelos. El bloque `ANIM v2` del `.p11m`
  guarda por pista índice, nombre, flags, nº de fotogramas, longitud del prefijo y los
  **bytes originales completos** (prefijo + fotogramas de 164 B + cola + relleno), sin
  FLIP en la raíz, sin negar la y, sin normalizar cuaterniones y sin re-muestrear.
- El runtime nativo aplicará la convención PS2 original al usar el clip: fotograma de
  164 B (4 int16 raíz + 3 float32 posición raíz + 18 cuaterniones int16), raíz con
  `q0·FLIP(0,0,1,0)`, posición `(x,−y,z)`, cuaterniones `/32767`, paso de la cola
  1/30 o 1/15 s.
- **212 entradas empaquetadas y validadas** (`53,6 MB`): **2972 pistas preservadas**
  (2860 con cola estándar, 42 sin cola estándar conservadas como `RAW`, 70 vacías con
  offset 0; **310 283 fotogramas**). Incluye las 186 parejas conocidas, **728–753**
  y **1174, 1175, 1178`. Comprobado byte a byte que las pistas empaquetadas coinciden
  con las de `0_text.afs` en 124, 497, 742, 1174 y 1178.
- Bloques del `.p11m`: `SKEL` (19 huesos de la entrada 1187), `ANIM v2` y `META`.

### Verificación modelo + todas las animaciones (26/12/2026)

`tools/verificar_ps2_jugador.py` comprueba el conjunto completo en
`assets/players_ps2/`:

- **73/73 cuerpos válidos**, todos con `GEOM vfmt 1`, 19 huesos y el **mismo bloque
  `SKEL` byte a byte** (2668 B); todos los joints < 19.
- **212/212 animaciones válidas** con el **mismo `SKEL`** que los cuerpos: no hace
  falta retarget ni conversión; las pistas se hicieron para ese esqueleto.
- **2860 pistas válidas**: se validan los 19 cuaterniones unitarios y la posición de
  raíz de los **310 283 fotogramas**, y se evalúa la pose completa (raíz `q0·FLIP`,
  posición `(x,−y,z)`, jerarquía de padres) en primer/medio/último fotograma: 0 errores.
- El cuerpo de alta poligonía contiene todos sus trozos y categorías (67 trozos, 57
  materiales en 1187); el LOD bajo (bloque 1) sigue fuera del `.p11m`.

## Pendiente

- Texturas de kit/piel y estado de material PS2; LOD bajo de cuerpos (bloque 1).
- Caras, pelo, manos y otros modelos PS2 (el segundo modelo de la cara sigue sin
  decodificar).
- 1176/1177/1179/1180 (sin pistas de este formato) y decodificar las 42 pistas RAW.


## Lectura nativa en el motor (26/12/2026)

- `runtime/render` lee directamente el cuerpo `.p11m` (`vfmt 1`, `SKEL`) y el `.p11m`
  de animación (`ANIM v2` original) y aplica la pose en GPU:
  ```sh
  ./build/render/render_test assets/players_ps2/bodies/1187.p11m salida.ppm \
    --anim-file assets/animations/body/124.p11m --anim-track 0 --anim-time 0 \
    --width 400 --height 400 --yaw 20 --pitch 0 --fov 50 --dist 2.2 --light 0
  ```
- Verificado en lavapipe: en reposo sale la T-pose del cuerpo 1187 y con la pista 0 de
  124 sale la pose de brazos arriba (captura
  `assets/reference/render_ps2_body_1187_anim124.png`); el PPM del estadio 8885 sigue
  siendo idéntico bit a bit.

## Previa de animacion (26/12/2026)

`tools/previa_anim_ps2.py` genera hoja de contactos PNG y GIF usando `render_test`
(modelo + pista de animacion). Probado con el modelo 0 de cuerpo PS2 (entrada 1185)
y la pista 0 de la animacion 124 (181 fotogramas, 6 s):

```sh
VK_ICD_FILENAMES=$PREFIX/share/vulkan/icd.d/lvp_icd.aarch64.json \
python3 tools/previa_anim_ps2.py --model assets/players_ps2/bodies/1185.p11m \
  --anim assets/animations/body/124.p11m --track 0 \
  --out assets/reference/previa_ps2_model0_anim124_t0
```

Salidas: `assets/reference/previa_ps2_model0_anim124_t0.png` (hoja 4x2) y `.gif`
(61 fotogramas a 10 fps). El cuerpo se dibuja sin texto de kit/piel (blanco) porque
esas texturas aun no estan empaquetadas; la deformacion es la animacion PS2 original.

## Carga y montaje en SLUS_219.42 (Ghidra, 26/12/2026)

Proyecto `build/ghidra_ps2/SLUS219` (programa `SLUS_219.42`). Las mallas NO están
en el ejecutable: vector de ficheros AFS en `0x00420AE0` y procesado en
`0x0017D370` (`0_text.afs`, `0_sound.afs`, `over.afs`...); los modelos de jugador
están en `0_text.afs` (1185-1335) y los kits en entradas K (6427+).

- **Decodificador de entradas K:** `FUN_001b1140(entry)` deshace el XOR de las 4
  palabras de cabecera (`+0x20` con `(k18+k1c)&0x2DD795AC`, `+0x24` con
  `(k1c-k14)&0x5D54FC78`, `+0x2C` con `(k14&0xF7B5B641)+k10`, `+0x34` con
  `k10-(k18&0x78D50165)`); después zlib (`+0x20`, `comp`, `orig`). Llamadores:
  `0x001B1BA0`, `0x001B3400`, `0x001B3910`, `0x001B3990`.
- **Carga de imágenes de kit:** `FUN_001b1ba0` recorre 4 ranuras de 0x28 B en
  `0x00561450` (descriptor de entrada K: cabecera +0x20..0x4e, imagen y estado),
  decodifica la entrada K y crea las 3 texturas del kit con
  `FUN_0014cf50(...,2,0x200,0x100)` (512x256), `FUN_0014cf50(...,2,0x100,0x80)`
  (256x128) y `FUN_0014cf60(...,2,0x40,0x20)` (64x32); enlaza estados en las
  ranuras (`FUN_001b39f0`/`FUN_001b4000`) y usa nombres `BOOT`/`BOOTSET` y
  `tex_uni_01`/`uni_*` para otras texturas de jugador (0x305188, 0x305738, 0x3064xx).
- **Pendiente de localizar:** la rutina de montaje del cuerpo (entrada 1185-1335:
  cabecera 0x80, tablas de huesos 19/28, nodos, trozos VIF, selección
  `(nodo, categoría)` -> textura/material y transformación de UV). No aparece aún
  en EBOOT; puede estar en los overlays de `over.afs` o en funciones de render
  sin referencia a los IDs. Siguiente: seguir las ranuras de recurso `0x561450`
  y las escrituras de estado de material (`+0x40..+0x90` del trozo).


## CI Ghidra `game.ovl` (26/12/2026)

- Workflow `.github/workflows/ghidra_ps2.yml` (run `51980317128`, ok en 3m13s):
  descarga `over.afs` de la release `2011PS2`, extrae `031.bin` (`MWo3`, base
  `0x0099C000`), instala Ghidra 11.2.1 + `ee-reloaded` v2.1.24 y analiza en 152 s
  (`4272` funciones). Artefacto `ghidra-game-ovl`: `game_callgraph.tsv` (4269
  lineas) y `ghidra.log`.
- El callgraph de `game.ovl` **no llama directamente** a `0x001B1140` (decode K) ni
  `0x001B1BA0` (carga de kits); el montaje del cuerpo no esta entre las funciones
  con esas llamadas. `game.ovl` llama sobre todo a `0x001A53E0` (47), `0x001AB7C0`
  (38), `0x001A5A20` (28), `0x001B07C0` (24), `0x001AB7D0` (20) y `0x001A5900` (16);
  `0x001A53E0`/`0x001A5A20` son APIs graficas de EBOOT.
- Siguiente: exportar callgraph de EBOOT (`build/eboot_callgraph.tsv`, 9402
  funciones) y cruzar los llamadores de las APIs graficas `0x1A5xxx`/`0x1B0xxx`
  con las funciones de `game.ovl` para localizar el montaje de malla/materiales.


## Seguimiento Ghidra en local (26/12/2026)

- Decompilados `0x395EA0`, `0x1F9850`, `0x1F9C50`, `0x1B10C0`, `0x1B19F0`,
  `0x1B1AE0`: son gestores de ranuras de textura/estado GS (`0x395EA0` recorre
  23 ranuras `0x240` B en `0x5CCB74` y llama a `0x1B1AE0`/`0x1B10C0`; `0x1F9850`
  inicializa los 23 slots y llama `0x1B19F0`, que recorre `pbGpffffc69c` y sube
  cada textura con `0x1B1BA0`). No son el montaje de la malla.
- `0x1F9850` y `0x395EA0` quedan descartados como ensamblador del cuerpo; el
  siguiente candidato es el codigo del jugador en `game.ovl` que usa las ranuras
  de textura y la camara PS2 (`0x1A55F0/0x1A5670` documentadas en PES6), buscando
  referencias al slot de textura `0x5613F0` y a la estructura de huesos `0x5CCB74`.

- **Siguiente capa EBOOT (local):** `0x1F9FA0` (1164 B) es la funcion de escena/partido: llama a camara `0x1A5400/0x1A56E0`, actualiza `0x1A1100/0x1ACE90/0x1F9E20/0x1F5990` y llama a `game.ovl` (`0xA09430`, `0xA1D990`, `0xBA82A0`, `0xBD5F40`, `0xBF2500`, etc.). `0x1F9850` (texturas/kit) lo usa `0x1F9C50`. Candidatos para el jugador en `game.ovl`: `0xA09430`, `0xA1D990`, `0xBA82A0`, `0xBD5F40`, `0xBF2500` (decompilar en el proyecto CI/local).


## GS dumps de PES 2011 PS2 (26/12/2026)

Dos volcados PCSX2 (`20261226130710` partido y `20261226130952` vista cercana/edicion)
permiten fijar por primera vez la asignacion real textura/material/UV. Herramienta:
`PES6-RECOMP-PSP/tools/ps2/gsdump_inspect.py` corregido en `0b7bacc`.

- **Formato STQ en PCSX2 (corregido):** el bloque de 16 B es `S,T,Q,extra` float32;
  la UV de GS es `S/Q,T/Q`. El parser anterior leia solo 8 B y dejaba una Q vieja,
  dando ST falsos. Con `S,T,Q` las UV de los dibujos coinciden al 1/1000 con
  `p11m` (`raw/4096`) en piel y kit: nodos `0x65` (piel) y `0x68/0x6b` (kit), y
  confirman que los cuerpos 1185-1335 son los mallas usadas en el volcado.
- **Kits K (6427+):** las 3 imagenes de una K son **mips con paleta compartida**,
  no 3 partes: img0 512x256 con paleta RGBA en `0x80` y pixeles en `0x480`;
  img1 256x128 e img2 64x32 solo indices (cabecera 0x80 + pixeles, sin paleta).
  Comprobado con la K 6685 (=8473): indices 1.0 frente a las texturas GS
  512x256 (2AA0), 256x128 (20E0) y 64x32 (30C0); el jugador lejano usa el mip
  256x128. La K 1342 corresponde al kit blanco.
- **Piel/cuerpo (global):** la entrada **6383** es el contenedor tipo `0TEXT` de
  piel: img6 `id=0x3e8` 256x128 PSMT8 = textura GS 3980 **exacta** (indices 1.0);
  img7-img18 son las **12 paletas** (1024 B, solo paleta) y se usan como CLUT de
  la textura (cbp 3F7C/3F94/3F9C/3F9E...). img0 es 32x32 PSMT4 `id=0x41a`
  (coincide con el nodo `0x41a` del cuerpo; pendiente de identificar su uso).
  Los 57 materiales del cuerpo se reparten asi: nodo `0x65` -> piel 3980;
  nodos `0x68/0x6b` -> atlas de kit; nodo `0x70` -> botin/calcetin.
- **Botines (nodo 0x70):** los trozos `n0070_c00/c37` se dibujan con **U x2**
  (V x1, offset 0) sobre una textura 256x256 (p. ej. TBP 20E0, cbp 3D8C/3D48).
  Los dos jugadores cercanos comparten los **mismos indices** del botin y cambian
  solo la paleta (cbp). Ojo: en el snapshot de VRAM el mip 256x128 del kit pisa
  la mitad superior de 20E0; el volcado no sirve tal cual para el botin completo
  y hay que localizar su plantilla/paleta en AFS o reproducir los IMAGE del GIF.
  Las entradas 6255-6375 son 256x256+64x64 con pinta de botin pero sin match
  exacto aun contra la mitad visible del volcado: pendiente.
- **Overlays de numero/nombre/crest:** varios trozos del cuerpo tienen UV fuera de
  0..1 y se dibujan aparte con texturas dinamicas pequenas (PSMT4 64x64/256x64,
  PSMT8 32x32): `n006a_c06`, `n006d_c15`, `n006e_c13/c14`, `n0079_c17`,
  `n0082_c03/c04`, etc. `n0082_c03` coincide con el draw g147 salvo traslacion
  V=-2678/4096; falta cerrar las transformaciones UV por material. Las entradas
  6410-6421 son 12 fuentes de numeros (256x128 PSMT4, paleta 16 colores en 0x40)
  y 6422-6426 cinco fuentes de letras (256x64 PSMT4); 6390-6408/6384/6389 son
  escudos/iconos 32x32. El juego compone numero/nombre en VRAM por jugador.
- **Caras y pelo son entradas aparte:** el cuerpo 1185-1335 no trae cara/pelo.
  Las caras 1501-3100 contienen modelo + segundo modelo de 4416 B + textura
  128x128 PSMT8 con paleta (p. ej. entrada 1501: imagen en 0x6170, id 1); la
  entrada 3568 tiene modelo + texturas 128x128 y 64x64 (misma paleta) y 5169
  solo modelo. Por eso la previa actual del cuerpo no puede mostrar cara/pelo.
- **Dibujos por jugador:** en el volcado de vista cercana hay 4 jugadores (2
  cercanos con kit 512x256 y 2 lejanos con mip 256x128) + balon (2720). Cada
  jugador se reparte en ~19-21 draws; un draw agrupa varios trozos/materiales
  con el mismo estado, y algunos materiales quedan ocultos bajo ropa/overlays
  (no aparecen en el volcado; p. ej. piel bajo manga larga).

Pendiente inmediato: incorporar a `jugador_ps2_a_p11m.py` la asignacion
material -> textura (kit K, piel 6383+paleta, botin) y las transformaciones UV
(botin Ux2; overlays), y validar la previa contra la captura GS.

### Uploads IMAGE del frame GS (botin correcto, 26/12/2026)

El volcado GS no es un VRAM unico: el frame trae **119 bloques IMAGE** (1,22 MB)
intercalados con los dibujos (`flg=2`), y el snapshot de VRAM contiene mezclas de
subidas de distintos momentos. De ahi que `t2160_3C28` (botin desde el snapshot)
salga con colores rotos.

- Cada bloque trae datos **lineales** (indices o RGBA de paleta) y los registros
  `BITBLTBUF`/`TRXREG`: destino `DBP`, `DBW`, `PSM` y tamano. Las paletas van en
  otro bloque IMAGE de 1024 B al `DBP=cbp`.
- **Botin:** un solo modelo 3D (geometria del nodo `0x70`) y **el juego solo
  carga un botin, el simple** (aclarado por el usuario); no hay seleccion de
  tipos activa. En esta escena el frame sube el mismo 256x256 dos veces a slots
  distintos: `IMG65` (`DBP=20E0`, `DBW=4`, 65536 B) + paleta `IMG66`
  (`DBP=3D8C`) para los cercanos, e `IMG89` (`DBP=2160`) + paleta `IMG90`
  (`DBP=3C28`) para los lejanos. **Payload y paleta son identicos byte a byte**
  (65536 B y 1024 B, rampa gris 0x27..0x50); mismo resultado en orden directo y
  CSM1. Decodificado en orden directo da el botin limpio en gris
  (`assets/reference/botin_ps2_gs_upload.png`).
- **Cara/pelo:** p. ej. `IMG75` (`DBP=2080`, 128x128, 16384 B) es la cara de
  Rooney (coincide con el snapshot salvo la zona que pisa un 8x8 posterior), y
  `IMG87` sube el pelo/otro 128x128 a `24C0`.
- Las 121 entradas 6255-6375 (119 texturas de indices distintas; 256x256 + 64x64
  con paleta gris) son botines de **versiones anteriores** que siguen en
  `0_text.afs` pero el juego ya **no carga** (aclarado por el usuario). Por eso
  el payload del frame no coincide exacto con ninguna (mejor 6255 al 73,6%; la
  mascara alfa opaca tampoco: 37194 vs 33664 pixeles). El botin simple activo se
  conoce por los bloques IMAGE del GS; falta localizar de donde lo carga el juego
  (no esta entre esas 121 entradas).


### Mapa UV unico de kit PS2 (26/12/2026, aclarado por el usuario)

En PES 2011 PS2 el kit esta mucho mas simplificado que en PES 6: hay **un solo
tipo de textura de kit con un unico mapa UV**. Aunque cambien las texturas por
equipo/equipacion, todas comparten el mismo mapa UV y el mismo orden de
elementos en el atlas (512x256; mips 256x128 y 64x32). Por eso los trozos de kit
del cuerpo (nodos `0x68/0x6b`) tienen UV fijos y el mismo conjunto de UV coincide
contra kits distintos (rojo/blanco): cambiar de kit es cambiar textura/paleta,
no el mapeo de materiales ni las regiones UV. Esto simplifica el conversor: no
hace falta tabla por kit para las piezas de kit; solo asignar el atlas de kit
unico y su paleta/mip.

## Mismo proceso que estadios aplicado a modelos de cuerpo (26/12/2026)

`tools/jugador_ps2_a_p11m.py` incorpora las mismas etapas de inspeccion, reconstruccion,
escritura y verificacion que `tools/estadio_ps2_a_p11m.py`:

```sh
python3 tools/jugador_ps2_a_p11m.py ~/ps2work/0_text.afs 1187 --vif
python3 tools/jugador_ps2_a_p11m.py ~/ps2work/0_text.afs 1187 --vif --chunk 0 --vif-detalle
python3 tools/jugador_ps2_a_p11m.py ~/ps2work/0_text.afs 1187 --vif --chunk 0 \
  --vif-hex vif_1187_c0.txt --hex-limit 64
python3 tools/jugador_ps2_a_p11m.py ~/ps2work/0_text.afs 1187 --obj 1187.obj
```

- **`--vif`** (sirve tambien para caras/pelo/balon porque solo necesita el contenedor
  `03 00 FF FF`): cabecera (huesos, pares, trozos, nodos), resumen por trozo (nodo,
  categoria, flags, bytes VIF, paquetes `grupo/grupo_info/pos/normal/pesos/uv/indices/
  aux32/color...`, indices, tiras y triangulos), detalle de cada `UNPACK`
  (`--vif-detalle`) y hex dump (`--vif-hex`, `--hex-limit`). Los cuerpos no traen
  `V4-8`/`V1-16`: su RGBA de vertice es blanco; cada trozo tiene un `V1-32 aux32` en
  addr 0 (valor 1..10) sin usar. En 1187: 67 trozos, 5 128 indices, 713 tiras,
  3 672 triangulos (467 degenerados omitidos al convertir), 334 grupos pos/normal/uv,
  259 grupos con pesos.
- **`--obj`**: reconstruye en pose de bind (posiciones de motor, normales negadas,
  UV /4096) y agrupa por material/seccion; 1187 produce 3 068 vertices, 3 205
  triangulos, todos los indices dentro de rango.
- **Escritor verificado:** `verificar_p11m()` compara el binario contra la
  reconstruccion (GEOM vfmt 1 exacto con f32 cuantizado, indices, secciones, SKEL,
  MATL, TEX y BOUNDS) y `p11m.validate`; `escribir_p11m()` relee el archivo y comprueba
  que coincide byte a byte. `--todos` regenero los **73/73 cuerpos** (11,2 MB, 0
  errores; 219 873 vertices, 229 476 triangulos, 3 707 materiales); `p11m.validate`
  y `verificar_ps2_jugador.py` dan 73/73 validos, 212/212 animaciones OK.
- **Normales:** comprobadas contra el winding en los 73 cuerpos (688 428 vertices
  referenciados: 662 097 con `dot>0`, 19 408 con `dot<0`, 6 923 casi nulos; 96,2 %
  positivos), consistente con negar la normal PS2 para la convencion del motor.
- **Texturas embebidas:** se conservan las opciones `--kit` (K 6685), `--piel`
  (entrada 6383 + paleta) y `--botin` (PNG 256x256) y `--sin-overlays`; probado en
  1187 con kit 6685 + piel 6 + botin: 3 texturas, 1 388 220 B, `verificado=True` y
  `p11m validate` VALIDO. La asignacion fina de visibilidad/material/UV de overlays
  (previa contra GS) y las caras/pelo/balon como `.p11m` siguen pendientes.

## Caras y pelos PS2 a `.p11m` (26/12/2026)

Herramienta nueva `tools/cara_pelo_ps2_a_p11m.py` (mismo proceso que estadios y
cuerpos: `--vif/--vif-detalle/--vif-hex`, `--obj`, escritura con relectura y
`verificar_p11m()` contra la reconstruccion).

```sh
python3 tools/cara_pelo_ps2_a_p11m.py ~/ps2work/0_text.afs --lista --tipo cara
python3 tools/cara_pelo_ps2_a_p11m.py ~/ps2work/0_text.afs 1501 cara_1501.p11m
python3 tools/cara_pelo_ps2_a_p11m.py ~/ps2work/0_text.afs 3568 pelo_3568.p11m
python3 tools/cara_pelo_ps2_a_p11m.py ~/ps2work/0_text.afs --todos assets/players_ps2
python3 tools/cara_pelo_ps2_a_p11m.py ~/ps2work/0_text.afs 1501 --obj 1501.obj
```

- **Caras:** `1501-3100` (1600) y `8699-8779` (81; mismo formato de malla y textura
  pero sin bloque de LOD bajo). En `1501-3100` el bloque 0 es el modelo principal
  (1 hueso, 5 nodos, 6-7 trozos), el bloque 1 es el **LOD bajo** (158 v / 241 t
  tras omitir 32 degenerados, misma caja) y el bloque 2 la textura. `--lod 1`
  convierte el LOD bajo; en los `.p11m` principales se anota en META.
  Ejemplo 1501: 353 v, 337 t (48 degenerados omitidos), 6 secciones, 5 materiales.
- **Pelos:** `3568-5167` (1600), bloque 0 modelo (1 hueso, 2 nodos, 1-22 trozos;
  3568: 263 v, 356 t, 43 degenerados), bloque 1 textura 128x128, bloque 2 mip
  64x64. Los `5169-6247` sin textura embebida no se convierten en este hito.
- **Texturas:** 8 bits CSM1 128x128 (`0x80` cabecera + `0x400` paleta + `0x4000`
  indices). El mip 64x64 es real: en caras son 4096 B al final del bloque 2; en
  pelos es el bloque 2 (4224 B reutilizando la paleta del bloque 1, o 5248 B con
  paleta propia cuando `fmt & 0x400`, p. ej. 6213). Los mips 32x32..1x1 se generan
  desde el mip real de 64x64; alfa minimo 255 en los ejemplos (blend 0).
- **Geometria:** V3-16 pos `/32`, V3-16 normal `/32767` negada (PS2 apunta hacia
  dentro: 337/351 en 1501, 64/64 en 5169, 312/312 en 6213), V2-16 UV `/4096`,
  indices con ADC y paridad GS. Salida `GEOM vfmt 2` (estatico con normales y color
  blanco; estos modelos no traen V4-8/V1-16), `MATL` por nodo/categoria con la
  textura embebida, `TEX` completa, `BOUNDS` y `META`. Coordenadas locales de
  cabeza; el montaje en el hueso `0x10` (escala/offset) queda pendiente.
- **Assets:** 1681 caras (163,8 MB; 593 717 v, 566 497 t, 11 627 secciones,
  8 405 materiales) y 1600 pelos (152,5 MB; 462 522 v, 531 870 t, 14 904
  secciones, 4 274 materiales) en `assets/players_ps2/faces/` y `hair/`.
  `verificar_ps2_jugador.py` ampliado comprueba caras y pelos: 1681/1681 y
  1600/1600 validos (`GEOM vfmt 2`, 1 textura) junto a 73/73 cuerpos y 212/212
  animaciones. Muestras 1501 y 3568 cargan y renderizan en lavapipe (5 y 2 draw
  calls).

## Previa actual de modelos y caras (26/12/2026)

Generadas con `render_test` (lavapipe, `--light 0`) sobre los assets actuales y
guardadas en `assets/reference/` (ignorado por git):

- `previa_actual_modelos_y_caras.png`: hoja maestra con cuerpo 1187 (kit K 6685 +
  piel 6383 tono 6 + botin simple, `--sin-overlays`), caras 1501/1502/1597/3100
  y pelos 3568/3569/3601/5167 a yaw 35.
- `previa_actual_cuerpo_1187.png`: cuerpo 1187 a 0/35/180 grados.
- `previa_actual_caras_1501_3100.png` y `previa_actual_pelos_3568_5167.png`:
  caras y pelos por separado; `previa_actual_cara_1501_giros.png` y
  `previa_actual_pelo_3568_giros.png`: giros 0/90/180/270.
- `previa_actual_1187_anim124.png/.gif`: cuerpo 1187 texturizado con la animacion
  124 pista 0 (hoja 4x2 y GIF a 10 fps).

La previa del cuerpo usa una conversion temporal con `--kit/--piel/--botin
--sin-overlays` (sin overlays dinamicos ni piezas sin textura); cara y pelo se
muestran por separado porque su montaje en el hueso `0x10` sigue pendiente.


## Diagnostico de sub-meshes, GLB y ejes (26/12/2026)

Herramientas (con `--help`, probadas con `0_text.afs` real y los 73 cuerpos):

- `tools/diagnostico_ps2_jugador.py`: lee el parser PS2 (`jugador_ps2_a_p11m.py`)
  y opcionalmente contrasta con `--p11m DIR`. Por cada trozo imprime
  `vertexCount`, `indexCount` (y contraste con campo `+0x10`), triangulos, bbox
  world bind, NaN / posiciones cero / normales cero, indices fuera de rango,
  rango UV efectivo (botin `0x70` con U*2), suma de pesos 12 bits y winding
  (`0.5*dot(cross(e1,e2), normal media)` y recuento + / - / 0). Con `--huesos`
  lista pivotes/padres; `--json` exporta el informe. Devuelve 1 si hay errores.
- `tools/jugador_ps2_a_p11m.py --glb SALIDA.glb`: puente estandar GLB 2.0 desde
  el origen PS2 (misma reconstruccion VIF antes de serializar P11M), con nodos
  del esqueleto, `skins` + `inverseBindMatrices`, 1 primitiva por trozo,
  POSITION/NORMAL/TEXCOORD_0/JOINTS_0/WEIGHTS_0, indices u16/u32, materiales y
  texturas PNG embebidas si se pasa `--kit/--piel/--botin`. Relee el GLB y
  valida bufferViews/accessors, recuentos, joints<19, pesos normalizados,
  indices dentro de rango y `max|world_rest*IBM - I|`.
- `tools/render_test/main.c`: corregida la base de camara, que tenia
  determinante -1 (r0 con signo opuesto); la previa salia en espejo horizontal
  respecto al GS. Ahora `r0 x r1 = r2` (dextrogira): el texto «AON» del kit se
  lee correctamente en la vista frontal. Por eso no hay que invertir la X de la
  geometria del cuerpo: el fallo era de la camara de prueba.

Resultados con `1232` (cuerpo de Rooney en el volcado GS) y los 73 cuerpos:

- `1232`: 62 trozos = 62 activos, 3 034 v, 3 151 tri, 62 secciones, 51
  materiales; `.p11m` con los mismos 3 034 v / 9 453 indices y BOUNDS a menos de
  1e-3; `rig max|world*inv_bind - I| = 1.07e-13`; pesos todos en 4093..4096;
  0 NaN, 0 posiciones cero, 0 indices fuera de rango, 0 indices != `+0x10`;
  winding global 96.8 % positivo (3 051 + / 100 -), ninguna malla 100 % negativa.
  8 vertices con normal de origen `(0,0,0)` (c24/c25/c42/c43) se reportan como
  aviso: son datos reales del VIF y el conversor/shader aplican `(0,1,0)`.
- `73/73` cuerpos pasan el informe con 0 errores (`--todos --p11m
  assets/players_ps2/bodies --resumen`): secciones = trozos activos, vertices,
  triangulos, BOUNDS, pesos y rig coinciden; winding global 96,5..97,1 %.
- GLB de `1232` con kit 6685 + piel 6 + botin: 486 912 B, 20 nodos (19 huesos +
  malla), 62 primitivas, 51 materiales, 3 texturas, 3 034 v, 3 151 tri,
  `skin_err=3.6e-4` (verificado). Sin texturas: 256 276 B.

Identificacion de sub-meshes perdidos / sockets (GS de vista cercana):

- El cuerpo `1232` no pierde ningun trozo en el `.p11m` (62/62). Si incluye la
  base de cabeza (c0, `0x65 cat0`, 49 v) y el cuello (c14, `0x65 c30`, 8 v) y el
  cuello de camiseta (c18/c19, `0x68 c30`); todos salen dibujados en el GS
  dentro de `g138`/`g139`.
- Cara, ojos/detalles y pelo NO estan en la entrada del cuerpo: en el GS son
  draws aparte (`g150` tbp 2080, `g151`/`g152`, `g156` tbp 2400) y en AFS son
  entradas separadas (caras 1501-3100/8699-8779, pelos 3568-5167). Los ficheros
  de cara/pelo traen 1 hueso identidad (sin transform de socket); el pivote de
  montaje es el hueso 16 del cuerpo (world bind ~ `(0, 670.6, 0.72)`, padre 11).
  Su matriz de montaje exacta sigue pendiente de verificar contra el GS.
- Overlays de numero/nombre/crest (`g144`-`g147`): trozos del cuerpo con UV
  fuera de 0..1 (p. ej. c53 U[-0.846,1.846], c54 U[-3.123,4.125], c55/c56,
  c57, c58/c59) y textura dinamica; el `.p11m` los conserva con `tex=-1` y el
  preview usa `--sin-overlays`. `c60` (`0x41a c9`) coincide con `g148` (tbp
  3960, escudo/insignia estatico).
- Manos/guantes: el GS dibuja las manos de Rooney en `g153`/`g155` (textura
  piel 3980, 252 y 320 v) y su secuencia UV no coincide con los trozos de mano
  de `1232` (c1/c2/c15/c16); solo hay prefijo de 148 v en `c12` de los cuerpos
  1188-1191. Queda pendiente identificar la variante de mano/guante usada.
- LOD bajo (`bloque 1`) no va en el `.p11m` principal; las animaciones (212)
  siguen validadas con el mismo `SKEL`.


## Montaje de cara y pelo verificado contra el GS (26/12/2026)

Con el dump GS **130952** (vista cercana) y el jugador de nivel 0 (cuerpo **1232**,
Rooney, grupos g138–g156) se verificó el montaje de cara y pelo en el hueso 16:

- **Correspondencias cuerpo 1232 ↔ GS:** los 8 vértices rígidos del hueso 16 con UV
  única en el cuerpo se emparejan con g138/g153/g155. Con sus coordenadas locales
  (inv_bind[16] · vértice bind) y su XY de GS se ajusta una matriz proyectiva 3×4
  A (error máximo 0,035 px en 640×480, 0,018 px medio).
- **Cara:** la entrada **1954** proyectada con A sobre el espacio local de la cara
  (sin escala ni desplazamiento) coincide con los vértices GS de g150 (DBP 2080):
  error medio 0,26 px tras refinar A; su textura 128×128 coincide con la textura
  GS de 2080 en el 87,2 % de píxeles exactos (resto por el solape del snapshot).
  **Pelo:** la entrada **4021** coincide con g156 (DBP 2400), error medio 0,28 px
  (54 % de vértices a <0,06 px), frente a 0,81 px del siguiente candidato de 1600.
  Barrido de las 1681 caras y 1600 pelos con `montar_jugador_ps2.py`/
  proyección; el pelo no se pudo confirmar por textura porque el snapshot de
  VRAM en 2400 está solapado (diferencia mínima 64/255 con todas las entradas).
- **Montaje:** identidad en espacio local del hueso 16:
  `mundo_bind = inversa(inv_bind[16]) · local`; sin escala ni offset. En bind el
  cuello del cuerpo (huesos 6/11/16) llega a y≈672 y la cara/pelo ocupan
  y≈664–715, x≈±20, z≈−27..3 (la cabeza es un recurso aparte; el cuerpo solo
  trae el cuello). El montaje sigue a la animación al dar a cara/pelo joint 16
  con peso 4096.
- **Herramienta:** `tools/montar_jugador_ps2.py` (`--cuerpo --cara --pelo --salida
  [--hueso 16] [--resumen]`) combina cuerpo vfmt 1 + cara/pelo vfmt 2 en un
  `.p11m` vfmt 1 validado (`p11m.py validate`) con SKEL, materiales y texturas
  añadidas. **Previa:** `assets/reference/previa_rooney_1232_armado.png` (vistas
  0/35/180°, recorte de cabeza y captura GS de Rooney) con cuerpo 1232 + kit 6685
  + piel 6 + botín simple + cara 1954 + pelo 4021 (sin overlays).


## Integridad por piezas: botines (26/12/2026)

Verificación de la pieza de botines (nodo `0x70`) del ejemplo 1232 con
`tools/verificar_botin_ps2.py` (usa `P11M --png assets/reference/botin_ps2_gs_upload.png
--gs-uv 0.0034 0.6562 0.0039 0.9958`; sale 0 si todo es válido, 1 si no):

- **Modelo:** 3 trozos VIF (c42 `n0070_c00` 101 v/106 t, c43 `n0070_c00` 32 v/18 t,
  c44 `n0070_c37` 96 v/32 t) → 3 secciones, 229 vértices, 156 triángulos, 2
  materiales (`n0070_c00`, `n0070_c37`, `flags=0x3`, `blend=1`, `atest_ref=1`).
- **UV:** tras la regla U×2 del GS, rango efectivo U 0.00342..0.65625 y
  V 0.00391..0.99585, dentro de 0..1 y idéntico al ST del draw GS g142
  (U 0.0034..0.6562, V 0.0039..0.9958; tolerancia 1e-4).
- **Textura:** índice 2, `tex_id=0xB007`, 256×256, 9 mips (256→1); el mip 0 es
  idéntico byte a byte al PNG RGBA subido por el GS (`IMG65`/`IMG66`, 35..80 de
  rampa RGB con alfa 0..255). Sin NaN, UV fuera de rango, normales nulas ni
  triángulos degenerados; pesos 4095..4096. Los 4 vértices con normal de origen
  0 del VIF ya salen con (0,1,0) en el `.p11m`.
- **Previa:** `assets/reference/previa_botin_1232.png` (recorte de los dos
  botines del cuerpo 1232 armado, vistas 0° y 35°; 640×480 cada una).


## Forma de los botines verificada contra GS y exportación OBJ (26/12/2026)

- **¿Son VIF?** Sí: los 3 trozos del nodo `0x70` llevan código VIF1 desde
  `+0xB0` (c42: 2288 B; c43: 912 B; c44: 1968 B) con UNPACK V4-16 (grupos/índices),
  V3-16 (posición/normal) y V2-16 (pesos/UV). `--vif --chunk 42` lista los ops.
- **Forma idéntica al GS (dump 130952, g142):** los 229 vértices del botín tienen
  su UV en g142 (60 UV únicas en ambos). Con la matriz proyectiva por hueso
  ajustada desde los vértices rígidos (hueso 12: 108 v; hueso 13: 102 v) el
  residuo es 0,019–0,024 px y los 210 vértices rígidos caen a ≤0,062 px (1/16 px
  de la precisión GS) de los vértices de g142. Escala, forma y UV son exactas.
- **Métricas de malla:** 229 v, 156 tri, 45 tiras (componentes sin soldar),
  341 aristas, 214 de borde, 0 no-manifiesto; winding +142/−14/0 (las 14 caras
  opuestas a su normal no afectan al render: el GS no hace culling).
- **Exportación:** `tools/exportar_pieza_obj.py MODELO.p11m --slot 0x70 --obj
  assets/players_ps2/botin_1232.obj --p11m-filtrado ... --resumen` escribe OBJ +
  MTL + `botin_1232_tex2.png` (mip 0) y un `.p11m` solo con la pieza; relee el
  OBJ y comprueba índices, recuentos y bbox. Previa:
  `assets/reference/previa_botin_1232_obj.png` (vistas 0/45/90/180°, cenital;
  textura GS aclarada 2,2× para ver la forma).


## Por qué la forma del botín es "tubo": contraste con el lector PES 6 (26/12/2026)

El lector VIF de PES 2011 PS2 es el mismo del port PES 6 (`pes6_ps2model.py`):
aplicado a 1232 c42/c43/c44 da exactamente lo mismo que el conversor
(`indices 164/44/128`, direcciones únicas `101/32/96`, tiras `19/9/32`, triángulos
crudos `118/26/32` → 156 tras omitir 20 degenerados).

Estructura real del nodo `0x70` de 1232 (idéntica en estilo a PES 6 1029):

- **Pie** (vértices de un solo hueso 12/13): VIF x −10..47.4, y −17.9..23.8,
  z ±14.3 en el marco local del pie (c42 88 v, c43 26 v, c44 96 v).
- **Caña del calcetín** (19 v con pesos): c42 trae 13 v con binds `(0,4)`/`(1,5)`
  (hueso 4/5, espinilla) a x 85.4..94.2 en ese marco, que en bind pasan a
  y≈100..133; c43 otros 6. Son triángulos largos que unen el pie con la caña
  hasta media pierna (el cuerpo solo trae la pierna hasta y≈147). Igual que en
  PES 6 c51 (10 v a x 87..94.2). El resto de trozos PES 6 c68..c73 no están en
  PES 2011 (malla reducida).
- **Prueba GS:** g142 tiene n=336 y adc=180; 336−180 = 156 = los triángulos del
  `.p11m`. UV 229/229 en g142 (60 únicas); pie rígido 210/210 a ≤1/16 px.
- **Conclusión:** no falta lector ni es VIF distinto; el OBJ aislado muestra pie
  + caña de calcetín (por eso parece tubo). En contexto con pierna y kit es el
  botín que dibuja el GS. El OBJ/MTL+PNG y la previa de `previa_botin_1232_obj.png`
  son fieles al dato original; `previa_botin_1232.png` lo muestra con el cuerpo.

- **Botín solo pie (`--solo-rigidos`):** `exportar_pieza_obj.py ... --slot 0x70
  --solo-rigidos` descarta los 19 v de caña y sus triángulos → 202 v, 122 tri
  (y 12.2..44.6, z −33.8..29.3, x ±50.8 los dos pies), 43 tiras, winding
  +114/−8/0; OBJ/MTL+PNG en `assets/players_ps2/botin_1232_pie.obj` y previa en
  `assets/reference/previa_botin_1232_pie.png` (ya se ve la forma de botín).


## Corrección del montaje de cara/pelo: escala 2 + offset (0,71,0) (26/12/2026)

> **Corregido el 2026-12-27:** esta sección partía de los `.p11m` de cara/pelo
> generados con el conversor viejo `/32` (la mitad de tamaño) y compensaba esa
> mitad con escala 2 + offset (0,71,0). La medición en el juego real (abajo,
> "Montaje medido en el juego real") da **identidad en el hueso 16 con las mallas
> actuales `/16`** (escala 1, offset 0). El offset (0,71,0) hundía la cara 71 u.

El "cuello largo/cabeza pequeña" de las previas anteriores era un error de
montaje, no del modelo:

- **Causa:** se montó cara/pelo con identidad suponiendo verificada una
  proyectiva A_body ajustada con 8 vértices del cuello. Esa matriz estaba mal
  condicionada (cond 4,4e8) y el contraste por vecino más cercano no medía
  escala: el factor 2 se absorbía en la extrapolación.
- **Montaje correcto (medido en PSP, mismo hueso 16):**
  `local = 2*v + (0,71,0)`; `mundo_bind = W16_bind * local`. Evidencia de
  proporción con el GS 130952: cara 94 u / altura 689 u = 13,6 %, frente a
  g150 41,2 px / 305 px de altura del jugador = 13,5 % en pantalla (con escala
  1 daba 47/715 = 6,6 %, la mitad). Con la corrección el mentón queda sobre el
  cuello/cuello de la camiseta (y 586 frente a collar 595) y la cabeza tapa el
  cuello.
- **Herramienta:** `montar_jugador_ps2.py` usa ahora `--escala 2.0` y
  `--offset 0,71,0` por defecto y verifica las piezas transformadas
  (`pos_err 3e-5`, normales exactas, joint 16/peso 4096). `previa_rooney_1232_completo.png`
  regenerada (cara 1954 + pelo 4021; vistas 0/35/90/180°, cabeza, piernas,
  anim 124 y GS).


## Montaje medido en el juego real (2026-12-27)

Medición directa en el juego headless (`build/run/pes2011_vk`, EBOOT/ISO/savedata
de ULUS10553, PES11_GPU=1) volcando las primitivas GE reales:

- **Volcado:** `runtime/common/ge.c` añade `PES11_GE_DUMP=archivo` (+
  `PES11_GE_DUMP_AT=vblanco`, `PES11_GE_DUMP_N=cuadros`, `PES11_GE_DUMP_TEX=dir`):
  escribe cada primitiva dibujable de esos vblancos con tipo, count, vtype,
  vaddr/iaddr, textura, matrices mundo/vista/proyección, las 8 matrices de hueso
  y los bytes crudos de cada vértice. `tools/ge_drawdump.py` lo lee, decodifica
  (incluido skinning) y exporta a OBJ.
- **Medición (vblancos 15000 túnel y 21000 alineación, 4 + 6 jugadores):** la
  matriz de mundo de cada draw de cara (vtype `0x001122`, textura 128x128, sin
  skin) es **exactamente igual** (`max|dif| = 0.0`) a la matriz de paleta del
  hueso de cabeza que skinna el cuello del cuerpo (`vtype 0x019522`, textura de
  piel 256x128), y pelo, ojos (8x8), piel de cabeza y cara comparten todos esa
  misma matriz. En el vblanco 15000, 4 caras (11 primitivas, 304 índices cada
  una) coinciden con el hueso 2 de la paleta de su cuerpo; en el 21000, las 6
  caras también. No hay escala ni desplazamiento extra: **la cara/pelo están en
  el espacio local del hueso de la cabeza (hueso 16) y se dibujan con su misma
  matriz**.
- **Unidades:** en el juego las posiciones crudas int16 se decodifican /32768 y
  la matriz de hueso tiene escala lineal ~250/1024 (p. ej. columnas de 250,6 /
  266,4 / 253,2 en el 21000); el esqueleto (traslaciones de huesos) escala
  0,1199 respecto a la tabla 1 del modelo (hueso 16 y=670,6 → mundo y=-0,32;
  tobillo y=41,1 → 75,2) y las mallas locales usan `int16/16`: p. ej. el cuello
  de 49 vértices del 1220 (chunk 0, `vtype 0x19522`) coincide byte a byte con
  los vértices crudos del volcado y mide ~146 u de modelo. Por tanto los
  `.p11m` de PS2 en `int16/16` ya están en unidades de modelo y el montaje es
  **identidad**:
  `local_hueso = v_local; mundo_bind = W16_bind * local_hueso`.
- **Proporción:** cara 1954 `/16` = 94,31 u de alto (y -80,75..13,56 local);
  pelo 4021 `/16` = 91,38 u; cuerpo 1232 = 690,5 u (y -16,73..673,76) → cara
  94,3/690,5 = 13,7 % (con la cabeza encima, 767,7 u totales, 12,3 %), acorde al
  GS 130952 (g150 41,2 px / cuerpo 305 px = 13,5 %) y al juego PSP real (cara
  12,31 u / jugador 91,1 u = 13,5 % en el vblanco 21000).
- **Causa de la previa rechazada:** los `.p11m` de `assets/players_ps2/faces/`
  y `hair/` en disco se habían generado el 26/12 a las 19:16-19:21 con el
  conversor `/32` (cara 1954 medía 47,16 u, la mitad); el conversor se cambió a
  `/16` a las 20:49 pero los ~3 281 ficheros no se regeneraron. Con la cara a
  mitad de tamaño y `escala=1, offset=0`, la cabeza salía pequeña y baja
  (y 663,8..711 en vez de 657,0..751,3). Regenerados los 1 681 + 1 600 con el
  conversor actual `/16` y verificados; `montar_jugador_ps2.py` y
  `runtime/render` usan escala 1 y offset 0 (identidad).
- **Previa:** `tools/previa_jugador_p11vk.py` (nuevo) genera la hoja de
  contactos con `render_test`; `render_test` añade `--centro x,y,z` y `--radio R`
  para el plano de cabeza. `assets/reference/previa_rooney_1232_p11vk_cara_pelo.png`
  regenerada (frontal, 3/4, lateral, espalda, cabeza y cabeza 3/4); cuerpo 1232 +
  cara 1954 + pelo 4021, identidad en hueso 16. `render_test` con montaje en
  runtime y `montar_jugador_ps2.py` dan el mismo PPM (sha256 `3eaf2d0a…` a
  320x240, anim 124 t=0,5).
- **Pendiente (texturas de cabeza):** en el GS las secciones de cara con nodos
  `0x66/0x76/0x73` (piel de cabeza/orejas) y `0x67` usan en el juego la textura
  global de piel (`g149/g151/g152`), no la textura 128x128 embebida en la
  entrada 1954; el conversor actual les asigna la 128x128 y por eso la previa
  muestra zonas lisas de piel en mandíbula/nuca. Hay que llevar la textura de
  piel a esas secciones (y el chunk 0x67 a su textura real) para fidelidad total.

- **Diagnóstico sin textura:** `previa_jugador_p11vk.py --sin-textura --verde-piezas` pinta cara+pelo en verde y el cuerpo en gris (sin TEX) → `assets/reference/previa_rooney_1232_p11vk_cara_pelo_verde.png`; confirma que la malla de cara+pelo asienta sobre el cuello sin depender de las texturas.

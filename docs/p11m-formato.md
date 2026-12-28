# Formato `.p11m` y empaquetado `.p11p` (motor propio de PES 2011)

Especificación inicial de Fase 0 (2026-12-26). Se puede ampliar con bloques nuevos sin
romper los existentes: el motor solo interpreta lo que conoce y salta el resto por tamaño.

## Principio

El conversor hace **todo** el trabajo pesado fuera del juego: el runtime no decodifica
formatos de PES 2011/2013/2021, no descomprime texturas, no reordena índices, no calcula
LODs ni mipmaps ni fusiona datos. Cada `.p11m` contiene vértices en el layout exacto de
los shaders del motor, índices finales, materiales resueltos y texturas listas para subir.
El motor solo lee, valida y sube a GPU.

## Cabecera (16 bytes, little-endian)

```
+0x00  char     magic[4]      "P11M"
+0x04  u32      version       1
+0x08  u32      flags         bits: 1 = tiene LODs, 2 = tiene skin, 4 = tiene morphs,
                                   8 = tiene animación, 16 = texturas comprimidas GPU,
                                   32 = MATL.flags lleva el estado de muestreo GE (ver MATL)
+0x0C  u32      nblocks
```

Cada bloque va seguido, alineado a 4 bytes, con esta cabecera de 12 bytes:

```
+0x00  u32      tipo
+0x04  u32      tamaño       bytes de datos (sin contar la cabecera ni el relleno)
+0x08  u32      versión      versión del bloque (0 = inicial)
```

Un lector que no conoce un tipo salta `tamaño` (más el relleno a 4). Los tipos y campos
son little-endian; todos los offsets internos son relativos al inicio de los datos del
bloque.

## Bloques

| Tipo | Nombre | Contenido |
|---:|---|---|
| 1 | `GEOM` | Secciones por material: rango de índices, topología (triángulos, tira o abanico ya listos como lista de triángulos o con índice de reinicio), LODs; vértices con layout explícito (posición f32x3 + normal i16x4 normalizado + UV f32x2 + tangente i16x4 opcional + huesos/índices/pesos si hay skin) e índices u16 o u32 |
| 2 | `MATL` | Materiales: id de pipeline/shader, estado de mezcla, cull, prueba de alpha, profundidad, color base, parámetros de luz/niebla/roughness; índice de textura por slot; nombre |
| 3 | `TEX` | Imágenes listas para Vulkan: ancho, alto, formato (RGBA8 o comprimido GPU: ASTC/ETC2/BC según plataforma), número de mips, datos tal cual por nivel |
| 4 | `SKEL` | Huesos: nombre, padre, TRS local de reposo, matriz inversa de bind; máximo previsto 64 huesos por modelo |
| 5 | `MORPH` | Blendshapes: nombre, peso inicial, deltas dispersos de posición/normal/UV |
| 6 | `ANIM` | Clips: nombre, duración, fps, canales por hueso (traslación/rotación cuaternión/escala), fotogramas ya muestreados o con interpolación lineal/slerp |
| 7 | `LOD` | Tabla de niveles: rango de distancia y rango de índices de `GEOM` por LOD |
| 8 | `BOUNDS` | Caja envolvente y esfera por LOD (para culling y selección de LOD) |
| 9 | `META` | Nombre, origen (ID de PES 2011 PSP, o fuente PS2/PC/PES 2021), autor, hash del origen, notas |
| 10 | `SHADER` | Permutación/parámetros del shader propio y hashes de compatibilidad de pipeline |
| 11 | `PSPM` | Cuerpos PS2: trozos PSP que sustituye el modelo, en su orden de dibujo: `u32 n` + registros `u32 archivo` (0 este, 1 `manos_deformables.p11m`, 2 `guantes_portero_deformables.p11m` + puño de este), `i32 sección` (-1 ninguna), `7I` (nodo, categoría, vtype, tamaño de vértice, nº vértices, slots, hueso de mano), slots `u32 hueso` + inversa de bind `12f`, bytes de vértice PSP, relleno a 4 |

Reglas de `GEOM`/`SKEL`: los índices de hueso y los pesos se validan en el conversor
(pesos normalizados, máximo de influencias por vértice 4 si se usa skinning). Los LODs se
generan o seleccionan en el conversor; el runtime solo elige uno. `TEX` guarda los mips
completos; el runtime no genera mips.

## Empaquetado `.p11p`

Un pack es un contenedor de assets ya en formato de motor:

```
+0x00  char  magic[4]   "P11P"
+0x04  u32   version    1
+0x08  u32   nentries
+0x0C  u32   plataforma 0 = común/RGBA8, 1 = Android (ASTC/ETC2), 2 = escritorio
+0x10  u32   tabla_off
+0x14  u32   datos_off
```

La tabla de entradas contiene `{u32 id; u32 tipo; u32 offset; u32 size; u32 hash}` y
`offset` apunta a los datos de un `.p11m` o a un bloque de recurso (texturas compartidas,
audio, etc.). Los bloques se alinean a 16 bytes. El pack no comprime por encima del
formato de cada recurso: el dispositivo lo lee directamente (o lo copia a memoria/GPU) sin
transformar nada. Si una plataforma necesita otro formato de textura, el empaquetador
genera la variante correspondiente.

## Compatibilidad y validación

- `version` de cabecera cambia solo si cambia la estructura global; bloques nuevos no la
  cambian.
- El conversor (`tools/p11m_*.py`) valida: offsets y tamaños dentro de límites, índices
  dentro del rango de vértices, huesos existentes, pesos normalizados, texturas con mip
  chain completa, ausencia de NaN y coherencia de LODs.
- La especificación nace de `P6M v1` de PES 6 (mismos conceptos: secciones, materiales,
  texturas embebidas, morphs, esqueleto, skin, animaciones), pero orientada a precocinar
  el runtime y añadir LODs, bounds y shaders propios.

## Disposición binaria v1 implementada (Fase 1)

Cabecera y bloques como arriba (`<4s3I` y `<3I`, relleno a 4 B). Los datos de cada
bloque van en little-endian:

- **GEOM (1, v1):** cabecera `6I`: `vertex_format` (0 = `<3f2f4B`, 24 B; 1 = `<3f4h2f4B4B4H`, 44 B; 2 = `<3f4h2f4B`, 32 B),
  `stride` (24/44/32),
  `nverts`, `nindices`, `index_type` (0 = u16, 1 = u32), `nsections`; después
  `nverts*stride` B de vértices (vfmt 0: posición f32x3, UV f32x2, color RGBA8; vfmt 1/2: posición f32x3, normal i16x4 /32767, UV f32x2, color RGBA8 y, solo en vfmt 1, joints u8x4 + pesos u16x4), índices
  (relleno a 4 B) y secciones de `8I`: `mat_index`, `first_index`, `index_count`,
  `first_vertex`, `vertex_count`, `topology` (3 = triángulos), `source_slot`,
  `source_chunk`.
- **MATL (2, v1):** `u32 n` + `n` registros `<32s9I4f`: nombre (32 B), shader (0 =
  estadio con luz horneada en color de vértice), blend (0 opaco, 1 alfa: en los
  materiales de jugador PS2 equivale al `ALPHA=0x44` de GS, `Cs*As + Cd*(1-As)`),
  atest_ref (0 = sin prueba; valor 1..255 descarta fragmentos con alfa < ref/255;
  el `TEST ate=1 atst=GREATER aref=0` de GS es `atest_ref=1`), cull (0 ninguno,
  1 trasera, 2 delantera), tex_index (0xFFFFFFFF = sin textura),
  flags crudos del trozo (`+0x40`), src_tex_id (ID PSP original), src_slot, src_chunk,
  color base RGBA f32x4. Si la cabecera lleva `flags & 32` (`P11M_FLAG_GE_TEX`), `flags`
  de cada material guarda el estado de muestreo GE: b0 clamp U, b1 clamp V, b2 linear
  (magnificación), b3 min_linear, b4 mip, b5 mip_linear, b6 tex_alpha; el runtime elige
  el sampler por material (clamp/repeat y filtro; `maxLod=0.25` si no hay mip) en vez
  del sampler trilineal por defecto, y conserva el orden de las secciones del archivo
  (orden de dibujo del volcado; solo fusiona secciones contiguas del mismo material).
  El dither/cuantización 5551 del GE no va en el archivo: es estado de salida del
  motor (`render_engine_set_ge_dither`).
- **TEX (3, v1):** `u32 n` + `n` registros `<6I`: `tex_id`, `w`, `h`, `format`
  (0 = RGBA8), `nmips`, `variant`; seguido de cada mip como `w*h*4` B RGBA8 desde
  `w×h` hasta `1×1`. Los mips se generan en el conversor (promedio 2×2 ponderado por
  alfa, premultiplicado). Varias entradas pueden compartir `tex_id` con distinto
  `variant` (bloques de variantes o entradas auxiliares). El runtime sube la cadena
  completa y muestrea con filtrado trilineal (`min/mag linear`, `mipmapMode linear`,
  `maxLod=16`).
- **BOUNDS (8, v1):** `6f`: mínimo xyz, máximo xyz (coordenadas de motor: `(x, -y, z)`
  con escala `/256` respecto a las posiciones PSP; UV conserva el valor normalizado
  de PSP `(raw-0x8000)/4096`).
- **META (9, v1):** texto UTF-8 `clave=valor` por línea (origen, entrada, conteos,
  variantes, texturas sin resolver y omisiones).

Límites del validador: `p11m.py validate|info` comprueba cabeceras, tamaños, potencias
de dos de texturas, cadena de mips exacta, índices dentro de rango, secciones
coherentes, materiales/texturas referenciados y floats finitos.

### `ANIM v2` (pistas PS2 nativas, 2026-12-26)

`ANIM` versión 2: `u32 nclips`; cada clip `data_off` = `P11M_ANIM2`: `<32s 4I>` (nombre,
flags, nframes, prefix_len, data_len) + `data_len` bytes de la pista original (prefijo +
fotogramas de 164 B + cola + relleno), relleno a 4. Flags: 1 = cola estándar
(`nframes`/`prefix_len` válidos), 2 = vacía, 4 = bytes originales sin cola estándar
(`RAW`). No transforma los datos: el runtime interpreta la convención PS2 (raíz
`q0·FLIP(0,0,1,0)`, posición raíz `(x,-y,z)`, cuaterniones int16/32767).

### `vertex_format=1` (skin, 2026-12-26)

Layout `<3f4h2f4B4B4H` (44 B): `pos` f32x3 en pose de bind (mundo), `normal` i16x4
(xyz normalizado /32767; w=0), `uv` f32x2, `rgba` u8x4, `joints` u8x4 (índices a
`SKEL`), `weights` u16x4 (relativos, se normalizan al usar; sin usar = 0). Requiere
bloque `SKEL`. `TEX` puede ir vacío si ningún material referencia textura.
Modelos `tipo=animacion` en `META`: solo `SKEL`+`ANIM`+`META` (sin `GEOM/MATL/TEX`).

### `vertex_format=2` (estático con normales, 2026-12-26)

Layout `<3f4h2f4B` (32 B): mismo prefijo que vfmt 1 sin skin (`pos` f32x3, `normal`
i16x4 con xyz /32767 y w=0, `uv` f32x2, `rgba` u8x4). No requiere `SKEL`. El validador
admite normal `(0,0,0)` en vfmt 2 (aparece en VIF PS2 reales y se conserva tal cual;
vfmt 1 la exige no nula). Usado por los estadios PS2 (VIF `V3-16` con ejes `(x,-y,z)`
y color V4-8/V1-16 con alfa); vfmt 0 (24 B) se conserva para los estadios PSP y
assets ya convertidos, y vfmt 1 (44 B) para cuerpos PS2 con skin.

## Bloques universales añadidos (v1, 2026-12-26)

- **SKEL (4, v1):** `u32 nbones, u32 0`; cada hueso `140 B`:
  `<32s I 3f 4f 3f 16f>` = nombre, padre (`0xFFFFFFFF` raíz), traslación, cuaternión
  xyzw, escala e inversa de bind 4×4 column-major.
- **MORPH (5, v1):** `u32 nmorph`; cada morph: `<32s I I f>` (nombre, flags bit0 pos,
  bit1 normal, bit2 UV; nº de vértices; peso inicial), `u32 vidx[n]`, `f32 dpos[3n]`,
  y opcionalmente `f32 dnorm[3n]` / `f32 duv[2n]` según flags.
- **ANIM (6, v1):** `u32 nanim`; cada clip: `<32s f f I>` (nombre, duración, fps,
  canales); cada canal `<5I>` (hueso, path 0=T/1=R/2=S, nkeys, interp 0=lineal/1=escalón,
  0), `f32 times[nkeys]`, `f32 vals[4*nkeys]` (T xyz, R quat xyzw, S xyz).
- **LOD (7, v1):** `u32 nlods`; cada nivel `28 B` `<f 6I>`: distancia máxima,
  primera sección, nº secciones, primer índice, nº índices, nº vértices, 0. Los LODs
  referencian rangos ya presentes en `GEOM`.
- `tools/p11m.py` construye, parsea y valida estos bloques (padres de hueso, índices de
  morph, huesos de animación, rangos de LOD). El lector C del motor los incorporará al
  pasar de solo-estadios a jugadores.

## Pack `.p11p` (implementado)

Cabecera 16 B `<4s3I>`: `"P11P"`, versión 1, nº entradas, plataforma (0 común, 1 Android,
2 escritorio). Índice de `n × 32 B` `<8I>`: `id, type, flags, offset, size, crc32,
version, reserved`; datos alineados a 16 B. `flags` bit0 = payload zlib (reserved =
tamaño sin comprimir). Tipos: 1 textura, 2 modelo `.p11m`, 3 audio, 4 UI/2D, 5 otro.
Herramienta `tools/p11p.py` (`pack`, `info`, `validate`, `extract`); probada con
`assets/packs/base.p11p` = 52 modelos de estadio (IDs `0x02000000 | ID_0TEXT`, 108 MB).
El lector C del pack en el motor queda como siguiente paso.

### Nota P11P (26/12/2026)

La cabecera implementada y usada por `tools/p11p.py` es la de **16 B** `<4s3I>`
(`"P11P"`, version, nentries, platform) seguida de la tabla de `n × 32 B` `<8I>`
(`id, type, flags, offset, size, crc32, version, reserved`); no la variante
preliminar de 24 B (`tabla_off/datos_off`) y entradas de 20 B del borrador de
arriba. `flags` bit0 = zlib y `reserved` = tamaño descomprimido. `tools/p11p.py`
incluye `hexdump` (`--entry/--offset/--length/--raw`) y `extract --id --hex`.

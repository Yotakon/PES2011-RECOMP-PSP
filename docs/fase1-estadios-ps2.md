# Fase 1 — Estadios de PES 2011 PS2 a `.p11m` (26/12/2026)

Conversión de los 101 modelos principales de estadio de `0_text.afs` (release
`2011PS2`, SLUS_219.42) a nuestro `.p11m`. Herramienta:
`tools/estadio_ps2_a_p11m.py` (con `--help`), probada con `~/ps2work/0_text.afs`.

```sh
python3 tools/estadio_ps2_a_p11m.py ~/ps2work/0_text.afs --lista
python3 tools/estadio_ps2_a_p11m.py ~/ps2work/0_text.afs 8914 salida.p11m
python3 tools/estadio_ps2_a_p11m.py ~/ps2work/0_text.afs --todos assets/stadiums_ps2 --resumen
python3 tools/p11m.py validate assets/stadiums_ps2/8914.p11m
```

## Estructura medida en `0_text.afs` (PES 2011 PS2)

- **Entrada principal** (`8914..9814` de 9 en 9, 101 en total; detectada por tamaño
  >150 KB, cabecera `00060000` y dos entradas pequeñas siguientes): cabecera AFS de
  0x20 + contenedor `{n=8, 8, offsets[8]}`. Patrón idéntico en las 101 entradas:
  - bloques 0, 1, 5, 6, 7: contenedores de texturas PS2 (`0x29857294`);
  - bloque 2: geometría (contenedor de ranuras `03 00 FF FF`, 11–18 ranuras útiles);
  - bloques 3 y 4: datos (no usados).
- **Entradas auxiliares del grupo** (`+1..+8`): no son texturas como decía la nota
  inicial de `mapa_0text_ps2.md`; contienen modelos VIF:
  - `+1`, `+2`: dos modelos pequeños de césped (`x ±11.4, z ±7.4`), con lista de
    texturas `0x2717` + 46 IDs `0x283c..0x2869` ausentes de `0_text.afs`;
  - `+3..+8`: seis modelos de gradas/público (`x ±22, z -18.4..15.1`), referencian
    `0x2774..0x2778`, `0x27d8..0x27da`, `0x2748`, `0x2749`, etc.; varios ausentes.
  No se incluyen en este hito: sin sus texturas no se puede convertir completo.
- **Texturas auxiliares reales**: entradas `9817` y `9818` (fuera de los grupos)
  contienen `0x2748` (128×128, 8 bits) y `0x2745` (256×256, 8 bits). Equivalen a las
  auxiliares de PSP (`8837/8838/9038/9039`); la herramienta las usa por defecto
  (`--aux-entries 9817,9818`).

## Geometría PS2

- Ranura: cabecera 0x80; `+0x18` = lista de IDs de textura, `+0x38` = nº de texturas;
  `+0x24` = primer trozo. Trozo: `+0x00` tamaño, `+0x34` índice de textura, `+0x40`
  flags crudos (`0x6`, `0x1000006`, `0x3000006`).
- VIF1 desde `+0xB0`: cabecera `UNPACK V4-16` (addr 0), posiciones `V3-32` (int32,
  4096 = 1,0), normales `V3-16`, UV `V2-16` (4096 = 1,0; puede salir de 0..4096),
  tabla de luz `V4-8`, índices `V4-16` (u16 = dirección de vértice, bit 15 = ADC).
- Direcciones VIF: posición `4+4i`, normal `4+4i+1`, UV `4+4i+3` (el UV se empareja con
  la posición por `+3`, no por la misma clave; `ps2_a_obj.py` tiene ahí un bug que
  deja todos los UV a 0 en los OBJ).
- Triángulos: para `j>=2` con `ADC(j)==0` se forma `(idx[j-2], idx[j-1], idx[j])` y se
  invierte el giro si `j` es impar (regla GS/PES6). Se descartan degenerados y
  vértices sin posición/UV. Ejes `(x, -y, z)` y escala `/4096`.
- Color de vértice: el VIF no trae color por vértice (la luz la calcula la VU1; la
  tabla `V4-8` no es un color por vértice). Se emite **blanco opaco** y queda anotado
  en `META`; las normales `V3-16` están en el VIF pero `p11m` vfmt 0 aún no las guarda.
- Se omiten los vértices de trozos sin triángulos (de ahí la pequeña diferencia de
  recuento de vértices frente a `ps2_resumen.csv`).

## Texturas PS2 (`0x29857294`)

- Cabecera 0x40: `+0x00` magic, `+0x08` tamaño almacenado, `+0x0C` ID, `+0x10` fmt,
  `+0x14` u16 ancho, `+0x16` u16 alto.
- **8 bits** (`fmt & 0x400`): tamaño `0x480 + w*h`; paleta RGBA8 de 256 colores en
  `+0x80..+0x480` con los bloques 8–15 y 16–23 intercambiados dentro de cada grupo de
  32 (comprobado con `0x2749`: sin reordenar los paneles de publicidad salen con
  colores cambiados); índices lineales en `+0x480`; alfa 0x80 = opaco → ×2.
- **4 bits**: tamaño `0x80 + w*h/2`; paleta de 16 RGBA8 en `+0x40`, sin reordenar;
  nibbles lineales en `+0x80` (nibble bajo primero); alfa ×2.
- Se decodifican a RGBA8 y se generan mips con `make_mips` de `estadio_a_p11m.py`.
  Las texturas PS2 son de mayor resolución que las de PSP (p. ej. `0x2749` 512×64
  frente a 256×64; `0x2745` 256×256 frente a 128×128).

## Resultado

- **101/101 convertidos y validados** en `assets/stadiums_ps2/<ID>.p11m` (431,6 MB).
- **Triángulos idénticos a `ps2_resumen.csv` en los 101** (`--resumen` y comparación
  automática, 0 discrepancias). Vértices del `.p11m` = resumen − 17..25 por estadio
  (vértices de trozos sin triángulos, omitidos).
- Texturas sin resolver (no están en `0_text.afs`; igual que en PSP con `0x4266/0x4267`):
  - `0x2747`: 88 estadios;
  - `0x2747, 0x2b03`: 4 estadios;
  - `0x2747, 0x4266, 0x4267`: 4 estadios.
  Quedan como material sin textura (`MATL.tex = -1`) y anotadas en `META`; `--strict`
  falla en esos casos.
- Render de prueba en lavapipe con `render_test`: `8914` (27 draw calls, 27
  materiales, 27 texturas), `8923` (35 draw calls) y `9814` (43 draw calls) cargan y
  muestran estadio completo; `8923` tiene la misma forma que el PSP `8885`.
- Pendiente: luz/color VU1 (los renders salen más claros que PSP), flags crudos de
  material (`+0x40`), normales en `p11m`, texturas faltantes y los 8 bloques auxiliares
  de cada grupo.

## Etapa 2: inspeccion VIF y hex dump (26/12/2026)

`tools/estadio_ps2_a_p11m.py` añade el modo de inspeccion sin convertir:

```sh
python3 tools/estadio_ps2_a_p11m.py ~/ps2work/0_text.afs 8914 --vif
python3 tools/estadio_ps2_a_p11m.py ~/ps2work/0_text.afs 8914 --vif --slot 0 --chunk 0 --vif-detalle
python3 tools/estadio_ps2_a_p11m.py ~/ps2work/0_text.afs 8914 --vif --slot 0 --chunk 0 \
  --vif-hex vif_8914_s0c0.hex.txt --hex-limit 128
```

- Lista bloques de la entrada, ranuras (slots) con sus IDs de textura, trozos, bytes
  VIF y recuento de paquetes VIF (`grupo/pos/normal/uv/luz/indices/otro_TODO_VERIFICAR`).
- `--vif-detalle` muestra los `UNPACK` VIF de cada trozo con direccion, `vn/bits/n/usn`
  y bytes; `--vif-hex ARCHIVO` escribe el hex dump (offset, 16 bytes/fila y ASCII) de
  todos los trozos o del filtrado por `--slot/--chunk`; `--hex-limit` limita bytes por
  trozo.
- `--vif`: 8914 -> 11 slots, 299 trozos, 517 648 B VIF, 17 021 pos/normal, 17 169 UV,
  20 116 indices, 10 893 triangulos (17 degenerados), y paquetes `grupo=299 indices=746
  luz=299 normal=447 pos=447 uv=894`. La conversion normal sigue saliendo valida y con
  los mismos recuentos (17 004 vertices en `.p11m`, sin los 17 sin UV/triangulo).

## Etapa 3: reconstruccion de geometria y OBJ (26/12/2026)

`tools/estadio_ps2_a_p11m.py` anade `--obj ARCHIVO` para reconstruir sin escribir
P11M (o antes de convertirlo si se da tambien SALIDA):

```sh
python3 tools/estadio_ps2_a_p11m.py ~/ps2work/0_text.afs 8914 --obj 8914.obj
```

- Reconstruye cada trozo desde VIF: posicion V3-32 (`/4096`, ejes `(x,-y,z)`),
  normal V3-16 (`/32767`, mismos ejes; **TODO: VERIFICAR signo/orden frente a PSP**),
  UV V2-16 (`/4096`, direccion `pos+3`), indices V4-16 con ADC (triangulos con
  inversion de giro si `j` impar). Omite degenerados y trozos sin triangulos; cuenta
  `sin_uv`/`sin_normal` y conserva cada submesh (`o/g s<slot>_c<chunk>_tex<id>`).
- Valida indices locales y globales (`AssertionError` si salen de rango), imprime
  submeshes/vertices/triangulos/omitidos y `bbox` en ejes de motor.
- Prueba real 8914: 282 submeshes, 17 004 vértices, 10 893 triángulos, 0 sin UV,
  0 sin normal, 17 degenerados, 17 trozos omitidos sin triángulos; `bbox
  min=(-25.2627,-4.7998,-26.7520) max=(27.0999,12.7954,36.2319)`; OBJ 1,7 MB con
  282 `o/g`, todos los `f v/vt/vn` dentro de rango.

## Etapa 4: escritor binario y verificacion (26/12/2026)

- `tools/estadio_ps2_a_p11m.py` usa una sola reconstruccion (`_reconstruir_geom`) para
  `--obj` y para el `.p11m`: `convertir()` arma GEOM (vfmt 0) / MATL / TEX / BOUNDS /
  META desde los submeshes reconstruidos y llama a `verificar_p11m()` antes de
  devolver el binario. `escribir_p11m()` lo guarda y comprueba que la relectura desde
  disco coincide byte a byte.
- `verificar_p11m()` valida con `p11m.validate` y compara contra la reconstruccion:
  `vertex_format=0`, recuentos de vertices/indices/secciones/materiales/texturas,
  cada seccion (material, rangos, topologia 3, slot, chunk), todos los indices y
  vertices (posicion/UV/color) de cada submesh, cobertura completa del GEOM y BOUNDS.
- Prueba con 8914: `.p11m` de 3 982 512 B (`verificado=True`), identico byte a byte en
  los bloques GEOM, MATL, TEX y BOUNDS al `.p11m` ya validado de `assets/stadiums_ps2/`
  (solo cambia el texto de META); `p11m validate` -> VALIDO. 8923 (12 115 v, 7 297 t,
  35 mats, 35 tex) y 9814 (15 371 v, 8 212 t, 43 mats, 36 tex) tambien con
  `verificado=True` y VALIDO.

## Etapa 5: normales VIF en P11M vfmt 2 (26/12/2026)

- `tools/p11m.py` añade `vertex_format=2` (`<3f4h2f4B`, 32 B: pos, normal i16x4 /32767,
  uv, rgba; prefijo de vfmt 1 sin skin), con construcción, parseo y validación (normal
  no nula); vfmt 0 (24 B) y vfmt 1 (44 B) siguen soportados.
- `tools/estadio_ps2_a_p11m.py` escribe los estadios PS2 en vfmt 2 con las normales
  `V3-16` del VIF y las verifica en `verificar_p11m()` junto a posiciones/UV/índices.
  Barrido de los 101 estadios: `sin_normal=0` y `sin_uv=0` en todos; 8914 convertido a
  vfmt 2 = 4 118 564 B, `verificado=True`, `p11m validate` -> VALIDO.
- Comprobación de orientación con el winding de los triángulos reconstruidos (ejes de
  motor): en 8914 el 99,7 % de los vértices referenciados tienen `dot(normal VIF, normal
  geometrica)>0` (32 584 positivos, 42 negativos, 53 casi nulos de 32 679); en 8923:
  19 752/21 885 positivos; en 9814: 20 284/24 564 positivos. Se conserva el signo del
  VIF con ejes `(x,-y,z)`. La luz/color VU1 del juego sigue pendiente; el flag `--light`
  del motor es una luz direccional de prueba.

## Etapa 6: colores por vertice, alfa y correccion de STMASK (26/12/2026)

- **Bug de VIF corregido:** `vif_walk` saltaba 20 B para el comando `0x20` (STMASK),
  pero STMASK ocupa 8 B (comando + mascara). Al saltar de mas se tragaba el `UNPACK V1-16`
  oculto justo despues y las tablas V4-8 se leian como un unico bloque sin mapeo. Ahora
  STMASK salta 8 B y se leen los `UNPACK` V1-16 (punteros `u16` por vertice, mismo orden
  que V3-32) y V4-8 (tabla RGBA por direccion `addr+i`).
- **Color por vertice:** `parse_slice` devuelve `vcol = {direccion_pos: RGBA8}` con
  `color = V4-8[V1-16[i]]` y cada canal x2 (PS2 0x80 = 1,0/opaco). Comprobado en 8914:
  299/299 trozos con `n_vptr == n_pos` y 0 punteros sin color (447 grupos V3-32/V1-16 y
  447 normales/UV); se escriben en `GEOM vfmt 2` (rgba u8x4) y `verificar_p11m()` los
  compara. Ejemplo: 17 004 vertices con 79 colores RGBA distintos.
- **Alfa/blend:** si algun vertice del trozo tiene alfa PS2 < 0x80 (RGBA < 255) el
  material se marca `MATL.blend=1` (alfa normal en el motor); el resto `blend=0`. En 8914:
  35 materiales (23 opacos, 12 con blend), 1 916/17 004 vertices con alfa < 255;
  incluye capas de sombra/decal negras con alfa y capas transparentes (alfa 0).
- **Normales nulas reales:** 9814 trae normales `(0,0,0)` en algunos vertices (p. ej.
  slot5 trozo9 vertice 262, referenciado); `p11m` vfmt 2 las admite y conserva, el shader
  usa su fallback para `length(n)==0`. META anota `normal_cero`.
- **V1-32 auxiliar:** cada trozo trae un `UNPACK V1-32` en direccion 0 con un valor
  1..5 por trozo (299 en 8914); queda clasificado `aux32_TODO_VERIFICAR` y sin usar.
- **Flags `+0x40`:** se confirma que el byte `+0x43` es la categoria (0..9 observado);
  el byte bajo es `0x06` en todos los trozos y el resto sigue `TODO: VERIFICAR`; se
  conserva el u32 crudo en `MATL.flags`.

### Texturas compartidas 8907 y cache TEX (26/12/2026)

- `0x2b03` no estaba ausente del disco: vive en la entrada **8907** (contenedor de 12
  texturas `0x2af8..0x2b03`, 128x128 8/4 bits y `0x2b03` 16x16 8 bits). Se anade 8907 a
  las auxiliares por defecto (`9817,9818,8907`); su slot `0x2afb` declara tamano 128 en
  cabecera (marcador invalido) y no se decodifica (no lo referencia ningun estadio;
  en el indice auxiliar se guarda y solo se omite con aviso si se pide expresamente).
  Las texturas auxiliares se decodifican de forma perezosa solo para los IDs que pide
  el estadio. Los 4 estadios `8959,8968,8977,8986` quedan sin `0x2b03` (solo sigue
  faltando `0x2747`).
- `--tex-de DIR`: reutiliza el bloque `TEX` ya convertido de `DIR/<ID>.p11m` si el
  conjunto de `tex_id` coincide con el esperado; si no, decodifica de AFS con aviso.
  Prueba 8914: salida con cache byte a byte identica a la conversion fresca
  (`4 119 368 B`) y ~2,7 s frente a ~14 s. Permite reconvertir los 101 estadios sin
  regenerar mips.
- `--vif` incluye ya los paquetes ocultos tras STMASK: en 8914
  `color_idx=447 aux32_TODO_VERIFICAR=299 luz=299` ademas de los anteriores.

### Reconversion final de los 101 estadios (26/12/2026)

`--todos assets/stadiums_ps2 --tex-de assets/stadiums_ps2` (EXIT=0, 0 fallos): 101/101
`.p11m` regenerados en `GEOM vfmt 2`, 101/101 validos con `p11m validate`,
1 568 908 vertices, 918 829 triangulos, 4 077 materiales (772 con `blend=1`), 3 308
texturas. 136 vertices conservan normal `(0,0,0)` real, 148 379 tienen alfa < 255 y
1 388 223 color distinto de blanco. Sin textura quedan `0x2747` (96 estadios),
`0x4266`/`0x4267` (4); `0x2b03` ya esta resuelto en los 4 estadios que lo usaban.

## Cesped por estadio (2026-12-28)

- Cada entrada principal (8914..9814 de 9 en 9) lleva su textura de cesped, ID `0x2710`
  (256x256, 8 bits): 6 imagenes distintas en las 101. Desde 8923 van en grupos de 4
  entradas con el mismo cesped (probables variantes de hora/estacion, sin confirmar).
- En PSP los 52 estadios traen una unica `0x2710` (128x128) identica.
- Pendiente: como compone el juego el cesped en el campo, que entrada PS2 corresponde a
  cada estadio PSP y cada clima, y la sustitucion en P11VK.

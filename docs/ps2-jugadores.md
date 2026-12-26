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
python3 tools/anim_ps2_a_p11m.py ~/ps2work/0_text.afs --todos assets/players_ps2/animations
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

## Animaciones PS2 (`assets/players_ps2/animations/`)

- Pista: prefijo + N fotogramas de 164 B + cola con tiempos (paso 1/30 o 1/15 s).
  Fotograma: 4 int16 raíz + 3 float32 posición raíz + 18 cuaterniones int16.
- Conversión: raíz estándar `q0 * FLIP(0,0,1,0)` (giro de 180° en z) y posición de
  raíz `(x,-y,z)`; huesos 1..18 con su cuaternión local. Clips con 19 canales R
  (path=1) y 1 canal T en hueso 0 (path=0), `interp=0` (lineal/slerp), tiempos de la
  cola, `duration = N·paso`, fps 30 o 15.
- **212 entradas convertidas y validadas** (`120,2 MB`): 2972 pistas, 2860 válidas,
  310 283 fotogramas/claves. Incluye las 186 parejas conocidas y además **728–753**
  (25 entradas, no documentadas antes) y **1174, 1175, 1178** (bancos grandes: 204,
  198 y 401 pistas válidas). 1339 no tiene pistas de este formato.
- Pistas omitidas (anotadas en `META`): vacías por offset 0 (1174: 22, 1175: 1,
  1178: 43, 384: 1, 403: 2) y sin cola válida (497/501/511/514 pista 9; 742 8 pistas;
  752 7; 1175 pista 104; 1178 23). Se omiten, no se inventan.
- Verificación matemática con la entrada 124 frente a la fórmula directa de PS2
  (cuaterniones + FLIP, posición `(x,-y,z)`, offsets de bind): error máximo de
  rotación 8,7e-8 y de posición 3,5e-5.

## Pendiente

- Texturas de kit/piel y estado de material PS2; LOD bajo de cuerpos (bloque 1).
- Caras, pelo, manos y otros modelos PS2 (el segundo modelo de la cara sigue sin
  decodificar).
- 1176/1177/1179/1180 (formatos sin pistas 164 B válidas) y pistas sin cola.
- El motor 3D aún no lee `vertex_format=1`, `SKEL` ni `ANIM` (sí `p11m.py` y assets).

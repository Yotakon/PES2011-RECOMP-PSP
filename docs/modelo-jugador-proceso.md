# Modelo de jugador: proceso y forma que debe tener (PES 2011 PS2 → P11VK)

Documento de referencia del modelo de jugador que usa P11VK: de donde sale cada
pieza, como se convierte, como se monta y que forma/dimensiones debe conservar.
Todo son datos medidos en los assets de `assets/body/`, `assets/players_ps2/` y en
el juego real (volcado GE del headless, `docs/ps2-jugadores.md`).

## 1. Piezas de origen

- **Cuerpo:** `0_text.afs` de PES 2011 PS2 (SLUS_219.42), entradas 1185–1335
  (73 cuerpos reales, bloque 0 = LOD alto; formato VIF PS2 con 19 huesos).
  El cuerpo **no trae cabeza**: acaba en el cuello/cuello de la camiseta
  (`0x65 c00`, y 625,5..673,8 en 1232).
- **Cara:** entradas 1501–3100 y 8699–8779 (bloque 0 = modelo, bloque 2 = textura
  128×128; p. ej. 1954 para Rooney).
- **Pelo:** entradas 3568–5167 (p. ej. 4021).
- **Botín:** nodo `0x70` del propio cuerpo: `c00` = bota (2 trozos) y `c37` = tacos
  (96 v / 32 tri, 16 triángulos por pie; y −16,7..3,5). En los 73 cuerpos hay un
  único juego de tacos, no los 4 de PES 6.
- **Texturas de cuerpo** (`--kit 6685 --piel 6 --botin PNG --sin-overlays`):
  piel 6383 (256×128), kit 6685 (512×256), botín 256×256, inner (128×256).
- **Inner** (`injertar_inner_pes6.py`): nodo `0x65` `c54` (507 v/169 t, copia de
  brazos `c04+c22+c23`) y `c55` (132 v/44 t, cortada en el anillo nativo
  `c28/c29` ≈ ±298,9), con textura inner. Es solo geometría de piel del brazo
  para la manga interior; no es una camiseta simulada.

## 2. Proceso (comandos reales)

1. **Convertir cuerpos** (`tools/jugador_ps2_a_p11m.py`):
   ```sh
   python3 tools/jugador_ps2_a_p11m.py ~/ps2work/0_text.afs 1232 salida.p11m \
       --kit 6685 --piel 6 --botin assets/reference/botin_ps2_gs_upload.png \
       --sin-overlays --ocultar 0x65:3,4,9,22,23,25,26,27 \
       --ocultar 0x68:9,4 --ocultar 0x6b:4,21,22,23
   ```
   - Posiciones `int16/16` (unidades de modelo; **no** `/32`), normales PS2 negadas
     (hacia fuera), UV `/4096`, pesos a 4 huesos.
   - Tabla 1 (`+0x80`): bind por hueso → mundo; tabla 2 (`+0x5C0`): pares
     `(marco, padre)`; cada vértice se ata al hueso `padre` con su punto de bind
     transformado por la matriz del `marco`.
   - Salida `.p11m` vfmt 1 (GEOM + MATL + TEX + SKEL 19 huesos + BOUNDS + META),
     una sección por (nodo, categoría); el escritor verifica contra la
     reconstrucción y relee el archivo.
2. **Injertar inner** (`tools/injertar_inner_pes6.py`): añade `c54`/`c55` a los 73
   cuerpos (`assets/body/*.p11m`). `c54`/`c55` copian exactamente `0x65 c04 /
   c22 / c23 / c26 / c27` (mismas posiciones/normales/pesos; c55 cortada en
   `c28/c29`), sin desplazamiento radial para no deformar el brazo.
3. **Convertir caras y pelos** (`tools/cara_pelo_ps2_a_p11m.py`, `/16`):
   ```sh
   python3 tools/cara_pelo_ps2_a_p11m.py ~/ps2work/0_text.afs 1954 cara.p11m
   python3 tools/cara_pelo_ps2_a_p11m.py ~/ps2work/0_text.afs 4021 pelo.p11m
   ```
   Salida vfmt 2 estático con textura 128×128 y mips reales. **Los 1 681 + 1 600
   assets de `assets/players_ps2/faces|hair/` están regenerados con `/16`** (si
   se generan con `/32` miden la mitad: 1954 47,2 u en vez de 94,3 u).
4. **Montaje en el hueso 16** (`tools/montar_jugador_ps2.py` o
   `render_mesh_load_mounted` en P11VK):
   - `local_hueso = v_local` (escala 1, offset 0); `mundo_bind = W16_bind * local`
     con `W16_bind = inversa(inv_bind[16])`; cara y pelo pasan a joint 16 con
     peso 4096.
   - Es la transformación medida en el juego real (vblancos 15000 y 21000: la
     matriz de mundo de cara/pelo/ojos/piel de cabeza es igual a la matriz del
     hueso de cabeza del cuerpo).
5. **Carga en P11VK** (`runtime/render/asset.c`, `render.c`): lee GEOM/MATL/TEX/
   SKEL/ANIM v2, sube mips, hace skinning GPU (hasta 4 pesos por vértice). La
   física de camiseta/pantaloneta (`runtime/render/cloth.c`, **está encendida por defecto**
   (se apaga con `PES11_NO_CLOTH=1` o `render_test --no-cloth`); subdivide en memoria
   solo `0x68/0x0 cat 0` (nunca los assets) y colisiona con `0x65`.
6. **Verificación**:
   ```sh
   python3 tools/verificar_ps2_jugador.py \
       --bodies assets/players_ps2/bodies --anims assets/animations/body \
       --faces assets/players_ps2/faces --hair assets/players_ps2/hair
   ```
   Comprueba SKEL común (19 huesos), animaciones, caras/pelos y que cada cuerpo
   tenga botín `0x70 c0` y tacos `0x70 c37` (32 triángulos).

## 3. Forma que debe tener

### Unidades, ejes y coordenadas

- 1 unidad de modelo = `int16/16` del VIF PS2; cuerpos y caras/pelos comparten
  esa escala (`UNITS_PER_M = 419.515` para la física: 14 cm = 58,7 u).
- Ejes en el espacio bind de P11VK: **+Y arriba**, **−Z delante** (punta de la
  nariz y de los botines hacia −Z; talón y nuca hacia +Z), **X lateral**
  (brazos en T hacia ±X). La boca de la cara (`max x local` = 53,25) cae en
  −Z tras el montaje en el hueso 16.
- La pose de bind es T (brazos extendidos en X); en el juego la animación PS2
  (ANIM v2) da la pose. Convención del clip: raíz `q0·FLIP(0,0,1,0)`, posición
  `(x, −y, z)`.

### Caja y proporciones (cuerpo 1232 de referencia)

| Pieza | Vértices | Triángulos | Caja en bind (x, y, z) |
|---|---:|---:|---|
| Cuerpo 1232 con kit+in+inner | 2 416 | 1 913 | x −366,48..366,45; y −16,73..673,76; z −82,27..58,93 |
| (73 cuerpos) | — | — | alto 690,50; ancho 732,94; fondo 138,14..141,20 |
| Cara 1954 (`/16`) | 353 | 337 | local x −3,75..53,25; y −80,75..13,56; z ±41,19 → bind x ±41,2; y 657,01..751,33; z −52,53..4,47 |
| Pelo 4021 (`/16`) | 224 | 255 | local x −38,94..45,69; y −85,81..5,56; z ±35,75 → bind x ±35,8; y 665,01..756,39; z −44,97..39,66 |

- Alto del cuerpo 690,5 u (pies con tacos a −16,7 → cuello 673,8); con cabeza
  montada hasta el pelo 756,4 → **773,1 u** totales.
- Cara/pelo: cara 94,31 u de alto (13,7 % del cuerpo, 12,2 % del total con el
  pelo), pelo 91,38 u. El mentón (y 657,0) queda dentro del cuello (que llega
  a 673,76; solape 16,8 u) y el pelo cubre la nuca. Debe coincidir con el GS
  130952 (13,5 %) y con el juego real (13,5 %).
- Hombros/brazos en T llegan a x ±366,5; manos incluidas; botines a y −16,7
  por los tacos.

### Inventario de piezas del cuerpo (1232, kit manga larga)

| Nodo | Cat | Qué es | V / T | y aproximada |
|---|---|---|---|---|
| `0x65` | 0 | cuello | 49 / 61 | 625,5..673,8 |
| `0x65` | 2, 32 | antebrazos/manos | 183 / 163 + 203 / 187 | 576..616 |
| `0x65` | 5 | muslos | 36 / 32 | 254,6..354,4 |
| `0x65` | 28, 29 | muñecas | 17 / 15 cada una | 589,8..616 |
| `0x65` | 30 | nuca/cuello atrás | 8 / 6 | 564,8..632,2 |
| `0x65` | 54, 55 | **inner** (brazos copiados) | 507 / 169, 132 / 44 | 566,8..630,2 |
| `0x68` | 0 | **camiseta** (torso) + **pantaloneta** | 337 tri en total: camiseta 213 v/186 t (y 433,1..648,4), pantaloneta 165 v/151 t (y 258,8..434,0) | |
| `0x68` | 3 | manga derecha + antebrazo izq. | 145 / 193 | 549,5..637,2 |
| `0x68` | 7, 8 | pretina / cadera | 25 / 23 cada una | 392,3..439,0 |
| `0x68` | 10 | medias | 153 / 184 | 70,4..256,6 |
| `0x68` | 12 | pie de media | 46 / 52 | 35,6..74,4 |
| `0x68` | 24 | **vendaje de tobillo** (banda blanca sobre la bota) | 60 / 52 | 35,6..74,4 |
| `0x68` | 30 | cuello de camiseta | 120 / 106 | 605,8..660,3 |
| `0x6b` | 3, 20 | manga izquierda (larga) | 47 / 48, 36 / 47 | 549,5..637,2 |
| `0x70` | 0 | bota | 133 / 124 (2 trozos) | −1,3..48,2 |
| `0x70` | 37 | **tacos** | 96 / 32 (16 por pie) | −16,7..3,5 |
| `0x71` | 16 | **banda de cuello** (snood PES 6, negra 0.05) | 45 / 51 | 587..670 |

- Las prendas de manga larga son `0x68 c03` + `0x6b c03` + `0x6b c20`; las
  variantes de manga corta (`0x68 c04`, `0x6b c04/c22`) y categorías de piel
  ocultas no están en los 73 assets de `assets/body` (se filtraron con
  `--ocultar`).
- Cuerpos especiales: 1193 guarda el kit bajo nodo `0x0` (mismas categorías);
  1185–1191 traen overlays `0x7C/0x7D`. Los 73 assets van con `--sin-overlays`,
  de modo que dorsales/escudos/nombres (`0x6A/0x6D/0x6E/0x79/0x82/0x41A`) no
  están en estos `.p11m` (el runtime de P11VK los mapea al vértice de tela más
  cercano si se añaden).
- **No se debe deformar el modelo base:** los `.p11m` son la forma canónica; la
  tela (opcional) es dinámica en memoria y no toca assets; los tacos, medias,
  cuello, mangas rígidas e inner no se simulan.

### Materiales/texturas esperadas

- Cuerpo: `blend=1` (alfa normal), `atest_ref=1`; kit en nodos `0x68/0x6B`,
  piel en `0x65`, botín y tacos `0x70` con la textura de botín 256×256 (UV de
  botín con U×2), inner `c54/c55` con su textura 128×256. Cuatro texturas en
  1232: 6383 (piel 256×128), 6685 (kit 512×256), botín 256×256, inner 128×256.
- Cara: 128×128 propia (1954) en la sección principal `0x64`; pelo 128×128
  propio. **Pendiente conocido:** en el GS las secciones de piel de la cara
  (`0x66/0x76/0x73` y `0x67`, orejas/nuca/mandíbula) usan la textura global de
  piel (`g149/g151/g152`), no la 128×128 embebida; el conversor actual les
  asigna la 128×128 y por eso las previas muestran zonas lisas de piel. No
  afecta a la forma (geometría y montaje), solo al color de esas secciones.

### Contraste con el modelo PSP original

El cuerpo original de PES 2011 PSP (entrada 1220 de `0TEXT.cpk`) mide lo mismo
en bind (x ±365, y −1,3..673,8, z −76..57,6 con `int16/16`, 2 350 v) pero es más
delgado y de menor poligonía; el PSP **no trae tacos** (los añade Kitserver con
el botín PS2) ni inner. La cara/pelo PSP (1534/3601, `int16/32` = misma escala
de modelo) se montan igual: identidad en el hueso 16.

## 4. Que piezas lee el modelo y cuales faltan

- **Lo que lee P11VK hoy:** todas las secciones presentes en el `.p11m` que se le pasa
  (`render_mesh_load` / `render_mesh_load_mounted`); ademas, las piezas hijas (cara,
  pelo) solo si se pasan en `render_mount` / `--cara` `--pelo`. No hay todavia
  seleccion por jugador (ni manifiesto jugador→cuerpo/kit/piel/cara/pelo/botin ni
  lectura de la configuracion de manga/medias/accesorios/overlays).
- **Fuente 1232:** bloque 0 de la entrada PS2 = **51 pares (nodo, categoria)** y 62
  trozos. **Asset `assets/body/1232.p11m` = 21 pares** (19 de la fuente + inner
  `0x65 c54/c55`): kit base (`0x68 c0/c3/c7/c8/c10/c12/c24/c30`, `0x6b c3/c20`),
  con `0x68 c24` = vendaje de tobillo,
  piel visible con manga larga (`0x65 c0/c2/c5/c28/c29/c30/c32`), botin+**tacos**
  (`0x70 c0/c37`) e inner.
- **Incluidos ya en los 73 `assets/body`:** el **inner** (`0x65 c54/c55`), la
  **banda de cuello** PES 6 (`0x71 c16`, 45 v/51 tri, negra 0.05; inyectada con
  `injertar_accesorio_pes6.py --tipo cuello`, que soporta tambien el 1193 con kit en
  nodo `0x0`), botin+tacos y kit/piel/medias de la config de previa. La banda aun no
  la consume el host/juego, pero el modelo ya la lleva.
- **Omitidos a proposito en la previa (`--sin-overlays` y `--ocultar`)**: vendajes/cintas
  de muñeca `0x71 c33/c34` (12 tri cada uno; 70/73 cuerpos; con muñequeras `0x71
  c28/29` y polaina `c11`), overlays
  (`0x6a c6`, `0x6d c15`, `0x6e c13/14`, `0x79 c17`, `0x82 c3/4`, `0x41a c9/10`),
  accesorios (`0x6c c21/23` brazalete, `0x71 c11/28/29/33/34`, `0x7b c1/31` guantes),
  y variantes de configuracion que no toca la manga/medias elegidas (piel
  `0x65 c3/4/9/22/23/25/26/27`, manga corta `0x68 c4`, `0x6b c4/21/22/23`, media
  `0x68 c9`). Para cargarlas: convertir sin `--sin-overlays`, sin los `--ocultar` de
  esas variantes y con `--accesorios` (las UV de overlays fuera de 0..1 quedan
  pendientes de textura dinamica).
- **Respuesta:** el modelo carga bien todas las piezas que contiene el `.p11m` (kit,
  piel, medias, botin+tacos, inner y banda de cuello ya incluidos), pero **no** lee aun
  por si solo todas las piezas que deberia cargar para un jugador concreto: falta el
  manifiesto/selector por jugador (la banda y el inner se dibujan siempre si estan,
  pero el juego aun no los pide por jugador) y los assets completos con accesorios,
  variantes y overlays. La forma geometrica (seccion 3) es la correcta para la
  configuracion de los 73 assets actuales.

## 5. Comprobaciones rápidas

```sh
# 73 cuerpos + 212 animaciones + caras/pelos
python3 tools/verificar_ps2_jugador.py \
    --bodies assets/players_ps2/bodies --anims assets/animations/body \
    --faces assets/players_ps2/faces --hair assets/players_ps2/hair

# previa P11VK del cuerpo solo (sin cabeza)
VK_ICD_FILENAMES=$PREFIX/share/vulkan/icd.d/lvp_icd.aarch64.json \
  python3 tools/previa_jugador_p11vk.py --cuerpo assets/body/1232.p11m \
  --salida assets/reference/previa_cuerpo_1232_p11vk.png

# cuerpo + cara + pelo montados en P11VK
VK_ICD_FILENAMES=$PREFIX/share/vulkan/icd.d/lvp_icd.aarch64.json \
  python3 tools/previa_jugador_p11vk.py --cuerpo assets/body/1232.p11m \
  --cara assets/players_ps2/faces/1954.p11m --pelo assets/players_ps2/hair/4021.p11m \
  --salida assets/reference/previa_rooney_1232_p11vk_cara_pelo.png

# fisica de tela solo si se pide
build/render/render_test assets/body/1232.p11m salida.ppm \
  --anim-file assets/animations/body/124.p11m --anim-frames 120 --cloth
```

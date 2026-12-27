# Accesorios y configuraciones del cuerpo PS2 de PES 2011

Inventario de los 73 cuerpos reales de `0_text.afs` (entradas 1185-1335; las
otras 78 son plantillas vacias de 1632 B). Herramienta:
`tools/listar_partes_ps2.py AFS --todo` (o `--catalogo`, `--cuerpo ID`,
`--familias`). Cajas en unidades /16 (escala PS2), orientacion: +Z delante,
+Y arriba. Categorias en decimal (asi las imprime la herramienta: `c30` = cat 30).

Texturas: nodo `0x65` -> piel (entrada 6383 + paleta de tono); nodos `0x68` y
`0x6B` -> atlas de kit K (512x256); `0x70` -> botin; `0x71` y `0x6C` usan el
atlas de kit (zonas de color del kit); `0x7B` -> guantes; `0x41A` -> insignia
32x32 (img0 id `0x41a` de la entrada 6383, GS g148); `0x6A/0x6D/0x6E/0x79/0x82`
(y `0x7C/0x7D` en algunos cuerpos) -> overlays de textura dinamica.

## Accesorios (opcionales por configuracion)

| Nodo:categorias | Que es | Evidencia |
|---|---|---|
| `0x6C c21, c23` | Brazalete de capitan (2 variantes, brazo superior izquierdo) | 14 tri; x -165..-129, y 576..626; UV sobre el parche amarillo del kit |
| `0x71 c11` | Polaina / calzon de compresion | 57 v / 39 tri; vertices identicos al muslo `0x65 c05`; UV kit u 0.938..0.968 v 0.316..0.371 |
| `0x71 c28, c29` | Muñequeras izquierda/derecha (anchas) | 14 tri; x ±286..299, y 595..615; UV kit u 0.971..0.982 v 0.159..0.214 |
| `0x71 c33, c34` | Cintas finas / vendaje de muñeca izq./dcha. | 12 tri; x ±294..299, y 592..618; UV kit u 0.986..0.998 v 0.160..0.216 |
| `0x7B c01` | **Guante de portero estatico** (mismo contorno que 6246 bloques 2/3; no es guante de frio) | x -379..379, y 585..621; rigido a hueso mano 17/18 |
| `0x7B c31` | **Guante de portero estatico**: puños/cinchas | x ±282..314; mezcla antebrazo 14/15 + mano 17/18 |
| `0x70 c00, c37` | Botin + suela/tacos | c00 2 trozos; c37 y -17..3 |

No hay en PES 2011 PS2: vendaje de cabeza/cuello (snood o banda del cuello),
vendaje de dedo, tobillera ni pantalon largo. En PES 6 PS2 existian en `0x71`
(c16 cuello/cabeza, c47/c48 cabeza, c02 dedo); no estan en los cuerpos 2011.

## Overlays de textura dinamica

| Nodo:categorias | Zona | Notas |
|---|---|---|
| `0x6A c06` | Torso delantero, capa 1 (x±82, y 433..645, z+) | UV fuera de 0..1 |
| `0x79 c17` | Torso delantero, capa 2 (misma caja) | UV fuera de 0..1 |
| `0x6D c15` | Espalda (dorsal/nombre; y 465..621) | UV fuera de 0..1 |
| `0x6E c13, c14` | Pantalon, mitad izquierda/derecha | UV fuera de 0..1 |
| `0x82 c03, c04` | Manga derecha (2 variantes, 104/72 tri) | UV fuera de 0..1; `c03` coincide con GS g147 |
| `0x41A c09, c10` | Insignia/escudo 32x32 en pantalon delantero y medias | UV cerca de 0..1; img0 `0x41a` de 6383; GS g148 |
| `0x7C c00, c16, c18, c19` | Espalda torso / pecho / cintura | Solo 7 cuerpos (1185-1187, 1188-1191); UV 0..1 |
| `0x7D c35, c36` | Pantalon trasero izq./dcho. | Mismos cuerpos; UV 0..1 |

## Configuraciones del cuerpo

- **Manga larga:** `0x68 c03` (derecha completa + antebrazo izq.) + `0x6B c03` +
  `0x6B c20` (izquierda). **Manga corta:** `0x68 c04` + `0x6B c04` + `0x6B c22`.
  El kit incluye 4 paneles de manga distintos en el atlas (dcha/izq x larga/corta).
  `0x6B c21` y `0x6B c23` son variantes alternativas de la manga izquierda (misma
  caja, radio menor / mas densas); se superponian al mezclarlas con c20/c22.
- **Piel de brazos** (segun manga): `0x65 c02/c32` manos; `c04` brazos completos;
  `c03`, `c25`, `c26`, `c27`, `c28`, `c29`, `c22`, `c23` antebrazos/muñecas/brazo
  superior izquierdo (varias coberturas para cada largo de manga).
- **Medias:** `0x68 c10` larga (y 70..257) y `0x68 c09` media (y 70..217). Pie de
  media/tobillo `0x68 c12` y `c24` (geometria identica, dos rangos UV: v
  0.93..0.99 y v 0.56..0.99). No hay media corta nativa (se añade con
  `tools/injertar_media_pes6.py`).
- **Camiseta y pantalon corto:** `0x68 c00` (varios trozos: torso 433..648,
  pantalon 258..434), pretina `c07`, cadera `c08`, cuello `c30` (1 o 2 trozos).
- **Piel piernas:** muslos `0x65 c05`, rodillas `0x65 c09`.

## Familias de cuerpos (73 reales, 8 firmas)

- **57 estandar** (incluye 1232): nodos completos; manga izquierda en `0x6B`,
  brazalete en `0x6C`.
- **4** (1255-1257, 1259): manga izquierda en `0x68 c20-23`; sin `0x6B` ni
  brazalete `0x6C`.
- **3** (1185-1187): estandar + overlays `0x7C/0x7D`.
- **3** (1188, 1189, 1191): manga izquierda en `0x68 c20-23` + overlays
  `0x7C/0x7D`; sin `0x6B/0x6C` ni accesorios de muñeca `0x71 c28/29/33/34` ni
  algunas variantes de piel de brazo (`0x65 c25/28/29`).
- **3** (1208, 1210, 1241) y **1** (1209): estandar + piezas extra `0x68 c20/c21`
  en la zona del brazo superior izquierdo (misma caja que `0x65 c22/c23`); 1208/
  1210/1241 no tienen `0x6C c21`; 1209 si.
- **1** (1190): como 1188/1189/1191 pero sin guantes `0x7B` y con `0x68 c30` de
  un trozo.
- **1** (1193): todo el kit bajo nodo `0x0` en vez de `0x68/0x6B`; misma UV de kit.

## Pendiente / sin confirmar

- Funcion exacta de las dos capas frontales `0x6A c06` y `0x79 c17`, y de las
  variantes `0x82 c03/c04` y `0x41A c09/c10` (requiere GS o codigo del juego).
- `0x7C/0x7D`: overlays con UV 0..1 en 7 cuerpos; falta identificar cada ranura.
- `0x68 c20/c21` extra en 1208/1209/1210/1241: sin confirmar si son camiseta
  interior o variante de manga.
- **Inner** (camiseta/manga interior): no hay malla de camiseta interior en PES
  2011 PS2; en PSP el juego no dibuja capa interior (se pinta en la textura de
  piel). Pendiente decidir la via para el motor nativo.

## Banda del cuello (snood)

PES 2011 PS2 no la trae. Se extrae de PES 6 PS2 `body0996.p6m`, nodo `0x71`
categoria 16: 45 v / 51 tri, y 587..670, x ±40.4, z -43.9..36.0; UV
u 0.9395..0.9980 v 0.2216..0.3078 sobre el atlas de kit, pero en PES 6 esa zona
es negra: la banda es **siempre negra** (en PES 2011 esa UV cae sobre tela del
kit, por eso se fuerza color negro 0.05 y la textura solo da sombreado). Herramienta:
`tools/injertar_accesorio_pes6.py CUERPO.p11m BODY0996.p6m --tipo cuello --salida OUT.p11m`.
Probada sobre 1232 (`r1232_cuello.p11m`, 34 secciones, validado); previa local
`assets/reference/previa_rooney_1232_cuello_pes6.png`.

## Manos fijas / deformables y guantes (dos cosas distintas)

- **Guante de portero estatico** (en el CUERPO, nodo `0x7B` categorias `1` manos y
  `31` puños; `c01` rigido a hueso mano 17/18 y `c31` mezcla antebrazo 14/15 + mano
  17/18). Los **guantes para el frio** no son malla: son la paleta de piel **+6**
  (tonos 6..11 de 6383, tira negra) sobre las manos normales (ver abajo).
- **Manos deformables y guantes de portero deformables (entrada PS2 6246):**
  bloque 0 = mano derecha (0x65, hueso 18), bloque 1 = mano izquierda (0x65 + pieza
  0x71, hueso 17), bloque 2 = guante de portero derecho (0x7b cat 0, hueso 18),
  bloque 3 = guante de portero izquierdo (0x7b cat 0, hueso 17); misma que PSP
  6279. **Regla:** jugadores de campo usan la mano deformable (bloques 0/1) y se
  ocultan las manos estaticas del cuerpo (`0x65 c02/c32`); los guantes de portero
  (bloques 2/3) son **solo para la posicion de portero** (oculta manos y guantes
  estaticos del cuerpo y no carga guantes de frio). Entrada PS2 **6245** = mano
  fija (6 LODs, 1 trozo nodo 0x71; misma que PSP 6278).
  Convertidas con `tools/manos_ps2_a_p11m.py` (piel tono 0 por defecto; 6..11 llevan la tira de guantes negros y dejaban dedos de piel) a
  `assets/bodies/manos_deformables.p11m` (406 v/350 tri, 5 secs) y
  `assets/bodies/guantes_portero_deformables.p11m` (186 v/234 tri, 2 secs; solo
  6246 bloques 2/3, con su puño propio; SIN el puño estático `0x7b c31` del
  cuerpo: así la manga/inner terminan en x≈298-299, se ve la banda de piel de
  muñeca `0x65 c28/c29` (299..307.6) y empieza el guante en x≈307.6, como la
  referencia) y
  `assets/bodies/guantes_portero_estaticos.p11m` (256 v/280 tri; `0x7b c01+c31`
  estáticos del cuerpo; solo portero),
  con SKEL de 19 huesos (mismo de los cuerpos), vertices en bind mundial y
  joint 18/17 peso 4096; previa `assets/reference/previa_manos_deformables_vs_guantes_portero.png`.
- Cuerpo 1232: manos de piel `0x65 c02/c32`, rigidas 100 % al hueso de mano
  (derecha 18, izquierda 17; 4096), sin huesos de dedos.
- `jugador_ps2_a_p11m.py --accesorios` incluye los accesorios `0x71/0x6C` con
  textura de kit (polaina, muñequeras, cintas, brazalete) y los guantes de portero
  estaticos `0x7B c01/c31` en negro.

### Reglas de carga de guantes (comprobado/indicado por el usuario)

- **Solo a la posicion de portero** se aplican los guantes de portero (entrada
  **6246 bloques 2/3**, nodo `0x7b cat 0`). El portero **no** carga los guantes
  para el frio del cuerpo (`0x7b c01/c31`).
- **Jugadores de campo:** cargan los guantes para el frio (paleta de piel **+6**,
  tonos 6..11 de 6383, sobre las manos normales) **segun su configuracion** (no
  siempre).
- Los guantes de portero nunca se usan en jugadores de campo.

## Reglas del modelo de cuerpo PES 2011 PS2 (acordadas)

- Mismas reglas de configuracion y accesorios que el modelo anterior (P6M):
  - Manga: larga (`0x68 c03` + `0x6b c03+c20`) o corta (`0x68 c04` + `0x6b c04+c22`)
    con la piel de brazo/muneca correspondiente (`0x65`).
  - Medias: larga (`0x68 c10`) y media (`0x68 c09`) nativas; corta adaptada de
    PES 6 (`injertar_media_pes6.py`: recorte nativo c09 + piel PES 6 cat 7).
  - Botin con tacos (`0x70 c00/c37`), brazalete de capitan (`0x6c`), polaina
    (`0x71 c11`), muñequeras (`0x71 c28/29`), cintas/vendaje de muñeca
    (`0x71 c33/34`), insignia/overlays dinamicos (`0x41a`, `0x6a`, `0x79`,
    `0x6d`, `0x6e`, `0x82`).
  - Guantes para el frio (paleta de piel +6 sobre las manos normales): solo
    jugadores de campo y segun su configuracion. Guantes de portero (entrada 6246
    bloques 2/3, sin `0x7b c31`): solo posicion de portero; el portero no carga
    los guantes para el frio.
  - Banda del cuello: negro de PES 6 (`0x71 c16`) adaptado dentro del cuello de
    la camiseta (`injertar_accesorio_pes6.py --tipo cuello`).
- **Inner (camiseta/manga interior) — implementado (`tools/injertar_inner_pes6.py`):**
  - `0x65 c54`: copia exacta de la piel del brazo COMPLETA de PES 2011
    (`0x65 c04` + `c22` + `c23`; todos sus triangulos, sin recorte max|x|>=140;
    c22/c23 completan el brazo donde c04 no llega, sin hueco/pico en la manga
    corta; misma posicion/normal/pesos; SIN offset PES 6);
  - `0x65 c55`: copia exacta de las muñecas `0x65 c26/c27` de PES 2011 con la misma
    forma (sin offset), cortada en el anillo nativo donde empiezan las `c28/c29`
    del cuerpo (en 1232: +298.892 / -298.960; si faltan, 298/-298 como PES 6); el tramo de piel tras el puño son las nativas
    `0x65 c28/c29` (equiv. cat 56 de PES 6); si el cuerpo no las trae se
    genera `0x65 c56` recortando c26/c27 en `|x|>=298` (igual que PES 6);
  - **Arrugas de PES 2021 aplicadas con su UV real:** fuente `inner.fmdl` malla
    `accessory` (PES 2021, sha256 `b1224907...285880`) y `accessory_nrm.ftex`
    de `dt00_x64.cpk` (sha256 `821113cf...260ec1b`; extraido con
    `PES6-RECOMP-PSP/tools/pes2021_cpk.py extract ... --name accessory_nrm.ftex`).
    Por cada brazo se mide el marco cilindrico normalizado (t hombro->muñeca,
    theta alrededor, frente +Z/arriba +Y), la costura UV real de PES 2021
    (vertices duplicados con distinta v) y se interpolan los triangulos de la
    malla PES 2021 en `(t, theta)` para obtener su UV; la misma UV se aplica a la
    piel PES 2011 con `arm_axis` y se cortan los triangulos que cruzan la
    costura (26 en 1232) para no interpolar a traves de ella. Los 6 vertices del
    borde del hombro PES 2011 que caen fuera del contorno real de `inner.fmdl`
    se proyectan al punto mas proximo de la malla (dist max 0,00092 en t/rad).
  - Textura 128x256 (atlas de la region UV real de los dos brazos PES 2021:
    u 0.53125..0.97217, v 0.44556..0.98438): sombreado de `accessory_nrm`
    (X en alfa, Y en verde, Z reconstruida) con luz fija tangente
    `(0.35, 0.45, 0.82)`: `factor = 160 + 170*(N.L - Lz)`, recortado 0..255
    (160 = sin cambio; antes era `inner_shade.h` cilindrico, mal orientado y con
    las dos mangas mezcladas). Color = dominante de mangas del kit
    (`#d62c31` en kit 6685) x `factor/160`.
  - `c54` y `c55` tienen cada uno su material `n0065_c54_inner` /
    `n0065_c55_inner` (antes la seccion c55 apuntaba al material de c54).
    En 1232: c54 639 v / 213 t, c55 156 v / 52 t. Autotest de UV de PES 2021:
    error max 0,0016 u. 73/73 `assets/bodies/*.p11m` regenerados.
  - `injertar_media_pes6.py --tipo 3 --origen <completo.p11m>` usa el c09 del cuerpo
    completo cuando el destino (p. ej. config manga larga) no lo trae y conserva kit,
    piel e inner del destino.
  - **Guantes para el frio:** no son malla aparte: son la paleta de piel **+6**
    (tonos 6..11 de 6383, tira negra u 0.14..0.26) sobre las manos normales;
    `manos_deformables_frio.p11m` es la mano deformable con `--piel 6`.
  - Los 73 `assets/bodies/*.p11m` llevan c54/c55 + textura inner embebida; para
    usarlo la configuracion muestra c54/c55 y oculta la piel tapada
    (`0x65 c04/c26/c27` y variantes de brazo). Previas: `previa_inner_1232_actual.png`
    (cuerpo, inner 3/4 y referencia PES 2021) y `previa_inner_vs_piel_original_1232.png`
    (piel original | inner anterior | inner actual).

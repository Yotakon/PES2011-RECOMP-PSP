# Escudos y banderas en `0TEXT.cpk` (2026-12-26)

**Encontrado.** Las entradas **566–573** de `0TEXT.cpk` (ULUS10553) son los bancos de
banderas y escudos de equipos de PES 2011 PSP. La pareja que lo contiene **todo** es:

- **566**: todas las banderas (142) y escudos (209) a **32×32**.
- **570**: todas las banderas (142) y escudos (207) a **64×64**.

Subconjuntos (misma cabecera, solo unos de los dos bloques):

| ID | Contenido | Tamaño | n1 | n2 | Dim |
|---:|---|---:|---:|---:|---|
| 566 | banderas + escudos | 123 880 B | 142 | 209 | 32×32 |
| 567 | banderas | 22 876 B | 142 | 0 | 32×32 |
| 568 | escudos | 99 344 B | 0 | 209 | 32×32 |
| 569 | (sin banderas ni escudos; 1 804 B) | 1 804 B | 0 | 0 | 32×32 |
| 570 | banderas + escudos | 250 376 B | 142 | 207 | 64×64 |
| 571 | banderas | 38 336 B | 142 | 0 | 64×64 |
| 572 | escudos | 210 004 B | 0 | 207 | 64×64 |
| 573 | (sin banderas ni escudos; 2 180 B) | 2 180 B | 0 | 0 | 64×64 |

Medido en el `0TEXT.cpk` base (`assets/source/cpk/0TEXT.cpk`):

- Cabecera de entrada `03 05 00 00`; +0x24 = 4 bytes con el lado (`20 20 20 20` o
  `40 40 40 40`); +0x30 = n1 (banderas), +0x38 = n2 (escudos), +0x34/+0x3c/+0x40 =
  desplazamientos/tamaños de las tablas.
- Cada registro tiene un prefijo de 32 B y un flujo zlib; al descomprimir da **1024 B**
  (32×32) o **4096 B** (64×64) por imagen: índices de 8 bits. Las tablas de registros
  están separadas para banderas y escudos. Falta descifrar el prefijo de 32 B y la
  paleta compartida para exportar PNG; el formato de contenedor ya está localizado.
- Las entradas **555–565** son el rango de textos/menús previo; **566** es la primera
  de este banco (la numeración oficial de foros de PES 2011 PSP coincide: 566 =
  escudos 32×32, 570 = escudos 64×64; en PS2/PC son 587–594).
- No confundir con **532/533** (`flagedit_icon00/01`, iconos del editor de banderas
  dentro de contenedores `common_wind`) ni con **769–808** (escudos sueltos de los 40
  equipos de Libertadores, ids 205–244, documentados en `PES-PSP/kitserver11/docs/selector_iconos_ligas.md`).


## Decodificación (resuelta, 2026-12-26)

- Flujos zlib consecutivos (empiezan en `78 da`): cada uno descomprime a **lado×lado**
  bytes de índices de 8 bits en orden lineal (primer byte = píxel (0,0)).
- Al final de la entrada hay **3 paletas RGBA de 256 colores (1024 B cada una)**
  (en 567/568/571/572 solo hay una paleta al final, la del grupo presente);
  paleta 0 = **banderas**, paleta 1 = **escudos**, paleta 2 = **plantillas** (los 12
  estilos de bandera en gris). Aplicar la paleta 0 a los escudos produce la imagen
  distorsionada: cada grupo usa su paleta. La paleta está en orden **CSM1** (hay que
  intercambiar los bloques 8..15 y 16..23 de cada grupo de 32) y **el alfa es de
  7 bits (0x80 = opaco)**, escalándose x2 al exportar (0x80→0xFF). Sin CSM1 los
  colores salen lavados/arcoíris (North London salía morado en vez de rojo).
- Orden de los flujos: `nflags` banderas, `nemblems` escudos y `ntemplates` (12)
  plantillas. Total 566: 142+209+12 = 363; 570: 142+207+12 = 361.
- `569`/`573` (solo plantillas) no traen las 3 paletas: contienen 12 flujos de valores
  1/2 que son las **máscaras de estilo de bandera** (cuadros, franjas, cruz, aspa,
  rombo, ajedrezado, etc.); el extractor las exporta como PNG en gris 0/255 en
  `32_masks/` y `64_masks/`.
- Herramienta: `tools/escudos_0text.py info 0TEXT.cpk` y
  `tools/escudos_0text.py extract 0TEXT.cpk DIR [--id 566 --id 570 | --todos]`.
  Exportado a `assets/textures/escudos/{32,64}_{flags,emblems,templates}/NNN.png`
  (566: 363 PNG; 570: 361 PNG; 724 con 566+570; 748 con `--todos` incluidas las 24
  máscaras).
- Comprobado a ojo: 32 banderas/escudos y 64 banderas/escudos salen nítidos; los
  escudos usan la paleta 1.


## Corrección de color (2026-12-26)

El color distorsionado venía de dos cosas: (1) al ejecutar `--todos`, 567/568
sobrescribían 566 con la paleta equivocada (ahora cada subconjunto usa su única
paleta final); (2) las paletas usan alfa de 7 bits (máximo 0x80 = opaco) y se
exportaban con alfa 128, dejando las imágenes al 50 %. El extractor escala el alfa
x2 y las 748 imágenes regeneradas en `assets/textures/escudos/` salen opacas y con
el color correcto.


## Orden CSM1 de la paleta (2026-12-26)

La paleta de 566/570/567/571/568/572 está reordenada en CSM1: en cada grupo de 32
entradas se intercambian las posiciones 8..15 con 16..23. `escudos_0text.py` lo
deshace antes de aplicar el alfa ×2. Con ello North London sale rojo, los escudos y
banderas tienen su color correcto (vista previa `assets/reference/textures/check_64_emblems.png`).

## Oráculo PPSSPP: comparación con lo que carga el juego (2026-12-26)

- **Método:** `PPSSPPHeadless --record-dump-at=84.5:teamselect.ppdmp` (sin `--realtime`)
  con la secuencia de pulsaciones hasta el selector de equipos (liga inglesa);
  `PES-PSP/pes2011-ramdump/tools/analisis/texturas_ge.py` extrae las texturas que el
  juego subió a VRAM (41 texturas 64×64 T8 en el volcado).
- **Resultado:** **38 de las 41** texturas 64×64 coinciden **píxel a píxel** con
  nuestros `64_flags`/`64_emblems` de la entrada 570 (mismos colores, alfa y forma).
  Las 3 restantes no salen de 570:
  - `09C1DA50`: textura de fondo/menú, no es emblema.
  - `09DA42C0`: escudo licenciado del **Arsenal** (texto «Arsenal», rojo/dorado).
  - `09DA1610`: escudo licenciado del **Chelsea**.
  El juego carga esos dos escudos de otra fuente (indicado por el usuario: **option
  file y UI**, no del banco 566/570); 570 tiene 207 escudos frente a los 209 de 566.
- **Escala y alfa:** el juego usa las texturas de **64×64** también para los iconos de
  ~32 px de las listas y las reduce con **varias pasadas alfa** (en la captura las
  transiciones de la bandera de Austria tienen filas mezcladas). El PNG de 64×64 es
  fiel; verlo "mal" era escalarlo con vecino más cercano o sin filtrar alfa. La
  herramienta genera vistas previas aplicando un promedio 2×2 de 4 pasadas alfa:
  `tools/escudos_0text.py preview 0TEXT.cpk DIR` (`prev_64_*`, `prev_32_*`,
  `prev_comparativa_emblemas_64_4pasadas_32.png`).

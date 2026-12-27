# Fase 0 — Inventario del juego base (2026-12-26)

Objetivo de la fase: partir de lo que ya trae PES 2011 PSP (`ULUS10553`) antes de importar
nada de PES 2011/2013 PC, PES 2021 o PS2. Los datos grandes viven en `assets/` (ignorado
por git); aquí quedan los resultados y las herramientas.

## 0TEXT.cpk base

- Origen: `PSP_GAME/USRDIR/0TEXT.cpk` de `ULUS10553.iso` (extraído a `assets/source/cpk/0TEXT.cpk`).
- Tamaño: **232 660 802 B**; SHA-256 `39432edc0e3f07ff814d9d0580e40d4c83c5d80a74a0d0a75d51b1f10dce6cef`.
- Contenedor: CPK con **ITOC** (sin TOC con nombres): 9110 entradas indexadas por ID.
  `tools/cpk.py` ahora soporta ITOC además de TOC; `tools/inventario_0text.py` mide cada
  entrada y la clasifica según `PES-PSP/kitserver11/docs/mapa_0text.md`.

Comando:

```sh
python3 tools/cpk.py list assets/source/cpk/0TEXT.cpk > assets/source/inventory/0text_list.txt
python3 tools/inventario_0text.py assets/source/cpk/0TEXT.cpk \
    --tsv assets/source/inventory/inventario_0text.tsv --resumen
```

Resultado real (2026-12-26):

- **9110 entradas**, **223 350 200 B almacenados**; **265 528 076 B desempaquetados**
  contando las que el contenedor mide (32 B de cabecera + zlib en +32).
- Empaquetado interno: `zlib=7756`, `crudo=404`, `contenedor?=940`, `corto=10`. Las 940
  `contenedor?` son entradas de cabecera `0x00010600` cuyo cuerpo no es zlib directo en
  +32 (kits/otros contenedores anidados): quedan pendientes de identificar en Fase 1.

Resumen por categoría (almacenado):

| Categoría | Entradas | Almacenado |
|---|---:|---:|
| Kits por ligas/selecciones | 2040 | 65,3 MB |
| Sin clasificar | 1063 | 34,5 MB |
| Animaciones (huella; sin decodificar) | 255 | 34,2 MB |
| Pelo | 1558 | 27,9 MB |
| Caras | 2067 | 22,7 MB |
| Estadios | 157 | 14,2 MB |
| Kits Champions/entrenamiento | 231 | 7,5 MB |
| S_Text/mini kits | 28 | 4,6 MB |
| Modelos de cuerpo (19 huesos) | 155 | 4,0 MB |
| Caras genéricas / pelo | 1079 | 3,0 MB |
| Modelos de ~22 KB sin identificar | 81 | 1,1 MB |
| Datos/base de equipos o jugadores | 13 | 1,0 MB |
| Capas de kit | 137 | 1,0 MB |
| Balones / botas / vallas / resto | ~380 | < 3 MB |

Muestras verificadas del contenedor base:

- Cuerpo **1218** (19 huesos): 29 410 B almacenados, 84 560 B descomprimidos.
- Cuerpo **1220**: 29 342 B → 84 320 B.
- Cara **1534**: 12 468 B → 23 392 B.
- Pelo **3601**: 5 240 B → 28 448 B.
- Piel/cuerpo **6416**: 28 475 B → 47 392 B.
- Mano deformable **6279**: 15 439 B → 37 856 B.
- Estadio **8885** (crudo, 3 entradas de 3 en 3): 249 152 B.

Estructura del modelo base ya documentada en `PES-PSP/kitserver11/docs/` (rama
`PES2011PSP`): 168 modelos de cuerpo con esqueleto de 19 huesos, 155 en el rango
1218–1368 más sueltos; cuerpo estándar 1220 = 2350 vértices / 3189 triángulos; caras
1534+ (1 modelo + textura), pelo 3601+, montaje de cara/pelo en el hueso 16
(identidad; medido en el juego real el 2026-12-27, docs/ps2-jugadores.md). Puntos abiertos: nodo→hueso de dedos, raíz/6 int16 de animación,
botines, y qué cuerpo usa cada jugador.

## Referencias visuales del GE actual

- Captura base existente: `build/run/fb.ppm` (480x272, arranque/18xx vblancos; copia en
  `assets/reference/ge/ref_fb_20251225.ppm`).
- Procedimiento para nuevas referencias por escena con el binario de escritorio:
  `PES2011_SHOTS=N` guarda `build/run/shot-<vblank>.ppm`, y `tools/partido.sh` /
  `tools/editar.sh` generan recorridos de partido y edición contra PPSSPPHeadless.
- Fase 0 deja el inventario y la especificación `docs/p11m-formato.md`; las capturas de
  partido/menús por escena se congelan al empezar Fase 1/F2 (comparación A/B del motor).

## Estado de herramientas

- `tools/cpk.py`: soporte de CPK con ITOC (solo ID) además de TOC; extracción por ID
  (`--name 1218`) y por nombre. Probado con `0TEXT.cpk`.
- `tools/inventario_0text.py`: inventario con `--tsv` y `--resumen`, cabecera/`--help`,
  probado con `0TEXT.cpk`. No extrae ni modifica datos del juego.

# Fase 1 — Estadios del juego base a `.p11m` (2026-12-26)

Conversor inicial de estadios de PES 2011 PSP (`0TEXT.cpk`) a nuestro formato
`docs/p11m-formato.md`, sin runtime nuevo y con datos reales.

## Herramientas

- `tools/p11m.py`: lector/escritor/validador de `.p11m` (`info`, `validate`).
- `tools/estadio_a_p11m.py`: convierte una entrada (o los 52 estadios con `--todos`).
  Acepta `0TEXT.cpk` o `--bin`; `--strict` falla si queda texturas sin resolver.
  Probado con `0TEXT.cpk` real; `--bin` y CPK dan el mismo archivo byte a byte.

```sh
python3 tools/estadio_a_p11m.py assets/game/0TEXT.cpk 8885 assets/p11m/estadios/8885.p11m
python3 tools/p11m.py validate assets/p11m/estadios/8885.p11m
python3 tools/estadio_a_p11m.py assets/game/0TEXT.cpk --todos assets/p11m/estadios --resumen
```

## Contenedor de estadio PSP (medido)

Cada entrada de modelo (52: `8879..9035`; lista en `PES-PSP/kitserver11/docs/estadios/psp_resumen.csv`)
tiene 7 bloques (`00 06`):

| Bloque | Contenido |
|---:|---|
| 0 | Tabla de texturas base: cabecera `0x29857294`, +0x0C ID, +0x10 formato (bit 0x400 = 8 bits/256 colores; si no, 4 bits/16 colores), +0x14 ancho/alto u16, +0x40 paleta, +0x80 o +0x440 datos con swizzle 16×8 |
| 1 | Geometría: ranuras con modelo `03 00 FF FF`; cabecera +0x18 lista de IDs de textura (n en +0x38), +0x20 nº de trozos dibujables, +0x24 primer trozo, +0x2C tamaño declarado |
| 2, 3 | Datos (sin usar para geometría/textura estática) |
| 4, 5, 6 | 2 texturas cada uno: `0x2749` (256×64) y `0x274b` (64×64), tres variantes de cada ID (publicidad/ambiente) |

Trozo de geometría: +0x10 cuenta de índices/vértices de la lista (no fiar como nº de
vértices), +0x2C VERTEXTYPE, +0x34 índice dentro de la lista de texturas del modelo,
+0x40 flags crudos (vistos `0x6`, `0x1000006`, `0x3000006`, `0x4000006`). La lista de
GPU va desde +0xB0 hasta RET (`0x0B`); los vértices van detrás (el nº real sale del
espacio hasta los índices o el final del trozo, como en `psp_a_obj.py`).
VERTEXTYPE visto: `0x119e` y `0x559e` (UV u16, color RGBA8, posición float x3 al final,
pesos en `0x559e`); posición `/256`, ejes `(x, -y, z)`, UV `(raw-0x8000)/4096`.

## Texturas auxiliares fuera del modelo (medido)

Las búsquedas sobre todo `0TEXT.cpk` dan estas entradas que contienen texturas sueltas
referenciadas por los modelos:

- `8837`, `8838`: textura `0x2778` (256×64, 8 bits, público).
- `9038`, `9039`: texturas `0x2748` (128×128, 8 bits) y `0x2745` (128×128; 4 bits en
  9038 y 8 bits en 9039).

El conversor las carga por defecto (`--aux-entries 8837,8838,9038,9039`). Los IDs
repetidos (`0x2745`, `0x2749`, `0x2778`, etc.) se guardan como variantes en `TEX`; el
material usa la primera aparición (bloque 0/4/5/6 y luego auxiliar).

## Resultado con los 52 estadios

- **52/52 convertidos y validados**: 107,0 MB de `.p11m` en total; recuentos de
  vértices/triángulos por estadio coinciden con `PES-PSP/kitserver11/docs/estadios/psp_resumen.csv`
  (p. ej. 8885: 19 785 v / 15 404 t, 225 secciones, 36 materiales, 34 texturas,
  1 835 276 B).
- **49/52 sin texturas pendientes**. Quedan 3 estadios con piezas pequeñas sin textura:
  `8921` (ranura 14, trozo 48, ID `0x27d9`, 4 vértices), `9029` y `9032` (ranura 13,
  trozos 9/10, IDs `0x4266`/`0x4267`, 20 vértices cada uno). No aparecen en `0TEXT.cpk`
  tras buscar en todos los contenedores y bloques anidados; probables texturas
  generadas o de otro contenedor. Pendiente de Ghidra.
- Los flags crudos de trozo (`+0x40`) se conservan en `MATL.flags`; la correspondencia
  con mezcla/alpha test/cull no está descifrada (en `MATL.blend` queda 0 y se anota en
  `META`).
- Las tres variantes de `0x2749`/`0x274b` (bloques 4/5/6) y las de `0x2745`/`0x2778`
  se guardan; falta determinar en Ghidra cuál elige el juego (clima/hora/competición).

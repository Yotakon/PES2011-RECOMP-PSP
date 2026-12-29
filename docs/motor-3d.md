# Motor gráfico propio P11VK: hito 3D (26/12/2026)

**Nombre:** el motor propio de `runtime/render/` se llama **P11VK**. Decisión 2026-12-27: P11VK
sustituye a GE en el juego para caras, peinados y modelos PS2; GE deja de encargarse de ellos.

Motor 3D independiente del GE, escrito en Vulkan 1.1 y adaptado a nuestro formato
universal `.p11m` / packs `.p11p`. De momento **solo 3D rígido** (estadios y modelos sin
skin); la capa 2D/UI/vídeo, skinning/morphs/animación en el motor y la integración con el
estado del partido quedan para los siguientes pasos.

## Qué hay

- `runtime/render/render.c|h`: motor Vulkan 1.1 con carga dinámica del cargador
  (`PES11_VK_LIB`, por defecto `libvulkan.so`), target offscreen RGBA8+D24S8, pipelines
  de malla (opaco / alfa normal), textura, luz direccional opcional (en `.p11m` se usa
  `--light 0` porque el color viene horneado en los vértices) y lectura a píxeles/PPM.
  Incluye inicio de swapchain Android y de capa 2D (quads), aún sin integrar en el host.
- `runtime/render/asset.c|h`: lector `.p11m` v1 (GEOM/MATL/TEX) y de packs `.p11p` v1
  (entrada tipo 2, zlib opcional y CRC); llena el modelo en memoria. No lee formatos
  originales del juego. Probado que renderizar `base.p11p --entry 0x020022B5` da un PPM
  idéntico bit a bit al de `8885.p11m`.
- `runtime/render/model.h`: estructuras del lector C con los bloques que entiende hoy
  (GEOM/MATL/TEX) y los IDs reales del formato (1..10).
- `runtime/render/shaders/`: `mesh.vert|frag` (malla rígida) y `quad.vert|frag`
  (2D inicial); compilados a SPIR-V con `tools/spv2c_pairs.py` y CMake.
- `tools/render_test/main.c`: `render_test <modelo.p11m|pack.p11p> <salida.ppm>` con
  encuadre automático, cámara/luz y opciones
  (`--entry/--width/--height/--yaw/--pitch/--fov/--dist/--light/--quad/--frames/--no-readback`).
- `runtime/render/CMakeLists.txt`: objetivo `render_test` independiente del GE y del
  juego recompilado.

## Probado en local (Termux aarch64, lavapipe)

```sh
cmake -S runtime/render -B build/render -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build/render -j2
VK_ICD_FILENAMES=$PREFIX/share/vulkan/icd.d/lvp_icd.aarch64.json \
  ./build/render/render_test assets/stadiums/8885.p11m \
  assets/reference/render_8885.ppm --width 640 --height 480 --yaw 35 --pitch -25 \
  --dist 1.8 --light 0
```

Resultado: `render: llvmpipe (LLVM 21.1.8, 128 bits), Vulkan 1.4`; estadio 8885 cargado
con 19785 vértices, 15404 triángulos, 225 secciones agrupadas en 36 grupos/draw calls,
36 materiales y 34 texturas; PPM 640x480 generado (captura convertida en
`assets/reference/render_8885.png`). El estadio se ve completo desde arriba (geometría,
vallas y texturas); colores oscuros porque aún faltan flags de material/alpha/blend y
la iluminación horneada del GE.

## Verificación de cobertura de estadios (26/12/2026)

- **52/52 estadios** de `assets/stadiums/*.p11m` cargan y renderizan sin error con
  `render_test` en lavapipe (160x120, `--light 0`).
- Los recuentos del lector C (vértices, triángulos, secciones, materiales, texturas)
  coinciden con `tools/p11m.py` (`validate` + `parse_geom/matl/tex`) en los 52 archivos,
  sin discrepancias. Esto valida el lector C frente al formato; no sustituye la
  comparación visual contra el render real de PES 2011 (sigue pendiente, punto 1).

## Limpieza de código ajeno (26/12/2026)

Eliminado lo heredado de PES 6 que no corresponde a PES 2011 o no tenía datos que lo
sustentaran:

- **Rig vivo de PES 6:** `render_mesh_set_live_rig`/`get_bones`, nombres `t1_NN`/`t2_NN`,
  19 matrices de `0x089AFF10`, escala `/2048` y `rig_ok`.
- **Skinning/morphs/animación del motor:** carga de SKEL/MORPH/ANIM, UBO de 64 huesos,
  `render_mesh_set_morph`/`set_animation`/`set_bones`/`bone_count`, `--morph`/`--anim` de
  `render_test` y el skinning del shader. El formato `.p11m` sigue teniendo esos bloques
  (en `tools/p11m.py` y la especificación); su carga en el motor se implementará cuando
  haya modelos de PES 2011 reales con esos datos.
- **Filtro de categorías `cat`:** `render_mesh_load_cats` y `cat_bits` (variantes de
  cuerpo de PES 6); el formato GEOM actual no guarda ese campo.
- **Mezcla inventada de PES 6:** selectores `blend_a/blend_b/blend_eq` (tabla de 16
  variantes) y `uv_scale/uv_offset`/`atest` falsos; queda un único estado para `blend != 0`
  (alfa normal), marcado como supuesto pendiente.
- **`model.h` falso:** se sustituyen las estructuras renombradas de P6M (magic `"p11m "`,
  IDs de bloque y campos inexistentes, perfil SIMPLE/FULL, `neck_rgb`, `p11m_import_file`
  sin implementar) por las estructuras reales de GEOM/MATL/TEX del formato v1.

Tras la limpieza, `render_test` sobre `8885.p11m` y sobre `base.p11p --entry 0x020022B5`
produce el mismo PPM (`sha256 3fab2ad2...` a 320x240) que antes.

## Pendiente de verificar (deudas contra PES 2011)

Regla del proyecto: nada se implementa por aproximación, heurística ni invención. Lo
heredado o sin comprobar no se da por bueno hasta contrastarlo con PES 2011
(ULUS10553: binario, `0TEXT.cpk`, PPSSPP/recomp como oráculo).

1. **Semántica de render:** el motor compila y dibuja, pero no se ha comparado contra el
   render real de PES 2011 (captura PPSSPP/GE) ni validado sus convenciones.
2. **Lector `.p11m`:** procesa GEOM/MATL/TEX/SKEL/ANIM v2; ignora BOUNDS, META, LOD,
   MORPH y SHADER. Admite `vertex_format=0` (24 B), `1` (44 B skin) y `2` (32 B estático
   con normales), índices u16/u32 y topología triángulos. Desde 26/12/2026 sube la cadena
   completa de mips de TEX y muestrea trilineal. En un `.p11m` suelto ignora `entry_id`.
3. **Materiales:** `blend=0` opaco; `blend=1` se asume alfa normal (`SRC_ALPHA /
   ONE_MINUS_SRC_ALPHA / ADD`); en estadios PS2 el conversor pone `blend=1` si algun
   vertice tiene alfa VIF < 0x80. Alpha test y depth-write quedan desactivados; `cull`,
   `flags`, `shader` y `src_*` de MATL se leen pero no se aplican; se usa
   `textura × color RGBA real del vértice × color base`, sin iluminación de escena.
4. **Normales/luz:** vfmt 2 (estadios PS2) y vfmt 1 (cuerpos PS2) traen normales i16 y el
   cargador las usa; vfmt 0 (PSP) las deja a cero y usa `--light 0`. El color por vértice
   de estadios PS2 ya sale de la tabla VIF V4-8 indexada por V1-16 (x2); `--light` sigue
   siendo una luz direccional de prueba del motor, no la del GE; falta comparar el render
   contra PES 2011/GS para validar la composición final (`color_vértice × textura`).
5. **Geometría/culling/UV:** back-face culling desactivado (`VK_CULL_MODE_NONE`); winding,
   culling real y orientación/volteo de UV del GE de PES 2011 sin verificar. La cámara
   de `render_test` es dextrógira (`r0 x r1 = r2`, `det=+1` desde 26/12/2026); antes
   tenía `det=-1` y las texturas salían en espejo horizontal respecto al GS.
6. **Cámara de `render_test`:** encuadre automático de prueba; no es la cámara ni la
   proyección de PES 2011 (habrá que leer matrices reales del juego con direcciones y
   estructuras de PES 2011). En vista frontal (yaw 0, cámara en -Z) el kit de PES 2011
   PS2 sale legible (AON), coherente con el GS.
7. **Partes del motor sin ejercitar con datos de PES 2011:** swapchain Android
   (`render_engine_create_window/present`), capa 2D (`render_frame_2d/quads`, probada solo
   con quads sintéticos) y `render_frame_scene` con varias instancias.
8. **Pack `.p11p`:** se asume `id = 0x02000000 | ID_0TEXT` para estadios, `type=2` =
   modelo `.p11m`, `platform=0`, payload directo o zlib con `reserved` = tamaño
   descomprimido y CRC32; el lector C ignora duplicados/versiones raras y no hay lector C
   de texturas/2D ni de SKEL/MORPH/ANIM/LOD. `base.p11p` solo contiene los 52 estadios.
9. **Datos de estadios:** los 52 `.p11m` salen del conversor actual: flags crudos `+0x40`
   sin descifrar, variantes de textura `+0x2749/0x274b/0x2745/0x2778` usando la primera
   aparición, y texturas `0x27d9` (8921) y `0x4266/0x4267` (9029/9032) sin resolver. El
   BOUNDS global del `.p11m` no se usa todavía en el motor.
10. **Banderas/escudos:** la decodificación (CSM1 + alfa 7 bits ×2) se validó contra un
    volcado GE de PPSSPP en el selector de equipos (38/41 texturas 64×64 idénticas); los
    dos escudos licenciados que faltan (Arsenal/Chelsea) se atribuyen al option file/UI
    por indicación del usuario, sin verificar aún su entrada exacta. La conversión a
    recurso nativo de textura/UI dentro de `.p11p` está pendiente.
11. **Modelos no estadio:** cuerpos, caras, pelo, manos, balones, botines, árbitros y sus
    bloques SKEL/MORPH/ANIM/LOD no están convertidos ni cargados por el motor.


## Modelos de jugador y animaciones PS2 en el motor nativo (26/12/2026)

- `runtime/render/asset.c` lee ya `.p11m` con `GEOM vertex_format=1` (normales,
  joints, pesos), `SKEL` (19 huesos), `ANIM v2` (pistas PS2 originales), `TEX` vacío
  y archivos solo-animación. `render.c` recupera el UBO de huesos (64 mat4) y el
  skinning en GPU (`mesh.vert` con joints/pesos, weight normalizado); las mallas
  estáticas `vfmt 0` siguen igual (PPM de 8885 idéntico bit a bit).
- `ANIM v2` se interpreta en el runtime con la convención PS2 original (sin tocar los
  datos): fotograma de 164 B, raíz `q0*FLIP(0,0,1,0)`, posición `(x,-y,z)`, slerp
  entre fotogramas y `skin = world_anim * inv_bind` del `SKEL`.
- API nueva: `render_mesh_anim_count/name`, `render_mesh_load_animation`,
  `render_mesh_pose_animation`; `render_test` añade `--anim-file`, `--anim-track` y
  `--anim-time`.
- Probado en lavapipe: `assets/players_ps2/bodies/1187.p11m` en reposo (T-pose) y con
  `--anim-file assets/animations/body/124.p11m --anim-track 0 --anim-time 0`
  (pose de celebración, brazos arriba); captura en
  `assets/reference/render_ps2_body_1187_anim124.png`.


## Revisión de integridad de estadios y deudas del motor 3D (26/12/2026)

Auditoría con `p11m.py validate` sobre los assets actuales:

| Conjunto | Archivos | Inválidos | Vértices | Triángulos | Texturas | Tamaño | Mat. sin textura |
|---|---:|---:|---:|---:|---:|---:|---:|
| PSP `assets/stadiums/` | 52 | 0 | 1 132 006 | 854 643 | 1602 | 107,0 MB | 3 |
| PS2 `assets/stadiums_ps2/` | 101 | 0 | 1 568 908 | 918 829 | 3304 | 431,6 MB | 96 |

- **PSP:** 52/52 válidos; sin textura solo `0x4266/0x4267` (2 estadios) y `0x27d9` (1).
- **PS2:** 101/101 válidos; sin textura `0x2747` (88), `+0x2b03` (4), `+0x4266/0x4267`
  (4). Todos los vértices PS2 son blancos y `p11m` vfmt 0 no guarda normales (luz VU1
  pendiente). `MATL.flags` crudos: `0x6` x2768, `0x1000006` x392, `0x3000006` x168,
  `0x4000006` x144, `0x2000006` x117; `cull=1` en los 3589 materiales (no aplicado aún).
- **Motor:** (1) `asset.c` sube solo el **mip 0**; el sampler está en `maxLod=0`/sin
  mipmap (falta cadena de mips y filtrado). (2) `MATL`: solo se usa `blend==1` como
  alfa normal; `atest` está desactivado siempre, se ignoran `cull`, `shader`,
  `blend_a/b/eq` y `flags` reales; profundidad/escritura y orden de transparencias
  pendientes. (3) `vfmt 1`/`SKEL`/`ANIM v2` ya se leen, pero no hay LODs, culling por
  `BOUNDS`, ni niebla/clima. (4) Cámara/proyección son de prueba y no se leen matrices
  del juego; capa 2D/swapchain Android existe sin integrar en el host. (5) Faltan
  texturas de kit/piel PS2 y la asignación nodo/categoría→textura/UV. Nota
  2026-12-26: esa asignación y el montaje de cara/pelo (identidad en hueso 16,
  verificado contra GS 130952) ya están en `jugador_ps2_a_p11m.py` y
  `montar_jugador_ps2.py` (`assets/reference/previa_rooney_1232_armado.png`).

## Fase de motor: normales estáticas y mips completos (26/12/2026)

- **GEOM vfmt 2:** `runtime/render/asset.c` y `model.h` leen `vertex_format=2`
  (`<3f4h2f4B`, 32 B) con normales i16x4 /32767, además de vfmt 0 (sin normales) y
  vfmt 1 (skin). Los estadios PS2 convertidos con `tools/estadio_ps2_a_p11m.py` ya
  llevan normales VIF; los `.p11m` vfmt 0 antiguos siguen cargando igual.
- **Mips completos:** `p11m_tex` guarda todos los niveles de `TEX` (`nmips` cadenas
  RGBA8); `render.c` crea la imagen Vulkan con `mipLevels=nmips`, sube todos los niveles
  con `VkBufferImageCopy` por nivel (barrera sobre la cadena completa) y muestrea con
  `mipmapMode=LINEAR`, `minLod=0`, `maxLod=16`; antes solo se subía el mip 0 y
  `maxLod=0`.
- **Prueba lavapipe:** `8885.p11m` (PSP vfmt 0) y `8914.p11m` PS2 vfmt 0 cargan y
  renderizan (640×480, 36/27 draw calls); `8914` convertido a vfmt 2 con `--light 0`
  produce un PPM idéntico bit a bit al vfmt 0 (sha256 de píxeles `25828dea3ff8`), y con
  `--light 1` cambia la iluminación (69 459 bytes de diferencia) usando las normales.
  La cadena de mips cambia el resultado respecto a la captura anterior de solo mip 0.
- **Sigue pendiente:** luz/color VU1 de PES 2011 (no confundir con `--light` de prueba),
  flags crudos `+0x40` de MATL, alpha test/cull/blend reales, LOD/BOUNDS, cámara real,
  2D/swapchain en el host, texturas PS2 ausentes y bloques auxiliares de estadios.

## Fase de motor: color por vertice y alfa de estadios PS2 (26/12/2026)

- Los estadios PS2 ya no salen blancos: `tools/estadio_ps2_a_p11m.py` escribe el RGBA8
  por vertice del VIF (tabla V4-8 indexada por V1-16, canales x2) en `GEOM vfmt 2`, y
  marca `MATL.blend=1` en los trozos con alfa PS2 < 0x80. El motor ya usaba `v_col` en
  `mesh.vert`/`mesh.frag` y la pipeline `blend=1` (SRC_ALPHA/ONE_MINUS_SRC_ALPHA), por lo
  que las sombras/decales y capas translucidas se mezclan; el resto sigue opaco.
- Prueba lavapipe con 8914 convertido: 35 materiales/grupos (antes 27), 27 texturas,
  17 004 vertices, 10 893 triangulos; PPM 640x480 con luminancia media 31,5 frente a
  32,06 del render blanco anterior (sha256 de pixeles `30d042aaad76`). 8923 y 9814
  convierten con `verificado=True` y `p11m validate` VALIDO (9814 conserva normales
  `(0,0,0)` reales).
- `--vif` actualizado: los paquetes incluyen `color_idx=447`, `luz=299` y
  `aux32_TODO_VERIFICAR=299` en 8914; V3-32/V3-16/V2-16/V4-16 no cambian.
- Sigue pendiente: flags `+0x40` (solo se conoce el byte de categoria), alpha test y
  cull reales, LOD/BOUNDS, camara del juego, texturas ausentes y bloques auxiliares.

## Materiales de jugador según el GS (26/12/2026)

- **Dump GS 130952 (vista cercana, PCSX2):** ejemplo único = jugador de LOD 0
  (cuerpo 1232, Rooney, grupos g138–g156: cuerpo, cara g150/g151/g152, manos
  g153/g155, pelo g156). Todos sus draws usan `prim=0x7C` (tira indexada),
  `TME=1`, `TCC=1`, `ABE=1`, filtro linear,
  `TEST ate=1 atst=GREATER aref=0 afail=KEEP zte=1 ztst=GEQUAL` y
  `ALPHA=0x44` (`src-over`: `(Cs-Cd)*As/128+Cd`). `TFX` es 0 (modulate, alfa de
  vértice 0x80) o 3 (decal, alfa de textura; los vértices llevan alfa 0).
- **Implementado:** `jugador_ps2_a_p11m.py` y `cara_pelo_ps2_a_p11m.py` escriben
  `blend=1` y `atest_ref=1` (descarta alfa 0) en esos materiales; `render.c`
  activa la prueba de alpha de `mesh.frag` cuando `atest_ref != 0`. `cull=1` de
  los conversores no lo aplica el motor ni se deduce del GS (el GS no hace culling).
- **Pruebas:** `1187` con kit 6685 y piel 6, `1501` y `3568` regenerados y
  verificados; PPM 320×240 de `1187` cambia en 19 bytes al activar la mezcla
  (antes opaco) y `8885` sigue idéntico bit a bit. `assets/players_ps2/`
  regenerado completo.


## Nombre y responsabilidad (2026-12-27)

- El motor gráfico propio de `runtime/render/` se llama **P11VK**.
- P11VK sustituye a GE en el juego para **caras, peinados y modelos PS2**; GE no debe dibujar esas piezas.
- Estado: P11VK ya carga `.p11m` (vfmt 0/1/2, SKEL, ANIM v2, TEX/mips), hace skinning en GPU y renderiza cuerpos y animaciones en `render_test`; faltan el montaje en runtime de caras/pelo sobre el hueso 16, la integración en el host/juego y la retirada de esos draws de GE.

## Montaje de caras y pelo medido en el juego real (2026-12-27)

- **Volcado GE del juego headless:** `runtime/common/ge.c` admite
  `PES11_GE_DUMP=archivo` (`PES11_GE_DUMP_AT`, `PES11_GE_DUMP_N`,
  `PES11_GE_DUMP_TEX=dir`) y `tools/ge_drawdump.py` lo lee/exporta. En los
  vblancos 15000 y 21000 (4 + 6 jugadores) la matriz de mundo de cada cara es
  idéntica a la matriz de hueso de la cabeza que usa el cuerpo, y pelo, ojos y
  piel de cabeza comparten la misma matriz: el montaje es **identidad** en el
  espacio local del hueso 16 con las mallas PS2 en `/16` (escala 1, offset 0).
- **Assets corregidos:** los `.p11m` de `assets/players_ps2/faces/` y `hair/`
  estaban generados con el conversor viejo `/32` (mitad de tamaño, 1954 medía
  47,16 u); regenerados los 3 281 con el conversor `/16` (1954 = 94,31 u, pelo
  4021 = 91,38 u). Proporción cara/cuerpo 13,7 % frente a 13,5 % del GS 130952 y
  del juego real. Detalle en `docs/ps2-jugadores.md`.
- **Previa y encuadre:** `render_test` añade `--centro x,y,z` y `--radio R`;
  `tools/previa_jugador_p11vk.py` (con `--sin-textura` / `--verde-piezas` / `--perfil-cercano` para diagnóstico; `--cara/--pelo` opcionales para cuerpo solo) genera la hoja de contactos P11VK
  (`assets/reference/previa_rooney_1232_p11vk_cara_pelo.png`, 6 paneles con
  cabeza). Pendiente de asignar a las secciones de piel de la cara (nodos
  `0x66/0x76/0x73/0x67`) la textura global de piel que usa el juego.

## Fisica de camiseta y pantaloneta en P11VK (2026-12-27)

Proceso completo y forma canonica del modelo de jugador (fuentes, conversion,
montaje, piezas, caja y proporciones): `docs/modelo-jugador-proceso.md`.

- **Port de PES 6:** `runtime/render/cloth.c|h` implementa en P11VK la misma fisica que
  `PES6-RECOMP-PSP/runtime/common/p6mcloth.c` (docs/86): subdivision por punto medio
  de camiseta/pantaloneta, muelle 1.7 Hz, amortiguacion 0.11, alcance 14 cm, inercia
  0.55, subpasos 120 Hz, asentado 60 pasos, umbral de quietud 1 mm, corte tras 6
  vblancos, teletransporte 1 m, aire solo de la velocidad del jugador, aleteo y
  gravedad; colision por triangulos con la piel del cuerpo (rejilla 4096 celdas de 32 u,
  margen 0.75 u, 4 iteraciones de aristas).
- **Adaptacion a PES 2011 PS2 / P11VK:** se subdivide y simula el kit `0x68 cat 0`
  (cuerpo 1193: nodo `0x0 cat 0`, `y max > 150` para descartar el trozo de pie); las
  componentes conexas se separan por altura media como en PES 6 (camiseta > 430,
  pantaloneta 150..430). La camiseta de PES 2011 es la recogida (perfil `loose=0` de
  PES 6): `wt = clip((600-y)/130)*clip((y-445)/45)*clip((545-y)/50)`; pantaloneta
  `wt = clip((top-25-y)/(top-25-bot))`. Mangas y cuello quedan rigidos a los huesos
  (como las mangas `wt=0` de PES 6); el inner `0x65 c54/c55` sigue rigido a los brazos.
  El mundo de P11VK es Y arriba (`up=(0,1,0)`, gravedad hacia -Y), al reves que el
  espacio GE de PES 6. Normales p11m hacia fuera y con el mismo sentido que el winding
  (medido en los 73 cuerpos: 692/692 triangulos `dot(cross,nsum)>0` y radial positivo),
  por eso el signo de colision es `+1` cuando `dot>0`. Pesos `u16/4096` normalizados en
  el punto medio y en `skin` como en PES 6.
- **Integracion:** encendida por defecto (`PES11_NO_CLOTH=1` o `render_test --no-cloth`
  la apaga; `PES11_CLOTH=0` tambien). `mesh_from_model` subdivide en memoria (nunca en
  los assets) y construye la tela al cargar un cuerpo vfmt 1;
  `render_mesh_cloth_step(m, vblank)` avanza la
  simulacion con las matrices de piel actuales (las de `render_mesh_pose_animation`) y
  escribe `pos = reposo + off` en el buffer de vertices mapeado antes del skinning del
  shader (camino CPU, equivalente al de PES 6). API en `render.h`
  (`render_mesh_has_cloth/cloth_step/cloth_nodes/cloth_q/cloth_wt/cloth_unit`);
  `PES11_CLOTH_LOG=1` escribe por paso el maximo y el exceso sobre el tope blando.
  `render_test` añade `--anim-frames N`, `--anim-dt S` y `--no-cloth` (por defecto la tela
  va encendida; `--cloth` la fuerza).
- **Rendimiento (2026-12-27):** la pose se copia una vez por paso desde la memoria
  mapeada de Vulkan a memoria normal (antes se leia en cada `skin`: `prep` 1,85→0,09 ms,
  `coll` 2,7→0,23 ms) y los pesos validos van compactados (`sb/sw/wsum/sn`, mismo orden y
  sumas float; atajo exacto de un hueso con peso 4096). El asentado de 60 pasos se hace
  al construir la malla en postura de reposo, no en el primer cuadro (el maximo del paso
  baja de 45,9 a 2,17 ms). Total del paso 1,67 ms/cuadro (de ellos 1,3 ms en los 2
  subpasos, 0,8–0,9 ms en las 4 iteraciones de aristas). `tools/bench_cuerpos_p11vk.py`
  mide los 73 cuerpos (+ manos/guantes) en headless: 77/77, 2,308 ms/cuadro de media,
  peor cuadro estable 3,774 ms con tela; sin tela 0,597 ms de media y 3,492 ms de peor.
  `render_test` informa del `peor` (excluye el primer cuadro, que compila pipelines).
  `PES11_CLOTH_TIME=1` imprime preparacion/colision/subpaso/unskin. `PES11_FRAME_LOG=1`
  en el host sin ventana registra ms, CPU del proceso, `ge_cpu` y `ge_wait` por cuadro.
- **Pruebas:** 73/73 cuerpos de `assets/body` cargan y simulan con tela. `1232` + anim
  `124`: 458 nodos, 3472 v/2975 t tras subdividir y 1152 v/692 tri de colision; 120
  cuadros: max 5,62 cm, 0 NaN, exceso max sobre `14 cm * peso` 3,33 cm. Sin pre-asentado
  (misma matematica de `skin`), el PPM 320x240 anim 124 t=0,5 de 1 cuadro es identico byte
  a byte al anterior (`sha256 4570f918…`); con pre-asentado en reposo, a 120 cuadros
  difiere en 168/76 800 pixeles (max 19/255) respecto a asentar en la pose del primer
  cuadro. Previa: `assets/reference/previa_tela_p11vk_1232.png` (tela a 1/30/60/90/120 y
  sin tela 120). **Pendiente:** camino GPU (compute) como el `cloth.comp` de PES 6,
  paralelizar/copiar mejor y integracion en el host con la pose viva del juego.

## Montaje en runtime de caras y pelo en P11VK (2026-12-27)

- `runtime/render` (P11VK) añade `render_mesh_load_mounted` y `render_mount`: carga el cuerpo
  `vfmt 1` con `SKEL` y monta piezas `vfmt 2` (cara, pelo) en un hueso usando la misma
  transformación que `tools/montar_jugador_ps2.py` (`local = scale*v + offset`,
  `mundo_bind = W(hueso) * local`, peso total en el hueso, normales cuantizadas a i16) y
  fusiona geometría, secciones, materiales y texturas antes de subir la malla.
- `tools/render_test` añade `--cara`, `--pelo`, `--hueso` (16), `--escala` (1) y `--offset`
  (`0,0,0`) para cargar el jugador montado directamente en P11VK (identidad en el hueso,
  medida en el juego real).
- Prueba lavapipe (320x240, yaw 35, pitch -20, `--light 0`, animación 124 pista 0 t=0,5 s):
  `assets/body/1232.p11m` + `assets/players_ps2/faces/1954.p11m` +
  `assets/players_ps2/hair/4021.p11m` da 2993 v, 2505 t, 46 mats, 6 tex, 27 draw calls y un
  PPM **idéntico byte a byte** al del mismo montaje hecho offline con
  `montar_jugador_ps2.py` (`1232_armado.p11m`).
- Pendiente para sustituir a GE en el juego: integrar P11VK en el host y retirar de GE los
  draws de caras, peinados y modelos (asignando entidad/jugador, huesos y animación del juego
  a las instancias de P11VK).

## Fases para sustituir el GE (2026-12-27)

| Fase | Contenido | Estado |
|---|---|---|
| 0 | Capa 2D del juego rasterizada en vivo por P11VK | hecha |
| 1 | 3D del juego (misma geometría PSP) rasterizado en vivo por P11VK | hecha en PC; falta dispositivo |
| 2 | Jugadores PS2 (cuerpo, cara, pelo) en vivo: pose, huesos y cámara del partido; quitar sus dibujos PSP | en curso: cuerpo, cuellos y guante de portero en PC (opcional) |
| 3 | Animación y física de ropa en el partido | en curso: tela en partido en PC (`PES11_TELA=1`); animaciones de PS2 no se incluyen |
| 4 | Estadios PS2: cámara, transparencias y recorte, iluminación, texturas que faltan | pendiente |
| 5 | Ambiente: sombras, lluvia, nieve y pasto | pendiente |
| 6 | Retirar el GE: lectura de listas, texturas, estado fijo y borrados | pendiente |

### Fase 1

- Shaders `runtime/render/shaders/p3d.vert`, `p3d.frag`, `p3d_pull.vert` sobre el dispositivo y target
  de `ge_vk.c` (variante `PROG_P11VK3D`). Misma matemática que los del GE, por paridad de píxel.
- El GE sigue interpretando las listas, gestionando texturas y estado y haciendo los borrados.
- `PES11_P11VK_3D=0` devuelve el 3D al GE.

### Fase 2: emparejamiento de caras y pelos PSP y PS2 (2026-12-28)

La entrada N de `0TEXT.cpk` (PSP) es la entrada N-33 de `0_text.afs` (PS2): caras PSP 1534-3100
(1567/1567) y pelos PSP 3601-5200 (1600/1600) contienen todas las posiciones del modelo PS2.
Comprobación: `tools/verificar_mapa_caras.py`. Pendiente: reconocer cada dibujo en el juego,
sustituirlo por el modelo PS2 con su misma matriz de cabeza y decidir cómo llegan los modelos al
dispositivo (no están en el APK).

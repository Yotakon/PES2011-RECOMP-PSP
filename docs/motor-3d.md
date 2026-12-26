# Motor gráfico propio: hito 3D (26/12/2026)

Portado a PES 2011 el motor 3D independiente de PES 6 (`PES6-RECOMP-PSP/runtime/render`),
adaptado a nuestro formato universal `.p11m`. De momento **solo 3D** (estadios y modelos
rígidos); la capa 2D/UI/vídeo, skinning/morphs/animación en el motor y la integración con
el estado del partido quedan para los siguientes pasos.

## Qué hay

- `runtime/render/render.c|h`: motor Vulkan 1.1 con carga dinámica del cargador
  (`PES11_VK_LIB`, por defecto `libvulkan.so`), target offscreen RGBA8+D24S8, pipelines
  de malla con caché por estado de mezcla, textura, luz direccional (en p11m se usa
  `--light 0` porque el color viene horneado en los vértices), alpha test y lectura a
  píxeles/PPM; incluye el inicio de swapchain Android y de la capa 2D (quads) heredados
  de PES 6, sin integrar aún en el host.
- `runtime/render/asset.c|h`: lector `.p11m` v1 (GEOM/MATL/TEX) y de packs `.p11p` v1
  (entrada tipo 2, zlib opcional y CRC); llena el modelo en memoria para el motor. No
  lee formatos originales del juego. Probado que renderizar `base.p11p --entry
  0x020022B5` da un PPM idéntico bit a bit al de `8885.p11m`. `model.h` conserva las
  estructuras comunes del motor (portadas de P6M, renombradas a p11m).
- `runtime/render/shaders/`: `mesh.vert|frag` (malla) y `quad.vert|frag` (2D inicial);
  compilados a SPIR-V con `tools/spv2c_pairs.py` y CMake.
- `tools/render_test/main.c`: `render_test <modelo.p11m> <salida.ppm>` con encuadre
  automático, cámara/luz y opciones (`--width/--height/--yaw/--pitch/--fov/--dist/--light`).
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

## Pendiente de este hito

- Mips del `.p11m` (el cargador usa solo el nivel 0), culling/alpha/blend reales de
  `MATL.flags`, orden de transparencias y LODs/bounds.
- Integrar el motor en los hosts Android/escritorio con swapchain y en el bucle del juego.
- Skinning, morphs y animación en el motor; después 2D/UI/vídeo y retirada de GE.

## Supuestos heredados de PES 6 (NO son verdad establecida; prohibido usarlos como base)

Regla del proyecto: nada se implementa por aproximación, heurística o invención. Esta lista
son deudas de verificación: cada punto se contrasta con PES 2011 (binario/datos/PPSSPP o
Ghidra) antes de darlo por bueno; lo que no se pueda verificar no se implementa.

1. **El motor asume que PES 6 y PES 2011 comparten semántica de render Vulkan:** se copió
   `runtime/render` de PES 6 y solo se cambió el cargador a `.p11m`. Compila y dibuja el
   estadio 8885, pero no se ha comparado todavía contra el render real de PES 2011
   (PPSSPP/recomp) ni se han validado sus convenciones.
2. **Lector `.p11m`:** solo procesa `GEOM`/`MATL`/`TEX`; ignora `BOUNDS`, `META`, `LOD`,
   `SKEL`, `MORPH`, `ANIM`. Solo admite `vertex_format=0`/`stride=24` (pos f32x3, uv f32x2,
   rgba8), índices u16/u32 y topología triángulos. Usa solo el **mip 0** de cada textura
   (los mips del bloque `TEX` se leen para avanzar pero no se suben a la GPU). En un `.p11m`
   suelto ignora `entry_id`.
3. **Materiales:** `blend=0` -> opaco; `blend=1` -> se asume `SRC_ALPHA /
   ONE_MINUS_SRC_ALPHA / ADD`. `atest` queda desactivado siempre (aunque `atest_ref` no sea
   0), `cull` y `flags` crudos de `MATL` no se aplican, y `shader` se ignora. Se asume que
   shader 0 = textura × color de vértice × color base, sin iluminación de la escena.
4. **Normales/luz:** los vértices `.p11m` no traen normales; el cargador rellena normales
   cero y `render_test` usa `--light 0` por defecto, con lo que el shader heredado de PES 6
   queda sin iluminación direccional. No se ha comprobado que la luz/color horneado del GE
   de PES 2011 coincida con `color_vértice × textura`.
5. **Geometría/culling/UV:** no se aplica back-face culling (`VK_CULL_MODE_NONE` heredado),
   por lo que el winding y el culling reales de PES 2011 no están probados; las UV se
   usan tal cual las dejó el conversor (sin verificar orientación/volteo contra el GE).
6. **Cámara de `render_test`:** encuadre automático por caja envolvente (`--yaw/--pitch/
   --fov/--dist`) es solo de prueba; no es la cámara ni la proyección de PES 2011 (habrá
   que leer las matrices reales del juego como en el puente de PES 6, pero con las
   direcciones y estructuras de PES 2011).
7. **Partes no probadas del motor heredado:** swapchain Android (`render_engine_create_window/present`),
   capa 2D (`render_frame_2d/quads`), skinning/morphs/animación del motor (`render_mesh_set_*`)
   y `render_frame_scene` con instancias no se han ejercitado con datos de PES 2011.
8. **Pack `.p11p`:** se asume `id = 0x02000000 | ID_0TEXT` para estadios, `type=2` = modelo
   `.p11m`, `platform=0`, payload directo o zlib con `reserved` = tamaño descomprimido y
   CRC32; el lector C ignora duplicados/versiones raras y no hay aún lector C de texturas/2D
   ni de `SKEL/MORPH/ANIM/LOD`. El pack `base.p11p` solo contiene los 52 estadios.
9. **Datos de estadios:** los 52 `.p11m` salen del conversor actual: flags crudos `+0x40`
   sin descifrar (quedan como `MATL.flags`, no afectan el render), variantes de textura
   `+0x2749/0x274b/0x2745/0x2778` usando la primera aparición, y texturas `0x27d9`
   (8921) y `0x4266/0x4267` (9029/9032) sin resolver. El `BOUNDS` global del `.p11m` no se
   usa todavía en el motor.
10. **Banderas/escudos:** la decodificación (CSM1 + alfa 7 bits ×2) se validó contra un
    volcado GE de PPSSPP en el selector de equipos (38/41 texturas 64×64 idénticas); los
    dos escudos licenciados que faltan (Arsenal/Chelsea) se atribuyen al option file/UI
    por indicación del usuario, sin verificar aún su entrada exacta. La extracción a PNG
    y la conversión a un formato nativo de textura/UI dentro de `.p11p` está pendiente.

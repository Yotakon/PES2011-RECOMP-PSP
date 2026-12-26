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

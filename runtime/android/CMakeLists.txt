cmake_minimum_required(VERSION 3.22)
project(pes2011 C CXX)
set(PD "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/pspdecrypt")
set(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(GEN "${ROOT}/build/gen")
set(GEN_OVL "${ROOT}/build/gen_ovl")
if(NOT EXISTS "${GEN}/pes2011_funcs.c" OR NOT EXISTS "${GEN_OVL}/overlays_registry.c")
    message(FATAL_ERROR "falta el código recompilado: tools/gen.sh")
endif()
# Las mismas opciones que el port de PES 2011 para el código recompilado: -O2, y -fwrapv y
# -fno-strict-aliasing para que el compilador no explote un UB que en MIPS no existe.
add_compile_options(-w -O2 -foptimize-sibling-calls -fwrapv -fno-strict-aliasing)
# PSP_MEM_FAST: RAM/VRAM como una sola reserva mmap y accesos en línea; toolkit y runtime deben coincidir.
add_compile_definitions(PSP_MEM_FAST)
add_subdirectory("${ROOT}/third_party/psprecomp" psprecomp EXCLUDE_FROM_ALL)
file(GLOB OVL CONFIGURE_DEPENDS "${GEN_OVL}/ovl_*_funcs_part*.c")
set(GLUE "${ANDROID_NDK}/sources/android/native_app_glue")
add_library(pes2011 SHARED main.c ${GLUE}/android_native_app_glue.c
    ${ROOT}/runtime/common/boot.c ${ROOT}/runtime/common/ge.c
    ${ROOT}/runtime/common/mpeg.c ${ROOT}/runtime/common/h264.c ${ROOT}/runtime/common/at3.c
    ${ROOT}/runtime/common/audio.c ${ROOT}/runtime/common/atrac.c ${ROOT}/runtime/common/camera.c
    ${ROOT}/runtime/common/mode60.c
    ${ROOT}/runtime/common/highlod.c
    ${ROOT}/runtime/common/ps2pad.c
    ${ROOT}/runtime/common/net.c
    ${ROOT}/runtime/common/iso_eboot.c ${ROOT}/runtime/common/savemenu.c ${ROOT}/runtime/common/osk.c
    ${PD}/PrxDecrypter.cpp ${PD}/pspdecrypt_shim.cpp ${PD}/libkirk/kirk_engine.c ${PD}/libkirk/AES.c
    ${PD}/libkirk/SHA1.c ${PD}/libkirk/bn.c ${PD}/libkirk/ec.c
    ${ROOT}/runtime/desktop/overlays.c
    ${GEN}/pes2011_funcs.c ${GEN}/pes2011_imports.c ${GEN_OVL}/overlays_registry.c ${OVL})
target_include_directories(pes2011 PRIVATE ${ROOT}/runtime/common ${ROOT}/runtime/desktop ${GEN} ${GEN_OVL} ${GLUE})
set_target_properties(pes2011 PROPERTIES CXX_STANDARD 17)
# El EBOOT.elf que sale de la ISO de ULUS10553 (tamaño y FNV-1a 64): debe ser el que se recompiló.
set_source_files_properties(${ROOT}/runtime/common/iso_eboot.c PROPERTIES COMPILE_DEFINITIONS
    "PES11_EBOOT_SIZE=3146744;PES11_EBOOT_FNV=0xD4E8EE4A5FD4F877ull")
target_compile_definitions(pes2011 PRIVATE PES11_USE_VK=1)
# GE en Vulkan: shaders -> SPIR-V -> cabecera C
file(GLOB GLSLC_DIRS LIST_DIRECTORIES true "${ANDROID_NDK}/shader-tools/*")
find_program(GLSLC glslc HINTS ${GLSLC_DIRS} NO_CMAKE_FIND_ROOT_PATH REQUIRED)
set(SH "${ROOT}/runtime/common/shaders")
set(SPV "${CMAKE_CURRENT_BINARY_DIR}/spv")
file(MAKE_DIRECTORY "${SPV}")
add_custom_command(OUTPUT "${SPV}/ge_vk_spv.h"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${SH}/ge.vert" -o "${SPV}/ge.vert.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${SH}/ge.frag" -o "${SPV}/ge.frag.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${SH}/ov.vert" -o "${SPV}/ov.vert.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${SH}/ov.frag" -o "${SPV}/ov.frag.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${SH}/ge_pull.vert" -o "${SPV}/ge_pull.vert.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${SH}/ge_tex.comp" -o "${SPV}/ge_tex.comp.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${SH}/tela.comp" -o "${SPV}/tela.comp.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${ROOT}/runtime/render/shaders/ui2d.vert" -o "${SPV}/ui2d.vert.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${ROOT}/runtime/render/shaders/ui2d.frag" -o "${SPV}/ui2d.frag.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${ROOT}/runtime/render/shaders/ui2d_pull.vert" -o "${SPV}/ui2d_pull.vert.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${ROOT}/runtime/render/shaders/p3d.vert" -o "${SPV}/p3d.vert.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${ROOT}/runtime/render/shaders/p3d.frag" -o "${SPV}/p3d.frag.spv"
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O "${ROOT}/runtime/render/shaders/p3d_pull.vert" -o "${SPV}/p3d_pull.vert.spv"
    COMMAND python3 "${ROOT}/tools/spv2c.py" "${SPV}/ge.vert.spv" "${SPV}/ge.frag.spv"
            "${SPV}/ov.vert.spv" "${SPV}/ov.frag.spv" "${SPV}/ge_pull.vert.spv" "${SPV}/ge_tex.comp.spv"
            "${SPV}/ui2d.vert.spv" "${SPV}/ui2d.frag.spv" "${SPV}/ui2d_pull.vert.spv"
            "${SPV}/p3d.vert.spv" "${SPV}/p3d.frag.spv" "${SPV}/p3d_pull.vert.spv" "${SPV}/tela.comp.spv" "${SPV}/ge_vk_spv.h"
    DEPENDS "${ROOT}/runtime/render/shaders/p3d.vert" "${ROOT}/runtime/render/shaders/p3d.frag" "${ROOT}/runtime/render/shaders/p3d_pull.vert" "${ROOT}/runtime/render/shaders/ui2d.vert" "${ROOT}/runtime/render/shaders/ui2d.frag" "${ROOT}/runtime/render/shaders/ui2d_pull.vert" "${SH}/ge.vert" "${SH}/ge.frag" "${SH}/ov.vert" "${SH}/ov.frag" "${SH}/ge_pull.vert" "${SH}/ge_tex.comp" "${SH}/tela.comp" "${ROOT}/tools/spv2c.py")
add_custom_target(ge_shaders DEPENDS "${SPV}/ge_vk_spv.h")
add_dependencies(pes2011 ge_shaders)
target_include_directories(pes2011 PRIVATE "${SPV}")
target_link_libraries(pes2011 PRIVATE psprecomp android aaudio log dl m z)
target_link_options(pes2011 PRIVATE -u ANativeActivity_onCreate -Wl,-Bsymbolic)

# Videos: FFmpeg estático (tools/android_ffmpeg.sh). Es obligatorio: sin él salen en negro.
set(FFMPEG "${ROOT}/build/ffmpeg-${ANDROID_ABI}")
if(NOT EXISTS "${FFMPEG}/lib/libavcodec.a")
    message(FATAL_ERROR "falta ${FFMPEG}: ejecuta tools/android_ffmpeg.sh")
endif()
target_include_directories(pes2011 PRIVATE "${FFMPEG}/include")
target_compile_definitions(pes2011 PRIVATE PES11_HAVE_FFMPEG=1)
target_link_libraries(pes2011 PRIVATE "${FFMPEG}/lib/libavcodec.a" "${FFMPEG}/lib/libswscale.a" "${FFMPEG}/lib/libavutil.a")
# El ensamblador AArch64 de FFmpeg enlaza en una biblioteca compartida solo con símbolos locales.
target_link_options(pes2011 PRIVATE -Wl,-Bsymbolic)

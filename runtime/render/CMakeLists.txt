# PES11PORT — motor gráfico propio (hito 3D, p11m + Vulkan 1.1).
cmake_minimum_required(VERSION 3.16)
project(pes11_render C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(PES11_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")

find_program(GLSLC glslc)
if(GLSLC)
    set(SPV_COMPILE "${GLSLC}" -O)
else()
    find_program(GLSLANG_VALIDATOR glslangValidator)
    if(NOT GLSLANG_VALIDATOR)
        message(FATAL_ERROR "render: neither glslc nor glslangValidator found")
    endif()
    set(SPV_COMPILE "${GLSLANG_VALIDATOR}" -V)
endif()
set(SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/spv")
file(MAKE_DIRECTORY "${SPV_DIR}")
add_custom_command(OUTPUT "${SPV_DIR}/render_spv.h"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh.vert" -o "${SPV_DIR}/mesh.vert.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh.frag" -o "${SPV_DIR}/mesh.frag.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.vert" -o "${SPV_DIR}/quad.vert.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.frag" -o "${SPV_DIR}/quad.frag.spv"
    COMMAND python3 "${PES11_ROOT}/tools/spv2c_pairs.py" --out "${SPV_DIR}/render_spv.h"
            render_mesh_vert_spv=${SPV_DIR}/mesh.vert.spv
            render_mesh_frag_spv=${SPV_DIR}/mesh.frag.spv
            render_quad_vert_spv=${SPV_DIR}/quad.vert.spv
            render_quad_frag_spv=${SPV_DIR}/quad.frag.spv
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.frag"
            "${PES11_ROOT}/tools/spv2c_pairs.py"
    COMMENT "render shaders -> SPIR-V")
add_custom_target(render_shaders DEPENDS "${SPV_DIR}/render_spv.h")

add_executable(render_test
    "${PES11_ROOT}/tools/render_test/main.c"
    render.c
    cloth.c
    asset.c
)
add_dependencies(render_test render_shaders)
target_include_directories(render_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${SPV_DIR}")
target_compile_options(render_test PRIVATE -O2 -Wall -Wextra)
target_link_libraries(render_test PRIVATE dl m z)

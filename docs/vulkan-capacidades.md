# Capacidades Vulkan del dispositivo

Consulta reproducible con `tools/vk_caps.c`:

```sh
clang -I$PREFIX/include tools/vk_caps.c -ldl -o vk_caps
PES11_VK_LIB=/system/lib64/libvulkan.so ./vk_caps
```

Resultado en el dispositivo de esta sesión (Retroid Pocket 5, Snapdragon 865): **Adreno (TM) 650**,
driver `0x802EA000`, API física **Vulkan 1.1**, cola gráfica/compute única (`flags=0x93, n=3`),
`maxPushConstantsSize=128`, `maxUniformBufferRange=65536`, `maxStorageBufferRange=134217728`
(128 MiB), 95 extensiones de dispositivo. El cargador soporta API 1.3, pero el dispositivo declara
1.1; no se pueden activar características del núcleo 1.2/1.3, solo las que ofrecen sus extensiones.

## Extensiones posteriores a 1.1 presentes

- **Descriptor/estado dinámico**: `VK_EXT_descriptor_indexing`,
  `VK_EXT_extended_dynamic_state`, `VK_EXT_vertex_input_dynamic_state`,
  `VK_KHR_push_descriptor`, `VK_EXT_private_data`.
- **Sincronización**: `VK_KHR_timeline_semaphore`, `VK_KHR_synchronization2`,
  `VK_KHR_draw_indirect_count`, `VK_KHR_copy_commands2`.
- **Memoria/descriptores**: `VK_KHR_buffer_device_address`, `VK_EXT_scalar_block_layout`,
  `VK_KHR_uniform_buffer_standard_layout`, `VK_KHR_bind_memory2`, `VK_EXT_host_query_reset`.
- **Render**: `VK_KHR_create_renderpass2`, `VK_KHR_depth_stencil_resolve`,
  `VK_KHR_separate_depth_stencil_layouts`, `VK_KHR_imageless_framebuffer`,
  `VK_KHR_sampler_mirror_clamp_to_edge`, `VK_EXT_custom_border_color`,
  `VK_EXT_robustness2`, `VK_EXT_depth_clip_enable`, `VK_EXT_index_type_uint8`,
  `VK_EXT_provoking_vertex`, `VK_EXT_vertex_attribute_divisor`,
  `VK_EXT_transform_feedback`, `VK_EXT_blend_operation_advanced`,
  `VK_EXT_line_rasterization`, `VK_EXT_fragment_density_map` (+2),
  `VK_KHR_fragment_shading_rate`, `VK_QCOM_tile_properties`,
  `VK_QCOM_rotated_copy_commands`, `VK_QCOM_render_pass_store_ops`.
- **Shaders**: `VK_KHR_spirv_1_4`, `VK_KHR_shader_float16_int8`,
  `VK_KHR_shader_float_controls`, `VK_KHR_shader_subgroup_extended_types`,
  `VK_KHR_vulkan_memory_model`, `VK_KHR_shader_terminate_invocation`,
  `VK_KHR_shader_non_semantic_info`, `VK_EXT_subgroup_size_control`,
  `VK_EXT_shader_demote_to_helper_invocation`, `VK_EXT_shader_atomic_float`.
- **Otras**: `VK_EXT_sampler_filter_minmax`, `VK_KHR_driver_properties`,
  `VK_KHR_pipeline_executable_properties`, `VK_EXT_pipeline_creation_cache_control`,
  `VK_EXT_texture_compression_astc_hdr`, `VK_KHR_image_format_list`.

Bits de características consultados con `vkGetPhysicalDeviceFeatures2` (todos `1` salvo
`shaderSharedFloat32Atomics=0`): `descriptor_indexing` (runtime arrays, non-uniform indexing,
update-after-bind, partially bound, variable descriptor count, update while pending),
`extendedDynamicState`, `vertexInputDynamicState`, `timelineSemaphore`, `synchronization2`,
`bufferDeviceAddress`, `scalarBlockLayout`, `shaderFloat16`, `shaderInt8`, `subgroupSizeControl`,
`computeFullSubgroups`, `hostQueryReset`, `imagelessFramebuffer`, `separateDepthStencilLayouts`,
`indexTypeUint8`, `provokingVertexLast`, `vertexAttributeInstanceRateDivisor`, `zeroDivisor`,
`customBorderColors`, `customBorderColorWithoutFormat`, `robustBufferAccess2`,
`robustImageAccess2`, `nullDescriptor`, `privateData`, `robustImageAccess`,
`pipelineCreationCacheControl`, `shaderDemoteToHelperInvocation`, `shaderTerminateInvocation`,
`shaderSubgroupExtendedTypes`, `shaderBufferFloat32Atomics`, `shaderImageFloat32Atomics`,
`depthClipEnable`, `transformFeedback`, `geometryStreams`.

## Ausentes (no usar en este driver)

`VK_KHR_dynamic_rendering` (núcleo 1.3), `VK_EXT_extended_dynamic_state2`,
`VK_EXT_4444_formats`, `VK_EXT_inline_uniform_block`, `VK_EXT_texel_buffer_alignment`,
`VK_EXT_vertex_attribute_divisor` sí está, `VK_KHR_maintenance4`,
`VK_KHR_format_feature_flags2`, `VK_KHR_shader_integer_dot_product`,
`VK_KHR_zero_initialize_workgroup_memory`, `VK_KHR_8bit_storage`,
`VK_KHR_shader_atomic_int64`, `VK_EXT_descriptor_buffer`, `VK_EXT_shader_object`.

## Adreno 610 del log de la app

Esta sesión corre sobre Adreno 650 (Retroid Pocket 5); el log de la app que se analizó antes
correspondía a un Adreno 610. La lista exacta del 610 debe consultarse en ese dispositivo con el
mismo `vk_caps` (o su equivalente en la app); no se da por comprobada aquí.

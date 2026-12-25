/* vk_caps.c — consulta el driver Vulkan que usa el port (sin ventana): dispositivo, versión de API,
 * límites y extensiones de dispositivo.
 *
 * Uso: vk_caps [--lib RUTA]
 *   --lib RUTA  carga ese cargador de Vulkan en vez de "libvulkan.so" (también PES11_VK_LIB).
 * Compilar (Termux): clang -I$PREFIX/include tools/vk_caps.c -ldl -o vk_caps
 * En Termux para ver el Vulkan de Android: PES11_VK_LIB=/system/lib64/libvulkan.so vk_caps
 */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *p) {
    fprintf(stderr, "uso: %s [--lib RUTA]\n"
                    "  --lib RUTA  cargador de Vulkan (por defecto libvulkan.so; o env PES11_VK_LIB)\n", p);
}

static int has_ext(const VkExtensionProperties *ex, uint32_t n, const char *name) {
    for (uint32_t i = 0; i < n; i++) if (!strcmp(ex[i].extensionName, name)) return 1;
    return 0;
}
static int cmp_ext(const void *a, const void *b) {
    return strcmp(((const VkExtensionProperties *)a)->extensionName, ((const VkExtensionProperties *)b)->extensionName);
}

/* Bits de características de las extensiones posteriores a Vulkan 1.1 más útiles para el port. */
static void print_features(VkPhysicalDevice pd, PFN_vkGetInstanceProcAddr gipa, VkInstance inst,
                           const VkExtensionProperties *ex, uint32_t ne) {
    PFN_vkGetPhysicalDeviceFeatures2 gf2 = (PFN_vkGetPhysicalDeviceFeatures2)gipa(inst, "vkGetPhysicalDeviceFeatures2");
    if (!gf2) { printf("  (sin vkGetPhysicalDeviceFeatures2)\n"); return; }
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    void **tail = &f2.pNext;
    VkPhysicalDeviceDescriptorIndexingFeatures di = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES };
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT eds = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT };
    VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT vids = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT };
    VkPhysicalDeviceTimelineSemaphoreFeatures ts = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES };
    VkPhysicalDeviceSynchronization2Features s2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES };
    VkPhysicalDeviceBufferDeviceAddressFeatures bda = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES };
    VkPhysicalDeviceScalarBlockLayoutFeatures sbl = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES };
    VkPhysicalDeviceShaderFloat16Int8Features f16 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES };
    VkPhysicalDeviceSubgroupSizeControlFeatures ssc = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES };
    VkPhysicalDeviceHostQueryResetFeatures hqr = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES };
    VkPhysicalDeviceImagelessFramebufferFeatures ifb = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGELESS_FRAMEBUFFER_FEATURES };
    VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures sdsl = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SEPARATE_DEPTH_STENCIL_LAYOUTS_FEATURES };
    VkPhysicalDeviceIndexTypeUint8FeaturesEXT itu8 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT };
    VkPhysicalDeviceProvokingVertexFeaturesEXT pv = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT };
    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT vad = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT };
    VkPhysicalDeviceCustomBorderColorFeaturesEXT cbc = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT };
    VkPhysicalDeviceRobustness2FeaturesEXT r2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT };
    VkPhysicalDevicePrivateDataFeatures pr = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIVATE_DATA_FEATURES };
    VkPhysicalDeviceImageRobustnessFeatures ir = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES };
    VkPhysicalDevicePipelineCreationCacheControlFeatures pcc = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES };
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures sdh = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES };
    VkPhysicalDeviceShaderTerminateInvocationFeatures sti = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TERMINATE_INVOCATION_FEATURES };
    VkPhysicalDeviceShaderSubgroupExtendedTypesFeatures sse = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SUBGROUP_EXTENDED_TYPES_FEATURES };
    VkPhysicalDeviceShaderAtomicFloatFeaturesEXT saf = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT };
    VkPhysicalDeviceDepthClipEnableFeaturesEXT dce = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT };
    VkPhysicalDeviceTransformFeedbackFeaturesEXT tfb = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT };
#define LINK(V, E) if (has_ext(ex, ne, E)) { *tail = (void *)(V); tail = (void **)&(V)->pNext; }
    LINK(&di, "VK_EXT_descriptor_indexing");
    LINK(&eds, "VK_EXT_extended_dynamic_state");
    LINK(&vids, "VK_EXT_vertex_input_dynamic_state");
    LINK(&ts, "VK_KHR_timeline_semaphore");
    LINK(&s2, "VK_KHR_synchronization2");
    LINK(&bda, "VK_KHR_buffer_device_address");
    LINK(&sbl, "VK_EXT_scalar_block_layout");
    LINK(&f16, "VK_KHR_shader_float16_int8");
    LINK(&ssc, "VK_EXT_subgroup_size_control");
    LINK(&hqr, "VK_EXT_host_query_reset");
    LINK(&ifb, "VK_KHR_imageless_framebuffer");
    LINK(&sdsl, "VK_KHR_separate_depth_stencil_layouts");
    LINK(&itu8, "VK_EXT_index_type_uint8");
    LINK(&pv, "VK_EXT_provoking_vertex");
    LINK(&vad, "VK_EXT_vertex_attribute_divisor");
    LINK(&cbc, "VK_EXT_custom_border_color");
    LINK(&r2, "VK_EXT_robustness2");
    LINK(&pr, "VK_EXT_private_data");
    LINK(&ir, "VK_EXT_image_robustness");
    LINK(&pcc, "VK_EXT_pipeline_creation_cache_control");
    LINK(&sdh, "VK_EXT_shader_demote_to_helper_invocation");
    LINK(&sti, "VK_KHR_shader_terminate_invocation");
    LINK(&sse, "VK_KHR_shader_subgroup_extended_types");
    LINK(&saf, "VK_EXT_shader_atomic_float");
    LINK(&dce, "VK_EXT_depth_clip_enable");
    LINK(&tfb, "VK_EXT_transform_feedback");
#undef LINK
    gf2(pd, &f2);
    if (has_ext(ex, ne, "VK_EXT_descriptor_indexing"))
        printf("  descriptor_indexing: sampledImageNonUniform=%d runtimeArray=%d partiallyBound=%d variableCount=%d updateAfterBind(sampled)=%d updateUnused=%d\n",
               di.shaderSampledImageArrayNonUniformIndexing, di.runtimeDescriptorArray, di.descriptorBindingPartiallyBound,
               di.descriptorBindingVariableDescriptorCount, di.descriptorBindingSampledImageUpdateAfterBind, di.descriptorBindingUpdateUnusedWhilePending);
    if (has_ext(ex, ne, "VK_EXT_extended_dynamic_state")) printf("  extended_dynamic_state: %d\n", eds.extendedDynamicState);
    if (has_ext(ex, ne, "VK_EXT_vertex_input_dynamic_state")) printf("  vertex_input_dynamic_state: %d\n", vids.vertexInputDynamicState);
    if (has_ext(ex, ne, "VK_KHR_timeline_semaphore")) printf("  timeline_semaphore: %d\n", ts.timelineSemaphore);
    if (has_ext(ex, ne, "VK_KHR_synchronization2")) printf("  synchronization2: %d\n", s2.synchronization2);
    if (has_ext(ex, ne, "VK_KHR_buffer_device_address")) printf("  buffer_device_address: %d\n", bda.bufferDeviceAddress);
    if (has_ext(ex, ne, "VK_EXT_scalar_block_layout")) printf("  scalar_block_layout: %d\n", sbl.scalarBlockLayout);
    if (has_ext(ex, ne, "VK_KHR_shader_float16_int8")) printf("  shader_float16: %d shader_int8: %d\n", f16.shaderFloat16, f16.shaderInt8);
    if (has_ext(ex, ne, "VK_EXT_subgroup_size_control")) printf("  subgroup_size_control: %d compute_full_subgroups: %d\n", ssc.subgroupSizeControl, ssc.computeFullSubgroups);
    if (has_ext(ex, ne, "VK_EXT_host_query_reset")) printf("  host_query_reset: %d\n", hqr.hostQueryReset);
    if (has_ext(ex, ne, "VK_KHR_imageless_framebuffer")) printf("  imageless_framebuffer: %d\n", ifb.imagelessFramebuffer);
    if (has_ext(ex, ne, "VK_KHR_separate_depth_stencil_layouts")) printf("  separate_depth_stencil_layouts: %d\n", sdsl.separateDepthStencilLayouts);
    if (has_ext(ex, ne, "VK_EXT_index_type_uint8")) printf("  index_type_uint8: %d\n", itu8.indexTypeUint8);
    if (has_ext(ex, ne, "VK_EXT_provoking_vertex")) printf("  provoking_vertex_last: %d\n", pv.provokingVertexLast);
    if (has_ext(ex, ne, "VK_EXT_vertex_attribute_divisor"))
        printf("  vertex_attribute_divisor: %d zeroDivisor: %d\n", vad.vertexAttributeInstanceRateDivisor, vad.vertexAttributeInstanceRateZeroDivisor);
    if (has_ext(ex, ne, "VK_EXT_custom_border_color"))
        printf("  custom_border_color: %d withoutFormat: %d\n", cbc.customBorderColors, cbc.customBorderColorWithoutFormat);
    if (has_ext(ex, ne, "VK_EXT_robustness2"))
        printf("  robustness2: bufferAccess2=%d imageAccess2=%d nullDescriptor=%d\n", r2.robustBufferAccess2, r2.robustImageAccess2, r2.nullDescriptor);
    if (has_ext(ex, ne, "VK_EXT_private_data")) printf("  private_data: %d\n", pr.privateData);
    if (has_ext(ex, ne, "VK_EXT_image_robustness")) printf("  image_robustness: %d\n", ir.robustImageAccess);
    if (has_ext(ex, ne, "VK_EXT_pipeline_creation_cache_control")) printf("  pipeline_creation_cache_control: %d\n", pcc.pipelineCreationCacheControl);
    if (has_ext(ex, ne, "VK_EXT_shader_demote_to_helper_invocation")) printf("  shader_demote_to_helper_invocation: %d\n", sdh.shaderDemoteToHelperInvocation);
    if (has_ext(ex, ne, "VK_KHR_shader_terminate_invocation")) printf("  shader_terminate_invocation: %d\n", sti.shaderTerminateInvocation);
    if (has_ext(ex, ne, "VK_KHR_shader_subgroup_extended_types")) printf("  shader_subgroup_extended_types: %d\n", sse.shaderSubgroupExtendedTypes);
    if (has_ext(ex, ne, "VK_EXT_shader_atomic_float"))
        printf("  shader_atomic_float: buffer32=%d shared32=%d image32=%d\n", saf.shaderBufferFloat32Atomics, saf.shaderSharedFloat32Atomics, saf.shaderImageFloat32Atomics);
    if (has_ext(ex, ne, "VK_EXT_depth_clip_enable")) printf("  depth_clip_enable: %d\n", dce.depthClipEnable);
    if (has_ext(ex, ne, "VK_EXT_transform_feedback")) printf("  transform_feedback: %d geometryStreams: %d\n", tfb.transformFeedback, tfb.geometryStreams);
}

int main(int argc, char **argv) {
    const char *lib = getenv("PES11_VK_LIB");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(argv[0]); return 0; }
        else if (!strcmp(argv[i], "--lib") && i + 1 < argc) lib = argv[++i];
        else { usage(argv[0]); return 2; }
    }
    if (!lib || !*lib) lib = "libvulkan.so";
    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "vk_caps: %s: %s\n", lib, dlerror()); return 1; }
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vkGetInstanceProcAddr");
    if (!gipa) { fprintf(stderr, "vk_caps: %s sin vkGetInstanceProcAddr\n", lib); return 1; }
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    PFN_vkEnumerateInstanceVersion eiv = (PFN_vkEnumerateInstanceVersion)gipa(NULL, "vkEnumerateInstanceVersion");
    PFN_vkDestroyInstance destroy = (PFN_vkDestroyInstance)gipa(NULL, "vkDestroyInstance");
    if (!create) return 1;
    printf("loader: %s\n", lib);
    if (eiv) { uint32_t v = 0; if (eiv(&v) == VK_SUCCESS) printf("loader API max: %u.%u\n", VK_VERSION_MAJOR(v), VK_VERSION_MINOR(v)); }
    VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    ai.pApplicationName = "vk_caps"; ai.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ci.pApplicationInfo = &ai;
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = create(&ci, NULL, &inst);
    if (r != VK_SUCCESS) { fprintf(stderr, "vk_caps: vkCreateInstance falló (%d)\n", (int)r); return 1; }
    PFN_vkEnumeratePhysicalDevices epd = (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties gpp = (PFN_vkGetPhysicalDeviceProperties)gipa(inst, "vkGetPhysicalDeviceProperties");
    PFN_vkGetPhysicalDeviceQueueFamilyProperties gqp = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gipa(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    PFN_vkEnumerateDeviceExtensionProperties edep = (PFN_vkEnumerateDeviceExtensionProperties)gipa(inst, "vkEnumerateDeviceExtensionProperties");
    uint32_t np = 0;
    r = epd(inst, &np, NULL);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) { fprintf(stderr, "vk_caps: vkEnumeratePhysicalDevices falló (%d)\n", (int)r); return 1; }
    VkPhysicalDevice *pd = np ? (VkPhysicalDevice *)calloc(np, sizeof *pd) : NULL;
    if (np && !pd) return 1;
    if (np) epd(inst, &np, pd);
    for (uint32_t d = 0; d < np; d++) {
        VkPhysicalDeviceProperties p;
        gpp(pd[d], &p);
        printf("dispositivo %u: %s\n", d, p.deviceName);
        printf("  API física: %u.%u, driver 0x%08X, tipo %d\n", VK_VERSION_MAJOR(p.apiVersion),
               VK_VERSION_MINOR(p.apiVersion), p.driverVersion, (int)p.deviceType);
        printf("  push constants %u, UBO rango %u, SSBO rango %u\n", p.limits.maxPushConstantsSize,
               p.limits.maxUniformBufferRange, p.limits.maxStorageBufferRange);
        uint32_t nq = 0;
        gqp(pd[d], &nq, NULL);
        VkQueueFamilyProperties *qp = nq ? (VkQueueFamilyProperties *)calloc(nq, sizeof *qp) : NULL;
        if (qp) {
            gqp(pd[d], &nq, qp);
            printf("  colas:");
            for (uint32_t i = 0; i < nq; i++)
                printf(" [%u flags=0x%X n=%u]", i, (unsigned)qp[i].queueFlags, qp[i].queueCount);
            printf("\n");
            free(qp);
        }
        uint32_t ne = 0;
        if (edep(pd[d], NULL, &ne, NULL) != VK_SUCCESS) ne = 0;
        VkExtensionProperties *ex = ne ? (VkExtensionProperties *)calloc(ne, sizeof *ex) : NULL;
        if (ex) edep(pd[d], NULL, &ne, ex);
        if (ex) qsort(ex, ne, sizeof *ex, cmp_ext);
        printf("  extensiones: %u\n", ne);
        if (ex) for (uint32_t i = 0; i < ne; i++) printf("  %s\n", ex[i].extensionName);
        printf("  -- características de extensiones posteriores a 1.1 --\n");
        if (ex) print_features(pd[d], gipa, inst, ex, ne);
        free(ex);
    }
    free(pd);
    if (destroy) destroy(inst, NULL);
    return np ? 0 : 1;
}

/* PES11PORT — motor gráfico propio en Vulkan 1.1 (primer hito 3D, docs/motor-3d.md).
 *
 * Independiente de ge.c/ge_vk.c: carga p11m (formato 3D propio), sube mallas y
 * texturas, dibuja con cámara/profundidad/una luz y devuelve píxeles RGBA o un PPM.
 * Sin ventana: target offscreen + readback; la swapchain/UI 2D se añadirán encima. */
#ifdef __ANDROID__
#define VK_USE_PLATFORM_ANDROID_KHR 1
#endif
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>

#include "render.h"
#include "cloth.h"
#include "asset.h"
#include "model.h"
#include "render_spv.h"

#include <dlfcn.h>
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RENDER_VK_FUNCS(X) \
    X(CreateInstance) X(DestroyInstance) X(EnumeratePhysicalDevices) \
    X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(GetPhysicalDeviceMemoryProperties) X(CreateDevice) X(DestroyDevice) \
    X(GetDeviceQueue) X(DeviceWaitIdle) X(CreateCommandPool) X(DestroyCommandPool) \
    X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) \
    X(ResetCommandBuffer) X(QueueSubmit) X(QueueWaitIdle) \
    X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(BindImageMemory) \
    X(CreateImageView) X(DestroyImageView) X(CreateRenderPass) X(DestroyRenderPass) \
    X(CreateFramebuffer) X(DestroyFramebuffer) X(CreateBuffer) X(DestroyBuffer) \
    X(GetBufferMemoryRequirements) X(BindBufferMemory) X(AllocateMemory) X(FreeMemory) \
    X(MapMemory) X(UnmapMemory) X(CreateSampler) X(DestroySampler) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) \
    X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(AllocateDescriptorSets) \
    X(UpdateDescriptorSets) X(CreateGraphicsPipelines) X(DestroyPipeline) \
    X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdBindPipeline) X(CmdSetViewport) \
    X(CmdSetScissor) X(CmdBindDescriptorSets) X(CmdBindVertexBuffers) \
    X(CmdBindIndexBuffer) X(CmdPushConstants) X(CmdDrawIndexed) X(CmdDraw) \
    X(CmdPipelineBarrier) X(CmdCopyImageToBuffer) X(CmdCopyBufferToImage) \
    X(CmdBlitImage) X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) \
    X(AcquireNextImageKHR) X(QueuePresentKHR) X(CreateSemaphore) X(DestroySemaphore) \
    X(DestroySurfaceKHR) X(GetPhysicalDeviceSurfaceSupportKHR) \
    X(GetPhysicalDeviceSurfaceCapabilitiesKHR) X(GetPhysicalDeviceSurfaceFormatsKHR) \
    X(GetPhysicalDeviceSurfacePresentModesKHR)

#define X(n) static PFN_vk##n p_vk##n;
RENDER_VK_FUNCS(X)
#undef X
#ifdef __ANDROID__
static PFN_vkCreateAndroidSurfaceKHR p_vkCreateAndroidSurfaceKHR;
#endif
static void *g_vk_lib;

typedef struct {
    float mvp[16];
    float light[4];
    float base_color[4];
    float uv_xf[4];
    float params[4];
} render_pc;
_Static_assert(sizeof(render_pc) == 128, "push constants del motor: 128 B");

typedef struct {
    float pos[3], nrm[3], uv[2];
    uint8_t rgba[4], joints[4];
    uint16_t weights[4];
} render_vertex;
_Static_assert(sizeof(render_vertex) == 48, "vertice interno: 48 B");

typedef struct {
    uint32_t parent;
    char name[32];
    float t[3], r[4], s[3], inv_bind[16];
} render_bone;

typedef struct {
    char name[32];
    uint32_t flags, nframes, prefix_len;
    uint8_t *data;
    size_t len;
} render_clip;

struct render_texture {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkDescriptorSet set2d;
};

typedef struct { float x, y, u, v, r, g, b, a; } quad_vertex;

typedef struct {
    float base_color[4];
    uint32_t atest_ref;
    uint8_t blend;
    VkDescriptorSet set;
    VkPipeline pipe;
} render_material;

typedef struct {
    uint32_t first, count, mat;
} render_section;

struct render_mesh {
    VkBuffer vbuf, ibuf, bbuf;
    VkDeviceMemory vmem, imem, bmem;
    void *vmap, *bmap;
    uint32_t nv, nindices;
    render_bone *bones;
    uint32_t nbones;
    render_clip *clips;
    uint32_t nclips;
    render_texture *tex;
    uint32_t ntex;
    render_material *mat;
    uint32_t nmat;
    render_section *sec;
    uint32_t nsec;
    float lo[3], hi[3];
    p11m_cloth *cloth;              /* fisica de camiseta/pantaloneta (P11VK, cloth.c) */
};

struct render_engine {
    void *vk_lib;
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue queue;
    uint32_t qfam;
    VkPhysicalDeviceMemoryProperties mem;
    int width, height;
    VkCommandPool cmdpool;
    VkCommandBuffer cmd;
    VkImage color_img;
    VkDeviceMemory color_mem;
    VkImageView color_view;
    VkImage depth_img;
    VkDeviceMemory depth_mem;
    VkImageView depth_view;
    VkRenderPass rp;
    VkFramebuffer fb;
    VkBuffer rb;
    VkDeviceMemory rb_mem;
    void *rb_map;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkDescriptorPool dpool;
    struct { int blend, src, dst, eq; VkPipeline pipe; } mpipes[16];
    int nmpipes;
    VkShaderModule vs, fs;
    VkDescriptorSetLayout dsl2d;
    VkPipelineLayout pl2d;
    VkPipeline pipe2d;
    VkShaderModule vs2d, fs2d;
    VkBuffer qvbuf;
    VkDeviceMemory qvmem;
    void *qvmap;
    uint32_t max_quads;
    VkSampler sampler;
    struct { uint32_t key; VkSampler s; } gc_samp[32];
    int ngc_samp;
    int ge_dither;
    uint32_t ge_dither_mat[4];
    int ge_dither_opaque_only;
    int ge_dither_flip_y;
    int ge_dither_scale;
    render_texture white;
    VkSurfaceKHR surf;
    VkSwapchainKHR sc;
    VkFormat sc_fmt;
    VkExtent2D sc_ext;
    uint32_t sc_n;
    VkImage sc_img[8];
    VkImageView sc_view[8];
    VkSemaphore sc_sem[8];
    VkSemaphore acquire_sem;
    uint8_t *pixels;
    float clear_color[4];
    int readback;
    uint64_t draws;
};

static int fail(char *err, size_t errlen, const char *fmt, ...) {
    if (err && errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static int vk_load(char *err, size_t errlen) {
    if (g_vk_lib) return 0;
    const char *want = getenv("PES11_VK_LIB");
    const char *lib = want && *want ? want : "libvulkan.so";
    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!h) return fail(err, errlen, "render: no puedo cargar %s: %s", lib, dlerror());
#define X(n) do { \
        p_vk##n = (PFN_vk##n)dlsym(h, "vk" #n); \
        if (!p_vk##n) { fail(err, errlen, "render: falta vk%s", #n); dlclose(h); return -1; } \
    } while (0);
    RENDER_VK_FUNCS(X)
#undef X
#ifdef __ANDROID__
    /* Opcional: solo hace falta para create_window; en headless no existe. */
    p_vkCreateAndroidSurfaceKHR = (PFN_vkCreateAndroidSurfaceKHR)dlsym(h, "vkCreateAndroidSurfaceKHR");
#endif
    g_vk_lib = h;
    return 0;
}

static uint32_t find_mem(const render_engine *e, uint32_t bits, VkMemoryPropertyFlags flags) {
    for (uint32_t i = 0; i < e->mem.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (e->mem.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return UINT32_MAX;
}

static int make_buffer(render_engine *e, VkDeviceSize size, VkBufferUsageFlags usage,
                       VkMemoryPropertyFlags props, VkBuffer *buf, VkDeviceMemory *mem, void **map,
                       char *err, size_t errlen) {
    VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                              .usage = usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    VkResult r = p_vkCreateBuffer(e->dev, &bi, NULL, buf);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateBuffer (%d)", (int)r);
    VkMemoryRequirements rq;
    p_vkGetBufferMemoryRequirements(e->dev, *buf, &rq);
    const uint32_t ti = find_mem(e, rq.memoryTypeBits, props);
    if (ti == UINT32_MAX) return fail(err, errlen, "render: tipo de memoria de buffer no encontrado");
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                .allocationSize = rq.size, .memoryTypeIndex = ti };
    r = p_vkAllocateMemory(e->dev, &ai, NULL, mem);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkAllocateMemory (%d)", (int)r);
    r = p_vkBindBufferMemory(e->dev, *buf, *mem, 0);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkBindBufferMemory (%d)", (int)r);
    if (map) {
        *map = NULL;
        r = p_vkMapMemory(e->dev, *mem, 0, VK_WHOLE_SIZE, 0, map);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkMapMemory (%d)", (int)r);
    }
    return 0;
}

static void free_buffer(render_engine *e, VkBuffer *buf, VkDeviceMemory *mem) {
    if (*buf) { p_vkDestroyBuffer(e->dev, *buf, NULL); *buf = VK_NULL_HANDLE; }
    if (*mem) { p_vkFreeMemory(e->dev, *mem, NULL); *mem = VK_NULL_HANDLE; }
}

static int make_image(render_engine *e, int w, int h, uint32_t mips, VkFormat fmt,
                      VkImageUsageFlags usage, VkImageAspectFlags aspect, VkImage *img,
                      VkDeviceMemory *mem, VkImageView *view, char *err, size_t errlen) {
    if (mips < 1u || mips > 16u) return fail(err, errlen, "render: mips invalidos (%u)", mips);
    VkImageCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                             .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
                             .extent = { (uint32_t)w, (uint32_t)h, 1 }, .mipLevels = mips,
                             .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                             .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                             .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    VkResult r = p_vkCreateImage(e->dev, &ii, NULL, img);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateImage (%d)", (int)r);
    VkMemoryRequirements rq;
    p_vkGetImageMemoryRequirements(e->dev, *img, &rq);
    uint32_t ti = find_mem(e, rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ti == UINT32_MAX) ti = find_mem(e, rq.memoryTypeBits, 0);
    if (ti == UINT32_MAX) return fail(err, errlen, "render: tipo de memoria de imagen no encontrado");
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                .allocationSize = rq.size, .memoryTypeIndex = ti };
    r = p_vkAllocateMemory(e->dev, &ai, NULL, mem);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkAllocateMemory imagen (%d)", (int)r);
    r = p_vkBindImageMemory(e->dev, *img, *mem, 0);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkBindImageMemory (%d)", (int)r);
    if (view) {
        VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                     .image = *img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                     .format = fmt,
                                     .subresourceRange = { aspect, 0, mips, 0, 1 } };
        r = p_vkCreateImageView(e->dev, &vi, NULL, view);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateImageView (%d)", (int)r);
    }
    return 0;
}

static void free_image(render_engine *e, VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
    if (*view) { p_vkDestroyImageView(e->dev, *view, NULL); *view = VK_NULL_HANDLE; }
    if (*img) { p_vkDestroyImage(e->dev, *img, NULL); *img = VK_NULL_HANDLE; }
    if (*mem) { p_vkFreeMemory(e->dev, *mem, NULL); *mem = VK_NULL_HANDLE; }
}

static void img_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect,
                        uint32_t levels, VkImageLayout oldl, VkImageLayout newl,
                        VkAccessFlags src, VkAccessFlags dst,
                        VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
    VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                               .srcAccessMask = src, .dstAccessMask = dst,
                               .oldLayout = oldl, .newLayout = newl,
                               .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .image = img,
                               .subresourceRange = { aspect, 0, levels ? levels : 1u, 0, 1 } };
    p_vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

static int begin_once(render_engine *e, char *err, size_t errlen) {
    VkResult r = p_vkResetCommandBuffer(e->cmd, 0);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkResetCommandBuffer (%d)", (int)r);
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                    .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    r = p_vkBeginCommandBuffer(e->cmd, &bi);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkBeginCommandBuffer (%d)", (int)r);
    return 0;
}

static int submit_wait(render_engine *e, char *err, size_t errlen) {
    VkResult r = p_vkEndCommandBuffer(e->cmd);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkEndCommandBuffer (%d)", (int)r);
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                        .commandBufferCount = 1, .pCommandBuffers = &e->cmd };
    r = p_vkQueueSubmit(e->queue, 1, &si, VK_NULL_HANDLE);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkQueueSubmit (%d)", (int)r);
    r = p_vkQueueWaitIdle(e->queue);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkQueueWaitIdle (%d)", (int)r);
    return 0;
}

static int upload_tex_mips(render_engine *e, const p11m_mip *mips_in, uint32_t nmips,
                           int force_linear, render_texture *t, char *err, size_t errlen) {
    memset(t, 0, sizeof *t);
    if (!mips_in || nmips < 1u || nmips > 16u || mips_in[0].w <= 0 || mips_in[0].h <= 0) {
        return fail(err, errlen, "render: textura invalida");
    }
    const int w = mips_in[0].w, h = mips_in[0].h;
    VkDeviceSize total = 0;
    for (uint32_t lv = 0; lv < nmips; lv++) {
        if (mips_in[lv].w <= 0 || mips_in[lv].h <= 0 || !mips_in[lv].data ||
            mips_in[lv].len != (size_t)mips_in[lv].w * (size_t)mips_in[lv].h * 4u) {
            return fail(err, errlen, "render: mip %u invalido", lv);
        }
        total += (VkDeviceSize)mips_in[lv].len;
    }
    (void)force_linear;
    if (make_image(e, w, h, nmips, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, &t->img, &t->mem, &t->view, err, errlen) != 0) return -1;
    VkBuffer stage = VK_NULL_HANDLE;
    VkDeviceMemory smem = VK_NULL_HANDLE;
    void *map = NULL;
    if (make_buffer(e, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &stage, &smem, &map, err, errlen) != 0) return -1;
    VkBufferImageCopy bcs[16];
    VkDeviceSize off = 0;
    for (uint32_t lv = 0; lv < nmips; lv++) {
        memcpy((uint8_t *)map + off, mips_in[lv].data, mips_in[lv].len);
        bcs[lv] = (VkBufferImageCopy){ .bufferOffset = off, .bufferRowLength = 0,
                                       .bufferImageHeight = 0,
                                       .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, lv, 0, 1 },
                                       .imageOffset = { 0, 0, 0 },
                                       .imageExtent = { (uint32_t)mips_in[lv].w,
                                                        (uint32_t)mips_in[lv].h, 1 } };
        off += (VkDeviceSize)mips_in[lv].len;
    }
    p_vkUnmapMemory(e->dev, smem);
    if (begin_once(e, err, errlen) != 0) { free_buffer(e, &stage, &smem); return -1; }
    img_barrier(e->cmd, t->img, VK_IMAGE_ASPECT_COLOR_BIT, nmips,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    p_vkCmdCopyBufferToImage(e->cmd, stage, t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, nmips, bcs);
    img_barrier(e->cmd, t->img, VK_IMAGE_ASPECT_COLOR_BIT, nmips,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    if (submit_wait(e, err, errlen) != 0) { free_buffer(e, &stage, &smem); return -1; }
    free_buffer(e, &stage, &smem);
    return 0;
}

static int upload_tex(render_engine *e, const uint8_t *rgba, int w, int h, int force_linear,
                      render_texture *t, char *err, size_t errlen) {
    if (!rgba || w <= 0 || h <= 0) return fail(err, errlen, "render: textura invalida");
    const p11m_mip mip = { .w = w, .h = h, .data = (uint8_t *)rgba,
                           .len = (size_t)w * (size_t)h * 4u };
    return upload_tex_mips(e, &mip, 1u, force_linear, t, err, errlen);
}

static int bind_tex2d(render_engine *e, render_texture *t, char *err, size_t errlen) {
    VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                       .descriptorPool = e->dpool, .descriptorSetCount = 1,
                                       .pSetLayouts = &e->dsl2d };
    VkResult r = p_vkAllocateDescriptorSets(e->dev, &ai, &t->set2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkAllocateDescriptorSets 2D (%d)", (int)r);
    VkDescriptorImageInfo di = { .sampler = e->sampler, .imageView = t->view,
                                 .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet wr = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                .dstSet = t->set2d, .dstBinding = 0, .dstArrayElement = 0,
                                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                .descriptorCount = 1, .pImageInfo = &di };
    p_vkUpdateDescriptorSets(e->dev, 1, &wr, 0, NULL);
    return 0;
}

static void destroy_engine_resources(render_engine *e) {
    if (!e) return;
    if (e->dev) {
        p_vkDeviceWaitIdle(e->dev);
        for (int i = 0; i < e->nmpipes; i++) p_vkDestroyPipeline(e->dev, e->mpipes[i].pipe, NULL);
        if (e->pipe2d) p_vkDestroyPipeline(e->dev, e->pipe2d, NULL);
        if (e->pl2d) p_vkDestroyPipelineLayout(e->dev, e->pl2d, NULL);
        if (e->dsl2d) p_vkDestroyDescriptorSetLayout(e->dev, e->dsl2d, NULL);
        if (e->vs2d) p_vkDestroyShaderModule(e->dev, e->vs2d, NULL);
        if (e->fs2d) p_vkDestroyShaderModule(e->dev, e->fs2d, NULL);
        free_buffer(e, &e->qvbuf, &e->qvmem);
        if (e->pl) p_vkDestroyPipelineLayout(e->dev, e->pl, NULL);
        if (e->dsl) p_vkDestroyDescriptorSetLayout(e->dev, e->dsl, NULL);
        if (e->dpool) p_vkDestroyDescriptorPool(e->dev, e->dpool, NULL);
        if (e->sampler) p_vkDestroySampler(e->dev, e->sampler, NULL);
        for (int i = 0; i < e->ngc_samp; i++)
            if (e->gc_samp[i].s) p_vkDestroySampler(e->dev, e->gc_samp[i].s, NULL);
        if (e->vs) p_vkDestroyShaderModule(e->dev, e->vs, NULL);
        if (e->fs) p_vkDestroyShaderModule(e->dev, e->fs, NULL);
        if (e->fb) p_vkDestroyFramebuffer(e->dev, e->fb, NULL);
        if (e->rp) p_vkDestroyRenderPass(e->dev, e->rp, NULL);
        free_image(e, &e->white.img, &e->white.mem, &e->white.view);
        free_image(e, &e->color_img, &e->color_mem, &e->color_view);
        free_image(e, &e->depth_img, &e->depth_mem, &e->depth_view);
        free_buffer(e, &e->rb, &e->rb_mem);
        if (e->cmdpool) p_vkDestroyCommandPool(e->dev, e->cmdpool, NULL);
        if (e->sc) {
            for (uint32_t i = 0; i < e->sc_n && i < 8; i++) {
                if (e->sc_view[i]) p_vkDestroyImageView(e->dev, e->sc_view[i], NULL);
                if (e->sc_sem[i]) p_vkDestroySemaphore(e->dev, e->sc_sem[i], NULL);
            }
            if (e->acquire_sem) p_vkDestroySemaphore(e->dev, e->acquire_sem, NULL);
            p_vkDestroySwapchainKHR(e->dev, e->sc, NULL);
        }
        p_vkDestroyDevice(e->dev, NULL);
    }
    if (e->surf && e->inst) p_vkDestroySurfaceKHR(e->inst, e->surf, NULL);
    if (e->inst) p_vkDestroyInstance(e->inst, NULL);
    free(e->pixels);
    free(e);
}

static int make_pipeline(render_engine *e, int blend, VkBlendFactor src, VkBlendFactor dst, VkBlendOp eq,
                         VkPipeline *out, char *err, size_t errlen) {
    VkResult r = VK_SUCCESS;
    if (!e->vs) {
        VkShaderModuleCreateInfo vmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                         .codeSize = sizeof render_mesh_vert_spv,
                                         .pCode = render_mesh_vert_spv };
        r = p_vkCreateShaderModule(e->dev, &vmi, NULL, &e->vs);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule vert (%d)", (int)r);
    }
    if (!e->fs) {
        VkShaderModuleCreateInfo fmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                         .codeSize = sizeof render_mesh_frag_spv,
                                         .pCode = render_mesh_frag_spv };
        r = p_vkCreateShaderModule(e->dev, &fmi, NULL, &e->fs);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule frag (%d)", (int)r);
    }

    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = e->vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = e->fs, .pName = "main" } };
    VkVertexInputBindingDescription bd = { .binding = 0, .stride = sizeof(render_vertex),
                                           .inputRate = VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[6] = {
        { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = 0 },
        { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = 12 },
        { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 24 },
        { .location = 3, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = 32 },
        { .location = 4, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UINT, .offset = 36 },
        { .location = 5, .binding = 0, .format = VK_FORMAT_R16G16B16A16_UNORM, .offset = 40 } };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &bd,
                                                .vertexAttributeDescriptionCount = 6, .pVertexAttributeDescriptions = ad };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                  .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                  .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                  .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineDepthStencilStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                                                 .depthTestEnable = VK_TRUE, .depthWriteEnable = VK_TRUE,
                                                 .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL };
    VkPipelineColorBlendAttachmentState ba = { .blendEnable = blend ? VK_TRUE : VK_FALSE,
                                               .srcColorBlendFactor = blend ? src : VK_BLEND_FACTOR_ONE,
                                               .dstColorBlendFactor = blend ? dst : VK_BLEND_FACTOR_ZERO,
                                               .colorBlendOp = eq,
                                               .srcAlphaBlendFactor = blend ? src : VK_BLEND_FACTOR_ONE,
                                               .dstAlphaBlendFactor = blend ? dst : VK_BLEND_FACTOR_ZERO,
                                               .alphaBlendOp = eq,
                                               .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                               .attachmentCount = 1, .pAttachments = &ba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                            .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                         .stageCount = 2, .pStages = stages,
                                         .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                                         .pViewportState = &vp, .pRasterizationState = &rs,
                                         .pMultisampleState = &ms, .pDepthStencilState = &ds,
                                         .pColorBlendState = &cb, .pDynamicState = &dy,
                                         .layout = e->pl, .renderPass = e->rp, .subpass = 0 };
    r = p_vkCreateGraphicsPipelines(e->dev, VK_NULL_HANDLE, 1, &pci, NULL, out);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateGraphicsPipelines (%d)", (int)r);
    return 0;
}

static int get_mesh_pipeline(render_engine *e, const p11m_mat *m, VkPipeline *out,
                             char *err, size_t errlen) {
    /* Supuesto pendiente de verificar contra PES 2011: blend != 0 = alfa normal. */
    int blend = m->blend ? 1 : 0;
    VkBlendFactor src = blend ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
    VkBlendFactor dst = blend ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ZERO;
    VkBlendOp eq = VK_BLEND_OP_ADD;
    for (int i = 0; i < e->nmpipes; i++)
        if (e->mpipes[i].blend == blend && e->mpipes[i].src == (int)src &&
            e->mpipes[i].dst == (int)dst && e->mpipes[i].eq == (int)eq) {
            *out = e->mpipes[i].pipe;
            return 0;
        }
    if (e->nmpipes >= 16) return fail(err, errlen, "render: demasiadas variantes de pipeline de malla");
    VkPipeline p = VK_NULL_HANDLE;
    if (make_pipeline(e, blend, src, dst, eq, &p, err, errlen) != 0) return -1;
    e->mpipes[e->nmpipes].blend = blend;
    e->mpipes[e->nmpipes].src = (int)src;
    e->mpipes[e->nmpipes].dst = (int)dst;
    e->mpipes[e->nmpipes].eq = (int)eq;
    e->mpipes[e->nmpipes].pipe = p;
    e->nmpipes++;
    *out = p;
    return 0;
}

static int make_pipeline2d(render_engine *e, char *err, size_t errlen) {
    VkDescriptorSetLayoutBinding lb = { .binding = 0,
                                        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                        .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayoutCreateInfo dli = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                            .bindingCount = 1, .pBindings = &lb };
    VkResult r = p_vkCreateDescriptorSetLayout(e->dev, &dli, NULL, &e->dsl2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateDescriptorSetLayout 2D (%d)", (int)r);
    VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .offset = 0, .size = 8 };
    VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                       .setLayoutCount = 1, .pSetLayouts = &e->dsl2d,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    r = p_vkCreatePipelineLayout(e->dev, &pli, NULL, &e->pl2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreatePipelineLayout 2D (%d)", (int)r);
    VkShaderModuleCreateInfo vmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                     .codeSize = sizeof render_quad_vert_spv,
                                     .pCode = render_quad_vert_spv };
    r = p_vkCreateShaderModule(e->dev, &vmi, NULL, &e->vs2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule quad vert (%d)", (int)r);
    VkShaderModuleCreateInfo fmi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                     .codeSize = sizeof render_quad_frag_spv,
                                     .pCode = render_quad_frag_spv };
    r = p_vkCreateShaderModule(e->dev, &fmi, NULL, &e->fs2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateShaderModule quad frag (%d)", (int)r);
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = e->vs2d, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = e->fs2d, .pName = "main" } };
    VkVertexInputBindingDescription bd = { .binding = 0, .stride = sizeof(quad_vertex),
                                           .inputRate = VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[3] = {
        { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 0 },
        { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 8 },
        { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = 16 } };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &bd,
                                                .vertexAttributeDescriptionCount = 3, .pVertexAttributeDescriptions = ad };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                  .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                  .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                  .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineDepthStencilStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                                                 .depthTestEnable = VK_FALSE, .depthWriteEnable = VK_FALSE };
    VkPipelineColorBlendAttachmentState ba = { .blendEnable = VK_TRUE,
                                               .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
                                               .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                               .colorBlendOp = VK_BLEND_OP_ADD,
                                               .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                                               .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                               .alphaBlendOp = VK_BLEND_OP_ADD,
                                               .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                               .attachmentCount = 1, .pAttachments = &ba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                            .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                         .stageCount = 2, .pStages = stages,
                                         .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                                         .pViewportState = &vp, .pRasterizationState = &rs,
                                         .pMultisampleState = &ms, .pDepthStencilState = &ds,
                                         .pColorBlendState = &cb, .pDynamicState = &dy,
                                         .layout = e->pl2d, .renderPass = e->rp, .subpass = 0 };
    r = p_vkCreateGraphicsPipelines(e->dev, VK_NULL_HANDLE, 1, &pci, NULL, &e->pipe2d);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateGraphicsPipelines 2D (%d)", (int)r);
    e->max_quads = 4096;
    if (make_buffer(e, (VkDeviceSize)e->max_quads * 6u * sizeof(quad_vertex),
                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &e->qvbuf, &e->qvmem, &e->qvmap, err, errlen) != 0) return -1;
    return 0;
}

static int make_swapchain(render_engine *e, int width, int height, char *err, size_t errlen) {
    if (!e->surf) return fail(err, errlen, "render: sin superficie");
    VkSurfaceCapabilitiesKHR cap;
    VkResult r = p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(e->phys, e->surf, &cap);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR (%d)", (int)r);
    uint32_t nf = 0;
    p_vkGetPhysicalDeviceSurfaceFormatsKHR(e->phys, e->surf, &nf, NULL);
    VkSurfaceFormatKHR fm[32];
    if (nf > 32) nf = 32;
    if (nf) p_vkGetPhysicalDeviceSurfaceFormatsKHR(e->phys, e->surf, &nf, fm);
    if (!nf) return fail(err, errlen, "render: la superficie no ofrece formatos");
    VkSurfaceFormatKHR pick = fm[0];
    for (uint32_t i = 0; i < nf; i++)
        if (fm[i].format == VK_FORMAT_R8G8B8A8_UNORM || fm[i].format == VK_FORMAT_B8G8R8A8_UNORM) { pick = fm[i]; break; }
    uint32_t nm = 0;
    p_vkGetPhysicalDeviceSurfacePresentModesKHR(e->phys, e->surf, &nm, NULL);
    VkPresentModeKHR pm[16];
    if (nm > 16) nm = 16;
    if (nm) p_vkGetPhysicalDeviceSurfacePresentModesKHR(e->phys, e->surf, &nm, pm);
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    for (uint32_t i = 0; i < nm; i++) if (pm[i] == VK_PRESENT_MODE_MAILBOX_KHR) mode = VK_PRESENT_MODE_MAILBOX_KHR;
    if (mode == VK_PRESENT_MODE_FIFO_KHR)
        for (uint32_t i = 0; i < nm; i++) if (pm[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    uint32_t n = cap.minImageCount + 1u;
    if (cap.maxImageCount && n > cap.maxImageCount) n = cap.maxImageCount;
    if (n > 8u) n = 8u;
    if (n < 1u) n = 1u;
    VkExtent2D ext = cap.currentExtent;
    if (ext.width == 0 || ext.height == 0 || ext.width == UINT32_MAX) {
        ext.width = (uint32_t)(width < 16 ? 16 : width);
        ext.height = (uint32_t)(height < 16 ? 16 : height);
    }
    VkSwapchainCreateInfoKHR si = { .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
                                    .surface = e->surf, .minImageCount = n,
                                    .imageFormat = pick.format, .imageColorSpace = pick.colorSpace,
                                    .imageExtent = ext, .imageArrayLayers = 1,
                                    .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                    .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                    .preTransform = (cap.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                                                        ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : cap.currentTransform,
                                    .compositeAlpha = (cap.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                                                          ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                    .presentMode = mode, .clipped = VK_TRUE, .oldSwapchain = VK_NULL_HANDLE };
    e->sc_n = 0;
    r = p_vkCreateSwapchainKHR(e->dev, &si, NULL, &e->sc);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateSwapchainKHR (%d)", (int)r);
    e->sc_fmt = pick.format;
    e->sc_ext = ext;
    uint32_t count = 8;
    r = p_vkGetSwapchainImagesKHR(e->dev, e->sc, &count, e->sc_img);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return fail(err, errlen, "vkGetSwapchainImagesKHR (%d)", (int)r);
    if (count > 8u) count = 8u;
    e->sc_n = count;
    for (uint32_t i = 0; i < count; i++) {
        VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                     .image = e->sc_img[i], .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                     .format = pick.format,
                                     .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        r = p_vkCreateImageView(e->dev, &vi, NULL, &e->sc_view[i]);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateImageView swapchain (%d)", (int)r);
        VkSemaphoreCreateInfo sm = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        r = p_vkCreateSemaphore(e->dev, &sm, NULL, &e->sc_sem[i]);
        if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateSemaphore swapchain (%d)", (int)r);
    }
    VkSemaphoreCreateInfo sm = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    r = p_vkCreateSemaphore(e->dev, &sm, NULL, &e->acquire_sem);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkCreateSemaphore acquire (%d)", (int)r);
    fprintf(stderr, "render: swapchain %ux%u, %u imagenes, formato %d, present %d\n",
            ext.width, ext.height, count, (int)pick.format, (int)mode);
    return 0;
}

static render_engine *engine_create(int width, int height, void *window, char *err, size_t errlen) {
    if (width < 16 || height < 16 || width > 4096 || height > 4096) {
        fail(err, errlen, "render: tamano invalido %dx%d", width, height);
        return NULL;
    }
    if (vk_load(err, errlen) != 0) return NULL;
    render_engine *e = (render_engine *)calloc(1, sizeof *e);
    if (!e) { fail(err, errlen, "sin memoria"); return NULL; }
    e->clear_color[0] = 0.07f; e->clear_color[1] = 0.09f; e->clear_color[2] = 0.13f; e->clear_color[3] = 1.0f;
    e->width = width;
    e->height = height;
    e->readback = 1;
    e->pixels = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    if (!e->pixels) { render_engine_destroy(e); fail(err, errlen, "sin memoria"); return NULL; }

    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                              .pApplicationName = "PES11Render", .applicationVersion = 1,
                              .apiVersion = VK_API_VERSION_1_1 };
    const char *iext[2] = { "VK_KHR_surface", "VK_KHR_android_surface" };
    VkInstanceCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
                                .enabledExtensionCount = window ? 2u : 0u,
                                .ppEnabledExtensionNames = window ? iext : NULL };
    VkResult r = p_vkCreateInstance(&ii, NULL, &e->inst);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateInstance (%d)", (int)r); return NULL; }
#ifdef __ANDROID__
    if (window) {
        if (!p_vkCreateAndroidSurfaceKHR) {
            render_engine_destroy(e);
            fail(err, errlen, "render: este cargador Vulkan no tiene vkCreateAndroidSurfaceKHR");
            return NULL;
        }
        VkAndroidSurfaceCreateInfoKHR ssi = { .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
                                              .window = (struct ANativeWindow *)window };
        r = p_vkCreateAndroidSurfaceKHR(e->inst, &ssi, NULL, &e->surf);
        if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateAndroidSurfaceKHR (%d)", (int)r); return NULL; }
    }
#else
    (void)window;
#endif

    uint32_t np = 0;
    p_vkEnumeratePhysicalDevices(e->inst, &np, NULL);
    if (!np) { render_engine_destroy(e); fail(err, errlen, "render: no hay dispositivo Vulkan"); return NULL; }
    VkPhysicalDevice *devs = (VkPhysicalDevice *)malloc((size_t)np * sizeof *devs);
    if (!devs) { render_engine_destroy(e); fail(err, errlen, "sin memoria"); return NULL; }
    p_vkEnumeratePhysicalDevices(e->inst, &np, devs);
    e->phys = devs[0];
    free(devs);
    VkPhysicalDeviceProperties props;
    p_vkGetPhysicalDeviceProperties(e->phys, &props);
    if (props.limits.maxPushConstantsSize < sizeof(render_pc)) {
        render_engine_destroy(e);
        fail(err, errlen, "render: push constants %u < 128", props.limits.maxPushConstantsSize);
        return NULL;
    }
    fprintf(stderr, "render: %s, Vulkan %u.%u\n", props.deviceName,
            VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion));

    uint32_t nq = 0;
    p_vkGetPhysicalDeviceQueueFamilyProperties(e->phys, &nq, NULL);
    VkQueueFamilyProperties *qp = nq ? (VkQueueFamilyProperties *)malloc((size_t)nq * sizeof *qp) : NULL;
    if (!qp) { render_engine_destroy(e); fail(err, errlen, "sin memoria"); return NULL; }
    p_vkGetPhysicalDeviceQueueFamilyProperties(e->phys, &nq, qp);
    e->qfam = UINT32_MAX;
    for (uint32_t i = 0; i < nq; i++) {
        if (!(qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !qp[i].queueCount) continue;
        if (e->surf) {
            VkBool32 pres = VK_FALSE;
            p_vkGetPhysicalDeviceSurfaceSupportKHR(e->phys, i, e->surf, &pres);
            if (!pres) continue;
        }
        e->qfam = i;
        break;
    }
    free(qp);
    if (e->qfam == UINT32_MAX) { render_engine_destroy(e); fail(err, errlen, "render: no hay cola grafica"); return NULL; }
    p_vkGetPhysicalDeviceMemoryProperties(e->phys, &e->mem);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                   .queueFamilyIndex = e->qfam, .queueCount = 1, .pQueuePriorities = &prio };
    const char *dext[1] = { "VK_KHR_swapchain" };
    VkDeviceCreateInfo di = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                              .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi,
                              .enabledExtensionCount = e->surf ? 1u : 0u,
                              .ppEnabledExtensionNames = e->surf ? dext : NULL };
    r = p_vkCreateDevice(e->phys, &di, NULL, &e->dev);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateDevice (%d)", (int)r); return NULL; }
    p_vkGetDeviceQueue(e->dev, e->qfam, 0, &e->queue);
    if (e->surf && make_swapchain(e, width, height, err, errlen) != 0) {
        render_engine_destroy(e);
        return NULL;
    }

    VkCommandPoolCreateInfo cpi = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = e->qfam };
    r = p_vkCreateCommandPool(e->dev, &cpi, NULL, &e->cmdpool);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateCommandPool (%d)", (int)r); return NULL; }
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                        .commandPool = e->cmdpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                        .commandBufferCount = 1 };
    r = p_vkAllocateCommandBuffers(e->dev, &cai, &e->cmd);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkAllocateCommandBuffers (%d)", (int)r); return NULL; }

    if (make_image(e, width, height, 1u, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, &e->color_img, &e->color_mem, &e->color_view, err, errlen) != 0 ||
        make_image(e, width, height, 1u, VK_FORMAT_D24_UNORM_S8_UINT,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                   VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                   &e->depth_img, &e->depth_mem, &e->depth_view, err, errlen) != 0) {
        render_engine_destroy(e); return NULL;
    }

    VkAttachmentDescription att[2] = {
        { .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT,
          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
          .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
          .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL },
        { .format = VK_FORMAT_D24_UNORM_S8_UINT, .samples = VK_SAMPLE_COUNT_1_BIT,
          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
          .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
          .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL } };
    VkAttachmentReference cr = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference dr = { .attachment = 1, .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                                .colorAttachmentCount = 1, .pColorAttachments = &cr,
                                .pDepthStencilAttachment = &dr };
    VkSubpassDependency dep[2] = { { 0 }, { 0 } };
    dep[0].srcSubpass = VK_SUBPASS_EXTERNAL; dep[0].dstSubpass = 0;
    dep[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dep[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[1].srcSubpass = 0; dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo rpi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                   .attachmentCount = 2, .pAttachments = att,
                                   .subpassCount = 1, .pSubpasses = &sp,
                                   .dependencyCount = 2, .pDependencies = dep };
    r = p_vkCreateRenderPass(e->dev, &rpi, NULL, &e->rp);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateRenderPass (%d)", (int)r); return NULL; }
    VkImageView fbv[2] = { e->color_view, e->depth_view };
    VkFramebufferCreateInfo fbi = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                    .renderPass = e->rp, .attachmentCount = 2, .pAttachments = fbv,
                                    .width = (uint32_t)width, .height = (uint32_t)height, .layers = 1 };
    r = p_vkCreateFramebuffer(e->dev, &fbi, NULL, &e->fb);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateFramebuffer (%d)", (int)r); return NULL; }

    if (make_buffer(e, (VkDeviceSize)width * (VkDeviceSize)height * 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &e->rb, &e->rb_mem, &e->rb_map, err, errlen) != 0) {
        render_engine_destroy(e); return NULL;
    }

    VkDescriptorSetLayoutBinding lbs[2] = {
        { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT },
        { .binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT } };
    VkDescriptorSetLayoutCreateInfo dli = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                            .bindingCount = 2, .pBindings = lbs };
    r = p_vkCreateDescriptorSetLayout(e->dev, &dli, NULL, &e->dsl);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateDescriptorSetLayout (%d)", (int)r); return NULL; }
    VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                .offset = 0, .size = sizeof(render_pc) };
    VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                       .setLayoutCount = 1, .pSetLayouts = &e->dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    r = p_vkCreatePipelineLayout(e->dev, &pli, NULL, &e->pl);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreatePipelineLayout (%d)", (int)r); return NULL; }
    VkDescriptorPoolSize ps[2] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4096 } };
    VkDescriptorPoolCreateInfo dpi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                       .maxSets = 4096, .poolSizeCount = 2, .pPoolSizes = ps };
    r = p_vkCreateDescriptorPool(e->dev, &dpi, NULL, &e->dpool);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateDescriptorPool (%d)", (int)r); return NULL; }

    VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
                                .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
                                .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .minLod = 0.0f, .maxLod = 16.0f };
    r = p_vkCreateSampler(e->dev, &sci, NULL, &e->sampler);
    if (r != VK_SUCCESS) { render_engine_destroy(e); fail(err, errlen, "vkCreateSampler (%d)", (int)r); return NULL; }

    if (make_pipeline2d(e, err, errlen) != 0) {
        render_engine_destroy(e); return NULL;
    }
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    if (upload_tex(e, white, 1, 1, 1, &e->white, err, errlen) != 0 ||
        bind_tex2d(e, &e->white, err, errlen) != 0) { render_engine_destroy(e); return NULL; }
    return e;
}

render_engine *render_engine_create(int width, int height, char *err, size_t errlen) {
    return engine_create(width, height, NULL, err, errlen);
}

render_engine *render_engine_create_window(void *native_window, int width, int height, char *err, size_t errlen) {
#ifndef __ANDROID__
    (void)native_window; (void)width; (void)height;
    fail(err, errlen, "render: create_window solo esta implementado en Android");
    return NULL;
#else
    if (!native_window) { fail(err, errlen, "render: ventana nula"); return NULL; }
    return engine_create(width, height, native_window, err, errlen);
#endif
}

void render_engine_destroy(render_engine *e) {
    if (!e) return;
    if (!e->dev) {
        if (e->surf && e->inst && p_vkDestroySurfaceKHR) p_vkDestroySurfaceKHR(e->inst, e->surf, NULL);
        if (e->inst && p_vkDestroyInstance) p_vkDestroyInstance(e->inst, NULL);
        free(e->pixels);
        free(e);
        return;
    }
    destroy_engine_resources(e);
}

static void mat4_mul_f(float out[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}

/* Sampler para materiales con estado GE en flags (P11M_FLAG_GE_TEX):
 * b0 clamp_u, b1 clamp_v, b2 linear (magnificacion), b3 min_linear, b4 mip, b5 mip_linear.
 * Reproduce vk_make_samplers de ge_vk.c con texturas "sharp" (smooth_tex=0): mag/min
 * lineales solo si el flag lo pide; maxLod 0.25 sin mip y 8.0 con cadena de mips. */
static VkSampler ge_sampler(render_engine *e, uint32_t key, char *err, size_t errlen) {
    key &= 0x3Fu;
    for (int i = 0; i < e->ngc_samp; i++)
        if (e->gc_samp[i].key == key) return e->gc_samp[i].s;
    if (e->ngc_samp >= 32) { fail(err, errlen, "render: demasiados samplers GE"); return VK_NULL_HANDLE; }
    const int mip = (key & 16u) != 0, mag_lin = (key & 4u) != 0;
    const int min_lin = mip ? ((key & 8u) != 0) : mag_lin;
    VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                .magFilter = mag_lin ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
                                .minFilter = min_lin ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
                                .mipmapMode = mip ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
                                .addressModeU = (key & 1u) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
                                                           : VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .addressModeV = (key & 2u) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
                                                           : VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                .minLod = 0.0f, .maxLod = mip ? 8.0f : 0.25f };
    VkSampler smp = VK_NULL_HANDLE;
    VkResult r = p_vkCreateSampler(e->dev, &sci, NULL, &smp);
    if (r != VK_SUCCESS) { fail(err, errlen, "vkCreateSampler GE (%d)", (int)r); return VK_NULL_HANDLE; }
    e->gc_samp[e->ngc_samp].key = key;
    e->gc_samp[e->ngc_samp].s = smp;
    e->ngc_samp++;
    return smp;
}

static void bounds_of(const p11m_model *m, float lo[3], float hi[3]) {
    for (int k = 0; k < 3; k++) { lo[k] = FLT_MAX; hi[k] = -FLT_MAX; }
    for (uint32_t i = 0; i < m->nv; i++)
        for (int k = 0; k < 3; k++) {
            const float v = m->pos[3u * i + (uint32_t)k];
            if (v < lo[k]) lo[k] = v;
            if (v > hi[k]) hi[k] = v;
        }
}

static render_mesh *mesh_from_model(render_engine *e, p11m_model *Mp, const char *path,
                                    char *err, size_t errlen) {
    p11m_model M = *Mp;
    memset(Mp, 0, sizeof *Mp);
    if (!M.nv || !M.nt || !M.idx || !M.pos || !M.nrm || !M.uv || !M.sec || !M.nsec || !M.nmats || !M.mats) {
        p11m_model_free(&M);
        fail(err, errlen, "%s: p11m sin geometria/materiales", path);
        return NULL;
    }
    render_mesh *m = (render_mesh *)calloc(1, sizeof *m);
    if (!m) { p11m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
    {
        /* La tela esta encendida por defecto; se apaga con PES11_NO_CLOTH=1 o
         * PES11_CLOTH=0. Solo se subdivide en memoria: los assets no se tocan. */
        const char *on = getenv("PES11_CLOTH");
        const char *off = getenv("PES11_NO_CLOTH");
        const int cloth_on = !(off && *off && *off != '0') && !(on && *on == '0');
        if (cloth_on && p11m_cloth_subdivide(&M)) {
            m->cloth = p11m_cloth_build(&M);
            if (m->cloth) { bounds_of(&M, m->lo, m->hi); }
        }
    }
    m->nv = M.nv;
    m->nindices = M.nt * 3u;
    if (!m->cloth) bounds_of(&M, m->lo, m->hi);
    if (M.nbones > 64u) { render_mesh_destroy(e, m); p11m_model_free(&M); fail(err, errlen, "%s: %u huesos > 64", path, M.nbones); return NULL; }
    m->nbones = M.nbones;
    if (M.nbones) {
        m->bones = (render_bone *)calloc(M.nbones, sizeof *m->bones);
        if (!m->bones) { render_mesh_destroy(e, m); p11m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
        for (uint32_t i = 0; i < M.nbones; i++) {
            m->bones[i].parent = M.bones[i].parent;
            memcpy(m->bones[i].name, M.bones[i].name, 32);
            memcpy(m->bones[i].t, M.bones[i].t, 12);
            memcpy(m->bones[i].r, M.bones[i].r, 16);
            memcpy(m->bones[i].s, M.bones[i].s, 12);
            memcpy(m->bones[i].inv_bind, M.bones[i].inv_bind, 64);
        }
    }
    if (M.nclips) {
        m->clips = (render_clip *)calloc(M.nclips, sizeof *m->clips);
        if (!m->clips) { render_mesh_destroy(e, m); p11m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
        m->nclips = M.nclips;
        for (uint32_t i = 0; i < M.nclips; i++) {
            memcpy(m->clips[i].name, M.clips[i].name, 32);
            m->clips[i].flags = M.clips[i].flags;
            m->clips[i].nframes = M.clips[i].nframes;
            m->clips[i].prefix_len = M.clips[i].prefix_len;
            m->clips[i].len = M.clips[i].len;
            m->clips[i].data = (uint8_t *)malloc(M.clips[i].len ? M.clips[i].len : 1u);
            if (!m->clips[i].data) { render_mesh_destroy(e, m); p11m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
            if (M.clips[i].len) memcpy(m->clips[i].data, M.clips[i].data, M.clips[i].len);
        }
    }
    if (make_buffer(e, P11M_BBUF_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &m->bbuf, &m->bmem, &m->bmap, err, errlen) != 0) {
        render_mesh_destroy(e, m); p11m_model_free(&M); return NULL;
    }
    {
        float *bm = (float *)m->bmap;
        memset(bm, 0, P11M_BBUF_BYTES);
        for (int i = 0; i < 64; i++) bm[i * 16 + 0] = bm[i * 16 + 5] = bm[i * 16 + 10] = bm[i * 16 + 15] = 1.0f;
    }

    render_vertex *verts = (render_vertex *)calloc(M.nv, sizeof *verts);
    if (!verts) { render_mesh_destroy(e, m); p11m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
    for (uint32_t i = 0; i < M.nv; i++) {
        render_vertex *v = &verts[i];
        for (int k = 0; k < 3; k++) { v->pos[k] = M.pos[3u * i + (uint32_t)k]; v->nrm[k] = M.nrm[3u * i + (uint32_t)k]; }
        v->uv[0] = M.uv[2u * i]; v->uv[1] = M.uv[2u * i + 1u];
        if (M.rgba) memcpy(v->rgba, M.rgba + 4u * i, 4);
        else memset(v->rgba, 255, 4);
        if (M.joints) memcpy(v->joints, M.joints + 4u * i, 4); else memset(v->joints, 0, 4);
        if (M.weights) memcpy(v->weights, M.weights + 4u * i, 8); else memset(v->weights, 0, 8);
    }
    /* Agrupa los indices por material: un draw call por material en vez de uno por
     * seccion del formato. */
    const uint32_t max_sec = M.nsec > M.nmats ? M.nsec : M.nmats;
    m->sec = (render_section *)calloc(max_sec ? max_sec : 1u, sizeof *m->sec);
    uint32_t *sorted_idx = (uint32_t *)malloc((size_t)M.nt * 3u * sizeof(uint32_t));
    if (!m->sec || !sorted_idx) {
        free(sorted_idx); free(verts);
        render_mesh_destroy(e, m); p11m_model_free(&M);
        fail(err, errlen, "sin memoria"); return NULL;
    }
    uint32_t out_idx = 0;
    if (M.flags & P11M_FLAG_GE_TEX) {
        /* Materiales con estado GE: conservar el orden de las secciones del .p11m (orden
         * de dibujo del volcado) y fusionar solo secciones contiguas del mismo material;
         * agrupar por material cambia el orden de capas alfa (ojos/cara, piel, etc.). */
        for (uint32_t k = 0; k < M.nsec; k++) {
            const p11m_section *sec = &M.sec[k];
            if (sec->first_index > M.nt * 3u || sec->index_count > M.nt * 3u - sec->first_index) continue;
            uint32_t count = sec->index_count - sec->index_count % 3u;
            if (count < 3u) continue;
            if (m->nsec && m->sec[m->nsec - 1].mat == sec->mat) {
                m->sec[m->nsec - 1].count += count;
            } else {
                m->sec[m->nsec].first = out_idx;
                m->sec[m->nsec].count = count;
                m->sec[m->nsec].mat = sec->mat;
                m->nsec++;
            }
            memcpy(sorted_idx + out_idx, M.idx + sec->first_index, (size_t)count * sizeof(uint32_t));
            out_idx += count;
        }
    } else {
        for (uint32_t mat = 0; mat < M.nmats; mat++) {
            const uint32_t first = out_idx;
            for (uint32_t k = 0; k < M.nsec; k++) {
                const p11m_section *sec = &M.sec[k];
                if (sec->mat != mat) continue;
                if (sec->first_index > M.nt * 3u || sec->index_count > M.nt * 3u - sec->first_index) continue;
                uint32_t count = sec->index_count - sec->index_count % 3u;
                if (count < 3u) continue;
                memcpy(sorted_idx + out_idx, M.idx + sec->first_index, (size_t)count * sizeof(uint32_t));
                out_idx += count;
            }
            if (out_idx > first) {
                m->sec[m->nsec].first = first;
                m->sec[m->nsec].count = out_idx - first;
                m->sec[m->nsec].mat = mat;
                m->nsec++;
            }
        }
    }
    if (!m->nsec) {
        const uint32_t count = M.nt * 3u;
        memcpy(sorted_idx, M.idx, (size_t)count * sizeof(uint32_t));
        out_idx = count;
        m->sec[0].first = 0; m->sec[0].count = count; m->sec[0].mat = 0;
        m->nsec = 1;
    }
    m->nindices = out_idx;

    void *vmap = NULL, *imap = NULL;
    if (make_buffer(e, (VkDeviceSize)M.nv * sizeof *verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &m->vbuf, &m->vmem, &vmap, err, errlen) != 0 ||
        make_buffer(e, (VkDeviceSize)m->nindices * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &m->ibuf, &m->imem, &imap, err, errlen) != 0) {
        free(sorted_idx); free(verts); render_mesh_destroy(e, m); p11m_model_free(&M); return NULL;
    }
    m->vmap = vmap;
    memcpy(m->vmap, verts, (size_t)M.nv * sizeof *verts);
    free(verts);
    memcpy(imap, sorted_idx, (size_t)m->nindices * sizeof(uint32_t));
    p_vkUnmapMemory(e->dev, m->imem);
    free(sorted_idx);

    m->ntex = M.ntex;
    m->tex = M.ntex ? (render_texture *)calloc(M.ntex, sizeof *m->tex) : NULL;
    if (M.ntex && !m->tex) { render_mesh_destroy(e, m); p11m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
    for (uint32_t i = 0; i < M.ntex; i++) {
        if (upload_tex_mips(e, M.tex[i].mips, M.tex[i].nmips, 0, &m->tex[i], err, errlen) != 0) {
            m->ntex = i;
            render_mesh_destroy(e, m); p11m_model_free(&M); return NULL;
        }
    }

    m->nmat = M.nmats;
    m->mat = (render_material *)calloc(m->nmat, sizeof *m->mat);
    if (!m->mat) { render_mesh_destroy(e, m); p11m_model_free(&M); fail(err, errlen, "sin memoria"); return NULL; }
    for (uint32_t i = 0; i < M.nmats; i++) {
        const p11m_mat *src = &M.mats[i];
        render_material *dst = &m->mat[i];
        memcpy(dst->base_color, src->base_color, sizeof dst->base_color);
        dst->atest_ref = src->atest_ref;
        dst->blend = src->blend ? 1 : 0;
        if (get_mesh_pipeline(e, src, &dst->pipe, err, errlen) != 0) {
            render_mesh_destroy(e, m); p11m_model_free(&M);
            return NULL;
        }
        VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                           .descriptorPool = e->dpool, .descriptorSetCount = 1,
                                           .pSetLayouts = &e->dsl };
        VkResult r = p_vkAllocateDescriptorSets(e->dev, &ai, &dst->set);
        if (r != VK_SUCCESS) {
            render_mesh_destroy(e, m); p11m_model_free(&M);
            fail(err, errlen, "vkAllocateDescriptorSets material (%d)", (int)r);
            return NULL;
        }
        const VkImageView view = (src->tex >= 0 && (uint32_t)src->tex < m->ntex)
                                     ? m->tex[src->tex].view : e->white.view;
        VkSampler vsamp = e->sampler;
        if ((M.flags & P11M_FLAG_GE_TEX) && src->tex >= 0 &&
            (uint32_t)src->tex < m->ntex) {
            vsamp = ge_sampler(e, src->flags, err, errlen);
            if (vsamp == VK_NULL_HANDLE) {
                render_mesh_destroy(e, m); p11m_model_free(&M);
                return NULL;
            }
        }
        VkDescriptorImageInfo di = { .sampler = vsamp, .imageView = view,
                                     .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorBufferInfo bi = { .buffer = m->bbuf, .offset = 0, .range = P11M_BBUF_BYTES };
        VkWriteDescriptorSet wr[2] = {
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dst->set,
              .dstBinding = 0, .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &di },
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dst->set,
              .dstBinding = 1, .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bi } };
        p_vkUpdateDescriptorSets(e->dev, 2, wr, 0, NULL);
    }

    fprintf(stderr, "render: %s: %u vertices, %u triangulos, %u grupos (secciones p11m %u), %u materiales, %u texturas%s\n",
            path, M.nv, M.nt, m->nsec, M.nsec, m->nmat, m->ntex,
            m->cloth ? " + tela" : "");
    if (m->cloth) {
        uint32_t cnv = 0, cnt = 0;
        p11m_cloth_colliders(m->cloth, &cnv, &cnt);
        fprintf(stderr, "render: tela: %u nodos, %u vert/%u tri modelo, %u vert/%u tri colision\n",
                p11m_cloth_nodes(m->cloth), M.nv, M.nt, cnv, cnt);
    }
    p11m_model_free(&M);
    return m;
}

render_mesh *render_mesh_load(render_engine *e, const char *path, long entry_id, char *err, size_t errlen) {
    if (!e || !path) { fail(err, errlen, "render: argumentos invalidos"); return NULL; }
    p11m_model M;
    if (render_asset_load_p11m(path, entry_id, &M, err, errlen) != 0) return NULL;
    return mesh_from_model(e, &M, path, err, errlen);
}

/* Inversa afin de inv_bind (column-major del SKEL) en fila-mayor (mismas operaciones double que
 * tools/montar_jugador_ps2.py para que el montaje en runtime coincida con el combinado offline). */
static int bone_world_rm(const float inv_col[16], double Wrm[16]) {
    double M[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) M[r * 4 + c] = (double)inv_col[c * 4 + r];
    const double R[9] = { M[0], M[1], M[2], M[4], M[5], M[6], M[8], M[9], M[10] };
    const double det = R[0] * (R[4] * R[8] - R[5] * R[7]) -
                       R[1] * (R[3] * R[8] - R[5] * R[6]) +
                       R[2] * (R[3] * R[7] - R[4] * R[6]);
    if (fabs(det) < 1e-9) return -1;
    double inv[9];
    inv[0] = (R[4] * R[8] - R[5] * R[7]) / det;
    inv[1] = (R[2] * R[7] - R[1] * R[8]) / det;
    inv[2] = (R[1] * R[5] - R[2] * R[4]) / det;
    inv[3] = (R[5] * R[6] - R[3] * R[8]) / det;
    inv[4] = (R[0] * R[8] - R[2] * R[6]) / det;
    inv[5] = (R[2] * R[3] - R[0] * R[5]) / det;
    inv[6] = (R[3] * R[7] - R[4] * R[6]) / det;
    inv[7] = (R[1] * R[6] - R[0] * R[7]) / det;
    inv[8] = (R[0] * R[4] - R[1] * R[3]) / det;
    const double tx = M[3], ty = M[7], tz = M[11];
    Wrm[0] = inv[0]; Wrm[1] = inv[1]; Wrm[2] = inv[2];
    Wrm[3] = -(inv[0] * tx + inv[1] * ty + inv[2] * tz);
    Wrm[4] = inv[3]; Wrm[5] = inv[4]; Wrm[6] = inv[5];
    Wrm[7] = -(inv[3] * tx + inv[4] * ty + inv[5] * tz);
    Wrm[8] = inv[6]; Wrm[9] = inv[7]; Wrm[10] = inv[8];
    Wrm[11] = -(inv[6] * tx + inv[7] * ty + inv[8] * tz);
    Wrm[12] = 0.0; Wrm[13] = 0.0; Wrm[14] = 0.0; Wrm[15] = 1.0;
    return 0;
}

/* Añade a M (cuerpo vfmt 1 con SKEL) la pieza P (vfmt 2) montada en `bone`. */
static int model_append_mounted(p11m_model *M, const p11m_model *P, uint32_t bone,
                                float scale, const float offset[3], char *err, size_t errlen) {
    if (M->vfmt != 1 || !M->nbones || bone >= M->nbones || !M->bones)
        return fail(err, errlen, "montaje: el cuerpo debe ser vfmt 1 con SKEL y hueso %u valido", bone);
    if (P->vfmt != 2 || !P->pos || !P->nrm || !P->uv || !P->rgba || !P->idx || !P->sec || !P->mats)
        return fail(err, errlen, "montaje: la pieza debe ser vfmt 2 (es vfmt %d)", P->vfmt);
    double W[16];
    if (bone_world_rm(M->bones[bone].inv_bind, W) != 0)
        return fail(err, errlen, "montaje: hueso %u con inv_bind singular", bone);
    const uint32_t ov = M->nv, oi = M->nt * 3u, om = M->nmats, ot = M->ntex, os = M->nsec;
    const uint32_t nv = ov + P->nv, ni = oi + P->nt * 3u, nm = om + P->nmats,
                   nt = ot + P->ntex, ns = os + P->nsec;
    if (nv > (1u << 24) || ni > (1u << 26) || nm > 4096u || nt > 512u)
        return fail(err, errlen, "montaje: demasiadas piezas/vertices");
    float *npos = (float *)realloc(M->pos, (size_t)nv * 3u * sizeof(float));
    if (npos) M->pos = npos;
    float *nnrm = (float *)realloc(M->nrm, (size_t)nv * 3u * sizeof(float));
    if (nnrm) M->nrm = nnrm;
    float *nuv = (float *)realloc(M->uv, (size_t)nv * 2u * sizeof(float));
    if (nuv) M->uv = nuv;
    uint8_t *nrgba = (uint8_t *)realloc(M->rgba, (size_t)nv * 4u);
    if (nrgba) M->rgba = nrgba;
    uint8_t *njoints = (uint8_t *)realloc(M->joints, (size_t)nv * 4u);
    if (njoints) M->joints = njoints;
    uint16_t *nweights = (uint16_t *)realloc(M->weights, (size_t)nv * 4u * sizeof(uint16_t));
    if (nweights) M->weights = nweights;
    uint32_t *nidx = (uint32_t *)realloc(M->idx, (size_t)ni * sizeof(uint32_t));
    if (nidx) M->idx = nidx;
    p11m_section *nsec = (p11m_section *)realloc(M->sec, (size_t)(ns ? ns : 1u) * sizeof *M->sec);
    if (nsec) M->sec = nsec;
    p11m_mat *nmats = (p11m_mat *)realloc(M->mats, (size_t)(nm ? nm : 1u) * sizeof *M->mats);
    if (nmats) M->mats = nmats;
    p11m_tex *ntex = (p11m_tex *)realloc(M->tex, (size_t)(nt ? nt : 1u) * sizeof *M->tex);
    if (ntex) M->tex = ntex;
    if (!M->pos || !M->nrm || !M->uv || !M->rgba || !M->joints || !M->weights || !M->idx ||
        !M->sec || !M->mats || !M->tex)
        return fail(err, errlen, "sin memoria");
    for (uint32_t i = 0; i < P->nv; i++) {
        const double lx = (double)P->pos[3u * i + 0] * (double)scale + (double)offset[0];
        const double ly = (double)P->pos[3u * i + 1] * (double)scale + (double)offset[1];
        const double lz = (double)P->pos[3u * i + 2] * (double)scale + (double)offset[2];
        const uint32_t d = ov + i;
        M->pos[3u * d + 0] = (float)(W[0] * lx + W[1] * ly + W[2] * lz + W[3]);
        M->pos[3u * d + 1] = (float)(W[4] * lx + W[5] * ly + W[6] * lz + W[7]);
        M->pos[3u * d + 2] = (float)(W[8] * lx + W[9] * ly + W[10] * lz + W[11]);
        const double nx = (double)P->nrm[3u * i + 0], ny = (double)P->nrm[3u * i + 1], nz = (double)P->nrm[3u * i + 2];
        const double wx = W[0] * nx + W[1] * ny + W[2] * nz;
        const double wy = W[4] * nx + W[5] * ny + W[6] * nz;
        const double wz = W[8] * nx + W[9] * ny + W[10] * nz;
        const long qx = lrint(fmin(fmax(wx, -1.0), 1.0) * 32767.0);
        const long qy = lrint(fmin(fmax(wy, -1.0), 1.0) * 32767.0);
        const long qz = lrint(fmin(fmax(wz, -1.0), 1.0) * 32767.0);
        M->nrm[3u * d + 0] = (float)qx / 32767.0f;
        M->nrm[3u * d + 1] = (float)qy / 32767.0f;
        M->nrm[3u * d + 2] = (float)qz / 32767.0f;
        M->uv[2u * d + 0] = P->uv[2u * i + 0];
        M->uv[2u * d + 1] = P->uv[2u * i + 1];
        memcpy(M->rgba + 4u * d, P->rgba + 4u * i, 4);
        M->joints[4u * d + 0] = (uint8_t)bone; M->joints[4u * d + 1] = 0;
        M->joints[4u * d + 2] = 0; M->joints[4u * d + 3] = 0;
        M->weights[4u * d + 0] = 4096; M->weights[4u * d + 1] = 0;
        M->weights[4u * d + 2] = 0; M->weights[4u * d + 3] = 0;
    }
    for (uint32_t i = 0; i < P->nt * 3u; i++) M->idx[oi + i] = P->idx[i] + ov;
    for (uint32_t i = 0; i < P->nsec; i++) {
        p11m_section s = P->sec[i];
        s.mat += om; s.first_index += oi; s.first_vertex += ov;
        M->sec[os + i] = s;
    }
    for (uint32_t i = 0; i < P->nmats; i++) {
        M->mats[om + i] = P->mats[i];
        M->mats[om + i].tex = P->mats[i].tex >= 0 ? P->mats[i].tex + (int)ot : -1;
    }
    for (uint32_t i = 0; i < P->ntex; i++) {
        M->tex[ot + i] = P->tex[i];
        M->tex[ot + i].mips = (p11m_mip *)malloc((size_t)P->tex[i].nmips * sizeof(p11m_mip));
        if (!M->tex[ot + i].mips) return fail(err, errlen, "sin memoria");
        for (uint32_t j = 0; j < P->tex[i].nmips; j++) {
            p11m_mip *dst = &M->tex[ot + i].mips[j];
            const p11m_mip *src = &P->tex[i].mips[j];
            dst->w = src->w; dst->h = src->h; dst->len = src->len;
            dst->data = (uint8_t *)malloc(src->len ? src->len : 1u);
            if (!dst->data) return fail(err, errlen, "sin memoria");
            if (src->len) memcpy(dst->data, src->data, src->len);
        }
        M->tex[ot + i].nmips = P->tex[i].nmips;
    }
    M->nv = nv; M->nt = ni / 3u; M->nmats = nm; M->ntex = nt; M->nsec = ns;
    return 0;
}

render_mesh *render_mesh_load_mounted(render_engine *e, const char *body_path, long body_entry,
                                      const render_mount *parts, uint32_t nparts,
                                      char *err, size_t errlen) {
    if (!e || !body_path) { fail(err, errlen, "montaje: argumentos invalidos"); return NULL; }
    p11m_model M;
    if (render_asset_load_p11m(body_path, body_entry, &M, err, errlen) != 0) return NULL;
    if (M.vfmt != 1 || !M.nbones) {
        p11m_model_free(&M);
        fail(err, errlen, "%s: el cuerpo debe ser vfmt 1 con SKEL", body_path);
        return NULL;
    }
    for (uint32_t i = 0; i < nparts; i++) {
        if (!parts[i].path || !parts[i].path[0]) continue;
        p11m_model P;
        if (render_asset_load_p11m(parts[i].path, parts[i].entry_id, &P, err, errlen) != 0) {
            p11m_model_free(&M);
            return NULL;
        }
        if (model_append_mounted(&M, &P, parts[i].bone, parts[i].scale, parts[i].offset, err, errlen) != 0) {
            p11m_model_free(&P);
            p11m_model_free(&M);
            return NULL;
        }
        p11m_model_free(&P);
    }
    return mesh_from_model(e, &M, body_path, err, errlen);
}

static float rd_fl(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }
static int16_t rd_i16(const uint8_t *p) { return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8)); }

static void q_norm(float q[4]) {
    float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l > 1e-12f) { q[0] /= l; q[1] /= l; q[2] /= l; q[3] /= l; }
    else { q[0] = q[1] = q[2] = 0.0f; q[3] = 1.0f; }
}

static void q_slerp(float out[4], const float a[4], const float b[4], float t) {
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float bb[4] = { b[0], b[1], b[2], b[3] };
    if (d < 0.0f) { d = -d; for (int k = 0; k < 4; k++) bb[k] = -bb[k]; }
    if (d > 0.9995f) {
        for (int k = 0; k < 4; k++) out[k] = a[k] * (1.0f - t) + bb[k] * t;
        q_norm(out);
        return;
    }
    float th = acosf(d > 1.0f ? 1.0f : d);
    float sn = sinf(th);
    float w0 = sinf((1.0f - t) * th) / sn, w1 = sinf(t * th) / sn;
    for (int k = 0; k < 4; k++) out[k] = a[k] * w0 + bb[k] * w1;
    q_norm(out);
}

static void mat4_rot_col(float out[16], const float q[4]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    memset(out, 0, 16 * sizeof(float));
    out[0] = 1.0f - 2.0f * (y * y + z * z);
    out[1] = 2.0f * (x * y + z * w);
    out[2] = 2.0f * (x * z - y * w);
    out[4] = 2.0f * (x * y - z * w);
    out[5] = 1.0f - 2.0f * (x * x + z * z);
    out[6] = 2.0f * (y * z + x * w);
    out[8] = 2.0f * (x * z + y * w);
    out[9] = 2.0f * (y * z - x * w);
    out[10] = 1.0f - 2.0f * (x * x + y * y);
    out[15] = 1.0f;
}

static void mat4_trs_col(float out[16], const float t[3], const float q[4], const float s[3]) {
    mat4_rot_col(out, q);
    out[0] *= s[0]; out[1] *= s[0]; out[2] *= s[0];
    out[4] *= s[1]; out[5] *= s[1]; out[6] *= s[1];
    out[8] *= s[2]; out[9] *= s[2]; out[10] *= s[2];
    out[12] = t[0]; out[13] = t[1]; out[14] = t[2];
}

static void frame_quat(const uint8_t *fr, int bone, float q[4]) {
    const uint8_t *p = fr + (bone == 0 ? 0 : 20 + 8 * (bone - 1));
    for (int k = 0; k < 4; k++) q[k] = rd_i16(p + 2 * k) / 32767.0f;
    q_norm(q);
}

uint32_t render_mesh_anim_count(const render_mesh *m) { return m ? m->nclips : 0; }
const char *render_mesh_anim_name(const render_mesh *m, uint32_t i) {
    return (m && i < m->nclips) ? m->clips[i].name : NULL;
}

static void free_mesh_clips(render_mesh *m) {
    for (uint32_t i = 0; i < m->nclips; i++) free(m->clips[i].data);
    free(m->clips);
    m->clips = NULL;
    m->nclips = 0;
}

int render_mesh_load_animation(render_mesh *m, const char *path, char *err, size_t errlen) {
    if (!m || !path) return fail(err, errlen, "anim: argumentos invalidos");
    p11m_model A;
    if (render_asset_load_p11m(path, -1, &A, err, errlen) != 0) return -1;
    if (!A.nclips) { p11m_model_free(&A); return fail(err, errlen, "%s: sin ANIM v2", path); }
    if (A.nbones != m->nbones) { p11m_model_free(&A); return fail(err, errlen, "%s: %u huesos en anim != %u del modelo", path, A.nbones, m->nbones); }
    free_mesh_clips(m);
    m->clips = (render_clip *)calloc(A.nclips, sizeof *m->clips);
    if (!m->clips) { p11m_model_free(&A); return fail(err, errlen, "sin memoria"); }
    m->nclips = A.nclips;
    for (uint32_t i = 0; i < A.nclips; i++) {
        memcpy(m->clips[i].name, A.clips[i].name, 32);
        m->clips[i].flags = A.clips[i].flags;
        m->clips[i].nframes = A.clips[i].nframes;
        m->clips[i].prefix_len = A.clips[i].prefix_len;
        m->clips[i].len = A.clips[i].len;
        m->clips[i].data = (uint8_t *)malloc(A.clips[i].len ? A.clips[i].len : 1u);
        if (!m->clips[i].data) { p11m_model_free(&A); free_mesh_clips(m); return fail(err, errlen, "sin memoria"); }
        if (A.clips[i].len) memcpy(m->clips[i].data, A.clips[i].data, A.clips[i].len);
    }
    p11m_model_free(&A);
    return 0;
}

int render_mesh_pose_animation(render_mesh *m, uint32_t clip_idx, float time, char *err, size_t errlen) {
    if (!m || !m->bmap || !m->bones || clip_idx >= m->nclips) return fail(err, errlen, "anim: clip %u fuera", clip_idx);
    const render_clip *c = &m->clips[clip_idx];
    if (!(c->flags & 1u) || !c->nframes || !c->data) return fail(err, errlen, "anim: clip %u no valido", clip_idx);
    const uint32_t N = c->nframes;
    const size_t fo = (size_t)c->prefix_len + (size_t)N * 164u;
    if (fo + 12 > c->len) return fail(err, errlen, "anim: cola fuera");
    float paso = rd_fl(c->data + fo + 4);
    if (!(paso > 1e-4f && paso < 1.0f)) paso = 1.0f / 30.0f;
    float fpos = time / paso;
    if (fpos < 0.0f) fpos = 0.0f;
    if (fpos > (float)(N - 1u)) fpos = (float)(N - 1u);
    uint32_t k0 = (uint32_t)fpos;
    uint32_t k1 = k0 + 1u < N ? k0 + 1u : k0;
    float a = fpos - (float)k0;
    const uint8_t *f0 = c->data + c->prefix_len + (size_t)k0 * 164u;
    const uint8_t *f1 = c->data + c->prefix_len + (size_t)k1 * 164u;
    float W[64][16], L[16], skin[16];
    uint32_t nb = m->nbones;
    if (nb > 64u) nb = 64u;
    for (uint32_t i = 0; i < nb; i++) {
        const render_bone *b = &m->bones[i];
        float qa[4], qb[4], q[4];
        if (i < 19u) { frame_quat(f0, (int)i, qa); frame_quat(f1, (int)i, qb); q_slerp(q, qa, qb, a); }
        else { memcpy(q, b->r, 16); q_norm(q); }
        float tloc[3] = { b->t[0], b->t[1], b->t[2] };
        if (i == 0) {
            float p0[3] = { rd_fl(f0 + 8), -rd_fl(f0 + 12), rd_fl(f0 + 16) };
            float p1[3] = { rd_fl(f1 + 8), -rd_fl(f1 + 12), rd_fl(f1 + 16) };
            for (int k = 0; k < 3; k++) tloc[k] = p0[k] * (1.0f - a) + p1[k] * a;
        }
        mat4_trs_col(L, tloc, q, b->s);
        if (i == 0) {
            /* FLIP = diag(-1,-1,1) a la derecha: niega columnas 0 y 1 */
            for (int r = 0; r < 3; r++) { L[r * 4 + 0] = -L[r * 4 + 0]; L[r * 4 + 1] = -L[r * 4 + 1]; }
        }
        if (b->parent == 0xFFFFFFFFu || b->parent >= nb) memcpy(W[i], L, 64);
        else mat4_mul_f(W[i], W[b->parent], L);
        mat4_mul_f(skin, W[i], b->inv_bind);
        memcpy((float *)m->bmap + (size_t)i * 16u, skin, 64);
    }
    for (uint32_t i = nb; i < 64u; i++) {
        float *bm = (float *)m->bmap + (size_t)i * 16u;
        memset(bm, 0, 64);
        bm[0] = bm[5] = bm[10] = bm[15] = 1.0f;
    }
    return 0;
}

int render_mesh_has_cloth(const render_mesh *m) {
    return m && m->cloth != NULL;
}

uint32_t render_mesh_cloth_nodes(const render_mesh *m) {
    return m && m->cloth ? p11m_cloth_nodes(m->cloth) : 0;
}

const float *render_mesh_cloth_q(const render_mesh *m) {
    return m && m->cloth ? p11m_cloth_q(m->cloth) : NULL;
}

const float *render_mesh_cloth_wt(const render_mesh *m) {
    return m && m->cloth ? p11m_cloth_node_wt(m->cloth) : NULL;
}

float render_mesh_cloth_unit(const render_mesh *m) {
    return m && m->cloth ? p11m_cloth_unit(m->cloth) : 0.0f;
}

/* Aplica al buffer de vertices mapeado los desplazamientos en reposo que deja la
 * simulacion (la misma idea que el camino CPU de PES 6: pos = reposo + off antes del
 * skinning del shader). Devuelve 1 si la simulacion ejecuto algun paso. */
int render_mesh_cloth_step(render_mesh *m, uint64_t vblank) {
    if (!m || !m->cloth || !m->bmap || !m->vmap) return 0;
    const int ran = p11m_cloth_step(m->cloth, (const float *)m->bmap, vblank);
    if (!ran) return 0;
    render_vertex *v = (render_vertex *)m->vmap;
    const uint32_t nv = p11m_cloth_nv(m->cloth);
    const float *base = p11m_cloth_base_pos(m->cloth);
    const int32_t *map = p11m_cloth_node_of(m->cloth);
    const float *off = p11m_cloth_offsets(m->cloth);
    if (!base || !map || !off) return 0;
    for (uint32_t i = 0; i < nv; i++) {
        const int32_t n = map[i];
        if (n < 0) continue;
        for (int k = 0; k < 3; k++)
            v[i].pos[k] = base[3u * i + (uint32_t)k] + off[3u * (uint32_t)n + (uint32_t)k];
    }
    if (getenv("PES11_CLOTH_LOG")) {
        uint32_t nn = p11m_cloth_nodes(m->cloth);
        const float *q = p11m_cloth_q(m->cloth), *wt = p11m_cloth_node_wt(m->cloth);
        const float unit = p11m_cloth_unit(m->cloth);
        float mx = 0.0f, ex = 0.0f;
        for (uint32_t i = 0; i < nn; i++) {
            const float l = sqrtf(q[3u * i] * q[3u * i] + q[3u * i + 1u] * q[3u * i + 1u] +
                                  q[3u * i + 2u] * q[3u * i + 2u]);
            const float cm = unit > 0 ? l / unit * 100.0f : 0.0f;
            if (cm > mx) mx = cm;
            /* exceso sobre el tope blando de 14 cm * peso (la colision puede empujar mas) */
            const float e = cm - 14.01f * wt[i];
            if (e > ex) ex = e;
        }
        fprintf(stderr, "[cloth] vblank=%llu nodos=%u max=%.2f cm exceso_tope=%.2f cm\n",
                (unsigned long long)vblank, nn, mx, ex);
    }
    return 1;
}

void render_mesh_destroy(render_engine *e, render_mesh *m) {
    if (!m) return;
    p11m_cloth_free(m->cloth);
    if (e && e->dev) {
        for (uint32_t i = 0; i < m->ntex; i++) free_image(e, &m->tex[i].img, &m->tex[i].mem, &m->tex[i].view);
        if (m->vmap && m->vmem) { p_vkUnmapMemory(e->dev, m->vmem); m->vmap = NULL; }
        free_buffer(e, &m->vbuf, &m->vmem);
        free_buffer(e, &m->ibuf, &m->imem);
        free_buffer(e, &m->bbuf, &m->bmem);
    }
    free(m->bones);
    for (uint32_t i = 0; i < m->nclips; i++) free(m->clips[i].data);
    free(m->clips);
    free(m->tex);
    free(m->mat);
    free(m->sec);
    free(m);
}

void render_mesh_bounds(const render_mesh *m, float lo[3], float hi[3]) {
    for (int k = 0; k < 3; k++) { lo[k] = m->lo[k]; hi[k] = m->hi[k]; }
}

render_texture *render_texture_create(render_engine *e, const uint8_t *rgba, int w, int h,
                                      char *err, size_t errlen) {
    if (!e || !rgba || w <= 0 || h <= 0) { fail(err, errlen, "render: textura invalida"); return NULL; }
    render_texture *t = (render_texture *)calloc(1, sizeof *t);
    if (!t) { fail(err, errlen, "sin memoria"); return NULL; }
    if (upload_tex(e, rgba, w, h, 0, t, err, errlen) != 0 ||
        bind_tex2d(e, t, err, errlen) != 0) {
        render_texture_destroy(e, t);
        return NULL;
    }
    return t;
}

void render_texture_destroy(render_engine *e, render_texture *t) {
    if (!t) return;
    if (e && e->dev) free_image(e, &t->img, &t->mem, &t->view);
    free(t);
}

int render_frame_scene_quads(render_engine *e, const render_instance *inst, uint32_t count,
                             const float view_proj[16], const float light_dir[3], float light_strength,
                             const render_quad *quads, uint32_t nquads, char *err, size_t errlen) {
    if (!e) return fail(err, errlen, "render: frame sin motor");
    if (count && (!inst || !view_proj || !light_dir)) return fail(err, errlen, "render: escena invalida");
    if (nquads > e->max_quads) return fail(err, errlen, "render: demasiados quads 2D (%u > %u)", nquads, e->max_quads);
    if (begin_once(e, err, errlen) != 0) return -1;
    VkClearValue clears[2];
    memset(clears, 0, sizeof clears);
    for (int k = 0; k < 4; k++) clears[0].color.float32[k] = e->clear_color[k];
    clears[1].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                  .renderPass = e->rp, .framebuffer = e->fb,
                                  .renderArea = { { 0, 0 }, { (uint32_t)e->width, (uint32_t)e->height } },
                                  .clearValueCount = 2, .pClearValues = clears };
    p_vkCmdBeginRenderPass(e->cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp = { 0.0f, 0.0f, (float)e->width, (float)e->height, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, { (uint32_t)e->width, (uint32_t)e->height } };
    p_vkCmdSetViewport(e->cmd, 0, 1, &vp);
    p_vkCmdSetScissor(e->cmd, 0, 1, &sc);
    VkPipeline cur_pipe = VK_NULL_HANDLE;
    for (uint32_t ii = 0; ii < count; ii++) {
        const render_mesh *m = inst[ii].mesh;
        if (!m) continue;
        if (m->bmap) {
            uint32_t *gd = (uint32_t *)((uint8_t *)m->bmap + 64u * 16u * sizeof(float));
            for (int k = 0; k < 4; k++) gd[k] = e->ge_dither ? e->ge_dither_mat[k] : 0u;
            gd[4] = e->ge_dither ? 1u : 0u;
            gd[5] = e->ge_dither_opaque_only ? 1u : 0u;
            gd[6] = (uint32_t)e->ge_dither_scale;
            gd[7] = (e->ge_dither && e->ge_dither_flip_y) ? (uint32_t)e->height : 0u;
        }
        float mvp[16];
        mat4_mul_f(mvp, view_proj, inst[ii].model);
        VkDeviceSize voff = 0;
        p_vkCmdBindVertexBuffers(e->cmd, 0, 1, &m->vbuf, &voff);
        p_vkCmdBindIndexBuffer(e->cmd, m->ibuf, 0, VK_INDEX_TYPE_UINT32);
        for (uint32_t i = 0; i < m->nsec; i++) {
            const render_section *sec = &m->sec[i];
            const render_material *mat = &m->mat[sec->mat];
            render_pc pc;
            memset(&pc, 0, sizeof pc);
            memcpy(pc.mvp, mvp, sizeof pc.mvp);
            pc.light[0] = light_dir[0]; pc.light[1] = light_dir[1]; pc.light[2] = light_dir[2];
            pc.light[3] = light_strength;
            memcpy(pc.base_color, mat->base_color, sizeof pc.base_color);
            pc.uv_xf[0] = 1.0f; pc.uv_xf[1] = 1.0f;
            pc.uv_xf[2] = 0.0f; pc.uv_xf[3] = 0.0f;
            pc.params[0] = mat->atest_ref / 255.0f;
            /* atest_ref = 0 sin test; 1 = GS ATST GREATER, AREF 0 (descarta alfa 0) */
            pc.params[1] = mat->atest_ref ? 1.0f : 0.0f;
            const VkPipeline want = mat->pipe;
            if (want != cur_pipe) { p_vkCmdBindPipeline(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, want); cur_pipe = want; }
            p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->pl, 0, 1, &mat->set, 0, NULL);
            p_vkCmdPushConstants(e->cmd, e->pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                 0, sizeof pc, &pc);
            p_vkCmdDrawIndexed(e->cmd, sec->count, 1, sec->first, 0, 0);
            e->draws++;
        }
    }
    if (quads && nquads) {
        quad_vertex *qv = (quad_vertex *)e->qvmap;
        for (uint32_t i = 0; i < nquads; i++) {
            const render_quad *q = &quads[i];
            const float x0 = q->x, y0 = q->y, x1 = q->x + q->w, y1 = q->y + q->h;
            const float u0 = q->u0, v0 = q->v0, u1 = q->u1, v1 = q->v1;
            const float r = q->color[0], g = q->color[1], b = q->color[2], a = q->color[3];
            const quad_vertex v[6] = {
                { x0, y0, u0, v0, r, g, b, a }, { x1, y0, u1, v0, r, g, b, a },
                { x1, y1, u1, v1, r, g, b, a }, { x0, y0, u0, v0, r, g, b, a },
                { x1, y1, u1, v1, r, g, b, a }, { x0, y1, u0, v1, r, g, b, a } };
            memcpy(&qv[(size_t)i * 6u], v, sizeof v);
        }
        p_vkCmdBindPipeline(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->pipe2d);
        VkDeviceSize qoff = 0;
        p_vkCmdBindVertexBuffers(e->cmd, 0, 1, &e->qvbuf, &qoff);
        const float size[2] = { (float)e->width, (float)e->height };
        for (uint32_t i = 0; i < nquads; i++) {
            const render_quad *q = &quads[i];
            const VkDescriptorSet set = q->tex ? q->tex->set2d : e->white.set2d;
            p_vkCmdBindDescriptorSets(e->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, e->pl2d, 0, 1, &set, 0, NULL);
            p_vkCmdPushConstants(e->cmd, e->pl2d, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof size, size);
            p_vkCmdDraw(e->cmd, 6, 1, i * 6u, 0);
            e->draws++;
        }
    }
    p_vkCmdEndRenderPass(e->cmd);
    if (e->readback) {
        VkBufferImageCopy bc = { .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0,
                                 .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                                 .imageOffset = { 0, 0, 0 },
                                 .imageExtent = { (uint32_t)e->width, (uint32_t)e->height, 1 } };
        p_vkCmdCopyImageToBuffer(e->cmd, e->color_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 e->rb, 1, &bc);
    }
    if (submit_wait(e, err, errlen) != 0) return -1;
    if (e->readback) {
        const uint8_t *src = (const uint8_t *)e->rb_map;
        const size_t row = (size_t)e->width * 4u;
        for (int y = 0; y < e->height; y++)
            memcpy(e->pixels + (size_t)y * row, src + (size_t)(e->height - 1 - y) * row, row);
    }
    return 0;
}

int render_frame_scene(render_engine *e, const render_instance *inst, uint32_t count,
                       const float view_proj[16], const float light_dir[3], float light_strength,
                       char *err, size_t errlen) {
    return render_frame_scene_quads(e, inst, count, view_proj, light_dir, light_strength,
                                    NULL, 0, err, errlen);
}

int render_frame_2d(render_engine *e, const render_quad *quads, uint32_t nquads,
                    char *err, size_t errlen) {
    const float light_dir[3] = { 0.0f, 1.0f, 0.0f };
    return render_frame_scene_quads(e, NULL, 0, NULL, light_dir, 0.0f, quads, nquads, err, errlen);
}

int render_frame(render_engine *e, const render_mesh *m, const float mvp[16],
                 const float light_dir[3], float light_strength, char *err, size_t errlen) {
    if (!e || !m) return fail(err, errlen, "render: frame sin motor/malla");
    render_instance inst;
    memset(&inst, 0, sizeof inst);
    inst.mesh = m;
    inst.model[0] = inst.model[5] = inst.model[10] = inst.model[15] = 1.0f;
    return render_frame_scene(e, &inst, 1, mvp, light_dir, light_strength, err, errlen);
}

int render_engine_present(render_engine *e, char *err, size_t errlen) {
    if (!e || !e->sc) return fail(err, errlen, "render: present sin swapchain");
    uint32_t idx = 0;
    VkResult r = p_vkAcquireNextImageKHR(e->dev, e->sc, UINT64_MAX, e->acquire_sem, VK_NULL_HANDLE, &idx);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return fail(err, errlen, "vkAcquireNextImageKHR (%d)", (int)r);
    if (idx >= e->sc_n) return fail(err, errlen, "render: imagen de swapchain fuera de rango");
    if (begin_once(e, err, errlen) != 0) return -1;
    img_barrier(e->cmd, e->sc_img[idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageBlit blit = { 0 };
    blit.srcSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.dstSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.srcOffsets[1] = (VkOffset3D){ e->width, e->height, 1 };
    blit.dstOffsets[1] = (VkOffset3D){ (int32_t)e->sc_ext.width, (int32_t)e->sc_ext.height, 1 };
    p_vkCmdBlitImage(e->cmd, e->color_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     e->sc_img[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    img_barrier(e->cmd, e->sc_img[idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_ACCESS_TRANSFER_WRITE_BIT, 0,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    r = p_vkEndCommandBuffer(e->cmd);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkEndCommandBuffer (%d)", (int)r);
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                        .waitSemaphoreCount = 1, .pWaitSemaphores = &e->acquire_sem,
                        .pWaitDstStageMask = &wait_stage,
                        .commandBufferCount = 1, .pCommandBuffers = &e->cmd,
                        .signalSemaphoreCount = 1, .pSignalSemaphores = &e->sc_sem[idx] };
    r = p_vkQueueSubmit(e->queue, 1, &si, VK_NULL_HANDLE);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkQueueSubmit present (%d)", (int)r);
    r = p_vkQueueWaitIdle(e->queue);
    if (r != VK_SUCCESS) return fail(err, errlen, "vkQueueWaitIdle present (%d)", (int)r);
    VkPresentInfoKHR pi = { .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                            .waitSemaphoreCount = 1, .pWaitSemaphores = &e->sc_sem[idx],
                            .swapchainCount = 1, .pSwapchains = &e->sc, .pImageIndices = &idx };
    r = p_vkQueuePresentKHR(e->queue, &pi);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
        return fail(err, errlen, "vkQueuePresentKHR (%d)", (int)r);
    return 0;
}

void render_engine_set_clear_color(render_engine *e, float r, float g, float b, float a) {
    if (!e) return;
    e->clear_color[0] = r; e->clear_color[1] = g; e->clear_color[2] = b; e->clear_color[3] = a;
}

void render_engine_set_ge_dither(render_engine *e, int enable, const uint32_t rows[4],
                                 int opaque_only, int flip_y, int scale) {
    if (!e) return;
    e->ge_dither = enable != 0;
    for (int k = 0; k < 4; k++) e->ge_dither_mat[k] = (rows && enable) ? rows[k] : 0u;
    e->ge_dither_opaque_only = opaque_only != 0;
    e->ge_dither_flip_y = flip_y != 0;
    e->ge_dither_scale = scale > 0 ? scale : 1;
}

void render_engine_set_readback(render_engine *e, int on) { if (e) e->readback = on != 0; }

const uint8_t *render_engine_pixels(const render_engine *e, int *w, int *h) {
    if (w) *w = e ? e->width : 0;
    if (h) *h = e ? e->height : 0;
    return e ? e->pixels : NULL;
}

int render_engine_save_ppm(const render_engine *e, const char *path, char *err, size_t errlen) {
    if (!e || !path) return fail(err, errlen, "render: argumentos invalidos");
    FILE *f = fopen(path, "wb");
    if (!f) return fail(err, errlen, "no puedo escribir %s", path);
    fprintf(f, "P6\n%d %d\n255\n", e->width, e->height);
    const size_t n = (size_t)e->width * (size_t)e->height;
    for (size_t i = 0; i < n; i++) fwrite(e->pixels + i * 4u, 1, 3, f);
    if (fclose(f) != 0) return fail(err, errlen, "error cerrando %s", path);
    return 0;
}

uint64_t render_engine_draw_calls(const render_engine *e) { return e ? e->draws : 0; }

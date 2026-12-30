/* PES2011 — GE rasterization on the GPU through Vulkan (docs/43-vulkan.md, phase 1).
 *
 * This file is #included by ge.c when the host defines PES11_USE_VK and keeps the
 * function names pes11_ge_gl_*, so ge.c and the hosts change as little as possible.
 * The front half -- gl_draw: vertices, state, command merging, gl_settle_opaque --
 * stays in ge.c; the back half is Vulkan:
 *
 *   targets     a VkImage (RGBA8) + a D16 (D32 with the PS2 body) depth image + a framebuffer per guest framebuffer address; one
 *               render pass (LOAD/STORE) for all of them; a pass per run of commands on one target
 *   pipelines   made on demand, keyed by blend / depth / mask / shader variant; viewport, scissor and the
 *               blend constant are dynamic. ATEST and FAST_MOD are specialization constants.
 *   textures    decoded on the CPU as in the GL path, one VkImage each, 4 descriptor sets (the 4 samplers)
 *   frames      two slots, each with a command pool, a vertex buffer and a fence; flush records and submits
 *   present     vkCmdBlitImage from the target to the swapchain image (letterboxed, filtered)
 *
 * Differences that matter: depth is 0..1 (the vertex shader divides by 65535), +y goes down the picture so
 * nothing is flipped, a scissor's origin is the top left. Shaders: shaders/ge.vert, ge.frag, compiled with
 * glslc into ge_vk_spv.h (tools/spv2c.py; runtime/android/CMakeLists.txt).
 *
 * Mid-frame uploads (a new texture, a new target, a read-back) flush and wait for the queue: simple and
 * correct first; making them asynchronous is a later phase.
 */
#if defined(__ANDROID__) || defined(PES11_VK_HEADLESS)      /* headless tests: only for the surface types */
#define VK_USE_PLATFORM_ANDROID_KHR 1
#endif
#define VK_NO_PROTOTYPES 1
#include <stdatomic.h>
#include <time.h>
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#include "ge_vk_spv.h"

/* Vulkan is resolved at run time through the system's libvulkan.so: every call below is a function
 * pointer with the usual name. The port does not load third-party drivers (decision 11/12/2026). */
static PFN_vkAcquireNextImageKHR pf_vkAcquireNextImageKHR;
static PFN_vkAllocateCommandBuffers pf_vkAllocateCommandBuffers;
static PFN_vkAllocateDescriptorSets pf_vkAllocateDescriptorSets;
static PFN_vkFreeDescriptorSets pf_vkFreeDescriptorSets;
static PFN_vkAllocateMemory pf_vkAllocateMemory;
static PFN_vkBeginCommandBuffer pf_vkBeginCommandBuffer;
static PFN_vkBindBufferMemory pf_vkBindBufferMemory;
static PFN_vkBindImageMemory pf_vkBindImageMemory;
static PFN_vkCmdBeginRenderPass pf_vkCmdBeginRenderPass;
static PFN_vkCmdBindDescriptorSets pf_vkCmdBindDescriptorSets;
static PFN_vkCmdBindPipeline pf_vkCmdBindPipeline;
static PFN_vkCmdBindVertexBuffers pf_vkCmdBindVertexBuffers;
static PFN_vkCmdBlitImage pf_vkCmdBlitImage;
static PFN_vkCmdClearAttachments pf_vkCmdClearAttachments;
static PFN_vkCmdClearColorImage pf_vkCmdClearColorImage;
static PFN_vkCmdClearDepthStencilImage pf_vkCmdClearDepthStencilImage;
static PFN_vkCmdCopyBufferToImage pf_vkCmdCopyBufferToImage;
static PFN_vkCmdCopyImageToBuffer pf_vkCmdCopyImageToBuffer;
static PFN_vkCmdDispatch pf_vkCmdDispatch;
static PFN_vkCreateComputePipelines pf_vkCreateComputePipelines;
static PFN_vkCmdDraw pf_vkCmdDraw;
static PFN_vkCmdDrawIndexed pf_vkCmdDrawIndexed;
static PFN_vkCmdBindIndexBuffer pf_vkCmdBindIndexBuffer;
static PFN_vkCmdEndRenderPass pf_vkCmdEndRenderPass;
static PFN_vkCmdPipelineBarrier pf_vkCmdPipelineBarrier;
static PFN_vkCmdPushConstants pf_vkCmdPushConstants;
static PFN_vkCmdSetBlendConstants pf_vkCmdSetBlendConstants;
static PFN_vkCmdSetScissor pf_vkCmdSetScissor;
static PFN_vkCmdSetViewport pf_vkCmdSetViewport;
static PFN_vkCreateAndroidSurfaceKHR pf_vkCreateAndroidSurfaceKHR;
static PFN_vkCreateBuffer pf_vkCreateBuffer;
static PFN_vkCreateCommandPool pf_vkCreateCommandPool;
static PFN_vkCreateDescriptorPool pf_vkCreateDescriptorPool;
static PFN_vkCreateDescriptorSetLayout pf_vkCreateDescriptorSetLayout;
static PFN_vkCreateDevice pf_vkCreateDevice;
static PFN_vkCreateFence pf_vkCreateFence;
static PFN_vkCreateFramebuffer pf_vkCreateFramebuffer;
static PFN_vkCreateGraphicsPipelines pf_vkCreateGraphicsPipelines;
static PFN_vkCreateImage pf_vkCreateImage;
static PFN_vkCreateImageView pf_vkCreateImageView;
static PFN_vkCreateInstance pf_vkCreateInstance;
static PFN_vkCreatePipelineCache pf_vkCreatePipelineCache;
static PFN_vkCreatePipelineLayout pf_vkCreatePipelineLayout;
static PFN_vkCreateRenderPass pf_vkCreateRenderPass;
static PFN_vkCreateSampler pf_vkCreateSampler;
static PFN_vkCreateSemaphore pf_vkCreateSemaphore;
static PFN_vkCreateShaderModule pf_vkCreateShaderModule;
static PFN_vkCreateSwapchainKHR pf_vkCreateSwapchainKHR;
static PFN_vkDestroyBuffer pf_vkDestroyBuffer;
static PFN_vkDestroyFramebuffer pf_vkDestroyFramebuffer;
static PFN_vkDestroyImage pf_vkDestroyImage;
static PFN_vkDestroyImageView pf_vkDestroyImageView;
static PFN_vkDestroyInstance pf_vkDestroyInstance;
static PFN_vkDestroyPipeline pf_vkDestroyPipeline;
static PFN_vkDestroyRenderPass pf_vkDestroyRenderPass;
static PFN_vkDestroySampler pf_vkDestroySampler;
static PFN_vkDestroySemaphore pf_vkDestroySemaphore;
static PFN_vkDestroySurfaceKHR pf_vkDestroySurfaceKHR;
static PFN_vkDestroySwapchainKHR pf_vkDestroySwapchainKHR;
static PFN_vkDeviceWaitIdle pf_vkDeviceWaitIdle;
static PFN_vkEndCommandBuffer pf_vkEndCommandBuffer;
static PFN_vkEnumeratePhysicalDevices pf_vkEnumeratePhysicalDevices;
static PFN_vkFreeCommandBuffers pf_vkFreeCommandBuffers;
static PFN_vkFreeMemory pf_vkFreeMemory;
static PFN_vkGetBufferMemoryRequirements pf_vkGetBufferMemoryRequirements;
static PFN_vkGetDeviceQueue pf_vkGetDeviceQueue;
static PFN_vkGetImageMemoryRequirements pf_vkGetImageMemoryRequirements;
static PFN_vkGetPhysicalDeviceFeatures pf_vkGetPhysicalDeviceFeatures;
static PFN_vkGetPhysicalDeviceMemoryProperties pf_vkGetPhysicalDeviceMemoryProperties;
static PFN_vkGetPhysicalDeviceProperties pf_vkGetPhysicalDeviceProperties;
static PFN_vkGetPhysicalDeviceQueueFamilyProperties pf_vkGetPhysicalDeviceQueueFamilyProperties;
static PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR pf_vkGetPhysicalDeviceSurfaceCapabilitiesKHR;
static PFN_vkGetPhysicalDeviceSurfaceFormatsKHR pf_vkGetPhysicalDeviceSurfaceFormatsKHR;
static PFN_vkGetPhysicalDeviceSurfacePresentModesKHR pf_vkGetPhysicalDeviceSurfacePresentModesKHR;
static PFN_vkGetPhysicalDeviceSurfaceSupportKHR pf_vkGetPhysicalDeviceSurfaceSupportKHR;
static PFN_vkGetSwapchainImagesKHR pf_vkGetSwapchainImagesKHR;
static PFN_vkMapMemory pf_vkMapMemory;
static PFN_vkQueuePresentKHR pf_vkQueuePresentKHR;
static PFN_vkQueueSubmit pf_vkQueueSubmit;
static PFN_vkQueueWaitIdle pf_vkQueueWaitIdle;
static PFN_vkResetCommandPool pf_vkResetCommandPool;
static PFN_vkResetCommandBuffer pf_vkResetCommandBuffer;
static PFN_vkResetFences pf_vkResetFences;
static PFN_vkUnmapMemory pf_vkUnmapMemory;
static PFN_vkUpdateDescriptorSets pf_vkUpdateDescriptorSets;
static PFN_vkWaitForFences pf_vkWaitForFences;
#define vkAcquireNextImageKHR pf_vkAcquireNextImageKHR
#define vkAllocateCommandBuffers pf_vkAllocateCommandBuffers
#define vkAllocateDescriptorSets pf_vkAllocateDescriptorSets
#define vkFreeDescriptorSets pf_vkFreeDescriptorSets
#define vkAllocateMemory pf_vkAllocateMemory
#define vkBeginCommandBuffer pf_vkBeginCommandBuffer
#define vkBindBufferMemory pf_vkBindBufferMemory
#define vkBindImageMemory pf_vkBindImageMemory
#define vkCmdBeginRenderPass pf_vkCmdBeginRenderPass
#define vkCmdBindDescriptorSets pf_vkCmdBindDescriptorSets
#define vkCmdBindPipeline pf_vkCmdBindPipeline
#define vkCmdBindVertexBuffers pf_vkCmdBindVertexBuffers
#define vkCmdBlitImage pf_vkCmdBlitImage
#define vkCmdClearAttachments pf_vkCmdClearAttachments
#define vkCmdClearColorImage pf_vkCmdClearColorImage
#define vkCmdClearDepthStencilImage pf_vkCmdClearDepthStencilImage
#define vkCmdCopyBufferToImage pf_vkCmdCopyBufferToImage
#define vkCmdCopyImageToBuffer pf_vkCmdCopyImageToBuffer
#define vkCmdDispatch pf_vkCmdDispatch
#define vkCreateComputePipelines pf_vkCreateComputePipelines
#define vkCmdDraw pf_vkCmdDraw
#define vkCmdDrawIndexed pf_vkCmdDrawIndexed
#define vkCmdBindIndexBuffer pf_vkCmdBindIndexBuffer
#define vkCmdEndRenderPass pf_vkCmdEndRenderPass
#define vkCmdPipelineBarrier pf_vkCmdPipelineBarrier
#define vkCmdPushConstants pf_vkCmdPushConstants
#define vkCmdSetBlendConstants pf_vkCmdSetBlendConstants
#define vkCmdSetScissor pf_vkCmdSetScissor
#define vkCmdSetViewport pf_vkCmdSetViewport
#define vkCreateAndroidSurfaceKHR pf_vkCreateAndroidSurfaceKHR
#define vkCreateBuffer pf_vkCreateBuffer
#define vkCreateCommandPool pf_vkCreateCommandPool
#define vkCreateDescriptorPool pf_vkCreateDescriptorPool
#define vkCreateDescriptorSetLayout pf_vkCreateDescriptorSetLayout
#define vkCreateDevice pf_vkCreateDevice
#define vkCreateFence pf_vkCreateFence
#define vkCreateFramebuffer pf_vkCreateFramebuffer
#define vkCreateGraphicsPipelines pf_vkCreateGraphicsPipelines
#define vkCreateImage pf_vkCreateImage
#define vkCreateImageView pf_vkCreateImageView
#define vkCreateInstance pf_vkCreateInstance
#define vkCreatePipelineCache pf_vkCreatePipelineCache
#define vkCreatePipelineLayout pf_vkCreatePipelineLayout
#define vkCreateRenderPass pf_vkCreateRenderPass
#define vkCreateSampler pf_vkCreateSampler
#define vkCreateSemaphore pf_vkCreateSemaphore
#define vkCreateShaderModule pf_vkCreateShaderModule
#define vkCreateSwapchainKHR pf_vkCreateSwapchainKHR
#define vkDestroyBuffer pf_vkDestroyBuffer
#define vkDestroyFramebuffer pf_vkDestroyFramebuffer
#define vkDestroyImage pf_vkDestroyImage
#define vkDestroyImageView pf_vkDestroyImageView
#define vkDestroyInstance pf_vkDestroyInstance
#define vkDestroyPipeline pf_vkDestroyPipeline
#define vkDestroyRenderPass pf_vkDestroyRenderPass
#define vkDestroySampler pf_vkDestroySampler
#define vkDestroySemaphore pf_vkDestroySemaphore
#define vkDestroySurfaceKHR pf_vkDestroySurfaceKHR
#define vkDestroySwapchainKHR pf_vkDestroySwapchainKHR
#define vkDeviceWaitIdle pf_vkDeviceWaitIdle
#define vkEndCommandBuffer pf_vkEndCommandBuffer
#define vkEnumeratePhysicalDevices pf_vkEnumeratePhysicalDevices
#define vkFreeCommandBuffers pf_vkFreeCommandBuffers
#define vkFreeMemory pf_vkFreeMemory
#define vkGetBufferMemoryRequirements pf_vkGetBufferMemoryRequirements
#define vkGetDeviceQueue pf_vkGetDeviceQueue
#define vkGetImageMemoryRequirements pf_vkGetImageMemoryRequirements
#define vkGetPhysicalDeviceFeatures pf_vkGetPhysicalDeviceFeatures
#define vkGetPhysicalDeviceMemoryProperties pf_vkGetPhysicalDeviceMemoryProperties
#define vkGetPhysicalDeviceProperties pf_vkGetPhysicalDeviceProperties
#define vkGetPhysicalDeviceQueueFamilyProperties pf_vkGetPhysicalDeviceQueueFamilyProperties
#define vkGetPhysicalDeviceSurfaceCapabilitiesKHR pf_vkGetPhysicalDeviceSurfaceCapabilitiesKHR
#define vkGetPhysicalDeviceSurfaceFormatsKHR pf_vkGetPhysicalDeviceSurfaceFormatsKHR
#define vkGetPhysicalDeviceSurfacePresentModesKHR pf_vkGetPhysicalDeviceSurfacePresentModesKHR
#define vkGetPhysicalDeviceSurfaceSupportKHR pf_vkGetPhysicalDeviceSurfaceSupportKHR
#define vkGetSwapchainImagesKHR pf_vkGetSwapchainImagesKHR
#define vkMapMemory pf_vkMapMemory
#define vkQueuePresentKHR pf_vkQueuePresentKHR
#define vkQueueSubmit pf_vkQueueSubmit
#define vkQueueWaitIdle pf_vkQueueWaitIdle
#define vkResetCommandPool pf_vkResetCommandPool
#define vkResetCommandBuffer pf_vkResetCommandBuffer
#define vkResetFences pf_vkResetFences
#define vkUnmapMemory pf_vkUnmapMemory
#define vkUpdateDescriptorSets pf_vkUpdateDescriptorSets
#define vkWaitForFences pf_vkWaitForFences
static PFN_vkGetInstanceProcAddr pf_gipa;
/* The system's Vulkan loader. PES11_VK_LIB allows forcing another loader (p. ej. el de Android en Termux). */
static int vk_open(void) {
    const char *lib = getenv("PES11_VK_LIB");
    void *h = dlopen(lib && *lib ? lib : "libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "ge_vk: %s not found\n", lib && *lib ? lib : "libvulkan.so"); return -1; }
    pf_gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vkGetInstanceProcAddr");
    if (!pf_gipa) return -1;
    pf_vkCreateInstance = (PFN_vkCreateInstance)pf_gipa(NULL, "vkCreateInstance");
    return pf_vkCreateInstance ? 0 : -1;
}

static void vk_resolve(VkInstance inst) {
    pf_vkAcquireNextImageKHR = (PFN_vkAcquireNextImageKHR)pf_gipa(inst, "vkAcquireNextImageKHR");
    pf_vkAllocateCommandBuffers = (PFN_vkAllocateCommandBuffers)pf_gipa(inst, "vkAllocateCommandBuffers");
    pf_vkAllocateDescriptorSets = (PFN_vkAllocateDescriptorSets)pf_gipa(inst, "vkAllocateDescriptorSets");
    pf_vkFreeDescriptorSets = (PFN_vkFreeDescriptorSets)pf_gipa(inst, "vkFreeDescriptorSets");
    pf_vkAllocateMemory = (PFN_vkAllocateMemory)pf_gipa(inst, "vkAllocateMemory");
    pf_vkBeginCommandBuffer = (PFN_vkBeginCommandBuffer)pf_gipa(inst, "vkBeginCommandBuffer");
    pf_vkBindBufferMemory = (PFN_vkBindBufferMemory)pf_gipa(inst, "vkBindBufferMemory");
    pf_vkBindImageMemory = (PFN_vkBindImageMemory)pf_gipa(inst, "vkBindImageMemory");
    pf_vkCmdBeginRenderPass = (PFN_vkCmdBeginRenderPass)pf_gipa(inst, "vkCmdBeginRenderPass");
    pf_vkCmdBindDescriptorSets = (PFN_vkCmdBindDescriptorSets)pf_gipa(inst, "vkCmdBindDescriptorSets");
    pf_vkCmdBindPipeline = (PFN_vkCmdBindPipeline)pf_gipa(inst, "vkCmdBindPipeline");
    pf_vkCmdBindVertexBuffers = (PFN_vkCmdBindVertexBuffers)pf_gipa(inst, "vkCmdBindVertexBuffers");
    pf_vkCmdBlitImage = (PFN_vkCmdBlitImage)pf_gipa(inst, "vkCmdBlitImage");
    pf_vkCmdClearAttachments = (PFN_vkCmdClearAttachments)pf_gipa(inst, "vkCmdClearAttachments");
    pf_vkCmdClearColorImage = (PFN_vkCmdClearColorImage)pf_gipa(inst, "vkCmdClearColorImage");
    pf_vkCmdClearDepthStencilImage = (PFN_vkCmdClearDepthStencilImage)pf_gipa(inst, "vkCmdClearDepthStencilImage");
    pf_vkCmdCopyBufferToImage = (PFN_vkCmdCopyBufferToImage)pf_gipa(inst, "vkCmdCopyBufferToImage");
    pf_vkCmdCopyImageToBuffer = (PFN_vkCmdCopyImageToBuffer)pf_gipa(inst, "vkCmdCopyImageToBuffer");
    pf_vkCmdDispatch = (PFN_vkCmdDispatch)pf_gipa(inst, "vkCmdDispatch");
    pf_vkCreateComputePipelines = (PFN_vkCreateComputePipelines)pf_gipa(inst, "vkCreateComputePipelines");
    pf_vkCmdDraw = (PFN_vkCmdDraw)pf_gipa(inst, "vkCmdDraw");
    pf_vkCmdDrawIndexed = (PFN_vkCmdDrawIndexed)pf_gipa(inst, "vkCmdDrawIndexed");
    pf_vkCmdBindIndexBuffer = (PFN_vkCmdBindIndexBuffer)pf_gipa(inst, "vkCmdBindIndexBuffer");
    pf_vkCmdEndRenderPass = (PFN_vkCmdEndRenderPass)pf_gipa(inst, "vkCmdEndRenderPass");
    pf_vkCmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)pf_gipa(inst, "vkCmdPipelineBarrier");
    pf_vkCmdPushConstants = (PFN_vkCmdPushConstants)pf_gipa(inst, "vkCmdPushConstants");
    pf_vkCmdSetBlendConstants = (PFN_vkCmdSetBlendConstants)pf_gipa(inst, "vkCmdSetBlendConstants");
    pf_vkCmdSetScissor = (PFN_vkCmdSetScissor)pf_gipa(inst, "vkCmdSetScissor");
    pf_vkCmdSetViewport = (PFN_vkCmdSetViewport)pf_gipa(inst, "vkCmdSetViewport");
    pf_vkCreateAndroidSurfaceKHR = (PFN_vkCreateAndroidSurfaceKHR)pf_gipa(inst, "vkCreateAndroidSurfaceKHR");
    pf_vkCreateBuffer = (PFN_vkCreateBuffer)pf_gipa(inst, "vkCreateBuffer");
    pf_vkCreateCommandPool = (PFN_vkCreateCommandPool)pf_gipa(inst, "vkCreateCommandPool");
    pf_vkCreateDescriptorPool = (PFN_vkCreateDescriptorPool)pf_gipa(inst, "vkCreateDescriptorPool");
    pf_vkCreateDescriptorSetLayout = (PFN_vkCreateDescriptorSetLayout)pf_gipa(inst, "vkCreateDescriptorSetLayout");
    pf_vkCreateDevice = (PFN_vkCreateDevice)pf_gipa(inst, "vkCreateDevice");
    pf_vkCreateFence = (PFN_vkCreateFence)pf_gipa(inst, "vkCreateFence");
    pf_vkCreateFramebuffer = (PFN_vkCreateFramebuffer)pf_gipa(inst, "vkCreateFramebuffer");
    pf_vkCreateGraphicsPipelines = (PFN_vkCreateGraphicsPipelines)pf_gipa(inst, "vkCreateGraphicsPipelines");
    pf_vkCreateImage = (PFN_vkCreateImage)pf_gipa(inst, "vkCreateImage");
    pf_vkCreateImageView = (PFN_vkCreateImageView)pf_gipa(inst, "vkCreateImageView");
    pf_vkCreatePipelineCache = (PFN_vkCreatePipelineCache)pf_gipa(inst, "vkCreatePipelineCache");
    pf_vkCreatePipelineLayout = (PFN_vkCreatePipelineLayout)pf_gipa(inst, "vkCreatePipelineLayout");
    pf_vkCreateRenderPass = (PFN_vkCreateRenderPass)pf_gipa(inst, "vkCreateRenderPass");
    pf_vkCreateSampler = (PFN_vkCreateSampler)pf_gipa(inst, "vkCreateSampler");
    pf_vkCreateSemaphore = (PFN_vkCreateSemaphore)pf_gipa(inst, "vkCreateSemaphore");
    pf_vkCreateShaderModule = (PFN_vkCreateShaderModule)pf_gipa(inst, "vkCreateShaderModule");
    pf_vkCreateSwapchainKHR = (PFN_vkCreateSwapchainKHR)pf_gipa(inst, "vkCreateSwapchainKHR");
    pf_vkDestroyBuffer = (PFN_vkDestroyBuffer)pf_gipa(inst, "vkDestroyBuffer");
    pf_vkDestroyFramebuffer = (PFN_vkDestroyFramebuffer)pf_gipa(inst, "vkDestroyFramebuffer");
    pf_vkDestroyImage = (PFN_vkDestroyImage)pf_gipa(inst, "vkDestroyImage");
    pf_vkDestroyImageView = (PFN_vkDestroyImageView)pf_gipa(inst, "vkDestroyImageView");
    pf_vkDestroyInstance = (PFN_vkDestroyInstance)pf_gipa(inst, "vkDestroyInstance");
    pf_vkDestroyPipeline = (PFN_vkDestroyPipeline)pf_gipa(inst, "vkDestroyPipeline");
    pf_vkDestroyRenderPass = (PFN_vkDestroyRenderPass)pf_gipa(inst, "vkDestroyRenderPass");
    pf_vkDestroySampler = (PFN_vkDestroySampler)pf_gipa(inst, "vkDestroySampler");
    pf_vkDestroySemaphore = (PFN_vkDestroySemaphore)pf_gipa(inst, "vkDestroySemaphore");
    pf_vkDestroySurfaceKHR = (PFN_vkDestroySurfaceKHR)pf_gipa(inst, "vkDestroySurfaceKHR");
    pf_vkDestroySwapchainKHR = (PFN_vkDestroySwapchainKHR)pf_gipa(inst, "vkDestroySwapchainKHR");
    pf_vkDeviceWaitIdle = (PFN_vkDeviceWaitIdle)pf_gipa(inst, "vkDeviceWaitIdle");
    pf_vkEndCommandBuffer = (PFN_vkEndCommandBuffer)pf_gipa(inst, "vkEndCommandBuffer");
    pf_vkEnumeratePhysicalDevices = (PFN_vkEnumeratePhysicalDevices)pf_gipa(inst, "vkEnumeratePhysicalDevices");
    pf_vkFreeCommandBuffers = (PFN_vkFreeCommandBuffers)pf_gipa(inst, "vkFreeCommandBuffers");
    pf_vkFreeMemory = (PFN_vkFreeMemory)pf_gipa(inst, "vkFreeMemory");
    pf_vkGetBufferMemoryRequirements = (PFN_vkGetBufferMemoryRequirements)pf_gipa(inst, "vkGetBufferMemoryRequirements");
    pf_vkGetDeviceQueue = (PFN_vkGetDeviceQueue)pf_gipa(inst, "vkGetDeviceQueue");
    pf_vkGetImageMemoryRequirements = (PFN_vkGetImageMemoryRequirements)pf_gipa(inst, "vkGetImageMemoryRequirements");
    pf_vkGetPhysicalDeviceFeatures = (PFN_vkGetPhysicalDeviceFeatures)pf_gipa(inst, "vkGetPhysicalDeviceFeatures");
    pf_vkGetPhysicalDeviceMemoryProperties = (PFN_vkGetPhysicalDeviceMemoryProperties)pf_gipa(inst, "vkGetPhysicalDeviceMemoryProperties");
    pf_vkGetPhysicalDeviceProperties = (PFN_vkGetPhysicalDeviceProperties)pf_gipa(inst, "vkGetPhysicalDeviceProperties");
    pf_vkGetPhysicalDeviceQueueFamilyProperties = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)pf_gipa(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    pf_vkGetPhysicalDeviceSurfaceCapabilitiesKHR = (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)pf_gipa(inst, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    pf_vkGetPhysicalDeviceSurfaceFormatsKHR = (PFN_vkGetPhysicalDeviceSurfaceFormatsKHR)pf_gipa(inst, "vkGetPhysicalDeviceSurfaceFormatsKHR");
    pf_vkGetPhysicalDeviceSurfacePresentModesKHR = (PFN_vkGetPhysicalDeviceSurfacePresentModesKHR)pf_gipa(inst, "vkGetPhysicalDeviceSurfacePresentModesKHR");
    pf_vkGetPhysicalDeviceSurfaceSupportKHR = (PFN_vkGetPhysicalDeviceSurfaceSupportKHR)pf_gipa(inst, "vkGetPhysicalDeviceSurfaceSupportKHR");
    pf_vkGetSwapchainImagesKHR = (PFN_vkGetSwapchainImagesKHR)pf_gipa(inst, "vkGetSwapchainImagesKHR");
    pf_vkMapMemory = (PFN_vkMapMemory)pf_gipa(inst, "vkMapMemory");
    pf_vkQueuePresentKHR = (PFN_vkQueuePresentKHR)pf_gipa(inst, "vkQueuePresentKHR");
    pf_vkQueueSubmit = (PFN_vkQueueSubmit)pf_gipa(inst, "vkQueueSubmit");
    pf_vkQueueWaitIdle = (PFN_vkQueueWaitIdle)pf_gipa(inst, "vkQueueWaitIdle");
    pf_vkResetCommandPool = (PFN_vkResetCommandPool)pf_gipa(inst, "vkResetCommandPool");
    pf_vkResetCommandBuffer = (PFN_vkResetCommandBuffer)pf_gipa(inst, "vkResetCommandBuffer");
    pf_vkResetFences = (PFN_vkResetFences)pf_gipa(inst, "vkResetFences");
    pf_vkUnmapMemory = (PFN_vkUnmapMemory)pf_gipa(inst, "vkUnmapMemory");
    pf_vkUpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)pf_gipa(inst, "vkUpdateDescriptorSets");
    pf_vkWaitForFences = (PFN_vkWaitForFences)pf_gipa(inst, "vkWaitForFences");
}

enum {
    GLX_CLEAR    = 1,                /* a frame's full-screen clear is a clear, not a draw */
    GLX_OPAQUE   = 2,                /* draws that can't show through lose blending and alpha test */
    GLX_FAST_MOD = 4,                /* a short shader for the commonest draw */
};
static int g_glx = GLX_CLEAR | GLX_OPAQUE | GLX_FAST_MOD;
/* Vertex ring: a mid-frame wrap waits the GPU (a hitch); growing it does not. Counted for the log. */
static unsigned g_vwrap, g_vgrow;
/* PES11_VK_LOAD: lo que cuesta subir texturas y crear pipelines, para el log de tirones. */
static _Atomic uint64_t g_load[4];           /* texturas, usec, pipelines, usec */
static uint64_t vk_usec(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}
static void vk_load_add(int what, uint64_t since) {
    atomic_fetch_add(&g_load[what], 1);
    atomic_fetch_add(&g_load[what + 1], vk_usec() - since);
}
void pes11_vk_load_stats(uint64_t out[4]) {
    for (int i = 0; i < 4; i++) out[i] = atomic_load(&g_load[i]);
}
void pes11_vk_vb_stats(unsigned *wraps, unsigned *grows) { *wraps = g_vwrap; *grows = g_vgrow; }
#define GL_MAX_TARGETS  8
#define GL_TEX_CACHE    1024
/* Descriptor sets: 24 per texture (clamp u/v, linear; no mips, mips, mips with linear minification), and the pool must also hold the
 * sets of the overlay's picture, the dummy and the font, one group each. It was sized for 1024 + 2, so
 * those three took the headroom and, once a mode had streamed a thousand textures (the Master
 * League: crests, menus), the last ones got no sets at all: vkAllocateDescriptorSets returned
 * VK_ERROR_OUT_OF_POOL_MEMORY and the draws bound set 0, i.e. other pictures (docs/43 §sets). */
#define VK_DS_PER_TEX   24
#define VK_DS_TOTAL     (VK_DS_PER_TEX * (GL_TEX_CACHE + 8))
#define GL_MAX_VERTS    (MAX_VERTS * 10)  /* one frame, as triangles (18 MB) */
/* 10/12/2026: the smaller buffers (2 frames, 8 MB of staging) bought RAM at the price of stalls, and
 * the user prefers smoothness and temperature over memory. Back to three frames in flight (a late
 * frame has one more slot before it waits) and 24 MB of staging per slot (a load does not wrap the
 * ring and wait the queue). The vertex buffer grows on demand (gl_flush), so it is never a wait. */
#define VK_NFRAMES      3
#define VK_TSTAGE_BYTES ((VkDeviceSize)8 << 20)    /* texture staging per frame slot (a big one takes the slow path) */
#define VK_VBUF_BYTES   ((VkDeviceSize)sizeof(gl_vert) * GL_MAX_VERTS)
#define GL_MAX_IDX      GL_MAX_VERTS          /* indices (GPU vertex pull) per flush */
#define GL_MAX_RAW      ((uint32_t)16 << 20)  /* raw PSP vertices per flush */
#define VK_MAX_PIPES    4096          /* grown on demand; never wiped (each new one is a compile) */
#define VK_MAX_SC       8
#define OV_STRIDE       40                /* the touch controls' vertex: 10 floats (main.c ov_vert) */

/* The vertex the GPU sees. x/y/z/w are clip space, or the model position (w = 1) with the hardware
 * transform on; wt/nrm are the skinning weights and the model normal for its second stage. */
typedef struct {
    float x, y, z, w, u, v;
    uint32_t col;
    float fog;
    uint8_t wt[8];               /* weights 0..7, 0..255 (PES11_GPU_XFORM=2) */
    int16_t nrm[4];              /* the model normal, 16-bit signed */
} gl_vert;

typedef struct {
    uint32_t addr;
    int valid, w, h;
    int depth_valid;                 /* the depth buffer was stored by the pass before (else it is cleared, not loaded) */
    VkImage color, depth;
    VkDeviceMemory cmem, dmem;
    VkImageView cview, dview;
    VkFramebuffer fb;
    uint64_t drawn_at;
} gl_target;

typedef struct {
    int img_valid;
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkDescriptorSet set[VK_DS_PER_TEX];   /* clamp u, clamp v, linear; + 8 mipmapped, + 16 linear minification */
    int levels;
    int iw, ih;
    uint32_t addr, clut_hash, data_hash;
    int w, h, fmt, bufw, swizzled;
    uint64_t used_at;
    int slab;                        /* 1 + the texture slab holding the image (0: it has its own memory) */
    VkDeviceSize soff, ssize;
    uint64_t queued;                 /* g_flush_seq when a queued draw last used it */
    int opaque;
} gl_tex;

/* Push constants, the state of one draw. `xm`/`gx` are the hardware vertex transform (docs/43):
 * with gx.x != 0 a_pos is a model-space position and the vertex shader multiplies it by xm. */
typedef struct {
    float xf[4], zw[4], ts[4];
    int32_t tm[4], at[4];
    float env2[4];
    uint32_t dither[4];
    uint32_t raw[4];                 /* x: byte offset of the draw's raw vertices; y: vertex stride */
} vk_pc;
/* What the device takes; == sizeof(vk_pc) unless it is one of the rare ones with 128 bytes. */
static uint32_t g_pc_bytes = sizeof(vk_pc);

typedef struct {
    int blend, eq, src, dst, cmask, ztest, zfunc, zwrite, variant;
} vk_key;

enum { PROG_ATEST = 1, PROG_FAST = 2, PROG_COUNT = 4,
       PROG_CULL_BACK = 4, PROG_CULL_FRONT = 8,
       PROG_PULL = 16, PROG_STRIP = 32, PROG_FAN = 64,
       PROG_P11VK = 128, PROG_P11VK3D = 256 };              /* shaders 2D de P11VK (runtime/render/shaders/ui2d.*) */  /* pipeline state, in vk_key.variant: the saved key lists keep their size */

typedef struct {
    VkCommandPool pool;
    VkFence fence;
    VkBuffer vbuf, stage, tstage;
    VkBuffer rawbuf, idx16buf, idx32buf;
    VkDeviceMemory vmem, smem, tmem;
    VkDeviceMemory rawmem, idx16mem, idx32mem;
    void *vmap, *smap, *tmap;
    void *rawmap, *idx16map, *idx32map;
    VkDeviceSize voff, ssize, toff, vsize;
    VkDeviceSize rawsize, idx16size, idx32size;
    int direct_started;
    VkDeviceSize xoff;               /* bytes written so far */
    VkCommandBuffer upcb;            /* the frame's texture uploads: one command buffer, one submit */
    VkCommandBuffer dcb[8];          /* the draws' command buffers, made once and reused: allocating them
                                      * from the pool every frame left the Adreno driver's host memory
                                      * growing ~2,4 MB/s (PES11_VK_STATS) */
    int dcb_n;
    VkCommandBuffer pcb;             /* the present: the same, one per frame slot */
    VkFence ufence;
    VkDescriptorSet set1;            /* set 1: the transform blocks and the raw vertex buffer */
    VkDescriptorSet tex_set;         /* the texture decode compute shader's staging buffer */
    int up_open, up_pending;
    int ready;
} vk_frame;

static struct {
    int on, scale, ready;
    int wide, wide_max;
    int smooth_tex, smooth_present;
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue queue;
    uint32_t qfam;
    VkPhysicalDeviceMemoryProperties mem;
    int depth_clamp;
    VkSurfaceKHR surf;
    VkSwapchainKHR sc;
    VkFormat sc_fmt;
    VkExtent2D sc_ext;
    uint32_t sc_n;
    VkImage sc_img[VK_MAX_SC];
    VkSemaphore sc_done[VK_MAX_SC];
    VkSemaphore acquire;
    VkRenderPass rp;                 /* load both, store both: the one pipelines and framebuffers are made with */
    VkRenderPass rpv[8];             /* its compatible variants, see vk_rp_index */
    VkDescriptorSetLayout dsl;
    VkDescriptorSetLayout dsl1;
    VkPipelineLayout pl;
    VkDescriptorPool dpool;
    VkShaderModule vs, fs, vs_pull;
    VkShaderModule ui_vs, ui_vs_pull, ui_fs;     /* P11VK 2D */
    VkShaderModule p3_vs, p3_vs_pull, p3_fs;     /* P11VK 3D */
    VkShaderModule tex_cs;           /* GPU texture decode (ge_tex.comp) */
    VkDescriptorSetLayout tex_dsl;
    VkPipelineLayout tex_pl;
    VkPipeline tex_pipe;
    VkPipelineCache pcache;          /* compiled shaders kept in this run and the previous .keys */
    VkSampler sampler[VK_DS_PER_TEX];
    VkPipeline *pipe;
    vk_key *pkey;
    int npipes_cap;
    int npipes;
    vk_frame fr[VK_NFRAMES];
    int fidx;
    VkCommandPool once_pool;
    VkBuffer tstage;
    VkDeviceMemory tstage_mem;
    void *tstage_map;
    VkDeviceSize tstage_size;
    VkBuffer rbuf;
    VkDeviceMemory rbuf_mem;
    void *rbuf_map;
    VkDeviceSize rbuf_size;
    VkImage cpu_img;                 /* the picture presented from memory (menu, intro) */
    VkDeviceMemory cpu_mem;
    int cpu_w, cpu_h;
    gl_tex dummy, font;              /* a white texel; the touch controls' lettering (distance field) */
    VkImageView sc_view[VK_MAX_SC];  /* the touch controls are drawn onto the swapchain image */
    VkFramebuffer sc_fb[VK_MAX_SC];
    VkRenderPass ov_rp;
    VkPipelineLayout ov_pl;
    VkBuffer xfbuf;                  /* the skinned draws' blocks (docs/43) */
    VkDeviceMemory xfmem;
    void *xfmap;
    VkPipeline ov_pipe, ov_alpha_pipe;
    VkShaderModule ov_vs, ov_fs;
    VkSampler font_samp;
    int rot;                         /* pre-rotated swapchain: 0 none, 1/2/3 = ROTATE_90/180/270 */
    int lg_w, lg_h;                  /* the window as the player holds the phone (what the host draws in) */
    gl_tex rtex;                     /* the letterboxed picture, upright, in lg_w x lg_h: turned onto the swapchain by a quad */
    int rtex_w, rtex_h;
    struct {                         /* the picture blitted to the window and not yet presented (pes11_vk_swap) */
        int active, in_ov;
        VkCommandBuffer cb;
        uint32_t idx;
    } pend;
    gl_target target[GL_MAX_TARGETS];
    gl_tex tex[GL_TEX_CACHE];
    char gpu_name[128];               /* VkPhysicalDeviceProperties.deviceName */
    uint64_t tick;
    uint64_t draws, prims, tex_uploads, target_switches;
    uint64_t pull_prims, pull_idx, pull_raw, pull_idx16, pull_idx32;
    uint64_t pull_cache_hits, pull_cache_fresh;
    uint64_t pull_indexed, pull_morph1, pull_morph_many;
    uint64_t tex_gpu_uploads;
    gl_vert *verts;
} G;

void *pes11_vk_window;                /* the ANativeWindow, set by the host before pes11_ge_gl_enable */

static void gl_flush(void);
static void pull_cache_drop(void);
static void vk_frame_ready(void);
#include "ge_perfil.h"
void pes11_vk_swap(void);

#define VKOK(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { fprintf(stderr, "ge_vk: %s failed (%d) at %s:%d\n", #x, (int)_r, __FILE__, __LINE__); return -1; } } while (0)
#define VKOKV(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { fprintf(stderr, "ge_vk: %s failed (%d) at %s:%d\n", #x, (int)_r, __FILE__, __LINE__); return; } } while (0)

static int vk_memtype(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < G.mem.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (G.mem.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}

static int vk_make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer *b, VkDeviceMemory *m, void **map) {
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VKOK(vkCreateBuffer(G.dev, &bi, NULL, b));
    VkMemoryRequirements rq;
    vkGetBufferMemoryRequirements(G.dev, *b, &rq);
    /* Cached host memory when the device has it: the vertex buffer and the draw blocks are written
     * every frame, and uncached (write-combined) writes are ~6x slower (docs/43). */
    int t = vk_memtype(rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (t < 0) t = vk_memtype(rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (t < 0) return -1;
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = rq.size; ai.memoryTypeIndex = (uint32_t)t;
    VKOK(vkAllocateMemory(G.dev, &ai, NULL, m));
    VKOK(vkBindBufferMemory(G.dev, *b, *m, 0));
    VKOK(vkMapMemory(G.dev, *m, 0, VK_WHOLE_SIZE, 0, map));
    return 0;
}

static void vk_free_buffer(VkBuffer *b, VkDeviceMemory *m) {
    if (*b) vkDestroyBuffer(G.dev, *b, NULL);
    if (*m) { vkUnmapMemory(G.dev, *m); vkFreeMemory(G.dev, *m, NULL); }
    *b = VK_NULL_HANDLE; *m = VK_NULL_HANDLE;
}

static int vk_make_image_mips(int w, int h, int levels, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                              VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = fmt; ii.extent.width = (uint32_t)w; ii.extent.height = (uint32_t)h; ii.extent.depth = 1;
    ii.mipLevels = (uint32_t)levels; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VKOK(vkCreateImage(G.dev, &ii, NULL, img));
    VkMemoryRequirements rq;
    vkGetImageMemoryRequirements(G.dev, *img, &rq);
    int t = vk_memtype(rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (t < 0) t = vk_memtype(rq.memoryTypeBits, 0);
    if (t < 0) return -1;
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = rq.size; ai.memoryTypeIndex = (uint32_t)t;
    VKOK(vkAllocateMemory(G.dev, &ai, NULL, mem));
    VKOK(vkBindImageMemory(G.dev, *img, *mem, 0));
    if (view) {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = *img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = fmt;
        vi.subresourceRange.aspectMask = aspect; vi.subresourceRange.levelCount = (uint32_t)levels; vi.subresourceRange.layerCount = 1;
        VKOK(vkCreateImageView(G.dev, &vi, NULL, view));
    }
    return 0;
}

static int vk_make_image(int w, int h, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                         VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
    return vk_make_image_mips(w, h, 1, fmt, usage, aspect, img, mem, view);
}

static void vk_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
                       VkPipelineStageFlags s0, VkAccessFlags a0, VkPipelineStageFlags s1, VkAccessFlags a1) {
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.srcAccessMask = a0; b.dstAccessMask = a1; b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img; b.subresourceRange.aspectMask = aspect; b.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS; b.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(cb, s0, s1, 0, 0, NULL, 0, NULL, 1, &b);
}

/* A one-off command buffer, run to completion. Used for uploads, new targets and read-backs. */
static VkCommandBuffer vk_once_begin(void) {
    VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    ai.commandPool = G.once_pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
    VkCommandBuffer cb;
    if (vkAllocateCommandBuffers(G.dev, &ai, &cb) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    return cb;
}

static void vk_once_end(VkCommandBuffer cb) {
    vkEndCommandBuffer(cb);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    vkQueueSubmit(G.queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(G.queue);
    vkFreeCommandBuffers(G.dev, G.once_pool, 1, &cb);
}

static int vk_ensure(VkBuffer *b, VkDeviceMemory *m, void **map, VkDeviceSize *have, VkDeviceSize need, VkBufferUsageFlags usage) {
    if (*have >= need) return 0;
    vkDeviceWaitIdle(G.dev);
    vk_free_buffer(b, m);
    *have = 0;
    if (vk_make_buffer(need, usage, b, m, map) != 0) return -1;
    *have = need;
    return 0;
}

#define COLOR_FMT VK_FORMAT_R8G8B8A8_UNORM
/* D16 como la PSP (dorsales y escudos empatan en profundidad con la camiseta). Con el cuerpo PS2,
 * 32 bits: a distancia D16 no separa su piel de la ropa que la cubre. */
static int cp_on(void);                                /* ge_cuerpo.c */
#define DEPTH_FMT (cp_on() ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_D16_UNORM)

static int gl_make_target(gl_target *t, int w, int h) {
    memset(t, 0, sizeof *t);
    t->w = w; t->h = h;
    if (vk_make_image(w, h, COLOR_FMT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                      VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                      &t->color, &t->cmem, &t->cview) != 0) return -1;
    if (vk_make_image(w, h, DEPTH_FMT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      VK_IMAGE_ASPECT_DEPTH_BIT, &t->depth, &t->dmem, &t->dview) != 0) return -1;
    VkImageView att[2] = { t->cview, t->dview };
    VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    fi.renderPass = G.rp; fi.attachmentCount = 2; fi.pAttachments = att; fi.width = (uint32_t)w; fi.height = (uint32_t)h; fi.layers = 1;
    VKOK(vkCreateFramebuffer(G.dev, &fi, NULL, &t->fb));
    /* black, alpha 1, depth 1: then into the layouts the render pass expects */
    VkCommandBuffer cb = vk_once_begin();
    if (!cb) return -1;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    vk_barrier(cb, t->depth, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkClearColorValue cc = { { 0, 0, 0, 1 } };
    VkImageSubresourceRange cr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 }, dr = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
    VkClearDepthStencilValue dc = { 1.0f, 0 };
    vkCmdClearDepthStencilImage(cb, t->depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &dr);
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    vk_barrier(cb, t->depth, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
               VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    vk_once_end(cb);
    t->valid = 1;
    t->depth_valid = 1;
    return 0;
}

static void gl_drop_target(gl_target *t) {
    pull_cache_drop();
    if (t->fb) vkDestroyFramebuffer(G.dev, t->fb, NULL);
    if (t->cview) vkDestroyImageView(G.dev, t->cview, NULL);
    if (t->dview) vkDestroyImageView(G.dev, t->dview, NULL);
    if (t->color) vkDestroyImage(G.dev, t->color, NULL);
    if (t->depth) vkDestroyImage(G.dev, t->depth, NULL);
    if (t->cmem) vkFreeMemory(G.dev, t->cmem, NULL);
    if (t->dmem) vkFreeMemory(G.dev, t->dmem, NULL);
    memset(t, 0, sizeof *t);
}

static void gl_drop_all_targets(void) {
    gl_flush();
    vkDeviceWaitIdle(G.dev);
    for (int i = 0; i < GL_MAX_TARGETS; i++) gl_drop_target(&G.target[i]);
}

static void vk_make_samplers(void) {
    for (int i = 0; i < VK_DS_PER_TEX; i++) {
        VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = (G.smooth_tex || (i & 4)) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        /* mipmapped (i >= 8): minified as the draw asks (TEXFILTER bit 0): nearest, or linear (i >= 16),
         * blended between levels */
        if (i >= 8 && i < 16 && !G.smooth_tex) si.minFilter = VK_FILTER_NEAREST;
        if (i >= 16) si.minFilter = VK_FILTER_LINEAR;
        si.mipmapMode = i >= 8 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = (i & 1) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeV = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.maxLod = i >= 8 ? 8.0f : 0.25f;
        vkCreateSampler(G.dev, &si, NULL, &G.sampler[i]);
    }
}

/* ---- the skinned draws' block (docs/43) ----
 * One host-visible buffer with a fixed region per frame. Every skinned draw of a flush gets a block
 * with its bones, lights and fog, and the draw binds it with a dynamic offset: no descriptor set is
 * touched per draw. */
#define VK_XF_BLOCK  1280            /* 320 floats: XF_BLOCK_FLOATS (ge.c) */
/* One ring for every frame: block 0 is kept zero (a draw with no transform reads it as "mode 0")
 * and each flush takes the blocks after the last. It wraps only when the GPU is done with it. */
#define VK_XF_RING   ((VkDeviceSize)VK_XF_BLOCK * (XF_MAX_BLOCKS + 1))
static VkDeviceSize g_xf_used = VK_XF_BLOCK;   /* first free block */
static int g_xf_wraps, g_xf_warn;

static void vk_write_sets(gl_tex *e) {
    for (int i = 0; i < VK_DS_PER_TEX; i++) {
        VkDescriptorImageInfo di = { G.sampler[i], e->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = e->set[i]; w.dstBinding = 0; w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &di;
        vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
    }
}

/* Set 1: binding 0 the transform block (dynamic offset), binding 1 the frame slot's vertex buffer
 * read as raw bytes by ge_pull.vert. One set per frame slot: the buffer changes with the slot. */
static void vk_write_frame_set1(vk_frame *f) {
    VkDescriptorBufferInfo b0 = { G.xfbuf, 0, VK_XF_BLOCK };
    VkDescriptorBufferInfo b1 = { f->rawbuf, 0, VK_WHOLE_SIZE };
    VkWriteDescriptorSet w[2] = { { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET }, { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET } };
    w[0].dstSet = f->set1; w[0].dstBinding = 0; w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w[0].pBufferInfo = &b0;
    w[1].dstSet = f->set1; w[1].dstBinding = 1; w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w[1].pBufferInfo = &b1;
    vkUpdateDescriptorSets(G.dev, 2, w, 0, NULL);
}

static void vk_write_tex_set(vk_frame *f) {
    VkDescriptorBufferInfo b = { f->tstage, 0, VK_TSTAGE_BYTES };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstSet = f->tex_set; w.dstBinding = 0; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo = &b;
    vkUpdateDescriptorSets(G.dev, 1, &w, 0, NULL);
}

/* ---- texture memory ---------------------------------------------------------------------------
 * The images of the textures live in a few big blocks (slabs) instead of one allocation each: phones allow
 * only a few thousand allocations and each costs a kernel call. Like PPSSPP the total has a limit: past
 * VK_TEX_SOFT the textures not used for a good while are freed (see vk_tex_trim). */
#define VK_SLAB_BYTES   ((VkDeviceSize)16 << 20)
#define VK_MAX_SLABS    12            /* 192 MB: the old 40 (640 MB) grew to 900 MB of RSS */
#define VK_SLAB_SPANS   256
#define VK_TEX_SOFT     ((VkDeviceSize)96 << 20)
#define VK_TEX_HARD     ((VkDeviceSize)144 << 20)
typedef struct { VkDeviceMemory mem; VkDeviceSize size; int type; int n; struct { VkDeviceSize off, size; } fr[VK_SLAB_SPANS]; } vk_slab;
static vk_slab g_slab[VK_MAX_SLABS];
static int g_nslab;
static VkDeviceSize g_tex_bytes;

static VkDeviceSize vk_align(VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) / a * a; }

/* A place for an image of these requirements; 0 and slab/off filled, or -1. */
static void vk_drop_tex_image(gl_tex *e);

static int vk_slab_alloc(const VkMemoryRequirements *rq, int type, int *slab, VkDeviceSize *off, VkDeviceSize *size) {
    const VkDeviceSize al = rq->alignment ? rq->alignment : 1;
    int room = 0;
    for (int attempt = 0; attempt < 2 && !room; attempt++) {
    for (int i = 0; i < g_nslab; i++) {
        vk_slab *b = &g_slab[i];
        if (b->type != type || !b->mem) continue;
        for (int j = 0; j < b->n; j++) {
            const VkDeviceSize a = vk_align(b->fr[j].off, al);
            if (a + rq->size > b->fr[j].off + b->fr[j].size) continue;
            const VkDeviceSize head = a - b->fr[j].off, tail = b->fr[j].off + b->fr[j].size - (a + rq->size);
            if (head && tail) {
                if (b->n == VK_SLAB_SPANS) continue;                 /* no room to split this hole */
                memmove(&b->fr[j + 2], &b->fr[j + 1], (size_t)(b->n - j - 1) * sizeof b->fr[0]);
                b->fr[j + 1].off = a + rq->size; b->fr[j + 1].size = tail; b->fr[j].size = head; b->n++;
            } else if (tail) { b->fr[j].off = a + rq->size; b->fr[j].size = tail; }
            else if (head) b->fr[j].size = head;
            else { memmove(&b->fr[j], &b->fr[j + 1], (size_t)(b->n - j - 1) * sizeof b->fr[0]); b->n--; }
            *slab = i + 1; *off = a; *size = rq->size;
            return 0;
        }
    }
    if (g_nslab < VK_MAX_SLABS) { room = 1; break; }
    /* No hole and no room for another block: free the textures nobody is drawing (this is what the
     * 640 MB of slabs was: images dropped, holes never rejoined into a whole block) and retry once. */
    if (attempt == 0) {
        int freed = 0;
        for (int k = 0; k < GL_TEX_CACHE; k++) {
            gl_tex *e = &G.tex[k];
            if (!e->img_valid || !e->slab || G.tick - e->used_at < 2) continue;
            vk_drop_tex_image(e);
            freed++;
        }
        if (!freed) break;
    }
    }
    if (!room) return -1;
    int i = -1;
    for (int k = 0; k < g_nslab; k++) if (!g_slab[k].mem) { i = k; break; }
    if (i < 0) { if (g_nslab == VK_MAX_SLABS) return -1; i = g_nslab++; }
    vk_slab *b = &g_slab[i];
    const VkDeviceSize sz = rq->size > VK_SLAB_BYTES / 2 ? vk_align(rq->size, 65536) : VK_SLAB_BYTES;
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = sz; ai.memoryTypeIndex = (uint32_t)type;
    if (vkAllocateMemory(G.dev, &ai, NULL, &b->mem) != VK_SUCCESS) { b->mem = VK_NULL_HANDLE; return -1; }
    b->size = sz; b->type = type; b->n = 0;
    if (sz > rq->size) { b->fr[0].off = rq->size; b->fr[0].size = sz - rq->size; b->n = 1; }
    *slab = i + 1; *off = 0; *size = rq->size;
    return 0;
}

static void vk_slab_free(int slab, VkDeviceSize off, VkDeviceSize size) {
    vk_slab *b = &g_slab[slab - 1];
    int j = 0;
    while (j < b->n && b->fr[j].off < off) j++;
    if (j > 0 && b->fr[j - 1].off + b->fr[j - 1].size == off) { b->fr[j - 1].size += size; j--; }          /* joins the one before */
    else if (b->n < VK_SLAB_SPANS) { memmove(&b->fr[j + 1], &b->fr[j], (size_t)(b->n - j) * sizeof b->fr[0]); b->fr[j].off = off; b->fr[j].size = size; b->n++; }
    else return;                                                    /* table full: that hole stays lost until the slab empties */
    if (j + 1 < b->n && b->fr[j].off + b->fr[j].size == b->fr[j + 1].off) {                            /* and the one after */
        b->fr[j].size += b->fr[j + 1].size;
        memmove(&b->fr[j + 1], &b->fr[j + 2], (size_t)(b->n - j - 2) * sizeof b->fr[0]);
        b->n--;
    }
    if (b->n == 1 && b->fr[0].off == 0 && b->fr[0].size == b->size) {      /* the whole slab is free: give it back */
        vkFreeMemory(G.dev, b->mem, NULL);
        b->mem = VK_NULL_HANDLE; b->n = 0;
    }
}

/* A sampled RGBA image for a texture, in a slab. */
/* PES11_VK_STATS=1: que objetos crea y destruye Vulkan por segundo (la fuga de host del driver). */
static uint64_t g_st_tex, g_st_tex_d, g_st_sets, g_st_sets_d, g_st_cb;
static int vk_tex_image(gl_tex *e, int w, int h, int levels) {
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = COLOR_FMT; ii.extent.width = (uint32_t)w; ii.extent.height = (uint32_t)h; ii.extent.depth = 1;
    ii.mipLevels = (uint32_t)levels; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VKOK(vkCreateImage(G.dev, &ii, NULL, &e->img));
    VkMemoryRequirements rq;
    vkGetImageMemoryRequirements(G.dev, e->img, &rq);
    int t = vk_memtype(rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (t < 0) t = vk_memtype(rq.memoryTypeBits, 0);
    if (t < 0) { vkDestroyImage(G.dev, e->img, NULL); e->img = VK_NULL_HANDLE; return -1; }
    if (vk_slab_alloc(&rq, t, &e->slab, &e->soff, &e->ssize) != 0) {
        /* The blocks are full and nothing could be evicted: this image gets memory of its own
         * (before it was dropped and the texture went missing). */
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = rq.size; ai.memoryTypeIndex = (uint32_t)t;
        if (vkAllocateMemory(G.dev, &ai, NULL, &e->mem) != VK_SUCCESS) { e->mem = VK_NULL_HANDLE; vkDestroyImage(G.dev, e->img, NULL); e->img = VK_NULL_HANDLE; return -1; }
        if (vkBindImageMemory(G.dev, e->img, e->mem, 0) != VK_SUCCESS) { vkFreeMemory(G.dev, e->mem, NULL); e->mem = VK_NULL_HANDLE; vkDestroyImage(G.dev, e->img, NULL); e->img = VK_NULL_HANDLE; return -1; }
        e->slab = 0; e->soff = 0; e->ssize = rq.size;
    } else if (vkBindImageMemory(G.dev, e->img, g_slab[e->slab - 1].mem, e->soff) != VK_SUCCESS) {
        vk_slab_free(e->slab, e->soff, e->ssize); e->slab = 0; vkDestroyImage(G.dev, e->img, NULL); e->img = VK_NULL_HANDLE; return -1;
    }
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = e->img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = COLOR_FMT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = (uint32_t)levels; vi.subresourceRange.layerCount = 1;
    VKOK(vkCreateImageView(G.dev, &vi, NULL, &e->view));
    g_tex_bytes += e->ssize;
    g_st_tex++;
    return 0;
}

static void vk_drop_tex_image(gl_tex *e) {
    g_st_tex_d++;
    /* The 16 descriptor sets of the texture come from the shared pool and were never given back: every
     * texture evicted from the cache (the game streams textures) left its sets allocated, and the Adreno
     * driver keeps them in host memory (scudo) forever. That is the leak the GL backend does not have
     * (docs/43). Free them with the image. */
    if (e->set[0]) { vkFreeDescriptorSets(G.dev, G.dpool, VK_DS_PER_TEX, e->set); memset(e->set, 0, sizeof e->set); g_st_sets_d += VK_DS_PER_TEX; }
    if (e->view) vkDestroyImageView(G.dev, e->view, NULL);
    if (e->img) vkDestroyImage(G.dev, e->img, NULL);
    if (e->slab) { vk_slab_free(e->slab, e->soff, e->ssize); g_tex_bytes -= e->ssize; e->slab = 0; }
    else if (e->mem) { vkFreeMemory(G.dev, e->mem, NULL); g_tex_bytes -= e->ssize; }
    e->view = VK_NULL_HANDLE; e->img = VK_NULL_HANDLE; e->mem = VK_NULL_HANDLE; e->img_valid = 0;
}

/* Fill `e` with w x h RGBA texels (top row first), without stopping the GPU: the texels go to this
 * frame slot's staging ring and a small command buffer copies them, ordered after the draws already
 * submitted (the barrier's first scope is everything earlier in the queue) and before the ones to come.
 * The ring is ours again when the slot's fence says the frame is over. Only a texture changing size
 * (its image and descriptors are replaced) and a ring that runs out wait for the queue. */

/* Esperas de GPU contadas para el informe (vk_caps/bench): no dependen de PES11_GL_TIMING. */
static inline uint64_t gl_now(void);
static uint64_t g_wait_frame_ns, g_wait_up_ns, g_wait_idle_ns;
static uint64_t g_wait_frame_n, g_wait_up_n, g_wait_idle_n;
static uint64_t g_frame_submits, g_frame_submits_up, g_up_standalone;
/* Tiempos de las esperas de presentación en el hilo del GE (para diagnosticar bajones con CPU ociosa). */
static uint64_t g_wait_acq_ns, g_wait_pres_ns, g_wait_submit_ns, g_wait_flush_ns, g_wait_pic_ns;
static uint64_t g_wait_acq_n, g_wait_pres_n, g_wait_submit_n, g_wait_flush_n, g_wait_pic_n;
void pes11_vk_wait_stats(uint64_t out[8]) {
    out[0] = g_wait_frame_ns; out[1] = g_wait_up_ns; out[2] = g_wait_idle_ns;
    out[3] = g_wait_acq_ns; out[4] = g_wait_pres_ns; out[5] = g_wait_submit_ns;
    out[6] = g_wait_flush_ns; out[7] = g_wait_pic_ns;
}

static void vk_wait_fence(VkFence fence, int which) {
    GF_FASE(GF_ESPERA_GPU);
    const uint64_t t = gl_now();
    vkWaitForFences(G.dev, 1, &fence, VK_TRUE, UINT64_MAX);
    const uint64_t d = gl_now() - t;
    if (which == 0) { g_wait_frame_ns += d; g_wait_frame_n++; }
    else            { g_wait_up_ns += d; g_wait_up_n++; }
}
static void vk_wait_idle(void) {
    const uint64_t t = gl_now();
    vkQueueWaitIdle(G.queue);
    g_wait_idle_ns += gl_now() - t; g_wait_idle_n++;
}

/* The frame's texture uploads go in one command buffer. Normal path: it is closed here and submitted
 * together with the frame's draw command buffer (one queue submit, no separate fence wait). It is
 * only submitted alone when the staging ring has to be reused in the middle of a frame (rare). */
static void vk_up_flush(void) {
    vk_frame *f = &G.fr[G.fidx];
    if (!f->up_open) return;
    vkEndCommandBuffer(f->upcb);
    f->up_open = 0;
    if (f->up_pending) { vk_wait_fence(f->ufence, 1); f->up_pending = 0; }
    vkResetFences(G.dev, 1, &f->ufence);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1; si.pCommandBuffers = &f->upcb;
    if (vkQueueSubmit(G.queue, 1, &si, f->ufence) == VK_SUCCESS) { f->up_pending = 1; g_up_standalone++; }
}

static void vk_up_wait(void) {
    vk_frame *f = &G.fr[G.fidx];
    if (!f->up_pending) return;
    vk_wait_fence(f->ufence, 1);
    f->up_pending = 0;
}

static int vk_up_begin(vk_frame *f) {
    if (f->up_open) return 0;
    if (f->up_pending) vk_up_wait();           /* an earlier standalone upload owns upcb */
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(f->upcb, &bi) != VK_SUCCESS) return -1;
    f->up_open = 1;
    return 0;
}

/* Close the upload command buffer to submit it linked with the draw command buffer. Returns 1 if
 * there were uploads to link. */
static int vk_up_end(vk_frame *f) {
    if (!f->up_open) return 0;
    vkEndCommandBuffer(f->upcb);
    f->up_open = 0;
    return 1;
}

/* Image + descriptor sets of a texture, shared by the CPU and the compute upload paths. */
static int vk_tex_prepare(gl_tex *e, int w, int h, int levels, int *fresh_out) {
    vk_frame_ready();
    if (e->img_valid && (e->iw != w || e->ih != h || e->levels != levels)) {
        vk_wait_idle();
        vk_drop_tex_image(e);
    }
    const int fresh = !e->img_valid;
    if (fresh) {
        if (vk_tex_image(e, w, h, levels) != 0) return -1;
        e->img_valid = 1; e->iw = w; e->ih = h; e->levels = levels;
        if (!e->set[0]) {
            VkDescriptorSetLayout l16[VK_DS_PER_TEX];
            for (int k = 0; k < VK_DS_PER_TEX; k++) l16[k] = G.dsl;
            VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            ai.descriptorPool = G.dpool; ai.descriptorSetCount = VK_DS_PER_TEX; ai.pSetLayouts = l16;
            /* No sets, no texture: the draw falls back to the dummy one (gl_texture's 0) instead of
             * binding set 0, which shows another picture (the pool's first set). */
            if (vkAllocateDescriptorSets(G.dev, &ai, e->set) != VK_SUCCESS) {
                static int warned;
                if (!warned) { warned = 1; fprintf(stderr, "ge_vk: out of descriptor sets (%d), textures will be untextured\n", VK_DS_TOTAL); }
                memset(e->set, 0, sizeof e->set);
                vk_drop_tex_image(e);        /* give the image and the memory back too */
                return -1;
            }
            g_st_sets += VK_DS_PER_TEX;
        }
        vk_write_sets(e);
    }
    *fresh_out = fresh;
    return 0;
}

static void vk_tex_barrier_in(VkCommandBuffer cb, gl_tex *e, int fresh) {
    /* The old texels are not wanted (UNDEFINED); wait for the shaders that read them and for an earlier copy. */
    vk_barrier(cb, e->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               fresh ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : (VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT),
               fresh ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
}

static void vk_tex_barrier_out(VkCommandBuffer cb, gl_tex *e) {
    vk_barrier(cb, e->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

static void vk_tex_copy_levels(VkCommandBuffer cb, gl_tex *e, VkBuffer src, const VkDeviceSize *offs,
                               const int *ws, const int *hs, int levels) {
    for (int i = 0; i < levels; i++) {
        VkBufferImageCopy bc = { 0 };
        bc.bufferOffset = offs[i];
        bc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bc.imageSubresource.layerCount = 1;
        bc.imageSubresource.mipLevel = (uint32_t)i;
        bc.imageExtent.width = (uint32_t)ws[i]; bc.imageExtent.height = (uint32_t)hs[i];
        bc.imageExtent.depth = 1;
        vkCmdCopyBufferToImage(cb, src, e->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
    }
}

static int vk_upload_mips(gl_tex *e, const uint32_t *px, int w, int h, int levels) {
    int fresh;
    if (vk_tex_prepare(e, w, h, levels, &fresh) != 0) return -1;
    vk_frame *f = &G.fr[G.fidx];
    VkDeviceSize bytes = 0;
    for (int i = 0; i < levels; i++) bytes += (VkDeviceSize)(w >> i ? w >> i : 1) * (VkDeviceSize)(h >> i ? h >> i : 1) * 4;
    VkBuffer src;
    VkDeviceSize off = 0;
    int oversize = bytes > VK_TSTAGE_BYTES;
    if (oversize) {                                  /* a huge texture: the slow, one-off way */
        vk_up_flush(); vk_up_wait();
        if (vk_ensure(&G.tstage, &G.tstage_mem, &G.tstage_map, &G.tstage_size, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT) != 0) return -1;
        memcpy(G.tstage_map, px, (size_t)bytes);
        src = G.tstage;
    } else {
        if (f->toff + bytes > VK_TSTAGE_BYTES) { vk_up_flush(); vk_up_wait(); f->toff = 0; }   /* the ring wrapped */
        off = f->toff;
        memcpy((char *)f->tmap + off, px, (size_t)bytes);
        f->toff = (off + bytes + 255) & ~(VkDeviceSize)255;
        src = f->tstage;
    }
    if (vk_up_begin(f) != 0) return -1;
    VkCommandBuffer cb = f->upcb;
    vk_tex_barrier_in(cb, e, fresh);
    VkDeviceSize offs[8]; int ws[8], hs[8];
    VkDeviceSize at = off;
    for (int i = 0; i < levels; i++) {
        ws[i] = w >> i ? w >> i : 1; hs[i] = h >> i ? h >> i : 1;
        offs[i] = at;
        at += (VkDeviceSize)ws[i] * (VkDeviceSize)hs[i] * 4u;
    }
    vk_tex_copy_levels(cb, e, src, offs, ws, hs, levels);
    vk_tex_barrier_out(cb, e);
    if (oversize) { vk_up_flush(); vk_up_wait(); }   /* its staging buffer is shared: read before the next */
    return 0;
}

static int vk_upload_texture(gl_tex *e, const uint32_t *px, int w, int h) { return vk_upload_mips(e, px, w, h, 1); }

/* ---- GPU texture decode (ge_tex.comp) ----------------------------------------------------------
 * The raw PSP surface and the palette go to the staging ring and a compute shader turns them into
 * RGBA8 into the same ring; that buffer is then copied to the texture image. Falls back to the CPU
 * tex_fetch loop (vk_upload_mips) if the surface cannot be validated or the compute pipeline is off. */
static uint32_t tex_gpu_need(const texture *t) {
    static const int BYTES_X2[8] = { 4, 4, 4, 8, 1, 2, 4, 8 };
    if (t->fmt == 8) {
        if (t->bufw < 4) return 0;
        return (uint32_t)(t->bufw >> 2) * (uint32_t)((t->h + 3) >> 2) * 8u;
    }
    if (t->fmt < 0 || t->fmt > 7 || t->bufw <= 0 || t->h <= 0) return 0;
    const uint32_t rowbytes = (uint32_t)t->bufw * (uint32_t)BYTES_X2[t->fmt] / 2u;
    const uint32_t rows = (uint32_t)(t->swizzled ? (t->h + 7) & ~7 : t->h);
    uint32_t need = rowbytes * rows;
    if (t->swizzled) need = (need + 127u) & ~127u;
    return need ? need : 4u;
}

/* CPU check of a raw texel's alpha, without building the RGBA word (same rules as tex_fetch). */
static int tex_raw_opaque(const texture *t, int x, int y) {
    switch (t->fmt) {
    case 0: return 1;
    case 1: { uint16_t v; memcpy(&v, t->data + texel_offset(t, x * 2, y, t->bufw * 2), 2); return (v & 0x8000u) != 0; }
    case 2: { uint16_t v; memcpy(&v, t->data + texel_offset(t, x * 2, y, t->bufw * 2), 2); return ((v >> 12) & 0xFu) == 0xFu; }
    case 3: { uint32_t v; memcpy(&v, t->data + texel_offset(t, x * 4, y, t->bufw * 4), 4); return (v >> 24) == 0xFFu; }
    case 4: {
        const uint8_t b = t->data[texel_offset(t, x >> 1, y, t->bufw >> 1)];
        return (clut_lookup(t, (x & 1) ? (uint32_t)(b >> 4) : (uint32_t)(b & 0xFu)) >> 24) == 0xFFu;
    }
    case 5: return (clut_lookup(t, t->data[texel_offset(t, x, y, t->bufw)]) >> 24) == 0xFFu;
    case 6: { uint16_t v; memcpy(&v, t->data + texel_offset(t, x * 2, y, t->bufw * 2), 2); return (clut_lookup(t, v) >> 24) == 0xFFu; }
    case 7: { uint32_t v; memcpy(&v, t->data + texel_offset(t, x * 4, y, t->bufw * 4), 4); return (clut_lookup(t, v) >> 24) == 0xFFu; }
    case 8: {
        const uint8_t *b = t->data + (size_t)((y >> 2) * (t->bufw >> 2) + (x >> 2)) * 8;
        const uint32_t c1 = (uint32_t)b[4] | (uint32_t)b[5] << 8, c2 = (uint32_t)b[6] | (uint32_t)b[7] << 8;
        if (c1 > c2) return 1;
        return ((b[y & 3] >> ((x & 3) * 2)) & 3) != 3;
    }
    default: return 1;
    }
}

static int tex_gpu_opaque(const texture *lv, int levels) {
    for (int i = 0; i < levels; i++) {
        const texture *t = &lv[i];
        if (t->fmt == 0) continue;
        for (int y = 0; y < t->h; y++)
            for (int x = 0; x < t->w; x++)
                if (!tex_raw_opaque(t, x, y)) return 0;
    }
    return 1;
}

static int vk_upload_mips_gpu(gl_tex *e, const texture *lv, const uint32_t *needs, int levels) {
    if (!G.tex_pipe || levels < 1 || levels > 8) return -1;
    const int w = lv[0].w, h = lv[0].h;
    int fresh;
    if (vk_tex_prepare(e, w, h, levels, &fresh) != 0) return -1;
    vk_frame *f = &G.fr[G.fidx];

    VkDeviceSize raw_off[8], out_off[8], offs[8];
    int ws[8], hs[8];
    VkDeviceSize cur = 0;
    for (int i = 0; i < levels; i++) {
        cur = (cur + 15) & ~(VkDeviceSize)15;
        raw_off[i] = cur;
        cur += ((VkDeviceSize)needs[i] + 4 + 15) & ~(VkDeviceSize)15;
    }
    cur = (cur + 15) & ~(VkDeviceSize)15;
    const VkDeviceSize clut_off = cur;
    cur += 1024;
    for (int i = 0; i < levels; i++) {
        cur = (cur + 15) & ~(VkDeviceSize)15;
        out_off[i] = cur;
        cur += (VkDeviceSize)lv[i].w * (VkDeviceSize)lv[i].h * 4u;
    }
    const VkDeviceSize total = (cur + 255) & ~(VkDeviceSize)255;
    if (total > VK_TSTAGE_BYTES) return -1;
    if (f->toff + total > VK_TSTAGE_BYTES) { vk_up_flush(); vk_up_wait(); f->toff = 0; }
    const VkDeviceSize off = f->toff;
    char *tm = (char *)f->tmap;
    for (int i = 0; i < levels; i++) {
        memcpy(tm + off + raw_off[i], lv[i].data, needs[i]);
        memset(tm + off + raw_off[i] + needs[i], 0, 4);
    }
    memcpy(tm + off + clut_off, S.clut, sizeof S.clut);
    f->toff = (off + total + 255) & ~(VkDeviceSize)255;
    if (vk_up_begin(f) != 0) return -1;
    VkCommandBuffer cb = f->upcb;
    vk_tex_barrier_in(cb, e, fresh);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, G.tex_pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, G.tex_pl, 0, 1, &f->tex_set, 0, NULL);
    for (int i = 0; i < levels; i++) {
        uint32_t p[12];
        p[0] = (uint32_t)(off + raw_off[i]); p[1] = (uint32_t)(off + clut_off); p[2] = (uint32_t)(off + out_off[i]);
        p[3] = (uint32_t)lv[i].w; p[4] = (uint32_t)lv[i].h; p[5] = (uint32_t)lv[i].bufw;
        p[6] = (uint32_t)lv[i].fmt; p[7] = (uint32_t)lv[0].swizzled;
        p[8] = (uint32_t)lv[0].clut_fmt; p[9] = (uint32_t)lv[0].clut_shift;
        p[10] = (uint32_t)lv[0].clut_mask; p[11] = (uint32_t)lv[0].clut_start;
        vkCmdPushConstants(cb, G.tex_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, p);
        vkCmdDispatch(cb, (uint32_t)((lv[i].w + 7) / 8), (uint32_t)((lv[i].h + 7) / 8), 1);
    }
    {
        VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                             1, &mb, 0, NULL, 0, NULL);
    }
    for (int i = 0; i < levels; i++) {
        ws[i] = lv[i].w; hs[i] = lv[i].h;
        offs[i] = off + out_off[i];
    }
    vk_tex_copy_levels(cb, e, f->tstage, offs, ws, hs, levels);
    vk_tex_barrier_out(cb, e);
    return 0;
}

static int vk_make_overlay(void);

/* ---- swapchain -------------------------------------------------------------------------------- */

static void vk_destroy_swapchain(void) {
    if (!G.dev) return;
    vkDeviceWaitIdle(G.dev);
    if (G.pend.active) { vkEndCommandBuffer(G.pend.cb); G.pend.active = G.pend.in_ov = 0; }
    for (uint32_t i = 0; i < VK_MAX_SC; i++) {
        if (G.sc_fb[i]) { vkDestroyFramebuffer(G.dev, G.sc_fb[i], NULL); G.sc_fb[i] = VK_NULL_HANDLE; }
        if (G.sc_view[i]) { vkDestroyImageView(G.dev, G.sc_view[i], NULL); G.sc_view[i] = VK_NULL_HANDLE; }
    }
    if (G.ov_pipe) { vkDestroyPipeline(G.dev, G.ov_pipe, NULL); G.ov_pipe = VK_NULL_HANDLE; }
    if (G.ov_alpha_pipe) { vkDestroyPipeline(G.dev, G.ov_alpha_pipe, NULL); G.ov_alpha_pipe = VK_NULL_HANDLE; }
    if (G.ov_rp) { vkDestroyRenderPass(G.dev, G.ov_rp, NULL); G.ov_rp = VK_NULL_HANDLE; }
    for (uint32_t i = 0; i < G.sc_n; i++)
        if (G.sc_done[i]) { vkDestroySemaphore(G.dev, G.sc_done[i], NULL); G.sc_done[i] = VK_NULL_HANDLE; }
    if (G.acquire) { vkDestroySemaphore(G.dev, G.acquire, NULL); G.acquire = VK_NULL_HANDLE; }
    if (G.sc) { vkDestroySwapchainKHR(G.dev, G.sc, NULL); G.sc = VK_NULL_HANDLE; }
    G.sc_n = 0;
}

static int vk_make_swapchain(void) {
    if (!G.surf) return -1;
    VkSurfaceCapabilitiesKHR cap;
    VKOK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(G.phys, G.surf, &cap));
    if (cap.currentExtent.width == 0 || cap.currentExtent.height == 0) return -1;
    uint32_t nf = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(G.phys, G.surf, &nf, NULL);
    VkSurfaceFormatKHR fm[32];
    if (nf > 32) nf = 32;
    vkGetPhysicalDeviceSurfaceFormatsKHR(G.phys, G.surf, &nf, fm);
    VkSurfaceFormatKHR pick = fm[0];
    for (uint32_t i = 0; i < nf; i++)
        if (fm[i].format == VK_FORMAT_R8G8B8A8_UNORM || fm[i].format == VK_FORMAT_B8G8R8A8_UNORM) { pick = fm[i]; break; }
    uint32_t nm = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(G.phys, G.surf, &nm, NULL);
    VkPresentModeKHR pm[16];
    if (nm > 16) nm = 16;
    vkGetPhysicalDeviceSurfacePresentModesKHR(G.phys, G.surf, &nm, pm);
    /* The same pace the OpenGL backend keeps (eglSwapInterval(0)): the scheduler's emulated vblank is what
     * sets the frame rate, so the present must not block inside the driver waiting for the display. Only
     * PES11_VK_PRESENT=fifo goes back to blocking on vsync (docs/43). */
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    const char *want = getenv("PES11_VK_PRESENT");            /* fifo | mailbox (default) | immediate */
    if (!(want && *want && !strcmp(want, "fifo"))) {
        for (uint32_t i = 0; i < nm; i++) if (pm[i] == VK_PRESENT_MODE_MAILBOX_KHR) mode = VK_PRESENT_MODE_MAILBOX_KHR;
        if (mode == VK_PRESENT_MODE_FIFO_KHR)
            for (uint32_t i = 0; i < nm; i++) if (pm[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    fprintf(stderr, "ge_vk: present mode %s\n", mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox, no vsync wait"
                                               : mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate, no vsync wait"
                                               : "fifo, vsync (PES11_VK_PRESENT=fifo)");
    /* One extra image on top of minImageCount (the usual 4 at 1080p): with mailbox the compositor has
     * one to take while we draw into the next, and a hitch does not stall the acquire. */
    uint32_t n = cap.minImageCount + 1;
    if (cap.maxImageCount && n > cap.maxImageCount) n = cap.maxImageCount;
    if (n > VK_MAX_SC) n = VK_MAX_SC;
    VkSwapchainCreateInfoKHR si = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    si.surface = G.surf; si.minImageCount = n; si.imageFormat = pick.format; si.imageColorSpace = pick.colorSpace;
    si.imageExtent = cap.currentExtent; si.imageArrayLayers = 1;
    /* The game draws upright, so ask for IDENTITY and let the compositor rotate. With IDENTITY the extent is
     * the window's own (currentExtent, unswapped); swapping it is only for a pre-rotated swapchain. */
    VkSurfaceTransformFlagBitsKHR pre = cap.currentTransform;
    const char *vp = getenv("PES11_VK_PRE");                 /* test: 0 auto, 1 identity + swapped extent, 2 the current one, 3 no pre-rotation */
    const int mode_pre = vp ? atoi(vp) : 0;
    G.rot = 0; G.lg_w = (int)cap.currentExtent.width; G.lg_h = (int)cap.currentExtent.height;
    /* Phones report the panel's own (portrait) extent with ROTATE_90/270 when the game is held sideways: an
     * IDENTITY swapchain then comes out turned and stretched. Match the transform and turn the picture
     * ourselves (a quad in the overlay pass). The emulator reports a landscape extent: it keeps IDENTITY. */
    const int tq = pre == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ? 1 : pre == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 2
                 : pre == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR ? 3 : 0;
    const int portrait = cap.currentExtent.height > cap.currentExtent.width;
    if (mode_pre == 0 && tq && ((tq != 2 && portrait) || tq == 2)) {
        G.rot = tq;
        if (tq != 2) { G.lg_w = (int)cap.currentExtent.height; G.lg_h = (int)cap.currentExtent.width; }
    } else {
        if (mode_pre != 2 && (cap.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)) pre = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        if (mode_pre == 1) { si.imageExtent.width = cap.currentExtent.height; si.imageExtent.height = cap.currentExtent.width; }
    }
    fprintf(stderr, "ge_vk: surface current=%dx%d transform=0x%x supported=0x%x -> pre=0x%x extent=%ux%u rot=%d logical=%dx%d (mode %d)\n",
            (int)cap.currentExtent.width, (int)cap.currentExtent.height, (unsigned)cap.currentTransform,
            (unsigned)cap.supportedTransforms, (unsigned)pre, si.imageExtent.width, si.imageExtent.height, G.rot, G.lg_w, G.lg_h, mode_pre);
    si.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; si.preTransform = pre;
    si.compositeAlpha = (cap.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                                                                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    si.presentMode = mode; si.clipped = VK_TRUE; si.oldSwapchain = VK_NULL_HANDLE;
    vk_destroy_swapchain();
    VKOK(vkCreateSwapchainKHR(G.dev, &si, NULL, &G.sc));
    G.sc_fmt = pick.format; G.sc_ext = si.imageExtent;
    G.sc_n = VK_MAX_SC;
    VKOK(vkGetSwapchainImagesKHR(G.dev, G.sc, &G.sc_n, G.sc_img));
    VkSemaphoreCreateInfo sm = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < G.sc_n; i++) VKOK(vkCreateSemaphore(G.dev, &sm, NULL, &G.sc_done[i]));
    VKOK(vkCreateSemaphore(G.dev, &sm, NULL, &G.acquire));
    if (vk_make_overlay() != 0) return -1;
    fprintf(stderr, "ge_vk: swapchain %ux%u, %u images, format %d, present mode %d\n", G.sc_ext.width, G.sc_ext.height, G.sc_n, (int)pick.format, (int)mode);
    return 0;
}

/* The host's window came (w != NULL) or went (NULL): Android pauses and resumes the surface. */
void pes11_vk_set_window(void *w) {
    pes11_vk_window = w;
    if (!G.dev) return;
    vk_destroy_swapchain();
    if (G.surf) { vkDestroySurfaceKHR(G.inst, G.surf, NULL); G.surf = VK_NULL_HANDLE; }
#ifdef __ANDROID__
    if (w) {
        VkAndroidSurfaceCreateInfoKHR si = { VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR };
        si.window = (struct ANativeWindow *)w;
        if (vkCreateAndroidSurfaceKHR(G.inst, &si, NULL, &G.surf) == VK_SUCCESS) vk_make_swapchain();
    }
#endif
}

/* ---- pipelines -------------------------------------------------------------------------------- */

/* La caché de compilados y la lista de estados que el jugador ya necesitó. El archivo se lee en el
 * hilo principal al arrancar (pes11_vk_set_cache); el hilo de warm-up compila en segundo plano los
 * estados conocidos para que un pipeline nuevo no pare un cuadro durante el partido. */
static char g_pc_path[720];
static uint8_t *g_pc_preload;
static size_t g_pc_preload_len;
void pes11_vk_set_cache(const char *path) {
    free(g_pc_preload); g_pc_preload = NULL; g_pc_preload_len = 0;
    if (!path || !*path) { g_pc_path[0] = 0; return; }
    uint32_t h = 2166136261u;
    const uint32_t *w[12] = { ge_vert_spv, ge_frag_spv, ov_vert_spv, ov_frag_spv, ge_pull_vert_spv, ge_tex_comp_spv,
                             ui2d_vert_spv, ui2d_frag_spv, ui2d_pull_vert_spv,
                             p3d_vert_spv, p3d_frag_spv, p3d_pull_vert_spv };
    const size_t n[12] = { sizeof ge_vert_spv, sizeof ge_frag_spv, sizeof ov_vert_spv, sizeof ov_frag_spv,
                          sizeof ge_pull_vert_spv, sizeof ge_tex_comp_spv,
                          sizeof ui2d_vert_spv, sizeof ui2d_frag_spv, sizeof ui2d_pull_vert_spv,
                          sizeof p3d_vert_spv, sizeof p3d_frag_spv, sizeof p3d_pull_vert_spv };
    for (int k = 0; k < 12; k++) {
        const uint8_t *b = (const uint8_t *)w[k];
        for (size_t i = 0; i < n[k]; i++) { h ^= b[i]; h *= 16777619u; }
    }
    h ^= 0x50313101u; h *= 16777619u;              /* versión del formato de vk_key */
    snprintf(g_pc_path, sizeof g_pc_path, "%s.%08x", path, h);
    FILE *f = fopen(g_pc_path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        const long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0 && sz < (64 << 20)) {
            g_pc_preload = (uint8_t *)malloc((size_t)sz);
            if (g_pc_preload && fread(g_pc_preload, 1, (size_t)sz, f) == (size_t)sz) g_pc_preload_len = (size_t)sz;
            else { free(g_pc_preload); g_pc_preload = NULL; }
        }
        fclose(f);
    }
}

static int g_pcache_tried;
static void vk_cache_open(void) {
    if (G.pcache || g_pcache_tried) return;
    g_pcache_tried = 1;
    void *data = g_pc_preload;
    const size_t n = g_pc_preload_len;
    g_pc_preload = NULL; g_pc_preload_len = 0;
    if (pf_vkCreatePipelineCache) {
        VkPipelineCacheCreateInfo ci = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
        ci.initialDataSize = n; ci.pInitialData = data;
        if (vkCreatePipelineCache(G.dev, &ci, NULL, &G.pcache) != VK_SUCCESS) {
            ci.initialDataSize = 0; ci.pInitialData = NULL;
            if (vkCreatePipelineCache(G.dev, &ci, NULL, &G.pcache) != VK_SUCCESS) G.pcache = VK_NULL_HANDLE;
        }
    }
    free(data);
    fprintf(stderr, "ge_vk: pipeline cache %s (%zu bytes loaded)\n", G.pcache ? "on" : "unavailable", n);
}

static unsigned g_pgen;                                        /* bumps when the table is emptied */
static pthread_mutex_t g_pmx = PTHREAD_MUTEX_INITIALIZER;     /* guards G.pipe / G.pkey / G.npipes */

/* The index of the key in the table, or -1. The caller holds g_pmx. */
/* The pipelines are looked up by hash, not by walking the table: a match frame swaps state between a
 * few dozen pipelines thousands of times, and the linear scan was milliseconds of the GE thread. The
 * table only holds indices, so it is rebuilt (256 entries at most) when a pipeline is added. */
#define VK_PHASH 8192
static int16_t g_ph[VK_PHASH];          /* index + 1, 0 = free */

static uint32_t vk_key_hash(const vk_key *k) {
    const uint8_t *b = (const uint8_t *)k;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof *k; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

static void vk_pipe_rehash(void) {       /* the caller holds g_pmx */
    memset(g_ph, 0, sizeof g_ph);
    for (int i = 0; i < G.npipes; i++) {
        uint32_t h = vk_key_hash(&G.pkey[i]) & (VK_PHASH - 1);
        while (g_ph[h]) h = (h + 1) & (VK_PHASH - 1);
        g_ph[h] = (int16_t)(i + 1);
    }
}

static int vk_pipe_find(const vk_key *k) {
    uint32_t h = vk_key_hash(k) & (VK_PHASH - 1);
    for (int n = 0; n < VK_PHASH; n++, h = (h + 1) & (VK_PHASH - 1)) {
        const int16_t e = g_ph[h];
        if (!e) return -1;
        if (memcmp(&G.pkey[e - 1], k, sizeof *k) == 0) return e - 1;
    }
    return -1;
}

/* Compile one pipeline (no table, no lock). The shader cache is thread safe in Vulkan. */
static VkPipeline vk_pipeline_make(const vk_key *k) {
    vk_cache_open();
    VkBool32 spec[2] = { (k->variant & PROG_ATEST) != 0, (k->variant & PROG_FAST) != 0 };
    VkSpecializationMapEntry me[2] = { { 0, 0, 4 }, { 1, 4, 4 } };
    VkSpecializationInfo sp = { 2, me, sizeof spec, spec };
    const int pull = (k->variant & PROG_PULL) != 0;
    VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = (k->variant & PROG_P11VK) ? (pull ? G.ui_vs_pull : G.ui_vs)
                 : (k->variant & PROG_P11VK3D) ? (pull ? G.p3_vs_pull : G.p3_vs) : pull ? G.vs_pull : G.vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = (k->variant & PROG_P11VK) ? G.ui_fs : (k->variant & PROG_P11VK3D) ? G.p3_fs : G.fs; st[1].pName = "main"; st[1].pSpecializationInfo = &sp;
    VkVertexInputBindingDescription bd = { 0, sizeof(gl_vert), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[7] = {
        { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
        { 1, 0, VK_FORMAT_R32G32_SFLOAT, 4 * sizeof(float) },
        { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, 6 * sizeof(float) },
        { 3, 0, VK_FORMAT_R32_SFLOAT, 7 * sizeof(float) },
        { 4, 0, VK_FORMAT_R8G8B8A8_UNORM, 8 * sizeof(float) },      /* weights 0..3 */
        { 5, 0, VK_FORMAT_R8G8B8A8_UNORM, 9 * sizeof(float) },      /* weights 4..7 */
        { 6, 0, VK_FORMAT_R16G16B16A16_SNORM, 10 * sizeof(float) } };/* the model normal */
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    if (!pull) {
        vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bd;
        vi.vertexAttributeDescriptionCount = 7; vi.pVertexAttributeDescriptions = ad;
    }
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = (k->variant & PROG_STRIP) ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                : (k->variant & PROG_FAN) ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN
                : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    ia.primitiveRestartEnable = (k->variant & (PROG_STRIP | PROG_FAN)) ? VK_TRUE : VK_FALSE;
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.cullMode = k->variant & PROG_CULL_BACK ? VK_CULL_MODE_BACK_BIT : k->variant & PROG_CULL_FRONT ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f; rs.depthClampEnable = G.depth_clamp ? VK_TRUE : VK_FALSE;   /* the GE clamps depth */
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable = k->ztest ? VK_TRUE : VK_FALSE; ds.depthWriteEnable = (k->ztest && k->zwrite) ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = (VkCompareOp)k->zfunc; ds.maxDepthBounds = 1.0f;
    VkPipelineColorBlendAttachmentState ba = { 0 };
    ba.blendEnable = k->blend ? VK_TRUE : VK_FALSE;
    ba.srcColorBlendFactor = ba.srcAlphaBlendFactor = (VkBlendFactor)k->src;
    ba.dstColorBlendFactor = ba.dstAlphaBlendFactor = (VkBlendFactor)k->dst;
    ba.colorBlendOp = ba.alphaBlendOp = (VkBlendOp)k->eq;
    ba.colorWriteMask = (VkColorComponentFlags)k->cmask;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[3] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 3; dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vi; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pDepthStencilState = &ds; pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy; pi.layout = G.pl; pi.renderPass = G.rp;
    VkPipeline p;
    const uint64_t t0 = vk_usec();
    if (vkCreateGraphicsPipelines(G.dev, G.pcache, 1, &pi, NULL, &p) != VK_SUCCESS) {
        fprintf(stderr, "ge_vk: pipeline creation failed\n");
        return VK_NULL_HANDLE;
    }
    vk_load_add(2, t0);
    return p;
}

/* Put a finished pipeline in the table (unless another thread already did); returns the one to use. */
static VkPipeline vk_pipe_add(const vk_key *k, VkPipeline p) {
    pthread_mutex_lock(&g_pmx);
    const int i = vk_pipe_find(k);
    if (i >= 0) { VkPipeline q = G.pipe[i]; pthread_mutex_unlock(&g_pmx); vkDestroyPipeline(G.dev, p, NULL); return q; }
    if (G.npipes == G.npipes_cap) {              /* grow: wiping the table meant recompiling the match */
        int cap = G.npipes_cap ? G.npipes_cap * 2 : 256;
        if (cap > VK_MAX_PIPES) cap = VK_MAX_PIPES;
        if (cap > G.npipes_cap) {
            VkPipeline *p2 = (VkPipeline *)realloc(G.pipe, sizeof *p2 * (size_t)cap);
            vk_key *k2 = (vk_key *)realloc(G.pkey, sizeof *k2 * (size_t)cap);
            if (!p2 || !k2) { if (p2) G.pipe = p2; if (k2) G.pkey = k2; pthread_mutex_unlock(&g_pmx); vkDestroyPipeline(G.dev, p, NULL); return VK_NULL_HANDLE; }
            G.pipe = p2; G.pkey = k2; G.npipes_cap = cap;
        } else if (G.npipes >= VK_MAX_PIPES) {     /* the hard ceiling: use it, do not keep it */
            pthread_mutex_unlock(&g_pmx);
            return p;
        }
    }
    G.pkey[G.npipes] = *k;
    G.pipe[G.npipes++] = p;
    vk_pipe_rehash();
    pthread_mutex_unlock(&g_pmx);
    return p;
}

/* La lista .keys se escribe fuera del hilo GE (en este teléfono hasta un write pequeño ahí se nota). */
static _Atomic int g_keys_want, g_keys_busy;
static void *vk_keys_thread(void *arg) {
    (void)arg;
    for (;;) {
        atomic_store_explicit(&g_keys_want, 0, memory_order_relaxed);
        vk_key *keys = NULL;
        int n = 0;
        pthread_mutex_lock(&g_pmx);
        n = G.npipes;
        if (n > 0 && (keys = (vk_key *)malloc(sizeof *keys * (size_t)n)) != NULL)
            memcpy(keys, G.pkey, sizeof *keys * (size_t)n);
        else n = 0;
        pthread_mutex_unlock(&g_pmx);
        if (g_pc_path[0]) {
            char path[760], tmp[770];
            snprintf(path, sizeof path, "%s.keys", g_pc_path);
            snprintf(tmp, sizeof tmp, "%s.tmp", path);
            FILE *f = fopen(tmp, "wb");
            if (f) {
                const int ok = !n || fwrite(keys, sizeof *keys, (size_t)n, f) == (size_t)n;
                if (fclose(f) == 0 && ok) rename(tmp, path); else remove(tmp);
            }
        }
        free(keys);
        if (!atomic_load_explicit(&g_keys_want, memory_order_acquire)) {
            atomic_store_explicit(&g_keys_busy, 0, memory_order_release);
            if (!atomic_load_explicit(&g_keys_want, memory_order_acquire)) break;
            if (atomic_exchange_explicit(&g_keys_busy, 1, memory_order_acq_rel)) break;
        }
    }
    return NULL;
}
static void vk_keys_request(void) {
    if (!g_pc_path[0]) return;
    atomic_store_explicit(&g_keys_want, 1, memory_order_release);
    if (atomic_exchange_explicit(&g_keys_busy, 1, memory_order_acq_rel)) return;
    pthread_t t;
    if (pthread_create(&t, NULL, vk_keys_thread, NULL) == 0) pthread_detach(t);
    else atomic_store_explicit(&g_keys_busy, 0, memory_order_release);
}

/* Estados que el jugador necesitó en sesiones anteriores: se compilan en segundo plano al arrancar
 * para que la primera aparición de cada uno no pare un cuadro. */
static void *vk_warm_thread(void *arg) {
    (void)arg;
    char path[760];
    snprintf(path, sizeof path, "%s.keys", g_pc_path);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    vk_key k;
    int n = 0;
    while (n < VK_MAX_PIPES / 2 && fread(&k, sizeof k, 1, f) == 1) {
        pthread_mutex_lock(&g_pmx);
        const int have = vk_pipe_find(&k) >= 0;
        pthread_mutex_unlock(&g_pmx);
        if (have) continue;
        VkPipeline p = vk_pipeline_make(&k);
        if (p) { vk_pipe_add(&k, p); n++; }
    }
    fclose(f);
    fprintf(stderr, "ge_vk: %d pipelines compiled in the background\n", n);
    return NULL;
}
static void vk_warm_start(void) {
    static int started;
    if (started || !g_pc_path[0]) return;
    started = 1;
    pthread_t t;
    if (pthread_create(&t, NULL, vk_warm_thread, NULL) == 0) pthread_detach(t);
}

static VkPipeline vk_pipeline(const vk_key *k) {
    static vk_key last_k;
    static VkPipeline last_p;
    static unsigned last_gen;
    if (last_p && last_gen == g_pgen && memcmp(&last_k, k, sizeof *k) == 0) return last_p;       /* the same state as the draw before */
    vk_cache_open();
    vk_warm_start();
    pthread_mutex_lock(&g_pmx);
    const int i = vk_pipe_find(k);
    VkPipeline have = i >= 0 ? G.pipe[i] : VK_NULL_HANDLE;
    pthread_mutex_unlock(&g_pmx);
    if (have) { last_k = *k; last_p = have; last_gen = g_pgen; return have; }
    VkPipeline p = vk_pipeline_make(k);
    if (!p) return VK_NULL_HANDLE;
    p = vk_pipe_add(k, p);
    vk_keys_request();
    last_k = *k; last_p = p; last_gen = g_pgen;
    return p;
}

/* The touch controls' render pass (onto a swapchain image that was just blitted to), framebuffers and
 * pipeline: made with every swapchain, which can change format. */
static int vk_make_overlay(void) {
    vk_cache_open();
    VkAttachmentDescription at = { 0 };
    at.format = G.sc_fmt; at.samples = VK_SAMPLE_COUNT_1_BIT;
    at.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at.initialLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; at.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference cr = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { 0 };
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &cr;
    VkSubpassDependency dep = { 0 };
    dep.srcSubpass = VK_SUBPASS_EXTERNAL; dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT; dep.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo rpi = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    rpi.attachmentCount = 1; rpi.pAttachments = &at; rpi.subpassCount = 1; rpi.pSubpasses = &sp; rpi.dependencyCount = 1; rpi.pDependencies = &dep;
    VKOK(vkCreateRenderPass(G.dev, &rpi, NULL, &G.ov_rp));
    for (uint32_t i = 0; i < G.sc_n; i++) {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = G.sc_img[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = G.sc_fmt;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        VKOK(vkCreateImageView(G.dev, &vi, NULL, &G.sc_view[i]));
        VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fi.renderPass = G.ov_rp; fi.attachmentCount = 1; fi.pAttachments = &G.sc_view[i];
        fi.width = G.sc_ext.width; fi.height = G.sc_ext.height; fi.layers = 1;
        VKOK(vkCreateFramebuffer(G.dev, &fi, NULL, &G.sc_fb[i]));
    }
    if (!G.ov_pl) {
        VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT, 0, 3 * sizeof(float) };
        VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pli.setLayoutCount = 1; pli.pSetLayouts = &G.dsl; pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pcr;
        VKOK(vkCreatePipelineLayout(G.dev, &pli, NULL, &G.ov_pl));
    }
    VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = G.ov_vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = G.ov_fs; st[1].pName = "main";
    VkVertexInputBindingDescription bd = { 0, OV_STRIDE, VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription ad[4] = {
        { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 }, { 1, 0, VK_FORMAT_R32G32_SFLOAT, 8 },
        { 2, 0, VK_FORMAT_R32G32B32_SFLOAT, 16 }, { 3, 0, VK_FORMAT_R32G32B32_SFLOAT, 28 } };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bd;
    vi.vertexAttributeDescriptionCount = 4; vi.pVertexAttributeDescriptions = ad;
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba = { 0 };
    ba.blendEnable = VK_TRUE;
    ba.srcColorBlendFactor = ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    ba.dstColorBlendFactor = ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.colorWriteMask = 15;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vi; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pColorBlendState = &cb; pi.pDynamicState = &dy;
    pi.layout = G.ov_pl; pi.renderPass = G.ov_rp;
    VKOK(vkCreateGraphicsPipelines(G.dev, G.pcache, 1, &pi, NULL, &G.ov_pipe));
    ba.blendEnable = VK_FALSE;                           /* the same, writing nothing but alpha (vk_opaque) */
    ba.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
    VKOK(vkCreateGraphicsPipelines(G.dev, G.pcache, 1, &pi, NULL, &G.ov_alpha_pipe));
    return 0;
}

/* ---- init ------------------------------------------------------------------------------------- */

static int vk_init_frames(void) {
    VkCommandPoolCreateInfo pi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    pi.queueFamilyIndex = G.qfam;
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VKOK(vkCreateCommandPool(G.dev, &pi, NULL, &G.once_pool));
    for (int i = 0; i < VK_NFRAMES; i++) {
        vk_frame *f = &G.fr[i];
        VKOK(vkCreateCommandPool(G.dev, &pi, NULL, &f->pool));
        VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VKOK(vkCreateFence(G.dev, &fi, NULL, &f->fence));
        /* A frame's scratch starts small and grows when a frame needs more: three buffers of the
         * worst case at 48 B a vertex were 94 MB of resident memory for nothing (docs/43). */
        const VkDeviceSize vstart = (VkDeviceSize)4 << 20;    /* 16 MB x 3 cuadros + 48 MB de mallas fijas cerraba el juego al entrar al partido; crece solo si hace falta */
        if (vk_make_buffer(vstart, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                           VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &f->vbuf, &f->vmem, &f->vmap) != 0) return -1;
        f->vsize = vstart;
        f->rawsize = (VkDeviceSize)2 << 20;
        f->idx16size = (VkDeviceSize)512 << 10;
        f->idx32size = (VkDeviceSize)64 << 10;
        if (vk_make_buffer(f->rawsize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &f->rawbuf, &f->rawmem, &f->rawmap) != 0) return -1;
        if (vk_make_buffer(f->idx16size, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &f->idx16buf, &f->idx16mem, &f->idx16map) != 0) return -1;
        if (vk_make_buffer(f->idx32size, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &f->idx32buf, &f->idx32mem, &f->idx32map) != 0) return -1;
        f->direct_started = 0;
        {
            VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            ai.descriptorPool = G.dpool; ai.descriptorSetCount = 1; ai.pSetLayouts = &G.dsl1;
            if (vkAllocateDescriptorSets(G.dev, &ai, &f->set1) != VK_SUCCESS) return -1;
            vk_write_frame_set1(f);
        }
        VKOK(vkCreateFence(G.dev, &fi, NULL, &f->ufence));
        {
            VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
            ai.commandPool = f->pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
            VKOK(vkAllocateCommandBuffers(G.dev, &ai, &f->upcb));
            VKOK(vkAllocateCommandBuffers(G.dev, &ai, &f->pcb));
            VkCommandBuffer dcb[8];
            ai.commandBufferCount = 8;
            VKOK(vkAllocateCommandBuffers(G.dev, &ai, dcb));
            memcpy(f->dcb, dcb, sizeof dcb);
            f->dcb_n = 0;
        }
        if (vk_make_buffer(VK_TSTAGE_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                           &f->tstage, &f->tmem, &f->tmap) != 0) return -1;
        {
            VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            ai.descriptorPool = G.dpool; ai.descriptorSetCount = 1; ai.pSetLayouts = &G.tex_dsl;
            if (vkAllocateDescriptorSets(G.dev, &ai, &f->tex_set) != VK_SUCCESS) return -1;
            vk_write_tex_set(f);
        }
        f->ready = 0;
    }
    return 0;
}

static int g_gl_timing;                       /* defined with PES11_GL_TIMING below */
static uint64_t g_gl_ns[6];
static inline uint64_t gl_now(void);

/* The slot's previous frame is over: its pool, vertex space and staging are ours again. */
static void vk_frame_ready(void) {
    vk_frame *f = &G.fr[G.fidx];
    if (f->ready) return;
    const uint64_t _w = g_gl_timing > 0 ? gl_now() : 0;
    vk_wait_fence(f->fence, 0);
    if (_w) g_gl_ns[5] += gl_now() - _w;          /* waiting for the GPU: the frame is GPU-bound */
    if (f->up_open) vk_up_flush();
    vk_up_wait();                                 /* prior standalone upload (if any) is complete */
    vkResetCommandPool(G.dev, f->pool, 0);
    f->up_open = 0;
    f->dcb_n = 0;
    f->voff = 0;
    f->toff = 0;
    f->direct_started = 0;
    gp_leer();

    f->ready = 1;
}

int pes11_ge_gl_enable(int scale) {
    G.scale = scale < 1 ? 1 : scale > 4 ? 4 : scale;
    if (G.wide_max < 480) G.wide_max = 480;
    if (G.wide < 480 || G.wide > G.wide_max) G.wide = 480;
    {
        const char *mask = getenv("PES11_GLX");
        if (mask) g_glx = (int)strtol(mask, NULL, 0);
        fprintf(stderr, "ge_vk: fill-rate options 0x%X\n", g_glx);
    }
#if !defined(__ANDROID__) && !defined(PES11_VK_HEADLESS)
    fprintf(stderr, "ge_vk: only the Android surface is implemented\n");
    return -1;
#else
#ifndef PES11_VK_HEADLESS
    if (!pes11_vk_window) { fprintf(stderr, "ge_vk: no window\n"); return -1; }
    const char *iext[2] = { "VK_KHR_surface", "VK_KHR_android_surface" };
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = "PES2011"; app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ii = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ii.pApplicationInfo = &app; ii.enabledExtensionCount = 2; ii.ppEnabledExtensionNames = iext;
#else
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = "PES2011"; app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ii = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ii.pApplicationInfo = &app;                  /* tests (tools/ge_dump): no window, no surface */
#endif
    uint32_t np = 1;
    VkResult r;
    for (;;) {
        if (vk_open() != 0) return -1;
        r = vkCreateInstance(&ii, NULL, &G.inst);
        if (r == VK_SUCCESS) {
            vk_resolve(G.inst);
#ifndef PES11_VK_HEADLESS
            VkAndroidSurfaceCreateInfoKHR si = { VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR };
            si.window = (struct ANativeWindow *)pes11_vk_window;
            r = vkCreateAndroidSurfaceKHR(G.inst, &si, NULL, &G.surf);
#endif
            if (r == VK_SUCCESS) {
                np = 1;
                r = vkEnumeratePhysicalDevices(G.inst, &np, &G.phys);
                if ((r == VK_SUCCESS || r == VK_INCOMPLETE) && np >= 1) break;
                if (G.surf) vkDestroySurfaceKHR(G.inst, G.surf, NULL);
                G.surf = VK_NULL_HANDLE;
            }
            vkDestroyInstance(G.inst, NULL);
            G.inst = VK_NULL_HANDLE;
        }
        fprintf(stderr, "ge_vk: no Vulkan device (%d)\n", (int)r);
        return -1;
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(G.phys, &props);
    /* La instancia es Vulkan 1.1 (VK_API_VERSION_1_1); props.apiVersion es el maximo del driver. */
    fprintf(stderr, "ge_vk: %s, Vulkan 1.1 (driver %u.%u)\n", props.deviceName,
            VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion));
    snprintf(G.gpu_name, sizeof G.gpu_name, "%s", props.deviceName);
    /* Push constants have to take the whole draw state. The minimum a Vulkan device must offer is 128
     * bytes, which is the state before the hardware transform; a device that small keeps that and the
     * transform stays on the CPU (docs/43). */
    if (props.limits.maxPushConstantsSize < sizeof(vk_pc)) {
        g_pc_bytes = props.limits.maxPushConstantsSize & ~3u;
        fprintf(stderr, "ge_vk: push constants %u < %u: PES11_GPU_XFORM not available\n",
                props.limits.maxPushConstantsSize, (unsigned)sizeof(vk_pc));
    } else {
        g_xf_backend = 2;                    /* unskinned and skinned (docs/43) */
        _Static_assert(sizeof(vk_pc) <= 128, "a Vulkan device must take the draw state");
    }
    if (getenv("PES11_GPU_XFORM"))
        fprintf(stderr, "ge_vk: hardware vertex transform %s (push constants %u)\n",
                g_xf_backend ? "on" : "unavailable", g_pc_bytes);
    vkGetPhysicalDeviceMemoryProperties(G.phys, &G.mem);
    VkPhysicalDeviceFeatures feat;
    vkGetPhysicalDeviceFeatures(G.phys, &feat);
    G.depth_clamp = feat.depthClamp != 0;
    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(G.phys, &nq, NULL);
    VkQueueFamilyProperties qp[16];
    if (nq > 16) nq = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(G.phys, &nq, qp);
    G.qfam = UINT32_MAX;
    for (uint32_t i = 0; i < nq && G.qfam == UINT32_MAX; i++) {
        VkBool32 pres = VK_TRUE;
        if (G.surf) vkGetPhysicalDeviceSurfaceSupportKHR(G.phys, i, G.surf, &pres);
        if ((qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && pres) G.qfam = i;
    }
    if (G.qfam == UINT32_MAX) { fprintf(stderr, "ge_vk: no graphics queue that presents\n"); return -1; }
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    qi.queueFamilyIndex = G.qfam; qi.queueCount = 1; qi.pQueuePriorities = &prio;
    const char *dext[1] = { "VK_KHR_swapchain" };
    VkPhysicalDeviceFeatures en = { 0 };
    en.depthClamp = feat.depthClamp;
    VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi; di.enabledExtensionCount = G.surf ? 1 : 0; di.ppEnabledExtensionNames = dext;
    di.pEnabledFeatures = &en;
    VKOK(vkCreateDevice(G.phys, &di, NULL, &G.dev));
    vkGetDeviceQueue(G.dev, G.qfam, 0, &G.queue);

    /* the one render pass: colour + depth, loaded and stored, always in their attachment layouts */
    VkAttachmentDescription at[2] = { { 0 }, { 0 } };
    at[0].format = COLOR_FMT; at[0].samples = VK_SAMPLE_COUNT_1_BIT;
    at[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[0].initialLayout = at[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    at[1] = at[0];
    at[1].format = DEPTH_FMT;
    at[1].initialLayout = at[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference cr = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL }, dr = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { 0 };
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &cr; sp.pDepthStencilAttachment = &dr;
    VkSubpassDependency dep[2] = { { 0 }, { 0 } };
    const VkPipelineStageFlags ST = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags AC = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[0].srcSubpass = VK_SUBPASS_EXTERNAL; dep[0].dstSubpass = 0; dep[0].srcStageMask = ST | VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep[0].dstStageMask = ST; dep[0].srcAccessMask = AC | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT; dep[0].dstAccessMask = AC;
    dep[1].srcSubpass = 0; dep[1].dstSubpass = VK_SUBPASS_EXTERNAL; dep[1].srcStageMask = ST;
    dep[1].dstStageMask = ST | VK_PIPELINE_STAGE_TRANSFER_BIT; dep[1].srcAccessMask = AC;
    dep[1].dstAccessMask = AC | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    VkRenderPassCreateInfo rpi = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    rpi.attachmentCount = 2; rpi.pAttachments = at; rpi.subpassCount = 1; rpi.pSubpasses = &sp; rpi.dependencyCount = 2; rpi.pDependencies = dep;
    /* Variants that differ only in load/store actions are compatible with each other (same formats, same
     * layouts): the pipelines work with all of them. Index bits: 1 clear the colour, 2 clear the depth,
     * 4 do not keep the depth afterwards. On a tiler a CLEAR load never reads the image from memory and a
     * DONT_CARE store never writes it back. */
    for (int v = 0; v < 8; v++) {
        VkAttachmentDescription av[2] = { at[0], at[1] };
        av[0].loadOp = (v & 1) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        av[1].loadOp = (v & 2) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        av[1].storeOp = (v & 4) ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderPassCreateInfo rv = rpi;
        rv.pAttachments = av;
        VKOK(vkCreateRenderPass(G.dev, &rv, NULL, &G.rpv[v]));
    }
    G.rp = G.rpv[0];

    /* Set 0: the texture (ge.frag). Set 1: the transform block (dynamic offset) and the frame
     * slot's raw vertex buffer for the GPU vertex pull (ge_pull.vert). */
    VkDescriptorSetLayoutBinding lb0 = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo li0 = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li0.bindingCount = 1; li0.pBindings = &lb0;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li0, NULL, &G.dsl));
    VkDescriptorSetLayoutBinding lb1[2] = {
        { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL } };
    VkDescriptorSetLayoutCreateInfo li1 = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li1.bindingCount = 2; li1.pBindings = lb1;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &li1, NULL, &G.dsl1));
    VkDescriptorSetLayoutBinding tlb = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo tli = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    tli.bindingCount = 1; tli.pBindings = &tlb;
    VKOK(vkCreateDescriptorSetLayout(G.dev, &tli, NULL, &G.tex_dsl));
    VkPushConstantRange tpr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 12 * sizeof(uint32_t) };
    VkPipelineLayoutCreateInfo tpli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    tpli.setLayoutCount = 1; tpli.pSetLayouts = &G.tex_dsl; tpli.pushConstantRangeCount = 1; tpli.pPushConstantRanges = &tpr;
    VKOK(vkCreatePipelineLayout(G.dev, &tpli, NULL, &G.tex_pl));
    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, g_pc_bytes };
    VkDescriptorSetLayout two[2] = { G.dsl, G.dsl1 };
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount = 2; pli.pSetLayouts = two; pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pcr;
    VKOK(vkCreatePipelineLayout(G.dev, &pli, NULL, &G.pl));
    VkDescriptorPoolSize ps[3] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DS_TOTAL },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, VK_NFRAMES },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * VK_NFRAMES } };
    VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    /* vkFreeDescriptorSets only returns the sets to the pool when it was created with
     * FREE_DESCRIPTOR_SET_BIT. Without it the frees in vk_drop_tex_image were ignored: after
     * streaming ~16 500 textures (balls preview, match) the pool ran dry and every later draw
     * fell back to the dummy white texture (black text blocks, missing menus). */
    dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpi.maxSets = VK_DS_TOTAL + 2 * VK_NFRAMES; dpi.poolSizeCount = 3; dpi.pPoolSizes = ps;
    VKOK(vkCreateDescriptorPool(G.dev, &dpi, NULL, &G.dpool));
    if (vk_make_buffer(VK_XF_RING, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                       &G.xfbuf, &G.xfmem, &G.xfmap) != 0) return -1;
    memset(G.xfmap, 0, VK_XF_BLOCK);             /* block 0: "no hardware transform" */
    VkShaderModuleCreateInfo mi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    mi.codeSize = sizeof ge_vert_spv; mi.pCode = ge_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.vs));
    mi.codeSize = sizeof ge_pull_vert_spv; mi.pCode = ge_pull_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.vs_pull));
    mi.codeSize = sizeof ge_tex_comp_spv; mi.pCode = ge_tex_comp_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.tex_cs));
    mi.codeSize = sizeof ge_frag_spv; mi.pCode = ge_frag_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.fs));
    mi.codeSize = sizeof ui2d_vert_spv; mi.pCode = ui2d_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.ui_vs));
    mi.codeSize = sizeof ui2d_pull_vert_spv; mi.pCode = ui2d_pull_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.ui_vs_pull));
    mi.codeSize = sizeof ui2d_frag_spv; mi.pCode = ui2d_frag_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.ui_fs));
    mi.codeSize = sizeof p3d_vert_spv; mi.pCode = p3d_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.p3_vs));
    mi.codeSize = sizeof p3d_pull_vert_spv; mi.pCode = p3d_pull_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.p3_vs_pull));
    mi.codeSize = sizeof p3d_frag_spv; mi.pCode = p3d_frag_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.p3_fs));
    mi.codeSize = sizeof ov_vert_spv; mi.pCode = ov_vert_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.ov_vs));
    mi.codeSize = sizeof ov_frag_spv; mi.pCode = ov_frag_spv;
    VKOK(vkCreateShaderModule(G.dev, &mi, NULL, &G.ov_fs));
    {
        VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        VkPipelineShaderStageCreateInfo cst = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
        cst.stage = VK_SHADER_STAGE_COMPUTE_BIT; cst.module = G.tex_cs; cst.pName = "main";
        cpi.stage = cst; cpi.layout = G.tex_pl;
        vk_cache_open();
        const uint64_t ct0 = vk_usec();
        if (vkCreateComputePipelines(G.dev, G.pcache, 1, &cpi, NULL, &G.tex_pipe) != VK_SUCCESS) {
            G.tex_pipe = VK_NULL_HANDLE;
            fprintf(stderr, "ge_vk: texture decode compute pipeline failed; decoding on the CPU\n");
        } else vk_load_add(2, ct0);
    }
    vk_make_samplers();
    {   /* the lettering's: linear, clamped, whatever the player's choice for the game's textures */
        VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_LINEAR; si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; si.maxLod = 0.25f;
        VKOK(vkCreateSampler(G.dev, &si, NULL, &G.font_samp));
    }
    if (vk_init_frames() != 0) return -1;
    {   /* a 1x1 white texture for the draws without one: the pipeline layout always has a set */
        static const uint32_t white = 0xFFFFFFFFu;
        if (vk_upload_texture(&G.dummy, &white, 1, 1) != 0) return -1;
    }
    G.verts = (gl_vert *)malloc(sizeof(gl_vert) * GL_MAX_VERTS);
    if (!G.verts) return -1;
    if (G.surf && vk_make_swapchain() != 0) return -1;
    G.ready = 1;
    G.on = 1;
    return 0;
#endif
}

const char *pes11_ge_gpu_name(void) { return G.gpu_name; }

void pes11_ge_gl_configure(int scale, int smooth_textures, int smooth_present) {
    if (scale > 0 && (scale > 4 ? 4 : scale) != G.scale) {
        G.scale = scale > 4 ? 4 : scale;
        gl_drop_all_targets();
    }
    if (G.smooth_tex != !!smooth_textures || !G.sampler[0]) {
        G.smooth_tex = !!smooth_textures;
        vkDeviceWaitIdle(G.dev);
        for (int i = 0; i < VK_DS_PER_TEX; i++) if (G.sampler[i]) vkDestroySampler(G.dev, G.sampler[i], NULL);
        vk_make_samplers();
        for (int i = 0; i < GL_TEX_CACHE; i++) if (G.tex[i].img_valid) vk_write_sets(&G.tex[i]);
        vk_write_sets(&G.dummy);
    }
    G.smooth_present = !!smooth_present;
    fprintf(stderr, "ge_vk: internal resolution %dx%d, textures %s, picture scaled %s\n", 480 * G.scale, 272 * G.scale,
            smooth_textures ? "smoothed" : "sharp", smooth_present ? "smoothly" : "sharp");
}

void pes11_ge_gl_set_wide_max(int max) {
    max = max < 480 ? 480 : max > 1024 ? 1024 : max & ~1;
    if (max == G.wide_max) return;
    if (G.ready) gl_drop_all_targets();
    G.wide_max = max;
    if (G.wide > max) G.wide = max;
}

static void set_wide_job(uint64_t w, uint64_t unused) {
    (void)unused;
    G.wide = (int)w < 480 ? 480 : (int)w > G.wide_max ? G.wide_max : (int)w;
    g_view_wide = G.wide;
}

void pes11_ge_gl_set_wide(int w) {
    static int last = -1;
    w &= ~1;
    if (w != last) { last = w; pes11_ge_post(set_wide_job, (uint64_t)w, 0); }
}

static uint32_t gl_fb_key(uint32_t addr) { return addr & 0x00FFFFFFu; }

static gl_target *gl_find_target(uint32_t addr, int create) {
    const uint32_t key = gl_fb_key(addr);
    gl_target *victim = NULL;
    for (int i = 0; i < GL_MAX_TARGETS; i++) {
        gl_target *t = &G.target[i];
        if (t->valid && t->addr == key) return t;
        if (!victim || (victim->valid && (!t->valid || t->drawn_at < victim->drawn_at))) victim = t;
    }
    if (!create) return NULL;
    if (victim->valid) {
        gl_flush();                      /* queued commands may still draw into it */
        vkDeviceWaitIdle(G.dev);
        gl_drop_target(victim);
    }
    if (gl_make_target(victim, G.wide_max * G.scale, 272 * G.scale) != 0) { gl_drop_target(victim); return NULL; }
    victim->addr = key;
    victim->drawn_at = 0;
    return victim;
}
static inline void gl_put(gl_vert *o, float x, float y, float z, float w, float u, float v, uint32_t col,
                          float fog) {
    o->x = x; o->y = y; o->z = z; o->w = w; o->u = u; o->v = v; o->col = col; o->fog = fog;
}

static int vk_blend_factor(int sel, int is_src) {
    switch (sel) {
    case 0:  return is_src ? VK_BLEND_FACTOR_DST_COLOR : VK_BLEND_FACTOR_SRC_COLOR;
    case 1:  return is_src ? VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 2: case 6:  return VK_BLEND_FACTOR_SRC_ALPHA;                 /* 6 is 2x: approximated */
    case 3: case 7:  return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 4: case 8:  return VK_BLEND_FACTOR_DST_ALPHA;
    case 5: case 9:  return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    default: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    }
}

/* Everything a draw call depends on. Consecutive primitives whose state is byte-for-byte equal are
 * merged into one call. `fbo` and `tex` are 1 + an index into G.target / G.tex. */
typedef struct {
    int fbo, tex;
    int clamp_u, clamp_v;
    int sx0, sy0, sx1, sy1;
    float xf[4], zf[2], tex_size[2];
    int gx;                          /* 0 off, 1 unskinned, 2 skinned (the shader does the bones too) */
    int bone;                        /* the block with the bones, lights and fog of a skinned draw */
    int flat, clear, clear_color, clear_alpha, clear_depth;
    int tex_func, tex_alpha, linear, mip, min_linear;
    int dither;                  /* store as 5 bits a channel, after the GE's matrix */
    uint16_t dmx[4];
    uint32_t env, fix, mask, fog_col;
    int atest, atest_func, atest_ref, atest_mask;
    int ztest, ztest_func, zwrite;
    int blend, blend_a, blend_b, blend_eq;
    int wide;                        /* the frame's width in PSP pixels (480, or more in widescreen) */
    int screen2d;                    /* vertices in x,y are 480-space screen pixels (through or sprite) */
    int keep_alpha;                  /* blending was dropped (gl_settle_opaque): destination alpha stays */
    int cull;                        /* face culling: 0 none, 1 back, 2 front (front = counter-clockwise on screen) */
    int pull;                        /* 1: indexed draw of raw vertices decoded by ge_pull.vert */
    int pull_through;                /* pull in through mode: screen coords and raw uv */
    int topo;                        /* pull topology: 0 triangle list, 1 strip, 2 fan */
    int p11vk;                       /* rasteriza P11VK: 1 capa 2D, 2 3D */
} gl_state;

/* Capa 2D en vivo por P11VK (PES11_P11VK_2D=0 la devuelve al GE). Las primitivas through cuyo
 * estado no esta cubierto siguen por el GE y se cuentan por motivo; no se aproximan. */
enum { UI_P11VK, UI_TEXFUNC, UI_MIP, UI_BLEND, UI_ATEST, UI_N };
static uint64_t g_ui_count[UI_N];
static int p11vk_2d_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("PES11_P11VK_2D"); on = !(e && *e == '0'); }
    return on;
}
static int p11vk_2d_why(const gl_state *st) {
    if (st->clear) return UI_P11VK;          /* color sin textura; las mascaras van en el pipeline */
    if (st->tex && st->tex_func != 0) return UI_TEXFUNC;
    if (st->tex && st->mip) return UI_MIP;
    if (st->blend && !(st->blend_a == 2 && st->blend_b == 3 && st->blend_eq == 0)) return UI_BLEND;
    if (st->atest && st->atest_func != 6) return UI_ATEST;
    return UI_P11VK;
}
/* 3D en vivo (PES11_P11VK_3D=0 lo devuelve al GE). */
static uint64_t g_3d_count;
static int p11vk_3d_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("PES11_P11VK_3D"); on = !(e && *e == '0'); }
    return on;
}
static void p11vk_2d_mark(gl_state *st, int through) {
    st->p11vk = through ? (p11vk_2d_on() && p11vk_2d_why(st) == UI_P11VK ? 1 : 0)
                        : (p11vk_3d_on() ? 2 : 0);
}
static void p11vk_2d_tally(const gl_state *st, int through) {
    if (through && p11vk_2d_on()) g_ui_count[p11vk_2d_why(st)]++;
    if (!through && p11vk_3d_on()) g_3d_count++;
}
/* PES11_GL_TIMING=1: wall time spent in each stage of gl_flush, printed every
 * 300 presents. The way to find which GL call a mobile driver stalls on. */
#include <time.h>
static int g_gl_timing = -1;
static uint64_t g_gl_flushes;
static inline uint64_t gl_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#define GL_T(i) do { if (g_gl_timing) { uint64_t _n = gl_now(); g_gl_ns[i] += _n - _t; _t = _n; } } while (0)

/* The frame so far: draw commands over one CPU-side vertex array. Nothing is
 * sent to the GPU until gl_flush() -- once per presented frame -- because on
 * a mobile driver (measured on Adreno 610) every write to a vertex buffer in
 * mid-frame costs ~0.7 ms, however it is done (glBufferData, glBufferSubData
 * or an unsynchronized map): ~200 batches made a match frame take 180 ms. */
typedef struct { gl_state st; uint32_t first, count; uint32_t raw_base, raw_stride; int idx16; } gl_cmd;
#define GL_MAX_CMDS 16384
static gl_cmd *g_cmds;
static uint32_t g_ncmds, g_nverts;
/* GPU vertex pull staging for the flush being built: raw PSP vertices, expanded triangle source
 * indices (u32) and one temporary corner list for the primitive being decoded. */
static uint8_t *g_raw;
static uint32_t g_nraw, g_raw_cap;
static uint16_t *g_idx16;
static uint32_t g_nidx16, g_idx16_cap;
static uint32_t *g_idx32;
static uint32_t g_nidx32, g_idx32_cap;
static uint32_t *g_corners;
static uint32_t g_corners_cap;
/* The texture the draw_ctx describes, as a GL texture: decoded once and kept
 * until its address is seen with different parameters, palette or content.
 *
 * This runs for every textured primitive, so the common case must be nearly
 * free: what identifies the content (tex_hash, ge.c) is worked out once per
 * draw, entries are found through a small hash index (not a scan). */
static uint64_t g_flush_seq = 1;     /* counts the submissions of queued draws (gl_tex.queued) */
static int g_tex_opaque;             /* of the texture gl_texture just returned */
/* Última textura resuelta: la mayoría de primitivas seguidas usan la misma y se ahorra el hash. */
static struct { int idx; uint32_t addr, ch, dh; int w, h, fmt, bufw, sw, levels; } g_tex_last;
static int gl_tex_remember(gl_tex *e, uint32_t addr, uint32_t ch, uint32_t dh, const texture *t, int levels) {
    const int idx = (int)(e - G.tex) + 1;
    g_tex_last.idx = idx; g_tex_last.addr = addr; g_tex_last.ch = ch; g_tex_last.dh = dh;
    g_tex_last.w = t->w; g_tex_last.h = t->h; g_tex_last.fmt = t->fmt; g_tex_last.bufw = t->bufw;
    g_tex_last.sw = t->swizzled; g_tex_last.levels = levels;
    return idx;
}

/* Past the soft limit, free the textures nobody has used for a while (PPSSPP: 200 frames, 6 for the palette
 * variants); past the hard limit, anything older than the frames still in flight. Runs every 13 frames.
 * A slot a queued draw points at is never touched. */
static void vk_tex_trim(void) {
    if (g_tex_bytes <= VK_TEX_SOFT) return;
    const uint64_t age_old = 200, age_clut = 6, age_min = 8;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1 && g_tex_bytes <= VK_TEX_HARD) break;
        for (int i = 0; i < GL_TEX_CACHE; i++) {
            gl_tex *e = &G.tex[i];
            if (!e->img_valid || !e->slab || e->queued == g_flush_seq) continue;
            const uint64_t idle = G.tick - e->used_at;
            if (idle >= (pass == 0 ? (e->clut_hash ? age_clut : age_old) : age_min)) vk_drop_tex_image(e);
            if (pass == 1 && g_tex_bytes <= VK_TEX_HARD) break;
        }
    }
}

GE_STAGE static int gl_texture(const draw_ctx *c) {
    GF_FASE(GF_TEXTURA);
    const texture *t = &c->tex;
    const uint32_t addr = ((S.cmd[C_TEXBUFW0] & 0xFF0000u) << 8) | S.cmd[C_TEXADDR0];
    tex_hash((texture *)t);
    const uint32_t ch = t->clut_hash;
    if (t->w > 512 || t->h > 512) return 0;
    /* Vulkan wants each level half the one above: stop at the first that is not. */
    int levels = 1;
    while (levels <= c->nmip && c->mip[levels - 1].w == (t->w >> levels ? t->w >> levels : 1) &&
           c->mip[levels - 1].h == (t->h >> levels ? t->h >> levels : 1))
        levels++;
    const uint32_t dh = t->sample;
    if (g_tex_last.idx) {
        gl_tex *le = &G.tex[g_tex_last.idx - 1];
        if (le->img_valid && le->levels >= levels && g_tex_last.addr == addr && g_tex_last.ch == ch &&
            g_tex_last.dh == dh && g_tex_last.w == t->w && g_tex_last.h == t->h && g_tex_last.fmt == t->fmt &&
            g_tex_last.bufw == t->bufw && g_tex_last.sw == t->swizzled && le->addr == addr &&
            le->clut_hash == ch && le->data_hash == dh && le->w == t->w && le->h == t->h &&
            le->fmt == t->fmt && le->bufw == t->bufw && le->swizzled == t->swizzled) {
            le->used_at = G.tick; le->queued = g_flush_seq; g_tex_opaque = le->opaque;
            return g_tex_last.idx;
        }
    }

    /* Open addressing on (address, palette and shape). */
    uint32_t h = (addr * 2654435761u) ^ (ch * 40503u) ^ (uint32_t)(t->w << 4 | t->h << 16 | t->fmt);
    h ^= h >> 15;
    gl_tex *e = NULL, *victim = NULL;
    for (int probe = 0; probe < 8; probe++) {
        gl_tex *x = &G.tex[(h + (uint32_t)probe) % GL_TEX_CACHE];
        if (x->img_valid && x->addr == addr && x->clut_hash == ch && x->w == t->w && x->h == t->h &&
            x->fmt == t->fmt && x->bufw == t->bufw && x->swizzled == t->swizzled) {
            e = x;
            break;
        }
        if (!victim || (victim->img_valid && (!x->img_valid || x->used_at < victim->used_at))) victim = x;
    }

    /* Content check on every use (a game may redraw a texture in place between
     * two primitives): the 48-sample hash of tex_hash (ge.c), once per draw. */
    if (e && e->data_hash == dh && e->levels >= levels) {
        e->used_at = G.tick; e->queued = g_flush_seq; g_tex_opaque = e->opaque;
        return gl_tex_remember(e, addr, ch, dh, t, levels);
    }
    if (!e) e = victim;
    const uint64_t tload = vk_usec();

    if (t->cesped) {                                   /* cesped de PS2 del estadio (ge_cesped.c) */
        int lado;
        const uint32_t *px = cs_pixeles(t->cesped, &lado);
        if (e->queued == g_flush_seq) gl_flush();
        if (vk_upload_mips(e, px, lado, lado, CS_SUBIDA) != 0) return 0;
        e->queued = g_flush_seq;
        e->addr = addr; e->w = t->w; e->h = t->h; e->fmt = t->fmt; e->bufw = t->bufw;
        e->swizzled = t->swizzled; e->clut_hash = ch; e->data_hash = dh;
        e->used_at = G.tick;
        e->opaque = g_tex_opaque = t->cesped < CS_CORTE;
        G.tex_uploads++;
        vk_load_add(0, tload);
        return gl_tex_remember(e, addr, ch, dh, t, levels);
    }

    /* GPU decode: raw surface + palette to the compute shader, RGBA8 straight into the image. */
    static int gpu_tex_env = -1;
    if (gpu_tex_env < 0) { const char *e = getenv("PES11_GPU_TEX"); gpu_tex_env = !(e && *e == '0'); }
    if (G.tex_pipe && gpu_tex_env) {
        texture lv[8];
        uint32_t needs[8];
        int ok = 1;
        lv[0] = *t;
        for (int i = 0; i < levels; i++) {
            if (i > 0) lv[i] = mip_level(c, i);
            const uint32_t need = tex_gpu_need(&lv[i]);
            if (!need) { ok = 0; break; }
            needs[i] = need;
            if (i > 0) {
                const uint8_t *raw = (const uint8_t *)psp_mem_ptr(c->mip[i - 1].addr, need);
                if (!raw) { ok = 0; break; }
                lv[i].data = raw;
            }
        }
        if (ok && e->queued == g_flush_seq) gl_flush();
        if (ok && vk_upload_mips_gpu(e, lv, needs, levels) == 0) {
            e->queued = g_flush_seq;
            e->addr = addr; e->w = t->w; e->h = t->h; e->fmt = t->fmt; e->bufw = t->bufw;
            e->swizzled = t->swizzled; e->clut_hash = ch; e->data_hash = dh;
            e->used_at = G.tick;
            e->opaque = g_tex_opaque = tex_gpu_opaque(lv, levels);
            G.tex_uploads++; G.tex_gpu_uploads++;
            vk_load_add(0, tload);
            return gl_tex_remember(e, addr, ch, dh, t, levels);
        }
    }

    static uint32_t pixels[512 * 512 * 2];      /* all the levels, one after another */
    const uint32_t *up = pixels;
    const int uw = t->w, uh = t->h;
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) pixels[y * t->w + x] = tex_fetch(t, x, y);
    size_t texels = (size_t)t->w * (size_t)t->h;
    for (int i = 1; i < levels; i++) {
        const texture l = mip_level(c, i);
        for (int y = 0; y < l.h; y++)
            for (int x = 0; x < l.w; x++) pixels[texels + (size_t)(y * l.w + x)] = tex_fetch(&l, x, y);
        texels += (size_t)l.w * (size_t)l.h;
    }
    /* Only a slot a queued draw still points at must wait for those draws to be sent: the copy is ordered
     * after everything already submitted and before what is submitted later, so any other slot can be
     * filled in the middle of a batch (one render pass per frame instead of one per texture). */
    if (e->queued == g_flush_seq) gl_flush();
    const int up_rc = vk_upload_mips(e, up, uw, uh, levels);
    if (up_rc != 0) return 0;
    e->queued = g_flush_seq;
    e->addr = addr; e->w = t->w; e->h = t->h; e->fmt = t->fmt; e->bufw = t->bufw;
    e->swizzled = t->swizzled; e->clut_hash = ch; e->data_hash = dh;
    e->used_at = G.tick;
    {
        uint32_t all = 0xFF000000u;
        for (size_t i = 0; i < texels; i++) all &= up[i];
        e->opaque = g_tex_opaque = (all >> 24) == 0xFF;
    }
    G.tex_uploads++;
    vk_load_add(0, tload);
    return gl_tex_remember(e, addr, ch, dh, t, levels);
}

/* A clear of colour, alpha and depth over the whole frame, in one flat colour: the game's way to start
 * one (eight 64 wide strips). Becomes vkCmdClearAttachments. Returns 1 if it was that. */
static int gl_full_clear(const gl_cmd *cmd) {
    const gl_state *st = &cmd->st;
    if (!(g_glx & GLX_CLEAR) || !st->clear_color || !st->clear_alpha || !st->clear_depth) return 0;
    if (st->sx0 > 0 || st->sy0 > 0 || st->sx1 < 479 || st->sy1 < 271 || cmd->count < 3) return 0;
    const gl_vert *v = &G.verts[cmd->first];
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, area = 0;
    for (uint32_t i = 0; i < cmd->count; i++) {
        if (v[i].col != v[0].col || v[i].z != v[0].z || v[i].w != 1.0f) return 0;
        x0 = fminf(x0, v[i].x); x1 = fmaxf(x1, v[i].x);
        y0 = fminf(y0, v[i].y); y1 = fmaxf(y1, v[i].y);
    }
    for (uint32_t i = 0; i + 2 < cmd->count; i += 3)
        area += fabsf((v[i + 1].x - v[i].x) * (v[i + 2].y - v[i].y) - (v[i + 2].x - v[i].x) * (v[i + 1].y - v[i].y)) * 0.5f;
    const float pad = (float)(st->wide - 480) / 2.0f;
    if (x0 > -pad || x1 < 480.0f + pad || y0 > 0.0f || y1 < 272.0f) return 0;
    if (area < (x1 - x0) * (y1 - y0) - 1.0f) return 0;           /* strips with gaps between them */
    return 1;
}

/* Where the commands being recorded stand: the open pass and what is bound in it. */
typedef struct {
    int tgt; VkPipeline pipe; VkDescriptorSet set; VkBuffer vbuf; VkDeviceSize vbase;
    VkDescriptorSet s1;              /* this frame slot's set 1 */
    VkBuffer idx16buf, idx32buf;     /* this frame slot's index buffers */
    VkDeviceSize rawbase, idxbase16, idxbase32; /* bases of this flush (0: raw/indices are direct per-frame buffers) */
    VkBuffer ibuf;                   /* index buffer bound (slot's idx16/idx32 buffer) */
    int have_ib, ibuf16;
    VkDeviceSize xbase;              /* this flush's first block in the ring */
    uint32_t xoff;                   /* the dynamic offset bound for binding 1 */
    int have_vp, have_sc, have_bc, have_pc, have_s1;        /* dynamic state already set in this command buffer */
    int idx;                                                 /* the command being run (its place in g_cmds) */
    int end_frame;                                           /* this flush ends the frame: last passes need not keep their depth */
    const int *last;                                         /* last command of each target in this flush */
    VkViewport vp; VkRect2D sc; float bc[4]; vk_pc pc;
} vk_rs;

static void vk_end_pass(VkCommandBuffer cb, vk_rs *rs) {
    if (!rs->tgt) return;
    vkCmdEndRenderPass(cb);
    rs->tgt = 0; rs->pipe = VK_NULL_HANDLE; rs->set = VK_NULL_HANDLE; rs->xoff = ~0u;
    rs->have_s1 = 0; rs->have_ib = 0;
}

/* 2D commands that cover the whole 480-wide screen (backdrops, fades, gradients and bars)
 * stretch to the wide frame. The game splits some of those layers into strips with the same
 * state, so the decision is made over the whole merged command. Only layers whose triangles
 * are each full-width spans or full-height strips are stretched: a batch of menu panels,
 * icons and text also spans the screen but is not a layer, and stretching it moved the
 * team-selection panels out of place. */
static void gl_stretch_2d(gl_cmd *cmd) {
    gl_state *st = &cmd->st;
    if (st->pull || !st->screen2d || st->wide <= 480 || cmd->count < 3) return;
    gl_vert *v = &G.verts[cmd->first];
    float all_lo = 1e9f, all_hi = -1e9f;
    int all_w = 1, all_h = 1;
    for (uint32_t i = 0; i + 2 < cmd->count; i += 3) {
        const float lo = fminf(v[i].x, fminf(v[i + 1].x, v[i + 2].x));
        const float hi = fmaxf(v[i].x, fmaxf(v[i + 1].x, v[i + 2].x));
        const float loy = fminf(v[i].y, fminf(v[i + 1].y, v[i + 2].y));
        const float hiy = fmaxf(v[i].y, fmaxf(v[i + 1].y, v[i + 2].y));
        all_lo = fminf(all_lo, lo); all_hi = fmaxf(all_hi, hi);
        if (hi - lo < 479.0f) all_w = 0;
        if (hiy - loy < 271.0f) all_h = 0;
    }
    if (!(all_lo <= 0.0f && all_hi >= 480.0f && (all_w || all_h))) return;
    const float k = (240.0f + (float)(st->wide - 480) / 2.0f) / 240.0f;
    for (uint32_t i = 0; i < cmd->count; i++) v[i].x = (v[i].x - 240.0f) * k + 240.0f;
}

/* Apply one command's state and draw it from the bound vertex buffer. */
static void gl_run(VkCommandBuffer cb, vk_rs *rs, const gl_cmd *cmd) {
    const gl_state *st = &cmd->st;
    const int s = G.scale;
    gl_target *tg = &G.target[st->fbo - 1];
    const int clear_now = st->clear && gl_full_clear(cmd);
    int began_cleared = 0;
    if (rs->tgt != st->fbo) {
        vk_end_pass(cb, rs);
        /* The pass starts with a full clear: no load at all. If it is the last pass of this target in the frame's
         * last flush, its depth is not kept; the next pass then clears the depth instead of loading it. */
        int end = rs->idx;
        while (end < (int)g_ncmds && (int)g_cmds[end].st.fbo == st->fbo) end++;
        const int final_pass = rs->end_frame && rs->last[st->fbo] < end;
        int v = 0;
        if (clear_now) v |= 3; else if (!tg->depth_valid) v |= 2;
        if (final_pass) v |= 4;
        tg->depth_valid = !final_pass;
        VkClearValue cv[2];
        memset(cv, 0, sizeof cv);
        cv[0].color.float32[3] = 1.0f;
        cv[1].depthStencil.depth = 1.0f;
        if (clear_now) {
            const gl_vert *cvv = &G.verts[cmd->first];
            cv[0].color.float32[0] = CR(cvv[0].col) / 255.0f; cv[0].color.float32[1] = CG(cvv[0].col) / 255.0f;
            cv[0].color.float32[2] = CB(cvv[0].col) / 255.0f; cv[0].color.float32[3] = (cvv[0].col >> 24) / 255.0f;
            cv[1].depthStencil.depth = fminf(fmaxf(cvv[0].z / 65535.0f, 0.0f), 1.0f);
            began_cleared = 1;
        }
        VkRenderPassBeginInfo bi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        bi.renderPass = G.rpv[v]; bi.framebuffer = tg->fb; bi.renderArea.extent.width = (uint32_t)tg->w; bi.renderArea.extent.height = (uint32_t)tg->h;
        bi.clearValueCount = 2; bi.pClearValues = cv;
        vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
        rs->tgt = st->fbo;
        VkDeviceSize off = rs->vbase;
        vkCmdBindVertexBuffers(cb, 0, 1, &rs->vbuf, &off);
        G.target_switches++;
    }
    if (clear_now && began_cleared) { G.draws++; return; }          /* the pass itself cleared */
    if (clear_now) {
        const gl_vert *v = &G.verts[cmd->first];
        VkClearAttachment ca[2] = { { 0 }, { 0 } };
        ca[0].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; ca[0].colorAttachment = 0;
        ca[0].clearValue.color.float32[0] = CR(v[0].col) / 255.0f; ca[0].clearValue.color.float32[1] = CG(v[0].col) / 255.0f;
        ca[0].clearValue.color.float32[2] = CB(v[0].col) / 255.0f; ca[0].clearValue.color.float32[3] = (v[0].col >> 24) / 255.0f;
        ca[1].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        ca[1].clearValue.depthStencil.depth = fminf(fmaxf(v[0].z / 65535.0f, 0.0f), 1.0f);
        VkClearRect cr = { { { 0, 0 }, { (uint32_t)tg->w, (uint32_t)tg->h } }, 0, 1 };
        vkCmdClearAttachments(cb, 2, ca, 1, &cr);
        G.draws++;
        return;
    }
    const int fast = (g_glx & GLX_FAST_MOD) && !st->clear && st->tex && st->tex_func == 0 && st->tex_alpha && !st->flat;
    vk_key k;
    memset(&k, 0, sizeof k);
    k.variant = (st->atest || !(g_glx & GLX_OPAQUE) ? PROG_ATEST : 0) | (fast ? PROG_FAST : 0) |
                (st->cull == 1 ? PROG_CULL_BACK : st->cull == 2 ? PROG_CULL_FRONT : 0) |
                (st->pull ? PROG_PULL : 0) | (st->p11vk == 1 ? PROG_P11VK : st->p11vk == 2 ? PROG_P11VK3D : 0) |
                (st->pull && st->topo == 1 ? PROG_STRIP : st->pull && st->topo == 2 ? PROG_FAN : 0);
    vk_pc pc;
    memset(&pc, 0, sizeof pc);
    const int pad = (st->wide - 480) / 2;            /* the 480 wide picture sits in the middle */
    memcpy(pc.xf, st->xf, sizeof pc.xf);
    pc.zw[0] = st->zf[0]; pc.zw[1] = st->zf[1]; pc.zw[2] = (float)pad; pc.zw[3] = st->wide * 0.5f;
    pc.tm[3] = st->flat;
    float blendc[4] = { 0, 0, 0, 1 };
    if (st->clear) {
        k.cmask = (st->clear_color ? 7 : 0) | (st->clear_alpha ? 8 : 0);
        k.ztest = st->clear_depth; k.zfunc = VK_COMPARE_OP_ALWAYS; k.zwrite = 1;
    } else {
        pc.tm[0] = st->tex != 0; pc.tm[1] = st->tex_func; pc.tm[2] = st->tex_alpha;
        pc.ts[0] = st->tex_size[0]; pc.ts[1] = st->tex_size[1];
        pc.ts[2] = CR(st->env) / 255.0f; pc.ts[3] = CG(st->env) / 255.0f; pc.env2[0] = CB(st->env) / 255.0f;
        pc.env2[1] = CR(st->fog_col) / 255.0f; pc.env2[2] = CG(st->fog_col) / 255.0f; pc.env2[3] = CB(st->fog_col) / 255.0f;
        if (st->dither) for (int y = 0; y < 4; y++) pc.dither[y] = st->dmx[y] | 0x10000u | (st->dither == 2 ? 0x20000u : 0) | ((uint32_t)s << 24);
        pc.at[0] = st->atest; pc.at[1] = st->atest_func; pc.at[2] = st->atest_ref; pc.at[3] = st->atest_mask;
        static const int ZF[8] = { VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_NOT_EQUAL,
                                   VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_GREATER_OR_EQUAL };
        k.ztest = st->ztest; k.zfunc = ZF[st->ztest_func & 7]; k.zwrite = st->zwrite;
        const uint32_t m = st->mask;
        int wa = (m >> 24) != 0xFF && !st->keep_alpha;
        if (st->blend) {
            static const int EQ[6] = { VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT,
                                       VK_BLEND_OP_MIN, VK_BLEND_OP_MAX, VK_BLEND_OP_ADD };
            k.blend = 1; k.eq = EQ[st->blend_eq > 5 ? 5 : st->blend_eq];
            k.src = vk_blend_factor(st->blend_a, 1); k.dst = vk_blend_factor(st->blend_b, 0);
            blendc[0] = CR(st->fix) / 255.0f; blendc[1] = CG(st->fix) / 255.0f; blendc[2] = CB(st->fix) / 255.0f;
            wa = 0;                  /* blending never touches destination alpha on a GE */
        }
        k.cmask = ((m & 0xFF) != 0xFF ? 1 : 0) | (((m >> 8) & 0xFF) != 0xFF ? 2 : 0) | (((m >> 16) & 0xFF) != 0xFF ? 4 : 0) | (wa ? 8 : 0);
    }
    VkPipeline p = vk_pipeline(&k);
    if (!p) return;
    if (p != rs->pipe) { vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p); rs->pipe = p; }
    VkViewport vp = { 0, 0, (float)(st->wide * s), (float)(272 * s), 0.0f, 1.0f };
    if (!rs->have_vp || memcmp(&rs->vp, &vp, sizeof vp)) { vkCmdSetViewport(cb, 0, 1, &vp); rs->vp = vp; rs->have_vp = 1; }
    VkRect2D sc;
    if (pad && st->sx0 <= 0 && st->sx1 >= 479) {     /* the whole screen: the whole wide frame */
        sc.offset.x = 0; sc.extent.width = (uint32_t)(st->wide * s);
    } else {
        sc.offset.x = (st->sx0 + pad) * s; sc.extent.width = (uint32_t)((st->sx1 - st->sx0 + 1) * s);
    }
    sc.offset.y = st->sy0 * s; sc.extent.height = (uint32_t)((st->sy1 - st->sy0 + 1) * s);
    if (!rs->have_sc || memcmp(&rs->sc, &sc, sizeof sc)) { vkCmdSetScissor(cb, 0, 1, &sc); rs->sc = sc; rs->have_sc = 1; }
    if (!rs->have_bc || memcmp(rs->bc, blendc, sizeof blendc)) { vkCmdSetBlendConstants(cb, blendc); memcpy(rs->bc, blendc, sizeof blendc); rs->have_bc = 1; }
    const gl_tex *tx = (!st->clear && st->tex) ? &G.tex[st->tex - 1] : &G.dummy;
    VkDescriptorSet ds = tx->set[(st->clamp_u ? 1 : 0) | (st->clamp_v ? 2 : 0) | (st->linear ? 4 : 0) | (st->mip ? (st->min_linear ? 16 : 8) : 0)];
    /* Without a block the draw reads the zeroed first one: mode 0, the CPU did everything. */
    const uint32_t xoff = st->bone >= 0
        ? (uint32_t)(rs->xbase + (VkDeviceSize)st->bone * VK_XF_BLOCK)
        : 0;                                     /* the zero block */
    if (ds != rs->set) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.pl, 0, 1, &ds, 0, NULL);
        rs->set = ds;
    }
    if (!rs->have_s1 || xoff != rs->xoff) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.pl, 1, 1, &rs->s1, 1, &xoff);
        rs->xoff = xoff; rs->have_s1 = 1;
    }
    /* El desplazamiento variable de cada primitiva va en baseVertex de vkCmdDrawIndexed:
     * asi pc.raw.x queda fijo (0) y no hay que reenviar push constants en cada dibujo cuando
     * el resto del estado no cambia. */
    pc.raw[0] = 0;
    pc.raw[1] = st->pull ? cmd->raw_stride : 0;
    pc.raw[2] = (st->pull && st->pull_through) ? 1u : 0u;
    pc.raw[3] = 0;
    if (!rs->have_pc || memcmp(&rs->pc, &pc, sizeof pc)) {
        vkCmdPushConstants(cb, G.pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, g_pc_bytes, &pc);
        rs->pc = pc; rs->have_pc = 1;
    }
    if (st->pull) {
        const int idx16 = cmd->idx16;
        const VkBuffer ibuf = idx16 ? rs->idx16buf : rs->idx32buf;
        const VkDeviceSize ibase = 0;
        if (!rs->have_ib || rs->ibuf != ibuf || rs->ibuf16 != idx16) {
            vkCmdBindIndexBuffer(cb, ibuf, ibase, idx16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
            rs->ibuf = ibuf; rs->ibuf16 = idx16; rs->have_ib = 1;
        }
        const uint32_t stride = cmd->raw_stride ? cmd->raw_stride : 1u;
        vkCmdDrawIndexed(cb, cmd->count, 1, cmd->first, (int32_t)(cmd->raw_base / stride), 0);
    } else {
        vkCmdDraw(cb, cmd->count, 1, cmd->first, 0);
    }
    G.draws++;
}
/* Last pull primitive's full CPU-side state. A match frame sends ~10 PRIMs per draw with the same
 * GE state (only VADDR/PRIM change), so rebuilding draw_setup, texture_setup, gl_state_of, the
 * texture lookup and the transform block for each one was most of the GE thread's CPU time.
 * G_state_ver only moves when a GE register/matrix really changes value; the other key fields catch
 * palette/texel epochs, flushes, frame and target changes. */
typedef struct {
    int valid;
    uint32_t state_ver, clut_gen, tex_epoch, glx;
    uint64_t flush_seq;
    int tick, wide, scale, type;
    int xf_bone, xf_mode, tex_opaque;
    uint32_t ambient;
    draw_ctx c;
    vformat f;
    gl_state base_st;
    gl_state settled[2];             /* base_st after gl_settle_opaque, per vopaque result */
    uint8_t settled_ok[2];
    int last_ncmds, last_vopaque;    /* previous pull command used this settled state */
    int flat_expand, topo, corner_list, direct_idx;  /* derivados de c/f/type, fijos en los aciertos */
    uint32_t raw_align;
} gl_pull_cache;
static gl_pull_cache g_pullc;
static void pull_cache_drop(void) { g_pullc.valid = 0; }
static int pull_cache_ok(uint32_t type) {
    const gl_pull_cache *k = &g_pullc;
    if (g_dump_on) return 0;
    if (!k->valid || !G.on || k->type != (int)type) return 0;
    if (k->state_ver != g_state_ver || k->clut_gen != g_clut_gen || k->tex_epoch != g_tex_epoch ||
        k->flush_seq != g_flush_seq || k->glx != (uint32_t)g_glx) return 0;
    if (k->wide != G.wide || k->scale != G.scale || k->tick != G.tick) return 0;
    if (k->base_st.fbo < 1 || k->base_st.fbo > GL_MAX_TARGETS || !G.target[k->base_st.fbo - 1].valid) return 0;
    return 1;
}

/* A primitive whose every pixel comes out with alpha 255 replaces what's behind it, whatever the
 * game's state says: an alpha test that 255 passes and "source alpha, one minus source alpha"
 * blending change nothing, and cost the GPU its early depth rejection and a read of the target.
 * Nearly all of a match frame is drawn with both on (docs/32 §10). */
GE_STAGE static void gl_settle_opaque(gl_state *st, const gl_vert *v, uint32_t count, int vopaque) {
    if (!(g_glx & GLX_OPAQUE) || st->clear || (!st->blend && !st->atest)) return;
    const int alpha_of_tex = st->tex && st->tex_alpha && st->tex_func != 1;
    if (alpha_of_tex && !g_tex_opaque) return;
    if (!(st->tex && st->tex_alpha && st->tex_func == 3)) {       /* "replace" ignores the vertices' alpha */
        if (v) {
            for (uint32_t i = 0; i < count; i++)
                if ((v[i].col >> 24) != 0xFF) return;
        } else if (!vopaque) {
            return;
        }
    }
    if (st->atest) {
        const int a = 255 & st->atest_mask, r = st->atest_ref & st->atest_mask, f = st->atest_func;
        const int pass = f == 1 || (f == 2 && a == r) || (f == 3 && a != r) || (f == 4 && a < r) ||
                         (f == 5 && a <= r) || (f == 6 && a > r) || (f == 7 && a >= r);
        if (pass) st->atest = st->atest_func = st->atest_ref = st->atest_mask = 0;
    }
    if (st->blend && st->blend_a == 2 && st->blend_b == 3 && st->blend_eq == 0) {
        st->blend = st->blend_a = st->blend_b = 0;
        st->fix = 0;
        st->keep_alpha = 1;
    }
}

/* One place where a draw command enters the flush queue: same state as the previous command simply
 * grows it (CPU-decoded vertices and GPU vertex-pull draws share this). */
GE_STAGE static void gl_cmd_push(const gl_state *st, uint32_t first, uint32_t count, uint32_t raw_base,
                                 uint32_t raw_stride, int idx16, int allow_merge) {
    if (allow_merge && g_ncmds && memcmp(st, &g_cmds[g_ncmds - 1].st, sizeof *st) == 0) {
        g_cmds[g_ncmds - 1].count += count;
    } else {
        g_cmds[g_ncmds].st = *st;
        g_cmds[g_ncmds].first = first;
        g_cmds[g_ncmds].count = count;
        g_cmds[g_ncmds].raw_base = raw_base;
        g_cmds[g_ncmds].raw_stride = raw_stride;
        g_cmds[g_ncmds].idx16 = idx16;
        g_ncmds++;
    }
}

/* PES11_GL_TIMING: what a frame is made of, for the fill-rate work (docs/32). */
static uint64_t g_gl_mix[8];         /* triangles: all, alpha tested, blended, no depth test; clears */
static char g_gl_first[160];
static void gl_note_frame(void) {
    for (uint32_t i = 0; i < g_ncmds; i++) {
        const gl_state *st = &g_cmds[i].st;
        const uint64_t tris = g_cmds[i].count / 3;
        if (st->clear) { g_gl_mix[4]++; continue; }
        g_gl_mix[0] += tris;
        if (st->atest) g_gl_mix[1] += tris;
        if (st->blend) g_gl_mix[2] += tris;
        if (!st->ztest) g_gl_mix[3] += tris;
    }
    const gl_cmd *c = &g_cmds[0];
    if (c->st.pull) {
        snprintf(g_gl_first, sizeof g_gl_first, "first pull %u idx, scissor %d,%d-%d,%d",
                 c->count, c->st.sx0, c->st.sy0, c->st.sx1, c->st.sy1);
        return;
    }
    const gl_vert *v = &G.verts[c->first];
    snprintf(g_gl_first, sizeof g_gl_first, "first clear=%d c%d a%d d%d scissor %d,%d-%d,%d verts %u x %.0f..%.0f y %.0f..%.0f z %.0f col %08X",
             c->st.clear, c->st.clear_color, c->st.clear_alpha, c->st.clear_depth, c->st.sx0, c->st.sy0, c->st.sx1, c->st.sy1,
             c->count, v[0].x, v[c->count - 2 < c->count ? c->count - 2 : 0].x, v[0].y, v[c->count - 2 < c->count ? c->count - 2 : 0].y, v[0].z, v[0].col);
}

/* PES11_PULL_CHECK=1: validate every pull command's index range and index values before submitting. */
static void pull_check(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("PES11_PULL_CHECK"); on = e && *e && *e != '0'; }
    if (!on) return;
    uint64_t maxidx = 0, high = 0;
    for (uint32_t i = 0; i < g_ncmds; i++) {
        const gl_cmd *c = &g_cmds[i];
        if (!c->st.pull) continue;
        const uint32_t n = c->idx16 ? g_nidx16 : g_nidx32;
        if (c->count == 0 || c->first > n || c->count > n - c->first) {
            fprintf(stderr, "[pullcheck] vb=%llu cmd %u: first %u count %u nidx16 %u nidx32 %u\n",
                    (unsigned long long)psp_display_vblanks(), i, c->first, c->count, g_nidx16, g_nidx32);
            fflush(stderr); abort();
        }
        for (uint32_t k = 0; k < c->count; k++) {
            const uint32_t v = c->idx16 ? g_idx16[c->first + k] : g_idx32[c->first + k];
            if (c->st.topo && (c->idx16 ? v == 0xFFFFu : v == 0xFFFFFFFFu)) continue;   /* primitive restart */
            if (v > maxidx) maxidx = v;
            if (v >= 65535u) high++;
            const uint64_t abs = (uint64_t)c->raw_base + (uint64_t)v * c->raw_stride;
            if (abs >= g_nraw || abs < c->raw_base) {
                fprintf(stderr, "[pullcheck] vb=%llu cmd %u k %u: raw_base %u stride %u idx %u g_nraw %u idx16=%d\n",
                        (unsigned long long)psp_display_vblanks(), i, k, c->raw_base, c->raw_stride, v, g_nraw, c->idx16);
                fflush(stderr); abort();
            }
        }
    }
    if (maxidx >= 65000u || high)
        fprintf(stderr, "[pullcheck] vb=%llu cmds=%u maxidx=%llu high=%llu nidx16=%u\n",
                (unsigned long long)psp_display_vblanks(), g_ncmds, (unsigned long long)maxidx,
                (unsigned long long)high, g_nidx16);
}

/* Send the frame so far: the vertices into this slot's buffer, then every command, in one command
 * buffer. Submitted at once; the fence of the frame's last submission (the present) says when it is over. */
static int g_end_frame;              /* set while the flush at the frame's end runs */
static void vk_direct_begin(void);
static void gl_flush(void) {
    GF_FASE(GF_COPIA);
    if (!g_ncmds) return;
    pull_cache_drop();
    if (g_gl_timing < 0) g_gl_timing = getenv("PES11_GL_TIMING") != NULL;
    uint64_t _t = g_gl_timing ? gl_now() : 0;
    vk_frame_ready();
    vk_frame *f = &G.fr[G.fidx];
    const VkDeviceSize vbytes = (VkDeviceSize)g_nverts * sizeof(gl_vert);
    const VkDeviceSize bytes = (vbytes + 15) & ~(VkDeviceSize)15;
    /* Room for this flush in the slot's vertex buffer. A frame that needs more than the buffer grows
     * it once (a queue wait, once) instead of waiting the GPU every frame; a mid-frame wrap (several
     * flushes in one frame) waits, and it is counted so the log says whether it happens. */
    if (f->voff + bytes > f->vsize) {
        if (bytes > f->vsize) {
            VkDeviceSize need = 1;
            while (need < bytes * 2) need <<= 1;
            if (f->voff > 0) vk_wait_idle();      /* an earlier flush of this frame still reads the old buffer */
            vk_free_buffer(&f->vbuf, &f->vmem);
            if (vk_make_buffer(need, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &f->vbuf, &f->vmem, &f->vmap) != 0) return;
            f->vsize = need;
            g_vgrow++;
            fprintf(stderr, "ge_vk: vertex buffer (CPU) %llu MB (%d grows)\n", (unsigned long long)(need >> 20), g_vgrow);
        } else {
            vk_wait_idle();                       /* mid-frame wrap: earlier flush of this frame is in flight */
            g_vwrap++;
        }
        f->voff = 0;
    }
    pull_check();
    for (uint32_t i = 0; i < g_ncmds; i++) gl_stretch_2d(&g_cmds[i]);
    const VkDeviceSize vbase = f->voff;
    if (vbytes) memcpy((char *)f->vmap + vbase, G.verts, (size_t)vbytes);
    f->voff += bytes;
    /* The skinned blocks of this flush go into the frame's region; the draw binds its own. */
    const VkDeviceSize xbytes = (VkDeviceSize)g_xf_nblocks * VK_XF_BLOCK;
    if (g_xf_used + xbytes > VK_XF_RING) {       /* the ring is full: wait for the GPU, start over */
        vk_wait_idle();
        g_xf_used = VK_XF_BLOCK;
        g_xf_wraps++;
        if (G.xfmap) memset(G.xfmap, 0, VK_XF_BLOCK);
    }
    const VkDeviceSize xbase = g_xf_used;
    if (xbytes) memcpy((char *)G.xfmap + xbase, g_xf_blocks, (size_t)xbytes);
    g_xf_used += xbytes;
    if (g_xf_capped && !g_xf_warn) {
        g_xf_warn = 1;
        fprintf(stderr, "ge_vk: the transform ring filled (%d blocks): %d primitives on the CPU\n",
                XF_MAX_BLOCKS, g_xf_capped);
        if (g_xf_wraps) fprintf(stderr, "ge_vk: transform ring wraps %d\n", g_xf_wraps);
    }
    vk_rs rs = { 0 };
    rs.vbuf = f->vbuf; rs.vbase = vbase; rs.s1 = f->set1; rs.xoff = ~0u;
    rs.idx16buf = f->idx16buf; rs.idx32buf = f->idx32buf;
    rs.rawbase = 0; rs.idxbase16 = 0; rs.idxbase32 = 0;
    rs.xbase = xbase;
    GL_T(3);                         /* vertex copy */
    gf_pasa(GF_GRABA);
    VkCommandBuffer cb;
    if (f->dcb_n < 8) {
        cb = f->dcb[f->dcb_n++];
        vkResetCommandBuffer(cb, 0);
    } else {                                 /* more flushes than buffers: one of its own (rare) */
        VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        ai.commandPool = f->pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(G.dev, &ai, &cb) != VK_SUCCESS) {
            g_ncmds = g_nverts = g_xf_nblocks = 0; g_xf_last1 = -1; g_flush_seq++;
            return;
        }
    }
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    gp_inicio(cb, GP_DIBUJO);
    if (g_gl_timing) gl_note_frame();
    int last_of[GL_MAX_TARGETS + 1];
    for (int t = 0; t <= GL_MAX_TARGETS; t++) last_of[t] = -1;
    for (uint32_t i = 0; i < g_ncmds; i++) last_of[g_cmds[i].st.fbo] = (int)i;
    rs.last = last_of; rs.end_frame = g_end_frame;
    for (uint32_t i = 0; i < g_ncmds; i++) { rs.idx = (int)i; gl_run(cb, &rs, &g_cmds[i]); }
    vk_end_pass(cb, &rs);
    gp_fin(cb);
    vkEndCommandBuffer(cb);
    gp_envio(g_ncmds, g_nidx16 + g_nidx32);
    /* The frame's texture uploads go in the same queue submit, before the draw command buffer:
     * one submit and no separate upload fence wait on the normal path. */
    const int had_up = vk_up_end(f);
    VkCommandBuffer cbs[2];
    uint32_t ncb = 0;
    if (had_up) cbs[ncb++] = f->upcb;
    cbs[ncb++] = cb;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = ncb; si.pCommandBuffers = cbs;
    {   /* una linea por envio, para ver en el log que pasaba justo antes de un cierre */
        static int trace = -1;
        static unsigned n_trace;
        if (trace < 0) trace = getenv("PES11_VK_TRACE") != NULL;
        if (trace && n_trace < 3000 && g_nverts > 20000) {
            n_trace++;
            fprintf(stderr, "[vk] envio %u: %u vertices, %u ordenes, %u bloques de huesos, buffer %u/%u KB\n",
                    n_trace, (unsigned)g_nverts, (unsigned)g_ncmds, (unsigned)g_xf_nblocks, (unsigned)(f->voff >> 10),
                    (unsigned)(f->vsize >> 10));
        }
    }
    {
        GF_FASE(GF_ENVIO);
        const uint64_t _ts = gl_now();
        const VkResult sr = vkQueueSubmit(G.queue, 1, &si, VK_NULL_HANDLE);
        g_wait_submit_ns += gl_now() - _ts; g_wait_submit_n++;
        if (sr != VK_SUCCESS) fprintf(stderr, "ge_vk: vkQueueSubmit devolvio %d\n", (int)sr);
        g_frame_submits++;
        if (had_up) g_frame_submits_up++;
    }
    GL_T(4);                         /* record + submit */
    g_gl_flushes++;
    g_gl_ns[0] += g_ncmds;           /* reused as a command counter */
    g_ncmds = g_nverts = g_xf_nblocks = 0;
    g_xf_last1 = -1;
    g_flush_seq++;
}
/* The state a primitive is drawn with, from the draw_ctx and the GE registers. */
GE_STAGE static int gl_state_of(const draw_ctx *c, uint32_t type, gl_state *out) {
    GF_FASE(GF_ESTADO);
    const int through = (int)((S.cmd[C_VTYPE] >> 23) & 1);
    const int screen = through || type == 6;     /* sprites are projected on the CPU */

    gl_state *st = out;
    memset(st, 0, sizeof *st);                   /* padding too: states are compared with memcmp */
    st->bone = -1;                               /* no block: the draw reads the zero one */
    const uint32_t fbp = ((S.cmd[C_FBW] & 0xFF0000u) << 8) | S.cmd[C_FBP];
    gl_target *tg = gl_find_target(fbp, 1);
    if (!tg) return 0;
    tg->drawn_at = G.tick + 1;
    st->fbo = (int)(tg - G.target) + 1;
    st->sx0 = c->sx0; st->sy0 = c->sy0; st->sx1 = c->sx1; st->sy1 = c->sy1;
    st->wide = G.wide;
    st->screen2d = screen;
    if (!screen && g_xf_prim) {          /* the matrix and the mode travel in the draw's block */
        st->gx = g_xf_prim;
        st->bone = g_xf_bone;
    }
    const float pad = (float)(G.wide - 480) / 2.0f;
    if (screen) {
        st->xf[0] = 1; st->xf[2] = 1; st->zf[0] = 1;
    } else {
        st->xf[0] = vp_xscale();
        st->xf[1] = f24(S.cmd[C_VPXCENTER]) - (float)(S.cmd[C_OFFSETX] & 0xFFFF) / 16.0f;
        st->xf[2] = f24(S.cmd[C_VPYSCALE]);
        st->xf[3] = f24(S.cmd[C_VPYCENTER]) - (float)(S.cmd[C_OFFSETY] & 0xFFFF) / 16.0f;
        st->zf[0] = f24(S.cmd[C_VPZSCALE]);
        st->zf[1] = f24(S.cmd[C_VPZCENTER]);
    }
    st->flat = !c->gouraud;
    st->tex_size[0] = st->tex_size[1] = 1;
    /* The same triangles the software raster drops (draw_triangle): never sprites, clears or 2D. */
    if (g_cull_mode && (S.cmd[C_CULLENABLE] & 1) && !c->clear && !through && type >= 3 && type <= 5)
        st->cull = ((int)(S.cmd[C_CULL] & 1) ^ (g_cull_mode == 2)) ? 1 : 2;
    if (c->clear) {
        st->clear = 1; st->clear_color = c->clear_color; st->clear_alpha = c->clear_alpha; st->clear_depth = c->clear_depth;
    } else {
        if (c->textured) {
            /* A cache miss uploads a texture, which flushes the queued commands: do it
             * before anything is queued under the new state. */
            st->tex = gl_texture(c);
            if (st->tex) {
                st->clamp_u = c->tex.clamp_u; st->clamp_v = c->tex.clamp_v;
                st->tex_size[0] = (float)c->tex.w; st->tex_size[1] = (float)c->tex.h;
                st->tex_func = c->tex_func; st->tex_alpha = c->tex_alpha; st->linear = c->linear; st->mip = c->nmip > 0; st->min_linear = c->min_linear;
                if (c->tex_func == 2) st->env = c->env & 0xFFFFFFu;
            }
        }
        if (c->atest) { st->atest = 1; st->atest_func = c->atest_func; st->atest_ref = c->atest_ref; st->atest_mask = c->atest_mask; }
        if (c->ztest) { st->ztest = 1; st->ztest_func = c->ztest_func; st->zwrite = c->zwrite; }
        if (c->blend) {
            st->blend = 1; st->blend_a = c->blend_a; st->blend_b = c->blend_b; st->blend_eq = c->blend_eq;
            if (c->blend_a >= 10 || c->blend_b >= 10) st->fix = (c->blend_a >= 10 ? c->fix_a : c->fix_b) & 0xFFFFFFu;
        }
        st->mask = c->write_mask;
        if (c->fog) st->fog_col = c->fog_col;
        /* The target is RGBA8, so the quantization is ours, and it is right only for a pixel that
         * nothing is mixed into: unblended draws, and the opaque pixels of ordinary alpha blending
         * (a match frame is drawn entirely with blending on). */
        const int over = c->blend && c->blend_a == 2 && c->blend_b == 3 && c->blend_eq == 0;
        if (c->dither && c->fb_fmt == 1 && (!c->blend || over)) {
            st->dither = over ? 2 : 1;
            for (int y = 0; y < 4; y++) st->dmx[y] = (uint16_t)S.cmd[C_DITHER0 + y];
        }
    }

    return 1;
}

/* One transformed vertex as the GPU reads it (model space when the shader transforms). */
static inline void gl_put_vert(gl_vert *o, const svert *v, int through) {
    if (through) gl_put(o, v->x, v->y, v->z, 1, v->u, v->v, v->col, 1.0f);
    else         gl_put(o, v->cx, v->cy, v->cz, v->cw, v->u, v->v, v->col, v->fog);
    if (g_xf_prim) { memcpy(o->nrm, v->nrm, sizeof o->nrm); if (g_xf_prim == 2) memcpy(o->wt, v->wt, sizeof o->wt); }
}

/* ---- GPU vertex pull ----------------------------------------------------------------------------
 * The raw PSP vertices are copied into the frame's GPU buffer (compact stride: one copy of the first
 * morph target a vertex) and the primitive becomes an indexed triangle list whose indices are the
 * source vertex numbers relative to the command's raw base; the shader multiplies by the vertex
 * stride (push constants) to get the byte offset. ge_pull.vert decodes position, colour, normal,
 * weights and texture coordinates and does the transform, so the CPU does not decode or expand
 * anything here. */

static int reserve_u32(uint32_t **p, uint32_t *cap, uint32_t need) {
    if (need <= *cap) return 1;
    uint32_t nc = *cap ? *cap : 1024u;
    while (nc < need) { if (nc > (1u << 30)) return 0; nc <<= 1; }
    uint32_t *q = (uint32_t *)realloc(*p, (size_t)nc * sizeof *q);
    if (!q) return 0;
    *p = q; *cap = nc;
    return 1;
}

/* Direct frame buffers: raw vertices and index arrays live in the slot's mapped buffers
 * from the moment the PRIM is decoded; nothing is copied again in gl_flush. They grow on
 * demand with the current frame's data preserved. */
static void vk_direct_begin(void) {
    vk_frame *f = &G.fr[G.fidx];
    if (f->direct_started) return;
    if (!f->ready) vk_frame_ready();
    f->direct_started = 1;
    g_raw = (uint8_t *)f->rawmap; g_raw_cap = (uint32_t)f->rawsize;
    g_idx16 = (uint16_t *)f->idx16map; g_idx16_cap = (uint32_t)(f->idx16size / 2u);
    g_idx32 = (uint32_t *)f->idx32map; g_idx32_cap = (uint32_t)(f->idx32size / 4u);
    g_nraw = g_nidx16 = g_nidx32 = 0;
}
static int vk_raw_reserve(uint32_t need) {
    vk_frame *f = &G.fr[G.fidx];
    if ((VkDeviceSize)need <= f->rawsize) return 1;
    VkDeviceSize want = 1;
    while (want < (VkDeviceSize)need * 2) want <<= 1;
    vk_wait_idle();
    VkBuffer nb; VkDeviceMemory nm; void *nmap;
    if (vk_make_buffer(want, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &nb, &nm, &nmap) != 0) return 0;
    if (g_nraw) memcpy(nmap, f->rawmap, g_nraw);
    vk_free_buffer(&f->rawbuf, &f->rawmem);
    f->rawbuf = nb; f->rawmem = nm; f->rawmap = nmap; f->rawsize = want;
    g_raw = (uint8_t *)nmap; g_raw_cap = (uint32_t)want;
    vk_write_frame_set1(f);
    fprintf(stderr, "ge_vk: raw buffer %llu MB\n", (unsigned long long)(want >> 20));
    return 1;
}
static int vk_idx16_reserve(uint32_t need) {
    vk_frame *f = &G.fr[G.fidx];
    if ((VkDeviceSize)need * 2u <= f->idx16size) return 1;
    VkDeviceSize want = 1;
    while (want < (VkDeviceSize)need * 4u) want <<= 1;
    vk_wait_idle();
    VkBuffer nb; VkDeviceMemory nm; void *nmap;
    if (vk_make_buffer(want, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &nb, &nm, &nmap) != 0) return 0;
    if (g_nidx16) memcpy(nmap, f->idx16map, (size_t)g_nidx16 * 2u);
    vk_free_buffer(&f->idx16buf, &f->idx16mem);
    f->idx16buf = nb; f->idx16mem = nm; f->idx16map = nmap; f->idx16size = want;
    g_idx16 = (uint16_t *)nmap; g_idx16_cap = (uint32_t)(want / 2u);
    fprintf(stderr, "ge_vk: idx16 buffer %llu KB\n", (unsigned long long)(want >> 10));
    return 1;
}
static int vk_idx32_reserve(uint32_t need) {
    vk_frame *f = &G.fr[G.fidx];
    if ((VkDeviceSize)need * 4u <= f->idx32size) return 1;
    VkDeviceSize want = 1;
    while (want < (VkDeviceSize)need * 8u) want <<= 1;
    vk_wait_idle();
    VkBuffer nb; VkDeviceMemory nm; void *nmap;
    if (vk_make_buffer(want, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &nb, &nm, &nmap) != 0) return 0;
    if (g_nidx32) memcpy(nmap, f->idx32map, (size_t)g_nidx32 * 4u);
    vk_free_buffer(&f->idx32buf, &f->idx32mem);
    f->idx32buf = nb; f->idx32mem = nm; f->idx32map = nmap; f->idx32size = want;
    g_idx32 = (uint32_t *)nmap; g_idx32_cap = (uint32_t)(want / 4u);
    fprintf(stderr, "ge_vk: idx32 buffer %llu KB\n", (unsigned long long)(want >> 10));
    return 1;
}

static inline uint32_t pull_src(const vformat *f, const uint8_t *ip, uint32_t i) {
    if (!f->idx) return i;
    if (f->idx == 1) return ip[i];
    if (f->idx == 2) return rdu16(ip + i * 2);
    uint32_t v;
    memcpy(&v, ip + i * 4, 4);
    return v;
}

/* Copia compacta de un vértice: los tamaños comunes se resuelven con copias fijas en línea. */
static inline void pull_copy_vertex(uint8_t *d, const uint8_t *src, uint32_t n) {
    switch (n) {
    case 8: memcpy(d, src, 8); break;
    case 12: memcpy(d, src, 12); break;
    case 16: memcpy(d, src, 16); break;
    case 20: memcpy(d, src, 20); break;
    case 24: memcpy(d, src, 24); break;
    case 26: memcpy(d, src, 26); break;
    case 28: memcpy(d, src, 28); break;
    case 32: memcpy(d, src, 32); break;
    case 36: memcpy(d, src, 36); break;
    case 40: memcpy(d, src, 40); break;
    case 48: memcpy(d, src, 48); break;
    case 64: memcpy(d, src, 64); break;
    default: memcpy(d, src, n); break;
    }
}


/* PES11_PULL_U16=0: force 32-bit indices (diagnosis / A-B). */
static int pull_u16_wanted(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("PES11_PULL_U16"); on = !(e && *e == '0'); }
    return on;
}

/* Queue one primitive as a GPU vertex pull. Returns 1 if it was handled (even if it produced no
 * triangles), 0 to fall back to the CPU decode path in draw_prim. With from_cache the state and
 * transform block of g_pullc are reused (same version counters and type); no state is rebuilt. */
GE_STAGE static int gl_draw_pull_ex(const draw_ctx *c, uint32_t type, uint32_t count,
                                    const vformat *f, const vshared *sh, int mode, const uint8_t *ip,
                                    int from_cache) {
    GF_FASE(GF_VERTICES);
    const uint32_t n = count < MAX_VERTS ? count : MAX_VERTS;
    const uint32_t ntri = type == 3 ? n / 3 : (n >= 3 ? n - 2 : 0);
    if (from_cache) G.pull_cache_hits++;
    if (!ntri) {
        if (from_cache) {
            gl_target *tg = &G.target[g_pullc.base_st.fbo - 1];
            tg->drawn_at = G.tick + 1;
            G.prims++;
        } else {
            gl_state st;
            if (gl_state_of(c, type, &st)) G.prims++;
        }
        return 1;
    }
    if (f->idx && !ip) return 0;
    if (f->idx) G.pull_indexed++;
    if (f->morph == 1) G.pull_morph1++; else G.pull_morph_many++;
    /* Native topology: strips and fans keep their vertex sequence. With flat shading the old list
     * expansion is kept because the shader's flat provoker is the triangle list's first vertex; that
     * is an existing shader matter and is kept unchanged here. A strip/fan with native topology
     * needs n indices instead of 3*(n-2), and a primitive restart index separates merged
     * strips/fans. */
    int flat_expand, topo, corner_list, direct_idx;
    uint32_t raw_align;
    if (from_cache) {
        const gl_pull_cache *k = &g_pullc;
        flat_expand = k->flat_expand; topo = k->topo;
        corner_list = k->corner_list; direct_idx = k->direct_idx;
        raw_align = k->raw_align;
    } else {
        const int flat = !c->gouraud;
        flat_expand = flat && (type == 4 || type == 5);
        topo = flat ? 0 : (type == 4 ? 1 : type == 5 ? 2 : 0);
        corner_list = f->idx || flat_expand;
        direct_idx = f->idx && !flat_expand;   /* índice nativo: se lee ip dos veces, sin g_corners */
        raw_align = (uint32_t)f->size;
        if (raw_align & 1u) raw_align <<= 2; else if (raw_align & 3u) raw_align <<= 1;
        if (raw_align < 4u) raw_align = 4u;
        g_pullc.flat_expand = flat_expand; g_pullc.topo = topo;
        g_pullc.corner_list = corner_list; g_pullc.direct_idx = direct_idx;
        g_pullc.raw_align = raw_align;
    }
    const uint32_t nidx = (type == 3 || flat_expand) ? ntri * 3u : n;
    uint32_t vmin = 0, vmax = n - 1;
    if (direct_idx) {
        /* Dominant case (u16-indexed list/strip/fan): one tight loop for min/max; the second
         * pass reads the index buffer again and writes the vertex numbers straight to g_idx. */
        uint32_t mn = UINT32_MAX, mx = 0;
        if (f->idx == 2) {
            uint32_t i = 0;
#if defined(__aarch64__)
            if (((uintptr_t)ip & 1u) == 0) {
                const uint16_t *sp = (const uint16_t *)(const void *)ip;
                uint16x8_t vmn = vdupq_n_u16(0xFFFFu), vmx = vdupq_n_u16(0u);
                for (; i + 8u <= nidx; i += 8u) {
                    const uint16x8_t v = vld1q_u16(sp + i);
                    vmn = vminq_u16(vmn, v);
                    vmx = vmaxq_u16(vmx, v);
                }
                mn = vminvq_u16(vmn); mx = vmaxvq_u16(vmx);
            }
#endif
            for (; i < nidx; i++) {
                const uint32_t sv = (uint32_t)rdu16(ip + i * 2u);
                if (sv < mn) mn = sv;
                if (sv > mx) mx = sv;
            }
        } else {
            for (uint32_t i = 0; i < nidx; i++) {
                const uint32_t sv = pull_src(f, ip, i);
                if (sv < mn) mn = sv;
                if (sv > mx) mx = sv;
            }
        }
        vmin = mn; vmax = mx;
    } else if (corner_list) {
        if (!reserve_u32(&g_corners, &g_corners_cap, nidx)) return 0;
        uint32_t k = 0;
        vmin = UINT32_MAX; vmax = 0;
#define PULL_CORNER(I) do { uint32_t _s = (I); \
                            g_corners[k++] = _s; \
                            if (_s < vmin) vmin = _s; if (_s > vmax) vmax = _s; } while (0)
        if (type == 4) {                  /* flat strip: expanded triangles, as before */
            for (uint32_t i = 0; i + 2 < n; i++) {
                PULL_CORNER(f->idx ? pull_src(f, ip, i + (i & 1)) : i + (i & 1));
                PULL_CORNER(f->idx ? pull_src(f, ip, i + 1 - (i & 1)) : i + 1 - (i & 1));
                PULL_CORNER(f->idx ? pull_src(f, ip, i + 2) : i + 2);
            }
        } else {                          /* flat fan: expanded triangles, as before */
            for (uint32_t i = 1; i + 1 < n; i++) {
                PULL_CORNER(f->idx ? pull_src(f, ip, 0) : 0);
                PULL_CORNER(f->idx ? pull_src(f, ip, i) : i);
                PULL_CORNER(f->idx ? pull_src(f, ip, i + 1) : i + 1);
            }
        }
#undef PULL_CORNER
    }

    const uint64_t ostride = (uint64_t)f->size * (uint32_t)f->morph;
    const uint64_t span = (uint64_t)(vmax - vmin) * ostride + (uint64_t)f->size;
    const uint64_t raw_range = (uint64_t)(vmax - vmin) + 1;
    const uint64_t raw_bytes64 = raw_range * (uint64_t)f->size;
    if (span > 0xFFFFFFFFull || raw_bytes64 > GL_MAX_RAW) return 0;
    const uint32_t raw_bytes = (uint32_t)raw_bytes64;
    const uint32_t vaddr = S.vaddr + vmin * (uint32_t)ostride;
    /* g_pull_host: vertices que no estan en la RAM del juego (cuerpo PS2, ge_cuerpo.c). */
    const uint8_t *vp = g_pull_host ? g_pull_host + vmin * (size_t)ostride : ge_host_ptr(vaddr, (uint32_t)span);
    if (!vp) return 0;

    gl_state st;
    const gl_state *bst;
    const gl_state *pst;
    int bi = -1;
    uint32_t ambient = 0;
    if (from_cache) {
        /* A flush here would reset the blocks this cache points at: let draw_prim redo it fresh. */
        if (g_ncmds >= GL_MAX_CMDS) return 0;
        bst = &g_pullc.base_st;
        bi = g_pullc.xf_bone;
        mode = g_pullc.xf_mode;
        ambient = g_pullc.ambient;
        g_tex_opaque = g_pullc.tex_opaque;
        g_xf_prim = mode; g_xf_bone = bi;
        G.target[bst->fbo - 1].drawn_at = G.tick + 1;
    } else {
        g_pullc.valid = 0;
        if (!gl_state_of(c, type, &st)) return 1;
        if (!g_cmds && !(g_cmds = (gl_cmd *)malloc(sizeof(gl_cmd) * GL_MAX_CMDS))) { g_xf_prim = 0; return 0; }
        /* Room for this draw in the flush being built (a full command table starts another). */
        if (g_ncmds >= GL_MAX_CMDS) {
            gl_flush();
            if (g_ncmds >= GL_MAX_CMDS) return 0;
        }
        g_xf_prim = mode; g_xf_bone = -1;
        bi = xf_block_new(sh, f->col >= 4, mode, f, (uint32_t)f->size, c->textured, sh->ambient);
        if (bi < 0) { g_xf_prim = 0; return 0; }
        g_xf_bone = bi;
        ambient = sh->ambient;
        st.pull = 1; st.pull_through = f->through; st.topo = topo; st.gx = mode; st.bone = bi;
        g_pullc.c = *c;
        g_pullc.f = *f;
        g_pullc.base_st = st;
        g_pullc.xf_bone = bi;
        g_pullc.xf_mode = mode;
        g_pullc.ambient = ambient;
        g_pullc.tex_opaque = g_tex_opaque;
        g_pullc.settled_ok[0] = g_pullc.settled_ok[1] = 0;
        bst = &st;
    }

    const uint32_t vsz = (uint32_t)f->size;
    /* Cada trozo crudo empieza en un multiplo del tamano de vertice (y de 4): asi los indices
     * pueden ser numeros de vertice relativos a la base del comando y el shader multiplica por
     * el paso (pc.raw.y), en vez de multiplicar por vertice en la CPU. */
    const uint32_t align = raw_align;
    vk_direct_begin();
    const uint32_t old_raw = g_nraw;
    const uint32_t raw_start = (old_raw + align - 1u) / align * align;
    if (!vk_raw_reserve(raw_start + raw_bytes + 4u)) { g_xf_prim = 0; return 0; }
    if (raw_start > old_raw) memset(g_raw + old_raw, 0, raw_start - old_raw);
    /* ¿Hace falta saber si el alfa de los vértices es 255 para gl_settle_opaque? */
    const int alpha_of_tex = bst->tex && bst->tex_alpha && bst->tex_func != 1;
    const int need_va = (g_glx & GLX_OPAQUE) && !bst->clear && (bst->blend || bst->atest) &&
                        !(bst->tex && bst->tex_alpha && bst->tex_func == 3) &&
                        !(alpha_of_tex && !g_tex_opaque);
    int vopaque = 1;
    const int scan_alpha = need_va && f->col >= 5 && f->col <= 7;
    if (!(f->col >= 4 && f->col <= 7)) vopaque = ((ambient >> 24) & 0xFFu) == 0xFFu;
    uint8_t *rdst = g_raw + raw_start;
    if (f->morph == 1) {
        /* Vértices contiguos (sin morph): una sola copia, con o sin índice. */
        memcpy(rdst, vp, raw_bytes);
        if (scan_alpha) {
            for (uint64_t j = 0; j < raw_range; j++) {
                const uint8_t *cp = vp + j * ostride + f->col_off;
                if (f->col == 5) {
                    uint16_t v; memcpy(&v, cp, 2);
                    if (!(v & 0x8000u)) { vopaque = 0; break; }
                } else if (f->col == 6) {
                    uint16_t v; memcpy(&v, cp, 2);
                    if (((v >> 12) & 0xFu) != 0xFu) { vopaque = 0; break; }
                } else if (cp[3] != 0xFF) { vopaque = 0; break; }
            }
        }
    } else {
        for (uint32_t j = 0; j < (uint32_t)raw_range; j++) {
            const uint8_t *src = vp + (uint64_t)j * ostride;
            pull_copy_vertex(rdst + (size_t)j * f->size, src, (uint32_t)f->size);
            if (scan_alpha && vopaque) {
                const uint8_t *cp = src + f->col_off;
                if (f->col == 5) {
                    uint16_t v; memcpy(&v, cp, 2);
                    if (!(v & 0x8000u)) vopaque = 0;
                } else if (f->col == 6) {
                    uint16_t v; memcpy(&v, cp, 2);
                    if (((v >> 12) & 0xFu) != 0xFu) vopaque = 0;
                } else if (cp[3] != 0xFF) vopaque = 0;
            }
        }
    }
    memset(rdst + raw_bytes, 0, 4);
    g_nraw = raw_start + raw_bytes + 4u;

    if (!from_cache) {
        gl_settle_opaque(&st, NULL, 0, vopaque);
        p11vk_2d_mark(&st, st.pull_through);
        g_pullc.settled[vopaque] = st;
        g_pullc.settled_ok[vopaque] = 1;
        pst = &st;
    } else {
        if (!g_pullc.settled_ok[vopaque]) {
            g_pullc.settled[vopaque] = *bst;
            gl_settle_opaque(&g_pullc.settled[vopaque], NULL, 0, vopaque);
            p11vk_2d_mark(&g_pullc.settled[vopaque], g_pullc.settled[vopaque].pull_through);
            g_pullc.settled_ok[vopaque] = 1;
        }
        pst = &g_pullc.settled[vopaque];
    }
    /* Index entries are vertex numbers relative to the command's raw base (the shader multiplies
     * by the stride); u16 whenever the combined vertex range stays below the 0xFFFF restart value,
     * with u32 for the rare large ones. A strip/fan merge inserts the restart index between
     * primitives. */
    gf_pasa(GF_INDICES);             /* gf_antes_ devuelve la etapa de quien llama */
    const uint32_t raw_max_idx = vmax - vmin;
    int merge = 0, idx16 = 0;
    uint32_t cmd_base = raw_start;
    const int fast_merge = from_cache && g_pullc.last_ncmds == (int)g_ncmds && g_pullc.last_ncmds > 0 &&
                           g_pullc.last_vopaque == vopaque;
    const int prev_ok = g_ncmds && g_cmds[g_ncmds - 1].raw_stride == vsz &&
                        raw_start >= g_cmds[g_ncmds - 1].raw_base;
    if (prev_ok) {
        const gl_cmd *prev = &g_cmds[g_ncmds - 1];
        const uint32_t bv = (raw_start - prev->raw_base) / vsz;
        const int fits = !prev->idx16 || (uint64_t)bv + raw_max_idx <= 65534u;
        if (fits && (fast_merge || memcmp(pst, &prev->st, sizeof *pst) == 0)) {
            merge = 1; cmd_base = prev->raw_base; idx16 = prev->idx16;
        }
    }
    if (!merge) idx16 = pull_u16_wanted() && raw_max_idx <= 65534u;
    const int sep = merge && topo;
    const uint32_t need_idx = nidx + (uint32_t)sep;
    /* New u16 commands start on an even index so their binding offset is 4-byte aligned too. */
    const uint32_t pad16 = (idx16 && !merge && (g_nidx16 & 1u)) ? 1u : 0u;
    const uint32_t idx_start = (idx16 ? g_nidx16 : g_nidx32) + pad16;
    if (idx16) {
        if (!vk_idx16_reserve(idx_start + need_idx)) { g_nraw = old_raw; g_xf_prim = 0; return 0; }
        if (pad16) g_idx16[g_nidx16] = 0;
    } else {
        if (!vk_idx32_reserve(idx_start + need_idx)) { g_nraw = old_raw; g_xf_prim = 0; return 0; }
    }
    const uint32_t base_v = (raw_start - cmd_base) / vsz;
#define FILL_INDEX(T, D) do { \
        uint32_t _k = 0; \
        if (sep) (D)[_k++] = (T)(idx16 ? 0xFFFFu : 0xFFFFFFFFu); \
        if (direct_idx) { \
            const uint32_t _base = base_v - vmin; \
            if (f->idx == 2) { \
                for (uint32_t i = 0; i < nidx; i++) \
                    (D)[_k + i] = (T)(_base + (uint32_t)rdu16(ip + i * 2u)); \
            } else if (f->idx == 1) { \
                for (uint32_t i = 0; i < nidx; i++) \
                    (D)[_k + i] = (T)(_base + (uint32_t)ip[i]); \
            } else { \
                for (uint32_t i = 0; i < nidx; i++) \
                    (D)[_k + i] = (T)(_base + pull_src(f, ip, i)); \
            } \
        } else if (corner_list) { \
            const uint32_t _base = base_v - vmin; \
            for (uint32_t i = 0; i < nidx; i++) (D)[_k + i] = (T)(_base + g_corners[i]); \
        } else { \
            uint32_t _v = base_v; \
            for (uint32_t i = 0; i < nidx; i++) (D)[_k + i] = (T)_v++; \
        } \
    } while (0)
    if (idx16 && direct_idx && f->idx == 2) {
        /* Índices u16 nativos al índice de salida: copia directa si el sesgo es 0, o suma
         * vectorizable del sesgo base_v - vmin (en vez de multiplicar por el paso). */
        const uint32_t _base = base_v - vmin;
        uint32_t _k = 0;
        if (sep) g_idx16[idx_start + _k++] = 0xFFFFu;
        uint16_t *const dp = g_idx16 + idx_start + _k;
        if (_base == 0) {
            memcpy(dp, ip, (size_t)nidx * 2u);
        } else if (((uintptr_t)ip & 1u) == 0) {
            const uint16_t *const sp = (const uint16_t *)(const void *)ip;
            const uint16_t b16 = (uint16_t)_base;
            uint32_t i = 0;
#if defined(__aarch64__)
            const uint16x8_t vb = vdupq_n_u16(b16);
            for (; i + 8u <= nidx; i += 8u)
                vst1q_u16(dp + i, vaddq_u16(vld1q_u16(sp + i), vb));
#endif
            for (; i < nidx; i++) dp[i] = (uint16_t)(sp[i] + b16);
        } else {
            for (uint32_t i = 0; i < nidx; i++) dp[i] = (uint16_t)(_base + (uint32_t)rdu16(ip + i * 2u));
        }
    } else if (idx16) FILL_INDEX(uint16_t, g_idx16 + idx_start);
    else              FILL_INDEX(uint32_t, g_idx32 + idx_start);
#undef FILL_INDEX
    if (idx16) g_nidx16 = idx_start + need_idx; else g_nidx32 = idx_start + need_idx;
    if (merge) g_cmds[g_ncmds - 1].count += need_idx;      /* already compared above */
    else       gl_cmd_push(pst, idx_start, need_idx, cmd_base, vsz, idx16, 0);
    p11vk_2d_tally(pst, pst->pull_through);
    g_pullc.last_ncmds = (int)g_ncmds;
    g_pullc.last_vopaque = vopaque;
    G.pull_prims++; G.pull_idx += need_idx; G.pull_raw += raw_bytes;
    if (idx16) G.pull_idx16 += need_idx; else G.pull_idx32 += need_idx;
    G.prims++;
    if (!from_cache) {
        g_pullc.state_ver = g_state_ver;
        g_pullc.clut_gen = g_clut_gen;
        g_pullc.tex_epoch = g_tex_epoch;
        g_pullc.glx = (uint32_t)g_glx;
        g_pullc.flush_seq = g_flush_seq;
        g_pullc.tick = G.tick;
        g_pullc.wide = G.wide;
        g_pullc.scale = G.scale;
        g_pullc.type = (int)type;
        g_pullc.valid = 1;
        G.pull_cache_fresh++;
    }
    return 1;
}

GE_STAGE static int gl_draw_pull(const draw_ctx *c, uint32_t type, uint32_t count,
                                 const vformat *f, const vshared *sh, int mode, const uint8_t *ip) {
    return gl_draw_pull_ex(c, type, count, f, sh, mode, ip, 0);
}

static int gl_draw_pull_from_cache(uint32_t type, uint32_t count) {
    static const uint32_t ISZ[4] = { 0, 1, 2, 4 };
    const gl_pull_cache *k = &g_pullc;
#if defined(PSP_MEM_FAST) && !defined(PSPRECOMP_TRACE)
    const uint8_t *ip = k->f.idx ? (const uint8_t *)PSP_HOST(S.iaddr) : NULL;
#else
    const uint8_t *ip = k->f.idx ? (const uint8_t *)psp_mem_ptr(S.iaddr, count * ISZ[k->f.idx]) : NULL;
#endif
    return gl_draw_pull_ex(&k->c, type, count, &k->f, NULL, k->xf_mode, ip, 1);
}

/* Queue the n transformed vertices in g_verts as primitive `type`. */
GE_STAGE static void gl_draw(const draw_ctx *c, uint32_t type, uint32_t n) {
    GF_FASE(GF_VERTICES);
    const int through = (int)((S.cmd[C_VTYPE] >> 23) & 1);
    const int screen = through || type == 6;
    const float pad = (float)(G.wide - 480) / 2.0f;
    gl_state st;
    if (!gl_state_of(c, type, &st)) return;

    if (!g_cmds && !(g_cmds = (gl_cmd *)malloc(sizeof(gl_cmd) * GL_MAX_CMDS))) return;
    if (g_nverts + n * 3 > GL_MAX_VERTS || g_ncmds == GL_MAX_CMDS) gl_flush();
    gl_vert *out = G.verts + g_nverts;
    uint32_t count = 0;
#define PUT(SRC) gl_put_vert(&out[count++], (SRC), through)
    if (type == 6) {
        for (uint32_t i = 0; i + 1 < n; i += 2) {
            const svert *a = &g_verts[i], *b = &g_verts[i + 1];
            if (a->clipped || b->clipped) continue;
            float x0 = a->x, x1 = b->x, y0 = a->y, y1 = b->y, u0 = a->u, u1 = b->u, v0 = a->v, v1 = b->v;
            if (x0 > x1) { float t = x0; x0 = x1; x1 = t; t = u0; u0 = u1; u1 = t; }
            if (y0 > y1) { float t = y0; y0 = y1; y1 = t; t = v0; v0 = v1; v1 = t; }
            gl_put(&out[count++], x0, y0, b->z, 1, u0, v0, b->col, b->fog);
            gl_put(&out[count++], x1, y0, b->z, 1, u1, v0, b->col, b->fog);
            gl_put(&out[count++], x0, y1, b->z, 1, u0, v1, b->col, b->fog);
            gl_put(&out[count++], x1, y0, b->z, 1, u1, v0, b->col, b->fog);
            gl_put(&out[count++], x1, y1, b->z, 1, u1, v1, b->col, b->fog);
            gl_put(&out[count++], x0, y1, b->z, 1, u0, v1, b->col, b->fog);
        }
    } else if (type == 4) {
        /* Strips and fans become plain triangles so they can share a call.
         * The last vertex stays last: it is the one flat shading takes. */
        /* A strip alternates winding: the odd triangles swap their first two, as raster() does. */
        for (uint32_t i = 0; i + 2 < n; i++) { PUT(&g_verts[i + (i & 1)]); PUT(&g_verts[i + 1 - (i & 1)]); PUT(&g_verts[i + 2]); }
    } else if (type == 5) {
        for (uint32_t i = 1; i + 1 < n; i++) { PUT(&g_verts[0]); PUT(&g_verts[i]); PUT(&g_verts[i + 1]); }
    } else {
        for (uint32_t i = 0; i + 2 < n; i += 3) { PUT(&g_verts[i]); PUT(&g_verts[i + 1]); PUT(&g_verts[i + 2]); }
    }
#undef PUT
    if (count) {
        gl_settle_opaque(&st, out, count, 0);
        p11vk_2d_mark(&st, through);
        p11vk_2d_tally(&st, through);
        gl_cmd_push(&st, g_nverts, count, 0, 0, 0, 1);
        g_nverts += count;
    }
    G.prims++;
}

/* ---- presenting and reading back --------------------------------------------------------------- */

/* The upright picture's image (lg_w x lg_h), made when the window changes; leaves it in TRANSFER_DST. */
static int vk_rot_target(VkCommandBuffer cb, int w, int h) {
    if (G.rtex.img_valid && (G.rtex_w != w || G.rtex_h != h)) { vkDeviceWaitIdle(G.dev); vk_drop_tex_image(&G.rtex); }
    if (!G.rtex.img_valid) {
        if (vk_make_image(w, h, COLOR_FMT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                          &G.rtex.img, &G.rtex.mem, &G.rtex.view) != 0) return -1;
        G.rtex.img_valid = 1; G.rtex_w = w; G.rtex_h = h;
        if (!G.rtex.set[0]) {
            VkDescriptorSetLayout l16[VK_DS_PER_TEX];
            for (int k = 0; k < VK_DS_PER_TEX; k++) l16[k] = G.dsl;
            VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            ai.descriptorPool = G.dpool; ai.descriptorSetCount = VK_DS_PER_TEX; ai.pSetLayouts = l16;
            VKOK(vkAllocateDescriptorSets(G.dev, &ai, G.rtex.set));
        }
        vk_write_sets(&G.rtex);
    }
    vk_barrier(cb, G.rtex.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    return 0;
}

static void vk_ov_begin(VkCommandBuffer cb) {
    VkRenderPassBeginInfo bi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    bi.renderPass = G.ov_rp; bi.framebuffer = G.sc_fb[G.pend.idx]; bi.renderArea.extent = G.sc_ext;
    vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_pipe);
    VkViewport vp = { 0, 0, (float)G.sc_ext.width, (float)G.sc_ext.height, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, G.sc_ext };
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    G.pend.in_ov = 1;
}

/* Turn the upright picture onto the pre-rotated swapchain: one quad over the window (ov.frag shape 20). */
static void vk_rot_quad(VkCommandBuffer cb) {
    vk_frame *f = &G.fr[G.fidx];
    float v[6][10];
    static const float c[6][2] = { {0,0}, {1,0}, {1,1}, {0,0}, {1,1}, {0,1} };
    for (int i = 0; i < 6; i++) {
        v[i][0] = c[i][0] * (float)G.lg_w; v[i][1] = c[i][1] * (float)G.lg_h;
        v[i][2] = c[i][0]; v[i][3] = c[i][1];
        v[i][4] = v[i][5] = v[i][6] = 1.0f;
        v[i][7] = 20.0f; v[i][8] = 0.0f; v[i][9] = 1.0f;
    }
    const VkDeviceSize bytes = sizeof v, off = f->voff;
    if (off + bytes > f->vsize) return;
    memcpy((char *)f->vmap + off, v, sizeof v);
    f->voff += (bytes + 15) & ~(VkDeviceSize)15;
    vk_ov_begin(cb);
    const uint32_t zero_off = 0;             /* binding 1 is dynamic; the overlay does not read it */
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_pl, 0, 1, &G.rtex.set[0], 1, &zero_off);
    const float pc[3] = { (float)G.lg_w, (float)G.lg_h, (float)G.rot };
    vkCmdPushConstants(cb, G.ov_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof pc, pc);
    vkCmdBindVertexBuffers(cb, 0, 1, &f->vbuf, &off);
    vkCmdDraw(cb, 6, 1, 0, 0);
}

/* Show a picture on the window: a GPU target (`t`) or w x h RGBA from memory, letterboxed to the
 * picture's shape and filtered. One command buffer: [upload], blit, present. */
static void vk_present_picture(gl_target *t, const uint32_t *rgba, int w, int h, int sw, int sh) {
    GF_FASE(GF_PRESENTA);
    if (getenv("PES11_VK_STATS")) {
        static time_t t; static uint64_t a, b, c, d, e_;
        const time_t now = time(NULL);
        if (now != t) {
            if (t) fprintf(stderr, "[vkstats] tex +%llu/-%llu  sets +%llu/-%llu  cmd buffers +%llu\n",
                           (unsigned long long)(g_st_tex - a), (unsigned long long)(g_st_tex_d - b),
                           (unsigned long long)(g_st_sets - c), (unsigned long long)(g_st_sets_d - d),
                           (unsigned long long)(g_st_cb - e_));
            t = now; a = g_st_tex; b = g_st_tex_d; c = g_st_sets; d = g_st_sets_d; e_ = g_st_cb;
        }
    }
    if (!G.sc) {                     /* the window came back (from the background) but its swapchain could not be made yet: retry */
        if (G.surf) vk_make_swapchain();
        else if (pes11_vk_window) pes11_vk_set_window(pes11_vk_window);
        if (!G.sc) return;
    }
    pes11_vk_swap();                  /* a picture still waiting (the host did not swap): show it first */
    vk_frame_ready();
    vk_frame *f = &G.fr[G.fidx];
    uint32_t idx = 0;
    const uint64_t _ta = gl_now();
    const int gf_a = gf_pasa(GF_ESPERA_GPU);
    VkResult r = vkAcquireNextImageKHR(G.dev, G.sc, UINT64_MAX, G.acquire, VK_NULL_HANDLE, &idx);
    gf_pasa(gf_a);
    g_wait_acq_ns += gl_now() - _ta; g_wait_acq_n++;
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { vk_make_swapchain(); return; }
    if (r == VK_ERROR_SURFACE_LOST_KHR) { pes11_vk_set_window(pes11_vk_window); return; }       /* the surface died: a new one */
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return;
    VkImage src;
    if (rgba) {
        const VkDeviceSize bytes = (VkDeviceSize)w * (VkDeviceSize)h * 4;
        if (G.cpu_w != w || G.cpu_h != h) {
            vkDeviceWaitIdle(G.dev);
            if (G.cpu_img) { vkDestroyImage(G.dev, G.cpu_img, NULL); vkFreeMemory(G.dev, G.cpu_mem, NULL); G.cpu_img = VK_NULL_HANDLE; }
            if (vk_make_image(w, h, COLOR_FMT, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                              &G.cpu_img, &G.cpu_mem, NULL) != 0) return;
            G.cpu_w = w; G.cpu_h = h;
        }
        if (vk_ensure(&f->stage, &f->smem, &f->smap, &f->ssize, bytes < 1048576 ? 1048576 : bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT) != 0) return;
        memcpy(f->smap, rgba, (size_t)bytes);
        src = G.cpu_img;
        sw = w; sh = h;
    } else {
        src = t->color;
    }
    VkCommandBuffer cb = f->pcb;
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    gp_inicio(cb, GP_PRESENTA);
    if (rgba) {
        vk_barrier(cb, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy bc = { 0 };
        bc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bc.imageSubresource.layerCount = 1;
        bc.imageExtent.width = (uint32_t)w; bc.imageExtent.height = (uint32_t)h; bc.imageExtent.depth = 1;
        vkCmdCopyBufferToImage(cb, f->stage, src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
        vk_barrier(cb, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    } else {
        vk_barrier(cb, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    }
    VkImage dst = G.sc_img[idx];
    vk_barrier(cb, dst, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkClearColorValue black = { { 0, 0, 0, 1 } };
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    /* letterbox to the picture's shape */
    const int ww = G.rot ? G.lg_w : (int)G.sc_ext.width, wh = G.rot ? G.lg_h : (int)G.sc_ext.height;
    int bw = ww, bh = (int)((long long)ww * sh / sw);
    if (bh > wh) { bh = wh; bw = (int)((long long)wh * sw / sh); }
    const int bx = (ww - bw) / 2, by = (wh - bh) / 2;
    VkImageBlit blit = { 0 };
    blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; blit.srcSubresource.layerCount = 1;
    blit.dstSubresource = blit.srcSubresource;
    blit.srcOffsets[1].x = sw; blit.srcOffsets[1].y = sh; blit.srcOffsets[1].z = 1;
    blit.dstOffsets[0].x = bx; blit.dstOffsets[0].y = by;
    blit.dstOffsets[1].x = bx + bw; blit.dstOffsets[1].y = by + bh; blit.dstOffsets[1].z = 1;
    if (G.rot) {
        if (vk_rot_target(cb, ww, wh) != 0) { gp_fin(cb); vkEndCommandBuffer(cb); return; }
        VkClearColorValue blk = { { 0, 0, 0, 1 } };
        vkCmdClearColorImage(cb, G.rtex.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &blk, 1, &range);
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        vkCmdBlitImage(cb, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, G.rtex.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                       G.smooth_present ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
        vk_barrier(cb, G.rtex.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    } else
    vkCmdBlitImage(cb, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                   G.smooth_present ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    if (!rgba)
        vk_barrier(cb, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    /* The frame stays open: the host may draw the touch controls over it (pes11_vk_overlay), then
     * pes11_vk_swap() submits and presents -- the place eglSwapBuffers had. */
    G.pend.active = 1; G.pend.in_ov = 0; G.pend.cb = cb; G.pend.idx = idx;
    if (G.rot) vk_rot_quad(cb);
}

/* The blit carries the game's own alpha (the PSP keeps its stencil there) to the window. Android
 * leaves it alone on screen but not in the recent apps' thumbnail, which came out see-through. */
static void vk_opaque(VkCommandBuffer cb) {
    vk_frame *f = &G.fr[G.fidx];
    float v[6][10] = { { 0 } };
    static const float c[6][2] = { {0,0}, {1,0}, {1,1}, {0,0}, {1,1}, {0,1} };
    for (int i = 0; i < 6; i++) {
        v[i][0] = c[i][0]; v[i][1] = c[i][1];
        v[i][7] = 21.0f; v[i][9] = 1.0f;
    }
    const VkDeviceSize bytes = sizeof v, off = f->voff;
    if (!G.ov_alpha_pipe || off + bytes > f->vsize) return;
    memcpy((char *)f->vmap + off, v, sizeof v);
    f->voff += (bytes + 15) & ~(VkDeviceSize)15;
    if (!G.pend.in_ov) vk_ov_begin(cb);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_alpha_pipe);
    const uint32_t zero_off = 0;
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_pl, 0, 1, &G.dummy.set[0], 1, &zero_off);
    const float pc[3] = { 1.0f, 1.0f, 0.0f };
    vkCmdPushConstants(cb, G.ov_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof pc, pc);
    vkCmdBindVertexBuffers(cb, 0, 1, &f->vbuf, &off);
    vkCmdDraw(cb, 6, 1, 0, 0);
}

/* The picture (and the controls, if any) go to the window. */
void pes11_vk_swap(void) {
    GF_FASE(GF_PRESENTA);
    if (!G.pend.active) return;
    VkCommandBuffer cb = G.pend.cb;
    const uint32_t idx = G.pend.idx;
    vk_frame *f = &G.fr[G.fidx];
    vk_opaque(cb);
    if (G.pend.in_ov) vkCmdEndRenderPass(cb);           /* its final layout is the one to present */
    else vk_barrier(cb, G.sc_img[idx], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
    gp_fin(cb);
    vkEndCommandBuffer(cb);
    G.pend.active = G.pend.in_ov = 0;
    const VkPipelineStageFlags wait = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.waitSemaphoreCount = 1; si.pWaitSemaphores = &G.acquire; si.pWaitDstStageMask = &wait;
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1; si.pSignalSemaphores = &G.sc_done[idx];
    vkResetFences(G.dev, 1, &f->fence);
    {
        const uint64_t _ts = gl_now();
        const VkResult sr = vkQueueSubmit(G.queue, 1, &si, f->fence);
        g_wait_submit_ns += gl_now() - _ts; g_wait_submit_n++;
        if (sr != VK_SUCCESS) fprintf(stderr, "ge_vk: vkQueueSubmit (fin de cuadro) devolvio %d\n", (int)sr);
    }
    f->ready = 0;
    f->direct_started = 0;
    G.fidx = (G.fidx + 1) % VK_NFRAMES;
    VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &G.sc_done[idx]; pi.swapchainCount = 1; pi.pSwapchains = &G.sc; pi.pImageIndices = &idx;
    const uint64_t _tp = gl_now();
    const int gf_p = gf_pasa(GF_ESPERA_GPU);
    VkResult r = vkQueuePresentKHR(G.queue, &pi);
    gf_pasa(gf_p);
    g_wait_pres_ns += gl_now() - _tp; g_wait_pres_n++;
    if (r < 0 && r != VK_ERROR_OUT_OF_DATE_KHR) fprintf(stderr, "ge_vk: vkQueuePresentKHR devolvio %d\n", (int)r);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) vk_make_swapchain();      /* SUBOPTIMAL stays: with the surface rotated (transform 0x2) it is returned by every present, and remaking the swapchain each frame cost ~half the speed */
}

/* The touch controls' lettering: a w x h distance field, one byte a texel (main.c font_init). */
void pes11_vk_overlay_font(const uint8_t *r8, int w, int h) {
    if (!G.ready) return;
    uint32_t *px = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    if (!px) return;
    for (int i = 0; i < w * h; i++) px[i] = 0xFF000000u | r8[i];
    if (vk_upload_texture(&G.font, px, w, h) == 0) {
        VkDescriptorImageInfo di = { G.font_samp, G.font.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet wr = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        wr.dstSet = G.font.set[0]; wr.descriptorCount = 1; wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wr.pImageInfo = &di;
        vkUpdateDescriptorSets(G.dev, 1, &wr, 0, NULL);
    }
    free(px);
}

/* Draw `n` vertices of the touch controls (OV_STRIDE bytes each, main.c ov_vert) over the picture that
 * is waiting for pes11_vk_swap, in a w x h pixel space. */
void pes11_vk_overlay(const void *verts, int n, int w, int h) {
    if (!G.pend.active || n <= 0 || !G.ov_pipe) return;
    vk_frame *f = &G.fr[G.fidx];
    const VkDeviceSize bytes = (VkDeviceSize)n * OV_STRIDE;
    if (f->voff + bytes > f->vsize) return;
    memcpy((char *)f->vmap + f->voff, verts, (size_t)bytes);
    const VkDeviceSize off = f->voff;
    f->voff += (bytes + 15) & ~(VkDeviceSize)15;
    VkCommandBuffer cb = G.pend.cb;
    if (!G.pend.in_ov) vk_ov_begin(cb);
    VkDescriptorSet ds = G.font.img_valid ? G.font.set[0] : G.dummy.set[0];
    const uint32_t zero_off = 0;
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.ov_pl, 0, 1, &ds, 1, &zero_off);
    const float size[3] = { (float)w, (float)h, (float)G.rot };
    vkCmdPushConstants(cb, G.ov_pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof size, size);
    vkCmdBindVertexBuffers(cb, 0, 1, &f->vbuf, &off);
    vkCmdDraw(cb, (uint32_t)n, 1, 0, 0);
}

/* PES11_GPU_FINISH=1: the GPU's real time per frame, for measuring. It waits for the GPU after the
 * game's pass and after the picture reaches the window, so it costs frames: not for playing. */
static void gl_finish_report(double pass_ms, double show_ms) {
    enum { N = 300 };
    static float pass[N], show[N];
    static int n;
    pass[n] = (float)pass_ms; show[n] = (float)show_ms;
    if (++n < N) return;
    n = 0;
    float s[N], worst = 0, sum = 0, sum_show = 0;
    for (int i = 0; i < N; i++) {
        s[i] = pass[i]; sum += pass[i]; sum_show += show[i];
        if (pass[i] > worst) worst = pass[i];
    }
    for (int i = 1; i < N; i++) {                /* insertion sort: 300 floats, once in 10 s */
        float x = s[i];
        int j = i;
        for (; j > 0 && s[j - 1] > x; j--) s[j] = s[j - 1];
        s[j] = x;
    }
    fprintf(stderr, "[gpu] pass ms: mean %.1f median %.1f p95 %.1f max %.1f; picture to window %.1f\n", sum / N, s[N / 2],
            s[N * 95 / 100], worst, sum_show / N);
}

/* Show the guest framebuffer at `display_addr`. Returns 1 if the GPU held it (drawn recently), 0 if the
 * caller must supply the pixels from guest memory with pes11_ge_gl_present_pixels. */
/* What the process's memory is made of (PES11_MEM_MAP=1): /proc/self/smaps, grouped by mapping name
 * and summed by RESIDENT pages (Size is address space, and dalvik reserves 512 MB of it). kgsl-3d0 is
 * the GPU driver and [anon:libc_malloc] our own mallocs, so it says what to trim (docs/43). */
static void mem_dump(const char *why) {
    FILE *f = fopen("/proc/self/smaps", "r");
    if (!f) return;
    static struct { char name[40]; unsigned long long kb; } top[8];
    memset(top, 0, sizeof top);
    char line[256], cur[40] = "(noname)";
    int have = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] != ' ' && strchr(line, '-')) {
            const char *br = strchr(line, '[');
            if (br) snprintf(cur, sizeof cur, "%s", br);
            else snprintf(cur, sizeof cur, "%s", "(anon)");
            have = 1;
            continue;
        }
        if (have && !strncmp(line, "Rss:", 4)) {
            const unsigned long long kb = strtoull(line + 4, NULL, 10);
            int i2 = 0, n = (int)(sizeof top / sizeof top[0]);
            for (; i2 < n; i2++) if (top[i2].kb && !strcmp(top[i2].name, cur)) break;
            if (i2 == n) {
                int m = 0;
                for (int j2 = 1; j2 < n; j2++) if (top[j2].kb < top[m].kb) m = j2;
                i2 = m;
                snprintf(top[i2].name, sizeof top[i2].name, "%s", cur);
                top[i2].kb = 0;
            }
            top[i2].kb += kb;
            have = 0;
        }
    }
    fclose(f);
    fprintf(stderr, "ge_vk: memory map (%s):", why);
    for (int i2 = 0; i2 < (int)(sizeof top / sizeof top[0]); i2++)
        if (top[i2].kb) fprintf(stderr, " %s %.0f MB;", top[i2].name, (double)top[i2].kb / 1024.0);
    fputc('\n', stderr);
}


static int gl_present_sync(uint32_t display_addr, int win_w, int win_h) {
    (void)win_w; (void)win_h;
    static int finish = -1;
    if (finish < 0) finish = getenv("PES11_GPU_FINISH") != NULL;
    const int new_frame = g_ncmds != 0;
    const uint64_t t0 = finish ? gl_now() : 0;
    g_end_frame = 1;
    const uint64_t _tfl = gl_now();
    gl_flush();
    g_wait_flush_ns += gl_now() - _tfl; g_wait_flush_n++;
    g_end_frame = 0;
    if (finish) vkQueueWaitIdle(G.queue);
    const uint64_t t1 = finish ? gl_now() : 0;
    G.tick++;
    if (G.tick % 13 == 0) vk_tex_trim();

    {   static int mm = -1;
        if (mm < 0) mm = getenv("PES11_MEM_MAP") != NULL;
        if (mm && G.tick % 1800 == 0) mem_dump("30 s");
    }
#ifdef PES11_VK_HEADLESS
    /* Sin superficie: se termina el cuadro como haría la presentación (espera y siguiente ranura).
     * El slot queda libre para que vk_frame_ready reinicie su command pool/buffers al reutilizarlo
     * (sin esto se acumulaban command buffers hasta agotar el driver en pruebas largas). */
    vkQueueWaitIdle(G.queue);
    G.fr[G.fidx].ready = 0;
    G.fr[G.fidx].direct_started = 0;
    G.fidx = (G.fidx + 1) % VK_NFRAMES;
    return 1;
#endif
    if (G.tick % 300 == 0) {                        /* where the memory is going (docs/43) */
        VkDeviceSize vb = 0;
        for (int i = 0; i < VK_NFRAMES; i++) vb += G.fr[i].vsize;
        fprintf(stderr, "ge_vk: memory: textures %.0f MB, vertex buffers %.0f MB, xf blocks %.0f MB, "
                "pipelines %d\n",
                (double)g_tex_bytes / (1024.0 * 1024.0), (double)vb / (1024.0 * 1024.0),
                (double)g_xf_maxblocks * XF_BLOCK_FLOATS * sizeof(float) / (1024.0 * 1024.0),
                G.npipes);
    }
    if (g_gl_timing > 0 && G.tick % 300 == 0) {
        fprintf(stderr, "[vk] %llu flushes, %llu commands; ms: copy %.0f  record+submit %.0f  GPU wait %.0f\n",
                (unsigned long long)g_gl_flushes, (unsigned long long)g_gl_ns[0], g_gl_ns[3] / 1e6, g_gl_ns[4] / 1e6, g_gl_ns[5] / 1e6);
        fprintf(stderr, "[vk] per frame: %llu tris, %llu alpha tested, %llu blended, %llu no depth, %llu clears; %s\n",
                (unsigned long long)g_gl_mix[0] / 300, (unsigned long long)g_gl_mix[1] / 300, (unsigned long long)g_gl_mix[2] / 300,
                (unsigned long long)g_gl_mix[3] / 300, (unsigned long long)g_gl_mix[4] / 300, g_gl_first);
        memset(g_gl_mix, 0, sizeof g_gl_mix);
        memset(g_gl_ns, 0, sizeof g_gl_ns);
        g_gl_flushes = 0;
    }
    gl_target *t = gl_find_target(display_addr, 0);
    if (!t || t->drawn_at + 30 < G.tick) return 0;
    const uint64_t _tpic = gl_now();
    vk_present_picture(t, NULL, 0, 0, G.wide * G.scale, 272 * G.scale);
    g_wait_pic_ns += gl_now() - _tpic; g_wait_pic_n++;
    if (finish && new_frame) {
        vkQueueWaitIdle(G.queue);
        gl_finish_report((t1 - t0) / 1e6, (gl_now() - t1) / 1e6);
    }
    return 1;
}

static void gl_present_job(uint64_t a, uint64_t b) {
    (void)gl_present_sync((uint32_t)a, (int)(a >> 32), (int)b);
}

int pes11_ge_gl_present(uint32_t display_addr, int win_w, int win_h) {
    static int async = -1;
    if (async < 0) {
        const char *e = getenv("PES11_VK_ASYNC_PRESENT");
        if (e && *e) async = atoi(e) != 0;
        else
#ifdef PES11_VK_HEADLESS
            async = 1;                           /* el APK ya presenta en el hilo del GE (show_job) */
#else
            async = 0;
#endif
    }
    if (async && ge_elsewhere()) {
        pes11_ge_post(gl_present_job, (uint64_t)display_addr | ((uint64_t)(uint32_t)win_w << 32), (uint64_t)(uint32_t)win_h);
        return 1;
    }
    return gl_present_sync(display_addr, win_w, win_h);
}

void pes11_ge_gl_present_pixels(const uint32_t *rgba, int win_w, int win_h) {
    (void)win_w; (void)win_h;
    vk_present_picture(NULL, rgba, 480, 272, 480, 272);
}

/* The w x h top-left part of a target, as RGBA, into G.rbuf_map (top row first). */
static int vk_read_target(gl_target *t, int w, int h) {
    gl_flush();
    const VkDeviceSize bytes = (VkDeviceSize)w * (VkDeviceSize)h * 4;
    if (vk_ensure(&G.rbuf, &G.rbuf_mem, &G.rbuf_map, &G.rbuf_size, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT) != 0) return -1;
    VkCommandBuffer cb = vk_once_begin();
    if (!cb) return -1;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy bc = { 0 };
    bc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bc.imageSubresource.layerCount = 1;
    bc.imageExtent.width = (uint32_t)w; bc.imageExtent.height = (uint32_t)h; bc.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, G.rbuf, 1, &bc);
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    vk_once_end(cb);
    return 0;
}

/* Read a GPU-held framebuffer back as 480x272 RGBA (top row first), or with `width` its whole width
 * (widescreen: *width gets it, up to 1024). Returns 0 on success, -1 if the GPU does not hold that buffer. */
static int gl_read_rgba_w(uint32_t *out, uint32_t addr, int *width) {
    gl_target *t = G.on ? gl_find_target(addr, 0) : NULL;
    if (!t || t->drawn_at + 30 < G.tick) return -1;
    const int s = G.scale, w = G.wide * s, h = 272 * s, ow = width ? G.wide : 480;
    const int pad = width ? 0 : (G.wide - 480) / 2 * s;
    if (vk_read_target(t, w, h) != 0) return -1;
    if (width) *width = ow;
    const uint32_t *buf = (const uint32_t *)G.rbuf_map;
    for (int y = 0; y < 272; y++)
        for (int x = 0; x < ow; x++) out[y * ow + x] = buf[(size_t)(y * s) * (size_t)w + (size_t)(pad + x * s)];
    return 0;
}

static int gl_read_rgba(uint32_t *out, uint32_t addr) { return gl_read_rgba_w(out, addr, NULL); }

/* PES11_CAPTURE_FULL=1: a GPU-held framebuffer at the internal resolution, as a PPM. */
static int gl_capture_full(const char *path, uint32_t addr) {
    gl_target *t = G.on ? gl_find_target(addr, 0) : NULL;
    if (!t || t->drawn_at + 30 < G.tick) return -1;
    const int w = G.wide * G.scale, h = 272 * G.scale;
    if (vk_read_target(t, w, h) != 0) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    const uint8_t *buf = (const uint8_t *)G.rbuf_map;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) fwrite(buf + ((size_t)y * w + x) * 4, 1, 3, f);
    fclose(f);
    return 0;
}

static void gl_report(FILE *f) {
    if (G.on) {
        fprintf(f, "ge gpu (vulkan): %llu primitives in %llu draw calls, %llu texture uploads, %llu target switches, "
                "%llu presents, internal resolution %dx%d (cuadro %d, max %d), %d pipelines\n",
                (unsigned long long)G.prims, (unsigned long long)G.draws, (unsigned long long)G.tex_uploads,
                (unsigned long long)G.target_switches, (unsigned long long)G.tick,
                G.wide_max * G.scale, 272 * G.scale, G.wide, G.wide_max, G.npipes);
        fprintf(f, "p11vk 3D (%s): %llu primitivas\n", p11vk_3d_on() ? "activo" : "apagado",
                (unsigned long long)g_3d_count);
        fprintf(f, "p11vk 2D (%s): %llu primitivas; por el GE: funcion de textura %llu, mipmap %llu, "
                "mezcla %llu, alpha test %llu\n", p11vk_2d_on() ? "activo" : "apagado",
                (unsigned long long)g_ui_count[UI_P11VK],
                (unsigned long long)g_ui_count[UI_TEXFUNC], (unsigned long long)g_ui_count[UI_MIP],
                (unsigned long long)g_ui_count[UI_BLEND], (unsigned long long)g_ui_count[UI_ATEST]);
        fprintf(f, "ge gpu targets:");
        for (int i = 0; i < GL_MAX_TARGETS; i++)
            if (G.target[i].valid) fprintf(f, " 0x%06X", G.target[i].addr);
        fprintf(f, "\n");
        if (G.pull_prims)
            fprintf(f, "ge gpu pull: %llu primitives, %llu indices (%llu u16, %llu u32), %llu raw bytes (vertex decode on GPU), %llu cache hits, %llu fresh\n",
                    (unsigned long long)G.pull_prims, (unsigned long long)G.pull_idx,
                    (unsigned long long)G.pull_idx16, (unsigned long long)G.pull_idx32,
                    (unsigned long long)G.pull_raw, (unsigned long long)G.pull_cache_hits,
                    (unsigned long long)G.pull_cache_fresh);
        if (G.pull_prims)
            fprintf(f, "ge gpu pull2: indexed %llu, morph1 %llu, morph-many %llu\n",
                    (unsigned long long)G.pull_indexed, (unsigned long long)G.pull_morph1,
                    (unsigned long long)G.pull_morph_many);
        if (g_gl_timing > 0)
            fprintf(f, "ge vk timing: copy %.1f ms, record+submit %.1f ms, gpu wait %.1f ms\n",
                    (double)g_gl_ns[3] / 1e6, (double)g_gl_ns[4] / 1e6, (double)g_gl_ns[5] / 1e6);
        if (G.tex_gpu_uploads)
            fprintf(f, "ge gpu tex: %llu uploads decoded on GPU\n", (unsigned long long)G.tex_gpu_uploads);
        if (g_frame_submits || g_up_standalone)
            fprintf(f, "ge gpu waits: fence_frame %.1f ms (%llu), fence_up %.1f ms (%llu), idle %.1f ms (%llu), "
                    "submits %llu (%llu con subidas, %llu de subida solas); acquire %.1f ms (%llu), present %.1f ms (%llu), "
                    "submit %.1f ms (%llu), flush %.1f ms (%llu), pic %.1f ms (%llu)\n",
                    (double)g_wait_frame_ns / 1e6, (unsigned long long)g_wait_frame_n,
                    (double)g_wait_up_ns / 1e6, (unsigned long long)g_wait_up_n,
                    (double)g_wait_idle_ns / 1e6, (unsigned long long)g_wait_idle_n,
                    (unsigned long long)g_frame_submits, (unsigned long long)g_frame_submits_up,
                    (unsigned long long)g_up_standalone,
                    (double)g_wait_acq_ns / 1e6, (unsigned long long)g_wait_acq_n,
                    (double)g_wait_pres_ns / 1e6, (unsigned long long)g_wait_pres_n,
                    (double)g_wait_submit_ns / 1e6, (unsigned long long)g_wait_submit_n,
                    (double)g_wait_flush_ns / 1e6, (unsigned long long)g_wait_flush_n,
                    (double)g_wait_pic_ns / 1e6, (unsigned long long)g_wait_pic_n);
    }
}

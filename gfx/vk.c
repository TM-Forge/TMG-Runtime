/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Vulkan 1.0 instanced-quad renderer (dynamic loader, UNORM swapchain).
 */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif
#include "vk.h"
#include "shaders.h"

/* Loaded Vulkan entry points */
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
static PFN_vkDestroyInstance vkDestroyInstance;
static PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices;
static PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties;
static PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties;
static PFN_vkGetPhysicalDeviceSurfaceSupportKHR vkGetPhysicalDeviceSurfaceSupportKHR;
static PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR vkGetPhysicalDeviceSurfaceCapabilitiesKHR;
static PFN_vkGetPhysicalDeviceSurfaceFormatsKHR vkGetPhysicalDeviceSurfaceFormatsKHR;
static PFN_vkGetPhysicalDeviceSurfacePresentModesKHR vkGetPhysicalDeviceSurfacePresentModesKHR;
static PFN_vkCreateDevice vkCreateDevice;
static PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr;
static PFN_vkDestroySurfaceKHR vkDestroySurfaceKHR;
static PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties;
static PFN_vkDestroyDevice vkDestroyDevice;
static PFN_vkGetDeviceQueue vkGetDeviceQueue;
static PFN_vkCreateSwapchainKHR vkCreateSwapchainKHR;
static PFN_vkDestroySwapchainKHR vkDestroySwapchainKHR;
static PFN_vkGetSwapchainImagesKHR vkGetSwapchainImagesKHR;
static PFN_vkAcquireNextImageKHR vkAcquireNextImageKHR;
static PFN_vkQueueSubmit vkQueueSubmit;
static PFN_vkQueueWaitIdle vkQueueWaitIdle;
static PFN_vkQueuePresentKHR vkQueuePresentKHR;
static PFN_vkDeviceWaitIdle vkDeviceWaitIdle;
static PFN_vkCreateImageView vkCreateImageView;
static PFN_vkDestroyImageView vkDestroyImageView;
static PFN_vkCreateRenderPass vkCreateRenderPass;
static PFN_vkDestroyRenderPass vkDestroyRenderPass;
static PFN_vkCreateFramebuffer vkCreateFramebuffer;
static PFN_vkDestroyFramebuffer vkDestroyFramebuffer;
static PFN_vkCreateShaderModule vkCreateShaderModule;
static PFN_vkDestroyShaderModule vkDestroyShaderModule;
static PFN_vkCreatePipelineLayout vkCreatePipelineLayout;
static PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout;
static PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines;
static PFN_vkDestroyPipeline vkDestroyPipeline;
static PFN_vkCreateBuffer vkCreateBuffer;
static PFN_vkDestroyBuffer vkDestroyBuffer;
static PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements;
static PFN_vkAllocateMemory vkAllocateMemory;
static PFN_vkFreeMemory vkFreeMemory;
static PFN_vkBindBufferMemory vkBindBufferMemory;
static PFN_vkMapMemory vkMapMemory;
static PFN_vkUnmapMemory vkUnmapMemory;
static PFN_vkCreateImage vkCreateImage;
static PFN_vkDestroyImage vkDestroyImage;
static PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements;
static PFN_vkBindImageMemory vkBindImageMemory;
static PFN_vkCreateSampler vkCreateSampler;
static PFN_vkDestroySampler vkDestroySampler;
static PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout;
static PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout;
static PFN_vkCreateDescriptorPool vkCreateDescriptorPool;
static PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool;
static PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets;
static PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets;
static PFN_vkCmdBeginRenderPass vkCmdBeginRenderPass;
static PFN_vkCmdEndRenderPass vkCmdEndRenderPass;
static PFN_vkCmdBindPipeline vkCmdBindPipeline;
static PFN_vkCmdSetViewport vkCmdSetViewport;
static PFN_vkCmdSetScissor vkCmdSetScissor;
static PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers;
static PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets;
static PFN_vkCmdDraw vkCmdDraw;
static PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage;
static PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier;
static PFN_vkCmdPushConstants vkCmdPushConstants;
static PFN_vkCreateCommandPool vkCreateCommandPool;
static PFN_vkDestroyCommandPool vkDestroyCommandPool;
static PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers;
static PFN_vkResetCommandBuffer vkResetCommandBuffer;
static PFN_vkBeginCommandBuffer vkBeginCommandBuffer;
static PFN_vkEndCommandBuffer vkEndCommandBuffer;
static PFN_vkCreateSemaphore vkCreateSemaphore;
static PFN_vkDestroySemaphore vkDestroySemaphore;

static void *vk_lib;
static int vk_loaded;

#ifdef _WIN32
#include <wchar.h>
static int win_file_exists(const wchar_t *path) {
  DWORD attr = GetFileAttributesW(path);
  return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static int win_system_vulkan_icd_present(void) {
  if (GetEnvironmentVariableW(L"VK_DRIVER_FILES", NULL, 0) > 0 ||
      GetEnvironmentVariableW(L"VK_ICD_FILENAMES", NULL, 0) > 0) return 1;
  const HKEY roots[] = { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER };
  int found = 0;
  for (int i = 0; i < 2 && !found; i++) {
    HKEY hk = NULL;
    if (RegOpenKeyExW(roots[i], L"SOFTWARE\\Khronos\\Vulkan\\Drivers", 0, KEY_READ, &hk) == ERROR_SUCCESS) {
      DWORD values = 0;
      if (RegQueryInfoKeyW(hk, NULL, NULL, NULL, NULL, NULL, NULL, &values, NULL, NULL, NULL, NULL) == ERROR_SUCCESS && values > 0) found = 1;
      RegCloseKey(hk);
    }
  }
  return found;
}

static void win_prefer_bundled_swiftshader(void) {
  static int checked = 0;
  if (checked) return;
  checked = 1;
  wchar_t exe[MAX_PATH];
  if (GetModuleFileNameW(NULL, exe, MAX_PATH) == 0) return;
  wchar_t *slash = wcsrchr(exe, L'\\');
  if (slash) *slash = 0;
  wchar_t icd[MAX_PATH], dll[MAX_PATH];
  _snwprintf(icd, MAX_PATH, L"%s\\vk_swiftshader_icd.json", exe);
  icd[MAX_PATH - 1] = 0;
  _snwprintf(dll, MAX_PATH, L"%s\\vk_swiftshader.dll", exe);
  dll[MAX_PATH - 1] = 0;
  if (!win_file_exists(icd) || !win_file_exists(dll)) return;
  if (win_system_vulkan_icd_present()) return;
  SetEnvironmentVariableW(L"VK_DRIVER_FILES", icd);
  SetEnvironmentVariableW(L"VK_ICD_FILENAMES", icd);
  SetCurrentDirectoryW(exe);
}
#endif

static int load_vulkan_library(char *err, size_t errlen) {
  if (vk_loaded) return 1;
#ifdef _WIN32
  win_prefer_bundled_swiftshader();
  vk_lib = (void *)LoadLibraryA("vulkan-1.dll");
  if (!vk_lib) { snprintf(err, errlen, "Vulkan loader (vulkan-1.dll) not found"); return 0; }
  vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void (*)(void))GetProcAddress((HMODULE)vk_lib, "vkGetInstanceProcAddr");
#else
  const char *names[] = {"libvulkan.so.1", "libvulkan.so", NULL};
  for (int i = 0; names[i] && !vk_lib; i++) vk_lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
  if (!vk_lib) { snprintf(err, errlen, "Vulkan loader (libvulkan.so.1) not found; install a Vulkan driver"); return 0; }
  vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)dlsym(vk_lib, "vkGetInstanceProcAddr");
#endif
  if (!vkGetInstanceProcAddr) { snprintf(err, errlen, "vkGetInstanceProcAddr missing"); return 0; }
  vk_loaded = 1;
  return 1;
}

static int load_instance_procs(VkInstance instance, char *err, size_t errlen) {
#define LI(name) name = (PFN_##name)vkGetInstanceProcAddr(instance, #name); \
  if (!name) { snprintf(err, errlen, "Vulkan function %s missing", #name); return 0; }
  LI(vkDestroyInstance) LI(vkEnumeratePhysicalDevices)
  LI(vkGetPhysicalDeviceQueueFamilyProperties) LI(vkGetPhysicalDeviceMemoryProperties)
  LI(vkGetPhysicalDeviceSurfaceSupportKHR) LI(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)
  LI(vkGetPhysicalDeviceSurfaceFormatsKHR) LI(vkGetPhysicalDeviceSurfacePresentModesKHR)
  LI(vkCreateDevice) LI(vkGetDeviceProcAddr) LI(vkDestroySurfaceKHR) LI(vkGetPhysicalDeviceProperties)
#undef LI
  return 1;
}

static int load_device_procs(VkDevice device, char *err, size_t errlen) {
#define LD(name) name = (PFN_##name)vkGetDeviceProcAddr(device, #name); \
  if (!name) { snprintf(err, errlen, "Vulkan function %s missing", #name); return 0; }
  LD(vkDestroyDevice) LD(vkGetDeviceQueue) LD(vkCreateSwapchainKHR) LD(vkDestroySwapchainKHR)
  LD(vkGetSwapchainImagesKHR) LD(vkAcquireNextImageKHR) LD(vkQueueSubmit) LD(vkQueueWaitIdle)
  LD(vkQueuePresentKHR) LD(vkDeviceWaitIdle) LD(vkCreateImageView) LD(vkDestroyImageView)
  LD(vkCreateRenderPass) LD(vkCreateFramebuffer) LD(vkDestroyFramebuffer) LD(vkCreateShaderModule)
  LD(vkDestroyShaderModule) LD(vkCreatePipelineLayout) LD(vkDestroyPipelineLayout) LD(vkCreateGraphicsPipelines)
  LD(vkDestroyPipeline) LD(vkDestroyRenderPass) LD(vkCreateBuffer) LD(vkDestroyBuffer) LD(vkGetBufferMemoryRequirements)
  LD(vkAllocateMemory) LD(vkFreeMemory) LD(vkBindBufferMemory) LD(vkMapMemory) LD(vkUnmapMemory)
  LD(vkCreateImage) LD(vkDestroyImage) LD(vkGetImageMemoryRequirements) LD(vkBindImageMemory)
  LD(vkCreateSampler) LD(vkDestroySampler) LD(vkCreateDescriptorSetLayout) LD(vkDestroyDescriptorSetLayout) LD(vkCreateDescriptorPool) LD(vkDestroyDescriptorPool)
  LD(vkAllocateDescriptorSets) LD(vkUpdateDescriptorSets) LD(vkCmdBeginRenderPass) LD(vkCmdEndRenderPass)
  LD(vkCmdBindPipeline) LD(vkCmdSetViewport) LD(vkCmdSetScissor) LD(vkCmdBindVertexBuffers)
  LD(vkCmdBindDescriptorSets) LD(vkCmdDraw) LD(vkCmdCopyBufferToImage) LD(vkCmdPipelineBarrier)
  LD(vkCmdPushConstants) LD(vkCreateCommandPool) LD(vkDestroyCommandPool) LD(vkAllocateCommandBuffers) LD(vkResetCommandBuffer)
  LD(vkBeginCommandBuffer) LD(vkEndCommandBuffer) LD(vkCreateSemaphore) LD(vkDestroySemaphore)
#undef LD
  return 1;
}

#define MAX_TEXTURES 128
#define MAX_INSTANCES 1024
#define INSTANCE_STRIDE 64

typedef struct {
  char *path;
  VkImage image;
  VkDeviceMemory memory;
  VkImageView view;
  VkSampler sampler;
  VkDescriptorSet descriptor;
  int width, height;
  int linear;
} VkTexture;

struct TmrVk {
  TmrVkSurfaceProvider provider;
  VkInstance instance;
  VkSurfaceKHR surface;
  VkPhysicalDevice physical;
  VkDevice device;
  VkQueue queue;
  uint32_t queue_family;
  VkSwapchainKHR swapchain;
  VkFormat format;
  VkExtent2D extent;
  VkRenderPass render_pass;
  VkPipelineLayout pipeline_layout;
  VkPipeline pipeline;
  VkShaderModule vert_module;
  VkShaderModule frag_module;
  VkDescriptorSetLayout descriptor_layout;
  VkDescriptorPool descriptor_pool;
  VkCommandPool command_pool;
  VkCommandBuffer command_buffer;
  VkSemaphore image_available;
  VkSemaphore render_finished;
  VkFence submit_fence;
  uint32_t image_count;
  VkImage *swap_images;
  VkImageView *swap_views;
  VkFramebuffer *framebuffers;
  VkBuffer quad_buffer;
  VkDeviceMemory quad_memory;
  VkBuffer instance_buffer;
  VkDeviceMemory instance_memory;
  float *instance_mapped;
  int requested_width, requested_height;
  int own_width, own_height;
  int resize_pending;
  VkTexture white;
  VkTexture *textures[MAX_TEXTURES];
  int texture_count;
  int32_t last_image_index;
  char missing_warn[64];
  int have_last_image;
};

static void vk_err(char *err, size_t errlen, const char *what, VkResult r) {
  if (err && errlen) snprintf(err, errlen, "Vulkan %s failed (%d)", what, (int)r);
}

static int find_memory_type(TmrVk *vk, uint32_t type_bits, VkMemoryPropertyFlags props, uint32_t *out) {
  VkPhysicalDeviceMemoryProperties mp;
  vkGetPhysicalDeviceMemoryProperties(vk->physical, &mp);
  for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
    if ((type_bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) {
      *out = i;
      return 1;
    }
  }
  return 0;
}

static int create_buffer(TmrVk *vk, VkDeviceSize size, VkBufferUsageFlags usage,
                         VkMemoryPropertyFlags props, VkBuffer *buf, VkDeviceMemory *mem,
                         char *err, size_t errlen) {
  VkBufferCreateInfo bi;
  memset(&bi, 0, sizeof(bi));
  bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bi.size = size;
  bi.usage = usage;
  bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VkResult r = vkCreateBuffer(vk->device, &bi, NULL, buf);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateBuffer", r); return 0; }
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(vk->device, *buf, &req);
  uint32_t type;
  if (!find_memory_type(vk, req.memoryTypeBits, props, &type)) {
    snprintf(err, errlen, "Vulkan buffer memory type not found"); return 0;
  }
  VkMemoryAllocateInfo ai;
  memset(&ai, 0, sizeof(ai));
  ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  ai.allocationSize = req.size;
  ai.memoryTypeIndex = type;
  r = vkAllocateMemory(vk->device, &ai, NULL, mem);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkAllocateMemory", r); return 0; }
  r = vkBindBufferMemory(vk->device, *buf, *mem, 0);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkBindBufferMemory", r); return 0; }
  return 1;
}

static void destroy_texture(TmrVk *vk, VkTexture *t) {
  if (!t) return;
  if (t->descriptor && vk->descriptor_pool) { /* freed with pool */ }
  if (t->sampler) vkDestroySampler(vk->device, t->sampler, NULL);
  if (t->view) vkDestroyImageView(vk->device, t->view, NULL);
  if (t->image) vkDestroyImage(vk->device, t->image, NULL);
  if (t->memory) vkFreeMemory(vk->device, t->memory, NULL);
  free(t->path);
  memset(t, 0, sizeof(*t));
}

static int upload_texture(TmrVk *vk, VkTexture *t, const char *path,
                          const uint8_t *rgba, int width, int height, int linear,
                          char *err, size_t errlen) {
  memset(t, 0, sizeof(*t));
  if (width <= 0 || height <= 0) { snprintf(err, errlen, "invalid texture dimensions"); return 0; }
  t->width = width; t->height = height; t->linear = linear;
  t->path = path ? strdup(path) : NULL;
  VkImageCreateInfo ii;
  memset(&ii, 0, sizeof(ii));
  ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ii.imageType = VK_IMAGE_TYPE_2D;
  ii.format = VK_FORMAT_R8G8B8A8_UNORM;
  ii.extent.width = (uint32_t)width;
  ii.extent.height = (uint32_t)height;
  ii.extent.depth = 1;
  ii.mipLevels = 1;
  ii.arrayLayers = 1;
  ii.samples = VK_SAMPLE_COUNT_1_BIT;
  ii.tiling = VK_IMAGE_TILING_OPTIMAL;
  ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkResult r = vkCreateImage(vk->device, &ii, NULL, &t->image);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateImage", r); return 0; }
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(vk->device, t->image, &req);
  uint32_t mem_type;
  if (!find_memory_type(vk, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mem_type)) {
    snprintf(err, errlen, "Vulkan image memory type not found"); return 0;
  }
  VkMemoryAllocateInfo ai;
  memset(&ai, 0, sizeof(ai));
  ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  ai.allocationSize = req.size;
  ai.memoryTypeIndex = mem_type;
  r = vkAllocateMemory(vk->device, &ai, NULL, &t->memory);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkAllocateMemory(image)", r); return 0; }
  r = vkBindImageMemory(vk->device, t->image, t->memory, 0);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkBindImageMemory", r); return 0; }

  VkDeviceSize bytes = (VkDeviceSize)width * (VkDeviceSize)height * 4;
  VkBuffer staging;
  VkDeviceMemory staging_mem;
  if (!create_buffer(vk, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     &staging, &staging_mem, err, errlen)) return 0;
  void *mapped = NULL;
  r = vkMapMemory(vk->device, staging_mem, 0, bytes, 0, &mapped);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkMapMemory(staging)", r); return 0; }
  memcpy(mapped, rgba, (size_t)bytes);
  vkUnmapMemory(vk->device, staging_mem);

  if (vkResetCommandBuffer(vk->command_buffer, 0) != VK_SUCCESS) { snprintf(err, errlen, "command buffer reset failed"); return 0; }
  VkCommandBufferBeginInfo cbi;
  memset(&cbi, 0, sizeof(cbi));
  cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(vk->command_buffer, &cbi);

  VkImageMemoryBarrier barrier;
  memset(&barrier, 0, sizeof(barrier));
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = t->image;
  barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  barrier.subresourceRange.levelCount = 1;
  barrier.subresourceRange.layerCount = 1;
  barrier.srcAccessMask = 0;
  barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  vkCmdPipelineBarrier(vk->command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);

  VkBufferImageCopy region;
  memset(&region, 0, sizeof(region));
  region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  region.imageSubresource.layerCount = 1;
  region.imageExtent.width = (uint32_t)width;
  region.imageExtent.height = (uint32_t)height;
  region.imageExtent.depth = 1;
  vkCmdCopyBufferToImage(vk->command_buffer, staging, t->image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

  memset(&barrier, 0, sizeof(barrier));
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = t->image;
  barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  barrier.subresourceRange.levelCount = 1;
  barrier.subresourceRange.layerCount = 1;
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(vk->command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);

  vkEndCommandBuffer(vk->command_buffer);
  VkSubmitInfo si;
  memset(&si, 0, sizeof(si));
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &vk->command_buffer;
  r = vkQueueSubmit(vk->queue, 1, &si, VK_NULL_HANDLE);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkQueueSubmit(texture)", r); return 0; }
  vkQueueWaitIdle(vk->queue);
  vkDestroyBuffer(vk->device, staging, NULL);
  vkFreeMemory(vk->device, staging_mem, NULL);

  VkImageViewCreateInfo vi;
  memset(&vi, 0, sizeof(vi));
  vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  vi.image = t->image;
  vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vi.format = VK_FORMAT_R8G8B8A8_UNORM;
  vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  vi.subresourceRange.levelCount = 1;
  vi.subresourceRange.layerCount = 1;
  r = vkCreateImageView(vk->device, &vi, NULL, &t->view);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateImageView", r); return 0; }

  VkSamplerCreateInfo sci;
  memset(&sci, 0, sizeof(sci));
  sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  sci.magFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  sci.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.maxLod = 0.0f;
  r = vkCreateSampler(vk->device, &sci, NULL, &t->sampler);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateSampler", r); return 0; }

  VkDescriptorSetAllocateInfo dai;
  memset(&dai, 0, sizeof(dai));
  dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  dai.descriptorPool = vk->descriptor_pool;
  dai.descriptorSetCount = 1;
  dai.pSetLayouts = &vk->descriptor_layout;
  r = vkAllocateDescriptorSets(vk->device, &dai, &t->descriptor);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkAllocateDescriptorSets", r); return 0; }

  VkDescriptorImageInfo image_info;
  memset(&image_info, 0, sizeof(image_info));
  image_info.sampler = t->sampler;
  image_info.imageView = t->view;
  image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkWriteDescriptorSet write;
  memset(&write, 0, sizeof(write));
  write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.dstSet = t->descriptor;
  write.dstBinding = 0;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &image_info;
  vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
  return 1;
}

static int create_swapchain(TmrVk *vk, char *err, size_t errlen) {
  VkSurfaceCapabilitiesKHR caps;
  VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk->physical, vk->surface, &caps);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "surface capabilities", r); return 0; }
  uint32_t format_count = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical, vk->surface, &format_count, NULL);
  if (format_count == 0) { snprintf(err, errlen, "Vulkan surface has no formats"); return 0; }
  VkSurfaceFormatKHR *formats = (VkSurfaceFormatKHR *)calloc(format_count, sizeof(VkSurfaceFormatKHR));
  vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical, vk->surface, &format_count, formats);
  VkSurfaceFormatKHR chosen = formats[0];
  int found = 0;
  const VkFormat prefer[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB};
  for (size_t p = 0; p < sizeof(prefer) / sizeof(prefer[0]) && !found; p++) {
    for (uint32_t i = 0; i < format_count; i++) {
      if (formats[i].format == prefer[p]) { chosen = formats[i]; found = 1; break; }
    }
  }
  free(formats);
  vk->format = chosen.format;

  VkExtent2D extent;
  if (caps.currentExtent.width != 0xffffffffu) {
    extent = caps.currentExtent;
  } else {
    uint32_t w = (uint32_t)(vk->requested_width > 0 ? vk->requested_width : 1280);
    uint32_t h = (uint32_t)(vk->requested_height > 0 ? vk->requested_height : 720);
    if (w < caps.minImageExtent.width) w = caps.minImageExtent.width;
    if (w > caps.maxImageExtent.width) w = caps.maxImageExtent.width;
    if (h < caps.minImageExtent.height) h = caps.minImageExtent.height;
    if (h > caps.maxImageExtent.height) h = caps.maxImageExtent.height;
    extent.width = w; extent.height = h;
  }
  if (extent.width == 0 || extent.height == 0) return 2; /* minimized */
  vk->extent = extent;
  vk->own_width = (int)extent.width;
  vk->own_height = (int)extent.height;
  vk->resize_pending = 0;

  uint32_t image_count = caps.minImageCount + 1;
  if (caps.maxImageCount > 0 && image_count > caps.maxImageCount) image_count = caps.maxImageCount;
  VkSwapchainCreateInfoKHR sci;
  memset(&sci, 0, sizeof(sci));
  sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  sci.surface = vk->surface;
  sci.minImageCount = image_count;
  sci.imageFormat = vk->format;
  sci.imageColorSpace = chosen.colorSpace;
  sci.imageExtent = extent;
  sci.imageArrayLayers = 1;
  sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  sci.preTransform = caps.currentTransform;
  sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  sci.clipped = VK_TRUE;
  r = vkCreateSwapchainKHR(vk->device, &sci, NULL, &vk->swapchain);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateSwapchainKHR", r); return 0; }
  vkGetSwapchainImagesKHR(vk->device, vk->swapchain, &image_count, NULL);
  vk->image_count = image_count;
  vk->swap_images = (VkImage *)calloc(image_count, sizeof(VkImage));
  vk->swap_views = (VkImageView *)calloc(image_count, sizeof(VkImageView));
  vk->framebuffers = (VkFramebuffer *)calloc(image_count, sizeof(VkFramebuffer));
  vkGetSwapchainImagesKHR(vk->device, vk->swapchain, &image_count, vk->swap_images);
  for (uint32_t i = 0; i < image_count; i++) {
    VkImageViewCreateInfo vi;
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = vk->swap_images[i];
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = vk->format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    r = vkCreateImageView(vk->device, &vi, NULL, &vk->swap_views[i]);
    if (r != VK_SUCCESS) { vk_err(err, errlen, "swapchain image view", r); return 0; }
    VkFramebufferCreateInfo fi;
    memset(&fi, 0, sizeof(fi));
    fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fi.renderPass = vk->render_pass;
    fi.attachmentCount = 1;
    fi.pAttachments = &vk->swap_views[i];
    fi.width = extent.width;
    fi.height = extent.height;
    fi.layers = 1;
    r = vkCreateFramebuffer(vk->device, &fi, NULL, &vk->framebuffers[i]);
    if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateFramebuffer", r); return 0; }
  }
  return 1;
}

static void destroy_swapchain(TmrVk *vk) {
  if (vk->framebuffers) {
    for (uint32_t i = 0; i < vk->image_count; i++) {
      if (vk->framebuffers[i]) vkDestroyFramebuffer(vk->device, vk->framebuffers[i], NULL);
      if (vk->swap_views && vk->swap_views[i]) vkDestroyImageView(vk->device, vk->swap_views[i], NULL);
    }
    free(vk->framebuffers); free(vk->swap_views); free(vk->swap_images);
    vk->framebuffers = NULL; vk->swap_views = NULL; vk->swap_images = NULL;
  }
  if (vk->swapchain) { vkDestroySwapchainKHR(vk->device, vk->swapchain, NULL); vk->swapchain = VK_NULL_HANDLE; }
  vk->image_count = 0;
}

TmrVk *tmr_vk_create(const TmrVkSurfaceProvider *provider, int width, int height, char *err, size_t errlen) {
  if (!load_vulkan_library(err, errlen)) return NULL;
  TmrVk *vk = (TmrVk *)calloc(1, sizeof(TmrVk));
  if (!vk) abort();
  vk->provider = *provider;
  vk->requested_width = width > 0 ? width : 1280;
  vk->requested_height = height > 0 ? height : 720;
  PFN_vkCreateInstance create_instance = (PFN_vkCreateInstance)vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance");
  if (!create_instance) {
    snprintf(err, errlen, "Vulkan vkCreateInstance missing"); free(vk); return NULL;
  }
  const char *exts[8];
  uint32_t ext_count = 0;
  exts[ext_count++] = VK_KHR_SURFACE_EXTENSION_NAME;
  for (uint32_t i = 0; i < provider->extension_count && ext_count < 8; i++) exts[ext_count++] = provider->extensions[i];
  VkApplicationInfo app;
  memset(&app, 0, sizeof(app));
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "TMR Game";
  app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
  app.pEngineName = "TMR";
  app.engineVersion = VK_MAKE_VERSION(1, 0, 0);
  app.apiVersion = VK_API_VERSION_1_1;
  VkInstanceCreateInfo ici;
  memset(&ici, 0, sizeof(ici));
  ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ici.pApplicationInfo = &app;
  ici.enabledExtensionCount = ext_count;
  ici.ppEnabledExtensionNames = exts;
  VkResult r = create_instance(&ici, NULL, &vk->instance);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateInstance", r); free(vk); return NULL; }
  if (!load_instance_procs(vk->instance, err, errlen)) {
    vkDestroyInstance(vk->instance, NULL); free(vk); return NULL;
  }
  if (!provider->create_surface(provider->user, vk->instance, (void *)vkGetInstanceProcAddr, (void **)&vk->surface)) {
    snprintf(err, errlen, "failed to create Vulkan surface"); vkDestroyInstance(vk->instance, NULL); free(vk); return NULL;
  }
  uint32_t device_count = 0;
  vkEnumeratePhysicalDevices(vk->instance, &device_count, NULL);
  if (device_count == 0) { snprintf(err, errlen, "no Vulkan physical devices available"); tmr_vk_destroy(vk); return NULL; }
  VkPhysicalDevice *devices = (VkPhysicalDevice *)calloc(device_count, sizeof(VkPhysicalDevice));
  vkEnumeratePhysicalDevices(vk->instance, &device_count, devices);
  int chosen = -1;
  for (uint32_t d = 0; d < device_count && chosen < 0; d++) {
    uint32_t qcount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &qcount, NULL);
    VkQueueFamilyProperties *qprops = (VkQueueFamilyProperties *)calloc(qcount ? qcount : 1, sizeof(VkQueueFamilyProperties));
    vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &qcount, qprops);
    for (uint32_t q = 0; q < qcount; q++) {
      if (!(qprops[q].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
      VkBool32 present = VK_FALSE;
      vkGetPhysicalDeviceSurfaceSupportKHR(devices[d], q, vk->surface, &present);
      if (present) {
        vk->physical = devices[d];
        vk->queue_family = q;
        chosen = (int)d;
        break;
      }
    }
    free(qprops);
  }
  free(devices);
  if (chosen < 0) { snprintf(err, errlen, "no Vulkan device supports graphics + present on this surface"); tmr_vk_destroy(vk); return NULL; }
  float priority = 1.0f;
  VkDeviceQueueCreateInfo qci;
  memset(&qci, 0, sizeof(qci));
  qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qci.queueFamilyIndex = vk->queue_family;
  qci.queueCount = 1;
  qci.pQueuePriorities = &priority;
  const char *dev_exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkDeviceCreateInfo dci;
  memset(&dci, 0, sizeof(dci));
  dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  dci.queueCreateInfoCount = 1;
  dci.pQueueCreateInfos = &qci;
  dci.enabledExtensionCount = 1;
  dci.ppEnabledExtensionNames = dev_exts;
  r = vkCreateDevice(vk->physical, &dci, NULL, &vk->device);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateDevice", r); tmr_vk_destroy(vk); return NULL; }
  if (!load_device_procs(vk->device, err, errlen)) { tmr_vk_destroy(vk); return NULL; }
  vkGetDeviceQueue(vk->device, vk->queue_family, 0, &vk->queue);

  VkCommandPoolCreateInfo cpci;
  memset(&cpci, 0, sizeof(cpci));
  cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  cpci.queueFamilyIndex = vk->queue_family;
  r = vkCreateCommandPool(vk->device, &cpci, NULL, &vk->command_pool);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateCommandPool", r); tmr_vk_destroy(vk); return NULL; }
  VkCommandBufferAllocateInfo cbai;
  memset(&cbai, 0, sizeof(cbai));
  cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cbai.commandPool = vk->command_pool;
  cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cbai.commandBufferCount = 1;
  r = vkAllocateCommandBuffers(vk->device, &cbai, &vk->command_buffer);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkAllocateCommandBuffers", r); tmr_vk_destroy(vk); return NULL; }

  VkSemaphoreCreateInfo semci;
  memset(&semci, 0, sizeof(semci));
  semci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
  vkCreateSemaphore(vk->device, &semci, NULL, &vk->image_available);
  vkCreateSemaphore(vk->device, &semci, NULL, &vk->render_finished);

  VkAttachmentDescription att;
  memset(&att, 0, sizeof(att));
  att.format = VK_FORMAT_B8G8R8A8_UNORM; /* updated after swapchain format selection */
  att.samples = VK_SAMPLE_COUNT_1_BIT;
  att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

  VkDescriptorSetLayoutBinding binding;
  memset(&binding, 0, sizeof(binding));
  binding.binding = 0;
  binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  binding.descriptorCount = 1;
  binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo dsl;
  memset(&dsl, 0, sizeof(dsl));
  dsl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  dsl.bindingCount = 1;
  dsl.pBindings = &binding;
  r = vkCreateDescriptorSetLayout(vk->device, &dsl, NULL, &vk->descriptor_layout);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateDescriptorSetLayout", r); tmr_vk_destroy(vk); return NULL; }

  VkDescriptorPoolSize pool_size;
  pool_size.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  pool_size.descriptorCount = MAX_TEXTURES + 8;
  VkDescriptorPoolCreateInfo dpci;
  memset(&dpci, 0, sizeof(dpci));
  dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  dpci.maxSets = MAX_TEXTURES + 8;
  dpci.poolSizeCount = 1;
  dpci.pPoolSizes = &pool_size;
  r = vkCreateDescriptorPool(vk->device, &dpci, NULL, &vk->descriptor_pool);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateDescriptorPool", r); tmr_vk_destroy(vk); return NULL; }

  /* Need format before creating render pass: query without creating swapchain. */
  uint32_t fc = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical, vk->surface, &fc, NULL);
  VkFormat chosen_format = VK_FORMAT_B8G8R8A8_UNORM;
  if (fc > 0) {
    VkSurfaceFormatKHR *fmts = (VkSurfaceFormatKHR *)calloc(fc, sizeof(VkSurfaceFormatKHR));
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical, vk->surface, &fc, fmts);
    chosen_format = fmts[0].format;
    const VkFormat prefer[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                               VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB};
    int found = 0;
    for (size_t p = 0; p < sizeof(prefer) / sizeof(prefer[0]) && !found; p++)
      for (uint32_t i = 0; i < fc; i++) if (fmts[i].format == prefer[p]) { chosen_format = fmts[i].format; found = 1; break; }
    free(fmts);
  }
  att.format = chosen_format;

  VkAttachmentReference color_ref;
  color_ref.attachment = 0;
  color_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  VkSubpassDescription subpass;
  memset(&subpass, 0, sizeof(subpass));
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount = 1;
  subpass.pColorAttachments = &color_ref;
  VkSubpassDependency dep;
  memset(&dep, 0, sizeof(dep));
  dep.srcSubpass = VK_SUBPASS_EXTERNAL;
  dep.dstSubpass = 0;
  dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dep.srcAccessMask = 0;
  dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  VkRenderPassCreateInfo rpci;
  memset(&rpci, 0, sizeof(rpci));
  rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  rpci.attachmentCount = 1;
  rpci.pAttachments = &att;
  rpci.subpassCount = 1;
  rpci.pSubpasses = &subpass;
  rpci.dependencyCount = 1;
  rpci.pDependencies = &dep;
  r = vkCreateRenderPass(vk->device, &rpci, NULL, &vk->render_pass);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateRenderPass", r); tmr_vk_destroy(vk); return NULL; }

  if (!create_swapchain(vk, err, errlen)) { tmr_vk_destroy(vk); return NULL; }
  if (vk->format != chosen_format) {
    /* Should not happen; recreating swapchain chooses same preference. */
  }

  VkPushConstantRange pcr;
  pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
  pcr.offset = 0;
  pcr.size = 8;
  VkPipelineLayoutCreateInfo plci;
  memset(&plci, 0, sizeof(plci));
  plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  plci.setLayoutCount = 1;
  plci.pSetLayouts = &vk->descriptor_layout;
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &pcr;
  r = vkCreatePipelineLayout(vk->device, &plci, NULL, &vk->pipeline_layout);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreatePipelineLayout", r); tmr_vk_destroy(vk); return NULL; }

  VkShaderModuleCreateInfo smci;
  memset(&smci, 0, sizeof(smci));
  smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  smci.codeSize = tmr_quad_vert_spv_len;
  smci.pCode = (const uint32_t *)tmr_quad_vert_spv;
  r = vkCreateShaderModule(vk->device, &smci, NULL, &vk->vert_module);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateShaderModule(vert)", r); tmr_vk_destroy(vk); return NULL; }
  smci.codeSize = tmr_quad_frag_spv_len;
  smci.pCode = (const uint32_t *)tmr_quad_frag_spv;
  r = vkCreateShaderModule(vk->device, &smci, NULL, &vk->frag_module);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateShaderModule(frag)", r); tmr_vk_destroy(vk); return NULL; }

  VkPipelineShaderStageCreateInfo stages[2];
  memset(stages, 0, sizeof(stages));
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vk->vert_module;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = vk->frag_module;
  stages[1].pName = "main";

  VkVertexInputBindingDescription bindings[2];
  bindings[0].binding = 0;
  bindings[0].stride = 8;
  bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
  bindings[1].binding = 1;
  bindings[1].stride = INSTANCE_STRIDE;
  bindings[1].inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;
  VkVertexInputAttributeDescription attrs[5];
  memset(attrs, 0, sizeof(attrs));
  attrs[0].location = 0; attrs[0].binding = 0; attrs[0].format = VK_FORMAT_R32G32_SFLOAT; attrs[0].offset = 0;
  attrs[1].location = 1; attrs[1].binding = 1; attrs[1].format = VK_FORMAT_R32G32B32A32_SFLOAT; attrs[1].offset = 0;
  attrs[2].location = 2; attrs[2].binding = 1; attrs[2].format = VK_FORMAT_R32G32B32A32_SFLOAT; attrs[2].offset = 16;
  attrs[3].location = 3; attrs[3].binding = 1; attrs[3].format = VK_FORMAT_R32G32B32A32_SFLOAT; attrs[3].offset = 32;
  attrs[4].location = 4; attrs[4].binding = 1; attrs[4].format = VK_FORMAT_R32G32B32A32_SFLOAT; attrs[4].offset = 48;
  VkPipelineVertexInputStateCreateInfo vis;
  memset(&vis, 0, sizeof(vis));
  vis.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  vis.vertexBindingDescriptionCount = 2;
  vis.pVertexBindingDescriptions = bindings;
  vis.vertexAttributeDescriptionCount = 5;
  vis.pVertexAttributeDescriptions = attrs;
  VkPipelineInputAssemblyStateCreateInfo ias;
  memset(&ias, 0, sizeof(ias));
  ias.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ias.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vps;
  memset(&vps, 0, sizeof(vps));
  vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vps.viewportCount = 1;
  vps.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rs;
  memset(&rs, 0, sizeof(rs));
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  rs.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms;
  memset(&ms, 0, sizeof(ms));
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState cba;
  memset(&cba, 0, sizeof(cba));
  cba.blendEnable = VK_TRUE;
  cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
  cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  cba.colorBlendOp = VK_BLEND_OP_ADD;
  cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  cba.alphaBlendOp = VK_BLEND_OP_ADD;
  cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                       VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo cbs;
  memset(&cbs, 0, sizeof(cbs));
  cbs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cbs.attachmentCount = 1;
  cbs.pAttachments = &cba;
  VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dss;
  memset(&dss, 0, sizeof(dss));
  dss.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dss.dynamicStateCount = 2;
  dss.pDynamicStates = dyn_states;
  VkGraphicsPipelineCreateInfo gpci;
  memset(&gpci, 0, sizeof(gpci));
  gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  gpci.stageCount = 2;
  gpci.pStages = stages;
  gpci.pVertexInputState = &vis;
  gpci.pInputAssemblyState = &ias;
  gpci.pViewportState = &vps;
  gpci.pRasterizationState = &rs;
  gpci.pMultisampleState = &ms;
  gpci.pColorBlendState = &cbs;
  gpci.pDynamicState = &dss;
  gpci.layout = vk->pipeline_layout;
  gpci.renderPass = vk->render_pass;
  gpci.subpass = 0;
  r = vkCreateGraphicsPipelines(vk->device, VK_NULL_HANDLE, 1, &gpci, NULL, &vk->pipeline);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkCreateGraphicsPipelines", r); tmr_vk_destroy(vk); return NULL; }

  if (!create_buffer(vk, 6 * 2 * sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     &vk->quad_buffer, &vk->quad_memory, err, errlen)) { tmr_vk_destroy(vk); return NULL; }
  void *qm = NULL;
  vkMapMemory(vk->device, vk->quad_memory, 0, 6 * 2 * sizeof(float), 0, &qm);
  float corners[12] = {0,0, 1,0, 0,1, 0,1, 1,0, 1,1};
  memcpy(qm, corners, sizeof(corners));
  vkUnmapMemory(vk->device, vk->quad_memory);

  if (!create_buffer(vk, (VkDeviceSize)MAX_INSTANCES * INSTANCE_STRIDE, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     &vk->instance_buffer, &vk->instance_memory, err, errlen)) { tmr_vk_destroy(vk); return NULL; }
  void *im = NULL;
  vkMapMemory(vk->device, vk->instance_memory, 0, (VkDeviceSize)MAX_INSTANCES * INSTANCE_STRIDE, 0, &im);
  vk->instance_mapped = (float *)im;

  uint8_t white_px[4] = {255, 255, 255, 255};
  if (!upload_texture(vk, &vk->white, NULL, white_px, 1, 1, 0, err, errlen)) { tmr_vk_destroy(vk); return NULL; }
  return vk;
}

void tmr_vk_destroy(TmrVk *vk) {
  if (!vk) return;
  if (vk->device) vkDeviceWaitIdle(vk->device);
  for (int i = 0; i < vk->texture_count; i++) {
    if (vk->textures[i]) { destroy_texture(vk, vk->textures[i]); free(vk->textures[i]); }
  }
  if (vk->white.image || vk->white.view || vk->white.sampler) destroy_texture(vk, &vk->white);
  if (vk->instance_buffer) vkDestroyBuffer(vk->device, vk->instance_buffer, NULL);
  if (vk->instance_memory) vkFreeMemory(vk->device, vk->instance_memory, NULL);
  if (vk->quad_buffer) vkDestroyBuffer(vk->device, vk->quad_buffer, NULL);
  if (vk->quad_memory) vkFreeMemory(vk->device, vk->quad_memory, NULL);
  destroy_swapchain(vk);
  if (vk->pipeline) vkDestroyPipeline(vk->device, vk->pipeline, NULL);
  if (vk->vert_module) vkDestroyShaderModule(vk->device, vk->vert_module, NULL);
  if (vk->frag_module) vkDestroyShaderModule(vk->device, vk->frag_module, NULL);
  if (vk->pipeline_layout) vkDestroyPipelineLayout(vk->device, vk->pipeline_layout, NULL);
  if (vk->descriptor_pool) vkDestroyDescriptorPool(vk->device, vk->descriptor_pool, NULL);
  if (vk->descriptor_layout) vkDestroyDescriptorSetLayout(vk->device, vk->descriptor_layout, NULL);
  if (vk->render_pass) vkDestroyRenderPass(vk->device, vk->render_pass, NULL);
  if (vk->image_available) vkDestroySemaphore(vk->device, vk->image_available, NULL);
  if (vk->render_finished) vkDestroySemaphore(vk->device, vk->render_finished, NULL);
  if (vk->command_pool) vkDestroyCommandPool(vk->device, vk->command_pool, NULL);
  if (vk->device) vkDestroyDevice(vk->device, NULL);
  if (vk->surface) vkDestroySurfaceKHR(vk->instance, vk->surface, NULL);
  if (vk->instance) vkDestroyInstance(vk->instance, NULL);
  free(vk);
}

void tmr_vk_set_size(TmrVk *vk, int width, int height) {
  if (!vk || width <= 0 || height <= 0) return;
  vk->requested_width = width;
  vk->requested_height = height;
  vk->resize_pending = (width != vk->own_width || height != vk->own_height);
}
int tmr_vk_width(TmrVk *vk) { return vk ? vk->own_width : 0; }
int tmr_vk_height(TmrVk *vk) { return vk ? vk->own_height : 0; }

static VkTexture *get_texture(TmrVk *vk, const char *path, const TmrTextureResolve *resolver,
                              int *failed, char *err, size_t errlen) {
  if (!path || path[0] == '\0') return &vk->white;
  for (int i = 0; i < vk->texture_count; i++) {
    if (vk->textures[i] && vk->textures[i]->path && strcmp(vk->textures[i]->path, path) == 0) return vk->textures[i];
  }
  if (vk->texture_count >= MAX_TEXTURES) { *failed = 1; return NULL; }
  const uint8_t *rgba = NULL; int w = 0, h = 0, linear = 0;
  if (!resolver || !resolver->resolve || !resolver->resolve(resolver->user, path, &rgba, &w, &h, &linear)) {
    *failed = 1;
    return NULL;
  }
  VkTexture *t = (VkTexture *)calloc(1, sizeof(VkTexture));
  if (!upload_texture(vk, t, path, rgba, w, h, linear, err, errlen)) {
    destroy_texture(vk, t); free(t); *failed = 1; return NULL;
  }
  vk->textures[vk->texture_count++] = t;
  return t;
}

int tmr_vk_render(TmrVk *vk, const TmrQuad *quads, int quad_count, const TmrTextureResolve *resolver, char *err, size_t errlen) {
  if (!vk || !vk->device) return -1;
  if (vk->swapchain && vk->resize_pending) {
    vkDeviceWaitIdle(vk->device);
    destroy_swapchain(vk);
    vk->resize_pending = 0;
  }
  if (!vk->swapchain) {
    int c = create_swapchain(vk, err, errlen);
    if (c == 2) return 0;
    if (c == 0) return -1;
  }
  if (quad_count > MAX_INSTANCES) quad_count = MAX_INSTANCES;
  /* Build consecutive texture batches and fill instance buffer. */
  typedef struct { VkTexture *tex; int start; int count; } Batch;
  Batch batches[MAX_INSTANCES];
  int batch_count = 0;
  int written = 0;
  for (int i = 0; i < quad_count; i++) {
    const TmrQuad *q = &quads[i];
    int failed = 0;
    VkTexture *tex = get_texture(vk, q->texture, resolver, &failed, err, errlen);
    if (!tex) continue;
    float *dst = vk->instance_mapped + (size_t)written * 16;
    dst[0] = (float)q->x; dst[1] = (float)q->y; dst[2] = (float)q->w; dst[3] = (float)q->h;
    dst[4] = (float)q->u0; dst[5] = (float)q->v0; dst[6] = (float)q->u1; dst[7] = (float)q->v1;
    dst[8] = (float)q->rotation; dst[9] = (float)q->scale; dst[10] = (float)q->alpha; dst[11] = 0.0f;
    dst[12] = (float)q->r; dst[13] = (float)q->g; dst[14] = (float)q->b; dst[15] = (float)q->a;
    if (batch_count > 0 && batches[batch_count - 1].tex == tex) {
      batches[batch_count - 1].count++;
    } else {
      batches[batch_count].tex = tex;
      batches[batch_count].start = written;
      batches[batch_count].count = 1;
      batch_count++;
    }
    written++;
  }

  uint32_t image_index = 0;
  VkResult r = vkAcquireNextImageKHR(vk->device, vk->swapchain, UINT64_MAX, vk->image_available, VK_NULL_HANDLE, &image_index);
  if (r == VK_ERROR_OUT_OF_DATE_KHR) {
    vkDeviceWaitIdle(vk->device);
    destroy_swapchain(vk);
    // create_swapchain returns 2 while the window has zero size (live
    // resize/minimize); that is not an error, just skip this frame.
    if (create_swapchain(vk, err, errlen) == 0) return -1;
    return 0;
  }
  if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { vk_err(err, errlen, "vkAcquireNextImageKHR", r); return -1; }
  vk->last_image_index = (int32_t)image_index;
  vk->have_last_image = 1;
  if (vkResetCommandBuffer(vk->command_buffer, 0) != VK_SUCCESS) { snprintf(err, errlen, "vkResetCommandBuffer failed"); return -1; }
  VkCommandBufferBeginInfo cbi;
  memset(&cbi, 0, sizeof(cbi));
  cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(vk->command_buffer, &cbi);

  VkClearValue clear;
  memset(&clear, 0, sizeof(clear));
  clear.color.float32[0] = 0.0f; clear.color.float32[1] = 0.0f;
  clear.color.float32[2] = 0.0f; clear.color.float32[3] = 1.0f;
  VkRenderPassBeginInfo rpbi;
  memset(&rpbi, 0, sizeof(rpbi));
  rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  rpbi.renderPass = vk->render_pass;
  rpbi.framebuffer = vk->framebuffers[image_index];
  rpbi.renderArea.extent = vk->extent;
  rpbi.clearValueCount = 1;
  rpbi.pClearValues = &clear;
  vkCmdBeginRenderPass(vk->command_buffer, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

  if (written > 0) {
    VkViewport vp;
    vp.x = 0.0f;
    /* Vulkan NDC has +Y down while TEMF uses top-left coordinates; a
     * negative-height viewport flips Y so rects/images/text render upright. */
    vp.y = (float)vk->extent.height;
    vp.width = (float)vk->extent.width;
    vp.height = -(float)vk->extent.height;
    vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
    vkCmdSetViewport(vk->command_buffer, 0, 1, &vp);
    VkRect2D scissor;
    scissor.offset.x = 0; scissor.offset.y = 0;
    scissor.extent = vk->extent;
    vkCmdSetScissor(vk->command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(vk->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk->pipeline);
    float canvas[2] = {(float)vk->extent.width, (float)vk->extent.height};
    vkCmdPushConstants(vk->command_buffer, vk->pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(canvas), canvas);
    VkDeviceSize quad_off = 0;
    vkCmdBindVertexBuffers(vk->command_buffer, 0, 1, &vk->quad_buffer, &quad_off);
    for (int i = 0; i < batch_count; i++) {
      VkDeviceSize off = (VkDeviceSize)batches[i].start * INSTANCE_STRIDE;
      vkCmdBindVertexBuffers(vk->command_buffer, 1, 1, &vk->instance_buffer, &off);
      vkCmdBindDescriptorSets(vk->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk->pipeline_layout,
                              0, 1, &batches[i].tex->descriptor, 0, NULL);
      vkCmdDraw(vk->command_buffer, 6, (uint32_t)batches[i].count, 0, 0);
    }
  }
  vkCmdEndRenderPass(vk->command_buffer);
  r = vkEndCommandBuffer(vk->command_buffer);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkEndCommandBuffer", r); return -1; }

  VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo si;
  memset(&si, 0, sizeof(si));
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.waitSemaphoreCount = 1;
  si.pWaitSemaphores = &vk->image_available;
  si.pWaitDstStageMask = &wait_stage;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &vk->command_buffer;
  si.signalSemaphoreCount = 1;
  si.pSignalSemaphores = &vk->render_finished;
  r = vkQueueSubmit(vk->queue, 1, &si, VK_NULL_HANDLE);
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkQueueSubmit", r); return -1; }
  VkPresentInfoKHR pi;
  memset(&pi, 0, sizeof(pi));
  pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  pi.waitSemaphoreCount = 1;
  pi.pWaitSemaphores = &vk->render_finished;
  pi.swapchainCount = 1;
  pi.pSwapchains = &vk->swapchain;
  pi.pImageIndices = &image_index;
  r = vkQueuePresentKHR(vk->queue, &pi);
  vkQueueWaitIdle(vk->queue);
  if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
    vkDeviceWaitIdle(vk->device);
    destroy_swapchain(vk);
    if (create_swapchain(vk, err, errlen) == 0) return -1;
    return 0;
  }
  if (r != VK_SUCCESS) { vk_err(err, errlen, "vkQueuePresentKHR", r); return -1; }
  return 1;
}

int tmr_vk_readback(TmrVk *vk, uint8_t *rgba, int width, int height, char *err, size_t errlen) {
  if (!vk || !vk->swapchain || !vk->have_last_image) { snprintf(err, errlen, "no frame to read back"); return 0; }
  (void)width; (void)height; (void)rgba;
  /* Screenshot readback is implemented by the platform tooling when needed. */
  snprintf(err, errlen, "vk readback is not implemented in this build");
  return 0;
}

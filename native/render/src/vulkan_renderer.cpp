// Phase 0 P3 Vulkan bootstrap (Android). Direct loader, no volk/VMA
// yet (design note docs/P3_VULKAN_PROTOTYPE.md). Shaders are compiled
// to SPIR-V at build time by the NDK glslc (see CMakeLists.txt) and
// embedded as generated headers; no committed binaries.
#include "astivale/render/vulkan_renderer.hpp"

#include <android/log.h>
#include <android/native_window.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "astivale/render/camera.hpp"
#include "astivale/render/scene.hpp"
#include "instanced_frag_spv.h"
#include "instanced_vert_spv.h"

#define LOG_TAG "astivale-p3"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
// Last stage/failure, shown on the overlay. Global + mutex: written
// by the render thread, read by the UI/JNI thread.
std::mutex g_status_mu;
std::string g_status = "starting";
void set_status(const std::string& v) {
  std::lock_guard<std::mutex> lk(g_status_mu);
  g_status = v;
  __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "status: %s", v.c_str());
}
#define VK_CHECK(expr)                                            \
  do {                                                            \
    VkResult r_ = (expr);                                         \
    if (r_ != VK_SUCCESS) {                                       \
      LOGE("%s failed: %d", #expr, static_cast<int>(r_));         \
      set_status(std::string("FAIL ") + #expr + " code=" +        \
                 std::to_string(static_cast<int>(r_)));          \
      return false;                                               \
    }                                                             \
  } while (0)

namespace astivale::render {
namespace {

constexpr uint32_t kFrames = 2;
constexpr uint32_t kMaxInstances = 20000;

struct Uniform {
  float view_proj[16];
  float sun_dir[4];
};

// Shared unit box (scene.hpp, host-tested winding).
using astivale::render::BoxVertex;
using astivale::render::kUnitBox;
using astivale::render::kUnitBoxIdx;

// Orbit camera view-projection (Vulkan clip space, y flipped).
void orbit_view_proj(float t, float aspect, float out[16]) {
  const float ang = t * 0.05f;
  // Orbit framing from emulator screenshots: 2800/1700 read
  // as a flat slab (pre-skyline heights), 1500/1050 showed the
  // avenue grid, 1150/620 was too close -- foreground roofs
  // filled the frame and the skyline never read (run
  // 53136326556); 2100/1250 over the old rectangular grid
  // still read as a slab (run 53137958956). The grid is
  // square-ish now (~2.6 km at 12k); 1900/1100 still filled
  // the frame with foreground roofs (run 53139608507: city
  // corner-to-corner, skyline unreadable). 3400/1600 made the
  // city a small flat diamond on oversized ground (run
  // 53141238925; the planned 2600/950 never landed, run
  // 53142914346 screenshot identical framing). 2500/700
  // (~16 deg) was a grazing slab of roof streaks (run
  // 53144598625). 2100/1350 framed the whole 2.6 km grid:
  // buildings were 2-3 px roof flecks, no facade or skyline
  // read (run 53151335136 screenshot, skewed heights + fog).
  // 950/600 put the eye INSIDE the 2.6 km grid (half-extent
  // ~1.3 km): foreground roofs filled the frame as streaks
  // (run 53153041440). Telephoto 1700/1100 fovY 0.65 still
  // read as a roof slab filling the frame (run
  // 53154733503): at 33 deg elevation foreground rows occlude
  // streets and the grid overflows the width. Skyline
  // framing instead: far + low + narrow (eye 3200/900,
  // ~16 deg, fovY 0.5 rad). Host geometry: city width
  // 2.6 km subtends ~44 deg vs ~49 deg horizontal fov at
  // 16:9, a 360 m tower ~22% of frame height at centre
  // distance 3.3 km, foreground suburb (~10 m at ~1.9 km)
  // cannot occlude downtown. All instances still draw.
  // 3200/900 skyline framing still read as a flat diamond
  // (run 53156494223 screenshot): raise elevation to ~21 deg
  // and rely on taller/wider downtown towers (scene.hpp)
  // to silhouette above the occluding rows.
  // 2800/1100 aimed at the ground origin still read as a
  // flat slab with edge streaks (run 53161894787): the
  // roof plane fills the frame and towers never silhouette
  // against sky. Aim at downtown height instead: eye
  // 3000/850, target (0,180,0), fovY 0.55 rad. The horizon
  // rises in frame, foreground suburbs stay low in the
  // bottom third, and 450-650 m downtown towers project
  // against sky. Presentation only; screenshot decides.
  // Host projection (2027-01-01): at 3000/850 the 2.6 km
  // grid spans NDC x +-1.41, so foreground corners crop
  // and the roof plane fills the frame (run 53165533560
  // screenshot: tilted slab, horizon streaks, towers
  // merged). Pull back to 3900/1100, target y=150: grid
  // fits width, towers top near NDC y -0.35 against sky.
  // ADR 0019 slice 2: attract orbit expressed as a Camera
  // through the shared host-tested view-projection;
  // player gestures replace the timed yaw in slice 3.
  // Pitch raised 2027-01-02: grazing ~14 deg streaked on
  // emulator screenshots, steep 0.62 rad was clean, so
  // attract now uses Camera::kAttractPitch (~25 deg).
  Camera cam;
  cam.target_x = Camera::kAttractTargetX;
  cam.target_z = Camera::kAttractTargetZ;
  cam.yaw = ang;
  cam.pitch = Camera::kAttractPitch;
  cam.distance = Camera::kAttractDistance;
  camera_view_proj(cam, aspect, 150.0f, out);
}

}  // namespace

struct VulkanRenderer::Impl {
  ANativeWindow* window = nullptr;
  uint32_t instance_count = kMaxInstances;
  VkInstance instance = VK_NULL_HANDLE;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkPhysicalDevice phys = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  uint32_t queue_family = 0;
  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  VkFormat swap_format = VK_FORMAT_B8G8R8A8_UNORM;
  VkExtent2D extent{};
  std::vector<VkImage> images;
  std::vector<VkImageView> views;
  std::vector<VkFramebuffer> framebuffers;
  VkImage depth_image = VK_NULL_HANDLE;
  VkDeviceMemory depth_mem = VK_NULL_HANDLE;
  VkImageView depth_view = VK_NULL_HANDLE;
  VkFormat depth_format = VK_FORMAT_D32_SFLOAT;
  VkRenderPass render_pass = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
  VkPipelineLayout pipe_layout = VK_NULL_HANDLE;
  VkPipeline pipeline = VK_NULL_HANDLE;
  VkPipeline pipeline_nocull = VK_NULL_HANDLE;  // debug 8
  VkDescriptorPool desc_pool = VK_NULL_HANDLE;
  VkDescriptorSet desc_sets[kFrames]{};
  VkBuffer uniform_buf[kFrames]{};
  VkDeviceMemory uniform_mem[kFrames]{};
  void* uniform_ptr[kFrames]{};
  VkBuffer vertex_buf = VK_NULL_HANDLE;
  VkDeviceMemory vertex_mem = VK_NULL_HANDLE;
  VkBuffer index_buf = VK_NULL_HANDLE;
  VkDeviceMemory index_mem = VK_NULL_HANDLE;
  VkBuffer instance_buf = VK_NULL_HANDLE;
  VkDeviceMemory instance_mem = VK_NULL_HANDLE;
  void* instance_ptr = nullptr;  // persistently mapped (4c)
  std::vector<Instance> base_scene;  // decorative, no ground
  VkCommandPool cmd_pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd[kFrames]{};
  VkSemaphore img_avail[kFrames]{};
  VkSemaphore render_done[kFrames]{};
  VkFence in_flight[kFrames]{};
  uint32_t frame = 0;
  // Frame stats ring (CPU ms between draw_frame calls).
  float ring[240]{};
  uint32_t ring_pos = 0, ring_n = 0;
  std::chrono::steady_clock::time_point last_draw{};
  bool have_last = false;
  uint64_t frame_total = 0;
  // Published stats for UI thread (see FrameStats).
  std::atomic<float> pub_p50{0}, pub_p95{0}, pub_p99{0};
  std::atomic<uint32_t> pub_instances{0};
  std::atomic<uint64_t> pub_total{0};

  uint32_t find_mem(uint32_t type_bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(phys, &props);
    for (uint32_t i = 0; i < props.memoryTypeCount; ++i)
      if ((type_bits & (1u << i)) &&
          (props.memoryTypes[i].propertyFlags & want) == want)
        return i;
    return UINT32_MAX;
  }

  bool make_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                   VkBuffer& buf, VkDeviceMemory& mem, void** mapped) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_CHECK(vkCreateBuffer(device, &bi, nullptr, &buf));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, buf, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem(
        req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX) return false;
    VK_CHECK(vkAllocateMemory(device, &ai, nullptr, &mem));
    VK_CHECK(vkBindBufferMemory(device, buf, mem, 0));
    if (mapped) VK_CHECK(vkMapMemory(device, mem, 0, size, 0, mapped));
    return true;
  }

  bool upload_buffer(const void* data, VkDeviceSize size,
                     VkBufferUsageFlags usage, VkBuffer& buf,
                     VkDeviceMemory& mem) {
    void* p = nullptr;
    if (!make_buffer(size, usage, buf, mem, &p)) return false;
    std::memcpy(p, data, static_cast<size_t>(size));
    vkUnmapMemory(device, mem);
    return true;
  }

  void destroy_swapchain_resources() {
    for (VkFramebuffer fb : framebuffers) vkDestroyFramebuffer(device, fb, nullptr);
    framebuffers.clear();
    for (VkImageView v : views) vkDestroyImageView(device, v, nullptr);
    views.clear();
    if (depth_view) vkDestroyImageView(device, depth_view, nullptr);
    if (depth_image) vkDestroyImage(device, depth_image, nullptr);
    if (depth_mem) vkFreeMemory(device, depth_mem, nullptr);
    depth_view = VK_NULL_HANDLE;
    depth_image = VK_NULL_HANDLE;
    depth_mem = VK_NULL_HANDLE;
    if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
    swapchain = VK_NULL_HANDLE;
  }

  bool create_swapchain_resources() {
    VkSurfaceCapabilitiesKHR caps;
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps));
    extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
      extent.width = static_cast<uint32_t>(ANativeWindow_getWidth(window));
      extent.height = static_cast<uint32_t>(ANativeWindow_getHeight(window));
    }
    extent.width = std::clamp(extent.width, caps.minImageExtent.width,
                              caps.maxImageExtent.width);
    extent.height = std::clamp(extent.height, caps.minImageExtent.height,
                               caps.maxImageExtent.height);
    uint32_t fmt_n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmt_n, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmt_n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmt_n, fmts.data());
    if (fmts.empty()) { set_status("FAIL no surface formats"); return false; }
    VkSurfaceFormatKHR chosen = fmts[0];
    for (auto f : fmts)
      if (f.format == VK_FORMAT_B8G8R8A8_SRGB ||
          f.format == VK_FORMAT_R8G8B8A8_SRGB) {
        chosen = f;
        break;
      }
    swap_format = chosen.format;
    uint32_t img_n = caps.minImageCount + 1;
    if (caps.maxImageCount && img_n > caps.maxImageCount)
      img_n = caps.maxImageCount;
    VkSwapchainCreateInfoKHR si{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    si.surface = surface;
    si.minImageCount = img_n;
    si.imageFormat = chosen.format;
    si.imageColorSpace = chosen.colorSpace;
    si.imageExtent = extent;
    si.imageArrayLayers = 1;
    if (!(caps.supportedUsageFlags &
          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
      set_status("FAIL surface lacks color-attachment usage");
      return false;
    }
    si.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    si.preTransform = caps.currentTransform;
    // Pick a supported composite alpha (some Mali drivers do not
    // offer OPAQUE); prefer OPAQUE, else first supported bit.
    si.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & si.compositeAlpha)) {
      for (VkCompositeAlphaFlagBitsKHR bit :
           {VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR})
        if (caps.supportedCompositeAlpha & bit) {
          si.compositeAlpha = bit;
          break;
        }
    }
    // FIFO for thermal honesty, but only if the surface offers it.
    si.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    {
      uint32_t pm_n = 0;
      vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pm_n,
                                                nullptr);
      std::vector<VkPresentModeKHR> modes(pm_n);
      vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pm_n,
                                                modes.data());
      bool fifo = false;
      for (auto mode : modes) fifo |= (mode == VK_PRESENT_MODE_FIFO_KHR);
      if (!fifo && !modes.empty()) si.presentMode = modes[0];
      if (modes.empty()) { set_status("FAIL no present modes"); return false; }
    }
    si.clipped = VK_TRUE;
    VK_CHECK(vkCreateSwapchainKHR(device, &si, nullptr, &swapchain));
    uint32_t n = 0;
    vkGetSwapchainImagesKHR(device, swapchain, &n, nullptr);
    images.resize(n);
    vkGetSwapchainImagesKHR(device, swapchain, &n, images.data());
    views.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
      VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
      vi.image = images[i];
      vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
      vi.format = swap_format;
      vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      VK_CHECK(vkCreateImageView(device, &vi, nullptr, &views[i]));
    }
    // Depth image (device-local).
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = depth_format;
    ii.extent = {extent.width, extent.height, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(device, &ii, nullptr, &depth_image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, depth_image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex =
        find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX)
      ai.memoryTypeIndex = find_mem(req.memoryTypeBits, 0);
    VK_CHECK(vkAllocateMemory(device, &ai, nullptr, &depth_mem));
    VK_CHECK(vkBindImageMemory(device, depth_image, depth_mem, 0));
    VkImageViewCreateInfo dvi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    dvi.image = depth_image;
    dvi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    dvi.format = depth_format;
    dvi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    if (depth_format == VK_FORMAT_D24_UNORM_S8_UINT ||
        depth_format == VK_FORMAT_D32_SFLOAT_S8_UINT)
      dvi.subresourceRange.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    VK_CHECK(vkCreateImageView(device, &dvi, nullptr, &depth_view));
    framebuffers.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
      VkImageView atts[2] = {views[i], depth_view};
      VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
      fi.renderPass = render_pass;
      fi.attachmentCount = 2;
      fi.pAttachments = atts;
      fi.width = extent.width;
      fi.height = extent.height;
      fi.layers = 1;
      VK_CHECK(vkCreateFramebuffer(device, &fi, nullptr, &framebuffers[i]));
    }
    LOGI("swapchain %ux%u images=%u instances=%u", extent.width,
         extent.height, n, instance_count);
    return true;
  }

  bool create_pipeline() {
    auto make_shader = [&](const uint32_t* code, size_t bytes,
                           VkShaderModule& mod) {
      VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
      mi.codeSize = bytes;
      mi.pCode = code;
      return vkCreateShaderModule(device, &mi, nullptr, &mod) == VK_SUCCESS;
    };
    VkShaderModule vert = VK_NULL_HANDLE, frag = VK_NULL_HANDLE;
    if (!make_shader(kInstancedVertSpv, sizeof(kInstancedVertSpv), vert) ||
        !make_shader(kInstancedFragSpv, sizeof(kInstancedFragSpv), frag))
      return false;
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";
    VkVertexInputBindingDescription binds[2]{};
    binds[0] = {0, sizeof(BoxVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    binds[1] = {1, sizeof(Instance), VK_VERTEX_INPUT_RATE_INSTANCE};
    VkVertexInputAttributeDescription attrs[5]{};
    attrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
    attrs[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12};
    attrs[2] = {2, 1, VK_FORMAT_R32G32B32_SFLOAT, 0};
    attrs[3] = {3, 1, VK_FORMAT_R32G32B32_SFLOAT, 12};
    attrs[4] = {4, 1, VK_FORMAT_R32_UINT, 24};
    VkPipelineVertexInputStateCreateInfo vin{
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 2;
    vin.pVertexBindingDescriptions = binds;
    vin.vertexAttributeDescriptionCount = 5;
    vin.pVertexAttributeDescriptions = attrs;
    VkPipelineInputAssemblyStateCreateInfo ia{
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_BACK_BIT;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT,
                             VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyns{
        VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyns.dynamicStateCount = 2;
    dyns.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo pi{
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.stageCount = 2;
    pi.pStages = stages;
    pi.pVertexInputState = &vin;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dyns;
    pi.layout = pipe_layout;
    pi.renderPass = render_pass;
    pi.subpass = 0;
    VkResult r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pi,
                                           nullptr, &pipeline);
    if (r == VK_SUCCESS) {  // streak isolation variant
      rs.cullMode = VK_CULL_MODE_NONE;
      r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1,
                                    &pi, nullptr,
                                    &pipeline_nocull);
    }
    vkDestroyShaderModule(device, vert, nullptr);
    vkDestroyShaderModule(device, frag, nullptr);
    if (r != VK_SUCCESS) {
      LOGE("pipeline failed: %d", static_cast<int>(r));
      return false;
    }
    return true;
  }

  void log_stats() {
    if (ring_n == 0) return;
    std::vector<float> s(ring, ring + ring_n);
    std::sort(s.begin(), s.end());
    auto pct = [&](float q) {
      return s[std::min<size_t>(s.size() - 1,
                                static_cast<size_t>(q * s.size()))];
    };
    pub_p50.store(pct(0.50f));
    pub_p95.store(pct(0.95f));
    pub_p99.store(pct(0.99f));
    pub_instances.store(instance_count);
    pub_total.store(frame_total);
    LOGI("frame ms p50=%.2f p95=%.2f p99=%.2f instances=%u total=%llu",
         pct(0.50f), pct(0.95f), pct(0.99f), instance_count,
         static_cast<unsigned long long>(frame_total));
  }
};

VulkanRenderer::VulkanRenderer() : impl_(std::make_unique<Impl>()) {}
VulkanRenderer::~VulkanRenderer() { shutdown(); }

bool VulkanRenderer::init(ANativeWindow* window, uint32_t instance_count) {
  Impl& m = *impl_;
  m.window = window;
  m.instance_count = std::clamp(instance_count, 1u, kMaxInstances);
  set_status("init: creating Vulkan instance");
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "Astivale P3";
  // Request at most what the loader supports (older Mali drivers
  // may only expose 1.0; asking for 1.1 then fails instance create).
  uint32_t loader_api = VK_API_VERSION_1_0;
  vkEnumerateInstanceVersion(&loader_api);
  app.apiVersion = std::min<uint32_t>(loader_api, VK_API_VERSION_1_1);
  LOGI("loader api=%u.%u requesting %u.%u",
       VK_VERSION_MAJOR(loader_api), VK_VERSION_MINOR(loader_api),
       VK_VERSION_MAJOR(app.apiVersion), VK_VERSION_MINOR(app.apiVersion));
  const char* exts[] = {VK_KHR_SURFACE_EXTENSION_NAME,
                        VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
  VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ici.pApplicationInfo = &app;
  ici.enabledExtensionCount = 2;
  ici.ppEnabledExtensionNames = exts;
  VK_CHECK(vkCreateInstance(&ici, nullptr, &m.instance));
  VkAndroidSurfaceCreateInfoKHR sci{
      VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
  sci.window = window;
  VK_CHECK(vkCreateAndroidSurfaceKHR(m.instance, &sci, nullptr, &m.surface));
  uint32_t dev_n = 0;
  vkEnumeratePhysicalDevices(m.instance, &dev_n, nullptr);
  if (dev_n == 0) { set_status("FAIL no Vulkan physical device"); return false; }
  std::vector<VkPhysicalDevice> devs(dev_n);
  vkEnumeratePhysicalDevices(m.instance, &dev_n, devs.data());
  for (VkPhysicalDevice d : devs) {
    uint32_t qn = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> qs(qn);
    vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, qs.data());
    for (uint32_t i = 0; i < qn; ++i) {
      VkBool32 present = VK_FALSE;
      vkGetPhysicalDeviceSurfaceSupportKHR(d, i, m.surface, &present);
      if ((qs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
        m.phys = d;
        m.queue_family = i;
        break;
      }
    }
    if (m.phys) break;
  }
  if (!m.phys) { set_status("FAIL no graphics+present queue"); return false; }
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(m.phys, &props);
  LOGI("device %s api=%u.%u", props.deviceName,
       VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion));
  // Depth format: D32 preferred, D24 fallback.
  for (VkFormat f : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT}) {
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(m.phys, f, &fp);
    if (fp.optimalTilingFeatures &
        VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
      m.depth_format = f;
      break;
    }
  }
  float prio = 1.0f;
  VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  qci.queueFamilyIndex = m.queue_family;
  qci.queueCount = 1;
  qci.pQueuePriorities = &prio;
  const char* dev_exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  dci.queueCreateInfoCount = 1;
  dci.pQueueCreateInfos = &qci;
  dci.enabledExtensionCount = 1;
  dci.ppEnabledExtensionNames = dev_exts;
  VK_CHECK(vkCreateDevice(m.phys, &dci, nullptr, &m.device));
  vkGetDeviceQueue(m.device, m.queue_family, 0, &m.queue);

  // Render pass first (framebuffers/pipeline depend on it). Format is
  // re-read in create_swapchain_resources; query it here too so the
  // render pass matches before the first swapchain exists.
  {
    uint32_t fmt_n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m.phys, m.surface, &fmt_n, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmt_n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m.phys, m.surface, &fmt_n,
                                         fmts.data());
    if (fmts.empty()) { set_status("FAIL no surface formats"); return false; }
    m.swap_format = fmts[0].format;
    for (auto f : fmts)
      if (f.format == VK_FORMAT_B8G8R8A8_SRGB ||
          f.format == VK_FORMAT_R8G8B8A8_SRGB) {
        m.swap_format = f.format;
        break;
      }
  }
  VkAttachmentDescription atts[2]{};
  atts[0].format = m.swap_format;
  atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
  atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  atts[0].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  atts[1].format = m.depth_format;
  atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
  atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  VkAttachmentReference color_ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkAttachmentReference depth_ref{
      1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub{};
  sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  sub.colorAttachmentCount = 1;
  sub.pColorAttachments = &color_ref;
  sub.pDepthStencilAttachment = &depth_ref;
  VkSubpassDependency dep{};
  dep.srcSubpass = VK_SUBPASS_EXTERNAL;
  dep.dstSubpass = 0;
  dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
  dep.dstStageMask = dep.srcStageMask;
  dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  VkRenderPassCreateInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  rpi.attachmentCount = 2;
  rpi.pAttachments = atts;
  rpi.subpassCount = 1;
  rpi.pSubpasses = &sub;
  rpi.dependencyCount = 1;
  rpi.pDependencies = &dep;
  VK_CHECK(vkCreateRenderPass(m.device, &rpi, nullptr, &m.render_pass));

  VkDescriptorSetLayoutBinding bind{};
  bind.binding = 0;
  bind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  bind.descriptorCount = 1;
  bind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo dsl{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  dsl.bindingCount = 1;
  dsl.pBindings = &bind;
  VK_CHECK(
      vkCreateDescriptorSetLayout(m.device, &dsl, nullptr, &m.set_layout));
  VkPipelineLayoutCreateInfo pli{
      VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pli.setLayoutCount = 1;
  pli.pSetLayouts = &m.set_layout;
  VK_CHECK(vkCreatePipelineLayout(m.device, &pli, nullptr, &m.pipe_layout));
  if (!m.create_pipeline()) return false;
  if (!m.create_swapchain_resources()) return false;

  VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFrames};
  VkDescriptorPoolCreateInfo dpi{
      VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  dpi.maxSets = kFrames;
  dpi.poolSizeCount = 1;
  dpi.pPoolSizes = &pool_size;
  VK_CHECK(vkCreateDescriptorPool(m.device, &dpi, nullptr, &m.desc_pool));
  VkDescriptorSetLayout layouts[kFrames] = {m.set_layout, m.set_layout};
  VkDescriptorSetAllocateInfo dsai{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  dsai.descriptorPool = m.desc_pool;
  dsai.descriptorSetCount = kFrames;
  dsai.pSetLayouts = layouts;
  VK_CHECK(vkAllocateDescriptorSets(m.device, &dsai, m.desc_sets));
  for (uint32_t i = 0; i < kFrames; ++i) {
    if (!m.make_buffer(sizeof(Uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                       m.uniform_buf[i], m.uniform_mem[i],
                       &m.uniform_ptr[i]))
      return false;
    VkDescriptorBufferInfo dbi{m.uniform_buf[i], 0, sizeof(Uniform)};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = m.desc_sets[i];
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w.pBufferInfo = &dbi;
    vkUpdateDescriptorSets(m.device, 1, &w, 0, nullptr);
  }
  if (!m.upload_buffer(kUnitBox, sizeof(kUnitBox), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                       m.vertex_buf, m.vertex_mem))
    return false;
  if (!m.upload_buffer(kUnitBoxIdx, sizeof(kUnitBoxIdx),
                       VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m.index_buf,
                       m.index_mem))
    return false;
  m.base_scene = make_city_scene(m.instance_count, 42, district_ids_);
  base_dirty_ = false;
  std::vector<Instance> scene =
      overlay_placement(m.base_scene, placement_);
  // Ground slab appended as one extra instance (drawn first).
  Instance ground{};
  ground.pos[0] = -1425.0f; ground.pos[1] = -1.0f; ground.pos[2] = -1425.0f;
  ground.scale[0] = 2850.0f; ground.scale[1] = 1.0f; ground.scale[2] = 2850.0f;
  ground.seed = 7;
  scene.push_back(ground);
  LOGI("scene checksum=%016llx placement=%zu",
       static_cast<unsigned long long>(scene_checksum(scene)),
       placement_.size());
  // Persistently mapped so slice 4c placement updates rewrite
  // the decorative part in place (host-coherent memory).
  if (!m.make_buffer(scene.size() * sizeof(Instance),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                     m.instance_buf, m.instance_mem,
                     &m.instance_ptr))
    return false;
  std::memcpy(m.instance_ptr, scene.data(),
              scene.size() * sizeof(Instance));
  placement_dirty_ = false;

  VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  cpi.queueFamilyIndex = m.queue_family;
  VK_CHECK(vkCreateCommandPool(m.device, &cpi, nullptr, &m.cmd_pool));
  VkCommandBufferAllocateInfo cbai{
      VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  cbai.commandPool = m.cmd_pool;
  cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cbai.commandBufferCount = kFrames;
  VK_CHECK(vkAllocateCommandBuffers(m.device, &cbai, m.cmd));
  VkSemaphoreCreateInfo sei{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  VkFenceCreateInfo fei{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  fei.flags = VK_FENCE_CREATE_SIGNALED_BIT;
  for (uint32_t i = 0; i < kFrames; ++i) {
    VK_CHECK(vkCreateSemaphore(m.device, &sei, nullptr, &m.img_avail[i]));
    VK_CHECK(vkCreateSemaphore(m.device, &sei, nullptr, &m.render_done[i]));
    VK_CHECK(vkCreateFence(m.device, &fei, nullptr, &m.in_flight[i]));
  }
  ready_ = true;
  set_status("ready: rendering");
  LOGI("P3 renderer ready");
  return true;
}

bool VulkanRenderer::draw_frame(float time_sec,
                                const Camera* player_cam) {
  if (!ready_) return false;
  Impl& m = *impl_;
  auto now = std::chrono::steady_clock::now();
  if (m.have_last) {
    float ms =
        std::chrono::duration<float, std::milli>(now - m.last_draw).count();
    m.ring[m.ring_pos] = ms;
    m.ring_pos = (m.ring_pos + 1) % 240;
    if (m.ring_n < 240) ++m.ring_n;
  }
  m.last_draw = now;
  m.have_last = true;
  if (++m.frame_total % 60 == 0) m.log_stats();

  if (placement_dirty_ && m.instance_ptr != nullptr) {
    // Rare (player placement / construction completion):
    // wait idle, rewrite decorative instances with the
    // placement overlay, ground slot at the tail untouched.
    placement_dirty_ = false;
    if (base_dirty_) {
      base_dirty_ = false;
      m.base_scene =
          make_city_scene(m.instance_count, 42, district_ids_);
      LOGI("base scene regenerated districts=%zu",
           district_ids_.size());
    }
    vkDeviceWaitIdle(m.device);
    std::vector<Instance> scene =
        overlay_placement(m.base_scene, placement_);
    std::memcpy(m.instance_ptr, scene.data(),
                scene.size() * sizeof(Instance));
    LOGI("placement scene applied instances=%zu",
         placement_.size());
  }
  if (resize_pending_) {
    resize_pending_ = false;
    vkDeviceWaitIdle(m.device);
    m.destroy_swapchain_resources();
    if (!m.create_swapchain_resources()) return false;
  }
  uint32_t f = m.frame;
  vkWaitForFences(m.device, 1, &m.in_flight[f], VK_TRUE, UINT64_MAX);
  uint32_t img = 0;
  VkResult acq = vkAcquireNextImageKHR(m.device, m.swapchain, UINT64_MAX,
                                       m.img_avail[f], VK_NULL_HANDLE, &img);
  if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
    resize_pending_ = true;
    return true;
  }
  if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
    LOGE("acquire failed: %d", static_cast<int>(acq));
    set_status("FAIL acquire code=" + std::to_string(static_cast<int>(acq)));
    return false;
  }
  if (img >= m.framebuffers.size()) {
    set_status("FAIL swapchain image index out of range");
    return false;
  }
  vkResetFences(m.device, 1, &m.in_flight[f]);

  Uniform u{};
  float aspect = m.extent.height
                     ? static_cast<float>(m.extent.width) / m.extent.height
                     : 1.0f;
  if (debug_draw_mode_ == 3) {
    Camera steep;  // pitch 0.62, distance 2600 defaults
    steep.yaw = time_sec * 0.05f;
    camera_view_proj(steep, aspect, 150.0f, u.view_proj);
  } else if (debug_draw_mode_ == 4 ||
             debug_draw_mode_ == 5 ||
             debug_draw_mode_ == 6 ||
             debug_draw_mode_ == 7 ||
             debug_draw_mode_ == 8 ||
             debug_draw_mode_ == 9) {
    Camera fixed;  // reproducible attract framing
    fixed.target_x = Camera::kAttractTargetX;
    fixed.target_z = Camera::kAttractTargetZ;
    fixed.yaw = 0.6f;
    fixed.pitch = Camera::kAttractPitch;
    fixed.distance = Camera::kAttractDistance;
    camera_view_proj(fixed, aspect, 150.0f, u.view_proj);
  } else if (player_cam != nullptr)
    camera_view_proj(*player_cam, aspect, 150.0f, u.view_proj);
  else
    orbit_view_proj(time_sec, aspect, u.view_proj);
  u.sun_dir[0] = 0.4f; u.sun_dir[1] = 0.8f; u.sun_dir[2] = 0.3f;
  std::memcpy(m.uniform_ptr[f], &u, sizeof(u));

  VkCommandBuffer cmd = m.cmd[f];
  vkResetCommandBuffer(cmd, 0);
  VkCommandBufferBeginInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  vkBeginCommandBuffer(cmd, &cbi);
  VkClearValue clears[2]{};
  clears[0].color = {{0.45f, 0.62f, 0.78f, 1.0f}};
  clears[1].depthStencil = {1.0f, 0};
  VkRenderPassBeginInfo rpbi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  rpbi.renderPass = m.render_pass;
  rpbi.framebuffer = m.framebuffers[img];
  rpbi.renderArea = {{0, 0}, m.extent};
  rpbi.clearValueCount = 2;
  rpbi.pClearValues = clears;
  vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    debug_draw_mode_ == 8 &&
                            m.pipeline_nocull != VK_NULL_HANDLE
                        ? m.pipeline_nocull
                        : m.pipeline);
  VkViewport vp{0, 0, static_cast<float>(m.extent.width),
                static_cast<float>(m.extent.height), 0, 1};
  VkRect2D sc{{0, 0}, m.extent};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &sc);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.pipe_layout,
                          0, 1, &m.desc_sets[f], 0, nullptr);
  VkBuffer bufs[2] = {m.vertex_buf, m.instance_buf};
  VkDeviceSize offs[2] = {0, 0};
  vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
  vkCmdBindIndexBuffer(cmd, m.index_buf, 0, VK_INDEX_TYPE_UINT16);
  // Mode 5: fixed-yaw instances only (streak isolation:
  // same framing as mode 4, ground slab skipped; still
  // streaked, so the instance draw itself). Mode 6:
  // same, but only the first half of the instances --
  // if the left-edge streaks vanish they come from the
  // second half (placement/preview tail), if they stay
  // they are in the base city instances or the pipeline.
  // Mode 6 still streaked (53216952492) => base city or
  // pipeline. Mode 7: only 100 mid-city instances, same
  // framing -- streaked => per-instance geometry/pipeline,
  // clean boxes => density/aliasing presentation. Mode 7
  // streaked (53219301236); mode 8 = mode 7 + cull-off
  // pipeline: clean => winding/cull, streaked => vertex
  // data/transform. Mode 8 streaked (53222517982) =>
  // not culling. Mode 9: exactly one mid-city instance;
  // a stretched bar => per-instance transform/scale,
  // a clean box => overlap/presentation.
  if (debug_draw_mode_ != 2 && debug_draw_mode_ != 5 &&
      debug_draw_mode_ != 6 && debug_draw_mode_ != 7 &&
      debug_draw_mode_ != 8 && debug_draw_mode_ != 9)
    vkCmdDrawIndexed(cmd, 36, 1, 0, 0, m.instance_count);
  if (debug_draw_mode_ != 1) {
    const uint32_t draw_count =
        debug_draw_mode_ == 6 ? m.instance_count / 2
        : debug_draw_mode_ == 9 ? 1u
        : (debug_draw_mode_ == 7 || debug_draw_mode_ == 8)
              ? 100u
                                : m.instance_count;
    const uint32_t first_instance =
        (debug_draw_mode_ == 7 || debug_draw_mode_ == 8 ||
         debug_draw_mode_ == 9)
            ? m.instance_count / 2
            : 0u;
    vkCmdDrawIndexed(cmd, 36, draw_count, 0, 0,
                     first_instance);
  }
  vkCmdEndRenderPass(cmd);
  vkEndCommandBuffer(cmd);

  VkPipelineStageFlags wait_stage =
      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.waitSemaphoreCount = 1;
  submit.pWaitSemaphores = &m.img_avail[f];
  submit.pWaitDstStageMask = &wait_stage;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &cmd;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &m.render_done[f];
  VK_CHECK(vkQueueSubmit(m.queue, 1, &submit, m.in_flight[f]));
  VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &m.render_done[f];
  present.swapchainCount = 1;
  present.pSwapchains = &m.swapchain;
  present.pImageIndices = &img;
  VkResult pres = vkQueuePresentKHR(m.queue, &present);
  if (pres == VK_ERROR_OUT_OF_DATE_KHR || pres == VK_SUBOPTIMAL_KHR)
    resize_pending_ = true;
  else if (pres != VK_SUCCESS) {
    LOGE("present failed: %d", static_cast<int>(pres));
    set_status("FAIL present code=" + std::to_string(static_cast<int>(pres)));
    return false;
  }
  m.frame = (f + 1) % kFrames;
  return true;
}

void VulkanRenderer::shutdown() {
  if (!impl_) {
    ready_ = false;
    return;
  }
  Impl& m = *impl_;
  if (m.device) vkDeviceWaitIdle(m.device);
  m.destroy_swapchain_resources();
  for (uint32_t i = 0; i < kFrames; ++i) {
    if (m.img_avail[i]) vkDestroySemaphore(m.device, m.img_avail[i], nullptr);
    if (m.render_done[i])
      vkDestroySemaphore(m.device, m.render_done[i], nullptr);
    if (m.in_flight[i]) vkDestroyFence(m.device, m.in_flight[i], nullptr);
    if (m.uniform_buf[i]) vkDestroyBuffer(m.device, m.uniform_buf[i], nullptr);
    if (m.uniform_mem[i]) vkFreeMemory(m.device, m.uniform_mem[i], nullptr);
  }
  if (m.cmd_pool) vkDestroyCommandPool(m.device, m.cmd_pool, nullptr);
  auto drop = [&](VkBuffer b, VkDeviceMemory mem) {
    if (b) vkDestroyBuffer(m.device, b, nullptr);
    if (mem) vkFreeMemory(m.device, mem, nullptr);
  };
  drop(m.vertex_buf, m.vertex_mem);
  drop(m.index_buf, m.index_mem);
  if (m.instance_ptr != nullptr && m.device)
    vkUnmapMemory(m.device, m.instance_mem);
  m.instance_ptr = nullptr;
  drop(m.instance_buf, m.instance_mem);
  if (m.desc_pool) vkDestroyDescriptorPool(m.device, m.desc_pool, nullptr);
  if (m.pipeline) vkDestroyPipeline(m.device, m.pipeline, nullptr);
  if (m.pipeline_nocull)
    vkDestroyPipeline(m.device, m.pipeline_nocull, nullptr);
  if (m.pipe_layout)
    vkDestroyPipelineLayout(m.device, m.pipe_layout, nullptr);
  if (m.set_layout)
    vkDestroyDescriptorSetLayout(m.device, m.set_layout, nullptr);
  if (m.render_pass) vkDestroyRenderPass(m.device, m.render_pass, nullptr);
  if (m.device) vkDestroyDevice(m.device, nullptr);
  if (m.surface) vkDestroySurfaceKHR(m.instance, m.surface, nullptr);
  if (m.instance) vkDestroyInstance(m.instance, nullptr);
  impl_ = std::make_unique<Impl>();
  ready_ = false;
}

FrameStats VulkanRenderer::frame_stats() const {
  FrameStats f;
  f.p50_ms = impl_->pub_p50.load();
  f.p95_ms = impl_->pub_p95.load();
  f.p99_ms = impl_->pub_p99.load();
  f.instances = impl_->pub_instances.load();
  f.total_frames = impl_->pub_total.load();
  {
    std::lock_guard<std::mutex> lk(g_status_mu);
    std::snprintf(f.status.data(), f.status.size(), "%s",
                  g_status.c_str());
  }
  return f;
}

}  // namespace astivale::render

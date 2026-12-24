/*
 * Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 *
 * Translucent wide-line regression test for vortexpipe.
 *
 * The expanded line has two end-cap quads over a recessed body quad. On a
 * single-sample target the overlap band must shade once: a second body shade
 * would raise the red channel from about 127 to about 191.
 */

#include <vulkan/vulkan.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH   72u
#define HEIGHT  16u
#define STRIP_W 16u
#define BYTES   ((VkDeviceSize)WIDTH * HEIGHT * 4)
#define FORMAT  VK_FORMAT_R8G8B8A8_UNORM
#define LINE_WIDTH 6.0f

#define CHECK(x) do {                                               \
   VkResult _r = (x);                                              \
   if (_r != VK_SUCCESS) {                                         \
      fprintf(stderr, "FAILED: %s -> VkResult %d\n", #x, (int)_r); \
      return 0;                                                    \
   }                                                               \
} while (0)

#define VK_CHECK(x) do {                                            \
   VkResult _r = (x);                                              \
   if (_r != VK_SUCCESS) {                                         \
      fprintf(stderr, "FAILED: %s -> VkResult %d\n", #x, (int)_r); \
      return 1;                                                    \
   }                                                               \
} while (0)

struct vk_state {
   VkDevice dev;
   VkQueue queue;
   uint32_t qf;
   VkPhysicalDeviceMemoryProperties mp;
};

static uint32_t *
read_spirv(const char *path, size_t *out_size)
{
   FILE *f = fopen(path, "rb");
   if (!f) {
      fprintf(stderr, "FAILED: cannot open %s\n", path);
      return NULL;
   }
   fseek(f, 0, SEEK_END);
   long sz = ftell(f);
   fseek(f, 0, SEEK_SET);
   uint32_t *buf = malloc((size_t)sz);
   if (buf && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
      free(buf);
      buf = NULL;
   }
   fclose(f);
   if (buf)
      *out_size = (size_t)sz;
   return buf;
}

static VkShaderModule
load_module(VkDevice dev, const char *path)
{
   size_t sz = 0;
   uint32_t *spv = read_spirv(path, &sz);
   if (!spv)
      return VK_NULL_HANDLE;
   VkShaderModuleCreateInfo smci = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sz, .pCode = spv,
   };
   VkShaderModule sm = VK_NULL_HANDLE;
   if (vkCreateShaderModule(dev, &smci, NULL, &sm) != VK_SUCCESS)
      sm = VK_NULL_HANDLE;
   free(spv);
   return sm;
}

static uint32_t
find_mem(const VkPhysicalDeviceMemoryProperties *mp, uint32_t bits,
         VkMemoryPropertyFlags want)
{
   for (uint32_t i = 0; i < mp->memoryTypeCount; i++)
      if ((bits & (1u << i)) &&
          (mp->memoryTypes[i].propertyFlags & want) == want)
         return i;
   return UINT32_MAX;
}

static int
create_image(struct vk_state *v, VkImage *img, VkDeviceMemory *mem,
             VkImageView *view)
{
   VkImageCreateInfo imci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D, .format = FORMAT,
      .extent = { WIDTH, HEIGHT, 1 }, .mipLevels = 1, .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
               VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   CHECK(vkCreateImage(v->dev, &imci, NULL, img));

   VkMemoryRequirements mr;
   vkGetImageMemoryRequirements(v->dev, *img, &mr);
   uint32_t mt = find_mem(&v->mp, mr.memoryTypeBits, 0);
   if (mt == UINT32_MAX) {
      fprintf(stderr, "FAILED: no image memory\n");
      return 0;
   }
   VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mr.size, .memoryTypeIndex = mt,
   };
   CHECK(vkAllocateMemory(v->dev, &mai, NULL, mem));
   CHECK(vkBindImageMemory(v->dev, *img, *mem, 0));

   VkImageViewCreateInfo ivci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = *img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = FORMAT,
      .subresourceRange = {
         .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
         .levelCount = 1, .layerCount = 1,
      },
   };
   CHECK(vkCreateImageView(v->dev, &ivci, NULL, view));
   return 1;
}

static int
create_pipeline(struct vk_state *v, VkRenderPass rp, VkShaderModule vs,
                VkShaderModule fs, VkPipelineLayout *layout_out,
                VkPipeline *pipe_out)
{
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
   };
   CHECK(vkCreatePipelineLayout(v->dev, &plci, NULL, layout_out));

   VkPipelineShaderStageCreateInfo stages[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main" },
   };
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
   };
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
   };
   VkViewport vp = { 0, 0, (float)WIDTH, (float)HEIGHT, 0.0f, 1.0f };
   VkRect2D sc = { { 0, 0 }, { WIDTH, HEIGHT } };
   VkPipelineViewportStateCreateInfo vps = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .pViewports = &vp,
      .scissorCount = 1, .pScissors = &sc,
   };
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
      .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
      .lineWidth = LINE_WIDTH,
   };
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
      .sampleShadingEnable = VK_FALSE,
   };
   VkPipelineColorBlendAttachmentState cba = {
      .blendEnable = VK_TRUE,
      .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
      .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
      .colorBlendOp = VK_BLEND_OP_ADD,
      .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
      .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
      .alphaBlendOp = VK_BLEND_OP_ADD,
      .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
   };
   VkPipelineColorBlendStateCreateInfo cb = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &cba,
   };
   VkGraphicsPipelineCreateInfo gpci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2, .pStages = stages,
      .pVertexInputState = &vi, .pInputAssemblyState = &ia,
      .pViewportState = &vps, .pRasterizationState = &rs,
      .pMultisampleState = &ms, .pColorBlendState = &cb,
      .layout = *layout_out, .renderPass = rp, .subpass = 0,
   };
   CHECK(vkCreateGraphicsPipelines(v->dev, VK_NULL_HANDLE, 1, &gpci, NULL,
                                   pipe_out));
   return 1;
}

static int
draw_and_read(struct vk_state *v, VkImage target, VkRenderPass rp,
              VkFramebuffer fb, VkPipeline pipe, uint8_t *out)
{
   VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = BYTES, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
   };
   VkBuffer rb;
   CHECK(vkCreateBuffer(v->dev, &bci, NULL, &rb));

   VkMemoryRequirements bmr;
   vkGetBufferMemoryRequirements(v->dev, rb, &bmr);
   uint32_t bmt = find_mem(&v->mp, bmr.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (bmt == UINT32_MAX) {
      fprintf(stderr, "FAILED: no host memory\n");
      return 0;
   }
   VkMemoryAllocateInfo bmai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = bmr.size, .memoryTypeIndex = bmt,
   };
   VkDeviceMemory bmem;
   CHECK(vkAllocateMemory(v->dev, &bmai, NULL, &bmem));
   CHECK(vkBindBufferMemory(v->dev, rb, bmem, 0));

   VkCommandPoolCreateInfo cmpci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = v->qf,
   };
   VkCommandPool cp;
   CHECK(vkCreateCommandPool(v->dev, &cmpci, NULL, &cp));
   VkCommandBufferAllocateInfo cbai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = cp, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
   };
   VkCommandBuffer cmd;
   CHECK(vkAllocateCommandBuffers(v->dev, &cbai, &cmd));

   VkCommandBufferBeginInfo cbbi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   CHECK(vkBeginCommandBuffer(cmd, &cbbi));

   VkClearValue clear = { .color = { .float32 = { 0.0f, 0.0f, 0.0f, 1.0f } } };
   VkRenderPassBeginInfo rpbi = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
      .renderPass = rp, .framebuffer = fb,
      .renderArea = { { 0, 0 }, { WIDTH, HEIGHT } },
      .clearValueCount = 1, .pClearValues = &clear,
   };
   vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDraw(cmd, 6, 1, 0, 0);
   vkCmdEndRenderPass(cmd);

   VkBufferImageCopy region = {
      .imageSubresource = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                            .layerCount = 1 },
      .imageExtent = { WIDTH, HEIGHT, 1 },
   };
   vkCmdCopyImageToBuffer(cmd, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          rb, 1, &region);
   CHECK(vkEndCommandBuffer(cmd));

   VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1, .pCommandBuffers = &cmd,
   };
   CHECK(vkQueueSubmit(v->queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(v->queue));

   uint8_t *px;
   CHECK(vkMapMemory(v->dev, bmem, 0, BYTES, 0, (void **)&px));
   memcpy(out, px, BYTES);
   vkUnmapMemory(v->dev, bmem);

   vkDestroyCommandPool(v->dev, cp, NULL);
   vkFreeMemory(v->dev, bmem, NULL);
   vkDestroyBuffer(v->dev, rb, NULL);
   return 1;
}

static const uint8_t *
pixel_at(const uint8_t *px, uint32_t x, uint32_t y)
{
   return px + ((size_t)y * WIDTH + x) * 4;
}

struct line_case {
   const char *name;
   float ax, ay;
   float bx, by;
   uint32_t x0;
   uint32_t cap_x, cap_y;
   uint32_t ov0_x, ov0_y;
   uint32_t ov1_x, ov1_y;
};

static const struct line_case line_cases[] = {
   { "horizontal", -2.0f, 8.0f, 18.0f, 8.0f, 0,
     0, HEIGHT / 2, 5, HEIGHT / 2, 10, HEIGHT / 2 },
   { "vertical", 32.0f, -4.0f, 32.0f, 20.0f, 24,
     STRIP_W / 2, 0, STRIP_W / 2, 5, STRIP_W / 2, 10 },
   { "diagonal", 46.0f, -2.0f, 66.0f, 18.0f, 48,
     0, 0, 3, 3, 10, 10 },
};

enum {
   LINE_MASK_COVERED = 1u << 0,
   LINE_MASK_CAP     = 1u << 1,
   LINE_MASK_BODY    = 1u << 2,
   LINE_MASK_OVERLAP = 1u << 3,
};

struct line_geom {
   float ax, ay;
   float ux, uy;
   float nx, ny;
   float len;
   float half;
   float cap_len;
   float body_start;
   float body_end;
};

static bool
init_line_geom(struct line_geom *g, const struct line_case *lc)
{
   const float sx0 = lc->ax;
   const float sy0 = lc->ay;
   const float sx1 = lc->bx;
   const float sy1 = lc->by;
   const float dx = sx1 - sx0, dy = sy1 - sy0;
   const float len = sqrtf(dx * dx + dy * dy);
   if (!(len > 0.0f))
      return false;
   g->ax = sx0; g->ay = sy0;
   g->ux = dx / len; g->uy = dy / len;
   g->nx = -g->uy; g->ny = g->ux;
   g->len = len;
   g->half = 0.5f * LINE_WIDTH;
   float td = (2.0f * LINE_WIDTH) / len;
   if (td > 0.5f) td = 0.5f;
   const float tr = 0.5f * td;
   g->cap_len = td * len;
   g->body_start = tr * len;
   g->body_end = len - tr * len;
   return true;
}

static unsigned
classify_pixel(const struct line_geom *g, uint32_t x, uint32_t y)
{
   const float cx = (float)x + 0.5f;
   const float cy = (float)y + 0.5f;
   const float qx = cx - g->ax, qy = cy - g->ay;
   const float along = qx * g->ux + qy * g->uy;
   const float perp = qx * g->nx + qy * g->ny;
   if (along < 0.0f || along > g->len || fabsf(perp) > g->half)
      return 0;
   unsigned mask = LINE_MASK_COVERED;
   const bool in_cap = along <= g->cap_len || along >= g->len - g->cap_len;
   const bool in_body = along >= g->body_start && along <= g->body_end;
   if (in_cap)
      mask |= LINE_MASK_CAP;
   if (in_body)
      mask |= LINE_MASK_BODY;
   if (in_cap && in_body)
      mask |= LINE_MASK_OVERLAP;
   return mask;
}

static bool
pixel_is_bg(const uint8_t *p)
{
   return p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 255;
}

static bool
pixel_is_single(const uint8_t *p)
{
   return (p[0] == 127 || p[0] == 128) && p[1] == 0 && p[2] == 0 &&
          (p[3] == 127 || p[3] == 128);
}

static int
check_all(const uint8_t *px)
{
   const unsigned n = sizeof(line_cases) / sizeof(line_cases[0]);
   struct line_geom geoms[3];
   unsigned expected[3] = { 0 }, lit[3] = { 0 }, bad[3] = { 0 };
   unsigned overlap[3] = { 0 }, cap_only[3] = { 0 };
   unsigned unexpected = 0, ambiguous = 0;
   int ok = 1;

   for (unsigned i = 0; i < n; i++) {
      if (!init_line_geom(&geoms[i], &line_cases[i])) {
         printf("line_blend: FAILED %s (degenerate line)\n",
                line_cases[i].name);
         return 0;
      }
   }

   for (uint32_t y = 0; y < HEIGHT; y++) {
      for (uint32_t x = 0; x < WIDTH; x++) {
         int owner = -1;
         unsigned mask = 0;
         for (unsigned i = 0; i < n; i++) {
            const unsigned m = classify_pixel(&geoms[i], x, y);
            if (m & LINE_MASK_COVERED) {
               if (owner >= 0)
                  ambiguous++;
               owner = (int)i;
               mask = m;
            }
         }
         const uint8_t *p = pixel_at(px, x, y);
         if (owner >= 0) {
            expected[owner]++;
            if ((mask & LINE_MASK_CAP) && !(mask & LINE_MASK_BODY))
               cap_only[owner]++;
            if (mask & LINE_MASK_OVERLAP)
               overlap[owner]++;
            if (pixel_is_single(p))
               lit[owner]++;
            else
               bad[owner]++;
         } else if (!pixel_is_bg(p)) {
            unexpected++;
         }
      }
   }

   for (unsigned i = 0; i < n; i++) {
      const struct line_case *lc = &line_cases[i];
      const unsigned cap_x = lc->x0 + lc->cap_x;
      const unsigned ov0_x = lc->x0 + lc->ov0_x;
      const unsigned ov1_x = lc->x0 + lc->ov1_x;
      const uint8_t *cap = pixel_at(px, cap_x, lc->cap_y);
      const uint8_t *ov0 = pixel_at(px, ov0_x, lc->ov0_y);
      const uint8_t *ov1 = pixel_at(px, ov1_x, lc->ov1_y);
      const unsigned cap_mask = classify_pixel(&geoms[i], cap_x, lc->cap_y);
      const unsigned ov0_mask = classify_pixel(&geoms[i], ov0_x, lc->ov0_y);
      const unsigned ov1_mask = classify_pixel(&geoms[i], ov1_x, lc->ov1_y);
      const bool samples =
         (cap_mask & (LINE_MASK_CAP | LINE_MASK_BODY)) == LINE_MASK_CAP &&
         (ov0_mask & LINE_MASK_OVERLAP) &&
         (ov1_mask & LINE_MASK_OVERLAP);
      const bool band_once =
         pixel_is_single(cap) && pixel_is_single(ov0) &&
         pixel_is_single(ov1) &&
         ov0[0] == cap[0] && ov0[3] == cap[3] &&
         ov1[0] == cap[0] && ov1[3] == cap[3];
      const bool case_ok =
         bad[i] == 0 && expected[i] > 0 && lit[i] == expected[i] &&
         overlap[i] > 0 && cap_only[i] > 0 && samples && band_once;
      if (!case_ok) {
         ok = 0;
         printf("line_blend: FAILED %s (lit=%u expected=%u bad=%u "
                "overlap=%u cap_only=%u samples=%d band_once=%d "
                "cap-end rgba=%u,%u,%u,%u overlap reds=%u,%u)\n",
                lc->name, lit[i], expected[i], bad[i], overlap[i],
                cap_only[i], samples, band_once,
                cap[0], cap[1], cap[2], cap[3], ov0[0], ov1[0]);
      } else {
         printf("line_blend: PASSED %s (one blend red=%u alpha=%u across %u "
                "lit pixels; overlap red=%u,%u cap end=%ux%u red=%u; "
                "overlap pixels=%u)\n",
                lc->name, cap[0], cap[3], lit[i], ov0[0], ov1[0],
                lc->cap_x, lc->cap_y, cap[0], overlap[i]);
      }
   }

   if (unexpected != 0 || ambiguous != 0) {
      printf("line_blend: FAILED global (unexpected=%u ambiguous=%u)\n",
             unexpected, ambiguous);
      ok = 0;
   }
   return ok;
}

int
main(int argc, char **argv)
{
   if (argc != 3) {
      fprintf(stderr, "usage: %s line.vert.spv blend.frag.spv\n", argv[0]);
      return 1;
   }

   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vortexpipe-line-blend",
      .apiVersion = VK_API_VERSION_1_1,
   };
   VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
   };
   VkInstance inst;
   VK_CHECK(vkCreateInstance(&ici, NULL, &inst));

   uint32_t npd = 1;
   VkPhysicalDevice pd;
   VkResult r = vkEnumeratePhysicalDevices(inst, &npd, &pd);
   if (r != VK_SUCCESS || npd == 0) {
      fprintf(stderr, "FAILED: no physical device\n");
      return 1;
   }
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(pd, &props);
   printf("device: %s\n", props.deviceName);

   VkPhysicalDeviceFeatures avail;
   vkGetPhysicalDeviceFeatures(pd, &avail);
   if (!avail.wideLines) {
      fprintf(stderr, "FAILED: missing wideLines feature\n");
      return 1;
   }

   uint32_t nqf = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, NULL);
   VkQueueFamilyProperties *qfp = calloc(nqf ? nqf : 1, sizeof(*qfp));
   vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, qfp);
   uint32_t qf = UINT32_MAX;
   for (uint32_t i = 0; i < nqf; i++)
      if (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qf = i; break; }
   free(qfp);
   if (qf == UINT32_MAX) {
      fprintf(stderr, "FAILED: no graphics queue\n");
      return 1;
   }

   float prio = 1.0f;
   VkDeviceQueueCreateInfo qci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &prio,
   };
   VkPhysicalDeviceFeatures enabled = { .wideLines = VK_TRUE };
   VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
      .pEnabledFeatures = &enabled,
   };
   VkDevice dev;
   VK_CHECK(vkCreateDevice(pd, &dci, NULL, &dev));
   VkQueue queue;
   vkGetDeviceQueue(dev, qf, 0, &queue);

   struct vk_state v = { .dev = dev, .queue = queue, .qf = qf };
   vkGetPhysicalDeviceMemoryProperties(pd, &v.mp);

   VkShaderModule vs = load_module(dev, argv[1]);
   VkShaderModule fs = load_module(dev, argv[2]);
   if (!vs || !fs)
      return 1;

   VkRenderPass rp = VK_NULL_HANDLE;

   VkAttachmentDescription att = {
      .format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
   };
   VkAttachmentReference color_ref = {
      .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
   };
   VkSubpassDescription sub = {
      .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
      .colorAttachmentCount = 1, .pColorAttachments = &color_ref,
   };
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &att,
      .subpassCount = 1, .pSubpasses = &sub,
   };
   VK_CHECK(vkCreateRenderPass(dev, &rpci, NULL, &rp));

   uint8_t px[WIDTH * HEIGHT * 4];
   VkImage img = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   VkImageView view = VK_NULL_HANDLE;
   VkFramebuffer fb = VK_NULL_HANDLE;
   VkPipelineLayout pl = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;
   int ok = 0;

   if (create_image(&v, &img, &mem, &view)) {
      VkFramebufferCreateInfo fbci = {
         .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
         .renderPass = rp, .attachmentCount = 1, .pAttachments = &view,
         .width = WIDTH, .height = HEIGHT, .layers = 1,
      };
      if (vkCreateFramebuffer(dev, &fbci, NULL, &fb) == VK_SUCCESS &&
          create_pipeline(&v, rp, vs, fs, &pl, &pipe) &&
          draw_and_read(&v, img, rp, fb, pipe, px))
         ok = check_all(px);
   }

   if (pipe)
      vkDestroyPipeline(dev, pipe, NULL);
   if (pl)
      vkDestroyPipelineLayout(dev, pl, NULL);
   if (fb)
      vkDestroyFramebuffer(dev, fb, NULL);
   if (view)
      vkDestroyImageView(dev, view, NULL);
   if (img)
      vkDestroyImage(dev, img, NULL);
   if (mem)
      vkFreeMemory(dev, mem, NULL);

   vkDestroyRenderPass(dev, rp, NULL);
   vkDestroyShaderModule(dev, vs, NULL);
   vkDestroyShaderModule(dev, fs, NULL);
   vkDestroyDevice(dev, NULL);
   vkDestroyInstance(inst, NULL);

   if (!ok) {
      printf("FAILED\n");
      return 1;
   }
   printf("PASSED\n");
   return 0;
}

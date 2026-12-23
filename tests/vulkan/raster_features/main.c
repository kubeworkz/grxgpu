/*
 * Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 *
 * Focused raster-feature draw test for vortexpipe: 4x MSAA, a large
 * point, and a wide line. Each case renders into a 16x16 RGBA8 target
 * and checks the resolved pixels. MSAA runs on the Vortex path; points
 * and lines are expected to fall back to llvmpipe.
 */

#include <vulkan/vulkan.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH   16u
#define HEIGHT  16u
#define BYTES   ((VkDeviceSize)WIDTH * HEIGHT * 4)
#define FORMAT  VK_FORMAT_R8G8B8A8_UNORM

#define CHECK(x) do {                                               \
   VkResult _r = (x);                                               \
   if (_r != VK_SUCCESS) {                                          \
      fprintf(stderr, "FAILED: %s -> VkResult %d\n", #x, (int)_r);  \
      return 0;                                                     \
   }                                                                \
} while (0)

#define VK_CHECK(x) do {                                            \
   VkResult _r = (x);                                               \
   if (_r != VK_SUCCESS) {                                          \
      fprintf(stderr, "FAILED: %s -> VkResult %d\n", #x, (int)_r);  \
      return 1;                                                     \
   }                                                                \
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
   if (!f) { fprintf(stderr, "FAILED: cannot open %s\n", path); return NULL; }
   fseek(f, 0, SEEK_END);
   long sz = ftell(f);
   fseek(f, 0, SEEK_SET);
   uint32_t *buf = malloc((size_t)sz);
   if (buf && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); buf = NULL; }
   fclose(f);
   if (buf) *out_size = (size_t)sz;
   return buf;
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

static VkShaderModule
load_module(VkDevice dev, const char *path)
{
   size_t sz = 0;
   uint32_t *spv = read_spirv(path, &sz);
   if (!spv) return VK_NULL_HANDLE;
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

static int
create_image(struct vk_state *v, VkSampleCountFlagBits samples,
             VkImageUsageFlags usage, VkImage *img, VkDeviceMemory *mem,
             VkImageView *view)
{
   VkImageCreateInfo imci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D, .format = FORMAT,
      .extent = { WIDTH, HEIGHT, 1 }, .mipLevels = 1, .arrayLayers = 1,
      .samples = samples, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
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

static void
destroy_image(VkDevice dev, VkImage img, VkDeviceMemory mem, VkImageView view)
{
   vkDestroyImageView(dev, view, NULL);
   vkDestroyImage(dev, img, NULL);
   vkFreeMemory(dev, mem, NULL);
}

static int
create_pipeline(struct vk_state *v, VkRenderPass rp, VkShaderModule vs,
                VkShaderModule fs, VkPrimitiveTopology topology,
                float line_width, VkSampleCountFlagBits samples,
                VkPipelineLayout *layout_out, VkPipeline *pipe_out)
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
      .topology = topology,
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
      .lineWidth = line_width,
   };
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = samples,
      .sampleShadingEnable = VK_FALSE,
   };
   VkPipelineColorBlendAttachmentState cba = {
      .blendEnable = VK_FALSE,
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
              VkFramebuffer fb, VkPipeline pipe, uint32_t vertex_count,
              uint8_t *out)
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
   vkCmdDraw(cmd, vertex_count, 1, 0, 0);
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

static int
render_msaa(struct vk_state *v, VkShaderModule vs, VkShaderModule fs,
            uint8_t *out)
{
   VkImage ms_img = VK_NULL_HANDLE, res_img = VK_NULL_HANDLE;
   VkDeviceMemory ms_mem = VK_NULL_HANDLE, res_mem = VK_NULL_HANDLE;
   VkImageView ms_view = VK_NULL_HANDLE, res_view = VK_NULL_HANDLE;
   VkRenderPass rp = VK_NULL_HANDLE;
   VkFramebuffer fb = VK_NULL_HANDLE;
   VkPipelineLayout pl = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;

   if (!create_image(v, VK_SAMPLE_COUNT_4_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                     &ms_img, &ms_mem, &ms_view))
      return 0;
   if (!create_image(v, VK_SAMPLE_COUNT_1_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                     &res_img, &res_mem, &res_view))
      return 0;

   VkAttachmentDescription att[2] = {
      { .format = FORMAT, .samples = VK_SAMPLE_COUNT_4_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL },
      { .format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL },
   };
   VkAttachmentReference color_ref = {
      .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
   };
   VkAttachmentReference resolve_ref = {
      .attachment = 1, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
   };
   VkSubpassDescription sub = {
      .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
      .colorAttachmentCount = 1, .pColorAttachments = &color_ref,
      .pResolveAttachments = &resolve_ref,
   };
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 2, .pAttachments = att,
      .subpassCount = 1, .pSubpasses = &sub,
   };
   VkResult r = vkCreateRenderPass(v->dev, &rpci, NULL, &rp);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateRenderPass (msaa) -> VkResult %d\n", (int)r);
      return 0;
   }

   VkImageView views[2] = { ms_view, res_view };
   VkFramebufferCreateInfo fbci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = rp, .attachmentCount = 2, .pAttachments = views,
      .width = WIDTH, .height = HEIGHT, .layers = 1,
   };
   r = vkCreateFramebuffer(v->dev, &fbci, NULL, &fb);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateFramebuffer (msaa) -> VkResult %d\n", (int)r);
      return 0;
   }

   if (!create_pipeline(v, rp, vs, fs, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                        1.0f, VK_SAMPLE_COUNT_4_BIT, &pl, &pipe))
      return 0;

   int ok = draw_and_read(v, res_img, rp, fb, pipe, 3, out);

   vkDestroyPipeline(v->dev, pipe, NULL);
   vkDestroyPipelineLayout(v->dev, pl, NULL);
   vkDestroyFramebuffer(v->dev, fb, NULL);
   vkDestroyRenderPass(v->dev, rp, NULL);
   destroy_image(v->dev, res_img, res_mem, res_view);
   destroy_image(v->dev, ms_img, ms_mem, ms_view);
   return ok;
}

static int
render_single(struct vk_state *v, VkShaderModule vs, VkShaderModule fs,
              VkPrimitiveTopology topology, float line_width,
              uint32_t vertex_count, uint8_t *out)
{
   VkImage img = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   VkImageView view = VK_NULL_HANDLE;
   VkRenderPass rp = VK_NULL_HANDLE;
   VkFramebuffer fb = VK_NULL_HANDLE;
   VkPipelineLayout pl = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;

   if (!create_image(v, VK_SAMPLE_COUNT_1_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                     &img, &mem, &view))
      return 0;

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
   VkResult r = vkCreateRenderPass(v->dev, &rpci, NULL, &rp);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateRenderPass -> VkResult %d\n", (int)r);
      return 0;
   }

   VkFramebufferCreateInfo fbci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = rp, .attachmentCount = 1, .pAttachments = &view,
      .width = WIDTH, .height = HEIGHT, .layers = 1,
   };
   r = vkCreateFramebuffer(v->dev, &fbci, NULL, &fb);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateFramebuffer -> VkResult %d\n", (int)r);
      return 0;
   }

   if (!create_pipeline(v, rp, vs, fs, topology, line_width,
                        VK_SAMPLE_COUNT_1_BIT, &pl, &pipe))
      return 0;

   int ok = draw_and_read(v, img, rp, fb, pipe, vertex_count, out);

   vkDestroyPipeline(v->dev, pipe, NULL);
   vkDestroyPipelineLayout(v->dev, pl, NULL);
   vkDestroyFramebuffer(v->dev, fb, NULL);
   vkDestroyRenderPass(v->dev, rp, NULL);
   destroy_image(v->dev, img, mem, view);
   return ok;
}

static const uint8_t *
pixel_at(const uint8_t *px, uint32_t x, uint32_t y)
{
   return px + ((size_t)y * WIDTH + x) * 4;
}

static int
check_msaa(const uint8_t *px)
{
   unsigned edge = pixel_at(px, WIDTH / 2, HEIGHT / 2)[0];
   int ok = 1;

   for (uint32_t y = 0; y < HEIGHT; y++) {
      for (uint32_t x = 0; x < WIDTH; x++) {
         const uint8_t *p = pixel_at(px, x, y);
         if (x < WIDTH / 2) {
            if (p[0] || p[1] || p[2] || p[3] != 255) ok = 0;
         } else if (x > WIDTH / 2) {
            if (p[0] != 255 || p[1] != 255 || p[2] != 255 || p[3] != 255) ok = 0;
         } else {
            if (p[0] != p[1] || p[1] != p[2] || p[3] != 255 ||
                p[0] == 0 || p[0] == 255 || p[0] != edge)
               ok = 0;
         }
      }
   }

   if (!ok) {
      printf("msaa: FAILED (edge=%u, expected clear left/partial edge/lit right)\n",
             edge);
      return 0;
   }
   printf("msaa: PASSED (4x resolved edge value %u at x=%u)\n",
          edge, WIDTH / 2);
   return 1;
}

static int
check_point(const uint8_t *px)
{
   unsigned lit = 0, bad = 0;
   int minx = WIDTH, miny = HEIGHT, maxx = -1, maxy = -1;

   for (uint32_t y = 0; y < HEIGHT; y++) {
      for (uint32_t x = 0; x < WIDTH; x++) {
         const uint8_t *p = pixel_at(px, x, y);
         if (p[0] == 255 && p[1] == 255 && p[2] == 255 && p[3] == 255) {
            lit++;
            if ((int)x < minx) minx = (int)x;
            if ((int)x > maxx) maxx = (int)x;
            if ((int)y < miny) miny = (int)y;
            if ((int)y > maxy) maxy = (int)y;
         } else if (p[0] || p[1] || p[2] || p[3] != 255) {
            bad++;
         }
      }
   }

   int w = maxx - minx + 1, h = maxy - miny + 1;
   bool rect = lit && (unsigned)(w * h) == lit;
   bool size_ok = lit >= 100 && lit <= 196 && w >= 10 && w <= 14 &&
                  h >= 10 && h <= 14;
   float cx = (minx + maxx) * 0.5f, cy = (miny + maxy) * 0.5f;
   float hx = WIDTH * 0.5f, hy = HEIGHT * 0.5f;
   bool center_ok = cx >= hx - 1.5f && cx <= hx + 1.5f &&
                    cy >= hy - 1.5f && cy <= hy + 1.5f;

   int ok = !bad && rect && size_ok && center_ok;
   if (!ok) {
      printf("point: FAILED (pixels=%u bbox=%dx%d at %d,%d centre=%.1f,%.1f bad=%u)\n",
             lit, w, h, minx, miny, cx, cy, bad);
      return 0;
   }
   printf("point: PASSED (large point %dx%d pixels, centre=%.1f,%.1f)\n",
          w, h, cx, cy);
   return 1;
}

static int
check_line(const uint8_t *px)
{
   unsigned lit = 0, bad = 0;
   int line_top = -1, line_bottom = -1;
   int uniform = 1, width_span = 1;
   int minx = WIDTH, maxx = -1;

   for (uint32_t x = 0; x < WIDTH; x++) {
      int top = -1, bottom = -1, count = 0;
      for (uint32_t y = 0; y < HEIGHT; y++) {
         const uint8_t *p = pixel_at(px, x, y);
         if (p[0] == 255 && p[1] == 255 && p[2] == 255 && p[3] == 255) {
            if (top < 0) top = (int)y;
            bottom = (int)y;
            count++;
            lit++;
         } else if (p[0] || p[1] || p[2] || p[3] != 255) {
            bad++;
         }
      }
      if (top < 0) {
         width_span = 0;
         continue;
      }
      if ((int)x < minx) minx = (int)x;
      if ((int)x > maxx) maxx = (int)x;
      if (line_top < 0) {
         line_top = top;
         line_bottom = bottom;
      } else if (top != line_top || bottom != line_bottom) {
         uniform = 0;
      }
      if (count != bottom - top + 1) uniform = 0;
   }

   int thickness = line_bottom - line_top + 1;
   bool full_width = width_span && minx == 0 && maxx == (int)WIDTH - 1 &&
                     lit == (unsigned)WIDTH * thickness;
   bool thick_ok = thickness >= 5 && thickness <= 7;
   float cy = (line_top + line_bottom) * 0.5f;
   float hy = HEIGHT * 0.5f;
   bool center_ok = cy >= hy - 1.0f && cy <= hy + 1.0f;

   int ok = !bad && uniform && full_width && thick_ok && center_ok;
   if (!ok) {
      printf("line: FAILED (rows=%d..%d thickness=%d pixels=%u uniform=%d "
             "full_width=%d bad=%u centre=%.1f)\n",
             line_top, line_bottom, thickness, lit, uniform, full_width, bad, cy);
      return 0;
   }
   printf("line: PASSED (wide line rows %d..%d, thickness=%d, full width)\n",
          line_top, line_bottom, thickness);
   return 1;
}

int
main(int argc, char **argv)
{
   if (argc < 5) {
      fprintf(stderr, "usage: %s msaa.vert.spv point.vert.spv line.vert.spv "
                      "solid.frag.spv [all|msaa|point|line]\n", argv[0]);
      return 1;
   }
   const char *mode = argc > 5 ? argv[5] : "all";
   bool do_msaa = !strcmp(mode, "all") || !strcmp(mode, "msaa");
   bool do_point = !strcmp(mode, "all") || !strcmp(mode, "point");
   bool do_line = !strcmp(mode, "all") || !strcmp(mode, "line");
   if (!do_msaa && !do_point && !do_line) {
      fprintf(stderr, "FAILED: unknown mode %s\n", mode);
      return 1;
   }

   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vortexpipe-raster-features",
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
   if (!avail.largePoints || !avail.wideLines) {
      fprintf(stderr, "FAILED: missing largePoints/wideLines feature\n");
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
   VkPhysicalDeviceFeatures enabled = {
      .largePoints = VK_TRUE, .wideLines = VK_TRUE,
   };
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

   VkShaderModule vs_msaa = VK_NULL_HANDLE;
   VkShaderModule vs_point = VK_NULL_HANDLE;
   VkShaderModule vs_line = VK_NULL_HANDLE;
   VkShaderModule fs = load_module(dev, argv[4]);
   if (!fs) return 1;
   if (do_msaa) vs_msaa = load_module(dev, argv[1]);
   if (do_point) vs_point = load_module(dev, argv[2]);
   if (do_line) vs_line = load_module(dev, argv[3]);
   if ((do_msaa && !vs_msaa) || (do_point && !vs_point) || (do_line && !vs_line))
      return 1;

   uint8_t px[WIDTH * HEIGHT * 4];
   int ok = 1;
   if (do_msaa) {
      if (render_msaa(&v, vs_msaa, fs, px))
         ok &= check_msaa(px);
      else
         ok = 0;
   }
   if (do_point) {
      if (render_single(&v, vs_point, fs, VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
                        1.0f, 1, px))
         ok &= check_point(px);
      else
         ok = 0;
   }
   if (do_line) {
      if (render_single(&v, vs_line, fs, VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
                        6.0f, 2, px))
         ok &= check_line(px);
      else
         ok = 0;
   }

   if (vs_msaa) vkDestroyShaderModule(dev, vs_msaa, NULL);
   if (vs_point) vkDestroyShaderModule(dev, vs_point, NULL);
   if (vs_line) vkDestroyShaderModule(dev, vs_line, NULL);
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

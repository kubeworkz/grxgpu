/*
 * Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 *
 * Focused raster-feature draw test for vortexpipe on Vulkan 1.4: 4x MSAA,
 * a large point, a wide line, clipping, degenerate/offscreen edge cases,
 * maximum point/line sizes, depth test, alpha blending, and four render
 * targets. Each case renders off-screen and checks the resolved pixels.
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
#define BIG     16u
#define LIMIT_W 16u
#define LIMIT_H 16u
#define MAX_TARGETS 4u
#define MAX_BYTES ((size_t)LIMIT_W * LIMIT_H * 4u)
#define FORMAT  VK_FORMAT_R8G8B8A8_UNORM
#define DEPTH_FORMAT VK_FORMAT_D32_SFLOAT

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
   VkPhysicalDeviceLimits limits;
};

struct vk_image {
   VkImage image;
   VkDeviceMemory mem;
   VkImageView view;
   uint32_t width, height;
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
create_image(struct vk_state *v, uint32_t w, uint32_t h, VkFormat format,
             VkImageAspectFlags aspect, VkSampleCountFlagBits samples,
             VkImageUsageFlags usage, struct vk_image *out)
{
   memset(out, 0, sizeof(*out));
   out->width = w;
   out->height = h;

   VkImageCreateInfo imci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D, .format = format,
      .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1,
      .samples = samples, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   CHECK(vkCreateImage(v->dev, &imci, NULL, &out->image));

   VkMemoryRequirements mr;
   vkGetImageMemoryRequirements(v->dev, out->image, &mr);
   uint32_t mt = find_mem(&v->mp, mr.memoryTypeBits, 0);
   if (mt == UINT32_MAX) {
      fprintf(stderr, "FAILED: no image memory\n");
      return 0;
   }
   VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mr.size, .memoryTypeIndex = mt,
   };
   CHECK(vkAllocateMemory(v->dev, &mai, NULL, &out->mem));
   CHECK(vkBindImageMemory(v->dev, out->image, out->mem, 0));

   VkImageViewCreateInfo ivci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = out->image, .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = format,
      .subresourceRange = {
         .aspectMask = aspect, .levelCount = 1, .layerCount = 1,
      },
   };
   CHECK(vkCreateImageView(v->dev, &ivci, NULL, &out->view));
   return 1;
}

static void
destroy_image(VkDevice dev, struct vk_image *im)
{
   if (im->view) vkDestroyImageView(dev, im->view, NULL);
   if (im->image) vkDestroyImage(dev, im->image, NULL);
   if (im->mem) vkFreeMemory(dev, im->mem, NULL);
   memset(im, 0, sizeof(*im));
}

struct pipeline_cfg {
   VkShaderModule vs, fs;
   VkPrimitiveTopology topology;
   uint32_t width, height;
   float line_width;
   VkSampleCountFlagBits samples;
   uint32_t color_count;
   VkBool32 depth_test;
   VkBool32 depth_write;
   VkCompareOp depth_op;
   VkBool32 blend;
   VkBlendFactor src_color, dst_color, src_alpha, dst_alpha;
   VkBlendOp color_op, alpha_op;
   uint32_t push_size;
   VkShaderStageFlags push_stages;
};

static struct pipeline_cfg
pipeline_cfg(VkShaderModule vs, VkShaderModule fs,
             VkPrimitiveTopology topology, uint32_t width, uint32_t height)
{
   struct pipeline_cfg c;
   memset(&c, 0, sizeof(c));
   c.vs = vs;
   c.fs = fs;
   c.topology = topology;
   c.width = width;
   c.height = height;
   c.line_width = 1.0f;
   c.samples = VK_SAMPLE_COUNT_1_BIT;
   c.color_count = 1;
   c.depth_op = VK_COMPARE_OP_LESS;
   c.src_color = VK_BLEND_FACTOR_ONE;
   c.dst_color = VK_BLEND_FACTOR_ZERO;
   c.src_alpha = VK_BLEND_FACTOR_ONE;
   c.dst_alpha = VK_BLEND_FACTOR_ZERO;
   c.color_op = VK_BLEND_OP_ADD;
   c.alpha_op = VK_BLEND_OP_ADD;
   return c;
}

static int
create_pipeline(struct vk_state *v, VkRenderPass rp,
                const struct pipeline_cfg *cfg,
                VkPipelineLayout *layout_out, VkPipeline *pipe_out)
{
   VkPushConstantRange pcr = {
      .stageFlags = cfg->push_stages, .offset = 0, .size = cfg->push_size,
   };
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
   };
   if (cfg->push_size) {
      plci.pushConstantRangeCount = 1;
      plci.pPushConstantRanges = &pcr;
   }
   CHECK(vkCreatePipelineLayout(v->dev, &plci, NULL, layout_out));

   VkPipelineShaderStageCreateInfo stages[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = cfg->vs, .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = cfg->fs, .pName = "main" },
   };
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
   };
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = cfg->topology,
   };
   VkViewport vp = { 0, 0, (float)cfg->width, (float)cfg->height, 0.0f, 1.0f };
   VkRect2D sc = { { 0, 0 }, { cfg->width, cfg->height } };
   VkPipelineViewportStateCreateInfo vps = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .pViewports = &vp,
      .scissorCount = 1, .pScissors = &sc,
   };
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
      .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
      .lineWidth = cfg->line_width,
   };
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = cfg->samples,
      .sampleShadingEnable = VK_FALSE,
   };
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = cfg->depth_test,
      .depthWriteEnable = cfg->depth_write,
      .depthCompareOp = cfg->depth_op,
   };
   VkPipelineColorBlendAttachmentState cba[MAX_TARGETS];
   for (uint32_t i = 0; i < cfg->color_count && i < MAX_TARGETS; i++) {
      cba[i] = (VkPipelineColorBlendAttachmentState){
         .blendEnable = cfg->blend,
         .srcColorBlendFactor = cfg->src_color,
         .dstColorBlendFactor = cfg->dst_color,
         .colorBlendOp = cfg->color_op,
         .srcAlphaBlendFactor = cfg->src_alpha,
         .dstAlphaBlendFactor = cfg->dst_alpha,
         .alphaBlendOp = cfg->alpha_op,
         .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
      };
   }
   VkPipelineColorBlendStateCreateInfo cb = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = cfg->color_count, .pAttachments = cba,
   };
   VkGraphicsPipelineCreateInfo gpci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2, .pStages = stages,
      .pVertexInputState = &vi, .pInputAssemblyState = &ia,
      .pViewportState = &vps, .pRasterizationState = &rs,
      .pMultisampleState = &ms, .pColorBlendState = &cb,
      .pDepthStencilState =
         (cfg->depth_test || cfg->depth_write) ? &ds : NULL,
      .layout = *layout_out, .renderPass = rp, .subpass = 0,
   };
   CHECK(vkCreateGraphicsPipelines(v->dev, VK_NULL_HANDLE, 1, &gpci, NULL,
                                   pipe_out));
   return 1;
}

static int
draw_and_read(struct vk_state *v, VkRenderPass rp, VkFramebuffer fb,
              VkPipeline pipe, VkPipelineLayout pl,
              uint32_t width, uint32_t height,
              VkImage *copy_images, uint32_t copy_count,
              const VkClearValue *clears, uint32_t clear_count,
              uint32_t vertex_count,
              const void *push_data, uint32_t push_size,
              VkShaderStageFlags push_stages,
              uint8_t *out[MAX_TARGETS])
{
   const VkDeviceSize bytes = (VkDeviceSize)width * height * 4;
   VkBuffer rb[MAX_TARGETS] = { 0 };
   VkDeviceMemory bm[MAX_TARGETS] = { 0 };

   for (uint32_t i = 0; i < copy_count; i++) {
      VkBufferCreateInfo bci = {
         .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
         .size = bytes, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      };
      CHECK(vkCreateBuffer(v->dev, &bci, NULL, &rb[i]));

      VkMemoryRequirements bmr;
      vkGetBufferMemoryRequirements(v->dev, rb[i], &bmr);
      uint32_t bmt = find_mem(&v->mp, bmr.memoryTypeBits,
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      if (bmt == UINT32_MAX) {
         fprintf(stderr, "FAILED: no host memory\n");
         return 0;
      }
      VkMemoryAllocateInfo bmai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
         .allocationSize = bmr.size, .memoryTypeIndex = bmt,
      };
      CHECK(vkAllocateMemory(v->dev, &bmai, NULL, &bm[i]));
      CHECK(vkBindBufferMemory(v->dev, rb[i], bm[i], 0));
   }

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

   VkRenderPassBeginInfo rpbi = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
      .renderPass = rp, .framebuffer = fb,
      .renderArea = { { 0, 0 }, { width, height } },
      .clearValueCount = clear_count, .pClearValues = clears,
   };
   vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   if (push_data && push_size)
      vkCmdPushConstants(cmd, pl, push_stages, 0, push_size, push_data);
   vkCmdDraw(cmd, vertex_count, 1, 0, 0);
   vkCmdEndRenderPass(cmd);

   VkBufferImageCopy region = {
      .imageSubresource = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                            .layerCount = 1 },
      .imageExtent = { width, height, 1 },
   };
   for (uint32_t i = 0; i < copy_count; i++)
      vkCmdCopyImageToBuffer(cmd, copy_images[i],
                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             rb[i], 1, &region);
   CHECK(vkEndCommandBuffer(cmd));

   VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1, .pCommandBuffers = &cmd,
   };
   CHECK(vkQueueSubmit(v->queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(v->queue));

   for (uint32_t i = 0; i < copy_count; i++) {
      uint8_t *px;
      CHECK(vkMapMemory(v->dev, bm[i], 0, bytes, 0, (void **)&px));
      memcpy(out[i], px, bytes);
      vkUnmapMemory(v->dev, bm[i]);
   }

   vkDestroyCommandPool(v->dev, cp, NULL);
   for (uint32_t i = 0; i < copy_count; i++) {
      vkFreeMemory(v->dev, bm[i], NULL);
      vkDestroyBuffer(v->dev, rb[i], NULL);
   }
   return 1;
}

struct simple_desc {
   VkShaderModule vs, fs;
   VkPrimitiveTopology topology;
   uint32_t width, height;
   uint32_t vertex_count;
   float line_width;
   VkBool32 depth_enable;
   VkClearValue clears[2];
   uint32_t clear_count;
   VkBool32 blend;
   const void *push_data;
   uint32_t push_size;
   VkShaderStageFlags push_stages;
};

static struct simple_desc
simple_desc(VkShaderModule vs, VkShaderModule fs,
            VkPrimitiveTopology topology, uint32_t width, uint32_t height,
            uint32_t vertex_count)
{
   struct simple_desc d;
   memset(&d, 0, sizeof(d));
   d.vs = vs;
   d.fs = fs;
   d.topology = topology;
   d.width = width;
   d.height = height;
   d.vertex_count = vertex_count;
   d.line_width = 1.0f;
   d.clear_count = 1;
   d.clears[0].color = (VkClearColorValue){
      .float32 = { 0.0f, 0.0f, 0.0f, 1.0f },
   };
   return d;
}

static int
render_simple(struct vk_state *v, const struct simple_desc *d, uint8_t *out)
{
   struct vk_image color = { 0 }, depth = { 0 };
   VkRenderPass rp = VK_NULL_HANDLE;
   VkFramebuffer fb = VK_NULL_HANDLE;
   VkPipelineLayout pl = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;

   if (!create_image(v, d->width, d->height, FORMAT,
                     VK_IMAGE_ASPECT_COLOR_BIT, VK_SAMPLE_COUNT_1_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &color))
      return 0;

   VkAttachmentDescription att[2];
   memset(att, 0, sizeof(att));
   att[0] = (VkAttachmentDescription){
      .format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
   };
   uint32_t nat = 1;
   if (d->depth_enable) {
      if (!create_image(v, d->width, d->height, DEPTH_FORMAT,
                        VK_IMAGE_ASPECT_DEPTH_BIT, VK_SAMPLE_COUNT_1_BIT,
                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, &depth))
         return 0;
      att[1] = (VkAttachmentDescription){
         .format = DEPTH_FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT,
         .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      };
      nat = 2;
   }
   VkAttachmentReference cref = {
      .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
   };
   VkAttachmentReference dref = {
      .attachment = 1,
      .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
   };
   VkSubpassDescription sub = {
      .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
      .colorAttachmentCount = 1, .pColorAttachments = &cref,
      .pDepthStencilAttachment = d->depth_enable ? &dref : NULL,
   };
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = nat, .pAttachments = att,
      .subpassCount = 1, .pSubpasses = &sub,
   };
   VkResult r = vkCreateRenderPass(v->dev, &rpci, NULL, &rp);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateRenderPass -> VkResult %d\n", (int)r);
      return 0;
   }

   VkImageView views[2] = { color.view, depth.view };
   VkFramebufferCreateInfo fbci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = rp, .attachmentCount = nat, .pAttachments = views,
      .width = d->width, .height = d->height, .layers = 1,
   };
   r = vkCreateFramebuffer(v->dev, &fbci, NULL, &fb);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateFramebuffer -> VkResult %d\n", (int)r);
      return 0;
   }

   struct pipeline_cfg cfg = pipeline_cfg(d->vs, d->fs, d->topology,
                                          d->width, d->height);
   cfg.line_width = d->line_width;
   cfg.depth_test = d->depth_enable;
   cfg.depth_write = d->depth_enable;
   cfg.blend = d->blend;
   cfg.src_color = VK_BLEND_FACTOR_SRC_ALPHA;
   cfg.dst_color = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
   cfg.src_alpha = VK_BLEND_FACTOR_ONE;
   cfg.dst_alpha = VK_BLEND_FACTOR_ZERO;
   cfg.push_size = d->push_size;
   cfg.push_stages = d->push_stages;
   if (!create_pipeline(v, rp, &cfg, &pl, &pipe))
      return 0;

   uint8_t *outs[MAX_TARGETS] = { out, NULL, NULL, NULL };
   int ok = draw_and_read(v, rp, fb, pipe, pl, d->width, d->height,
                          &color.image, 1, d->clears, d->clear_count,
                          d->vertex_count, d->push_data, d->push_size,
                          d->push_stages, outs);

   vkDestroyPipeline(v->dev, pipe, NULL);
   vkDestroyPipelineLayout(v->dev, pl, NULL);
   vkDestroyFramebuffer(v->dev, fb, NULL);
   vkDestroyRenderPass(v->dev, rp, NULL);
   destroy_image(v->dev, &depth);
   destroy_image(v->dev, &color);
   return ok;
}

static int
render_msaa(struct vk_state *v, VkShaderModule vs, VkShaderModule fs,
            uint8_t *out)
{
   struct vk_image ms = { 0 }, res = { 0 };
   VkRenderPass rp = VK_NULL_HANDLE;
   VkFramebuffer fb = VK_NULL_HANDLE;
   VkPipelineLayout pl = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;

   if (!create_image(v, WIDTH, HEIGHT, FORMAT, VK_IMAGE_ASPECT_COLOR_BIT,
                     VK_SAMPLE_COUNT_4_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, &ms))
      return 0;
   if (!create_image(v, WIDTH, HEIGHT, FORMAT, VK_IMAGE_ASPECT_COLOR_BIT,
                     VK_SAMPLE_COUNT_1_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &res))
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

   VkImageView views[2] = { ms.view, res.view };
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

   struct pipeline_cfg cfg = pipeline_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, WIDTH, HEIGHT);
   cfg.samples = VK_SAMPLE_COUNT_4_BIT;
   if (!create_pipeline(v, rp, &cfg, &pl, &pipe))
      return 0;

   VkClearValue clear = {
      .color = { .float32 = { 0.0f, 0.0f, 0.0f, 1.0f } },
   };
   uint8_t *outs[MAX_TARGETS] = { out, NULL, NULL, NULL };
   int ok = draw_and_read(v, rp, fb, pipe, pl, WIDTH, HEIGHT,
                          &res.image, 1, &clear, 1, 3,
                          NULL, 0, 0, outs);

   vkDestroyPipeline(v->dev, pipe, NULL);
   vkDestroyPipelineLayout(v->dev, pl, NULL);
   vkDestroyFramebuffer(v->dev, fb, NULL);
   vkDestroyRenderPass(v->dev, rp, NULL);
   destroy_image(v->dev, &res);
   destroy_image(v->dev, &ms);
   return ok;
}

static int
render_mrt(struct vk_state *v, VkShaderModule vs, VkShaderModule fs,
           uint8_t *out[MAX_TARGETS])
{
   const uint32_t nrt = MAX_TARGETS;
   struct vk_image img[MAX_TARGETS];
   memset(img, 0, sizeof(img));
   VkRenderPass rp = VK_NULL_HANDLE;
   VkFramebuffer fb = VK_NULL_HANDLE;
   VkPipelineLayout pl = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;

   for (uint32_t i = 0; i < nrt; i++) {
      if (!create_image(v, BIG, BIG, FORMAT, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_SAMPLE_COUNT_1_BIT,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &img[i]))
         return 0;
   }

   VkAttachmentDescription att[MAX_TARGETS];
   VkAttachmentReference ref[MAX_TARGETS];
   VkImageView views[MAX_TARGETS];
   VkClearValue clears[MAX_TARGETS];
   VkImage copy_images[MAX_TARGETS];
   for (uint32_t i = 0; i < nrt; i++) {
      att[i] = (VkAttachmentDescription){
         .format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT,
         .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      };
      ref[i] = (VkAttachmentReference){
         .attachment = i,
         .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      };
      views[i] = img[i].view;
      clears[i].color = (VkClearColorValue){
         .float32 = { 0.0f, 0.0f, 0.0f, 1.0f },
      };
      copy_images[i] = img[i].image;
   }
   VkSubpassDescription sub = {
      .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
      .colorAttachmentCount = nrt, .pColorAttachments = ref,
   };
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = nrt, .pAttachments = att,
      .subpassCount = 1, .pSubpasses = &sub,
   };
   VkResult r = vkCreateRenderPass(v->dev, &rpci, NULL, &rp);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateRenderPass (mrt) -> VkResult %d\n", (int)r);
      return 0;
   }

   VkFramebufferCreateInfo fbci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = rp, .attachmentCount = nrt, .pAttachments = views,
      .width = BIG, .height = BIG, .layers = 1,
   };
   r = vkCreateFramebuffer(v->dev, &fbci, NULL, &fb);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateFramebuffer (mrt) -> VkResult %d\n", (int)r);
      return 0;
   }

   struct pipeline_cfg cfg = pipeline_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, BIG, BIG);
   cfg.color_count = nrt;
   if (!create_pipeline(v, rp, &cfg, &pl, &pipe))
      return 0;

   int ok = draw_and_read(v, rp, fb, pipe, pl, BIG, BIG,
                          copy_images, nrt, clears, nrt, 3,
                          NULL, 0, 0, out);

   vkDestroyPipeline(v->dev, pipe, NULL);
   vkDestroyPipelineLayout(v->dev, pl, NULL);
   vkDestroyFramebuffer(v->dev, fb, NULL);
   vkDestroyRenderPass(v->dev, rp, NULL);
   for (uint32_t i = 0; i < nrt; i++)
      destroy_image(v->dev, &img[i]);
   return ok;
}

static const uint8_t *
pixel_at(const uint8_t *px, uint32_t width, uint32_t x, uint32_t y)
{
   return px + ((size_t)y * width + x) * 4;
}

static bool
is_white(const uint8_t *p)
{
   return p[0] == 255 && p[1] == 255 && p[2] == 255 && p[3] == 255;
}

static bool
is_clear(const uint8_t *p)
{
   return p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 255;
}

static int
check_msaa(const uint8_t *px)
{
   unsigned edge = pixel_at(px, WIDTH, WIDTH / 2, HEIGHT / 2)[0];
   int ok = 1;

   for (uint32_t y = 0; y < HEIGHT; y++) {
      for (uint32_t x = 0; x < WIDTH; x++) {
         const uint8_t *p = pixel_at(px, WIDTH, x, y);
         if (x < WIDTH / 2) {
            if (p[0] || p[1] || p[2] || p[3] != 255) ok = 0;
         } else if (x > WIDTH / 2) {
            if (!is_white(p)) ok = 0;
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
         const uint8_t *p = pixel_at(px, WIDTH, x, y);
         if (is_white(p)) {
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
         const uint8_t *p = pixel_at(px, WIDTH, x, y);
         if (is_white(p)) {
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

static int
check_clip_near(const uint8_t *px)
{
   unsigned clear = 0, lit = 0, bad = 0;
   for (uint32_t y = 0; y < BIG; y++) {
      for (uint32_t x = 0; x < BIG; x++) {
         const uint8_t *p = pixel_at(px, BIG, x, y);
         bool white = is_white(p);
         bool bg = is_clear(p);
         if (!white && !bg) bad++;
         if (x + y <= 1u) {
            if (bg) clear++; else bad++;
         } else if (x + y >= 8u) {
            if (white) lit++; else bad++;
         }
      }
   }
   int ok = !bad && clear > 0 && lit > 0;
   if (!ok) {
      printf("clip near: FAILED (clear=%u lit=%u bad=%u)\n", clear, lit, bad);
      return 0;
   }
   printf("clip near: PASSED (clipped corner clear=%u, filled=%u)\n",
          clear, lit);
   return 1;
}

static int
check_clip_view(const uint8_t *px)
{
   unsigned clear = 0, lit = 0, bad = 0;
   for (uint32_t y = 0; y < BIG; y++) {
      for (uint32_t x = 0; x < BIG; x++) {
         const uint8_t *p = pixel_at(px, BIG, x, y);
         bool white = is_white(p);
         bool bg = is_clear(p);
         if (!white && !bg) bad++;
         if (x + y <= 12u) {
            if (white) lit++; else bad++;
         } else if (x + y >= 18u) {
            if (bg) clear++; else bad++;
         }
      }
   }
   int ok = !bad && clear > 0 && lit > 0;
   if (!ok) {
      printf("clip view: FAILED (clear=%u lit=%u bad=%u)\n", clear, lit, bad);
      return 0;
   }
   printf("clip view: PASSED (oversized triangle clipped, lit=%u clear=%u)\n",
          lit, clear);
   return 1;
}

static int
check_edge_empty(const uint8_t *px)
{
   unsigned clear = 0, bad = 0;
   for (uint32_t y = 0; y < BIG; y++) {
      for (uint32_t x = 0; x < BIG; x++) {
         const uint8_t *p = pixel_at(px, BIG, x, y);
         if (is_clear(p)) clear++; else bad++;
      }
   }
   int ok = !bad && clear == BIG * BIG;
   if (!ok) {
      printf("edge empty: FAILED (clear=%u bad=%u)\n", clear, bad);
      return 0;
   }
   printf("edge empty: PASSED (degenerate/offscreen triangles left %u pixels clear)\n",
          clear);
   return 1;
}

static int
check_edge_full(const uint8_t *px)
{
   unsigned lit = 0, bad = 0;
   for (uint32_t y = 0; y < BIG; y++) {
      for (uint32_t x = 0; x < BIG; x++) {
         const uint8_t *p = pixel_at(px, BIG, x, y);
         if (is_white(p)) lit++; else bad++;
      }
   }
   int ok = !bad && lit == BIG * BIG;
   if (!ok) {
      printf("edge full: FAILED (lit=%u bad=%u)\n", lit, bad);
      return 0;
   }
   printf("edge full: PASSED (full-viewport triangle covered all %u pixels)\n",
          lit);
   return 1;
}

static int
check_all_white(const uint8_t *px, uint32_t w, uint32_t h,
                const char *what, float value)
{
   unsigned lit = 0, bad = 0;
   for (uint32_t y = 0; y < h; y++) {
      for (uint32_t x = 0; x < w; x++) {
         const uint8_t *p = pixel_at(px, w, x, y);
         if (is_white(p)) lit++; else bad++;
      }
   }
   int ok = !bad && lit == w * h;
   if (!ok) {
      printf("limits %s: FAILED (value=%.1f lit=%u bad=%u)\n",
             what, value, lit, bad);
      return 0;
   }
   printf("limits %s: PASSED (value=%.1f covered all %ux%u pixels)\n",
          what, value, w, h);
   return 1;
}

static int
check_depth(const uint8_t *px)
{
   const uint8_t *c = pixel_at(px, BIG, BIG / 2, BIG / 2);
   const uint8_t *corner = pixel_at(px, BIG, 0, 0);
   bool center_ok = c[0] <= 8 && c[1] <= 8 && c[2] >= 245 && c[3] >= 245;
   bool corner_ok = is_clear(corner);
   int ok = center_ok && corner_ok;
   if (!ok) {
      printf("depth: FAILED (centre=%u,%u,%u,%u corner=%u,%u,%u,%u)\n",
             c[0], c[1], c[2], c[3], corner[0], corner[1], corner[2], corner[3]);
      return 0;
   }
   printf("depth: PASSED (near blue survived far red, centre=%u,%u,%u)\n",
          c[0], c[1], c[2]);
   return 1;
}

static int
check_blend(const uint8_t *px)
{
   const uint8_t *c = pixel_at(px, BIG, BIG / 2, BIG / 2);
   const uint8_t *corner = pixel_at(px, BIG, 0, 0);
   bool blend_ok = c[0] >= 125 && c[0] <= 130 && c[1] == 0 &&
                   c[2] >= 125 && c[2] <= 130 &&
                   c[3] >= 125 && c[3] <= 130;
   bool clear_ok = corner[0] == 0 && corner[1] == 0 &&
                   corner[2] == 255 && corner[3] == 255;
   int ok = blend_ok && clear_ok;
   if (!ok) {
      printf("blend: FAILED (centre=%u,%u,%u,%u corner=%u,%u,%u,%u)\n",
             c[0], c[1], c[2], c[3], corner[0], corner[1], corner[2], corner[3]);
      return 0;
   }
   printf("blend: PASSED (src*0.5+dst*0.5 centre=%u,%u,%u,%u)\n",
          c[0], c[1], c[2], c[3]);
   return 1;
}

static int
check_mrt(const uint8_t *rt0, const uint8_t *rt1,
          const uint8_t *rt2, const uint8_t *rt3)
{
   const uint8_t *rt[MAX_TARGETS] = { rt0, rt1, rt2, rt3 };
   static const uint8_t expect[MAX_TARGETS][4] = {
      { 255, 0, 0, 255 },
      { 0, 255, 0, 255 },
      { 0, 0, 255, 255 },
      { 255, 255, 0, 255 },
   };
   int ok = 1;
   for (uint32_t r = 0; r < MAX_TARGETS; r++) {
      const uint8_t *c = pixel_at(rt[r], BIG, BIG / 2, BIG / 2);
      const uint8_t *corner = pixel_at(rt[r], BIG, 0, 0);
      if (memcmp(c, expect[r], 4) != 0 || !is_clear(corner)) {
         printf("mrt: FAILED RT%u centre=%u,%u,%u,%u corner=%u,%u,%u,%u\n",
                r, c[0], c[1], c[2], c[3],
                corner[0], corner[1], corner[2], corner[3]);
         ok = 0;
      }
   }
   if (ok)
      printf("mrt: PASSED (4 distinct render targets, all corners clear)\n");
   return ok;
}

enum {
   SH_MSAA_VERT = 0,
   SH_POINT_VERT,
   SH_LINE_VERT,
   SH_SOLID_FRAG,
   SH_CLIP_VERT,
   SH_CLIP_VIEW_VERT,
   SH_EDGE_EMPTY_VERT,
   SH_EDGE_FULL_VERT,
   SH_POINT_LIMIT_VERT,
   SH_LINE_LIMIT_VERT,
   SH_TRI_VERT,
   SH_DEPTH_VERT,
   SH_DEPTH_FRAG,
   SH_BLEND_FRAG,
   SH_MRT_FRAG,
   SH_COUNT
};

static void
usage(const char *prog)
{
   fprintf(stderr,
      "usage: %s msaa.vert.spv point.vert.spv line.vert.spv solid.frag.spv "
      "clip.vert.spv clip_view.vert.spv edge_empty.vert.spv edge_full.vert.spv "
      "point_limit.vert.spv line_limit.vert.spv tri.vert.spv "
      "depth.vert.spv depth.frag.spv blend.frag.spv mrt.frag.spv "
      "[all|msaa|point|line|clip|edge|limits|depth|blend|mrt]\n",
      prog);
}

int
main(int argc, char **argv)
{
   if (argc < 1 + SH_COUNT || argc > 2 + SH_COUNT) {
      usage(argv[0]);
      return 1;
   }
   const char *mode = argc > 1 + SH_COUNT ? argv[1 + SH_COUNT] : "all";
   bool do_msaa = !strcmp(mode, "all") || !strcmp(mode, "msaa");
   bool do_point = !strcmp(mode, "all") || !strcmp(mode, "point");
   bool do_line = !strcmp(mode, "all") || !strcmp(mode, "line");
   bool do_clip = !strcmp(mode, "all") || !strcmp(mode, "clip");
   bool do_edge = !strcmp(mode, "all") || !strcmp(mode, "edge");
   bool do_limits = !strcmp(mode, "all") || !strcmp(mode, "limits");
   bool do_depth = !strcmp(mode, "all") || !strcmp(mode, "depth");
   bool do_blend = !strcmp(mode, "all") || !strcmp(mode, "blend");
   bool do_mrt = !strcmp(mode, "all") || !strcmp(mode, "mrt");
   if (!do_msaa && !do_point && !do_line && !do_clip && !do_edge &&
       !do_limits && !do_depth && !do_blend && !do_mrt) {
      fprintf(stderr, "FAILED: unknown mode %s\n", mode);
      return 1;
   }

   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vortexpipe-raster-features",
      .apiVersion = VK_API_VERSION_1_4,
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

   struct vk_state v = {
      .dev = dev, .queue = queue, .qf = qf, .limits = props.limits,
   };
   vkGetPhysicalDeviceMemoryProperties(pd, &v.mp);

   VkShaderModule sm[SH_COUNT];
   memset(sm, 0, sizeof(sm));
   for (uint32_t i = 0; i < SH_COUNT; i++) {
      sm[i] = load_module(dev, argv[1 + i]);
      if (!sm[i]) return 1;
   }

   static uint8_t px[MAX_TARGETS][MAX_BYTES];
   int ok = 1;

   if (do_msaa) {
      if (render_msaa(&v, sm[SH_MSAA_VERT], sm[SH_SOLID_FRAG], px[0]))
         ok &= check_msaa(px[0]);
      else
         ok = 0;
   }
   if (do_point) {
      struct simple_desc d = simple_desc(sm[SH_POINT_VERT], sm[SH_SOLID_FRAG],
         VK_PRIMITIVE_TOPOLOGY_POINT_LIST, WIDTH, HEIGHT, 1);
      if (render_simple(&v, &d, px[0]))
         ok &= check_point(px[0]);
      else
         ok = 0;
   }
   if (do_line) {
      struct simple_desc d = simple_desc(sm[SH_LINE_VERT], sm[SH_SOLID_FRAG],
         VK_PRIMITIVE_TOPOLOGY_LINE_LIST, WIDTH, HEIGHT, 2);
      d.line_width = 6.0f;
      if (render_simple(&v, &d, px[0]))
         ok &= check_line(px[0]);
      else
         ok = 0;
   }
   if (do_clip) {
      struct simple_desc d = simple_desc(sm[SH_CLIP_VERT], sm[SH_SOLID_FRAG],
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, BIG, BIG, 3);
      if (render_simple(&v, &d, px[0]))
         ok &= check_clip_near(px[0]);
      else
         ok = 0;
      d = simple_desc(sm[SH_CLIP_VIEW_VERT], sm[SH_SOLID_FRAG],
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, BIG, BIG, 3);
      if (render_simple(&v, &d, px[0]))
         ok &= check_clip_view(px[0]);
      else
         ok = 0;
   }
   if (do_edge) {
      struct simple_desc d = simple_desc(sm[SH_EDGE_EMPTY_VERT], sm[SH_SOLID_FRAG],
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, BIG, BIG, 9);
      if (render_simple(&v, &d, px[0]))
         ok &= check_edge_empty(px[0]);
      else
         ok = 0;
      d = simple_desc(sm[SH_EDGE_FULL_VERT], sm[SH_SOLID_FRAG],
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, BIG, BIG, 3);
      if (render_simple(&v, &d, px[0]))
         ok &= check_edge_full(px[0]);
      else
         ok = 0;
   }
   if (do_limits) {
      float lwidth = v.limits.lineWidthRange[1];
      struct simple_desc d = simple_desc(sm[SH_LINE_LIMIT_VERT], sm[SH_SOLID_FRAG],
         VK_PRIMITIVE_TOPOLOGY_LINE_LIST, LIMIT_W, LIMIT_H, 2);
      d.line_width = lwidth;
      if (render_simple(&v, &d, px[0]))
         ok &= check_all_white(px[0], LIMIT_W, LIMIT_H, "line", lwidth);
      else
         ok = 0;

      float psize = v.limits.pointSizeRange[1];
      if (!(psize >= 1.0f)) psize = 1.0f;
      d = simple_desc(sm[SH_POINT_LIMIT_VERT], sm[SH_SOLID_FRAG],
         VK_PRIMITIVE_TOPOLOGY_POINT_LIST, LIMIT_W, LIMIT_H, 1);
      d.push_data = &psize;
      d.push_size = sizeof(psize);
      d.push_stages = VK_SHADER_STAGE_VERTEX_BIT;
      if (render_simple(&v, &d, px[0]))
         ok &= check_all_white(px[0], LIMIT_W, LIMIT_H, "point", psize);
      else
         ok = 0;
   }
   if (do_depth) {
      struct simple_desc d = simple_desc(sm[SH_DEPTH_VERT], sm[SH_DEPTH_FRAG],
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, BIG, BIG, 6);
      d.depth_enable = VK_TRUE;
      d.clear_count = 2;
      d.clears[1].depthStencil.depth = 1.0f;
      d.clears[1].depthStencil.stencil = 0;
      if (render_simple(&v, &d, px[0]))
         ok &= check_depth(px[0]);
      else
         ok = 0;
   }
   if (do_blend) {
      struct simple_desc d = simple_desc(sm[SH_TRI_VERT], sm[SH_BLEND_FRAG],
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, BIG, BIG, 3);
      d.blend = VK_TRUE;
      d.clears[0].color = (VkClearColorValue){
         .float32 = { 0.0f, 0.0f, 1.0f, 1.0f },
      };
      if (render_simple(&v, &d, px[0]))
         ok &= check_blend(px[0]);
      else
         ok = 0;
   }
   if (do_mrt) {
      uint8_t *mrt_out[MAX_TARGETS] = { px[0], px[1], px[2], px[3] };
      if (render_mrt(&v, sm[SH_TRI_VERT], sm[SH_MRT_FRAG], mrt_out))
         ok &= check_mrt(px[0], px[1], px[2], px[3]);
      else
         ok = 0;
   }

   for (uint32_t i = 0; i < SH_COUNT; i++)
      if (sm[i]) vkDestroyShaderModule(dev, sm[i], NULL);
   vkDestroyDevice(dev, NULL);
   vkDestroyInstance(inst, NULL);

   if (!ok) {
      printf("FAILED\n");
      return 1;
   }
   printf("PASSED\n");
   return 0;
}

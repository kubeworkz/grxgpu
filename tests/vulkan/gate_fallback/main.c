/*
 * Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 *
 * Focused fallback-gate test for vortexpipe on SimX.  Each case sets one
 * state that vortexpipe cannot encode on the Vortex fixed-function path, so
 * the draw must take the llvmpipe fallback and still produce correct pixels:
 *
 *   anisotropy    -- 4:1 minified striped texture with maxAnisotropy=16
 *   mirror-clamp  -- negative u with MIRROR_CLAMP_TO_EDGE (reflected texel)
 *   depth-clamp   -- triangle behind the near plane with depthClampEnable
 *   depth-bias    -- equal-depth GREATER test rescued by positive depth bias
 *   sample-mask   -- 4x MSAA full-screen draw with sampleMask 0x3
 *   unnormalized  -- sampler with unnormalizedCoordinates at texel (2.5, 0.5)
 *   minmax        -- MIN sampler reduction over a 2x2 linear footprint
 *   alpha-to-cov  -- 4x MSAA draw with alphaToCoverage and alpha=0.5
 *   alpha-to-one  -- 4x MSAA draw with alphaToOne and alpha=0.5
 *   src1-blend    -- dual-source SRC1_COLOR/SRC1_ALPHA blend factor
 *   wireframe     -- polygonMode LINE (non-solid fill)
 *   depth-clip    -- depthClipEnable=false extension state
 *   zero-to-one   -- negativeOneToOne depth clip control (clip_halfz=false)
 *   discard       -- rasterizerDiscardEnable=true
 *   provoking     -- last-vertex provoking vertex (flatshade_first=false)
 *   unclamped     -- EXT_depth_range_unrestricted on a float depth target
 *
 * The Makefile runs with STRICT=0 and VORTEXPIPE_ATTRIB=1 and asserts the
 * driver reports draws=0/18 for the main device and draws=0/1 for the
 * extension device, so no case can pass by silently running on the device
 * path with the unsupported state ignored.
 *
 * Alpha test and user clip planes are not testable through Vulkan: Vulkan
 * has no fixed-function alpha test or user clip planes, and lavapipe never
 * sets those Gallium fields. Vortexpipe therefore has no fallback gate for
 * them.
 */

#include <vulkan/vulkan.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH        16u
#define HEIGHT       16u
#define FORMAT       VK_FORMAT_R8G8B8A8_UNORM
#define DEPTH_FORMAT VK_FORMAT_D16_UNORM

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

struct tex_res {
   struct vk_image img;
   VkSampler sampler;
   VkDescriptorSetLayout dsl;
   VkDescriptorPool pool;
   VkDescriptorSet dset;
   VkBuffer stage;
   VkDeviceMemory stage_mem;
   uint32_t width, height;
};

struct render_cfg {
   VkShaderModule vs, fs;
   VkPrimitiveTopology topology;
   uint32_t width, height;
   uint32_t vertex_count;
   VkSampleCountFlagBits samples;
   const VkSampleMask *sample_mask;
   VkBool32 depth_enable;
   float depth_clear;
   VkBool32 depth_test;
   VkBool32 depth_write;
   VkCompareOp depth_op;
   VkBool32 depth_clamp;
   VkBool32 depth_bias;
   float bias_constant, bias_slope, bias_clamp;
   VkFormat depth_format;
   VkPolygonMode polygon_mode;
   VkBool32 rasterizer_discard;
   VkBool32 alpha_to_coverage;
   VkBool32 alpha_to_one;
   VkBool32 blend_enable;
   VkBlendFactor src_color_factor, dst_color_factor;
   VkBlendFactor src_alpha_factor, dst_alpha_factor;
   VkBool32 depth_clip_disable;
   VkBool32 depth_negative_one_to_one;
   VkBool32 provoking_last;
   struct tex_res *tex;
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

static int
create_texture(struct vk_state *v, struct tex_res *t,
               uint32_t w, uint32_t h, const uint8_t *pixels,
               const VkSamplerCreateInfo *sci)
{
   memset(t, 0, sizeof(*t));
   t->width = w;
   t->height = h;

   if (!create_image(v, w, h, FORMAT, VK_IMAGE_ASPECT_COLOR_BIT,
                     VK_SAMPLE_COUNT_1_BIT,
                     VK_IMAGE_USAGE_SAMPLED_BIT |
                     VK_IMAGE_USAGE_TRANSFER_DST_BIT, &t->img))
      return 0;
   CHECK(vkCreateSampler(v->dev, sci, NULL, &t->sampler));

   const VkDeviceSize bytes = (VkDeviceSize)w * h * 4;
   VkBufferCreateInfo sbci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = bytes, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
   };
   CHECK(vkCreateBuffer(v->dev, &sbci, NULL, &t->stage));
   VkMemoryRequirements smr;
   vkGetBufferMemoryRequirements(v->dev, t->stage, &smr);
   uint32_t smt = find_mem(&v->mp, smr.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (smt == UINT32_MAX) {
      fprintf(stderr, "FAILED: no staging memory\n");
      return 0;
   }
   VkMemoryAllocateInfo smai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = smr.size, .memoryTypeIndex = smt,
   };
   CHECK(vkAllocateMemory(v->dev, &smai, NULL, &t->stage_mem));
   CHECK(vkBindBufferMemory(v->dev, t->stage, t->stage_mem, 0));
   void *sp;
   CHECK(vkMapMemory(v->dev, t->stage_mem, 0, bytes, 0, &sp));
   memcpy(sp, pixels, bytes);
   vkUnmapMemory(v->dev, t->stage_mem);

   VkDescriptorSetLayoutBinding dslb = {
      .binding = 0,
      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .descriptorCount = 1,
      .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
   };
   VkDescriptorSetLayoutCreateInfo dslci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 1, .pBindings = &dslb,
   };
   CHECK(vkCreateDescriptorSetLayout(v->dev, &dslci, NULL, &t->dsl));

   VkDescriptorPoolSize dps = {
      .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
   };
   VkDescriptorPoolCreateInfo dpci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &dps,
   };
   CHECK(vkCreateDescriptorPool(v->dev, &dpci, NULL, &t->pool));

   VkDescriptorSetAllocateInfo dsai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = t->pool, .descriptorSetCount = 1,
      .pSetLayouts = &t->dsl,
   };
   CHECK(vkAllocateDescriptorSets(v->dev, &dsai, &t->dset));

   VkDescriptorImageInfo dii = {
      .sampler = t->sampler, .imageView = t->img.view,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
   VkWriteDescriptorSet wds = {
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstSet = t->dset, .dstBinding = 0, .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .pImageInfo = &dii,
   };
   vkUpdateDescriptorSets(v->dev, 1, &wds, 0, NULL);
   return 1;
}

static void
destroy_texture(VkDevice dev, struct tex_res *t)
{
   if (t->pool) vkDestroyDescriptorPool(dev, t->pool, NULL);
   if (t->dsl) vkDestroyDescriptorSetLayout(dev, t->dsl, NULL);
   if (t->sampler) vkDestroySampler(dev, t->sampler, NULL);
   if (t->stage) vkDestroyBuffer(dev, t->stage, NULL);
   if (t->stage_mem) vkFreeMemory(dev, t->stage_mem, NULL);
   destroy_image(dev, &t->img);
   memset(t, 0, sizeof(*t));
}

static int
create_pipeline(struct vk_state *v, VkRenderPass rp, const struct render_cfg *c,
                VkPipelineLayout *layout_out, VkPipeline *pipe_out)
{
   VkDescriptorSetLayout dsl = c->tex ? c->tex->dsl : VK_NULL_HANDLE;
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = c->tex ? 1 : 0,
      .pSetLayouts = c->tex ? &dsl : NULL,
   };
   CHECK(vkCreatePipelineLayout(v->dev, &plci, NULL, layout_out));

   VkPipelineShaderStageCreateInfo stages[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = c->vs, .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = c->fs, .pName = "main" },
   };
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
   };
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = c->topology,
   };
   VkViewport vp = { 0, 0, (float)c->width, (float)c->height, 0.0f, 1.0f };
   VkRect2D sc = { { 0, 0 }, { c->width, c->height } };
   VkPipelineViewportStateCreateInfo vps = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .pViewports = &vp,
      .scissorCount = 1, .pScissors = &sc,
   };
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .depthClampEnable = c->depth_clamp,
      .rasterizerDiscardEnable = c->rasterizer_discard,
      .polygonMode = c->polygon_mode, .cullMode = VK_CULL_MODE_NONE,
      .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
      .depthBiasEnable = c->depth_bias,
      .depthBiasConstantFactor = c->bias_constant,
      .depthBiasSlopeFactor = c->bias_slope,
      .depthBiasClamp = c->bias_clamp,
      .lineWidth = 1.0f,
   };
   VkPipelineRasterizationDepthClipStateCreateInfoEXT dc = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_DEPTH_CLIP_STATE_CREATE_INFO_EXT,
      .depthClipEnable = VK_FALSE,
   };
   if (c->depth_clip_disable) {
      dc.pNext = rs.pNext;
      rs.pNext = &dc;
   }
   VkPipelineRasterizationProvokingVertexStateCreateInfoEXT pv = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT,
      .provokingVertexMode = VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT,
   };
   if (c->provoking_last) {
      pv.pNext = rs.pNext;
      rs.pNext = &pv;
   }
   VkPipelineViewportDepthClipControlCreateInfoEXT vd = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT,
      .negativeOneToOne = VK_TRUE,
   };
   if (c->depth_negative_one_to_one) {
      vd.pNext = vps.pNext;
      vps.pNext = &vd;
   }
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = c->samples,
      .sampleShadingEnable = VK_FALSE,
      .pSampleMask = c->sample_mask,
      .alphaToCoverageEnable = c->alpha_to_coverage,
      .alphaToOneEnable = c->alpha_to_one,
   };
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = c->depth_test,
      .depthWriteEnable = c->depth_write,
      .depthCompareOp = c->depth_op,
   };
   VkPipelineColorBlendAttachmentState cba = {
      .blendEnable = c->blend_enable,
      .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
   };
   if (c->blend_enable) {
      cba.srcColorBlendFactor = c->src_color_factor;
      cba.dstColorBlendFactor = c->dst_color_factor;
      cba.colorBlendOp = VK_BLEND_OP_ADD;
      cba.srcAlphaBlendFactor = c->src_alpha_factor;
      cba.dstAlphaBlendFactor = c->dst_alpha_factor;
      cba.alphaBlendOp = VK_BLEND_OP_ADD;
   }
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
      .pDepthStencilState =
         (c->depth_test || c->depth_write) ? &ds : NULL,
      .layout = *layout_out, .renderPass = rp, .subpass = 0,
   };
   CHECK(vkCreateGraphicsPipelines(v->dev, VK_NULL_HANDLE, 1, &gpci, NULL,
                                   pipe_out));
   return 1;
}

static int
render_case(struct vk_state *v, const struct render_cfg *c, uint8_t *out)
{
   struct vk_image color = { 0 }, resolve = { 0 }, depth = { 0 };
   VkRenderPass rp = VK_NULL_HANDLE;
   VkFramebuffer fb = VK_NULL_HANDLE;
   VkPipelineLayout pl = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;
   VkBuffer rb = VK_NULL_HANDLE;
   VkDeviceMemory bmem = VK_NULL_HANDLE;
   VkCommandPool cp = VK_NULL_HANDLE;
   int ok = 0;
   const bool msaa = c->samples != VK_SAMPLE_COUNT_1_BIT;

   if (!msaa) {
      if (!create_image(v, c->width, c->height, FORMAT,
                        VK_IMAGE_ASPECT_COLOR_BIT, VK_SAMPLE_COUNT_1_BIT,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &color))
         goto done;
   } else {
      if (!create_image(v, c->width, c->height, FORMAT,
                        VK_IMAGE_ASPECT_COLOR_BIT, c->samples,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, &color))
         goto done;
      if (!create_image(v, c->width, c->height, FORMAT,
                        VK_IMAGE_ASPECT_COLOR_BIT, VK_SAMPLE_COUNT_1_BIT,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &resolve))
         goto done;
   }
   if (c->depth_enable) {
      if (!create_image(v, c->width, c->height, c->depth_format,
                        VK_IMAGE_ASPECT_DEPTH_BIT, VK_SAMPLE_COUNT_1_BIT,
                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, &depth))
         goto done;
   }

   VkAttachmentDescription att[3];
   VkAttachmentReference cref, rref, dref;
   VkImageView views[3];
   uint32_t nat = 0;
   uint32_t depth_index = 0;
   memset(att, 0, sizeof(att));
   att[nat++] = (VkAttachmentDescription){
      .format = FORMAT, .samples = c->samples,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = msaa ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                          : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
   };
   cref = (VkAttachmentReference){
      .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
   };
   views[0] = color.view;
   if (msaa) {
      att[nat] = (VkAttachmentDescription){
         .format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT,
         .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      };
      rref = (VkAttachmentReference){
         .attachment = nat, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      };
      views[nat++] = resolve.view;
   }
   if (c->depth_enable) {
      att[nat] = (VkAttachmentDescription){
         .format = c->depth_format, .samples = VK_SAMPLE_COUNT_1_BIT,
         .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      };
      depth_index = nat;
      dref = (VkAttachmentReference){
         .attachment = nat,
         .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      };
      views[nat++] = depth.view;
   }

   VkSubpassDescription sub = {
      .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
      .colorAttachmentCount = 1, .pColorAttachments = &cref,
      .pResolveAttachments = msaa ? &rref : NULL,
      .pDepthStencilAttachment = c->depth_enable ? &dref : NULL,
   };
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = nat, .pAttachments = att,
      .subpassCount = 1, .pSubpasses = &sub,
   };
   CHECK(vkCreateRenderPass(v->dev, &rpci, NULL, &rp));

   VkFramebufferCreateInfo fbci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = rp, .attachmentCount = nat, .pAttachments = views,
      .width = c->width, .height = c->height, .layers = 1,
   };
   CHECK(vkCreateFramebuffer(v->dev, &fbci, NULL, &fb));

   if (!create_pipeline(v, rp, c, &pl, &pipe))
      goto done;

   const VkDeviceSize bytes = (VkDeviceSize)c->width * c->height * 4;
   VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = bytes, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
   };
   CHECK(vkCreateBuffer(v->dev, &bci, NULL, &rb));
   VkMemoryRequirements bmr;
   vkGetBufferMemoryRequirements(v->dev, rb, &bmr);
   uint32_t bmt = find_mem(&v->mp, bmr.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (bmt == UINT32_MAX) {
      fprintf(stderr, "FAILED: no host memory\n");
      goto done;
   }
   VkMemoryAllocateInfo bmai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = bmr.size, .memoryTypeIndex = bmt,
   };
   CHECK(vkAllocateMemory(v->dev, &bmai, NULL, &bmem));
   CHECK(vkBindBufferMemory(v->dev, rb, bmem, 0));

   VkCommandPoolCreateInfo cmpci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = v->qf,
   };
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

   if (c->tex) {
      VkImageMemoryBarrier to_dst = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .image = c->tex->img.image,
         .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
         .srcAccessMask = 0, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      };
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                           0, NULL, 0, NULL, 1, &to_dst);
      VkBufferImageCopy tcopy = {
         .imageSubresource = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                               .layerCount = 1 },
         .imageExtent = { c->tex->width, c->tex->height, 1 },
      };
      vkCmdCopyBufferToImage(cmd, c->tex->stage, c->tex->img.image,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &tcopy);
      VkImageMemoryBarrier to_read = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
         .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .image = c->tex->img.image,
         .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
         .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
      };
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                           0, NULL, 0, NULL, 1, &to_read);
   }

   VkClearValue clears[3];
   memset(clears, 0, sizeof(clears));
   clears[0].color = (VkClearColorValue){ .float32 = { 0.0f, 0.0f, 0.0f, 1.0f } };
   if (c->depth_enable)
      clears[depth_index].depthStencil = (VkClearDepthStencilValue){
         .depth = c->depth_clear, .stencil = 0,
      };
   VkRenderPassBeginInfo rpbi = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
      .renderPass = rp, .framebuffer = fb,
      .renderArea = { { 0, 0 }, { c->width, c->height } },
      .clearValueCount = nat, .pClearValues = clears,
   };
   vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   if (c->tex)
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl,
                              0, 1, &c->tex->dset, 0, NULL);
   vkCmdDraw(cmd, c->vertex_count, 1, 0, 0);
   vkCmdEndRenderPass(cmd);

   VkImage copy_img = msaa ? resolve.image : color.image;
   VkBufferImageCopy region = {
      .imageSubresource = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                            .layerCount = 1 },
      .imageExtent = { c->width, c->height, 1 },
   };
   vkCmdCopyImageToBuffer(cmd, copy_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          rb, 1, &region);
   CHECK(vkEndCommandBuffer(cmd));

   VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1, .pCommandBuffers = &cmd,
   };
   CHECK(vkQueueSubmit(v->queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(v->queue));

   uint8_t *px;
   CHECK(vkMapMemory(v->dev, bmem, 0, bytes, 0, (void **)&px));
   memcpy(out, px, bytes);
   vkUnmapMemory(v->dev, bmem);
   ok = 1;

done:
   if (cp) vkDestroyCommandPool(v->dev, cp, NULL);
   if (bmem) vkFreeMemory(v->dev, bmem, NULL);
   if (rb) vkDestroyBuffer(v->dev, rb, NULL);
   if (pipe) vkDestroyPipeline(v->dev, pipe, NULL);
   if (pl) vkDestroyPipelineLayout(v->dev, pl, NULL);
   if (fb) vkDestroyFramebuffer(v->dev, fb, NULL);
   if (rp) vkDestroyRenderPass(v->dev, rp, NULL);
   destroy_image(v->dev, &depth);
   destroy_image(v->dev, &resolve);
   destroy_image(v->dev, &color);
   return ok;
}

static struct render_cfg
base_cfg(VkShaderModule vs, VkShaderModule fs, VkPrimitiveTopology topo,
         uint32_t vertices)
{
   struct render_cfg c;
   memset(&c, 0, sizeof(c));
   c.vs = vs;
   c.fs = fs;
   c.topology = topo;
   c.width = WIDTH;
   c.height = HEIGHT;
   c.vertex_count = vertices;
   c.samples = VK_SAMPLE_COUNT_1_BIT;
   c.depth_op = VK_COMPARE_OP_LESS;
   c.depth_format = DEPTH_FORMAT;
   c.polygon_mode = VK_POLYGON_MODE_FILL;
   c.src_color_factor = VK_BLEND_FACTOR_ONE;
   c.dst_color_factor = VK_BLEND_FACTOR_ZERO;
   c.src_alpha_factor = VK_BLEND_FACTOR_ONE;
   c.dst_alpha_factor = VK_BLEND_FACTOR_ZERO;
   return c;
}

static const uint8_t *
pixel_at(const uint8_t *px, uint32_t x, uint32_t y)
{
   return px + ((size_t)y * WIDTH + x) * 4;
}

static int
case_aniso(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   uint8_t texels[WIDTH * HEIGHT * 4];
   for (uint32_t y = 0; y < HEIGHT; y++) {
      for (uint32_t x = 0; x < WIDTH; x++) {
         uint8_t *p = texels + ((size_t)y * WIDTH + x) * 4;
         if ((x & 1) == 0) { p[0] = 255; p[1] = 0; p[2] = 0; p[3] = 255; }
         else              { p[0] = 0; p[1] = 0; p[2] = 255; p[3] = 255; }
      }
   }
   VkSamplerCreateInfo sci = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .anisotropyEnable = VK_TRUE,
      .maxAnisotropy = v->limits.maxSamplerAnisotropy < 16.0f
                       ? v->limits.maxSamplerAnisotropy : 16.0f,
      .minLod = 0.0f, .maxLod = 0.0f,
   };
   struct tex_res tex;
   if (!create_texture(v, &tex, WIDTH, HEIGHT, texels, &sci))
      return 0;

   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, 4);
   c.tex = &tex;
   uint8_t px[WIDTH * HEIGHT * 4];
   int ok = render_case(v, &c, px);
   destroy_texture(v->dev, &tex);
   if (!ok) return 0;

   const uint8_t *p = pixel_at(px, 2, HEIGHT / 2);
   bool pass = p[0] >= 25 && p[2] >= 25;
   if (!pass) {
      printf("anisotropy: FAILED (centre RGB = %u,%u,%u, expected a red/blue "
             "anisotropic blend)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("anisotropy: PASSED (4:1 minified stripes blended to RGB = %u,%u,%u)\n",
          p[0], p[1], p[2]);
   return 1;
}

static int
case_mirror(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   uint8_t texels[4 * 4 * 4];
   const uint8_t cols[4][4] = {
      {   0, 255,   0, 255 },  /* col 0: clamp-to-edge result (green) */
      { 255,   0,   0, 255 },  /* col 1: mirrored result (red) */
      {   0,   0, 255, 255 },
      { 255, 255, 255, 255 },
   };
   for (uint32_t y = 0; y < 4; y++)
      for (uint32_t x = 0; x < 4; x++)
         memcpy(texels + ((size_t)y * 4 + x) * 4, cols[x], 4);

   VkSamplerCreateInfo sci = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
   };
   struct tex_res tex;
   if (!create_texture(v, &tex, 4, 4, texels, &sci))
      return 0;

   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.tex = &tex;
   uint8_t px[WIDTH * HEIGHT * 4];
   int ok = render_case(v, &c, px);
   destroy_texture(v->dev, &tex);
   if (!ok) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] > 200 && p[1] < 50 && p[2] < 50;
   if (!pass) {
      printf("mirror-clamp: FAILED (centre RGB = %u,%u,%u, expected red "
             "mirrored texel 1)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("mirror-clamp: PASSED (negative u reflected to RGB = %u,%u,%u)\n",
          p[0], p[1], p[2]);
   return 1;
}

static int
case_depth_clamp(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.depth_enable = VK_TRUE;
   c.depth_clear = 1.0f;
   c.depth_test = VK_TRUE;
   c.depth_write = VK_TRUE;
   c.depth_op = VK_COMPARE_OP_LESS;
   c.depth_clamp = VK_TRUE;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] == 255 && p[1] == 255 && p[2] == 255;
   if (!pass) {
      printf("depth-clamp: FAILED (centre RGB = %u,%u,%u, expected white)\n",
             p[0], p[1], p[2]);
      return 0;
   }
   printf("depth-clamp: PASSED (z=-0.5 clamped instead of near-clipped)\n");
   return 1;
}

static int
case_depth_bias(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.depth_enable = VK_TRUE;
   c.depth_clear = 0.5f;
   c.depth_test = VK_TRUE;
   c.depth_write = VK_TRUE;
   c.depth_op = VK_COMPARE_OP_GREATER;
   c.depth_bias = VK_TRUE;
   c.bias_constant = 4.0f;
   c.bias_slope = 0.5f;
   c.bias_clamp = 1.0f;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] == 255 && p[1] == 255 && p[2] == 255;
   if (!pass) {
      printf("depth-bias: FAILED (centre RGB = %u,%u,%u, expected white)\n",
             p[0], p[1], p[2]);
      return 0;
   }
   printf("depth-bias: PASSED (positive bias let GREATER pass at equal z)\n");
   return 1;
}

static int
case_sample_mask(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   VkSampleMask mask = 0x3u;
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.samples = VK_SAMPLE_COUNT_4_BIT;
   c.sample_mask = &mask;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] >= 80 && p[0] <= 180 &&
               p[1] >= 80 && p[1] <= 180 &&
               p[2] >= 80 && p[2] <= 180;
   if (!pass) {
      printf("sample-mask: FAILED (centre RGB = %u,%u,%u, expected about "
             "128 from 2/4 covered samples)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("sample-mask: PASSED (0x3 mask resolved to RGB = %u,%u,%u)\n",
          p[0], p[1], p[2]);
   return 1;
}

static int
case_unnormalized(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   uint8_t texels[4 * 4 * 4];
   const uint8_t cols[4][4] = {
      {   0, 255,   0, 255 },  /* col 0: clamp-to-edge result (green) */
      { 255,   0,   0, 255 },
      {   0,   0, 255, 255 },  /* col 2: unnormalized texel (2, 0) (blue) */
      { 255, 255, 255, 255 },
   };
   for (uint32_t y = 0; y < 4; y++)
      for (uint32_t x = 0; x < 4; x++)
         memcpy(texels + ((size_t)y * 4 + x) * 4, cols[x], 4);

   VkSamplerCreateInfo sci = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .unnormalizedCoordinates = VK_TRUE,
      .minLod = 0.0f, .maxLod = 0.0f,
   };
   struct tex_res tex;
   if (!create_texture(v, &tex, 4, 4, texels, &sci))
      return 0;

   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.tex = &tex;
   uint8_t px[WIDTH * HEIGHT * 4];
   int ok = render_case(v, &c, px);
   destroy_texture(v->dev, &tex);
   if (!ok) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[2] > 200 && p[0] < 50 && p[1] < 50;
   if (!pass) {
      printf("unnormalized: FAILED (centre RGB = %u,%u,%u, expected blue "
             "texel 2 under unnormalized coords)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("unnormalized: PASSED (texel coords resolved to RGB = %u,%u,%u)\n",
          p[0], p[1], p[2]);
   return 1;
}

static int
case_minmax(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   uint8_t texels[2 * 2 * 4];
   const uint8_t cols[4][4] = {
      { 255,   0,   0, 255 },
      {   0, 255,   0, 255 },
      {   0,   0, 255, 255 },
      { 255, 255, 255, 255 },
   };
   for (uint32_t y = 0; y < 2; y++)
      for (uint32_t x = 0; x < 2; x++)
         memcpy(texels + ((size_t)y * 2 + x) * 4, cols[y * 2 + x], 4);

   VkSamplerReductionModeCreateInfo srmci = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO,
      .reductionMode = VK_SAMPLER_REDUCTION_MODE_MIN,
   };
   VkSamplerCreateInfo sci = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .pNext = &srmci,
      .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .minLod = 0.0f, .maxLod = 0.0f,
   };
   struct tex_res tex;
   if (!create_texture(v, &tex, 2, 2, texels, &sci))
      return 0;

   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.tex = &tex;
   uint8_t px[WIDTH * HEIGHT * 4];
   int ok = render_case(v, &c, px);
   destroy_texture(v->dev, &tex);
   if (!ok) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] < 10 && p[1] < 10 && p[2] < 10;
   if (!pass) {
      printf("minmax: FAILED (centre RGB = %u,%u,%u, expected black from "
             "MIN reduction over red/green/blue/white)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("minmax: PASSED (MIN reduction produced RGB = %u,%u,%u)\n",
          p[0], p[1], p[2]);
   return 1;
}

static int
case_alpha_to_coverage(struct vk_state *v, VkShaderModule vs,
                       VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.samples = VK_SAMPLE_COUNT_4_BIT;
   c.alpha_to_coverage = VK_TRUE;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] >= 80 && p[0] <= 180 &&
               p[1] >= 80 && p[1] <= 180 &&
               p[2] >= 80 && p[2] <= 180;
   if (!pass) {
      printf("alpha-to-coverage: FAILED (centre RGB = %u,%u,%u, expected "
             "about 128 from alpha 0.5 coverage)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("alpha-to-coverage: PASSED (alpha 0.5 resolved to RGB = %u,%u,%u)\n",
          p[0], p[1], p[2]);
   return 1;
}

static int
case_alpha_to_one(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.samples = VK_SAMPLE_COUNT_4_BIT;
   c.alpha_to_one = VK_TRUE;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] > 240 && p[1] > 240 && p[2] > 240 && p[3] > 240;
   if (!pass) {
      printf("alpha-to-one: FAILED (centre RGBA = %u,%u,%u,%u, expected "
             "opaque white)\n", p[0], p[1], p[2], p[3]);
      return 0;
   }
   printf("alpha-to-one: PASSED (alpha 0.5 resolved to RGBA = %u,%u,%u,%u)\n",
          p[0], p[1], p[2], p[3]);
   return 1;
}

static int
case_src1_blend(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.blend_enable = VK_TRUE;
   c.src_color_factor = VK_BLEND_FACTOR_SRC1_COLOR;
   c.dst_color_factor = VK_BLEND_FACTOR_ZERO;
   c.src_alpha_factor = VK_BLEND_FACTOR_SRC1_ALPHA;
   c.dst_alpha_factor = VK_BLEND_FACTOR_ZERO;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[1] > 200 && p[0] < 50 && p[2] < 50;
   if (!pass) {
      printf("src1-blend: FAILED (centre RGB = %u,%u,%u, expected green "
             "from dual-source SRC1 output)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("src1-blend: PASSED (SRC1_COLOR blend produced RGB = %u,%u,%u)\n",
          p[0], p[1], p[2]);
   return 1;
}

static int
case_wireframe(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.polygon_mode = VK_POLYGON_MODE_LINE;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, 12, 4);
   bool any_white = false;
   for (uint32_t y = 0; y < HEIGHT; y++) {
      for (uint32_t x = 0; x < WIDTH; x++) {
         const uint8_t *q = pixel_at(px, x, y);
         if (q[0] > 200 && q[1] > 200 && q[2] > 200)
            any_white = true;
      }
   }
   bool pass = p[0] < 50 && p[1] < 50 && p[2] < 50 && any_white;
   if (!pass) {
      printf("wireframe: FAILED (inside RGB = %u,%u,%u, any white edge = %d)\n",
             p[0], p[1], p[2], (int)any_white);
      return 0;
   }
   printf("wireframe: PASSED (LINE mode left interior black and drew edges)\n");
   return 1;
}

static int
case_depth_clip_disable(struct vk_state *v, VkShaderModule vs,
                        VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.depth_enable = VK_TRUE;
   c.depth_clear = 1.0f;
   c.depth_test = VK_TRUE;
   c.depth_write = VK_TRUE;
   c.depth_op = VK_COMPARE_OP_LESS;
   c.depth_clip_disable = VK_TRUE;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] == 255 && p[1] == 255 && p[2] == 255;
   if (!pass) {
      printf("depth-clip-disable: FAILED (centre RGB = %u,%u,%u, expected "
             "white)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("depth-clip-disable: PASSED (z=-0.5 kept with depth clip off)\n");
   return 1;
}

static int
case_depth_zero_to_one(struct vk_state *v, VkShaderModule vs,
                       VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.depth_enable = VK_TRUE;
   c.depth_clear = 1.0f;
   c.depth_test = VK_TRUE;
   c.depth_write = VK_TRUE;
   c.depth_op = VK_COMPARE_OP_LESS;
   c.depth_negative_one_to_one = VK_TRUE;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] == 255 && p[1] == 255 && p[2] == 255;
   if (!pass) {
      printf("depth-zero-one: FAILED (centre RGB = %u,%u,%u, expected "
             "white)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("depth-zero-one: PASSED (-1..1 clip z mapped to depth 0.25)\n");
   return 1;
}

static int
case_rasterizer_discard(struct vk_state *v, VkShaderModule vs,
                        VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.rasterizer_discard = VK_TRUE;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] < 10 && p[1] < 10 && p[2] < 10;
   if (!pass) {
      printf("rasterizer-discard: FAILED (centre RGB = %u,%u,%u, expected "
             "clear black)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("rasterizer-discard: PASSED (draw discarded all fragments)\n");
   return 1;
}

static int
case_provoking_vertex(struct vk_state *v, VkShaderModule vs,
                      VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.provoking_last = VK_TRUE;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[2] > 200 && p[0] < 50 && p[1] < 50;
   if (!pass) {
      printf("provoking-vertex: FAILED (centre RGB = %u,%u,%u, expected "
             "blue from last vertex)\n", p[0], p[1], p[2]);
      return 0;
   }
   printf("provoking-vertex: PASSED (last vertex flat colour = %u,%u,%u)\n",
          p[0], p[1], p[2]);
   return 1;
}

static int
case_unclamped_depth(struct vk_state *v, VkShaderModule vs, VkShaderModule fs)
{
   struct render_cfg c = base_cfg(vs, fs,
      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
   c.depth_enable = VK_TRUE;
   c.depth_format = VK_FORMAT_D32_SFLOAT;
   c.depth_clear = 0.0f;
   c.depth_test = VK_TRUE;
   c.depth_write = VK_TRUE;
   c.depth_op = VK_COMPARE_OP_LESS;
   uint8_t px[WIDTH * HEIGHT * 4];
   if (!render_case(v, &c, px)) return 0;

   const uint8_t *p = pixel_at(px, WIDTH / 2, HEIGHT / 2);
   bool pass = p[0] == 255 && p[1] == 255 && p[2] == 255;
   if (!pass) {
      printf("unclamped-depth: FAILED (centre RGB = %u,%u,%u, expected "
             "white from gl_FragDepth=-0.5 passing LESS 0.0)\n",
             p[0], p[1], p[2]);
      return 0;
   }
   printf("unclamped-depth: PASSED (fragment depth -0.5 stayed unclamped)\n");
   return 1;
}

enum {
   SH_ANISO_VERT = 0,
   SH_MIRROR_VERT,
   SH_FULL_VERT,
   SH_CLAMP_VERT,
   SH_BIAS_VERT,
   SH_SAMPLE_FRAG,
   SH_SOLID_FRAG,
   SH_UNNORM_VERT,
   SH_CENTER_VERT,
   SH_WIRE_VERT,
   SH_FLAT_VERT,
   SH_FLAT_FRAG,
   SH_ALPHA50_FRAG,
   SH_DUAL_FRAG,
   SH_DEPTH_OUT_FRAG,
   SH_COUNT
};

static void
usage(const char *prog)
{
   fprintf(stderr,
      "usage: %s aniso.vert.spv mirror.vert.spv full.vert.spv clamp.vert.spv "
      "bias.vert.spv sample.frag.spv solid.frag.spv unnorm.vert.spv "
      "center.vert.spv wire.vert.spv flat.vert.spv flat.frag.spv "
      "alpha50.frag.spv dual.frag.spv depth_out.frag.spv "
      "[all|aniso|mirror|clamp|bias|mask|unnorm|minmax|a2c|a2one|src1|"
      "wire|clip|zclip|discard|provoke|unclamped]\n", prog);
}

int
main(int argc, char **argv)
{
   if (argc < 1 + SH_COUNT || argc > 2 + SH_COUNT) {
      usage(argv[0]);
      return 1;
   }
   const char *mode = argc > 1 + SH_COUNT ? argv[1 + SH_COUNT] : "all";
   bool all = !strcmp(mode, "all");
   bool do_aniso     = all || !strcmp(mode, "aniso");
   bool do_mirror    = all || !strcmp(mode, "mirror");
   bool do_clamp     = all || !strcmp(mode, "clamp");
   bool do_bias      = all || !strcmp(mode, "bias");
   bool do_mask      = all || !strcmp(mode, "mask");
   bool do_unnorm    = all || !strcmp(mode, "unnorm");
   bool do_minmax    = all || !strcmp(mode, "minmax");
   bool do_a2c       = all || !strcmp(mode, "a2c");
   bool do_a2one     = all || !strcmp(mode, "a2one");
   bool do_src1      = all || !strcmp(mode, "src1");
   bool do_wire      = all || !strcmp(mode, "wire");
   bool do_clip      = all || !strcmp(mode, "clip");
   bool do_zclip     = all || !strcmp(mode, "zclip");
   bool do_discard   = all || !strcmp(mode, "discard");
   bool do_provoke   = all || !strcmp(mode, "provoke");
   bool do_unclamped = all || !strcmp(mode, "unclamped");
   if (!do_aniso && !do_mirror && !do_clamp && !do_bias && !do_mask &&
       !do_unnorm && !do_minmax && !do_a2c && !do_a2one && !do_src1 &&
       !do_wire && !do_clip && !do_zclip && !do_discard && !do_provoke &&
       !do_unclamped) {
      fprintf(stderr, "FAILED: unknown mode %s\n", mode);
      return 1;
   }

   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vortexpipe-gate-fallback",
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
   if (!avail.samplerAnisotropy || !avail.depthClamp ||
       !avail.depthBiasClamp || !avail.fillModeNonSolid ||
       !avail.alphaToOne || !avail.dualSrcBlend) {
      fprintf(stderr, "FAILED: missing required Vulkan features "
             "(aniso=%d clamp=%d bias=%d nonSolid=%d a2one=%d dual=%d)\n",
             avail.samplerAnisotropy, avail.depthClamp,
             avail.depthBiasClamp, avail.fillModeNonSolid, avail.alphaToOne,
             avail.dualSrcBlend);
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
      .depthClamp = VK_TRUE,
      .fillModeNonSolid = VK_TRUE,
      .depthBiasClamp = VK_TRUE,
      .alphaToOne = VK_TRUE,
      .samplerAnisotropy = VK_TRUE,
      .sampleRateShading = VK_TRUE,
      .dualSrcBlend = VK_TRUE,
   };
   VkPhysicalDeviceProvokingVertexFeaturesEXT fprov = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT,
      .provokingVertexLast = VK_TRUE,
   };
   VkPhysicalDeviceDepthClipControlFeaturesEXT fctrl = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT,
      .pNext = &fprov,
      .depthClipControl = VK_TRUE,
   };
   VkPhysicalDeviceDepthClipEnableFeaturesEXT fclip = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT,
      .pNext = &fctrl,
      .depthClipEnable = VK_TRUE,
   };
   VkPhysicalDeviceVulkan12Features f12 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
      .pNext = &fclip,
      .samplerMirrorClampToEdge = VK_TRUE,
      .samplerFilterMinmax = VK_TRUE,
   };
   const char *exts[] = {
      VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME,
      VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME,
      VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME,
   };
   VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .pNext = &f12,
      .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
      .enabledExtensionCount = (uint32_t)(sizeof(exts) / sizeof(exts[0])),
      .ppEnabledExtensionNames = exts,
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

   const char *paths[SH_COUNT] = {
      argv[1], argv[2], argv[3], argv[4], argv[5], argv[6], argv[7],
      argv[8], argv[9], argv[10], argv[11], argv[12], argv[13], argv[14],
      argv[15],
   };
   VkShaderModule sm[SH_COUNT];
   for (int i = 0; i < SH_COUNT; i++) {
      sm[i] = load_module(dev, paths[i]);
      if (!sm[i]) {
         fprintf(stderr, "FAILED: cannot load shader %s\n", paths[i]);
         return 1;
      }
   }

   int rc = 0;
   if (do_aniso &&
       !case_aniso(&v, sm[SH_ANISO_VERT], sm[SH_SAMPLE_FRAG]))
      rc = 1;
   if (do_mirror &&
       !case_mirror(&v, sm[SH_MIRROR_VERT], sm[SH_SAMPLE_FRAG]))
      rc = 1;
   if (do_clamp &&
       !case_depth_clamp(&v, sm[SH_CLAMP_VERT], sm[SH_SOLID_FRAG]))
      rc = 1;
   if (do_bias &&
       !case_depth_bias(&v, sm[SH_BIAS_VERT], sm[SH_SOLID_FRAG]))
      rc = 1;
   if (do_mask &&
       !case_sample_mask(&v, sm[SH_FULL_VERT], sm[SH_SOLID_FRAG]))
      rc = 1;
   if (do_unnorm &&
       !case_unnormalized(&v, sm[SH_UNNORM_VERT], sm[SH_SAMPLE_FRAG]))
      rc = 1;
   if (do_minmax &&
       !case_minmax(&v, sm[SH_CENTER_VERT], sm[SH_SAMPLE_FRAG]))
      rc = 1;
   if (do_a2c &&
       !case_alpha_to_coverage(&v, sm[SH_FULL_VERT], sm[SH_ALPHA50_FRAG]))
      rc = 1;
   if (do_a2one &&
       !case_alpha_to_one(&v, sm[SH_FULL_VERT], sm[SH_ALPHA50_FRAG]))
      rc = 1;
   if (do_src1 &&
       !case_src1_blend(&v, sm[SH_FULL_VERT], sm[SH_DUAL_FRAG]))
      rc = 1;
   if (do_wire &&
       !case_wireframe(&v, sm[SH_WIRE_VERT], sm[SH_SOLID_FRAG]))
      rc = 1;
   if (do_clip &&
       !case_depth_clip_disable(&v, sm[SH_CLAMP_VERT], sm[SH_SOLID_FRAG]))
      rc = 1;
   if (do_zclip &&
       !case_depth_zero_to_one(&v, sm[SH_CLAMP_VERT], sm[SH_SOLID_FRAG]))
      rc = 1;
   if (do_discard &&
       !case_rasterizer_discard(&v, sm[SH_FULL_VERT], sm[SH_SOLID_FRAG]))
      rc = 1;
   if (do_provoke &&
       !case_provoking_vertex(&v, sm[SH_FLAT_VERT], sm[SH_FLAT_FRAG]))
      rc = 1;

   for (int i = 0; i < SH_COUNT; i++)
      vkDestroyShaderModule(dev, sm[i], NULL);
   vkDestroyDevice(dev, NULL);

   if (do_unclamped) {
      const char *dr_ext = VK_EXT_DEPTH_RANGE_UNRESTRICTED_EXTENSION_NAME;
      VkPhysicalDeviceFeatures enabled2 = { 0 };
      VkDeviceCreateInfo dci2 = {
         .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
         .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
         .enabledExtensionCount = 1, .ppEnabledExtensionNames = &dr_ext,
         .pEnabledFeatures = &enabled2,
      };
      VkDevice dev2;
      VK_CHECK(vkCreateDevice(pd, &dci2, NULL, &dev2));
      VkQueue queue2;
      vkGetDeviceQueue(dev2, qf, 0, &queue2);
      struct vk_state v2 = v;
      v2.dev = dev2;
      v2.queue = queue2;
      VkShaderModule vs = load_module(dev2, paths[SH_FULL_VERT]);
      VkShaderModule fs = load_module(dev2, paths[SH_DEPTH_OUT_FRAG]);
      if (!vs || !fs) {
         fprintf(stderr, "FAILED: cannot load unclamped-depth shaders\n");
         rc = 1;
      } else if (!case_unclamped_depth(&v2, vs, fs)) {
         rc = 1;
      }
      if (vs) vkDestroyShaderModule(dev2, vs, NULL);
      if (fs) vkDestroyShaderModule(dev2, fs, NULL);
      vkDestroyDevice(dev2, NULL);
   }

   vkDestroyInstance(inst, NULL);

   if (rc) {
      printf("FAILED\n");
      return 1;
   }
   printf("PASSED (all fallback gates fell back to llvmpipe with correct pixels)\n");
   return 0;
}

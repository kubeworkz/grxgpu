/*
 * Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 *
 * Focused shader-module residency test for vortexpipe in strict mode.
 *
 * First submit alternates an old graphics pipeline (vertex + fragment) and
 * an old compute pipeline in two command buffers. The old pipelines are
 * then destroyed, which lavapipe defers until the end of the next submit, so
 * their driver state and loaded modules stay alive into that submit. The
 * next submit alternates new graphics and new compute command buffers; their
 * modules must load at the fixed device addresses without an overlap. The
 * rendered pixels and the compute buffer prove the new pipelines ran.
 */

#include <vulkan/vulkan.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH   16u
#define HEIGHT  16u
#define FORMAT  VK_FORMAT_R8G8B8A8_UNORM
#define N       64u
#define LOCAL_SIZE_MAX 16u

#define CHECK(x) do {                                               \
   VkResult _r = (x);                                               \
   if (_r != VK_SUCCESS) {                                          \
      fprintf(stderr, "FAILED: %s -> VkResult %d\n", #x, (int)_r);  \
      return false;                                                 \
   }                                                                \
} while (0)

struct vk_state {
   VkDevice dev;
   VkQueue queue;
   VkPhysicalDeviceMemoryProperties mp;
   VkPhysicalDeviceLimits limits;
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

static bool
create_image(struct vk_state *v, VkImage *image, VkDeviceMemory *mem,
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
   CHECK(vkCreateImage(v->dev, &imci, NULL, image));

   VkMemoryRequirements mr;
   vkGetImageMemoryRequirements(v->dev, *image, &mr);
   uint32_t mt = find_mem(&v->mp, mr.memoryTypeBits, 0);
   if (mt == UINT32_MAX) {
      fprintf(stderr, "FAILED: no image memory\n");
      return false;
   }
   VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mr.size, .memoryTypeIndex = mt,
   };
   CHECK(vkAllocateMemory(v->dev, &mai, NULL, mem));
   CHECK(vkBindImageMemory(v->dev, *image, *mem, 0));

   VkImageViewCreateInfo ivci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = *image, .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = FORMAT,
      .subresourceRange = {
         .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
         .levelCount = 1, .layerCount = 1,
      },
   };
   CHECK(vkCreateImageView(v->dev, &ivci, NULL, view));
   return true;
}

static bool
create_host_buffer(struct vk_state *v, VkDeviceSize size, VkBufferUsageFlags usage,
                   VkBuffer *buf, VkDeviceMemory *mem)
{
   VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = size, .usage = usage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   CHECK(vkCreateBuffer(v->dev, &bci, NULL, buf));

   VkMemoryRequirements mr;
   vkGetBufferMemoryRequirements(v->dev, *buf, &mr);
   uint32_t mt = find_mem(&v->mp, mr.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (mt == UINT32_MAX) {
      fprintf(stderr, "FAILED: no host-visible coherent memory\n");
      return false;
   }
   VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mr.size, .memoryTypeIndex = mt,
   };
   CHECK(vkAllocateMemory(v->dev, &mai, NULL, mem));
   CHECK(vkBindBufferMemory(v->dev, *buf, *mem, 0));
   return true;
}

static bool
create_graphics_pipeline(struct vk_state *v, VkRenderPass rp,
                         VkPipelineLayout pl, VkShaderModule vs,
                         VkShaderModule fs, VkPipeline *pipe_out)
{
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
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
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
      .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f,
   };
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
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
      .layout = pl, .renderPass = rp, .subpass = 0,
   };
   CHECK(vkCreateGraphicsPipelines(v->dev, VK_NULL_HANDLE, 1, &gpci, NULL,
                                   pipe_out));
   return true;
}

static bool
create_compute_pipeline(struct vk_state *v, VkPipelineLayout pl,
                        VkShaderModule sm, uint32_t local_size,
                        VkPipeline *pipe_out)
{
   VkSpecializationMapEntry sme = {
      .constantID = 0, .offset = 0, .size = sizeof(uint32_t),
   };
   VkSpecializationInfo spec = {
      .mapEntryCount = 1, .pMapEntries = &sme,
      .dataSize = sizeof(uint32_t), .pData = &local_size,
   };
   VkComputePipelineCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm, .pName = "main",
         .pSpecializationInfo = &spec,
      },
      .layout = pl,
   };
   CHECK(vkCreateComputePipelines(v->dev, VK_NULL_HANDLE, 1, &cpci, NULL,
                                  pipe_out));
   return true;
}

static bool
record_graphics_cmd(VkCommandBuffer cmd, VkRenderPass rp, VkFramebuffer fb,
                    VkPipeline pipe, VkImage image, VkBuffer readback)
{
   VkCommandBufferBeginInfo cbbi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   CHECK(vkBeginCommandBuffer(cmd, &cbbi));

   VkClearValue clear = {
      .color = { .float32 = { 0.0f, 0.0f, 0.0f, 1.0f } },
   };
   VkRenderPassBeginInfo rpbi = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
      .renderPass = rp, .framebuffer = fb,
      .renderArea = { { 0, 0 }, { WIDTH, HEIGHT } },
      .clearValueCount = 1, .pClearValues = &clear,
   };
   vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDraw(cmd, 3, 1, 0, 0);
   vkCmdEndRenderPass(cmd);

   VkBufferImageCopy region = {
      .imageSubresource = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                            .layerCount = 1 },
      .imageExtent = { WIDTH, HEIGHT, 1 },
   };
   vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          readback, 1, &region);
   CHECK(vkEndCommandBuffer(cmd));
   return true;
}

static bool
record_compute_cmd(VkCommandBuffer cmd, VkPipelineLayout pl,
                   VkDescriptorSet ds, VkPipeline pipe, uint32_t local_size)
{
   VkCommandBufferBeginInfo cbbi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   CHECK(vkBeginCommandBuffer(cmd, &cbbi));
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl,
                           0, 1, &ds, 0, NULL);
   vkCmdDispatch(cmd, N / local_size, 1, 1);
   CHECK(vkEndCommandBuffer(cmd));
   return true;
}

static bool
submit_two(VkQueue queue, VkCommandBuffer a, VkCommandBuffer b)
{
   VkCommandBuffer cmds[2] = { a, b };
   VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 2, .pCommandBuffers = cmds,
   };
   CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(queue));
   return true;
}

static bool
read_readback(struct vk_state *v, VkDeviceMemory mem, uint8_t *dst)
{
   const VkDeviceSize bytes = (VkDeviceSize)WIDTH * HEIGHT * 4;
   uint8_t *px;
   CHECK(vkMapMemory(v->dev, mem, 0, bytes, 0, (void **)&px));
   memcpy(dst, px, bytes);
   vkUnmapMemory(v->dev, mem);
   return true;
}

static bool
check_old_graphics(const uint8_t *px)
{
   for (uint32_t i = 0; i < WIDTH * HEIGHT; i++) {
      const uint8_t *p = px + (size_t)i * 4;
      if (p[0] != 255 || p[1] != 0 || p[2] != 0 || p[3] != 255) {
         printf("old graphics: FAILED (pixel %u = %u,%u,%u,%u)\n",
                i, p[0], p[1], p[2], p[3]);
         return false;
      }
   }
   printf("old graphics: PASSED (red full-viewport triangle)\n");
   return true;
}

static bool
check_new_graphics(const uint8_t *px)
{
   const uint8_t *centre =
      px + ((size_t)(HEIGHT / 2) * WIDTH + WIDTH / 2) * 4;
   const uint8_t *corner = px;
   if (centre[0] != 0 || centre[1] != 255 || centre[2] != 0 ||
       centre[3] != 255) {
      printf("new graphics: FAILED (centre=%u,%u,%u,%u)\n",
             centre[0], centre[1], centre[2], centre[3]);
      return false;
   }
   if (corner[0] != 0 || corner[1] != 0 || corner[2] != 0 ||
       corner[3] != 255) {
      printf("new graphics: FAILED (corner=%u,%u,%u,%u)\n",
             corner[0], corner[1], corner[2], corner[3]);
      return false;
   }
   printf("new graphics: PASSED (green centre, clear corner)\n");
   return true;
}

static bool
check_compute(struct vk_state *v, VkDeviceMemory mem, VkDeviceSize bytes,
              float add, const char *label)
{
   float *p;
   CHECK(vkMapMemory(v->dev, mem, 0, bytes, 0, (void **)&p));
   unsigned fails = 0;
   for (uint32_t i = 0; i < N; i++) {
      float want = (float)i + add;
      if (p[i] != want) {
         if (fails < 5)
            fprintf(stderr, "  %s: data[%u] = %f, want %f\n",
                    label, i, p[i], want);
         fails++;
      }
   }
   vkUnmapMemory(v->dev, mem);
   if (fails) {
      printf("%s: FAILED (%u/%u mismatches)\n", label, fails, N);
      return false;
   }
   printf("%s: PASSED (data[i] = i + %.0f)\n", label, add);
   return true;
}

static bool
run_test(int argc, char **argv)
{
   if (argc < 7) {
      fprintf(stderr,
         "usage: %s old.vert.spv new.vert.spv old.frag.spv new.frag.spv "
         "old.comp.spv new.comp.spv\n", argv[0]);
      return false;
   }

   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vortexpipe-module-residency",
      .apiVersion = VK_API_VERSION_1_4,
   };
   VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
   };
   VkInstance inst;
   CHECK(vkCreateInstance(&ici, NULL, &inst));

   uint32_t npd = 1;
   VkPhysicalDevice pd;
   VkResult r = vkEnumeratePhysicalDevices(inst, &npd, &pd);
   if (r != VK_SUCCESS || npd == 0) {
      fprintf(stderr, "FAILED: no physical device\n");
      return false;
   }
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(pd, &props);
   printf("device: %s\n", props.deviceName);

   uint32_t nqf = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, NULL);
   VkQueueFamilyProperties *qfp = calloc(nqf ? nqf : 1, sizeof(*qfp));
   vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, qfp);
   uint32_t qf = UINT32_MAX;
   for (uint32_t i = 0; i < nqf; i++) {
      if ((qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
          (qfp[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
         qf = i;
         break;
      }
   }
   free(qfp);
   if (qf == UINT32_MAX) {
      fprintf(stderr, "FAILED: no graphics+compute queue\n");
      return false;
   }

   float prio = 1.0f;
   VkDeviceQueueCreateInfo qci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &prio,
   };
   VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
   };
   VkDevice dev;
   CHECK(vkCreateDevice(pd, &dci, NULL, &dev));
   VkQueue queue;
   vkGetDeviceQueue(dev, qf, 0, &queue);

   struct vk_state v = {
      .dev = dev, .queue = queue, .limits = props.limits,
   };
   vkGetPhysicalDeviceMemoryProperties(pd, &v.mp);

   enum {
      SH_OLD_VERT = 0, SH_NEW_VERT,
      SH_OLD_FRAG, SH_NEW_FRAG,
      SH_OLD_COMP, SH_NEW_COMP,
      SH_COUNT
   };
   VkShaderModule sm[SH_COUNT];
   memset(sm, 0, sizeof(sm));
   for (uint32_t i = 0; i < SH_COUNT; i++) {
      sm[i] = load_module(dev, argv[1 + i]);
      if (!sm[i]) return false;
   }

   VkImage image;
   VkDeviceMemory image_mem;
   VkImageView view;
   if (!create_image(&v, &image, &image_mem, &view))
      return false;

   VkAttachmentDescription att = {
      .format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
   };
   VkAttachmentReference cref = {
      .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
   };
   VkSubpassDescription sub = {
      .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
      .colorAttachmentCount = 1, .pColorAttachments = &cref,
   };
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &att,
      .subpassCount = 1, .pSubpasses = &sub,
   };
   VkRenderPass rp;
   CHECK(vkCreateRenderPass(dev, &rpci, NULL, &rp));

   VkFramebufferCreateInfo fbci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = rp, .attachmentCount = 1, .pAttachments = &view,
      .width = WIDTH, .height = HEIGHT, .layers = 1,
   };
   VkFramebuffer fb;
   CHECK(vkCreateFramebuffer(dev, &fbci, NULL, &fb));

   const VkDeviceSize px_bytes = (VkDeviceSize)WIDTH * HEIGHT * 4;
   VkBuffer readback;
   VkDeviceMemory readback_mem;
   if (!create_host_buffer(&v, px_bytes,
                           VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                           &readback, &readback_mem))
      return false;

   const VkDeviceSize comp_bytes = (VkDeviceSize)N * sizeof(float);
   VkBuffer comp_buf;
   VkDeviceMemory comp_mem;
   if (!create_host_buffer(&v, comp_bytes,
                           VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                           &comp_buf, &comp_mem))
      return false;
   float *seed;
   CHECK(vkMapMemory(dev, comp_mem, 0, comp_bytes, 0, (void **)&seed));
   for (uint32_t i = 0; i < N; i++)
      seed[i] = (float)i;
   vkUnmapMemory(dev, comp_mem);

   VkDescriptorSetLayoutBinding dslb = {
      .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
      .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
   };
   VkDescriptorSetLayoutCreateInfo dslci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 1, .pBindings = &dslb,
   };
   VkDescriptorSetLayout dsl;
   CHECK(vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl));
   VkPipelineLayoutCreateInfo cplci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1, .pSetLayouts = &dsl,
   };
   VkPipelineLayout compute_pl;
   CHECK(vkCreatePipelineLayout(dev, &cplci, NULL, &compute_pl));

   VkPipelineLayoutCreateInfo gplci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
   };
   VkPipelineLayout gfx_pl;
   CHECK(vkCreatePipelineLayout(dev, &gplci, NULL, &gfx_pl));

   VkDescriptorPoolSize dps = {
      .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
   };
   VkDescriptorPoolCreateInfo dpci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &dps,
   };
   VkDescriptorPool dp;
   CHECK(vkCreateDescriptorPool(dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl,
   };
   VkDescriptorSet ds;
   CHECK(vkAllocateDescriptorSets(dev, &dsai, &ds));
   VkDescriptorBufferInfo dbi = {
      .buffer = comp_buf, .offset = 0, .range = comp_bytes,
   };
   VkWriteDescriptorSet wds = {
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
      .pBufferInfo = &dbi,
   };
   vkUpdateDescriptorSets(dev, 1, &wds, 0, NULL);

   uint32_t local_size = LOCAL_SIZE_MAX < props.limits.maxComputeWorkGroupSize[0]
      ? LOCAL_SIZE_MAX : props.limits.maxComputeWorkGroupSize[0];
   while (local_size > 1 && (N % local_size) != 0)
      local_size >>= 1;
   if (local_size == 0)
      local_size = 1;

   VkCommandPoolCreateInfo cmpci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = qf,
   };
   VkCommandPool cp;
   CHECK(vkCreateCommandPool(dev, &cmpci, NULL, &cp));
   VkCommandBufferAllocateInfo cbai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = cp, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 4,
   };
   VkCommandBuffer cmd[4];
   CHECK(vkAllocateCommandBuffers(dev, &cbai, cmd));

   /* Old generation: alternate graphics (VS+FS) and compute across two
    * command buffers. */
   VkPipeline old_gfx, old_comp;
   if (!create_graphics_pipeline(&v, rp, gfx_pl,
                                 sm[SH_OLD_VERT], sm[SH_OLD_FRAG], &old_gfx) ||
       !create_compute_pipeline(&v, compute_pl, sm[SH_OLD_COMP],
                                local_size, &old_comp))
      return false;

   if (!record_graphics_cmd(cmd[0], rp, fb, old_gfx, image, readback) ||
       !record_compute_cmd(cmd[1], compute_pl, ds, old_comp, local_size))
      return false;
   if (!submit_two(queue, cmd[0], cmd[1]))
      return false;

   uint8_t px[WIDTH * HEIGHT * 4];
   if (!read_readback(&v, readback_mem, px))
      return false;
   bool ok = check_old_graphics(px);
   ok &= check_compute(&v, comp_mem, comp_bytes, 1.0f, "old compute");

   /* lavapipe marks pipelines used during execution and queues their
    * destruction until the next submit finishes, so these CSOs and their
    * loaded shader modules stay alive while the new command buffers run. */
   vkDestroyPipeline(dev, old_gfx, NULL);
   vkDestroyPipeline(dev, old_comp, NULL);

   /* New generation: create and use the replacement pipelines. */
   VkPipeline new_gfx, new_comp;
   if (!create_graphics_pipeline(&v, rp, gfx_pl,
                                 sm[SH_NEW_VERT], sm[SH_NEW_FRAG], &new_gfx) ||
       !create_compute_pipeline(&v, compute_pl, sm[SH_NEW_COMP],
                                local_size, &new_comp))
      return false;

   if (!record_graphics_cmd(cmd[2], rp, fb, new_gfx, image, readback) ||
       !record_compute_cmd(cmd[3], compute_pl, ds, new_comp, local_size))
      return false;
   if (!submit_two(queue, cmd[2], cmd[3]))
      return false;

   if (!read_readback(&v, readback_mem, px))
      return false;
   ok &= check_new_graphics(px);
   ok &= check_compute(&v, comp_mem, comp_bytes, 3.0f, "new compute");

   vkDestroyCommandPool(dev, cp, NULL);
   vkDestroyPipeline(dev, new_gfx, NULL);
   vkDestroyPipeline(dev, new_comp, NULL);
   vkDestroyPipelineLayout(dev, gfx_pl, NULL);
   vkDestroyPipelineLayout(dev, compute_pl, NULL);
   vkDestroyDescriptorPool(dev, dp, NULL);
   vkDestroyDescriptorSetLayout(dev, dsl, NULL);
   vkDestroyFramebuffer(dev, fb, NULL);
   vkDestroyRenderPass(dev, rp, NULL);
   vkDestroyImageView(dev, view, NULL);
   vkDestroyImage(dev, image, NULL);
   vkFreeMemory(dev, image_mem, NULL);
   vkDestroyBuffer(dev, readback, NULL);
   vkFreeMemory(dev, readback_mem, NULL);
   vkDestroyBuffer(dev, comp_buf, NULL);
   vkFreeMemory(dev, comp_mem, NULL);
   for (uint32_t i = 0; i < SH_COUNT; i++)
      if (sm[i]) vkDestroyShaderModule(dev, sm[i], NULL);
   vkDestroyDevice(dev, NULL);
   vkDestroyInstance(inst, NULL);
   return ok;
}

int
main(int argc, char **argv)
{
   if (!run_test(argc, argv)) {
      printf("FAILED\n");
      return 1;
   }
   printf("PASSED\n");
   return 0;
}

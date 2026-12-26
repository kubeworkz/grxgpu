/*
 * Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 *
 * Vulkan 1.4 capability probe for the Vortex Vulkan stack.
 *
 * Requests API 1.4 from lavapipe and reports the features, limits,
 * subgroup support and queue flags that Vulkan 1.4 requires.  The
 * probe fails when a required item is missing.
 */

#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(x) do {                                              \
   VkResult _r = (x);                                              \
   if (_r != VK_SUCCESS) {                                         \
      fprintf(stderr, "FAILED: %s -> VkResult %d\n", #x, (int)_r); \
      return 1;                                                    \
   }                                                               \
} while (0)

static void
feature_bool(const char *name, VkBool32 value, int required)
{
   printf("  %-42s = %-8s %s\n", name,
          value ? "VK_TRUE" : "VK_FALSE",
          required ? (value ? "ok" : "MISSING") : "optional");
   if (required && !value) {
      failures++;
   }
}

static void
limit_min_u32(const char *name, uint32_t value, uint32_t min)
{
   int ok = value >= min;
   printf("  %-40s = %-10u (min %u) %s\n", name, value, min,
          ok ? "PASS" : "FAIL");
   if (!ok) {
      failures++;
   }
}

static void
limit_max_u64(const char *name, VkDeviceSize value, VkDeviceSize max)
{
   int ok = value <= max;
   printf("  %-40s = %-10llu (max %llu) %s\n", name,
          (unsigned long long)value, (unsigned long long)max,
          ok ? "PASS" : "FAIL");
   if (!ok) {
      failures++;
   }
}

static void
limit_min_f32(const char *name, float value, double min)
{
   int ok = (double)value >= min - 1e-6;
   printf("  %-40s = %-10.6g (min %.6g) %s\n", name, (double)value, min,
          ok ? "PASS" : "FAIL");
   if (!ok) {
      failures++;
   }
}

static void
limit_max_f32(const char *name, float value, double max)
{
   int ok = (double)value <= max + 1e-6;
   printf("  %-40s = %-10.6g (max %.6g) %s\n", name, (double)value, max,
          ok ? "PASS" : "FAIL");
   if (!ok) {
      failures++;
   }
}

static void
limit_bool(const char *name, VkBool32 value)
{
   int ok = value == VK_TRUE;
   printf("  %-40s = %-10s %s\n", name,
          value ? "VK_TRUE" : "VK_FALSE", ok ? "PASS" : "FAIL");
   if (!ok) {
      failures++;
   }
}

static void
print_stage_flags(VkShaderStageFlags flags)
{
   static const struct { VkShaderStageFlags bit; const char *name; } names[] = {
      { VK_SHADER_STAGE_VERTEX_BIT, "VERTEX" },
      { VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, "TESS_CONTROL" },
      { VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, "TESS_EVALUATION" },
      { VK_SHADER_STAGE_GEOMETRY_BIT, "GEOMETRY" },
      { VK_SHADER_STAGE_FRAGMENT_BIT, "FRAGMENT" },
      { VK_SHADER_STAGE_COMPUTE_BIT, "COMPUTE" },
   };
   VkShaderStageFlags shown = 0;
   int any = 0;
   for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      if (flags & names[i].bit) {
         printf("%s%s", any ? "|" : "", names[i].name);
         shown |= names[i].bit;
         any = 1;
      }
   }
   if (!any) {
      printf("NONE");
   }
   if (flags & ~shown) {
      printf("%s0x%x", any ? "|" : "", (unsigned)(flags & ~shown));
   }
}

static void
print_subgroup_ops(VkSubgroupFeatureFlags flags)
{
   static const struct { VkSubgroupFeatureFlags bit; const char *name; } names[] = {
      { VK_SUBGROUP_FEATURE_BASIC_BIT, "BASIC" },
      { VK_SUBGROUP_FEATURE_VOTE_BIT, "VOTE" },
      { VK_SUBGROUP_FEATURE_ARITHMETIC_BIT, "ARITHMETIC" },
      { VK_SUBGROUP_FEATURE_BALLOT_BIT, "BALLOT" },
      { VK_SUBGROUP_FEATURE_SHUFFLE_BIT, "SHUFFLE" },
      { VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT, "SHUFFLE_RELATIVE" },
      { VK_SUBGROUP_FEATURE_CLUSTERED_BIT, "CLUSTERED" },
      { VK_SUBGROUP_FEATURE_QUAD_BIT, "QUAD" },
      { VK_SUBGROUP_FEATURE_ROTATE_BIT, "ROTATE" },
      { VK_SUBGROUP_FEATURE_ROTATE_CLUSTERED_BIT, "ROTATE_CLUSTERED" },
   };
   VkSubgroupFeatureFlags shown = 0;
   int any = 0;
   for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      if (flags & names[i].bit) {
         printf("%s%s", any ? "|" : "", names[i].name);
         shown |= names[i].bit;
         any = 1;
      }
   }
   if (!any) {
      printf("NONE");
   }
   if (flags & ~shown) {
      printf("%s0x%x", any ? "|" : "", (unsigned)(flags & ~shown));
   }
}

static void
print_queue_flags(VkQueueFlags flags)
{
   static const struct { VkQueueFlags bit; const char *name; } names[] = {
      { VK_QUEUE_GRAPHICS_BIT, "GRAPHICS" },
      { VK_QUEUE_COMPUTE_BIT, "COMPUTE" },
      { VK_QUEUE_TRANSFER_BIT, "TRANSFER" },
      { VK_QUEUE_SPARSE_BINDING_BIT, "SPARSE_BINDING" },
      { VK_QUEUE_PROTECTED_BIT, "PROTECTED" },
   };
   VkQueueFlags shown = 0;
   int any = 0;
   for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      if (flags & names[i].bit) {
         printf("%s%s", any ? "|" : "", names[i].name);
         shown |= names[i].bit;
         any = 1;
      }
   }
   if (!any) {
      printf("NONE");
   }
   if (flags & ~shown) {
      printf("%s0x%x", any ? "|" : "", (unsigned)(flags & ~shown));
   }
}

int
main(void)
{
   uint32_t loader_version = 0;
   CHECK(vkEnumerateInstanceVersion(&loader_version));
   printf("loader api version: %u.%u.%u\n",
          VK_API_VERSION_MAJOR(loader_version),
          VK_API_VERSION_MINOR(loader_version),
          VK_API_VERSION_PATCH(loader_version));

   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vortexpipe-vulkan14-probe",
      .apiVersion = VK_API_VERSION_1_4,
   };
   VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
   };
   VkInstance inst = VK_NULL_HANDLE;
   VkResult res = vkCreateInstance(&ici, NULL, &inst);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "FAILED: vkCreateInstance(VK_API_VERSION_1_4) -> VkResult %d\n",
              (int)res);
      return 1;
   }
   printf("instance api version: %u.%u.%u\n",
          VK_API_VERSION_MAJOR(app.apiVersion),
          VK_API_VERSION_MINOR(app.apiVersion),
          VK_API_VERSION_PATCH(app.apiVersion));

   uint32_t npd = 0;
   CHECK(vkEnumeratePhysicalDevices(inst, &npd, NULL));
   if (npd == 0) {
      fprintf(stderr, "FAILED: no physical device\n");
      vkDestroyInstance(inst, NULL);
      return 1;
   }
   VkPhysicalDevice *pds = calloc(npd, sizeof(*pds));
   if (!pds) {
      fprintf(stderr, "FAILED: out of memory\n");
      vkDestroyInstance(inst, NULL);
      return 1;
   }
   CHECK(vkEnumeratePhysicalDevices(inst, &npd, pds));
   VkPhysicalDevice pd = pds[0];

   VkPhysicalDeviceFeatures2 f2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
   };
   VkPhysicalDeviceVulkan11Features f11 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,
   };
   VkPhysicalDeviceVulkan12Features f12 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
   };
   VkPhysicalDeviceVulkan14Features f14 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES,
   };
   f2.pNext = &f11;
   f11.pNext = &f12;
   f12.pNext = &f14;
   vkGetPhysicalDeviceFeatures2(pd, &f2);

   VkPhysicalDeviceProperties2 p2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
   };
   VkPhysicalDeviceSubgroupProperties sg = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES,
   };
   VkPhysicalDeviceFloatControlsProperties fc = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES,
   };
   VkPhysicalDeviceVulkan14Properties p14 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_PROPERTIES,
   };
   p2.pNext = &sg;
   sg.pNext = &fc;
   fc.pNext = &p14;
   vkGetPhysicalDeviceProperties2(pd, &p2);

   const VkPhysicalDeviceProperties *props = &p2.properties;
   const VkPhysicalDeviceLimits *lim = &props->limits;
   printf("device: %s\n", props->deviceName);
   printf("device api version: %u.%u.%u\n",
          VK_API_VERSION_MAJOR(props->apiVersion),
          VK_API_VERSION_MINOR(props->apiVersion),
          VK_API_VERSION_PATCH(props->apiVersion));
   int api14 = VK_API_VERSION_MINOR(props->apiVersion) >= 4;
   printf("  required api version 1.4: %s\n", api14 ? "PASS" : "FAIL");
   if (!api14) {
      failures++;
   }

   uint32_t nqf = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, NULL);
   VkQueueFamilyProperties *qfp = calloc(nqf ? nqf : 1, sizeof(*qfp));
   if (!qfp) {
      fprintf(stderr, "FAILED: out of memory\n");
      free(pds);
      vkDestroyInstance(inst, NULL);
      return 1;
   }
   if (nqf > 0) {
      vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, qfp);
   }

   printf("\nVulkan 1.4 features (VkPhysicalDeviceVulkan14Features):\n");
   feature_bool("globalPriorityQuery", f14.globalPriorityQuery, 1);
   feature_bool("shaderSubgroupRotate", f14.shaderSubgroupRotate, 1);
   feature_bool("shaderSubgroupRotateClustered", f14.shaderSubgroupRotateClustered, 1);
   feature_bool("shaderFloatControls2", f14.shaderFloatControls2, 1);
   feature_bool("shaderExpectAssume", f14.shaderExpectAssume, 1);
   feature_bool("rectangularLines", f14.rectangularLines, 0);
   feature_bool("bresenhamLines", f14.bresenhamLines, 1);
   feature_bool("smoothLines", f14.smoothLines, 0);
   feature_bool("stippledRectangularLines", f14.stippledRectangularLines, 0);
   feature_bool("stippledBresenhamLines", f14.stippledBresenhamLines, 0);
   feature_bool("stippledSmoothLines", f14.stippledSmoothLines, 0);
   feature_bool("vertexAttributeInstanceRateDivisor",
                f14.vertexAttributeInstanceRateDivisor, 1);
   feature_bool("vertexAttributeInstanceRateZeroDivisor",
                f14.vertexAttributeInstanceRateZeroDivisor, 0);
   feature_bool("indexTypeUint8", f14.indexTypeUint8, 1);
   feature_bool("dynamicRenderingLocalRead", f14.dynamicRenderingLocalRead, 1);
   feature_bool("maintenance5", f14.maintenance5, 1);
   feature_bool("maintenance6", f14.maintenance6, 1);
   feature_bool("pipelineProtectedAccess", f14.pipelineProtectedAccess,
                f11.protectedMemory ? 1 : 0);
   feature_bool("pipelineRobustness", f14.pipelineRobustness, 1);
   feature_bool("hostImageCopy", f14.hostImageCopy, 0);
   feature_bool("pushDescriptor", f14.pushDescriptor, 1);

   printf("\nVulkan 1.4 required features from earlier versions:\n");
   feature_bool("fullDrawIndexUint32", f2.features.fullDrawIndexUint32, 1);
   feature_bool("imageCubeArray", f2.features.imageCubeArray, 1);
   feature_bool("independentBlend", f2.features.independentBlend, 1);
   feature_bool("sampleRateShading", f2.features.sampleRateShading, 1);
   feature_bool("drawIndirectFirstInstance", f2.features.drawIndirectFirstInstance, 1);
   feature_bool("depthClamp", f2.features.depthClamp, 1);
   feature_bool("depthBiasClamp", f2.features.depthBiasClamp, 1);
   feature_bool("largePoints", f2.features.largePoints, 1);
   feature_bool("samplerAnisotropy", f2.features.samplerAnisotropy, 1);
   feature_bool("fragmentStoresAndAtomics", f2.features.fragmentStoresAndAtomics, 1);
   feature_bool("shaderImageGatherExtended", f2.features.shaderImageGatherExtended, 1);
   feature_bool("shaderStorageImageExtendedFormats",
                f2.features.shaderStorageImageExtendedFormats, 1);
   feature_bool("shaderUniformBufferArrayDynamicIndexing",
                f2.features.shaderUniformBufferArrayDynamicIndexing, 1);
   feature_bool("shaderSampledImageArrayDynamicIndexing",
                f2.features.shaderSampledImageArrayDynamicIndexing, 1);
   feature_bool("shaderStorageBufferArrayDynamicIndexing",
                f2.features.shaderStorageBufferArrayDynamicIndexing, 1);
   feature_bool("shaderStorageImageArrayDynamicIndexing",
                f2.features.shaderStorageImageArrayDynamicIndexing, 1);
   feature_bool("shaderInt16", f2.features.shaderInt16, 1);
   feature_bool("Vulkan11.storageBuffer16BitAccess",
                f11.storageBuffer16BitAccess, 1);
   feature_bool("Vulkan11.variablePointersStorageBuffer",
                f11.variablePointersStorageBuffer, 1);
   feature_bool("Vulkan11.variablePointers", f11.variablePointers, 1);
   feature_bool("Vulkan11.samplerYcbcrConversion",
                f11.samplerYcbcrConversion, 1);
   feature_bool("Vulkan12.samplerMirrorClampToEdge",
                f12.samplerMirrorClampToEdge, 1);
   feature_bool("Vulkan12.storageBuffer8BitAccess",
                f12.storageBuffer8BitAccess, 1);
   feature_bool("Vulkan12.shaderInt8", f12.shaderInt8, 1);
   feature_bool("Vulkan12.shaderUniformTexelBufferArrayDynamicIndexing",
                f12.shaderUniformTexelBufferArrayDynamicIndexing, 1);
   feature_bool("Vulkan12.shaderStorageTexelBufferArrayDynamicIndexing",
                f12.shaderStorageTexelBufferArrayDynamicIndexing, 1);
   feature_bool("Vulkan12.scalarBlockLayout", f12.scalarBlockLayout, 1);
   feature_bool("shaderFloat16 (optional, gates preserve check)",
                f12.shaderFloat16, 0);
   feature_bool("shaderSignedZeroInfNanPreserveFloat32",
                fc.shaderSignedZeroInfNanPreserveFloat32, 1);
   feature_bool("shaderSignedZeroInfNanPreserveFloat16",
                fc.shaderSignedZeroInfNanPreserveFloat16,
                f12.shaderFloat16 ? 1 : 0);

   printf("\nVulkan 1.4 properties:\n");
   printf("  maxPushDescriptors                        = %u\n", p14.maxPushDescriptors);
   printf("  maxVertexAttribDivisor                    = %u\n", p14.maxVertexAttribDivisor);
   printf("  lineSubPixelPrecisionBits                 = %u\n", p14.lineSubPixelPrecisionBits);
   printf("  supportsNonZeroFirstInstance              = %s\n",
          p14.supportsNonZeroFirstInstance ? "VK_TRUE" : "VK_FALSE");
   printf("  dynamicRenderingLocalReadDepthStencilAttachments = %s\n",
          p14.dynamicRenderingLocalReadDepthStencilAttachments ? "VK_TRUE" : "VK_FALSE");
   printf("  dynamicRenderingLocalReadMultisampledAttachments = %s\n",
          p14.dynamicRenderingLocalReadMultisampledAttachments ? "VK_TRUE" : "VK_FALSE");
   printf("  maxCombinedImageSamplerDescriptorCount    = %u\n",
          p14.maxCombinedImageSamplerDescriptorCount);

   printf("\nVulkan 1.4 limits:\n");
   limit_min_u32("maxImageDimension1D", lim->maxImageDimension1D, 8192);
   limit_min_u32("maxImageDimension2D", lim->maxImageDimension2D, 8192);
   limit_min_u32("maxImageDimension3D", lim->maxImageDimension3D, 512);
   limit_min_u32("maxImageDimensionCube", lim->maxImageDimensionCube, 8192);
   limit_min_u32("maxImageArrayLayers", lim->maxImageArrayLayers, 2048);
   limit_min_u32("maxUniformBufferRange", lim->maxUniformBufferRange, 65536);
   limit_min_u32("maxPushConstantsSize", lim->maxPushConstantsSize, 256);
   limit_max_u64("bufferImageGranularity", lim->bufferImageGranularity, 4096);
   limit_min_u32("maxBoundDescriptorSets", lim->maxBoundDescriptorSets, 7);
   limit_min_u32("maxPerStageDescriptorUniformBuffers",
                 lim->maxPerStageDescriptorUniformBuffers, 15);
   limit_min_u32("maxPerStageResources", lim->maxPerStageResources, 200);
   limit_min_u32("maxDescriptorSetUniformBuffers",
                 lim->maxDescriptorSetUniformBuffers, 90);
   limit_min_u32("maxDescriptorSetStorageBuffers",
                 lim->maxDescriptorSetStorageBuffers, 96);
   limit_min_u32("maxDescriptorSetStorageImages",
                 lim->maxDescriptorSetStorageImages, 144);
   limit_min_u32("maxFragmentCombinedOutputResources",
                 lim->maxFragmentCombinedOutputResources, 16);
   limit_min_u32("maxComputeWorkGroupInvocations",
                 lim->maxComputeWorkGroupInvocations, 256);
   limit_min_u32("maxComputeWorkGroupSize[0]", lim->maxComputeWorkGroupSize[0], 256);
   limit_min_u32("maxComputeWorkGroupSize[1]", lim->maxComputeWorkGroupSize[1], 256);
   limit_min_u32("maxComputeWorkGroupSize[2]", lim->maxComputeWorkGroupSize[2], 64);
   limit_min_u32("subTexelPrecisionBits", lim->subTexelPrecisionBits, 8);
   limit_min_u32("mipmapPrecisionBits", lim->mipmapPrecisionBits, 6);
   limit_min_u32("maxSamplerLodBias", lim->maxSamplerLodBias, 14);
   limit_min_u32("maxViewportDimensions[0]", lim->maxViewportDimensions[0], 7680);
   limit_min_u32("maxViewportDimensions[1]", lim->maxViewportDimensions[1], 7680);
   limit_max_f32("viewportBoundsRange[0]", lim->viewportBoundsRange[0], -15360.0);
   limit_min_f32("viewportBoundsRange[1]", lim->viewportBoundsRange[1], 15359.0);
   limit_min_u32("maxFramebufferWidth", lim->maxFramebufferWidth, 7680);
   limit_min_u32("maxFramebufferHeight", lim->maxFramebufferHeight, 7680);
   limit_min_u32("maxColorAttachments", lim->maxColorAttachments, 8);
   limit_bool("timestampComputeAndGraphics", lim->timestampComputeAndGraphics);
   limit_min_f32("pointSizeRange[1]", lim->pointSizeRange[1],
                 256.0 - (double)lim->pointSizeGranularity);
   limit_max_f32("pointSizeGranularity", lim->pointSizeGranularity, 0.125);
   limit_max_f32("lineWidthGranularity", lim->lineWidthGranularity, 0.5);
   limit_bool("standardSampleLocations", lim->standardSampleLocations);

   int has_graphics = 0;
   int has_compute = 0;
   int has_nongfx_transfer = 0;
   printf("\nQueue families (%u):\n", nqf);
   for (uint32_t i = 0; i < nqf; i++) {
      VkQueueFlags flags = qfp[i].queueFlags;
      printf("  family %u: queues=%u flags=", i, qfp[i].queueCount);
      print_queue_flags(flags);
      printf(" (0x%x)\n", (unsigned)flags);
      if (flags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
         int xfer_ok = (flags & VK_QUEUE_TRANSFER_BIT) != 0;
         printf("  family %u graphics/compute transfer: %s\n", i,
                xfer_ok ? "PASS" : "FAIL");
         if (!xfer_ok) {
            failures++;
         }
      }
      if (flags & VK_QUEUE_GRAPHICS_BIT) {
         has_graphics = 1;
      }
      if (flags & VK_QUEUE_COMPUTE_BIT) {
         has_compute = 1;
      }
      if ((flags & VK_QUEUE_TRANSFER_BIT) && !(flags & VK_QUEUE_GRAPHICS_BIT)) {
         has_nongfx_transfer = 1;
      }
   }
   if (nqf == 0) {
      printf("  queue family count: FAIL (none reported)\n");
      failures++;
   }
   if (has_graphics) {
      printf("  streaming transfer: hostImageCopy=%s non-graphics transfer family=%s -> %s\n",
             f14.hostImageCopy ? "VK_TRUE" : "VK_FALSE",
             has_nongfx_transfer ? "yes" : "no",
             (f14.hostImageCopy || has_nongfx_transfer) ? "PASS" : "FAIL");
      if (!f14.hostImageCopy && !has_nongfx_transfer) {
         failures++;
      }
   } else {
      printf("  streaming transfer: no graphics queue (not applicable)\n");
   }

   printf("\nSubgroups:\n");
   printf("  subgroupSize = %u\n", sg.subgroupSize);
   printf("  supportedStages = ");
   print_stage_flags(sg.supportedStages);
   printf(" (0x%x)\n", (unsigned)sg.supportedStages);
   printf("  supportedOperations = ");
   print_subgroup_ops(sg.supportedOperations);
   printf(" (0x%x)\n", (unsigned)sg.supportedOperations);
   printf("  quadOperationsInAllStages = %s\n",
          sg.quadOperationsInAllStages ? "VK_TRUE" : "VK_FALSE");

   VkShaderStageFlags need_stages = 0;
   if (has_graphics) {
      need_stages |= VK_SHADER_STAGE_FRAGMENT_BIT;
   }
   if (has_compute) {
      need_stages |= VK_SHADER_STAGE_COMPUTE_BIT;
   }
   if (need_stages) {
      int stages_ok = (sg.supportedStages & need_stages) == need_stages;
      printf("  required subgroup stages: %s\n", stages_ok ? "PASS" : "FAIL");
      if (!stages_ok) {
         failures++;
      }
   }

   VkSubgroupFeatureFlags need_ops =
      VK_SUBGROUP_FEATURE_CLUSTERED_BIT |
      VK_SUBGROUP_FEATURE_ROTATE_CLUSTERED_BIT;
   if (sg.subgroupSize > 1) {
      need_ops |= VK_SUBGROUP_FEATURE_BASIC_BIT |
                  VK_SUBGROUP_FEATURE_VOTE_BIT |
                  VK_SUBGROUP_FEATURE_ARITHMETIC_BIT |
                  VK_SUBGROUP_FEATURE_BALLOT_BIT |
                  VK_SUBGROUP_FEATURE_SHUFFLE_BIT |
                  VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT |
                  VK_SUBGROUP_FEATURE_ROTATE_BIT;
   }
   if (sg.subgroupSize >= 4) {
      need_ops |= VK_SUBGROUP_FEATURE_QUAD_BIT;
   }
   int ops_ok = (sg.supportedOperations & need_ops) == need_ops;
   printf("  required subgroup operations: %s\n", ops_ok ? "PASS" : "FAIL");
   if (!ops_ok) {
      failures++;
   }

   vkDestroyInstance(inst, NULL);
   free(qfp);
   free(pds);

   if (failures) {
      printf("FAILED (%d Vulkan 1.4 requirement(s) missing)\n", failures);
      return 1;
   }
   printf("PASSED (Vulkan 1.4 capability probe)\n");
   return 0;
}

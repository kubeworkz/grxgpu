# Copyright © 2026  Vortex GPGPU
# SPDX-License-Identifier: MIT
#
# VK_KHR_ray_query test for non-opaque (any-hit) candidates. Same scene as
# tests/vulkan/raytrace, but a 4x4=16-thread workgroup fits one Vortex CTA.
# The shader inspects and confirms candidates (rq_confirm_intersection), so
# vortexpipe routes it to lavapipe's software BVH walk; the test validates
# that the fallback culls non-opaque candidates correctly. Opaque ray queries
# use the RTU path (vp_nir_lower_ray_tracing_to_rtu).
#
#   make            -- build the host binary + SPIR-V
#   make run-simx   -- run the non-opaque ray query via vortexpipe
#
# NOTE: requires an RTU-enabled mesa-vortex install (pass MESA_PATH=<rtu
# prefix>); the RTU simx is selected by the EXT_RTU_ENABLE config below.

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

# Build the simx runtime with the RTU extension so the device advertises
# VX_ISA_EXT_RTU; without it vortexpipe sees has_rtu=0 and lavapipe expands
# the ray query to a software BVH walk that falls back to llvmpipe.
CONFIGS := $(if $(findstring -DVX_CFG_EXT_RTU_ENABLE,$(CONFIGS)),$(CONFIGS),$(CONFIGS) -DVX_CFG_EXT_RTU_ENABLE)

PROJECT := rtquery_anyhit

SRC_DIR := $(VORTEX_HOME)/tests/vulkan/$(PROJECT)

SRCS := $(SRC_DIR)/main.c

SHADERS := $(SRC_DIR)/rtquery_anyhit.comp

# rayQueryEXT needs SPIR-V 1.4 -- compile against the Vulkan 1.2 env.
GLSLC := glslc --target-env=vulkan1.2

# The candidate ray-query shader and lavapipe's internal acceleration-structure
# builders run on llvmpipe. vortexpipe strict mode allows those two intentional
# software fallbacks, so this test still runs with strict mode enabled.
STRICT := 1

include ../common.mk

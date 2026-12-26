# Copyright © 2026  Vortex GPGPU
# SPDX-License-Identifier: MIT
#
# Vulkan strict-mode negative test: an ordinary application compute shader
# requests the largest workgroup the Vulkan device advertises, which is above
# one Vortex CTA. With STRICT=1 vortexpipe must refuse the llvmpipe fallback,
# leave the storage buffer unchanged, and log the strict refusal error.
#
#   make            -- build the host binary + SPIR-V
#   make run-simx   -- verify the refusal on Vortex

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := strict_refuse

SRC_DIR := $(VORTEX_HOME)/tests/vulkan/$(PROJECT)

SRCS := $(SRC_DIR)/main.c

SHADERS := $(SRC_DIR)/strict_refuse.comp

STRICT := 1
EXPECT_STRICT_REFUSAL := 1

include ../common.mk

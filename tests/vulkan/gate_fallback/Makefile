# Copyright © 2026  Vortex GPGPU
# SPDX-License-Identifier: MIT
#
# Focused fallback-gate Vulkan test for vortexpipe on SimX: anisotropy,
# mirror-clamp, depth clamp, depth bias, custom sample mask, unnormalized
# coords, min/max reduction, alpha-to-coverage, alpha-to-one, dual-source
# blend factors, wireframe, depth clip disable, depth zero-to-one, rasterizer
# discard, provoking-vertex, and unclamped fragment depth. Each draw must take
# the llvmpipe fallback (STRICT=0) and still produce correct pixels. The harness
# asserts VORTEXPIPE_ATTRIB reports draws=0/18 on the main device (15 app draws
# + 3 MSAA resolves) and draws=0/1 on the EXT_depth_range_unrestricted device.
#
#   make            -- build the host binary + SPIR-V
#   make run-simx   -- run the gate cases on SimX

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := gate_fallback

SRC_DIR := $(VORTEX_HOME)/tests/vulkan/$(PROJECT)

SRCS := $(SRC_DIR)/main.c

SHADERS := $(SRC_DIR)/aniso.vert $(SRC_DIR)/mirror.vert \
           $(SRC_DIR)/full.vert $(SRC_DIR)/clamp.vert $(SRC_DIR)/bias.vert \
           $(SRC_DIR)/sample.frag $(SRC_DIR)/solid.frag \
           $(SRC_DIR)/unnorm.vert $(SRC_DIR)/center.vert \
           $(SRC_DIR)/wire.vert $(SRC_DIR)/flat.vert $(SRC_DIR)/flat.frag \
           $(SRC_DIR)/alpha50.frag $(SRC_DIR)/dual.frag \
           $(SRC_DIR)/depth_out.frag

STRICT := 0
EXPECT_ATTRIB := draws=0/18 draws=0/1

include ../common.mk
RUN_ENV += VORTEXPIPE_ATTRIB=1

# Copyright © 2026  Vortex GPGPU
# SPDX-License-Identifier: MIT
#
# Focused raster-feature draw test for vortexpipe (Vulkan 1.4):
# MSAA, large points and wide lines, near/viewport clipping, degenerate and
# offscreen edge cases, max point/line size limits, depth test, alpha blend,
# and four render targets. Unsupported device features are gated to
# llvmpipe; strict mode verifies that none of these cases fall back.
#
#   make                          -- build the host binary + SPIR-V
#   make run-simx                 -- run all cases on vortexpipe
#   make run-simx OPTS=msaa       -- run one case
#                                   (all|msaa|point|line|clip|edge|limits|depth|blend|mrt)

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := raster_features

SRC_DIR := $(VORTEX_HOME)/tests/vulkan/$(PROJECT)

SRCS := $(SRC_DIR)/main.c

SHADERS := $(SRC_DIR)/msaa.vert $(SRC_DIR)/point.vert $(SRC_DIR)/line.vert \
           $(SRC_DIR)/solid.frag $(SRC_DIR)/clip.vert $(SRC_DIR)/clip_view.vert \
           $(SRC_DIR)/edge_empty.vert $(SRC_DIR)/edge_full.vert \
           $(SRC_DIR)/point_limit.vert $(SRC_DIR)/line_limit.vert \
           $(SRC_DIR)/tri.vert $(SRC_DIR)/depth.vert $(SRC_DIR)/depth.frag \
           $(SRC_DIR)/blend.frag $(SRC_DIR)/mrt.frag

STRICT := 1

include ../common.mk

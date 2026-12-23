# Copyright © 2026  Vortex GPGPU
# SPDX-License-Identifier: MIT
#
# Focused raster-feature draw test: 4x MSAA, large points and wide lines.
# MSAA uses the Vortex path; points and lines are expected to fall back to
# llvmpipe, so strict mode stays off.
#
#   make                          -- build the host binary + SPIR-V
#   make run-simx                 -- run all three cases on vortexpipe
#   make run-simx OPTS=msaa       -- run one case (all|msaa|point|line)

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := raster_features

SRC_DIR := $(VORTEX_HOME)/tests/vulkan/$(PROJECT)

SRCS := $(SRC_DIR)/main.c

SHADERS := $(SRC_DIR)/msaa.vert $(SRC_DIR)/point.vert \
           $(SRC_DIR)/line.vert $(SRC_DIR)/solid.frag

STRICT := 0

include ../common.mk

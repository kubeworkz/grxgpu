# Copyright © 2026  Vortex GPGPU
# SPDX-License-Identifier: MIT
#
# Translucent wide-line regression test: the expanded line's cap/body overlap
# band must blend once on both the hardware-raster and software-raster paths.
#
#   make run-simx              -- hardware raster on vortexpipe
#   make run-simx NO_RASTER=1  -- software raster on vortexpipe

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := line_blend

SRC_DIR := $(VORTEX_HOME)/tests/vulkan/$(PROJECT)

SRCS := $(SRC_DIR)/main.c

SHADERS := $(SRC_DIR)/line.vert $(SRC_DIR)/blend.frag

LDLIBS += -lm

include ../common.mk

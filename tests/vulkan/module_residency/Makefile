# Copyright © 2026  Vortex GPGPU
# SPDX-License-Identifier: MIT
#
# Focused shader-module residency test for vortexpipe: alternates graphics
# (vertex + fragment) and compute pipelines across command buffers, destroys
# the old pipelines with lavapipe's deferred pipeline destroy, then executes
# newly created pipelines before the old ones are freed. STRICT mode forbids
# any llvmpipe fallback, so a stale module still holding a fixed device
# address fails the run.
#
#   make            -- build the host binary + SPIR-V
#   make run-simx   -- run on SimX

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := module_residency

SRC_DIR := $(VORTEX_HOME)/tests/vulkan/$(PROJECT)

SRCS := $(SRC_DIR)/main.c

SHADERS := $(SRC_DIR)/old.vert $(SRC_DIR)/new.vert \
           $(SRC_DIR)/old.frag $(SRC_DIR)/new.frag \
           $(SRC_DIR)/old.comp $(SRC_DIR)/new.comp

STRICT := 1

include ../common.mk

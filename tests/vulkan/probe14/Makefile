# Copyright © 2026  Vortex GPGPU
# SPDX-License-Identifier: MIT
#
# Vulkan 1.4 capability probe: requests API 1.4 from lavapipe and checks
# the required features, limits, subgroup support and queue flags.
#
#   make            -- build the host binary
#   make run-simx   -- run on the vortexpipe driver

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := probe14

SRC_DIR := $(VORTEX_HOME)/tests/vulkan/$(PROJECT)

SRCS := $(SRC_DIR)/main.c

include ../common.mk

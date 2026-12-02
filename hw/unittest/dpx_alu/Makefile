ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := dpx_alu

RTL_DIR := $(VORTEX_HOME)/hw/rtl
SRC_DIR := $(VORTEX_HOME)/hw/unittest/$(PROJECT)

CONFIGS += -DSIMULATION

CXXFLAGS := -I$(SRC_DIR) -I$(VORTEX_HOME)/hw/unittest/common -I$(SW_COMMON_DIR)
CXXFLAGS += -I$(ROOT_DIR)/sw -I$(ROOT_DIR)/hw

SRCS += $(SRC_DIR)/main.cpp

# The ALU source lives under hw/rtl/core, which also holds every other core
# module: it is listed by name rather than made a source-discovery root, so
# Verilator is not handed the whole core. hw/rtl/libs is scanned as a root, as
# in the amo bench, because the ALU's buffers and encoders live there.
RTL_PKGS := $(RTL_DIR)/VX_gpu_pkg.sv
RTL_PKGS += $(RTL_DIR)/core/VX_alu_int.sv

RTL_INCLUDE := -I$(RTL_DIR)/libs -I$(SRC_DIR)

# Header search only (VX_define.vh, the generated VX_config.vh).
VL_FLAGS += -I$(RTL_DIR) -I$(RTL_DIR)/interfaces
VL_FLAGS += -I$(ROOT_DIR)/hw

TOP := VX_dpx_alu_top

include ../common.mk

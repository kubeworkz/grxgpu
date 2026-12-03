ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := bar_tx

RTL_DIR := $(VORTEX_HOME)/hw/rtl
SRC_DIR := $(VORTEX_HOME)/hw/unittest/$(PROJECT)

CONFIGS += -DSIMULATION

CXXFLAGS := -I$(SRC_DIR) -I$(VORTEX_HOME)/hw/unittest/common -I$(SW_COMMON_DIR)
CXXFLAGS += -I$(ROOT_DIR)/sw -I$(ROOT_DIR)/hw

SRCS += $(SRC_DIR)/main.cpp

# The barrier unit lives under hw/rtl/core and its bus interface under
# hw/rtl/mem; both directories hold many other modules, so the three files the
# bench needs are listed by name rather than made source-discovery roots.
RTL_PKGS := $(RTL_DIR)/VX_gpu_pkg.sv
RTL_PKGS += $(RTL_DIR)/mem/VX_gbar_bus_if.sv
RTL_PKGS += $(RTL_DIR)/core/VX_bar_unit.sv

RTL_INCLUDE := -I$(RTL_DIR)/libs -I$(SRC_DIR)

# Header search only (VX_define.vh, the generated VX_config.vh).
VL_FLAGS += -I$(RTL_DIR) -I$(RTL_DIR)/interfaces -I$(RTL_DIR)/mem
VL_FLAGS += -I$(ROOT_DIR)/hw

TOP := VX_bar_tx_top

include ../common.mk

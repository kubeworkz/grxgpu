ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROFILE ?= directed
PROJECT := dram_ctrl$(if $(filter lpddr5,$(PROFILE)),_lpddr5,$(if $(filter lpddr5_eccoff,$(PROFILE)),_lpddr5_eccoff,))
MDIR := obj_dir_$(PROFILE)

RTL_DIR := $(VORTEX_HOME)/hw/rtl
SRC_DIR := $(VORTEX_HOME)/hw/unittest/dram_ctrl

CONFIGS += -DSIMULATION

CXXFLAGS := -I$(SRC_DIR) -I$(VORTEX_HOME)/hw/unittest/common -I$(SW_COMMON_DIR)
CXXFLAGS += -I$(ROOT_DIR)/sw -I$(ROOT_DIR)/hw

SRCS += $(SRC_DIR)/main.cpp
SRCS += $(SRC_DIR)/dram_model.cpp
SRCS += $(SRC_DIR)/protocol_checker.cpp

RTL_PKGS := $(RTL_DIR)/VX_gpu_pkg.sv
RTL_PKGS += $(RTL_DIR)/libs/VX_ecc_secded.sv
RTL_PKGS += $(RTL_DIR)/mem/VX_dram_ctrl.sv
RTL_PKGS += $(RTL_DIR)/mem/VX_dram_refresh_timer.sv
RTL_PKGS += $(RTL_DIR)/mem/VX_dram_phy_wrapper.sv

RTL_INCLUDE := -I$(RTL_DIR)/libs -I$(SRC_DIR)

VL_FLAGS += -I$(RTL_DIR) -I$(RTL_DIR)/interfaces -I$(RTL_DIR)/mem
VL_FLAGS += -I$(ROOT_DIR)/hw

TOP := VX_dram_ctrl_top

include ../common.mk

run-mutation: $(DESTDIR)/$(PROJECT)
	$(DESTDIR)/$(PROJECT) --mutation-test

ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := dram_top
RTL_DIR := $(VORTEX_HOME)/hw/rtl

RTL_PKGS := $(RTL_DIR)/VX_gpu_pkg.sv
RTL_PKGS += $(RTL_DIR)/fpu/VX_fpu_pkg.sv
RTL_PKGS += $(RTL_DIR)/dxa/VX_dxa_pkg.sv
RTL_PKGS += $(RTL_DIR)/tcu/VX_tcu_pkg.sv
RTL_PKGS += $(RTL_DIR)/gfx/VX_gfx_window_pkg.sv
RTL_PKGS += $(RTL_DIR)/VX_trace_pkg.sv
RTL_PKGS += $(RTL_DIR)/Vortex.sv

RTL_INCLUDE := -I$(ROOT_DIR)/sw -I$(ROOT_DIR)/hw
RTL_INCLUDE += -I$(VORTEX_HOME)/hw/dpi
RTL_INCLUDE += $(addprefix -I,$(shell find $(RTL_DIR) -type d))

CONFIGS := -DSIMULATION
CONFIGS += -DVX_CFG_XLEN=$(XLEN) -DVX_CFG_XLEN_$(XLEN)
CONFIGS += -DVX_CFG_NUM_CLUSTERS=1 -DVX_CFG_NUM_CORES=1
CONFIGS += -DVX_CFG_PLATFORM_MEMORY_DRAM_ENABLE

VL_FLAGS := --lint-only --language 1800-2012 --assert -Wall -Wpedantic
VL_FLAGS += -Wno-DECLFILENAME -Wno-REDEFMACRO -Wno-GENUNNAMED -Wno-fatal
VL_FLAGS += --x-initial unique --x-assign unique
VL_FLAGS += ../verilator.vlt
VL_FLAGS += $(CONFIGS) -DSV_DPI
VL_FLAGS += $(RTL_INCLUDE) $(RTL_PKGS)
VL_FLAGS += --top-module Vortex

VERILATOR := $(VERILATOR_PATH)/bin/verilator

.PHONY: all run clean

all: run

run:
	$(VERILATOR) $(VL_FLAGS)

clean:
	rm -rf obj_dir

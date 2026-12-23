ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

PROJECT := dram_top

RTL_DIR := $(VORTEX_HOME)/hw/rtl
DPI_DIR := $(VORTEX_HOME)/hw/dpi
SRC_DIR := $(VORTEX_HOME)/hw/unittest/$(PROJECT)

CXXFLAGS := -I$(SRC_DIR) -I$(VORTEX_HOME)/hw/unittest/common -I$(SW_COMMON_DIR)
CXXFLAGS += -I$(THIRD_PARTY_DIR)/softfloat/source/include
CXXFLAGS += -I$(ROOT_DIR)/sw -I$(ROOT_DIR)/hw

LDFLAGS += $(THIRD_PARTY_DIR)/softfloat/build/Linux-x86_64-GCC/softfloat.a

VL_FLAGS += -DSV_DPI
VL_FLAGS += -Wno-fatal

SRCS := $(DPI_DIR)/dpi_util.cpp
SRCS += $(DPI_DIR)/dpi_float.cpp
SRCS += $(SW_COMMON_DIR)/softfloat_ext.cpp
SRCS += $(SW_COMMON_DIR)/rvfloats.cpp
SRCS += $(SRC_DIR)/main.cpp

RTL_PKGS := $(RTL_DIR)/VX_gpu_pkg.sv
RTL_PKGS += $(RTL_DIR)/fpu/VX_fpu_pkg.sv
RTL_PKGS += $(RTL_DIR)/dxa/VX_dxa_pkg.sv
RTL_PKGS += $(RTL_DIR)/tcu/VX_tcu_pkg.sv
RTL_PKGS += $(RTL_DIR)/gfx/VX_gfx_window_pkg.sv
RTL_PKGS += $(RTL_DIR)/VX_trace_pkg.sv

RTL_INCLUDE := -I$(ROOT_DIR)/sw -I$(ROOT_DIR)/hw
RTL_INCLUDE += -I$(DPI_DIR)
RTL_INCLUDE += $(addprefix -I,$(shell find $(RTL_DIR) -type d))
RTL_INCLUDE += -I$(SRC_DIR)

CONFIGS += -DSIMULATION
CONFIGS += -DVX_CFG_XLEN=$(XLEN) -DVX_CFG_XLEN_$(XLEN)
CONFIGS += -DVX_CFG_NUM_CLUSTERS=1 -DVX_CFG_NUM_CORES=1
CONFIGS += -DVX_CFG_DCACHE_DISABLE
CONFIGS += -DVX_CFG_PLATFORM_MEMORY_DRAM_ENABLE
CONFIGS += -DVX_CFG_PLATFORM_MEMORY_DRAM_STANDARD_LPDDR5 \
	-DVX_CFG_PLATFORM_MEMORY_DRAM_ORG_LPDDR5_16Gb_x16 \
	-DVX_CFG_PLATFORM_MEMORY_DRAM_TIMING_LPDDR5_6400 \
	-DVX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE_ALL_BANK_TIMER

CROSS := $(RISCV_TOOLCHAIN_PATH)/bin/$(RISCV_PREFIX)-
IMAGE_ELF := $(CURDIR)/dram_top_image.elf
IMAGE_BIN := $(CURDIR)/dram_top_image.bin

CXXFLAGS += -DDRAM_TOP_IMAGE_PATH=\"$(IMAGE_BIN)\"

TOP := VX_dram_top_tb_top

include ../common.mk

$(DESTDIR)/$(PROJECT): $(IMAGE_BIN)

$(IMAGE_BIN): $(SRC_DIR)/dram_top_image.S
	@if [ ! -x "$(CROSS)gcc" ]; then \
		echo "error: RISC-V toolchain not found at $(CROSS)gcc"; \
		echo "       set RISCV_TOOLCHAIN_PATH or TOOLDIR"; \
		exit 1; \
	fi
	$(CROSS)gcc -march=rv32i_zicsr -mabi=ilp32 -nostdlib -nostartfiles \
		-Wl,-Ttext=0x80000000 -Wl,-e,_start -Wl,--build-id=none \
		-o $(IMAGE_ELF) $<
	$(CROSS)objcopy -O binary $(IMAGE_ELF) $@

clean: clean-image

clean-image:
	rm -f $(IMAGE_ELF) $(IMAGE_BIN)

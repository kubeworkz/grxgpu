ROOT_DIR := $(realpath ../../..)
include $(ROOT_DIR)/config.mk

CONFIGS := $(if $(findstring -DVX_CFG_EXT_RASTER_ENABLE,$(CONFIGS)),$(CONFIGS),$(CONFIGS) -DVX_CFG_EXT_RASTER_ENABLE)

PROJECT := gfx_frag_csr

SRC_DIR := $(VORTEX_HOME)/tests/graphics/$(PROJECT)

SRCS := $(SRC_DIR)/main.cpp

VX_SRCS := $(SRC_DIR)/kernel.cpp

VX_CFLAGS += -I$(VORTEX_HOME)/sw/common

# main.cpp rebuilds the covered-pixel set with the same walk the graphics model
# uses (gfx_frag_rast.h), so the host side needs sw/common too.
CXXFLAGS += -I$(VORTEX_HOME)/sw/common

KERNEL_LIB := vortex2

OPTS ?=

include ../common.mk

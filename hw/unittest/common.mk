DESTDIR ?= .

CONFIGS +=
PARAMS +=

CXXFLAGS += -std=c++17 -Wall -Wextra -Wfatal-errors -Wno-array-bounds
CXXFLAGS += -fPIC -Wno-maybe-uninitialized
CXXFLAGS += -DVX_CFG_XLEN=$(XLEN) -DVX_CFG_XLEN_$(XLEN)
CXXFLAGS += $(CONFIGS)

LDFLAGS +=
RTL_PKGS +=
RTL_INCLUDE +=

DBG_FLAGS += -DVX_DBG_DEBUG_LEVEL=$(DEBUG) -DVCD_OUTPUT $(DBG_TRACE_FLAGS)

VL_FLAGS += --exe
VL_FLAGS += --language 1800-2012 --assert -Wall -Wpedantic
VL_FLAGS += -Wno-DECLFILENAME -Wno-REDEFMACRO -Wno-GENUNNAMED
VL_FLAGS += --x-initial unique --x-assign unique
VL_FLAGS += ../verilator.vlt
VL_FLAGS += -DSIMULATION
VL_FLAGS += -DVX_CFG_XLEN=$(XLEN) -DVX_CFG_XLEN_$(XLEN)
VL_FLAGS += $(CONFIGS)
VL_FLAGS += $(PARAMS)
VL_FLAGS += $(RTL_INCLUDE)
VL_FLAGS += $(RTL_PKGS)
VL_FLAGS += --cc $(TOP) --top-module $(TOP)

# Extract RTL directories from include directories
RTL_DIRS := $(patsubst -I%,%,$(filter -I%,$(RTL_INCLUDE)))

# Discover RTL source files from source directories
RTL_SRCS := $(shell find $(RTL_DIRS) -type f \( -name '*.v' -o -name '*.vh' -o -name '*.sv' \))

# Enable Verilator multithreaded simulation
THREADS ?= $(shell python3 -c 'import multiprocessing as mp; print(mp.cpu_count())')
VL_FLAGS += -j $(THREADS)
#VL_FLAGS += --threads $(THREADS)

# Debugging
ifdef DEBUG
	VL_FLAGS += --trace --trace-structs $(DBG_FLAGS)
	CXXFLAGS += -g -O0 $(DBG_FLAGS)
else
	VL_FLAGS += -DNDEBUG
	CXXFLAGS += -O2 -DNDEBUG
endif

# Enable perf counters
ifdef PERF
	VL_FLAGS += -DPERF_ENABLE
	CXXFLAGS += -DPERF_ENABLE
endif

# Enable SAIF tracing
ifdef SAIF
	VL_FLAGS += --trace-saif
	CXXFLAGS += -DSAIF_OUTPUT
endif

.PHONY: verilate force

all: $(DESTDIR)/$(PROJECT)

# Verilation and compilation are separate steps: `verilator --build` would
# re-verilate on every invocation and drop the objects a killed compile had
# already produced. Verilating into obj_dir and letting make drive the model's
# own makefile keeps those objects, so a re-run compiles only what is missing
# and skips verilation while the model is newer than its inputs.
MDIR ?= obj_dir
VL_MK := V$(TOP).mk

$(MDIR)/$(VL_MK): $(SRCS) $(RTL_SRCS) $(RTL_PKGS)
	$(VERILATOR_PATH)/bin/verilator $(VL_FLAGS) $(SRCS) -CFLAGS '$(CXXFLAGS)' -LDFLAGS '$(LDFLAGS)' -MMD --Mdir $(MDIR) -o ../$(DESTDIR)/$(PROJECT)
	@# Verilator keeps the mtime of unchanged generated files; stamp the target.
	@touch $@

# Generate the Verilator model without compiling it, so the expensive
# verilation can run as its own step and later builds reuse obj_dir.
verilate: $(MDIR)/$(VL_MK)

# Relink from the objects every time: a link killed mid-write leaves a
# truncated artifact whose fresh mtime would otherwise look up to date. The
# model's makefile writes the executable to ../$(PROJECT) with .. on its VPATH,
# so a deleted artifact resolves to the sibling directory of the same name and
# make calls it up to date; marking the archive new forces the link. Only once
# the archive exists, since -W on a missing file would also skip building it.
$(DESTDIR)/$(PROJECT): $(MDIR)/$(VL_MK) force
	rm -f $(DESTDIR)/$(PROJECT)
	$(MAKE) -C $(MDIR) -f $(VL_MK) -j $(THREADS) $(if $(wildcard $(MDIR)/V$(TOP)__ALL.a),-W V$(TOP)__ALL.a)

run: $(DESTDIR)/$(PROJECT)
	$(DESTDIR)/$(PROJECT) $(OPTS)

waves: trace.vcd
	gtkwave -o trace.vcd

clean:
	rm -rf *.vcd obj_dir $(DESTDIR)/$(PROJECT)
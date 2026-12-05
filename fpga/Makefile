# Tang Nano 4K (Gowin GW1NSR-4C) open-source flow: yosys -> nextpnr-himbaechel -> gowin_pack.
#
#   make PROJ=uart_probe          build build/uart_probe/top.fs
#   make PROJ=uart_probe load     load it into FPGA RAM (lost on power cycle)
#   make PROJ=uart_probe flash    write it to the board's flash (persists)
#
# Each design lives in its own folder with top.v (module "top") and pins.cst.
# Shared modules go in rtl/.

OSS     ?= $(HOME)/tools/oss-cad-suite/bin
YOSYS   := $(OSS)/yosys
NEXTPNR := $(OSS)/nextpnr-himbaechel
PACK    := $(OSS)/gowin_pack
LOADER  ?= openFPGALoader

DEVICE  := GW1NSR-LV4CQN48PC7/I6
FAMILY  := GW1NS-4

PROJ    ?= uart_probe
SRCS    := $(wildcard $(PROJ)/*.v) $(wildcard rtl/*.v)
BUILD   := build/$(PROJ)

.PHONY: all load flash clean
all: $(BUILD)/top.fs

$(BUILD)/synth.json: $(SRCS)
	@mkdir -p $(BUILD)
	$(YOSYS) -q -l $(BUILD)/yosys.log -p "read_verilog -I$(PROJ) -Irtl $(SRCS); synth_gowin -top top -nolutram -nowidelut -json $@"

$(BUILD)/pnr.json: $(BUILD)/synth.json $(PROJ)/pins.cst
	$(NEXTPNR) -q -l $(BUILD)/nextpnr.log --json $< --write $@ --device $(DEVICE) --vopt cst=$(PROJ)/pins.cst --freq 27

$(BUILD)/top.fs: $(BUILD)/pnr.json
	$(PACK) -c -d $(FAMILY) --mspi_as_gpio -o $@ $<

load: $(BUILD)/top.fs
	$(LOADER) -b tangnano4k $<

flash: $(BUILD)/top.fs
	$(LOADER) -b tangnano4k -f $<

clean:
	rm -rf build

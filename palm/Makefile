PALMSDK ?= $(firstword $(wildcard build/palm-os-sdk /mnt/scratch/pMail/palm-os-sdk) build/palm-os-sdk)
PALMOS ?= $(PALMSDK)/sdk-4/include
PALM_CC ?= m68k-palmos-gcc
PILRC ?= pilrc
BUILD_PRC ?= build-prc
PYTHON ?= python3
OUT ?= build/palm
RESOURCES = $(OUT)/resources

PALM_INCLUDES = -I$(PALMOS) -I$(PALMOS)/Core -I$(PALMOS)/Core/System \
	-I$(PALMOS)/Core/UI -I$(PALMOS)/Core/Hardware -I$(PALMOS)/Libraries \
	-I$(PALMOS)/Dynamic -I$(PALMOS)/Extensions -I$(PALMOS)/Extensions/ExpansionMgr
PALM_SOURCES = palm/pElinks.c palm/http.c palm/reader.c
PALM_OBJECTS = $(patsubst palm/%.c,$(OUT)/%.o,$(PALM_SOURCES))
PALM_HEADERS = palm/http.h palm/reader.h palm/resources.h

.DELETE_ON_ERROR:
.PHONY: all palm
all palm: $(OUT)/pElinks.prc

$(OUT) $(RESOURCES):
	mkdir -p $@

$(OUT)/%.o: palm/%.c $(PALM_HEADERS) palm/Makefile | $(OUT)
	$(PALM_CC) -O2 -Wall -Wno-unknown-pragmas $(PALM_INCLUDES) -c $< -o $@

$(OUT)/pElinks: $(PALM_OBJECTS) palm/Makefile
	$(PALM_CC) $(PALM_OBJECTS) -o $@

$(RESOURCES)/stamp: palm/pElinks.rcp palm/resources.h palm/icons.py ce/icons/pElinks-32.png | $(RESOURCES)
	$(PYTHON) -B palm/icons.py "$(RESOURCES)"
	$(PILRC) -q -I palm -I "$(RESOURCES)" palm/pElinks.rcp "$(RESOURCES)"
	touch $@

$(OUT)/pElinks.prc: $(OUT)/pElinks $(RESOURCES)/stamp palm/pElinks.def
	$(BUILD_PRC) -o $@ palm/pElinks.def $(OUT)/pElinks $(RESOURCES)/*.bin

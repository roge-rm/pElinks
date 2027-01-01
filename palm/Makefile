PALMSDK ?= $(firstword $(wildcard build/palm-os-sdk /mnt/scratch/pMail/palm-os-sdk) build/palm-os-sdk)
PALMOS ?= $(PALMSDK)/sdk-4/include
PALM_CC ?= m68k-palmos-gcc
PILRC ?= pilrc
BUILD_PRC ?= build-prc
PYTHON ?= python3
OS5 ?= 0
ifeq ($(OS5),1)
OUT ?= build/palm/os5
PRC = pElinks-os5.prc
PALM_DEFS = -DPALM_OS5
else
OUT ?= build/palm
PRC = pElinks.prc
endif
RESOURCES = $(OUT)/resources

PALM_INCLUDES = -I$(PALMOS) -I$(PALMOS)/Core -I$(PALMOS)/Core/System \
	-I$(PALMOS)/Core/UI -I$(PALMOS)/Core/Hardware -I$(PALMOS)/Libraries \
	-I$(PALMOS)/Dynamic -I$(PALMOS)/Extensions -I$(PALMOS)/Extensions/ExpansionMgr

include palm/pollen.mk
-include palm/reader.mk

PALM_SOURCES = palm/pElinks.c palm/http.c palm/article.c palm/reader.c palm/gopher.c palm/local.c palm/xbel.c palm/cookie.c palm/download.c palm/secret.c palm/gzip.c $(PALM_POLLEN_SOURCES) $(PALM_READER_SOURCES)
PALM_HEADERS = version.h $(wildcard palm/*.h) palm/arm/bridge.h $(PALM_POLLEN_HEADERS) $(PALM_READER_HEADERS)
PALM_ASSEMBLY = $(addprefix $(OUT)/raw/,$(notdir $(PALM_SOURCES:.c=.s)))
PALM_OBJECTS = $(addprefix $(OUT)/obj/,$(notdir $(PALM_SOURCES:.c=.o)))

.DELETE_ON_ERROR:
.DEFAULT_GOAL := all
.PHONY: all palm
all palm: $(OUT)/$(PRC)

ifeq ($(OS5),1)
include palm/arm/arm.mk
PALM_SOURCES += palm/arm_tls.c palm/gemini.c
all palm: $(OUT)/pElinks-ca.pdb
endif

vpath %.c palm palm/pollen ce

$(OUT) $(RESOURCES) $(OUT)/raw $(OUT)/obj:
	mkdir -p $@

$(OUT)/raw/%.s: %.c $(PALM_HEADERS) palm/Makefile palm/pollen.mk $(wildcard palm/reader.mk) | $(OUT)/raw
	$(PALM_CC) -O2 -Wall -Wno-unknown-pragmas $(PALM_DEFS) $(PALM_INCLUDES) \
		$(PALM_POLLEN_CFLAGS) $(PALM_READER_CFLAGS) \
		$(if $(filter palm/reader_decode.c,$<),$(PALM_READER_DECODER_FLAGS)) \
		$(if $(filter palm/cookie.c,$<),-fno-strength-reduce) -S $< -o $@

$(OUT)/raw/article.s: shared/page_filter.h shared/page_gzip.h

$(OUT)/segments.stamp: $(PALM_ASSEMBLY) palm/segments.txt palm/palmseg.py
	$(PYTHON) -B palm/palmseg.py palm/segments.txt $(OUT)/segments $(PALM_ASSEMBLY)
	touch $@

$(OUT)/obj/%.o: $(OUT)/segments.stamp | $(OUT)/obj
	$(PALM_CC) -c $(OUT)/segments/$*.s -o $@

$(OUT)/sections.stamp: palm/pElinks.def | $(OUT)
	cd $(OUT) && m68k-palmos-multigen $(CURDIR)/palm/pElinks.def
	touch $@

$(OUT)/pElinks-sections.o: $(OUT)/sections.stamp
	$(PALM_CC) -c $(OUT)/pElinks-sections.s -o $@

$(OUT)/pElinks: $(PALM_OBJECTS) $(OUT)/pElinks-sections.o palm/Makefile
	$(PALM_CC) -o $@ $(PALM_OBJECTS) $(OUT)/pElinks-sections.o $(OUT)/pElinks-sections.ld
	$(PYTHON) -B palm/palmsizes.py $@

$(RESOURCES)/stamp: version.h palm/pElinks.rcp palm/resources.h palm/local.rcp palm/local_resources.h palm/secret.rcp palm/secret_ids.h palm/icons.py ce/icons/pElinks-32.png | $(RESOURCES)
	$(PYTHON) -B palm/icons.py "$(RESOURCES)"
	$(PILRC) -q $(if $(filter 1,$(OS5)),-D PALM_OS5) -I palm -I "$(RESOURCES)" palm/pElinks.rcp "$(RESOURCES)"
	touch $@

$(OUT)/$(PRC): $(OUT)/pElinks $(RESOURCES)/stamp palm/pElinks.def $(ARM_STAMP)
	$(BUILD_PRC) -o $@ palm/pElinks.def $(OUT)/pElinks $(RESOURCES)/*.bin \
		$(if $(ARM_STAMP),$(OUT)/arm-resources/*.bin)

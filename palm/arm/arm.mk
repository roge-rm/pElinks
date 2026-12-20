# Build one relocatable image for PceNativeCall and split it into Palm resources.
ARM_CC ?= arm-palmos-gcc
ARM_AS ?= arm-palmos-as
ARM_LD ?= arm-palmos-ld
ARM_OBJCOPY ?= arm-palmos-objcopy
ARM_OBJ_DIR = $(OUT)/arm
ARM_RES = $(OUT)/arm-resources
ARM_STAMP = $(ARM_RES)/stamp
ARM_MBEDTLS = third_party/mbedtls
ARM_TLS_SOURCES = $(filter-out debug.c ssl_debug_helpers_generated.c ssl_ticket.c ssl_tls13_server.c,\
	$(notdir $(wildcard $(ARM_MBEDTLS)/library/*.c)))
ARM_OBJECTS = $(addprefix $(ARM_OBJ_DIR)/,tls.o libc.o stack.o) \
	$(addprefix $(ARM_OBJ_DIR)/mbedtls/,$(ARM_TLS_SOURCES:.c=.o))
ARM_LIBGCC = $(shell $(ARM_CC) -print-libgcc-file-name)
ARM_FLAGS = -std=gnu99 -Os -march=armv4t -mthumb-interwork -fno-pic -ffixed-r9 -fno-builtin \
	-ffunction-sections -fdata-sections -nostdinc -Ipalm/arm/libc -Ipalm/arm \
	-I$(shell $(ARM_CC) -print-file-name=include) -I$(ARM_MBEDTLS)/include -I$(ARM_MBEDTLS)/library \
	-DMBEDTLS_CONFIG_FILE='"config.h"'

$(ARM_OBJ_DIR)/%.o: palm/arm/%.c palm/arm/arm.mk palm/arm/config.h palm/arm/bridge.h common/tls_ca_key.h $(wildcard palm/arm/libc/*.h)
	@mkdir -p $(@D)
	$(ARM_CC) $(ARM_FLAGS) -Wall -c $< -o $@

$(ARM_OBJ_DIR)/%.o: palm/arm/%.s
	@mkdir -p $(@D)
	$(ARM_AS) -march=armv4t -mthumb-interwork $< -o $@

$(ARM_OBJ_DIR)/mbedtls/%.o: $(ARM_MBEDTLS)/library/%.c palm/arm/arm.mk palm/arm/config.h $(wildcard palm/arm/libc/*.h)
	@mkdir -p $(@D)
	$(ARM_CC) $(ARM_FLAGS) -c $< -o $@

$(ARM_OBJ_DIR)/blob.elf: $(ARM_OBJECTS) palm/arm/blob.ld
	$(ARM_LD) --gc-sections -T palm/arm/blob.ld -o $@ $(ARM_OBJECTS) $(ARM_LIBGCC)

$(ARM_OBJ_DIR)/blob-high.elf: $(ARM_OBJECTS) palm/arm/blob.ld
	sed 's/\. = 0;/. = 0x10000000;/' palm/arm/blob.ld > $(ARM_OBJ_DIR)/blob-high.ld
	$(ARM_LD) --gc-sections -T $(ARM_OBJ_DIR)/blob-high.ld -o $@ $(ARM_OBJECTS) $(ARM_LIBGCC)

$(ARM_RES)/armf0000.bin: $(ARM_OBJ_DIR)/cacheflush.o
	@mkdir -p $(@D)
	$(ARM_LD) -Ttext 0 -e palm_arm_cache_flush -o $(ARM_OBJ_DIR)/cacheflush.elf $<
	$(ARM_OBJCOPY) -O binary -j .text $(ARM_OBJ_DIR)/cacheflush.elf $@

$(ARM_STAMP): $(ARM_OBJ_DIR)/blob.elf $(ARM_OBJ_DIR)/blob-high.elf $(ARM_RES)/armf0000.bin palm/arm/blob.py
	$(PYTHON) -B palm/arm/blob.py $(ARM_OBJ_DIR)/blob.elf $(ARM_OBJ_DIR)/blob-high.elf $(ARM_RES)
	touch $@

$(OUT)/pElinks-ca.pdb: palm/arm_tls_setup.py ce/tls_setup.py $(PALM_CA_PEM) | $(OUT)
	$(PYTHON) -B palm/arm_tls_setup.py bundle $@ $(if $(PALM_CA_PEM),--pem "$(PALM_CA_PEM)")

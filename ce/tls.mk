CE_MBEDTLS ?= third_party/mbedtls
TLS_LIBRARY = $(filter-out debug.c ssl_debug_helpers_generated.c ssl_ticket.c ssl_tls13_server.c,\
	$(notdir $(wildcard $(CE_MBEDTLS)/library/*.c)))
ifneq ($(CE_TARGET),mobile)
TLS_SH3_OBJECTS = $(OUT)/tls_arith.obj $(OUT)/tls_mla.obj
endif
TLS_OBJECTS = $(OUT)/tls/tls.obj $(OUT)/tls_platform.obj $(TLS_SH3_OBJECTS) \
	$(addprefix $(OUT)/tls/mbedtls/,$(TLS_LIBRARY:.c=.obj))
TLS_CPP = cpp -undef -nostdinc -w -U__has_builtin -U__has_attribute \
	-Ice/build-tools/libc -Ice -Ice/compat -I$(CE_MBEDTLS)/include -I$(CE_MBEDTLS)/library \
	-DPM_CE_CPP -DMBEDTLS_CONFIG_FILE='"tls_mbedtls_config.h"' $(CE_CPP_TARGET)

$(OUT)/tls/tls.c: ce/tls.c common/tls_ca_key.h $(CONVERTER) ce/tls.mk
	@mkdir -p $(@D)
	$(TLS_CPP) -MMD -MF $@.d -MT $@ $< > $@.i
	python3 $(CONVERTER) $@.i $@

$(OUT)/tls/mbedtls/%.c: $(CE_MBEDTLS)/library/%.c $(CONVERTER) ce/tls.mk
	@mkdir -p $(@D)
	$(TLS_CPP) -MMD -MF $@.d -MT $@ $< > $@.i
	python3 $(CONVERTER) $@.i $@

$(OUT)/tls/%.obj: $(OUT)/tls/%.c
	$(CE_COMPILE) /Fo"$(call win,$@)" "$(call win,$<)"

ifneq ($(CE_TARGET),mobile)
# SHCL /O2 produces incorrect SHA-384 and SHA-512 digests here.
$(OUT)/tls/mbedtls/sha512.obj: $(OUT)/tls/mbedtls/sha512.c
	$(CE_COMPILE) /Od /Fo"$(call win,$@)" "$(call win,$<)"
endif

$(OUT)/tls_platform.obj: ce/tls_platform.c ce/tls_platform.h ce/tls.mk | $(OUT)
	$(CE_COMPILE) /D_CRTIMP= /I"$(CE_INC)" /Fo"$(call win,$@)" "$(call win,$<)"

$(OUT)/tls_arith.obj: ce/tls_arith.c ce/tls.mk | $(OUT)
	$(CE_COMPILE) /Fo"$(call win,$@)" "$(call win,$<)"

$(OUT)/tls_mla.obj: ce/tls_mla.asm ce/tls.mk | $(OUT)
	$(WINE) "$(CE_BIN)\SHASM.EXE" -nologo -cpu=SH3 -Fo"$(call win,$@)" "$(call win,$<)"

.SECONDARY: $(filter-out $(OUT)/tls_platform.c $(OUT)/tls_arith.c $(OUT)/tls_mla.c,$(TLS_OBJECTS:.obj=.c))
-include $(TLS_OBJECTS:.obj=.c.d)

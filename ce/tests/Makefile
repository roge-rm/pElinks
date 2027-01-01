# Host tests for the network, storage, form and text code. Run with: make -C ce/tests
ROOT = ../..
OUT = $(ROOT)/build/ce-tests
SRC = $(ROOT)/upstream/src
CC = gcc
# The CE code expects 16-bit wide characters. Upstream needs -fpermissive on a 64-bit host.
CFLAGS = -std=gnu99 -g -O1 -w -fpermissive -Werror=implicit-function-declaration -fshort-wchar -fno-strict-aliasing \
	-fsanitize=address,undefined -fno-sanitize-recover=undefined -ffunction-sections \
	-DHAVE_CONFIG_H -include unistd.h -I. -I$(ROOT)/ce -I$(SRC)
LDFLAGS = -fsanitize=address,undefined -Wl,--gc-sections

TESTS = header wire cookie http gemini state save xbel platform form charset text history instance japanese place image
CORE = $(wildcard $(SRC)/document/css/*.c $(SRC)/document/html/*.c $(SRC)/document/html/parser/*.c) \
	$(addprefix $(SRC)/,document/docdata.c document/document.c document/format.c document/forms.c \
	document/options.c document/refresh.c document/renderer.c document/plain/renderer.c \
	bfu/listmenu.c bfu/menu.c terminal/color.c intl/charsets.c intl/width.c cookies/parser.c \
	protocol/header.c protocol/uri.c protocol/date.c protocol/protocol.c util/base64.c util/color.c \
	util/conv.c util/hash.c util/memlist.c util/scanner.c util/snprintf.c util/string.c util/time.c)
APP = $(addprefix $(ROOT)/ce/,http.c http_wire.c http_gzip.c alternate.c browser_cookie.c \
	browser_state.c page_store.c gemini_pins.c \
	browser_charset.c browser_form.c browser_history.c browser_instance.c \
	browser_place.c browser_styles.c browser_text.c document.c japanese.c)
SHARED = fake_windows.c fake_net.c fake_support.c
objects = $(patsubst %.c,$(OUT)/%.o,$(1:$(ROOT)/%=%))

# The renderer takes the address of a member of a null document when it only measures
# and copies nothing from null.
$(OUT)/upstream/src/document/%.o: CFLAGS += -fno-sanitize=null,nonnull-attribute

.PHONY: test
test: $(TESTS:%=$(OUT)/test_%)
	@for test in $^; do $$test || exit 1; done

$(OUT)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(OUT)/%.o: $(ROOT)/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(OUT)/libtest.a: $(call objects,$(CORE) $(APP) $(SHARED))
	rm -f $@
	$(AR) rcs $@ $^

$(OUT)/test_%: $(OUT)/test_%.o $(OUT)/libtest.a
	$(CC) $(LDFLAGS) $^ -o $@

.SECONDARY:
-include $(patsubst %.o,%.d,$(call objects,$(CORE) $(APP) $(SHARED)) $(TESTS:%=$(OUT)/test_%.o))

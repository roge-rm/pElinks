CE_PREFIX ?= /mnt/scratch/pMail/wine-evc3
PMAIL ?= ../pMail
WINE = WINEPREFIX="$(CE_PREFIX)" WINEDEBUG=-all wine
CE_BIN = C:\evc3\cd1\WCE\WCE200\BIN
CE_INC = C:\evc3\cd2\HPC30SDK\INCLUDE
OUT = build/ce
win = $(subst /,\,$(1))

CE_DEFS = /DSHx /DSH3 /D_SH3_ /DUNDER_CE=200 /D_WIN32_WCE=200 /DUNICODE /D_UNICODE
CE_COMPILE = $(WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W3 /O2 /Gy $(CE_DEFS)
CE_CPP = cpp -undef -nostdinc -w -U__has_builtin -U__has_attribute \
	-Ice/compat -I$(PMAIL)/ce/libc -Ice -Isrc -DHAVE_CONFIG_H -DCE_PREPROCESS -DPM_CE_CPP

UPSTREAM = src/bfu/listmenu.c src/bfu/menu.c src/cookies/parser.c \
	src/document/docdata.c src/document/document.c src/document/format.c src/document/forms.c \
	src/document/options.c src/document/refresh.c src/document/renderer.c \
	src/document/html/frames.c src/document/html/iframes.c src/document/html/parse-meta-refresh.c \
	src/document/html/parser.c src/document/html/renderer.c src/document/html/tables.c \
	src/document/plain/renderer.c \
	$(wildcard src/document/html/parser/*.c) src/intl/charsets.c src/intl/width.c \
	src/protocol/date.c src/protocol/header.c src/protocol/protocol.c src/protocol/uri.c \
	src/terminal/color.c src/util/base64.c src/util/color.c src/util/conv.c src/util/hash.c \
	src/util/memlist.c src/util/snprintf.c src/util/string.c src/util/time.c

NATIVE_OBJECTS = $(addprefix $(OUT)/,pelinks.obj runtime.obj arith.obj support.obj net.obj net_ras.obj \
	library.obj browser_dialog.obj browser_find.obj browser_history.obj browser_memory.obj browser_save.obj)
CORE_OBJECTS = $(patsubst %.c,$(OUT)/%.obj,$(UPSTREAM) ce/document.c ce/http.c ce/http_wire.c ce/http_gzip.c \
	ce/browser_cookie.c ce/browser_form.c)
CONVERTER = $(PMAIL)/tools/c99to89.py

.DEFAULT_GOAL := all
.PHONY: all
all: $(OUT)/peLinks.exe

$(OUT):
	mkdir -p $@

NATIVE_HEADERS = $(wildcard ce/*.h ce/compat/*.h ce/compat/sys/*.h src/*.h \
	src/config/*.h src/intl/*.h src/osdep/*.h src/osdep/*/*.h src/terminal/*.h src/util/*.h)

$(NATIVE_OBJECTS): $(OUT)/%.obj: ce/%.c $(NATIVE_HEADERS) ce/Makefile | $(OUT)
	$(CE_COMPILE) /D_CRTIMP= /DHAVE_CONFIG_H /I"$(CE_INC)" /Ice /I"ce\compat" /Isrc \
		/Fo"$(call win,$@)" "$(call win,$<)"

$(OUT)/%.c: %.c $(CONVERTER) ce/Makefile
	@mkdir -p $(@D)
	$(CE_CPP) -MMD -MF $@.d -MT $@ $< > $@.i
	python3 $(CONVERTER) $@.i $@

$(CORE_OBJECTS): $(OUT)/%.obj: $(OUT)/%.c
	$(CE_COMPILE) /Fo"$(call win,$@)" "$(call win,$<)"

.SECONDARY: $(CORE_OBJECTS:.obj=.c)
-include $(CORE_OBJECTS:.obj=.c.d)

$(OUT)/%.lib: ce/%.def ce/Makefile | $(OUT)
	$(WINE) "$(CE_BIN)\LIB.EXE" /nologo /machine:SH3 /def:"$(call win,$<)" /out:"$(call win,$@)"

include ce/tls.mk

$(OUT)/pelinks-icon.res: ce/icons/pelinks-16.png ce/icons/pelinks-32.png ce/icon_resource.py | $(OUT)
	python3 ce/icon_resource.py $< ce/icons/pelinks-32.png $@

$(OUT)/pelinks-icon.obj: $(OUT)/pelinks-icon.res
	$(WINE) "$(CE_BIN)\CVTRES.EXE" /nologo /machine:SH3 /windowsce /out:"$(call win,$@)" "$(call win,$<)"

$(OUT)/peLinks.exe: $(NATIVE_OBJECTS) $(CORE_OBJECTS) $(TLS_OBJECTS) $(OUT)/pelinks-icon.obj $(OUT)/coredll.lib $(OUT)/winsock.lib
	$(WINE) "$(CE_BIN)\LINK.EXE" /nologo /subsystem:windowsce,2.00 /machine:SH3 \
		/entry:WinMain /nodefaultlib /opt:ref /stack:0x20000 /out:"$(call win,$@)" \
		$(foreach file,$^,"$(call win,$(file))")

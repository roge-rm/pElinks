WINE = WINEPREFIX="$(CE_PREFIX)" WINEDEBUG=-all wine
ELINKS_SRC = upstream/src
win = $(subst /,\,$(1))

ifeq ($(CE_TARGET),mobile)
CE_PREFIX ?= $(HOME)/.wine-evc3-mobile
CE_BIN = C:\evc3\WCE\WCE300\BIN
CE_SDK = C:\evc3\POCKTSDK\PROGRAM FILES
CE_INC = $(CE_SDK)\INCLUDE
CE_LIB = $(CE_SDK)\LIB\ARM
OUT = build/mobile
CE_MACHINE = ARM
CE_SUBSYSTEM = 4.20
CE_COMPILER = CLARM.EXE
CE_DEFS = /DARM /D_ARM_ /DUNDER_CE=300 /D_WIN32_WCE=300 /DWIN32_PLATFORM_PSPC=300 \
	/DPELINKS_WINDOWS_MOBILE /QRarch4
CE_CPP_TARGET = -DPELINKS_WINDOWS_MOBILE
CE_LINK_LIBS = "$(CE_LIB)\COREDLL.LIB" "$(CE_LIB)\WINSOCK.LIB" "$(CE_LIB)\AYGSHELL.LIB" \
	"$(CE_LIB)\CORELIBC.LIB"
else ifeq ($(CE_TARGET),hpcarm)
CE_PREFIX ?= $(HOME)/.wine-evc3-mobile
CE_BIN = C:\evc3\WCE\WCE300\BIN
# One program for Handheld PC Pro (Windows CE 2.11) and Handheld PC 2000 (3.0). Their
# SDKs here have no ARM libraries, so these are from the Pocket PC one.
CE_INC = C:\evc3\cd2\HPC30SDK\INCLUDE
CE_LIB = C:\evc3\POCKTSDK\PROGRAM FILES\LIB\ARM
OUT = build/hpcarm
CE_MACHINE = ARM
CE_SUBSYSTEM = 2.11
CE_COMPILER = CLARM.EXE
CE_DEFS = /DARM /D_ARM_ /DUNDER_CE=211 /D_WIN32_WCE=211 /DPELINKS_COLOUR_IMAGES /QRarch4
CE_CPP_TARGET = -DPELINKS_COLOUR_IMAGES
CE_LINK_LIBS = "$(CE_LIB)\COREDLL.LIB" "$(CE_LIB)\WINSOCK.LIB" "$(CE_LIB)\CORELIBC.LIB"
else
CE_PREFIX ?= $(HOME)/.wine-evc3
CE_BIN = C:\evc3\cd1\WCE\WCE200\BIN
CE_INC = C:\evc3\cd2\HPC30SDK\INCLUDE
OUT = build/ce
CE_MACHINE = SH3
CE_SUBSYSTEM = 2.00
CE_COMPILER = SHCL.EXE
CE_DEFS = /DSHx /DSH3 /D_SH3_ /DUNDER_CE=200 /D_WIN32_WCE=200
CE_CPP_TARGET = -DSH3
CE_ARCH_OBJECTS = $(OUT)/arith.obj
CE_IMPORTS = $(OUT)/coredll.lib $(OUT)/winsock.lib
endif

CE_COMPILE = $(WINE) "$(CE_BIN)\$(CE_COMPILER)" /nologo /c /W3 /O2 /Gy /DUNICODE /D_UNICODE $(CE_DEFS)
CE_CPP = cpp -undef -nostdinc -w -U__has_builtin -U__has_attribute \
	-Ice/compat -Ice/build-tools/libc -Ice -I$(ELINKS_SRC) -DHAVE_CONFIG_H -DCE_PREPROCESS -DPM_CE_CPP $(CE_CPP_TARGET)

ELINKS_SOURCES = $(addprefix $(ELINKS_SRC)/,bfu/listmenu.c bfu/menu.c cookies/parser.c \
	document/css/apply.c document/css/css.c document/css/parser.c document/css/property.c \
	document/css/scanner.c document/css/stylesheet.c document/css/value.c \
	document/docdata.c document/document.c document/format.c document/forms.c \
	document/options.c document/refresh.c document/renderer.c \
	document/html/frames.c document/html/iframes.c document/html/parse-meta-refresh.c \
	document/html/parser.c document/html/renderer.c document/html/tables.c \
	document/plain/renderer.c \
	intl/charsets.c intl/width.c \
	protocol/date.c protocol/header.c protocol/protocol.c protocol/uri.c \
	terminal/color.c util/base64.c util/color.c util/conv.c util/hash.c \
	util/memlist.c util/scanner.c util/snprintf.c util/string.c util/time.c)
ELINKS_SOURCES += $(wildcard $(ELINKS_SRC)/document/html/parser/*.c)

NATIVE_OBJECTS = $(addprefix $(OUT)/,pElinks.obj runtime.obj support.obj net.obj net_ras.obj \
	library.obj gemini_pins.obj image_bitmap.obj browser_dialog.obj browser_edit.obj \
	browser_find.obj browser_history.obj browser_instance.obj browser_memory.obj browser_network.obj browser_place.obj \
	browser_save.obj page_store.obj browser_state.obj browser_text.obj browser_toolbar.obj browser_xbel.obj) $(CE_ARCH_OBJECTS)
CORE_OBJECTS = $(patsubst %.c,$(OUT)/core/%.obj,$(ELINKS_SOURCES) ce/document.c ce/http.c ce/http_wire.c ce/http_gzip.c \
	ce/alternate.c ce/browser_charset.c ce/browser_cookie.c ce/browser_form.c ce/browser_styles.c \
	ce/image_decode.c ce/japanese.c)
CONVERTER = ce/build-tools/c99to89.py

.DEFAULT_GOAL := all
.PHONY: all
all: $(OUT)/pElinks.exe

$(OUT):
	mkdir -p $@

NATIVE_HEADERS = $(wildcard ce/*.h ce/compat/*.h ce/compat/sys/*.h $(ELINKS_SRC)/*.h \
	$(ELINKS_SRC)/config/*.h $(ELINKS_SRC)/intl/*.h $(ELINKS_SRC)/osdep/*.h $(ELINKS_SRC)/osdep/*/*.h $(ELINKS_SRC)/terminal/*.h $(ELINKS_SRC)/util/*.h)

$(NATIVE_OBJECTS): $(OUT)/%.obj: ce/%.c $(NATIVE_HEADERS) ce/Makefile | $(OUT)
	$(CE_COMPILE) /D_CRTIMP= /DHAVE_CONFIG_H /I"$(CE_INC)" /Ice /I"ce\compat" /I"$(call win,$(ELINKS_SRC))" \
		/Fo"$(call win,$@)" "$(call win,$<)"

$(OUT)/core/%.c: %.c $(CONVERTER) ce/Makefile
	@mkdir -p $(@D)
	$(CE_CPP) -MMD -MP -MF $@.d -MT $@ $< > $@.i
	python3 $(CONVERTER) $@.i $@

$(CORE_OBJECTS): $(OUT)/core/%.obj: $(OUT)/core/%.c
	$(CE_COMPILE) /Fo"$(call win,$@)" "$(call win,$<)"

.SECONDARY: $(CORE_OBJECTS:.obj=.c)
-include $(CORE_OBJECTS:.obj=.c.d)

$(OUT)/%.lib: ce/%.def ce/Makefile | $(OUT)
	$(WINE) "$(CE_BIN)\LIB.EXE" /nologo /machine:SH3 /def:"$(call win,$<)" /out:"$(call win,$@)"

include ce/tls.mk

$(OUT)/pElinks-icon.res: ce/icons/pElinks-16.png ce/icons/pElinks-32.png ce/icon_resource.py version.h | $(OUT)
	python3 ce/icon_resource.py $< ce/icons/pElinks-32.png $@

$(OUT)/pElinks-icon.obj: $(OUT)/pElinks-icon.res
	$(WINE) "$(CE_BIN)\CVTRES.EXE" /nologo /machine:$(CE_MACHINE) /windowsce /out:"$(call win,$@)" "$(call win,$<)"

$(OUT)/pElinks.exe: $(NATIVE_OBJECTS) $(CORE_OBJECTS) $(TLS_OBJECTS) $(OUT)/pElinks-icon.obj $(CE_IMPORTS)
	$(WINE) "$(CE_BIN)\LINK.EXE" /nologo /subsystem:windowsce,$(CE_SUBSYSTEM) /machine:$(CE_MACHINE) \
		/entry:WinMain /nodefaultlib /opt:ref /stack:0x20000 /out:"$(call win,$@)" \
		$(foreach file,$^,"$(call win,$(file))") $(CE_LINK_LIBS)

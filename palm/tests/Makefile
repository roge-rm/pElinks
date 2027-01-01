# Builds the network code and page reader with the host compiler: make -C palm/tests
CC = gcc
OUT ?= ../../build/palm-tests
FLAGS = -g -O1 -std=gnu99 -Wall -Wno-multichar -Wno-unknown-pragmas -fno-strict-aliasing \
	-fsanitize=address,undefined -fno-sanitize-recover=all
PALM = $(FLAGS) -I. -D__palmos__ -DPALM_OS5
HEADERS = $(wildcard *.h ../*.h ../arm/bridge.h)
NETWORK = $(addprefix $(OUT)/,http.o article.o gopher.o gzip.o gemini.o cookie.o reader_decode.o reader.o \
	reader_css.o stub.o)

.PHONY: all test
.SECONDARY:
all test: $(addprefix $(OUT)/test_,cookie http page image local)
	$(OUT)/test_cookie
	$(OUT)/test_http
	$(OUT)/test_page
	$(OUT)/test_image
	$(OUT)/test_local

$(OUT)/test_local: $(OUT)/xbel.o $(OUT)/reader_multipart.o

$(OUT)/test_%: $(OUT)/test_%.o $(NETWORK)
	$(CC) $(FLAGS) -o $@ $^

# The page reader only needs Palm OS for images.
$(OUT)/reader.o $(OUT)/reader_css.o: PALM = $(FLAGS)

# The image decoder's asm line renames memset for the 68k compiler. A damaged JPEG can
# overflow its sums, which only spoils the picture.
$(OUT)/reader_decode.o: PALM += -w -fno-sanitize=signed-integer-overflow -fwrapv -DTEST_PALM_LIBC -I../../upstream/src '-Dasm(x)='
$(OUT)/article.o: ../../shared/page_filter.h ../../shared/page_gzip.h
$(OUT)/reader_decode.o: ../../ce/image_decode.c ../../ce/image_decode.h ../../upstream/src/terminal/stb_image.h

$(OUT)/%.o: ../%.c $(HEADERS) Makefile | $(OUT)
	$(CC) $(PALM) -c $< -o $@

$(OUT)/%.o: %.c $(HEADERS) Makefile | $(OUT)
	$(CC) $(PALM) -c $< -o $@

$(OUT):
	mkdir -p $@

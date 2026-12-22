PALM_READER_SOURCES = palm/reader_css.c palm/reader_image.c palm/reader_decode.c palm/reader_multipart.c
PALM_READER_HEADERS = palm/reader_css.h palm/reader_image.h palm/reader_multipart.h palm/block.h ce/image_decode.c \
	ce/image_decode.h upstream/src/terminal/stb_image.h
PALM_READER_DECODER_FLAGS = -mnoshort -Os -Wno-unused -Iupstream/src

# gcc 2.95 crashes while reducing the HTML scan's pointer increments.
$(OUT)/raw/reader.s $(OUT)/raw/reader_css.s: PALM_READER_CFLAGS += -fno-strength-reduce

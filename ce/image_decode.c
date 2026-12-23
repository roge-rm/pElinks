#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <stdlib.h>
#include <string.h>

#include "image_decode.h"

#ifdef PALM_IMAGE_DECODE
#define IMAGE_BYTE_LIMIT (32U * 1024)
#define IMAGE_DIMENSION_LIMIT 512
#define IMAGE_PIXEL_LIMIT (48U * 1024)
#define DECODE_ALLOCATION_LIMIT (132U * 1024)

/* The decoder uses 32-bit int. Palm libc's memset takes a 16-bit int. */
static void *decode_memset(void *memory, int value, size_t size)
{
	MemSet(memory, size, value);
	return memory;
}

/* GCC also emits memset for zero-initialized arrays. */
asm(".set memset, decode_memset");
#define memset decode_memset
#else
#define IMAGE_BYTE_LIMIT (256U * 1024)
#define IMAGE_DIMENSION_LIMIT 1024
#define IMAGE_PIXEL_LIMIT (256U * 1024)
#ifdef PELINKS_COLOUR_IMAGES
#define DECODE_ALLOCATION_LIMIT (2560U * 1024)
#define DECODE_CHANNELS 4
#define OUTPUT_BYTES 2
#else
#define DECODE_ALLOCATION_LIMIT (1536U * 1024)
#define DECODE_CHANNELS 2
#define OUTPUT_BYTES 1
#endif
#endif

union decode_allocation {
	double alignment;
	size_t size;
};

/* The browser decodes one image at a time on the window thread. */
static size_t decode_bytes;

static void decode_free(void *memory)
{
	union decode_allocation *block;

	if (!memory)
		return;
	block = (union decode_allocation *)memory - 1;
	decode_bytes -= block->size;
	free(block);
}

static void *decode_resize(void *memory, size_t size)
{
	union decode_allocation *block = NULL;
	size_t old_size = 0;

	if (!size) {
		decode_free(memory);
		return NULL;
	}
	if (memory) {
		block = (union decode_allocation *)memory - 1;
		old_size = block->size;
	}
	if (size > DECODE_ALLOCATION_LIMIT - sizeof(*block))
		return NULL;
	size += sizeof(*block);
	if (size > DECODE_ALLOCATION_LIMIT - (decode_bytes - old_size))
		return NULL;
#ifdef PALM_IMAGE_DECODE
	if (!block || size > old_size) {
		union decode_allocation *replacement = block_new(size);

		if (!replacement)
			return NULL;
		if (block) {
			memcpy(replacement, block, old_size);
			free(block);
		}
		block = replacement;
	}
#else
	block = realloc(block, size);
	if (!block)
		return NULL;
#endif
	block->size = size;
	decode_bytes = decode_bytes - old_size + size;
	return block + 1;
}

#define STBI_MALLOC(size) decode_resize(NULL, size)
#define STBI_REALLOC(memory, size) decode_resize(memory, size)
#define STBI_FREE(memory) decode_free(memory)
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_MAX_DIMENSIONS IMAGE_DIMENSION_LIMIT
#define STBI_ASSERT(condition) ((void)0)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "terminal/stb_image.h"

static int image_size_ok(int width, int height)
{
	return width > 0 && height > 0 &&
		width <= IMAGE_DIMENSION_LIMIT && height <= IMAGE_DIMENSION_LIMIT &&
		(unsigned int)width * height <= IMAGE_PIXEL_LIMIT;
}

#ifndef PALM_IMAGE_DECODE
#ifdef PELINKS_COLOUR_IMAGES
static unsigned int over_white(unsigned int value, unsigned int alpha)
{
	return (value * alpha + 255 * (255 - alpha) + 127) / 255;
}
#endif

static void scale_image(unsigned char *output, int width, int height,
			const unsigned char *source, int src_width, int src_height)
{
	int scaled_width = width;
	int scaled_height = height;
	int x, y, x_step, y_step, source_y;

	if (src_width * height > src_height * width)
		scaled_height = src_height * width / src_width;
	else
		scaled_width = src_width * height / src_height;
	if (!scaled_width)
		scaled_width = 1;
	if (!scaled_height)
		scaled_height = 1;

	memset(output, 255, (size_t)width * height * OUTPUT_BYTES);
	output += ((height - scaled_height) / 2 * width + (width - scaled_width) / 2) * OUTPUT_BYTES;
	x_step = (src_width << 16) / scaled_width;
	y_step = (src_height << 16) / scaled_height;
	source_y = y_step / 2;
	for (y = 0; y < scaled_height; ++y) {
		const unsigned char *source_row = source + DECODE_CHANNELS * (source_y >> 16) * src_width;
		unsigned char *row = output + (size_t)y * width * OUTPUT_BYTES;
		int source_x = x_step / 2;

		for (x = 0; x < scaled_width; ++x) {
			const unsigned char *pixel = source_row + DECODE_CHANNELS * (source_x >> 16);
			unsigned int alpha = pixel[DECODE_CHANNELS - 1];

#ifdef PELINKS_COLOUR_IMAGES
			((unsigned short *)row)[x] = (unsigned short)(over_white(pixel[0], alpha) >> 3 << 11 |
				over_white(pixel[1], alpha) >> 2 << 5 | over_white(pixel[2], alpha) >> 3);
#else
			row[x] = (unsigned char)((pixel[0] * alpha + 255 * (255 - alpha) + 127) / 255);
#endif
			source_x += x_step;
		}
		source_y += y_step;
	}
}

unsigned char *ce_image_decode(const char *data, unsigned int length, int width, int height)
{
	const unsigned char *input = (const unsigned char *)data;
	unsigned char *source, *output;
	int src_width, src_height, components;

	if (!data || !length || length > IMAGE_BYTE_LIMIT || !image_size_ok(width, height) ||
	    !stbi_info_from_memory(input, length, &src_width, &src_height, &components) ||
	    !image_size_ok(src_width, src_height))
		return NULL;
	source = stbi_load_from_memory(input, length, &src_width, &src_height, &components, DECODE_CHANNELS);
	if (!source)
		return NULL;
	output = image_size_ok(src_width, src_height) ? malloc((size_t)width * height * OUTPUT_BYTES) : NULL;
	if (output)
		scale_image(output, width, height, source, src_width, src_height);
	stbi_image_free(source);
	return output;
}

#else
unsigned char *palm_image_pixels(const char *data, unsigned long length, short components,
				 short *width, short *height)
{
	const unsigned char *input = (const unsigned char *)data;
	unsigned char *pixels;
	int src_width, src_height, channels;

	if (!data || !length || length > IMAGE_BYTE_LIMIT ||
	    !stbi_info_from_memory(input, length, &src_width, &src_height, &channels) ||
	    !image_size_ok(src_width, src_height))
		return NULL;
	pixels = stbi_load_from_memory(input, length, &src_width, &src_height, &channels, components);
	if (pixels && !image_size_ok(src_width, src_height)) {
		stbi_image_free(pixels);
		return NULL;
	}
	if (pixels) {
		*width = src_width;
		*height = src_height;
	}
	return pixels;
}

void palm_image_pixels_free(void *pixels)
{
	stbi_image_free(pixels);
}
#endif

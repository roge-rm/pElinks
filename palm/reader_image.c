#include <stdlib.h>

#include "reader_image.h"

unsigned char *palm_image_pixels(const char *data, unsigned long length, short components,
				 short *width, short *height);
void palm_image_pixels_free(void *pixels);

struct indexed_palette {
	UInt8 index[256];
	UInt8 mapped[32];
};

static UInt8 colour_depth(void)
{
	UInt32 depth;
	Boolean colour;

	if (WinScreenMode(winScreenModeGet, NULL, NULL, &depth, &colour) != errNone || !colour)
		return 1;
	if (depth >= 16)
		return 16;
	return depth == 8 ? 8 : 1;
}

static UInt8 on_white(UInt8 value, UInt8 alpha)
{
	return (value * (UInt16)alpha + 255U * (255U - alpha) + 127U) / 255U;
}

static UInt8 palette_colour(struct indexed_palette *palette, UInt8 red, UInt8 green, UInt8 blue)
{
	UInt8 key = (red & 0xe0) | ((green >> 3) & 0x1c) | (blue >> 6);
	UInt8 bit = 1U << (key % 8);

	if (!(palette->mapped[key / 8] & bit)) {
		RGBColorType rgb;
		UInt8 r = red & 0xe0;
		UInt8 g = green & 0xe0;
		UInt8 b = blue & 0xc0;

		rgb.index = 0;
		rgb.r = r | (r >> 3) | (r >> 6);
		rgb.g = g | (g >> 3) | (g >> 6);
		rgb.b = b | (b >> 2) | (b >> 4) | (b >> 6);
		palette->index[key] = WinRGBToIndex(&rgb);
		palette->mapped[key / 8] |= bit;
	}
	return palette->index[key];
}

static void fill_bitmap(UInt8 *bits, UInt16 stride, UInt8 depth, Coord width, Coord height,
			const UInt8 *pixels, Coord src_width, Coord src_height)
{
	static const UInt8 threshold[4][4] = {
		{ 8, 136, 40, 168 }, { 200, 72, 232, 104 },
		{ 56, 184, 24, 152 }, { 248, 120, 216, 88 }
	};
	struct indexed_palette palette;
	UInt32 x_step = ((UInt32)src_width << 16) / width;
	UInt32 y_step = ((UInt32)src_height << 16) / height;
	UInt32 source_y = y_step / 2;
	UInt16 channels = depth == 1 ? 2 : 4;
	Coord x, y;

	MemSet(bits, (UInt32)stride * height, 0);
	MemSet(palette.mapped, sizeof(palette.mapped), 0);
	for (y = 0; y < height; ++y) {
		const UInt8 *row = pixels + (source_y >> 16) * src_width * channels;
		UInt32 source_x = x_step / 2;

		for (x = 0; x < width; ++x) {
			const UInt8 *pixel = row + (source_x >> 16) * channels;

			if (depth == 1) {
				if (on_white(pixel[0], pixel[1]) < threshold[y % 4][x % 4])
					bits[x / 8] |= 0x80 >> (x % 8);
			} else {
				UInt8 red = on_white(pixel[0], pixel[3]);
				UInt8 green = on_white(pixel[1], pixel[3]);
				UInt8 blue = on_white(pixel[2], pixel[3]);

				if (depth == 16)
					((UInt16 *)bits)[x] = ((UInt16)(red & 0xf8) << 8) |
							      ((UInt16)(green & 0xfc) << 3) | (blue >> 3);
				else
					bits[x] = palette_colour(&palette, red, green, blue);
			}
			source_x += x_step;
		}
		source_y += y_step;
		bits += stride;
	}
}

static BitmapPtr decode_bitmap(const Char *data, UInt16 length, Coord *width, Coord *height,
			       UInt8 depth)
{
	UInt8 *pixels;
	BitmapPtr bitmap;
	Coord src_width, src_height, scaled_width, scaled_height;
	UInt16 error;

	pixels = palm_image_pixels(data, length, depth == 1 ? 2 : 4, &src_width, &src_height);
	if (!pixels)
		return NULL;
	scaled_width = src_width;
	scaled_height = src_height;
	if (scaled_width > *width) {
		scaled_height = (UInt32)scaled_height * *width / scaled_width;
		scaled_width = *width;
	}
	if (scaled_height > *height) {
		scaled_width = (UInt32)scaled_width * *height / scaled_height;
		scaled_height = *height;
	}
	if (scaled_width < 1)
		scaled_width = 1;
	if (scaled_height < 1)
		scaled_height = 1;
	bitmap = BmpCreate(scaled_width, scaled_height, depth, NULL, &error);
	if (bitmap) {
		UInt8 *bits = BmpGetBits(bitmap);
		UInt16 stride = BmpBitsSize(bitmap) / scaled_height;

		if (bits && stride >= (scaled_width * depth + 7) / 8) {
			fill_bitmap(bits, stride, depth, scaled_width, scaled_height,
				    pixels, src_width, src_height);
			*width = scaled_width;
			*height = scaled_height;
		} else {
			BmpDelete(bitmap);
			bitmap = NULL;
		}
	}
	palm_image_pixels_free(pixels);
	return bitmap;
}

struct palm_reader_image *palm_reader_bitmap(const Char *data, UInt16 length, Coord width, Coord height)
{
	struct palm_reader_image *image;
	UInt8 depth;

	if (width <= 0 || height <= 0)
		return NULL;
	image = malloc(sizeof(*image));
	if (!image)
		return NULL;
	depth = colour_depth();
	image->bitmap = decode_bitmap(data, length, &width, &height, depth);
	if (!image->bitmap && depth != 1)
		image->bitmap = decode_bitmap(data, length, &width, &height, 1);
	if (!image->bitmap) {
		free(image);
		return NULL;
	}
	image->width = width;
	image->height = height;
	return image;
}

void palm_reader_bitmap_free(void *value)
{
	struct palm_reader_image *image = value;

	BmpDelete(image->bitmap);
	free(image);
}

#include <windows.h>
#include <string.h>

#include "image_bitmap.h"

#ifdef PELINKS_COLOUR_IMAGES
HBITMAP ce_image_bitmap(const unsigned char *pixels, int width, int height)
{
	struct {
		BITMAPINFOHEADER header;
		DWORD masks[3];
	} info = { 0 };
	unsigned char *bits;
	HBITMAP bitmap;
	int stride = (width * 2 + 3) & ~3;
	int y;

	info.header.biSize = sizeof(info.header);
	info.header.biWidth = width;
	info.header.biHeight = height;
	info.header.biPlanes = 1;
	info.header.biBitCount = 16;
	info.header.biCompression = BI_BITFIELDS;
	info.header.biSizeImage = stride * height;
	info.masks[0] = 0xf800;
	info.masks[1] = 0x07e0;
	info.masks[2] = 0x001f;
	bitmap = CreateDIBSection(NULL, (const BITMAPINFO *)&info, DIB_RGB_COLORS,
				  (void **)&bits, NULL, 0);
	if (!bitmap)
		return NULL;
	/* DIB rows run bottom-up. */
	for (y = 0; y < height; ++y)
		memcpy(bits + (height - y - 1) * stride, pixels + y * width * 2, width * 2);
	return bitmap;
}
#else
HBITMAP ce_image_bitmap(const unsigned char *grey, int width, int height)
{
	static const unsigned char threshold[4][4] = {
		{ 0, 8, 2, 10 }, { 12, 4, 14, 6 },
		{ 3, 11, 1, 9 }, { 15, 7, 13, 5 }
	};
	struct {
		BITMAPINFOHEADER header;
		RGBQUAD palette[16];
	} info = { 0 };
	unsigned char *bits;
	HBITMAP bitmap;
	int stride = ((width + 7) / 8) * 4;
	int x, y, shade;

	info.header.biSize = sizeof(info.header);
	info.header.biWidth = width;
	info.header.biHeight = height;
	info.header.biPlanes = 1;
	info.header.biBitCount = 4;
	info.header.biCompression = BI_RGB;
	info.header.biSizeImage = stride * height;
	for (shade = 0; shade < 4; ++shade) {
		info.palette[shade].rgbRed = shade * 85;
		info.palette[shade].rgbGreen = shade * 85;
		info.palette[shade].rgbBlue = shade * 85;
	}

	bitmap = CreateDIBSection(NULL, (const BITMAPINFO *)&info, DIB_RGB_COLORS,
				  (void **)&bits, NULL, 0);
	if (!bitmap)
		return NULL;

	/* DIB rows run bottom-up. Each pixel uses one of the 360LX's four shades. */
	for (y = 0; y < height; ++y) {
		unsigned char *row = bits + (height - y - 1) * stride;
		const unsigned char *source = grey + y * width;

		for (x = 0; x < stride; ++x)
			row[x] = 0;
		for (x = 0; x < width; ++x) {
			unsigned int scaled = source[x] * 3;

			shade = scaled / 255;
			if ((scaled % 255U) * 16U > threshold[y & 3][x & 3] * 255U)
				++shade;
			row[x / 2] |= shade << ((x & 1) ? 0 : 4);
		}
	}
	return bitmap;
}
#endif

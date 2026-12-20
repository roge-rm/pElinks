#ifndef PELINKS_PALM_READER_IMAGE_H
#define PELINKS_PALM_READER_IMAGE_H

#include <PalmOS.h>

struct palm_reader_image {
	BitmapPtr bitmap;
	Coord width;
	Coord height;
};

struct palm_reader_image *palm_reader_bitmap(const Char *data, UInt16 length, Coord width, Coord height);
void palm_reader_bitmap_free(void *image);

#endif

#ifndef PELINKS_CE_IMAGE_BITMAP_H
#define PELINKS_CE_IMAGE_BITMAP_H

/* Takes the rows from ce_image_decode. */
HBITMAP ce_image_bitmap(const unsigned char *pixels, int width, int height);

#endif

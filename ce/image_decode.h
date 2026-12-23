#ifndef PELINKS_IMAGE_DECODE_H
#define PELINKS_IMAGE_DECODE_H

/* The returned rows have no padding and are greyscale, or 16-bit 5-6-5 colour with
 * PELINKS_COLOUR_IMAGES. Free them with free(). */
unsigned char *ce_image_decode(const char *data, unsigned int length, int width, int height);

#endif

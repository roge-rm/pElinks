#ifndef PELINKS_IMAGE_DECODE_H
#define PELINKS_IMAGE_DECODE_H

/* The returned greyscale rows have no padding. Free them with free(). */
unsigned char *ce_image_decode(const char *data, unsigned int length, int width, int height);

#endif

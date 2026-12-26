/*
 * AmiWave - raw DEFLATE decoder (for .wsz skin archives)
 */
#ifndef AW_INFLATE_H
#define AW_INFLATE_H

/* inflates src into dst; returns the bytes written, or -1 on bad data */
long aw_inflate(unsigned char *dst, unsigned long dlen, const unsigned char *src, unsigned long slen);

#endif

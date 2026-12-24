/*
 * AmiWave - MP3 length and seek points (portable C)
 *
 * Finds the first MPEG audio frame in a buffer and reads its Xing / Info
 * or VBRI header if it has one, so VBR files get a true length and a
 * seek table. CBR files are measured from their size and bitrate.
 */
#ifndef AW_MP3INFO_H
#define AW_MP3INFO_H

struct Mp3Info {
    unsigned long duration_ms;     /* 0 = unknown            */
    unsigned long bytes;           /* audio bytes             */
    unsigned long first;           /* offset of the first frame in the buffer */
    unsigned long bitrate;         /* bit/s of the first frame */
    unsigned long samplerate;
    int layer;                     /* 2 or 3 (0: unknown) */
    int has_toc;
    unsigned char toc[100];        /* Xing: byte position (/256) at each percent */
};

/* buf: the first bytes of the audio (after any ID3v2 tag);
   total: audio bytes in the file (without ID3v2 / ID3v1). Returns 1 if a
   frame was found. */
int mp3_info(struct Mp3Info *mi, const unsigned char *buf, long len, unsigned long total);

/* byte offset (from the audio start) for a position of permille/1000 */
unsigned long mp3_seek_offset(const struct Mp3Info *mi, int permille);

#endif

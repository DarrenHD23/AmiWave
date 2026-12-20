/* Loads AmiWave.ppc exactly like the 68k player does and decodes an MP3
   through it. Runs as a Linux/PowerPC program under qemu-ppc. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "awppc.h"

typedef long (*entry_fn)(struct AWPPCJob *);

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"), *in = fopen(argv[2], "rb"), *out = fopen(argv[3], "wb");
    struct AWPPCFileHeader h;
    unsigned long *rel, i;
    unsigned char *mem;
    struct AWPPCJob *j;
    unsigned char *stack, *heap, staging[16384];
    short *pcm = malloc(4096 * 4);
    long st, staged = 0, off = 0, total = 0, calls = 0;
    int eof = 0;
    unsigned seed = 1;

    fread(&h, sizeof(h), 1, f);
    if (h.magic != AWPPC_MAGIC) { puts("bad magic"); return 1; }
    rel = malloc(h.nrelocs * 8);
    fread(rel, 8, h.nrelocs, f);
    mem = mmap(0, (h.mem_size + 4095) & ~4095, PROT_READ|PROT_WRITE|PROT_EXEC, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    memset(mem, 0, h.mem_size);
    fread(mem, 1, h.image_size, f);
    for (i = 0; i < h.nrelocs; i++)
        *(unsigned long *)(mem + rel[i * 2]) = (unsigned long)mem + rel[i * 2 + 1];
    __builtin___clear_cache((char *)mem, (char *)mem + h.mem_size);
    entry_fn entry = (entry_fn)(mem + h.entry);

    posix_memalign((void **)&j, 32, sizeof(*j));
    memset(j, 0, sizeof(*j));
    stack = malloc(65536);
    heap = malloc(256 * 1024);
    j->stack_top = (unsigned long)(stack + 65536);
    j->heap = (unsigned long)heap;
    j->heap_size = 256 * 1024;
    j->cmd = AWPPC_CMD_INIT;
    st = entry(j);
    printf("init %ld version %lu heap_needed %lu space %lu\n", st, j->version, j->heap_needed, j->in_space);

    j->cmd = AWPPC_CMD_DECODE;
    for (;;) {
        if (off >= staged && !eof) {
            /* odd-sized reads, like a network stream */
            seed = seed * 1103515245 + 12345;
            staged = fread(staging, 1, 500 + (seed >> 16) % 15000, in);
            off = 0;
            if (staged <= 0) { staged = 0; eof = 1; }
        }
        j->in = (unsigned long)(staging + off);
        j->in_len = staged - off;
        if (j->in_len > j->in_space) j->in_len = j->in_space;
        j->eof = eof;
        j->out = (unsigned long)pcm;
        j->out_max = 1000 + (seed >> 20) % 3000;
        st = entry(j);
        calls++;
        off += j->in_taken;
        fwrite(pcm, 4, j->out_frames, out);
        total += j->out_frames;
        if (st == AWPPC_DONE) break;
        if (st < 0) { printf("error %ld\n", st); break; }
        if (st == AWPPC_NEED_INPUT && off >= staged && eof && j->in_len == 0 && j->out_frames == 0 && calls > 100000) break;
    }
    printf("frames %ld calls %ld rate %lu bitrate %lu ch %lu\n", total, calls, j->samplerate, j->bitrate, j->channels);
    j->cmd = AWPPC_CMD_RESET;
    printf("reset %ld\n", entry(j));
    return 0;
}

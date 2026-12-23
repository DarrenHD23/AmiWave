/* Loads AmiWave.ppc like the GUI does and renders frames through it, next to
   the same renderer linked in directly; every frame must match. Prints one
   checksum per frame so a run on another CPU can be compared too.
   Built for PowerPC (run under qemu-ppc) and for the host. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#ifdef __powerpc__
#include <sys/mman.h>
#endif
#include "awppc.h"
#include "hqrender.h"
#include "viz.h"

static const unsigned char grad[5][3]={{0xff,0xff,0xff},{0xff,0xaa,0x22},{0xff,0x88,0x00},{0x33,0x77,0xcc},{0x00,0x55,0xaa}};
static const unsigned char peak[3]={0xff,0xff,0xff};
static const unsigned char bgc[3][3]={{0x00,0x0c,0x22},{0x00,0x22,0x55},{0x00,0x44,0x88}};

typedef long (*entry_fn)(struct AWPPCJob *);

static unsigned long crc(const unsigned char *p, long n)
{
    unsigned long c = 0xffffffffUL; int k;
    while (n--) { c ^= *p++; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320UL & -(c & 1)); }
    return c ^ 0xffffffffUL;
}

int main(int argc, char **argv)
{
    int w = 640, h = 280, f, mode, bad = 0, i;
    static struct HQState st;
    static int lit[64], pk[64];
    static short sc[256];
    static struct Viz v;
    uint32_t *a = malloc(w * h * 4), *b = malloc(w * h * 4);
    entry_fn entry = 0;
    struct AWPPCJob *j = 0;
#ifdef __powerpc__
    if (argc > 1) {
        FILE *fh = fopen(argv[1], "rb");
        struct AWPPCFileHeader hd;
        unsigned long *rel, k;
        unsigned char *mem;
        fread(&hd, sizeof(hd), 1, fh);
        rel = malloc(hd.nrelocs * 8);
        fread(rel, 8, hd.nrelocs, fh);
        mem = mmap(0, (hd.mem_size + 4095) & ~4095, PROT_READ|PROT_WRITE|PROT_EXEC, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
        memset(mem, 0, hd.mem_size);
        fread(mem, 1, hd.image_size, fh);
        for (k = 0; k < hd.nrelocs; k++) *(unsigned long *)(mem + rel[k * 2]) = (unsigned long)mem + rel[k * 2 + 1];
        __builtin___clear_cache((char *)mem, (char *)mem + hd.mem_size);
        entry = (entry_fn)(mem + hd.entry);
        posix_memalign((void **)&j, 32, sizeof(*j));
        memset(j, 0, sizeof(*j));
        j->stack_top = (unsigned long)malloc(65536) + 65536;
        j->cmd = AWPPC_CMD_LAYOUT;
        entry(j);
        printf("layout module %lu %lu %lu %lu %lu %lu  here %lu %lu %lu %lu %lu %lu\n",
               j->pad[0], j->pad[1], j->pad[2], j->pad[3], j->pad[4], j->pad[5],
               (unsigned long)sizeof(struct HQState), (unsigned long)offsetof(struct HQState, btn),
               (unsigned long)offsetof(struct HQState, mode_icon), (unsigned long)sizeof(struct Viz),
               (unsigned long)offsetof(struct Viz, parts), (unsigned long)offsetof(struct Viz, rnd));
        j->cmd = AWPPC_CMD_GFX_INIT;
        j->heap = (unsigned long)malloc(8 << 20);
        j->heap_size = 8 << 20;
        printf("init %ld\n", entry(j));
    }
#endif
    st.w = w; st.h = h; st.grad = grad; st.peak = peak; st.bg = bgc;
    st.vx = 25; st.vy = 84; st.vw = 590; st.vh = 123;
    st.pitch = 12; st.rows = 10; st.cols = 49; st.cell = 10; st.gx0 = 26; st.gy0 = 87;
    st.lit = lit; st.peakrow = pk; st.scope = sc; st.viz = &v;
    st.title = "Employee Lounge"; st.artist = "Vandelay Industries";
    st.text_x = 25; st.title_px = 39; st.artist_px = 25; st.title_y = 8; st.artist_y = 50;
    st.status_x = 200; st.status_px = 20; st.status_y = 238; st.status_maxw = 410;
    st.text_maxw = 400; st.artist_maxw = 400;
    st.btn[0].cx = -10000;
    for (i = 1; i <= 3; i++) { st.btn[i].cx = 47 + (i - 1) * 50; st.btn[i].cy = 243; st.btn[i].r = 22; }
    for (i = 4; i <= 7; i++) { st.btn[i].cx = 470 + (i - 4) * 39; st.btn[i].cy = 31; st.btn[i].r = 15; }
    st.pb_x0 = 200; st.pb_x1 = 615; st.pb_y = 227; st.pb_t = 4;
    st.dyn_x = st.vx; st.dyn_y = st.vy; st.dyn_w = st.vw; st.dyn_h = st.vh;
    viz_init(&v);
    for (mode = 0; mode < 21; mode += (mode < 3 ? 1 : 1)) {
        st.mode = mode; st.viz_style = mode >= 3 ? mode - 2 : 0;
        for (f = 0; f < 6; f++) {
            int bands[32], pks[32], c;
            char status[64];
            for (c = 0; c < 32; c++) { bands[c] = (c * 911 + f * 1733 + mode * 97) % 4096; pks[c] = bands[c]; }
            for (c = 0; c < 64; c++) { lit[c] = (c * 7 + f * 3) % 11; pk[c] = lit[c] + f % 3; }
            for (c = 0; c < 256; c++) sc[c] = ((c * 37 + f * 901) % 52000) - 26000;
            viz_step(&v, 1000 + f * 40 + mode * 1000, 1, bands, pks);
            sprintf(status, "1:%02d / 4:05  128 kbps", f);
            st.status = status;
            st.pb_pos = f * 150;
            st.play_icon = f & 1; st.fav = f & 1; st.mode_icon = mode % 3;
            st.force_full = f == 0;
            hq_render(&st, a);
            if (entry) {
                struct HQState s2 = st;
                j->cmd = AWPPC_CMD_GFX_RENDER;
                j->in = (unsigned long)&s2;
                j->out = (unsigned long)b;
                if (entry(j) != AWPPC_OK) { printf("render failed\n"); return 1; }
                if (memcmp(a, b, w * h * 4) || s2.dirty_w != st.dirty_w || s2.dirty2_h != st.dirty2_h) bad++;
            }
            {   /* checksum the pixels as values, so the byte order doesn't matter */
                unsigned char *t = malloc(w * h * 4);
                for (c = 0; c < w * h; c++) { t[c*4] = a[c] >> 24; t[c*4+1] = a[c] >> 16; t[c*4+2] = a[c] >> 8; t[c*4+3] = a[c]; }
                printf("mode %2d frame %d crc %08lx dirty %d,%d %dx%d\n", mode, f, crc(t, w * h * 4), st.dirty_x, st.dirty_y, st.dirty_w, st.dirty_h);
                free(t);
            }
        }
    }
    if (entry) printf("module vs direct: %d mismatching frames\n", bad);
    return bad != 0;
}

/*
 * OtherSide OS - Media Player (MEDIA.BIN)
 *
 *   MEDIA.BIN FAAH.RAW   audio player (orange theme, cone + visualiser)
 *                        8000 Hz unsigned 8-bit mono, Sound Blaster 16
 *   MEDIA.BIN VIDEO      "OtherFlix" video player (red/black theme)
 *                        plays V01.RAW..V32.RAW (80x50 RGB332, 8 fps)
 *
 * Launched by the desktop through the kernel CLI, which passes the
 * argument in SI. Uses VGA mode 13h with a back buffer at 3000:0000,
 * reads files itself (FAT12 via BIOS) so it can use all of memory:
 *   4000:0000  audio samples (DMA page 4, up to 64 KB)
 *   5000:0000  FAT12 root directory + FAT
 *   6000:0000  video frames 1..16, 7000:0000 frames 17..32
 */

#include "gmuos.h"

typedef gmu_u8  u8;
typedef gmu_u16 u16;
typedef gmu_u32 u32;

u16 media_arg = 0xFFFF;             /* SI from the CLI: parameter string */
u16 m_saved_ss = 1;
u32 m_saved_esp = 1;

__asm__(
    ".section .text.start,\"ax\"\n"
    ".globl _start\n"
    "_start:\n"
    "    movw %si, media_arg\n"
    "    movw %ss, m_saved_ss\n"
    "    movl %esp, m_saved_esp\n"
    "    cli\n"
    "    movw %ds, %ax\n"
    "    movw %ax, %ss\n"
    "    movl $0xFFF0, %esp\n"
    "    sti\n"
    "    movw %ds, %ax\n"
    "    movw %ax, %es\n"
    "    movl $__bss_start, %edi\n"
    "    movl $__bss_end, %ecx\n"
    "    subl %edi, %ecx\n"
    "    xorl %eax, %eax\n"
    "    cld\n"
    "    rep stosb\n"
    "    calll media_main\n"
    "    cli\n"
    "    movw m_saved_ss, %ss\n"
    "    movl m_saved_esp, %esp\n"
    "    sti\n"
    "    retw\n"
    ".text\n"
);

void *memcpy(void *d, const void *s, unsigned n)
{
    void *r = d;
    __asm__ volatile ("cld\n\trep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}

void *memset(void *d, int v, unsigned n)
{
    void *r = d;
    __asm__ volatile ("cld\n\trep stosb" : "+D"(d), "+c"(n) : "a"(v) : "memory");
    return r;
}

/* ------------------------------------------------------------------ */
/* Low level                                                          */
/* ------------------------------------------------------------------ */

static inline u8 inb(u16 port)
{
    u8 v;
    __asm__ volatile ("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void outb(u16 port, u8 v)
{
    __asm__ volatile ("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline u8 peekb(u16 seg, u16 off)
{
    u8 v;
    __asm__ volatile ("movw %1, %%gs\n\tmovb %%gs:(%2), %0"
                      : "=q"(v) : "r"(seg), "r"((u32)off) : "memory");
    return v;
}

static inline u16 peekw(u16 seg, u16 off)
{
    return (u16)(peekb(seg, off) | ((u16)peekb(seg, (u16)(off + 1)) << 8));
}

static void bios_set_mode(u16 mode)
{
    __asm__ volatile ("pushl %%ebp\n\tint $0x10\n\tpopl %%ebp"
                      : "+a"(mode) : : "bx", "cx", "dx", "si", "di", "memory");
}

static u16 ticks(void) { return gmu_get_ticks(); }

static void wait_ticks(u16 n)
{
    u16 t = ticks();
    while ((u16)(ticks() - t) < n) { }
}

static int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void str_cpy(char *d, const char *s) { while ((*d++ = *s++)) { } }
static void str_cat(char *d, const char *s) { while (*d) d++; str_cpy(d, s); }

static void mmss(u16 secs, char *out)
{
    out[0] = (char)('0' + secs / 600 % 10);
    out[1] = (char)('0' + secs / 60 % 10);
    out[2] = ':';
    out[3] = (char)('0' + secs % 60 / 10);
    out[4] = (char)('0' + secs % 10);
    out[5] = 0;
}

/* ------------------------------------------------------------------ */
/* Graphics: back buffer 3000:0000 via FS                             */
/* ------------------------------------------------------------------ */

#define W 320
#define H 200

static void fs_backbuffer(void)
{
    __asm__ volatile ("movw $0x3000, %%ax\n\tmovw %%ax, %%fs" : : : "ax");
}

static void seg_restore(void)
{
    __asm__ volatile ("movw %%ds, %%ax\n\tmovw %%ax, %%fs\n\tmovw %%ax, %%gs" : : : "ax");
}

static inline void pset(int x, int y, u8 c)
{
    if ((unsigned)x >= W || (unsigned)y >= H) return;
    u32 off = (u32)y * W + (u32)x;
    __asm__ volatile ("movb %1, %%fs:(%0)" : : "r"(off), "q"(c) : "memory");
}

static inline u8 pget(int x, int y)
{
    u8 c;
    u32 off = (u32)y * W + (u32)x;
    __asm__ volatile ("movb %%fs:(%1), %0" : "=q"(c) : "r"(off) : "memory");
    return c;
}

static void hline(int x, int y, int w, u8 c)
{
    if ((unsigned)y >= H) return;
    if (x < 0) { w += x; x = 0; }
    if (x + w > W) w = W - x;
    if (w <= 0) return;
    {
        u32 off = (u32)y * W + (u32)x, n = (u32)w;
        __asm__ volatile ("pushw %%es\n\tmovw $0x3000, %%dx\n\tmovw %%dx, %%es\n\t"
                          "cld\n\trep stosb\n\tpopw %%es"
                          : "+D"(off), "+c"(n) : "a"(c) : "dx", "memory");
    }
}

static void fill(int x, int y, int w, int h, u8 c)
{
    int i;
    for (i = 0; i < h; i++) hline(x, y + i, w, c);
}

static void frame(int x, int y, int w, int h, u8 c)
{
    int i;
    hline(x, y, w, c);
    hline(x, y + h - 1, w, c);
    for (i = 0; i < h; i++) { pset(x, y + i, c); pset(x + w - 1, y + i, c); }
}

static void disc(int cx, int cy, int r, u8 c)
{
    int x, y;
    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++)
            if (x * x + y * y <= r * r) pset(cx + x, cy + y, c);
}

static void blit(void)
{
    __asm__ volatile ("pushw %%ds\n\tpushw %%es\n\t"
                      "movw $0x3000, %%ax\n\tmovw %%ax, %%ds\n\t"
                      "movw $0xA000, %%ax\n\tmovw %%ax, %%es\n\t"
                      "xorl %%esi, %%esi\n\txorl %%edi, %%edi\n\t"
                      "movl $16000, %%ecx\n\tcld\n\trep movsl\n\t"
                      "popw %%es\n\tpopw %%ds"
                      : : : "ax", "ecx", "esi", "edi", "memory");
}

static u8 font[1024];

static void font_init(void)
{
    u8 *dst = font;
    __asm__ volatile ("pushw %%ds\n\tpushw %%es\n\tpushl %%ebp\n\t"
                      "movw $0x1130, %%ax\n\tmovb $3, %%bh\n\tint $0x10\n\t"
                      "movw %%es, %%dx\n\tmovw %%ds, %%ax\n\tmovw %%ax, %%es\n\t"
                      "movw %%dx, %%ds\n\tmovw %%bp, %%si\n\tmovw $1024, %%cx\n\t"
                      "cld\n\trep movsb\n\tpopl %%ebp\n\tpopw %%es\n\tpopw %%ds"
                      : "+D"(dst) : : "ax", "bx", "cx", "dx", "si", "memory");
}

static void draw_char(int x, int y, char ch, u8 c, int scale)
{
    const u8 *g = &font[((u8)ch & 0x7F) * 8];
    int r, b;
    for (r = 0; r < 8; r++)
        for (b = 0; b < 8; b++)
            if (g[r] & (0x80 >> b)) {
                if (scale == 1) pset(x + b, y + r, c);
                else fill(x + b * scale, y + r * scale, scale, scale, c);
            }
}

static void text(int x, int y, const char *s, u8 c)
{
    while (*s) { draw_char(x, y, *s++, c, 1); x += 8; }
}

static void text_big(int x, int y, const char *s, u8 c, int scale)
{
    while (*s) { draw_char(x, y, *s++, c, scale); x += 8 * scale; }
}

static void text_center(int y, const char *s, u8 c, int scale)
{
    text_big((W - str_len(s) * 8 * scale) / 2, y, s, c, scale);
}

static void text_right(int xr, int y, const char *s, u8 c)
{
    text(xr - str_len(s) * 8, y, s, c);
}

static void pal_rgb(u8 i, u8 r, u8 g, u8 b)
{
    outb(0x3C8, i);
    outb(0x3C9, r);
    outb(0x3C9, g);
    outb(0x3C9, b);
}

/* ------------------------------------------------------------------ */
/* Mouse: VMware absolute mouse, falling back to polled PS/2          */
/* ------------------------------------------------------------------ */

static int mx = W / 2, my = H / 2;
static u8 mbtn;
static int mouse_ok, vm_abs;

static u32 vmport(u32 cmd, u32 arg, u32 *b, u32 *c)
{
    u32 a = 0x564D5868, bb = arg, cc = cmd, dd = 0x5658;
    __asm__ volatile ("inl %%dx, %%eax" : "+a"(a), "+b"(bb), "+c"(cc), "+d"(dd) : : "memory");
    if (b) *b = bb;
    if (c) *c = cc;
    return a;
}

static void vmmouse_init(void)
{
    u32 b, n;
    int found = 0;
    vmport(10, 0, &b, 0);
    if (b != 0x564D5868) return;
    vmport(41, 0x45414552, 0, 0);
    n = vmport(40, 0, 0, 0);
    if ((n & 0xFFFF0000u) == 0xFFFF0000u) return;
    n &= 0xFFFF;
    while (n--) if (vmport(39, 1, 0, 0) == 0x3442554A) found = 1;
    if (!found) return;
    vmport(41, 0x53424152, 0, 0);
    vm_abs = 1;
}

static int kbc_wait_write(void) { u16 n = 0; while (inb(0x64) & 2) if (++n == 0) return 0; return 1; }
static int kbc_wait_read(void) { u16 n = 0; while (!(inb(0x64) & 1)) if (++n == 0) return 0; return 1; }
static void kbc_cmd(u8 c) { kbc_wait_write(); outb(0x64, c); }

static int mouse_send(u8 b)
{
    kbc_cmd(0xD4);
    kbc_wait_write();
    outb(0x60, b);
    if (!kbc_wait_read()) return 0;
    return inb(0x60) == 0xFA;
}

static void mouse_init(void)
{
    __asm__ volatile ("cli");
    kbc_cmd(0xA8);
    kbc_cmd(0x60);
    kbc_wait_write();
    outb(0x60, 0x45);
    mouse_ok = mouse_send(0xF6);
    if (mouse_ok) mouse_ok = mouse_send(0xF4);
    __asm__ volatile ("sti");
    if (mouse_ok) vmmouse_init();
}

static void mouse_shutdown(void)
{
    u16 n;
    if (vm_abs) vmport(41, 0xF5, 0, 0);
    vm_abs = 0;
    if (!mouse_ok) return;
    __asm__ volatile ("cli");
    mouse_send(0xF5);
    for (n = 0; n < 64 && (inb(0x64) & 0x21) == 0x21; n++) inb(0x60);
    kbc_cmd(0x60);
    kbc_wait_write();
    outb(0x60, 0x65);
    __asm__ volatile ("sti");
}

static u8 pkt[3];
static int pkt_n;

static int mouse_poll(void)
{
    int changed = 0;
    if (!mouse_ok) return 0;
    while ((inb(0x64) & 0x21) == 0x21) {
        u8 b = inb(0x60);
        if (pkt_n == 0 && !(b & 0x08)) continue;
        pkt[pkt_n++] = b;
        if (pkt_n < 3) continue;
        pkt_n = 0;
        if ((pkt[0] & 0xC0) || vm_abs) continue;
        mx += (int)pkt[1] - ((pkt[0] << 4) & 0x100);
        my -= (int)pkt[2] - ((pkt[0] << 3) & 0x100);
        if (mx < 0) mx = 0;
        if (mx > W - 1) mx = W - 1;
        if (my < 0) my = 0;
        if (my > H - 1) my = H - 1;
        mbtn = pkt[0] & 7;
        changed = 1;
    }
    while (vm_abs) {
        u32 st = vmport(40, 0, 0, 0), x, y, btn;
        if ((st & 0xFFFF0000u) == 0xFFFF0000u || (st & 0xFFFF) < 4) break;
        btn = vmport(39, 4, &x, &y);
        mx = (int)((x & 0xFFFF) * W >> 16);
        my = (int)((y & 0xFFFF) * H >> 16);
        mbtn = (u8)((btn & 0x20) ? 1 : 0);
        changed = 1;
    }
    return changed;
}

static const u16 cur_mask[12] = {
    0x8000,0xC000,0xE000,0xF000,0xF800,0xFC00,0xFE00,0xFF00,0xF800,0xD800,0x8C00,0x0C00
};
static const u16 cur_fill[12] = {
    0x0000,0x4000,0x6000,0x7000,0x7800,0x7C00,0x7E00,0x7000,0x5000,0x0800,0x0800,0x0000
};
static u8 under[96];
static u8 cur_white, cur_black;

static void present(void)
{
    int r, b;
    for (r = 0; r < 12; r++)
        for (b = 0; b < 8; b++) {
            int x = mx + b, y = my + r;
            under[r * 8 + b] = (x < W && y < H) ? pget(x, y) : 0;
            if (cur_mask[r] & (0x8000 >> b))
                pset(x, y, (cur_fill[r] & (0x8000 >> b)) ? cur_white : cur_black);
        }
    blit();
    for (r = 0; r < 12; r++)
        for (b = 0; b < 8; b++)
            if (mx + b < W && my + r < H) pset(mx + b, my + r, under[r * 8 + b]);
}

static int hit(int x, int y, int w, int h)
{
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

/* ------------------------------------------------------------------ */
/* FAT12 reader (BIOS int 13h, drive A:)                              */
/* ------------------------------------------------------------------ */

#define SEG_AUDIO 0x4000
#define SEG_DISK  0x5000
#define FAT_OFF   0x2000

static int read_sector(u16 lba, u16 seg, u16 off)
{
    int tries;
    u16 cyl = lba / 36, head = (lba / 18) & 1, sec = lba % 18 + 1;
    for (tries = 0; tries < 4; tries++) {
        u16 ax = 0x0201, cx = (u16)((cyl << 8) | sec), dx = (u16)(head << 8);
        __asm__ volatile ("pushw %%es\n\tpushl %%ebp\n\tmovw %[seg], %%es\n\t"
                          "stc\n\tint $0x13\n\tsbbw %%ax, %%ax\n\t"
                          "popl %%ebp\n\tpopw %%es"
                          : "+a"(ax), "+d"(dx)
                          : "b"(off), "c"(cx), [seg] "S"(seg)
                          : "memory", "cc");
        if (ax == 0) return 1;
        ax = 0;
        __asm__ volatile ("pushl %%ebp\n\tint $0x13\n\tpopl %%ebp"
                          : "+a"(ax) : "d"((u16)0) : "memory", "cc");
    }
    return 0;
}

static int disk_ready;

static int disk_init(void)
{
    u16 i;
    for (i = 0; i < 14; i++)
        if (!read_sector((u16)(19 + i), SEG_DISK, (u16)(i * 512))) return 0;
    for (i = 0; i < 9; i++)
        if (!read_sector((u16)(1 + i), SEG_DISK, (u16)(FAT_OFF + i * 512))) return 0;
    disk_ready = 1;
    return 1;
}

static u16 fat_next(u16 c)
{
    u16 v = peekw(SEG_DISK, (u16)(FAT_OFF + c * 3 / 2));
    return (c & 1) ? (u16)(v >> 4) : (u16)(v & 0x0FFF);
}

/* find "NAME.EXT" in the root directory; returns entry offset or -1 */
static int find_entry(const char *name)
{
    char want[11];
    int i, k, n = 0;
    for (k = 0; k < 11; k++) want[k] = ' ';
    for (k = 0; name[n] && name[n] != '.' && k < 8; k++) want[k] = name[n++];
    while (name[n] && name[n] != '.') n++;
    if (name[n] == '.') n++;
    for (k = 8; name[n] && k < 11; k++) want[k] = name[n++];
    for (k = 0; k < 11; k++) if (want[k] >= 'a' && want[k] <= 'z') want[k] = (char)(want[k] - 32);

    for (i = 0; i < 224; i++) {
        u16 e = (u16)(i * 32);
        u8 first = peekb(SEG_DISK, e);
        if (first == 0) break;
        if (first == 0xE5 || (peekb(SEG_DISK, (u16)(e + 11)) & 0x18)) continue;
        for (k = 0; k < 11; k++) if ((char)peekb(SEG_DISK, (u16)(e + k)) != want[k]) break;
        if (k == 11) return e;
    }
    return -1;
}

/* load a file to seg:off (up to 64 KB); returns size or 0 */
static u16 load_to(const char *name, u16 seg, u16 off)
{
    int e = find_entry(name);
    u16 c, done = 0;
    u32 size;
    if (e < 0) return 0;
    c = peekw(SEG_DISK, (u16)(e + 26));
    size = (u32)peekw(SEG_DISK, (u16)(e + 28)) | ((u32)peekw(SEG_DISK, (u16)(e + 30)) << 16);
    if (size > 65024u) size = 65024u;
    while (c >= 2 && c < 0xFF0 && done < size) {
        if (!read_sector((u16)(c + 31), seg, (u16)(off + done))) return 0;
        done = (u16)(done + 512);
        c = fat_next(c);
    }
    return (u16)size;
}

/* ------------------------------------------------------------------ */
/* Sound Blaster 16: 8-bit single-cycle DMA on channel 1              */
/* ------------------------------------------------------------------ */

#define SB 0x220
#define RATE 8000u

static int sb_ok;

static void sb_write(u8 v)
{
    u16 n = 0;
    while ((inb(SB + 0xC) & 0x80) && ++n) { }
    outb(SB + 0xC, v);
}

static int sb_reset(void)
{
    u16 n;
    outb(SB + 6, 1);
    for (n = 0; n < 200; n++) inb(0x80);
    outb(SB + 6, 0);
    for (n = 0; n < 0xFFFF; n++)
        if (inb(SB + 0xE) & 0x80) return inb(SB + 0xA) == 0xAA;
    return 0;
}

/* play len bytes from SEG_AUDIO:off */
static void sb_play(u16 off, u16 len)
{
    u32 phys = (u32)SEG_AUDIO * 16 + off;
    if (!sb_ok || len < 2) return;
    sb_write(0xD0);                         /* stop anything playing */
    outb(0x0A, 0x05);                       /* mask channel 1 */
    outb(0x0C, 0);
    outb(0x0B, 0x49);                       /* single, read, ch 1 */
    outb(0x83, (u8)(phys >> 16));
    outb(0x02, (u8)phys);
    outb(0x02, (u8)(phys >> 8));
    outb(0x03, (u8)(len - 1));
    outb(0x03, (u8)((len - 1) >> 8));
    outb(0x0A, 0x01);                       /* unmask */
    sb_write(0xD1);                         /* speaker on */
    sb_write(0x41);
    sb_write((u8)(RATE >> 8));
    sb_write((u8)RATE);
    sb_write(0xC0);                         /* 8-bit output, single cycle */
    sb_write(0x00);                         /* mono unsigned */
    sb_write((u8)(len - 1));
    sb_write((u8)((len - 1) >> 8));
}

/* bytes the DMA controller still has to send */
static u16 dma_remaining(void)
{
    u8 lo, hi;
    u16 c;
    outb(0x0C, 0);
    lo = inb(0x03);
    hi = inb(0x03);
    c = (u16)(lo | (hi << 8));
    return (u16)(c + 1);                    /* FFFFh + 1 = 0 when done */
}

static void sb_stop(void)
{
    if (!sb_ok) return;
    sb_write(0xD0);
    sb_write(0xD3);
    inb(SB + 0xE);
}

/* ------------------------------------------------------------------ */
/* Shared input                                                       */
/* ------------------------------------------------------------------ */

static u8 prev_btn;

/* returns 1 on a new left click */
static int poll_click(int *moved)
{
    int click;
    *moved = mouse_poll();
    click = (mbtn & 1) && !(prev_btn & 1);
    prev_btn = mbtn;
    return click;
}

/* ------------------------------------------------------------------ */
/* Audio player (orange theme)                                        */
/* ------------------------------------------------------------------ */

enum { A_BG = 1, A_BAR, A_PANEL, A_ORANGE, A_ORANGE_D, A_WHITE, A_GRAY,
       A_TEXT, A_DARK, A_TRACK, A_VIZ };   /* A_VIZ..A_VIZ+7 */

static void audio_palette(void)
{
    int i;
    pal_rgb(0, 0, 0, 0);
    pal_rgb(A_BG, 4, 4, 5);
    pal_rgb(A_BAR, 10, 10, 11);
    pal_rgb(A_PANEL, 15, 15, 16);
    pal_rgb(A_ORANGE, 63, 34, 0);
    pal_rgb(A_ORANGE_D, 44, 20, 0);
    pal_rgb(A_WHITE, 63, 63, 63);
    pal_rgb(A_GRAY, 30, 30, 31);
    pal_rgb(A_TEXT, 48, 48, 50);
    pal_rgb(A_DARK, 7, 7, 8);
    pal_rgb(A_TRACK, 22, 22, 24);
    for (i = 0; i < 8; i++) pal_rgb((u8)(A_VIZ + i), 63, (u8)(20 + i * 5), (u8)(i * 3));
    cur_white = A_WHITE;
    cur_black = 0;
}

static void draw_cone(int cx, int top, int bottom, int stripe_shift)
{
    int y;
    int h = bottom - top;
    for (y = top; y < bottom; y++) {
        int half = 3 + (y - top) * 26 / h;
        int band = (y - top + stripe_shift) % 24;
        u8 c = (band >= 9 && band < 14) ? A_WHITE : A_ORANGE;
        hline(cx - half, y, half * 2, c);
        pset(cx + half - 1, y, A_ORANGE_D);
    }
    fill(cx - 36, bottom, 72, 6, A_ORANGE);
    fill(cx - 38, bottom + 6, 76, 4, A_ORANGE_D);
}

static void icon_play(int x, int y, u8 c)
{
    int i;
    for (i = 0; i < 7; i++) fill(x + i, y + i / 2 + 1, 1, 12 - i, c);
}

static void icon_pause(int x, int y, u8 c)
{
    fill(x + 1, y + 1, 3, 11, c);
    fill(x + 7, y + 1, 3, 11, c);
}

static void icon_replay(int x, int y, u8 c)
{
    frame(x + 1, y + 2, 10, 9, c);
    fill(x + 8, y + 1, 4, 3, c);
}

static void icon_stop(int x, int y, u8 c) { fill(x + 1, y + 2, 9, 9, c); }

static void round_button(int x, int y, int on)
{
    disc(x + 8, y + 8, 9, on ? A_ORANGE : A_PANEL);
}

static int play_audio(const char *name)
{
    u16 len, start = 0, pos = 0, paused_at = 0;
    int playing = 0, finished = 0, moved, dirty = 1;
    u16 t0 = 0, t_last = 0xFFFF;
    char title[40], buf[8];

    audio_palette();
    if (!disk_ready && !disk_init()) return 0;
    len = load_to(name, SEG_AUDIO, 0);
    sb_ok = sb_reset();

    title[0] = 0;
    str_cat(title, "Media Player - ");
    str_cat(title, name);

#define START_PLAY(off) do { start = (off); inb(0x08); sb_play(start, (u16)(len - start)); \
        t0 = ticks(); pos = start; playing = 1; finished = 0; } while (0)

    if (len) START_PLAY(0);

    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key;
        int click = poll_click(&moved);

        /* playback position */
        if (playing) {
            u16 elapsed = (u16)(ticks() - t0);
            if (sb_ok) {
                u16 rem = dma_remaining();
                u16 p = (u16)(len - rem);
                /* done when: DMA terminal count (status bit 1), counter
                   reset/out of range, or well past the expected length */
                if ((inb(0x08) & 0x02) || rem == 0 || rem > len - start ||
                    (p < pos && elapsed > 2) ||
                    (u32)elapsed * 440u > (u32)(len - start) + 880u) p = len;
                if (p > pos || p == len) pos = p;
            } else {
                u32 p = (u32)start + (u32)(u16)(ticks() - t0) * 440u;
                pos = p > len ? len : (u16)p;
            }
            if (pos >= len) { playing = 0; finished = 1; pos = len; sb_stop(); }
            dirty = 1;
        }

        /* controls */
        if (key && (ch == 27 || ch == 'q' || ch == 'Q')) break;
        if ((key && (ch == ' ' || ch == 'k')) || (click && hit(20, 172, 20, 20))) {   /* play/pause */
            if (playing) { paused_at = pos; playing = 0; sb_stop(); }
            else if (finished || !len) { if (len) START_PLAY(0); }
            else if (len) START_PLAY(paused_at);
            dirty = 1;
        }
        if ((ch == 's') || (click && hit(46, 172, 20, 20))) {          /* stop */
            playing = 0; finished = 0; paused_at = 0; pos = 0; sb_stop(); dirty = 1;
        }
        if ((ch == 'r') || (click && hit(72, 172, 20, 20))) {          /* replay */
            if (len) START_PLAY(0);
        }
        if (click && hit(10, 150, 300, 10) && len) {                   /* seek */
            u16 off = (u16)((u32)(mx - 10) * len / 300) & 0xFFFE;
            START_PLAY(off);
        }
        if (click && hit(W - 14, 0, 14, 12)) break;                   /* close */
        if (moved) dirty = 1;

        if (!dirty && t_last == ticks()) continue;
        t_last = ticks();
        dirty = 0;

        /* ---- draw ---- */
        fill(0, 0, W, H, A_BG);
        fill(0, 0, W, 12, A_BAR);
        text(4, 2, title, A_TEXT);
        fill(W - 13, 1, 11, 10, A_PANEL);
        draw_char(W - 11, 2, 'x', A_WHITE, 1);
        fill(0, 12, W, 10, A_DARK);
        text(4, 13, "Media Playback Audio Tools", A_GRAY);

        if (!len) {
            text_center(70, "File not found", A_ORANGE, 2);
        } else {
            int i;
            draw_cone(W / 2, 32, 108, playing ? (u16)(ticks() * 2) % 24 : 0);
            /* visualiser: average amplitude around the play position */
            for (i = 0; i < 40; i++) {
                u16 p = (u16)(pos + i * 24);
                int amp = 0, k, h;
                for (k = 0; k < 8 && p + k < len; k++) {
                    int v = (int)peekb(SEG_AUDIO, (u16)(p + k)) - 128;
                    amp += v < 0 ? -v : v;
                }
                h = playing ? amp / 6 : 1;
                if (h > 22) h = 22;
                if (h < 1) h = 1;
                fill(20 + i * 7, 142 - h, 5, h, (u8)(A_VIZ + (h > 21 ? 7 : h / 3)));
            }
            if (!sb_ok) text_center(26, "No Sound Blaster: silent", A_ORANGE, 1);
        }

        /* seek bar */
        fill(10, 153, 300, 4, A_TRACK);
        if (len) {
            int px = (int)((u32)pos * 300 / len);
            fill(10, 153, px, 4, A_ORANGE);
            disc(10 + px, 155, 4, A_WHITE);
        }
        mmss((u16)(pos / RATE), buf);
        text(10, 161, buf, A_TEXT);
        mmss((u16)(len / RATE), buf);
        text_right(310, 161, buf, A_TEXT);

        /* buttons */
        fill(0, 170, W, 30, A_BAR);
        round_button(20, 172, hit(20, 172, 20, 20));
        if (playing) icon_pause(23, 174, A_WHITE); else icon_play(25, 174, A_WHITE);
        round_button(46, 172, hit(46, 172, 20, 20));
        icon_stop(49, 174, A_WHITE);
        round_button(72, 172, hit(72, 172, 20, 20));
        icon_replay(75, 174, A_WHITE);
        text(104, 177, finished ? "Finished" : playing ? "Playing" : "Paused", A_ORANGE);
        /* volume wedge */
        {
            int i;
            for (i = 0; i < 40; i++) fill(262 + i, 188 - i / 3, 1, i / 3 + 1, i < 32 ? A_ORANGE : A_GRAY);
        }
        text(8, 191, "Space play/pause  R replay  Esc close", A_GRAY);
        present();
    }
    sb_stop();
    return 1;
}

/* ------------------------------------------------------------------ */
/* Video player ("OtherFlix", red / black theme, RGB332 palette)      */
/* ------------------------------------------------------------------ */

#define NFRAMES 32
#define FRAME_BYTES 4000
#define V_RED   0xE0
#define V_DRED  0x80
#define V_WHITE 0xFF
#define V_GRAY  0x92
#define V_DGRAY 0x49
#define V_DARK  0x24
#define VX 40
#define VY 18

static void rgb332_palette(void)
{
    u16 i;
    outb(0x3C8, 0);
    for (i = 0; i < 256; i++) {
        outb(0x3C9, (u8)(((i >> 5) & 7) * 63 / 7));
        outb(0x3C9, (u8)(((i >> 2) & 7) * 63 / 7));
        outb(0x3C9, (u8)((i & 3) * 63 / 3));
    }
    cur_white = V_WHITE;
    cur_black = 0;
}

static u16 frame_seg(int k) { return (u16)(0x6000 + (k / 16) * 0x1000); }
static u16 frame_off(int k) { return (u16)((k % 16) * FRAME_BYTES); }

static void draw_frame(int k)
{
    int x, y;
    u16 seg = frame_seg(k), off = frame_off(k);
    for (y = 0; y < 50; y++)
        for (x = 0; x < 80; x++) {
            u8 c = peekb(seg, (u16)(off + y * 80 + x));
            fill(VX + x * 3, VY + y * 3, 3, 3, c);
        }
}

static void ta_dum(void)
{
    gmu_speaker_tone(110);
    wait_ticks(2);
    gmu_speaker_off();
    wait_ticks(1);
    gmu_speaker_tone(73);
    wait_ticks(7);
    gmu_speaker_off();
}

static void flix_logo(int scale, int y)
{
    const char *s = "OTHERFLIX";
    int x = (W - 9 * 8 * scale) / 2, i;
    for (i = 0; s[i]; i++) {
        draw_char(x + i * 8 * scale + scale / 2, y + scale / 2, s[i], V_DRED, scale);
        draw_char(x + i * 8 * scale, y, s[i], V_RED, scale);
    }
}

static int play_video(void)
{
    int loaded = 0, k, cur = 0, playing = 0, finished = 0, moved, dirty = 1;
    u16 t0 = 0, t_last = 0xFFFF;
    char name[8], buf[8];

    rgb332_palette();

    /* intro */
    for (k = 1; k <= 3; k++) {
        fill(0, 0, W, H, 0);
        flix_logo(k, 100 - 4 * k);
        blit();
        wait_ticks(2);
    }
    ta_dum();

    /* preload all frames so playback is smooth */
    if (disk_ready || disk_init()) {
        str_cpy(name, "V00.RAW");
        for (k = 0; k < NFRAMES; k++) {
            name[1] = (char)('0' + (k + 1) / 10);
            name[2] = (char)('0' + (k + 1) % 10);
            if (load_to(name, frame_seg(k), frame_off(k)) != FRAME_BYTES) break;
            loaded++;
            fill(0, 0, W, H, 0);
            flix_logo(3, 88);
            fill(100, 130, 120, 3, V_DARK);
            fill(100, 130, 120 * loaded / NFRAMES, 3, V_RED);
            blit();
        }
    }
    if (loaded) { playing = 1; t0 = ticks(); }

    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved);

        if (playing) {
            int f = (int)((u32)(u16)(ticks() - t0) * 80u / 182u);
            if (f >= loaded) { f = loaded - 1; playing = 0; finished = 1; }
            if (f != cur) { cur = f; dirty = 1; }
        }

#define SEEK(f) do { cur = (f); if (cur < 0) cur = 0; if (cur >= loaded) cur = loaded - 1; \
        t0 = (u16)(ticks() - (u16)((u32)cur * 182u / 80u)); finished = 0; dirty = 1; } while (0)

        if (key) {
            if (ch == 27 || ch == 'q' || ch == 'Q') break;
            if (scan == GMU_SCAN_RIGHT && loaded) SEEK(cur + 8);
            if (scan == GMU_SCAN_LEFT && loaded) SEEK(cur - 8);
        }
        if (loaded && (ch == ' ' || ch == 13 || (click && hit(10, 178, 18, 18)) ||
                       (click && hit(VX, VY, 240, 150)))) {
            if (finished) { SEEK(0); playing = 1; }
            else if (playing) playing = 0;
            else { SEEK(cur); playing = 1; }
            dirty = 1;
        }
        if (loaded && (ch == 'r' || (click && hit(34, 178, 18, 18)))) { SEEK(0); playing = 1; }
        if (loaded && click && hit(10, 168, 300, 8)) {
            SEEK((mx - 10) * loaded / 300);
            playing = 1;
        }
        if (click && hit(W - 14, 0, 14, 14)) break;
        if (moved) dirty = 1;

        if (!dirty && t_last == ticks()) continue;
        t_last = ticks();
        dirty = 0;

        fill(0, 0, W, H, 0);
        text(6, 4, "OTHERFLIX", V_RED);
        text(7, 4, "OTHERFLIX", V_RED);
        text_right(W - 18, 4, "OtherSide Original", V_GRAY);
        draw_char(W - 11, 4, 'x', V_WHITE, 1);
        if (!loaded) {
            text_center(90, "Video files V01-V32.RAW", V_WHITE, 1);
            text_center(102, "not found", V_GRAY, 1);
        } else {
            draw_frame(cur);
            if (!playing) {
                disc(VX + 120, VY + 75, 16, V_DARK);
                if (finished) text(VX + 113, VY + 71, "R", V_WHITE);
                else icon_play(VX + 116, VY + 69, V_WHITE);
            }
            /* progress */
            fill(10, 171, 300, 3, V_DGRAY);
            fill(10, 171, 300 * (cur + 1) / loaded, 3, V_RED);
            disc(10 + 300 * (cur + 1) / loaded, 172, 4, V_RED);
            if (playing) icon_pause(12, 180, V_WHITE); else icon_play(14, 180, V_WHITE);
            icon_replay(36, 181, V_WHITE);
            mmss((u16)(cur * 10 / 80), buf);
            text(60, 183, buf, V_WHITE);
            text(104, 183, "Intro", V_GRAY);
            mmss((u16)(loaded * 10 / 80), buf);
            text_right(310, 183, buf, V_GRAY);
        }
        present();
    }
    return 1;
}

/* ------------------------------------------------------------------ */

u16 media_main(void)
{
    char arg[16];
    int i = 0;

    if (media_arg && media_arg != 0xFFFF) {
        const char *p = (const char *)(u32)media_arg;
        while (*p == ' ') p++;
        while (p[i] && p[i] != ' ' && i < 15) { arg[i] = p[i]; i++; }
    }
    arg[i] = 0;
    if (!arg[0]) str_cpy(arg, "FAAH.RAW");

    bios_set_mode(0x0013);
    fs_backbuffer();
    font_init();
    mouse_init();

    if ((arg[0] == 'V' || arg[0] == 'v') && (arg[1] == 'I' || arg[1] == 'i' ||
        (arg[1] >= '0' && arg[1] <= '9')))
        play_video();
    else
        play_audio(arg);

    mouse_shutdown();
    seg_restore();
    bios_set_mode(0x0003);
    return 0;
}

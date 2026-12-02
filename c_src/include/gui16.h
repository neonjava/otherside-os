/*
 * gui16.h - shared mode-13h GUI toolkit for OtherSide OS graphical apps
 * (CAMERA.BIN, PAINT.BIN, GAMES.BIN, TOOLS.BIN).
 *
 * Usage:   #include "gui16.h"
 *          GUI_APP(my_main)          -- my_main(void) returns u16, arg in app_arg
 *
 * Memory map used by apps:
 *   2000:8000  program (code + data + bss), stack at 2000:FFF0
 *   3000:0000  320x200 back buffer (FS points here while drawing)
 *   4000..8000 free for app data; 5000 is used by the FAT12 reader
 */
#ifndef GUI16_H
#define GUI16_H
#include "gmuos.h"
#pragma GCC diagnostic ignored "-Wunused-function"

typedef gmu_u8  u8;
typedef gmu_u16 u16;
typedef gmu_u32 u32;

/* RGB332 colour: r,g 0..7, b 0..3 */
#define RGB(r, g, b) ((u8)(((r) << 5) | ((g) << 2) | (b)))
#define C_BLACK  0x00
#define C_WHITE  0xFF

#define GUI_APP(main_function) \
    u16 app_arg = 0xFFFF; \
    u16 app_saved_ss = 1; \
    u32 app_saved_esp = 1; \
    __asm__( \
        ".section .text.start,\"ax\"\n" \
        ".globl _start\n" \
        "_start:\n" \
        "    movw %si, app_arg\n" \
        "    movw %ss, app_saved_ss\n" \
        "    movl %esp, app_saved_esp\n" \
        "    cli\n" \
        "    movw %ds, %ax\n" \
        "    movw %ax, %ss\n" \
        "    movl $0xFFF0, %esp\n" \
        "    sti\n" \
        "    movw %ds, %ax\n" \
        "    movw %ax, %es\n" \
        "    movl $__bss_start, %edi\n" \
        "    movl $__bss_end, %ecx\n" \
        "    subl %edi, %ecx\n" \
        "    xorl %eax, %eax\n" \
        "    cld\n" \
        "    rep stosb\n" \
        "    calll " #main_function "\n" \
        "    cli\n" \
        "    movw app_saved_ss, %ss\n" \
        "    movl app_saved_esp, %esp\n" \
        "    sti\n" \
        "    retw\n" \
        ".text\n" \
    );

extern u16 app_arg;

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

static u16 draw_seg = 0x3000;

/* point all drawing at a 320x200 surface in segment seg */
static void draw_target(u16 seg)
{
    draw_seg = seg;
    __asm__ volatile ("movw %0, %%fs" : : "r"(seg));
}

static void fs_backbuffer(void) { draw_target(0x3000); }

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
        __asm__ volatile ("pushw %%es\n\tmovw %%dx, %%es\n\t"
                          "cld\n\trep stosb\n\tpopw %%es"
                          : "+D"(off), "+c"(n) : "a"(c), "d"(draw_seg) : "memory");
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
        changed = 1;
        if ((pkt[0] & 7) != mbtn) { mbtn = pkt[0] & 7; break; }
    }
    while (vm_abs) {
        u32 st = vmport(40, 0, 0, 0), x, y, btn;
        if ((st & 0xFFFF0000u) == 0xFFFF0000u || (st & 0xFFFF) < 4) break;
        btn = vmport(39, 4, &x, &y);
        mx = (int)((x & 0xFFFF) * W >> 16);
        my = (int)((y & 0xFFFF) * H >> 16);
        changed = 1;
        {
            u8 nb = (u8)(((btn & 0x20) ? 1 : 0) | ((btn & 0x10) ? 2 : 0));
            if (nb != mbtn) { mbtn = nb; break; }   /* one button change per poll */
        }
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
/* Extras                                                             */
/* ------------------------------------------------------------------ */

static inline void outw(u16 port, u16 v) { __asm__ volatile ("outw %0, %1" : : "a"(v), "Nd"(port)); }
static inline void outl(u16 port, u32 v) { __asm__ volatile ("outl %0, %1" : : "a"(v), "Nd"(port)); }
static inline u32 inl(u16 port) { u32 v; __asm__ volatile ("inl %1, %0" : "=a"(v) : "Nd"(port)); return v; }

static inline void pokeb(u16 seg, u16 off, u8 v)
{
    __asm__ volatile ("movw %0, %%gs\n\tmovb %2, %%gs:(%1)"
                      : : "r"(seg), "r"((u32)off), "q"(v) : "memory");
}

static void rgb332_palette(void)
{
    u16 i;
    outb(0x3C8, 0);
    for (i = 0; i < 256; i++) {
        outb(0x3C9, (u8)(((i >> 5) & 7) * 63 / 7));
        outb(0x3C9, (u8)(((i >> 2) & 7) * 63 / 7));
        outb(0x3C9, (u8)((i & 3) * 63 / 3));
    }
    cur_white = C_WHITE;
    cur_black = C_BLACK;
}

/* BIOS wait (int 15h AH=86h), microseconds */
static void sleep_us(u32 us)
{
    u16 ax = 0x8600, cx = (u16)(us >> 16), dx = (u16)us;
    __asm__ volatile ("pushl %%ebp\n\tint $0x15\n\tpopl %%ebp"
                      : "+a"(ax), "+c"(cx), "+d"(dx) : : "memory", "cc");
}

/* one ~70 Hz frame */
static void vsync(void) { sleep_us(14000); }

static u32 rnd_state = 12345;
static u16 rnd(void)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return (u16)(rnd_state >> 16) & 0x7FFF;
}
static void rnd_seed(void) { rnd_state ^= ticks() * 2654435761u; }

static int iabs(int v) { return v < 0 ? -v : v; }

static void line(int x0, int y0, int x1, int y1, u8 c)
{
    int dx = iabs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -iabs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        pset(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        {
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
}

static void ring(int cx, int cy, int r, u8 c)
{
    int x, y;
    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++) {
            int d = x * x + y * y;
            if (d <= r * r && d > (r - 1) * (r - 1)) pset(cx + x, cy + y, c);
        }
}

/* unsigned to decimal */
static char *utoa(u32 v, char *buf)
{
    char tmp[12];
    int n = 0, i = 0;
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) buf[i++] = tmp[--n];
    buf[i] = 0;
    return buf;
}

static char *itoa_s(int v, char *buf)
{
    if (v < 0) { buf[0] = '-'; utoa((u32)-v, buf + 1); return buf; }
    return utoa((u32)v, buf);
}

static void hex_str(u32 v, int digits, char *buf)
{
    int i;
    for (i = digits - 1; i >= 0; i--) { u8 d = (u8)(v & 15); buf[i] = (char)(d < 10 ? '0' + d : 'A' + d - 10); v >>= 4; }
    buf[digits] = 0;
}

static int str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a++, y = *b++;
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return 0;
    }
    return *a == *b;
}

static void text_shadow(int x, int y, const char *s, u8 c)
{
    text(x + 1, y + 1, s, C_BLACK);
    text(x, y, s, c);
}

/* first word of the CLI parameter string, upper-cased */
static void get_arg(char *out, int max)
{
    int i = 0;
    if (app_arg && app_arg != 0xFFFF) {
        const char *p = (const char *)(u32)app_arg;
        while (*p == ' ') p++;
        while (p[i] && p[i] != ' ' && i < max - 1) {
            char ch = p[i];
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
            out[i++] = ch;
        }
    }
    out[i] = 0;
}

/* 3D-ish button; returns nothing, use hit() for clicks */
static void button(int x, int y, int w, int h, const char *label, u8 bg, u8 fg)
{
    int on = hit(x, y, w, h);
    fill(x, y, w, h, on ? (u8)(bg | 0x49) : bg);
    hline(x, y, w, (u8)(bg | 0x92));
    hline(x, y + h - 1, w, C_BLACK);
    text(x + (w - str_len(label) * 8) / 2, y + (h - 8) / 2, label, fg);
}

static void gui_begin(void)
{
    bios_set_mode(0x0013);
    fs_backbuffer();
    font_init();
    rgb332_palette();
    mouse_init();
    rnd_seed();
}

static void gui_end(void)
{
    gmu_speaker_off();
    mouse_shutdown();
    seg_restore();
    bios_set_mode(0x0003);          /* back to text mode for the CLI */
}

/* drain pending keys */
static void flush_keys(void) { while (gmu_check_key()) { } }

/* ------------------------------------------------------------------ */
/* BIOS block move (int 15h AH=87h): copy between any 32-bit physical */
/* addresses, e.g. PCI memory above 1 MB <-> conventional memory      */
/* ------------------------------------------------------------------ */

static u8 bm_gdt[48];

static void bm_desc(u8 *d, u32 base)
{
    d[0] = 0xFF; d[1] = 0xFF;
    d[2] = (u8)base; d[3] = (u8)(base >> 8); d[4] = (u8)(base >> 16);
    d[5] = 0x93; d[6] = 0; d[7] = (u8)(base >> 24);
}

/* bytes must be even, <= 65536 */
static int bios_move(u32 src, u32 dst, u32 bytes)
{
    u16 ax = 0x8700, cx = (u16)(bytes / 2);
    memset(bm_gdt, 0, sizeof bm_gdt);
    bm_desc(bm_gdt + 16, src);
    bm_desc(bm_gdt + 24, dst);
    __asm__ volatile ("pushw %%es\n\tpushl %%ebp\n\tpushw %%ds\n\tpopw %%es\n\t"
                      "stc\n\tint $0x15\n\tsbbw %%ax, %%ax\n\t"
                      "popl %%ebp\n\tpopw %%es"
                      : "+a"(ax), "+c"(cx)
                      : "S"((u16)(u32)bm_gdt)
                      : "bx", "dx", "di", "memory", "cc");
    return ax == 0;
}

/* physical address of a pointer in our data segment (DS = 2000h) */
static u32 phys_of(const void *p) { return 0x20000u + (u16)(u32)p; }

/* ------------------------------------------------------------------ */
/* PCI configuration space (mechanism #1)                             */
/* ------------------------------------------------------------------ */

static u32 pci_read(u8 bus, u8 dev, u8 fn, u8 reg)
{
    outl(0xCF8, 0x80000000u | ((u32)bus << 16) | ((u32)dev << 11) | ((u32)fn << 8) | (reg & 0xFC));
    return inl(0xCFC);
}

static void pci_write(u8 bus, u8 dev, u8 fn, u8 reg, u32 v)
{
    outl(0xCF8, 0x80000000u | ((u32)bus << 16) | ((u32)dev << 11) | ((u32)fn << 8) | (reg & 0xFC));
    outl(0xCFC, v);
}

/* ------------------------------------------------------------------ */
/* Host link: ivshmem shared memory filled by hostlink/hostlink.py    */
/* ------------------------------------------------------------------ */

#define HL_SLOT0    0x1000u        /* frame slots: the host fills one while */
#define HL_SLOT1    0x27000u       /* we copy the other (slot = seq & 1)    */
#define HL_SLOTPAL  0xFC00u        /* + per-frame palette (120 x RGB)       */
#define HL_SAVE     0x11000u
#define HL_PAL      0x20C00u
#define HL_THUMBS   0x21000u
#define HL_RESULTS  0x200u
#define HL_HDR      0x180

static u32 hl_base;                 /* physical address, 0 = not present */
static u8 hl_hdr[HL_HDR];

static u32 hl_u32(int off) { return *(u32 *)(hl_hdr + off); }

static int hl_read_hdr(void) { return hl_base && bios_move(hl_base, phys_of(hl_hdr), HL_HDR); }

static int hostlink_find(void)
{
    u8 dev;
    for (dev = 0; dev < 32; dev++) {
        u32 id = pci_read(0, dev, 0, 0), bar, cmd;
        if (id != 0x11101AF4u) continue;            /* Red Hat ivshmem */
        bar = pci_read(0, dev, 0, 0x18);             /* BAR2: shared memory */
        if (bar & 1) continue;
        if ((bar & 6) == 4 && pci_read(0, dev, 0, 0x1C)) continue;   /* above 4 GB */
        cmd = pci_read(0, dev, 0, 4);
        if (!(cmd & 2)) pci_write(0, dev, 0, 4, cmd | 2);
        hl_base = bar & 0xFFFFFFF0u;
        if (hl_read_hdr() && hl_hdr[0] == 'O' && hl_hdr[1] == 'S' && hl_hdr[2] == 'C' && hl_hdr[3] == 'A'
            && hl_hdr[5] == '2')
            return 1;
        hl_base = 0;
    }
    return 0;
}

/* guest -> host block at 0x40: want, save_req, flags, save_kind */
static u32 hl_guest[4];
/* guest -> host block at 0x80: source, command, query text */
static struct {
    u32 source, cmd_seq, cmd, a1, a2, a3, r[6];
    char text[48];
} hl_g2;

static void hl_push(void)
{
    if (!hl_base) return;
    bios_move(phys_of(hl_guest), hl_base + 0x40, 16);
    bios_move(phys_of(&hl_g2), hl_base + 0x80, sizeof hl_g2);
}

/* send a command (waits up to ~60 ms for the previous one); 1 = sent */
static int hl_cmd(u32 cmd, u32 a1, u32 a2, u32 a3)
{
    int t;
    if (!hl_base) return 0;
    for (t = 0; t < 30; t++) {
        hl_read_hdr();
        if (hl_u32(0x100) == hl_g2.cmd_seq) break;
        sleep_us(2000);
    }
    if (t == 30) return 0;
    hl_g2.cmd = cmd; hl_g2.a1 = a1; hl_g2.a2 = a2; hl_g2.a3 = a3;
    hl_g2.cmd_seq++;
    hl_push();
    return 1;
}

/* keep the host source running; call every loop */
static void hl_want(u32 source)
{
    hl_guest[0]++;
    hl_g2.source = source;
    hl_push();
    hl_read_hdr();
}

/* adaptive-palette frames use indices 16..135; every other frame we shift
 * them to 136..255 so the new palette never touches the one on screen */
static u8 hl_half;
static u8 hl_palbuf[360];

static void shift_backbuffer(void)
{
    __asm__ volatile ("pushw %%es\n\tmovw $0x3000, %%ax\n\tmovw %%ax, %%es\n\t"
                      "xorl %%edi, %%edi\n\tmovl $16000, %%ecx\n"
                      "1:\taddl $0x78787878, %%es:(%%edi)\n\taddl $4, %%edi\n\tloop 1b\n\t"
                      "popw %%es"
                      : : : "eax", "ecx", "edi", "memory", "cc");
}

/* fetch the newest frame into the back buffer; 1 = new frame.
 * Call after hl_want()/hl_read_hdr(). *last = last seen sequence. */
static int hl_frame(u32 *last)
{
    u32 seq = hl_u32(0x08), slot;
    int i;
    if (!hl_base || seq == *last) return 0;
    *last = seq;
    slot = hl_base + ((seq & 1) ? HL_SLOT1 : HL_SLOT0);
    bios_move(slot, 0x30000, 64000);
    if (hl_u32(0x18) == 1) {
        bios_move(slot + HL_SLOTPAL, phys_of(hl_palbuf), 360);
        hl_half ^= 1;
        if (hl_half) shift_backbuffer();
        outb(0x3C8, (u8)(16 + hl_half * 120));
        for (i = 0; i < 360; i++) outb(0x3C9, hl_palbuf[i]);
    }
    return 1;
}

/* send a 320x200 indexed picture (at physical src) + 6-bit palette to be saved
 * as PNG on the host; kind 0 = photo, 1 = paint */
static void hl_save(u32 src, const u8 *pal768, u32 kind)
{
    if (!hl_base) return;
    bios_move(src, hl_base + HL_SAVE, 64000);
    bios_move(phys_of(pal768), hl_base + HL_PAL, 768);
    hl_read_hdr();
    hl_guest[3] = kind;
    hl_guest[1] = hl_u32(0x50) + 1;
    hl_push();
}

/* 1 = saved, 0 = still waiting */
static int hl_save_done(void) { return hl_read_hdr() && hl_u32(0x50) == hl_guest[1]; }

/* read the current VGA palette (256 x 3) */
static void pal_read(u8 *p)
{
    int i;
    outb(0x3C7, 0);
    for (i = 0; i < 768; i++) p[i] = inb(0x3C9);
}

/* ------------------------------------------------------------------ */
/* Launcher screen: grid of app cards; returns index or -1 (Esc / x)  */
/* ------------------------------------------------------------------ */

typedef void (*card_art_fn)(int i, int x, int y);

static int launcher(const char *title, const char *const *names, const char *const *descs,
                    int n, u8 accent, card_art_fn art, int *sel_io)
{
    int moved, sel = *sel_io, dirty = 1, i;
    u8 bg1 = RGB(0, 0, 1), card = RGB(1, 1, 1), card_hi = RGB(2, 2, 2);
    rgb332_palette();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved);
        if (ch == 27 || (click && hit(W - 14, 0, 14, 14))) return -1;
        if (scan == GMU_SCAN_RIGHT) { sel = (sel + 1) % n; dirty = 1; }
        if (scan == GMU_SCAN_LEFT) { sel = (sel + n - 1) % n; dirty = 1; }
        if (scan == GMU_SCAN_DOWN) { sel = (sel + 2) % n; dirty = 1; }
        if (scan == GMU_SCAN_UP) { sel = (sel + n - 2) % n; dirty = 1; }
        if (ch == 13) { *sel_io = sel; return sel; }
        for (i = 0; i < n; i++) {
            int x = 8 + (i % 2) * 156, y = 24 + (i / 2) * 42;
            if (hit(x, y, 148, 38)) {
                if (sel != i && (moved || click)) { sel = i; dirty = 1; }
                if (click) { *sel_io = sel; return sel; }
            }
        }
        if (!dirty && !moved) { vsync(); continue; }
        dirty = 0;
        for (i = 0; i < H; i++) hline(0, i, W, i < 14 ? RGB(1, 1, 1) : bg1);
        text(6, 3, title, accent);
        text_right(W - 18, 3, "Esc: back", RGB(4, 4, 4));
        draw_char(W - 11, 3, 'x', C_WHITE, 1);
        for (i = 0; i < n; i++) {
            int x = 8 + (i % 2) * 156, y = 24 + (i / 2) * 42;
            fill(x + 2, y + 2, 148, 38, C_BLACK);
            fill(x, y, 148, 38, i == sel ? card_hi : card);
            if (i == sel) frame(x, y, 148, 38, accent);
            fill(x + 4, y + 4, 30, 30, C_BLACK);
            if (art) art(i, x + 4, y + 4);
            text(x + 40, y + 8, names[i], C_WHITE);
            text(x + 40, y + 22, descs[i], RGB(4, 4, 5));
        }
        present();
    }
}

#endif

/*
 * OtherSide OS 5.3 - graphical desktop (DESKTOP.BIN)
 *
 * VGA mode 13h (320x200, 256 colours), polled PS/2 mouse, double-buffered
 * drawing, window manager with z-order + taskbar, start menu, and apps:
 * File Explorer, Notepad viewer, PCX image viewer, Calculator, Clock +
 * calendar, Settings (themes, mouse speed), About, Power.
 *
 * The kernel loads this at 2000:8000 and calls it. We return:
 *   0                    -> open the full command line
 *   pointer to a string  -> kernel runs that CLI command once (e.g. "SNAKE"
 *                           or "EDIT.BIN"), then reloads the desktop
 *
 * Memory:
 *   2000:8000..         this program, then .bss
 *   2000:FFF0 (down)    private stack (SS = DS so local pointers work)
 *   3000:0000..F9FF     back buffer (64000 bytes)
 *   4000:0000..FFFF     file data (Notepad / image viewer)
 *   5000:0000           FAT12 root directory, 5000:2000 FAT
 *   A000:0000           VGA framebuffer
 *   0000:04F0..04F2     settings (BIOS inter-application area)
 */

#include "gmuos.h"

typedef gmu_u8  u8;
typedef gmu_u16 u16;
typedef gmu_u32 u32;

/* ------------------------------------------------------------------ */
/* Entry point: switch to our own stack in our segment, clear .bss.    */
/* ------------------------------------------------------------------ */

u16 desktop_run_count = 0xFFFFu;    /* AX from kernel: 0 on first boot */
u16 saved_ss = 1;
u32 saved_esp = 1;

__asm__(
    ".section .text.start,\"ax\"\n"
    ".globl _start\n"
    "_start:\n"
    "    movw %ax, desktop_run_count\n"
    "    movw %ss, saved_ss\n"
    "    movl %esp, saved_esp\n"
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
    "    calll desktop_main\n"
    "    cli\n"
    "    movw saved_ss, %ss\n"
    "    movl saved_esp, %esp\n"
    "    sti\n"
    "    retw\n"
    ".text\n"
);

/* GCC may emit calls to these for struct copies; there is no libc here. */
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

static inline void outw(u16 port, u16 v)
{
    __asm__ volatile ("outw %0, %1" : : "a"(v), "Nd"(port));
}

/* far memory through GS */
static inline u8 peekb(u16 seg, u16 off)
{
    u8 v;
    __asm__ volatile ("movw %1, %%gs\n\tmovb %%gs:(%2), %0"
                      : "=q"(v) : "r"(seg), "r"((u32)off) : "memory");
    return v;
}

static inline void pokeb(u16 seg, u16 off, u8 v)
{
    __asm__ volatile ("movw %0, %%gs\n\tmovb %2, %%gs:(%1)"
                      : : "r"(seg), "r"((u32)off), "q"(v) : "memory");
}

static inline u16 peekw(u16 seg, u16 off)
{
    return (u16)(peekb(seg, off) | ((u16)peekb(seg, (u16)(off + 1)) << 8));
}

static inline void pokew(u16 seg, u16 off, u16 v)
{
    pokeb(seg, off, (u8)v);
    pokeb(seg, (u16)(off + 1), (u8)(v >> 8));
}

static void bios_set_mode(u16 mode)
{
    __asm__ volatile ("pushl %%ebp\n\tint $0x10\n\tpopl %%ebp"
                      : "+a"(mode) : : "bx", "cx", "dx", "si", "di", "memory");
}

static u16 ticks(void) { return gmu_get_ticks(); }

static void wait_ticks(u16 n)
{
    u16 start = ticks();
    while ((u16)(ticks() - start) < n) { }
}

static u8 bcd(u8 v) { return (u8)((v >> 4) * 10 + (v & 15)); }

static void rtc_time(u8 *h, u8 *m, u8 *s)
{
    u16 c, d;
    __asm__ volatile ("pushl %%ebp\n\tmovb $2, %%ah\n\tint $0x1a\n\tpopl %%ebp"
                      : "=c"(c), "=d"(d) : : "ax", "bx", "si", "di", "memory");
    *h = bcd((u8)(c >> 8));
    *m = bcd((u8)c);
    *s = bcd((u8)(d >> 8));
}

static void rtc_date(u16 *y, u8 *mo, u8 *d)
{
    u16 c, dx;
    __asm__ volatile ("pushl %%ebp\n\tmovb $4, %%ah\n\tint $0x1a\n\tpopl %%ebp"
                      : "=c"(c), "=d"(dx) : : "ax", "bx", "si", "di", "memory");
    *y = (u16)(bcd((u8)(c >> 8)) * 100 + bcd((u8)c));
    *mo = bcd((u8)(dx >> 8));
    *d = bcd((u8)dx);
}

static u16 base_memory_kb(void)
{
    u16 kb;
    __asm__ volatile ("int $0x12" : "=a"(kb) : : "memory");
    return kb;
}

/* ------------------------------------------------------------------ */
/* Strings                                                            */
/* ------------------------------------------------------------------ */

static int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void str_cpy(char *d, const char *s) { while ((*d++ = *s++)) { } }

static void str_cat(char *d, const char *s) { while (*d) d++; str_cpy(d, s); }

static int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void ultoa(u32 v, char *out)
{
    char tmp[11];
    int n = 0, i;
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = 0;
}

static void ltoa(long v, char *out)
{
    if (v < 0) { *out++ = '-'; ultoa((u32)(-v), out); }
    else ultoa((u32)v, out);
}

static void size_str(u32 sz, char *out)
{
    if (sz < 10000) { ultoa(sz, out); str_cat(out, " B"); }
    else { ultoa((sz + 1023) / 1024, out); str_cat(out, " KB"); }
}

/* ------------------------------------------------------------------ */
/* Back buffer at 3000:0000 through FS, with a clip rectangle          */
/* ------------------------------------------------------------------ */

#define W 320
#define H 200
#define BAR_Y 186

static int clx0, cly0, clx1 = W, cly1 = H;

static void clip(int x, int y, int w, int h)
{
    clx0 = x < 0 ? 0 : x;
    cly0 = y < 0 ? 0 : y;
    clx1 = x + w > W ? W : x + w;
    cly1 = y + h > H ? H : y + h;
}

static void noclip(void) { clx0 = 0; cly0 = 0; clx1 = W; cly1 = H; }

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
    if (x < clx0 || x >= clx1 || y < cly0 || y >= cly1) return;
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
    if (y < cly0 || y >= cly1) return;
    if (x < clx0) { w -= clx0 - x; x = clx0; }
    if (x + w > clx1) w = clx1 - x;
    if (w <= 0) return;
    u32 off = (u32)y * W + (u32)x;
    u32 n = (u32)w;
    __asm__ volatile ("pushw %%es\n\t"
                      "movw $0x3000, %%dx\n\t"
                      "movw %%dx, %%es\n\t"
                      "cld\n\t"
                      "rep stosb\n\t"
                      "popw %%es"
                      : "+D"(off), "+c"(n) : "a"(c) : "dx", "memory");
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

static void line(int x0, int y0, int x1, int y1, u8 c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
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

static void blit(void)
{
    __asm__ volatile ("pushw %%ds\n\t"
                      "pushw %%es\n\t"
                      "movw $0x3000, %%ax\n\t"
                      "movw %%ax, %%ds\n\t"
                      "movw $0xA000, %%ax\n\t"
                      "movw %%ax, %%es\n\t"
                      "xorl %%esi, %%esi\n\t"
                      "xorl %%edi, %%edi\n\t"
                      "movl $16000, %%ecx\n\t"
                      "cld\n\t"
                      "rep movsl\n\t"
                      "popw %%es\n\t"
                      "popw %%ds"
                      : : : "ax", "ecx", "esi", "edi", "memory");
}

/* ------------------------------------------------------------------ */
/* Palette and themes                                                 */
/* ------------------------------------------------------------------ */

enum {
    C_BLACK = 0, C_BLUE = 1, C_GREEN = 2, C_CYAN = 3, C_RED = 4, C_BROWN = 6,
    C_LGRAY = 7, C_DGRAY = 8, C_LBLUE = 9, C_LGREEN = 10, C_LCYAN = 11,
    C_LRED = 12, C_LMAGENTA = 13, C_YELLOW = 14, C_WHITE = 15,
    C_GRAD = 64,            /* 64..95 background gradient */
    C_BAR = 100, C_BAR_HI, C_ACCENT, C_SEL, C_WIN, C_TITLE, C_TITLE2,
    C_INK, C_SHADOW, C_STAR, C_DEBIAN, C_BTN, C_PANEL, C_TITLE_OFF,
    C_FACE, C_WATERMARK
};

static u8 pal[768];

static const char *const theme_name[4] = { "Purple Night", "Ocean", "Sunset", "Matrix" };
static const u8 theme_rgb[4][15] = {
    /* top rgb, bottom rgb, accent, title, title2 */
    {  4, 2,16,  30, 8,38,   8,58,63,  10,16,44,  44, 8,40 },
    {  0, 6,16,   0,30,40,  63,50,10,   0,24,40,   0,40,48 },
    { 12, 4,20,  60,26,10,  63,60,20,  40,10,20,  58,22,10 },
    {  0, 4, 0,   0,22, 6,  20,63,20,   0,24, 6,   4,40,10 },
};

static u8 theme, mouse_speed = 1;

static void pal_set(u8 i, u8 r, u8 g, u8 b)
{
    pal[i * 3] = r; pal[i * 3 + 1] = g; pal[i * 3 + 2] = b;
}

static void pal_write(u16 level)   /* level 0..16 */
{
    u16 i;
    outb(0x3C8, 0);
    for (i = 0; i < 768; i++) outb(0x3C9, (u8)((pal[i] * level) >> 4));
}

static u8 lighten(u8 v) { return (u8)(v + 6 > 63 ? 63 : v + 6); }

static void pal_theme(void)
{
    const u8 *t = theme_rgb[theme];
    int i;
    for (i = 0; i < 32; i++)
        pal_set((u8)(C_GRAD + i),
                (u8)(t[0] + (t[3] - t[0]) * i / 31),
                (u8)(t[1] + (t[4] - t[1]) * i / 31),
                (u8)(t[2] + (t[5] - t[2]) * i / 31));
    pal_set(C_ACCENT, t[6], t[7], t[8]);
    pal_set(C_TITLE, t[9], t[10], t[11]);
    pal_set(C_TITLE2, t[12], t[13], t[14]);
    pal_set(C_WATERMARK, lighten(t[3]), lighten(t[4]), lighten(t[5]));
}

static void pal_init(void)
{
    u16 i;
    outb(0x3C7, 0);
    for (i = 0; i < 768; i++) pal[i] = inb(0x3C9);
    pal_set(C_BAR,        5,  4, 12);
    pal_set(C_BAR_HI,    24, 22, 44);
    pal_set(C_SEL,       16, 22, 50);
    pal_set(C_WIN,       56, 56, 61);
    pal_set(C_INK,        4,  4, 10);
    pal_set(C_SHADOW,     2,  1,  6);
    pal_set(C_STAR,      50, 50, 63);
    pal_set(C_DEBIAN,    54,  2, 26);
    pal_set(C_BTN,       30, 28, 52);
    pal_set(C_PANEL,     46, 46, 54);
    pal_set(C_TITLE_OFF, 24, 24, 34);
    pal_set(C_FACE,      62, 62, 63);
    pal_theme();
}

static void fade(int from, int to)
{
    int step = from < to ? 2 : -2;
    int l = from;
    for (;;) {
        u16 t = ticks();
        pal_write((u16)l);
        if (l == to) break;
        l += step;
        while (ticks() == t) { }
    }
}

/* Settings live in the BIOS inter-application area, so they survive
   launching apps (the desktop is reloaded each time) until reboot. */
static void settings_load(void)
{
    if (peekb(0, 0x4F2) == 0xA5) {
        theme = peekb(0, 0x4F0) & 3;
        mouse_speed = peekb(0, 0x4F1);
        if (mouse_speed > 2) mouse_speed = 1;
    }
}

static void settings_save(void)
{
    pokeb(0, 0x4F0, theme);
    pokeb(0, 0x4F1, mouse_speed);
    pokeb(0, 0x4F2, 0xA5);
}

/* ------------------------------------------------------------------ */
/* Text, using the BIOS 8x8 ROM font copied into our segment          */
/* ------------------------------------------------------------------ */

static u8 font[1024];

static void font_init(void)
{
    u8 *dst = font;
    __asm__ volatile ("pushw %%ds\n\t"
                      "pushw %%es\n\t"
                      "pushl %%ebp\n\t"
                      "movw $0x1130, %%ax\n\t"
                      "movb $3, %%bh\n\t"
                      "int $0x10\n\t"          /* ES:BP -> 8x8 font */
                      "movw %%es, %%dx\n\t"
                      "movw %%ds, %%ax\n\t"
                      "movw %%ax, %%es\n\t"
                      "movw %%dx, %%ds\n\t"
                      "movw %%bp, %%si\n\t"
                      "movw $1024, %%cx\n\t"
                      "cld\n\t"
                      "rep movsb\n\t"
                      "popl %%ebp\n\t"
                      "popw %%es\n\t"
                      "popw %%ds"
                      : "+D"(dst) : : "ax", "bx", "cx", "dx", "si", "memory");
}

static void draw_char(int x, int y, char ch, u8 c, int scale)
{
    const u8 *g = &font[((u8)ch & 0x7F) * 8];
    int r, b;
    if (x >= clx1 || y >= cly1 || x + 8 * scale <= clx0 || y + 8 * scale <= cly0) return;
    for (r = 0; r < 8; r++) {
        u8 bits = g[r];
        for (b = 0; b < 8; b++) {
            if (bits & (0x80 >> b)) {
                if (scale == 1) pset(x + b, y + r, c);
                else fill(x + b * scale, y + r * scale, scale, scale, c);
            }
        }
    }
}

static void text(int x, int y, const char *s, u8 c)
{
    while (*s) { draw_char(x, y, *s++, c, 1); x += 8; }
}

static void textn(int x, int y, const char *s, int n, u8 c)
{
    while (*s && n-- > 0) { draw_char(x, y, *s++, c, 1); x += 8; }
}

static void text_shadow(int x, int y, const char *s, u8 c, int scale)
{
    int i;
    for (i = 0; s[i]; i++) draw_char(x + i * 8 * scale + 1, y + 1, s[i], C_SHADOW, scale);
    for (i = 0; s[i]; i++) draw_char(x + i * 8 * scale, y, s[i], c, scale);
}

static void text_center(int y, const char *s, u8 c, int scale)
{
    text_shadow((W - str_len(s) * 8 * scale) / 2, y, s, c, scale);
}

static void text_right(int xr, int y, const char *s, u8 c)
{
    text(xr - str_len(s) * 8, y, s, c);
}

/* ------------------------------------------------------------------ */
/* Shapes                                                             */
/* ------------------------------------------------------------------ */

static void disc(int cx, int cy, int r, u8 c)
{
    int x, y;
    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++)
            if (x * x + y * y <= r * r) pset(cx + x, cy + y, c);
}

static void ring(int cx, int cy, int r_out, int r_in, u8 c, int gap)
{
    int x, y;
    for (y = -r_out; y <= r_out; y++)
        for (x = -r_out; x <= r_out; x++) {
            int d = x * x + y * y;
            if (d > r_out * r_out || d < r_in * r_in) continue;
            if (gap == 1 && y < -3 && x > -4 && x < 4) continue;      /* power */
            if (gap == 2 && x > 2 && y < 0 && y > -x) continue;       /* debian swirl */
            if (gap == 3 && (x <= 0 || y > x || -y > x)) continue;    /* right arc */
            pset(cx + x, cy + y, c);
        }
}

/* sin(i * 6 degrees) * 64 for i = 0..15 (first quadrant) */
static const signed char sin_q[16] = { 0,7,13,20,26,32,38,43,48,52,55,58,61,63,64,64 };

static int isin60(int i)
{
    i %= 60;
    if (i < 0) i += 60;
    if (i <= 15) return sin_q[i];
    if (i <= 30) return sin_q[30 - i];
    if (i <= 45) return -sin_q[i - 30];
    return -sin_q[60 - i];
}

static int icos60(int i) { return isin60(i + 15); }

/* ------------------------------------------------------------------ */
/* Mouse, polled through the 8042 (IRQ12 stays disabled)              */
/* ------------------------------------------------------------------ */

static int mx = W / 2, my = H / 2;
static u8 mbtn;
static int mouse_ok;

static int kbc_wait_write(void)
{
    u16 n = 0;
    while (inb(0x64) & 2) if (++n == 0) return 0;
    return 1;
}

static int kbc_wait_read(void)
{
    u16 n = 0;
    while (!(inb(0x64) & 1)) if (++n == 0) return 0;
    return 1;
}

static void kbc_cmd(u8 cmd) { kbc_wait_write(); outb(0x64, cmd); }

static int mouse_send(u8 b)
{
    kbc_cmd(0xD4);
    kbc_wait_write();
    outb(0x60, b);
    if (!kbc_wait_read()) return 0;
    return inb(0x60) == 0xFA;
}

/* VMware absolute mouse ("vmmouse"), emulated by QEMU/VirtualBox/VMware.
   It reports the host pointer position directly, so no mouse grab is
   needed and the cursor always follows the real pointer. */
static int vm_abs;

static u32 vmport(u32 cmd, u32 arg, u32 *b, u32 *c, u32 *d)
{
    u32 a = 0x564D5868, bb = arg, cc = cmd, dd = 0x5658;
    __asm__ volatile ("inl %%dx, %%eax"
                      : "+a"(a), "+b"(bb), "+c"(cc), "+d"(dd) : : "memory");
    if (b) *b = bb;
    if (c) *c = cc;
    if (d) *d = dd;
    return a;
}

static void vmmouse_init(void)
{
    u32 b;
    vm_abs = 0;
    vmport(10, 0, &b, 0, 0);                         /* GETVERSION */
    if (b != 0x564D5868) return;
    vmport(41, 0x45414552, 0, 0, 0);                 /* CMD: read id */
    /* The queue can still hold events from before the desktop was last
       closed; read everything and look for the id word among them. */
    {
        u32 n = vmport(40, 0, 0, 0, 0);
        int found = 0;
        if ((n & 0xFFFF0000u) == 0xFFFF0000u) return;
        n &= 0xFFFF;
        while (n--) if (vmport(39, 1, 0, 0, 0) == 0x3442554A) found = 1;
        if (!found) return;
    }
    vmport(41, 0x53424152, 0, 0, 0);                 /* CMD: absolute */
    vm_abs = 1;
}

static void vmmouse_shutdown(void)
{
    if (vm_abs) vmport(41, 0xF5, 0, 0, 0);           /* CMD: disable */
    vm_abs = 0;
}

static int vmmouse_poll(void)
{
    int changed = 0;
    for (;;) {
        u32 st = vmport(40, 0, 0, 0, 0), x, y;
        u32 btn;
        if ((st & 0xFFFF0000u) == 0xFFFF0000u) { vmmouse_init(); return 1; }
        if ((st & 0xFFFF) < 4) break;
        btn = vmport(39, 4, &x, &y, 0);
        mx = (int)((x & 0xFFFF) * W >> 16);
        my = (int)((y & 0xFFFF) * H >> 16);
        mbtn = (u8)(((btn & 0x20) ? 1 : 0) | ((btn & 0x10) ? 2 : 0));
        changed = 1;
    }
    return changed;
}

static void mouse_init(void)
{
    __asm__ volatile ("cli");
    kbc_cmd(0xA8);
    kbc_cmd(0x60);
    kbc_wait_write();
    outb(0x60, 0x45);              /* kbd IRQ on, mouse IRQ off, translate */
    mouse_ok = mouse_send(0xF6);
    if (mouse_ok) mouse_ok = mouse_send(0xF4);
    __asm__ volatile ("sti");
    if (mouse_ok) vmmouse_init();
}

static void mouse_shutdown(void)
{
    u16 n;
    vmmouse_shutdown();
    __asm__ volatile ("cli");
    mouse_send(0xF5);
    for (n = 0; n < 64 && (inb(0x64) & 0x21) == 0x21; n++) inb(0x60);
    kbc_cmd(0x60);
    kbc_wait_write();
    outb(0x60, 0x65);              /* kbd IRQ on, mouse clock off */
    __asm__ volatile ("sti");
}

static u8 pkt[3];
static int pkt_n, acc_x, acc_y;

static int mouse_poll(void)
{
    int changed = 0;
    while ((inb(0x64) & 0x21) == 0x21) {
        u8 b = inb(0x60);
        if (pkt_n == 0 && !(b & 0x08)) continue;
        pkt[pkt_n++] = b;
        if (pkt_n < 3) continue;
        pkt_n = 0;
        if (pkt[0] & 0xC0) continue;
        if (vm_abs) continue;          /* position comes from vmmouse */
        {
            int dx = (int)pkt[1] - ((pkt[0] << 4) & 0x100);
            int dy = (int)pkt[2] - ((pkt[0] << 3) & 0x100);
            if (mouse_speed == 0) {         /* slow: half speed */
                acc_x += dx; acc_y += dy;
                dx = acc_x / 2; dy = acc_y / 2;
                acc_x -= dx * 2; acc_y -= dy * 2;
            } else if (mouse_speed == 2) {
                dx *= 2; dy *= 2;
            }
            mx += dx;
            my -= dy;
            if (mx < 0) mx = 0;
            if (mx > W - 1) mx = W - 1;
            if (my < 0) my = 0;
            if (my > H - 1) my = H - 1;
            mbtn = pkt[0] & 7;
            changed = 1;
        }
    }
    if (vm_abs && vmmouse_poll()) changed = 1;
    return changed;
}

/* ------------------------------------------------------------------ */
/* Cursor                                                             */
/* ------------------------------------------------------------------ */

static const u16 cur_mask[12] = {
    0x8000,0xC000,0xE000,0xF000,0xF800,0xFC00,0xFE00,0xFF00,0xF800,0xD800,0x8C00,0x0C00
};
static const u16 cur_fill[12] = {
    0x0000,0x4000,0x6000,0x7000,0x7800,0x7C00,0x7E00,0x7000,0x5000,0x0800,0x0800,0x0000
};
static u8 under[12 * 8];

static void present(void)
{
    int r, b;
    noclip();
    for (r = 0; r < 12; r++)
        for (b = 0; b < 8; b++) {
            int x = mx + b, y = my + r;
            under[r * 8 + b] = (x < W && y < H) ? pget(x, y) : 0;
            if (cur_mask[r] & (0x8000 >> b))
                pset(x, y, (cur_fill[r] & (0x8000 >> b)) ? C_WHITE : C_BLACK);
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
/* FAT12 floppy reader (BIOS int 13h, drive A:)                       */
/* ------------------------------------------------------------------ */

#define SEG_FILE 0x4000
#define SEG_DISK 0x5000
#define FAT_OFF  0x2000
#define MAX_FILES 112

enum { K_PROG, K_BASIC, K_TEXT, K_IMAGE, K_MEDIA, K_SYS, K_OTHER };

typedef struct {
    char name[13];
    u8 kind;
    u16 cluster;
    u32 size;
} FileEnt;

static FileEnt files[MAX_FILES];
static int nfiles;
static u32 free_bytes;

static int read_sector(u16 lba, u16 seg, u16 off)
{
    int tries;
    u16 cyl = lba / 36, head = (lba / 18) & 1, sec = lba % 18 + 1;
    for (tries = 0; tries < 4; tries++) {
        u16 ax = 0x0201;
        u16 cx = (u16)((cyl << 8) | sec);
        u16 dx = (u16)(head << 8);
        /* AX becomes 0 on success, FFFFh if the BIOS set carry (error) */
        __asm__ volatile ("pushw %%es\n\t"
                          "pushl %%ebp\n\t"
                          "movw %[seg], %%es\n\t"
                          "stc\n\t"
                          "int $0x13\n\t"
                          "sbbw %%ax, %%ax\n\t"
                          "popl %%ebp\n\t"
                          "popw %%es"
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

static int ext_is(const char *e, const char *x)
{
    return e[0] == x[0] && e[1] == x[1] && e[2] == x[2];
}

static u8 classify(const char *name, const char *ext)
{
    if (str_eq(name, "KERNEL.BIN") || ext_is(ext, "512") || ext_is(ext, "SYS")) return K_SYS;
    if (ext_is(ext, "BIN") || ext_is(ext, "COM")) return K_PROG;
    if (ext_is(ext, "BAS")) return K_BASIC;
    if (ext_is(ext, "TXT") || ext_is(ext, "4TH") || ext_is(ext, "ASM") ||
        ext_is(ext, "C  ") || ext_is(ext, "H  ") || ext_is(ext, "CFG") ||
        ext_is(ext, "INI") || ext_is(ext, "MD ")) return K_TEXT;
    if (ext_is(ext, "PCX")) return K_IMAGE;
    if (ext_is(ext, "RAW") || ext_is(ext, "WAV")) return K_MEDIA;
    return K_OTHER;
}

static u16 fat_next(u16 c)
{
    u16 off = (u16)(c * 3 / 2);
    u16 v = peekw(SEG_DISK, (u16)(FAT_OFF + off));
    return (c & 1) ? (u16)(v >> 4) : (u16)(v & 0x0FFF);
}

static int disk_scan(void)
{
    u16 i;
    nfiles = 0;
    for (i = 0; i < 14; i++)
        if (!read_sector((u16)(19 + i), SEG_DISK, (u16)(i * 512))) return 0;
    for (i = 0; i < 9; i++)
        if (!read_sector((u16)(1 + i), SEG_DISK, (u16)(FAT_OFF + i * 512))) return 0;

    for (i = 0; i < 224 && nfiles < MAX_FILES; i++) {
        u16 e = (u16)(i * 32);
        u8 first = peekb(SEG_DISK, e), attr = peekb(SEG_DISK, (u16)(e + 11));
        FileEnt *f;
        char ext[3];
        int k, n = 0;
        if (first == 0) break;
        if (first == 0xE5 || attr == 0x0F || (attr & 0x18)) continue;
        f = &files[nfiles];
        for (k = 0; k < 8; k++) {
            char ch = (char)peekb(SEG_DISK, (u16)(e + k));
            if (ch != ' ') f->name[n++] = ch;
        }
        for (k = 0; k < 3; k++) ext[k] = (char)peekb(SEG_DISK, (u16)(e + 8 + k));
        if (ext[0] != ' ') {
            f->name[n++] = '.';
            for (k = 0; k < 3; k++) if (ext[k] != ' ') f->name[n++] = ext[k];
        }
        f->name[n] = 0;
        f->cluster = peekw(SEG_DISK, (u16)(e + 26));
        f->size = (u32)peekw(SEG_DISK, (u16)(e + 28)) | ((u32)peekw(SEG_DISK, (u16)(e + 30)) << 16);
        f->kind = classify(f->name, ext);
        nfiles++;
    }

    free_bytes = 0;
    for (i = 2; i < 2849; i++) if (fat_next(i) == 0) free_bytes += 512;
    return 1;
}

/* loads up to 65024 bytes into SEG_FILE; returns bytes loaded */
static u16 load_file(const FileEnt *f)
{
    u16 c = f->cluster;
    u16 off = 0;
    u32 limit = f->size > 65024u ? 65024u : f->size;
    while (c >= 2 && c < 0xFF0 && off < limit) {
        if (!read_sector((u16)(c + 31), SEG_FILE, off)) break;
        off = (u16)(off + 512);
        c = fat_next(c);
    }
    return (u16)(off < limit ? off : limit);
}

/* kernel os_remove_file (0x009F): AX = filename */
static void kernel_remove(const char *name)
{
    static char buf[13];
    u16 p;
    str_cpy(buf, name);
    p = gmu_offset(buf);
    __asm__ volatile ("movw %0, %%ax\n\tmovw $0x009f, %%bx\n\tcallw *%%bx"
                      : : "rm"(p) : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory");
}

/* ------------------------------------------------------------------ */
/* Windows                                                            */
/* ------------------------------------------------------------------ */

enum { WT_FILES = 1, WT_NOTE, WT_CLOCK, WT_CALC, WT_SETTINGS, WT_ABOUT,
       WT_POWER, WT_CONFIRM, WT_INFO, WT_MSG };

static const char *const wt_title[] = {
    "", "Files", "Notepad", "Clock", "Calculator", "Settings", "About",
    "Power", "Delete", "Properties", "Message"
};
static const short wt_geom[][4] = {   /* x, y, w, h */
    {0,0,0,0}, {70, 6, 246, 172}, {10, 12, 300, 166}, {36, 30, 250, 112},
    {196, 34, 104, 126}, {74, 28, 184, 122}, {68, 40, 184, 92}, {49, 60, 222, 54},
    {60, 66, 200, 56}, {64, 50, 192, 86}, {50, 70, 252, 50}
};

typedef struct { u8 type; short x, y, w, h; } Win;

#define MAXWIN 7
static Win wins[MAXWIN];
static int nwin;
static int dragging, drag_dx, drag_dy;

static int find_win(int type)
{
    int i;
    for (i = 0; i < nwin; i++) if (wins[i].type == type) return i;
    return -1;
}

static void focus_win(int i)
{
    Win t = wins[i];
    for (; i < nwin - 1; i++) wins[i] = wins[i + 1];
    wins[nwin - 1] = t;
}

static void close_win(int i)
{
    for (; i < nwin - 1; i++) wins[i] = wins[i + 1];
    nwin--;
    dragging = 0;
}

static void open_win(int type)
{
    int i = find_win(type);
    if (i >= 0) { focus_win(i); return; }
    if (nwin == MAXWIN) close_win(0);
    wins[nwin].type = (u8)type;
    wins[nwin].x = wt_geom[type][0];
    wins[nwin].y = wt_geom[type][1];
    wins[nwin].w = wt_geom[type][2];
    wins[nwin].h = wt_geom[type][3];
    nwin++;
}

static int button_w(const char *label) { return str_len(label) * 8 + 8; }

static void button(int x, int y, const char *label, int on)
{
    int w = button_w(label);
    fill(x, y, w, 12, on ? C_TITLE2 : C_BTN);
    frame(x, y, w, 12, C_INK);
    text(x + 4, y + 2, label, C_WHITE);
}

static void scrollbar(int x, int y, int h, int pos, int visible, int total)
{
    int track = h - 18, th, ty;
    fill(x, y, 9, h, C_PANEL);
    fill(x, y, 9, 9, C_BTN);
    fill(x, y + h - 9, 9, 9, C_BTN);
    draw_char(x, y + 1, 30, C_WHITE, 1);        /* CP437 up / down triangles */
    draw_char(x, y + h - 8, 31, C_WHITE, 1);
    if (total <= visible) { fill(x + 1, y + 9, 7, track, C_TITLE_OFF); return; }
    th = track * visible / total;
    if (th < 6) th = 6;
    ty = y + 9 + (track - th) * pos / (total - visible);
    fill(x + 1, ty, 7, th, C_TITLE);
}

/* ------------------------------------------------------------------ */
/* Double click tracking                                              */
/* ------------------------------------------------------------------ */

static int dbl_id = -1;
static u16 dbl_t;

static int is_double(int id)
{
    u16 now = ticks();
    if (id == dbl_id && (u16)(now - dbl_t) <= 11) { dbl_id = -1; return 1; }
    dbl_id = id;
    dbl_t = now;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Launch / exit to kernel                                            */
/* ------------------------------------------------------------------ */

static int want_exit;
static u16 exit_result;
static char exit_cmd[32];

static void toast(const char *msg)
{
    int w = str_len(msg) * 8 + 24;
    int x = (W - w) / 2, y = 80;
    noclip();
    fill(x + 3, y + 3, w, 24, C_SHADOW);
    fill(x, y, w, 24, C_TITLE);
    frame(x, y, w, 24, C_ACCENT);
    text(x + 12, y + 8, msg, C_WHITE);
    blit();
}

static void launch(const char *label, const char *cmd)
{
    char msg[32];
    msg[0] = 0;
    str_cat(msg, "Starting ");
    str_cat(msg, label);
    str_cat(msg, "...");
    toast(msg);
    fade(16, 0);
    if (cmd) { str_cpy(exit_cmd, cmd); exit_result = gmu_offset(exit_cmd); }
    else exit_result = 0;
    want_exit = 1;
}

static void leave_graphics(void)
{
    if (mouse_ok) mouse_shutdown();
    seg_restore();
}

static void power_off(void)
{
    leave_graphics();
    outw(0x604, 0x2000);           /* QEMU (PIIX4 / ICH9 ACPI) */
    outw(0xB004, 0x2000);          /* older QEMU / Bochs */
    outw(0x4004, 0x3400);          /* VirtualBox */
    fs_backbuffer();
    noclip();
    fill(0, 0, W, H, C_BLACK);
    text_center(96, "It is now safe to turn off.", C_WHITE, 1);
    blit();
    for (;;) __asm__ volatile ("cli\n\thlt");
}

static void reboot(void)
{
    leave_graphics();
    kbc_wait_write();
    outb(0x64, 0xFE);
    __asm__ volatile ("int $0x19");
}

static const char *msg_text = "";

static void show_msg(const char *m)
{
    msg_text = m;
    open_win(WT_MSG);
}

/* ------------------------------------------------------------------ */
/* File Explorer                                                      */
/* ------------------------------------------------------------------ */

enum { F_ALL, F_PROG, F_BASIC, F_DOCS, F_IMAGES, F_MEDIA, F_SYSTEM, F_COUNT };
static const char *const folder_name[F_COUNT] = {
    "All", "Apps", "BASIC", "Docs", "Images", "Media", "System"
};
static const u8 kind_color[] = { C_LGREEN, C_LCYAN, C_WHITE, C_LMAGENTA, C_LRED, C_DGRAY, C_LGRAY };
static const char *const kind_name[] = {
    "Program", "BASIC program", "Text document", "PCX image", "Media (raw)", "System file", "File"
};

static int ex_folder, ex_sel, ex_scroll;
static u8 vis[MAX_FILES];
static int nvis;
static int disk_ok;
static int pending_delete = -1;
static int info_file = -1;

static int in_folder(const FileEnt *f, int folder)
{
    switch (folder) {
    case F_PROG:   return f->kind == K_PROG;
    case F_BASIC:  return f->kind == K_BASIC;
    case F_DOCS:   return f->kind == K_TEXT || f->kind == K_OTHER;
    case F_IMAGES: return f->kind == K_IMAGE;
    case F_MEDIA:  return f->kind == K_MEDIA;
    case F_SYSTEM: return f->kind == K_SYS;
    }
    return 1;
}

static void ex_rebuild(void)
{
    int i;
    nvis = 0;
    for (i = 0; i < nfiles; i++) if (in_folder(&files[i], ex_folder)) vis[nvis++] = (u8)i;
    if (ex_sel >= nvis) ex_sel = nvis ? nvis - 1 : 0;
    if (ex_scroll > ex_sel) ex_scroll = ex_sel;
}

static void ex_refresh(void)
{
    disk_ok = disk_scan();
    ex_rebuild();
}

static int ex_rows(const Win *w) { return (w->h - 13 - 16 - 13) / 10; }

static void ex_ensure_visible(const Win *w)
{
    int rows = ex_rows(w);
    if (ex_sel < ex_scroll) ex_scroll = ex_sel;
    if (ex_sel >= ex_scroll + rows) ex_scroll = ex_sel - rows + 1;
    if (ex_scroll < 0) ex_scroll = 0;
}

static void mini_icon(int x, int y, u8 kind)
{
    fill(x, y, 7, 8, kind_color[kind]);
    frame(x, y, 7, 8, C_INK);
    if (kind == K_TEXT) { hline(x + 2, y + 3, 3, C_DGRAY); hline(x + 2, y + 5, 3, C_DGRAY); }
}

static void folder_icon(int x, int y)
{
    fill(x, y, 4, 2, C_YELLOW);
    fill(x, y + 2, 9, 6, C_YELLOW);
    frame(x, y + 2, 9, 6, C_BROWN);
}

static const char *const ex_btn[4] = { "Open", "View", "Delete", "Info" };

static int ex_btn_x(const Win *w, int i)
{
    int x = w->x + 4, k;
    for (k = 0; k < i; k++) x += button_w(ex_btn[k]) + 4;
    return x;
}

static void draw_files(const Win *w)
{
    int i;
    int py = w->y + 29, pb = w->y + w->h - 12;
    int lx = w->x + 72, sx = w->x + w->w - 10;
    int rows = ex_rows(w);
    char buf[24];

    fill(w->x + 1, w->y + 13, w->w - 2, 16, C_PANEL);
    for (i = 0; i < 4; i++) {
        int bx = ex_btn_x(w, i);
        button(bx, w->y + 15, ex_btn[i], hit(bx, w->y + 15, button_w(ex_btn[i]), 12));
    }
    hline(w->x + 1, py - 1, w->w - 2, C_DGRAY);

    /* sidebar with virtual folders */
    fill(w->x + 1, py, 70, pb - py, C_PANEL);
    clip(w->x + 1, py, 70, pb - py);
    for (i = 0; i < F_COUNT; i++) {
        int ry = py + 2 + i * 12;
        if (i == ex_folder) fill(w->x + 2, ry - 1, 68, 11, C_SEL);
        folder_icon(w->x + 4, ry);
        text(w->x + 15, ry + 1, folder_name[i], i == ex_folder ? C_WHITE : C_INK);
    }
    clip(w->x + 1, w->y + 1, w->w - 2, w->h - 2);
    fill(w->x + 71, py, 1, pb - py, C_DGRAY);

    /* file list */
    fill(lx, py, sx - lx, pb - py, C_WHITE);
    clip(lx, py, sx - lx, pb - py);
    if (!disk_ok) {
        text(lx + 4, py + 4, "Disk read error", C_RED);
    } else {
        for (i = 0; i < rows && ex_scroll + i < nvis; i++) {
            const FileEnt *f = &files[vis[ex_scroll + i]];
            int ry = py + 1 + i * 10;
            int sel = ex_scroll + i == ex_sel;
            if (sel) fill(lx, ry, sx - lx, 10, C_SEL);
            mini_icon(lx + 2, ry + 1, f->kind);
            text(lx + 12, ry + 1, f->name, sel ? C_WHITE : C_INK);
            size_str(f->size, buf);
            text_right(sx - 2, ry + 1, buf, sel ? C_WHITE : C_DGRAY);
        }
        if (nvis == 0) text(lx + 4, py + 4, "(empty)", C_DGRAY);
    }
    clip(w->x + 1, w->y + 1, w->w - 2, w->h - 2);
    scrollbar(sx, py, pb - py, ex_scroll, rows, nvis);

    /* status bar */
    fill(w->x + 1, pb, w->w - 2, 11, C_PANEL);
    hline(w->x + 1, pb, w->w - 2, C_DGRAY);
    ultoa((u32)nvis, buf);
    str_cat(buf, nvis == 1 ? " item" : " items");
    text(w->x + 4, pb + 2, buf, C_INK);
    ultoa(free_bytes / 1024, buf);
    str_cat(buf, " KB free");
    text_right(w->x + w->w - 4, pb + 2, buf, C_INK);
}

static void open_notepad(int fi);
static void show_image(int fi);

static void ex_open(int fi, int view_only)
{
    const FileEnt *f = &files[fi];
    if (view_only) { open_notepad(fi); return; }
    switch (f->kind) {
    case K_PROG:
    case K_BASIC:
        launch(f->name, f->name);
        break;
    case K_TEXT:
    case K_OTHER:
        open_notepad(fi);
        break;
    case K_IMAGE:
        show_image(fi);
        break;
    case K_MEDIA:
        if (f->name[0] == 'V' && f->name[1] >= '0' && f->name[1] <= '9') launch("Video", "!MEDIA.BIN VIDEO");
        else {
            char cmd[32];
            str_cpy(cmd, "!MEDIA.BIN ");
            str_cat(cmd, f->name);
            launch(f->name, cmd);
        }
        break;
    default:
        info_file = fi;
        open_win(WT_INFO);
        break;
    }
}

static void ex_delete_request(void)
{
    int fi;
    if (!nvis) return;
    fi = vis[ex_sel];
    if (files[fi].kind == K_SYS) { show_msg("System files are protected."); return; }
    pending_delete = fi;
    open_win(WT_CONFIRM);
}

static void click_files(Win *w)
{
    int i;
    int py = w->y + 29, pb = w->y + w->h - 12;
    int lx = w->x + 72, sx = w->x + w->w - 10;
    int rows = ex_rows(w);

    for (i = 0; i < 4; i++) {
        int bx = ex_btn_x(w, i);
        if (hit(bx, w->y + 15, button_w(ex_btn[i]), 12)) {
            if (!nvis) return;
            if (i == 0) ex_open(vis[ex_sel], 0);
            if (i == 1) ex_open(vis[ex_sel], 1);
            if (i == 2) ex_delete_request();
            if (i == 3) { info_file = vis[ex_sel]; open_win(WT_INFO); }
            return;
        }
    }
    if (hit(w->x + 1, py, 70, pb - py)) {
        i = (my - py - 1) / 12;
        if (i >= 0 && i < F_COUNT) { ex_folder = i; ex_sel = 0; ex_scroll = 0; ex_rebuild(); }
        return;
    }
    if (hit(sx, py, 9, pb - py)) {
        if (my < py + 9) ex_scroll--;
        else if (my >= pb - 9) ex_scroll++;
        else if (my < py + (pb - py) / 2) ex_scroll -= rows;
        else ex_scroll += rows;
        if (ex_scroll > nvis - rows) ex_scroll = nvis - rows;
        if (ex_scroll < 0) ex_scroll = 0;
        return;
    }
    if (hit(lx, py, sx - lx, pb - py)) {
        i = ex_scroll + (my - py - 1) / 10;
        if (i >= 0 && i < nvis) {
            ex_sel = i;
            if (is_double(1000 + i)) ex_open(vis[i], 0);
        }
    }
}

static void key_files(Win *w, u8 scan, u8 ch)
{
    int rows = ex_rows(w);
    if (scan == GMU_SCAN_DOWN && ex_sel < nvis - 1) ex_sel++;
    else if (scan == GMU_SCAN_UP && ex_sel > 0) ex_sel--;
    else if (scan == 0x51) { ex_sel += rows; if (ex_sel >= nvis) ex_sel = nvis - 1; }
    else if (scan == 0x49) { ex_sel -= rows; if (ex_sel < 0) ex_sel = 0; }
    else if (scan == GMU_SCAN_RIGHT || scan == GMU_SCAN_LEFT) {
        ex_folder = (ex_folder + (scan == GMU_SCAN_RIGHT ? 1 : F_COUNT - 1)) % F_COUNT;
        ex_sel = 0; ex_scroll = 0; ex_rebuild();
    }
    else if (ch == 13 && nvis) ex_open(vis[ex_sel], 0);
    else if (scan == 0x53) ex_delete_request();
    if (ex_sel < 0) ex_sel = 0;
    ex_ensure_visible(w);
}

/* ------------------------------------------------------------------ */
/* Notepad (read-only text viewer; text lives in SEG_FILE)            */
/* ------------------------------------------------------------------ */

#define NP_COLS 35
#define NP_MAXLINES 1200
#define NP_TABLE 0x4000          /* line start table at 5000:4000 (far) */
#define PAL_SAVE 0x5000          /* palette backup at 5000:5000 (far) */
static u16 np_len, np_nlines;

static u16 np_line(int i) { return peekw(SEG_DISK, (u16)(NP_TABLE + i * 2)); }
static void np_add_line(u16 p) { pokew(SEG_DISK, (u16)(NP_TABLE + np_nlines * 2), p); np_nlines++; }
static int np_scroll;
static char np_title[24];

static int np_rows(const Win *w) { return (w->h - 18) / 9; }

static void open_notepad(int fi)
{
    const FileEnt *f = &files[fi];
    u16 p = 0, col = 0;
    if (f->size > 65024u) { show_msg("File too large to view."); return; }
    np_len = load_file(f);
    np_nlines = 0;
    np_add_line(0);
    while (p < np_len && np_nlines < NP_MAXLINES) {
        u8 c = peekb(SEG_FILE, p++);
        if (c == '\n') { np_add_line(p); col = 0; continue; }
        if (c == '\r') continue;
        col = (u16)(col + (c == '\t' ? 4 : 1));
        if (col >= NP_COLS) { np_add_line(p); col = 0; }
    }
    np_scroll = 0;
    str_cpy(np_title, f->name);
    open_win(WT_NOTE);
}

static void draw_note(const Win *w)
{
    int rows = np_rows(w), r;
    int tx = w->x + 4, ty = w->y + 16;
    fill(w->x + 1, w->y + 13, w->w - 11, w->h - 14, C_WHITE);
    clip(w->x + 1, w->y + 13, w->w - 11, w->h - 14);
    for (r = 0; r < rows && np_scroll + r < np_nlines; r++) {
        u16 p = np_line(np_scroll + r);
        u16 end = (u16)(np_scroll + r + 1 < np_nlines ? np_line(np_scroll + r + 1) : np_len);
        int col = 0;
        while (p < end && col < NP_COLS) {
            u8 c = peekb(SEG_FILE, p++);
            if (c == '\n' || c == '\r') continue;
            if (c == '\t') { col += 4; continue; }
            if (c < 32 || c > 126) c = '.';
            draw_char(tx + col * 8, ty + r * 9, (char)c, C_INK, 1);
            col++;
        }
    }
    clip(w->x + 1, w->y + 1, w->w - 2, w->h - 2);
    scrollbar(w->x + w->w - 10, w->y + 13, w->h - 14, np_scroll, rows, np_nlines);
}

static void np_clamp(const Win *w)
{
    int maxs = (int)np_nlines - np_rows(w);
    if (np_scroll > maxs) np_scroll = maxs;
    if (np_scroll < 0) np_scroll = 0;
}

static void click_note(Win *w)
{
    int sx = w->x + w->w - 10, top = w->y + 13, bot = w->y + w->h - 1;
    if (hit(sx, top, 9, bot - top)) {
        if (my < top + 9) np_scroll--;
        else if (my >= bot - 9) np_scroll++;
        else if (my < (top + bot) / 2) np_scroll -= np_rows(w);
        else np_scroll += np_rows(w);
        np_clamp(w);
    }
}

static void key_note(Win *w, u8 scan)
{
    if (scan == GMU_SCAN_DOWN) np_scroll++;
    if (scan == GMU_SCAN_UP) np_scroll--;
    if (scan == 0x51) np_scroll += np_rows(w);
    if (scan == 0x49) np_scroll -= np_rows(w);
    if (scan == 0x47) np_scroll = 0;
    if (scan == 0x4F) np_scroll = np_nlines;
    np_clamp(w);
}

/* ------------------------------------------------------------------ */
/* PCX image viewer (full screen, modal)                              */
/* ------------------------------------------------------------------ */

static void draw_scene(void);

static void wait_any_input(void)
{
    u8 prev = mbtn;
    for (;;) {
        if (gmu_check_key()) return;
        if (mouse_ok) {
            mouse_poll();
            if ((mbtn & 1) && !(prev & 1)) return;
            prev = mbtn;
        }
    }
}

static void show_image(int fi)
{
    const FileEnt *f = &files[fi];
    u16 len, p, xmax, ymax, bpl, x, y;
    int i;

    if (f->size > 65024u) { show_msg("Image too large."); return; }
    len = load_file(f);
    if (len < 900 || peekb(SEG_FILE, 0) != 0x0A || peekb(SEG_FILE, 3) != 8 ||
        peekb(SEG_FILE, 65) != 1 || peekb(SEG_FILE, (u16)(len - 769)) != 0x0C) {
        show_msg("Only 256-colour PCX supported.");
        return;
    }
    xmax = (u16)(peekw(SEG_FILE, 8) - peekw(SEG_FILE, 4));
    ymax = (u16)(peekw(SEG_FILE, 10) - peekw(SEG_FILE, 6));
    bpl = peekw(SEG_FILE, 66);

    fade(16, 0);
    noclip();
    fill(0, 0, W, H, C_BLACK);
    p = 128;
    for (y = 0; y <= ymax && p < len - 769; y++) {
        x = 0;
        while (x < bpl && p < len - 769) {
            u8 b = peekb(SEG_FILE, p++), run = 1;
            if ((b & 0xC0) == 0xC0) { run = b & 0x3F; b = peekb(SEG_FILE, p++); }
            while (run--) {
                if (x <= xmax && x < W && y < H) pset(x, y, b);
                x++;
            }
        }
    }
    for (i = 0; i < 768; i++) {
        pokeb(SEG_DISK, (u16)(PAL_SAVE + i), pal[i]);
        pal[i] = (u8)(peekb(SEG_FILE, (u16)(len - 768 + i)) >> 2);
    }
    blit();
    fade(0, 16);
    wait_any_input();
    fade(16, 0);
    for (i = 0; i < 768; i++) pal[i] = peekb(SEG_DISK, (u16)(PAL_SAVE + i));
    draw_scene();
    present();
    fade(0, 16);
}

/* ------------------------------------------------------------------ */
/* Clock + calendar                                                   */
/* ------------------------------------------------------------------ */

static u8 clk_h, clk_m, clk_s;

static const char *const month_name[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December"
};

static int day_of_week(int y, int m, int d)
{
    static const u8 t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static int days_in_month(int y, int m)
{
    static const u8 dm[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return dm[m - 1];
}

static void two_digits(char *p, u8 v)
{
    p[0] = (char)('0' + v / 10);
    p[1] = (char)('0' + v % 10);
}

static void time_str(char *buf)
{
    two_digits(buf, clk_h); buf[2] = ':';
    two_digits(buf + 3, clk_m); buf[5] = ':';
    two_digits(buf + 6, clk_s); buf[8] = 0;
}

static void hand(int cx, int cy, int pos, int len, u8 c, int thick)
{
    int ex = cx + isin60(pos) * len / 64, ey = cy - icos60(pos) * len / 64;
    line(cx, cy, ex, ey, c);
    if (thick) { line(cx + 1, cy, ex + 1, ey, c); line(cx, cy + 1, ex, ey + 1, c); }
}

static void draw_clock(const Win *w)
{
    int cx = w->x + 50, cy = w->y + 54, i;
    u16 yr; u8 mo, dd;
    char buf[20], yb[6];
    int dow, dim, gx = w->x + 102, gy = w->y + 30;

    fill(w->x + 1, w->y + 13, w->w - 2, w->h - 14, C_WIN);
    disc(cx, cy, 37, C_FACE);
    ring(cx, cy, 37, 35, C_TITLE, 0);
    for (i = 0; i < 60; i += 5) {
        int x0 = cx + isin60(i) * 30 / 64, y0 = cy - icos60(i) * 30 / 64;
        int x1 = cx + isin60(i) * 34 / 64, y1 = cy - icos60(i) * 34 / 64;
        line(x0, y0, x1, y1, C_INK);
    }
    hand(cx, cy, (clk_h % 12) * 5 + clk_m / 12, 19, C_INK, 1);
    hand(cx, cy, clk_m, 28, C_INK, 1);
    hand(cx, cy, clk_s, 31, C_LRED, 0);
    disc(cx, cy, 2, C_LRED);

    time_str(buf);
    text(cx - 32, w->y + 96, buf, C_TITLE);

    rtc_date(&yr, &mo, &dd);
    if (mo < 1 || mo > 12) mo = 1;
    buf[0] = 0;
    str_cat(buf, month_name[mo - 1]);
    str_cat(buf, " ");
    ultoa(yr, yb);
    str_cat(buf, yb);
    text(gx, w->y + 17, buf, C_TITLE2);
    for (i = 0; i < 7; i++) draw_char(gx + i * 20 + 4, gy, "SMTWTFS"[i], C_DGRAY, 1);
    dow = day_of_week(yr, mo, 1);
    dim = days_in_month(yr, mo);
    for (i = 1; i <= dim; i++) {
        int cell = dow + i - 1;
        int x = gx + (cell % 7) * 20, y = gy + 11 + (cell / 7) * 11;
        char d[3];
        d[0] = (char)(i >= 10 ? '0' + i / 10 : ' ');
        d[1] = (char)('0' + i % 10);
        d[2] = 0;
        if (i == dd) fill(x - 1, y - 1, 18, 10, C_ACCENT);
        text(x, y, d, C_INK);
    }
}

/* ------------------------------------------------------------------ */
/* Calculator                                                         */
/* ------------------------------------------------------------------ */

static long calc_acc, calc_cur;
static char calc_op;
static u8 calc_new = 1, calc_err;
static const char calc_keys[16] = {
    '7','8','9','/', '4','5','6','*', '1','2','3','-', 'C','0','=','+'
};

static long calc_apply(long a, char op, long b)
{
    switch (op) {
    case '+': return a + b;
    case '-': return a - b;
    case '*': return a * b;
    case '/': if (b == 0) { calc_err = 1; return 0; } return a / b;
    }
    return b;
}

static void calc_press(char k)
{
    if (k == 'C' || k == 'c') { calc_acc = calc_cur = 0; calc_op = 0; calc_new = 1; calc_err = 0; return; }
    if (calc_err) return;
    if (k >= '0' && k <= '9') {
        if (calc_new) { calc_cur = 0; calc_new = 0; }
        if (calc_cur < 99999999 && calc_cur > -99999999)
            calc_cur = calc_cur * 10 + (calc_cur < 0 ? -(k - '0') : (k - '0'));
        return;
    }
    if (k == 8) { calc_cur /= 10; return; }
    if (k == '+' || k == '-' || k == '*' || k == '/') {
        if (calc_op && !calc_new) calc_acc = calc_apply(calc_acc, calc_op, calc_cur);
        else if (!calc_op) calc_acc = calc_cur;
        calc_cur = calc_acc;
        calc_op = k;
        calc_new = 1;
        return;
    }
    if (k == '=' || k == 13) {
        if (calc_op) { calc_cur = calc_apply(calc_acc, calc_op, calc_cur); calc_op = 0; }
        calc_acc = calc_cur;
        calc_new = 1;
    }
}

static void draw_calc(const Win *w)
{
    char buf[16];
    int i;
    fill(w->x + 1, w->y + 13, w->w - 2, w->h - 14, C_PANEL);
    fill(w->x + 6, w->y + 17, w->w - 12, 16, C_FACE);
    frame(w->x + 6, w->y + 17, w->w - 12, 16, C_DGRAY);
    if (calc_err) str_cpy(buf, "Error");
    else ltoa(calc_cur, buf);
    text_right(w->x + w->w - 9, w->y + 21, buf, C_INK);
    if (calc_op) draw_char(w->x + 8, w->y + 21, calc_op, C_TITLE2, 1);
    for (i = 0; i < 16; i++) {
        int bx = w->x + 6 + (i % 4) * 23, by = w->y + 38 + (i / 4) * 21;
        char k = calc_keys[i];
        int op = !(k >= '0' && k <= '9');
        int on = hit(bx, by, 21, 19);
        fill(bx, by, 21, 19, on ? C_TITLE2 : (op ? C_TITLE : C_BTN));
        frame(bx, by, 21, 19, C_INK);
        draw_char(bx + 7, by + 6, k, C_WHITE, 1);
    }
}

static void click_calc(Win *w)
{
    int i;
    for (i = 0; i < 16; i++) {
        int bx = w->x + 6 + (i % 4) * 23, by = w->y + 38 + (i / 4) * 21;
        if (hit(bx, by, 21, 19)) calc_press(calc_keys[i]);
    }
}

/* ------------------------------------------------------------------ */
/* Settings                                                           */
/* ------------------------------------------------------------------ */

static const char *const speed_name[3] = { "Slow", "Normal", "Fast" };

static int speed_btn_x(const Win *w, int i)
{
    int x = w->x + 8, k;
    for (k = 0; k < i; k++) x += button_w(speed_name[k]) + 4;
    return x;
}

static void draw_settings(const Win *w)
{
    int i;
    fill(w->x + 1, w->y + 13, w->w - 2, w->h - 14, C_WIN);
    text(w->x + 8, w->y + 17, "Theme", C_TITLE2);
    for (i = 0; i < 4; i++) {
        int ry = w->y + 29 + i * 12;
        ring(w->x + 13, ry + 3, 4, 3, C_INK, 0);
        if (i == theme) disc(w->x + 13, ry + 3, 2, C_INK);
        text(w->x + 22, ry, theme_name[i], C_INK);
    }
    /* live preview of the current theme */
    for (i = 0; i < 32; i++) hline(w->x + 136, w->y + 29 + i, 40, (u8)(C_GRAD + i));
    frame(w->x + 135, w->y + 28, 42, 34, C_INK);
    fill(w->x + 140, w->y + 33, 14, 4, C_ACCENT);
    fill(w->x + 140, w->y + 40, 30, 4, C_TITLE);

    text(w->x + 8, w->y + 80, "Mouse speed", C_TITLE2);
    for (i = 0; i < 3; i++) button(speed_btn_x(w, i), w->y + 92, speed_name[i], i == mouse_speed);
    text(w->x + 8, w->y + 109, "Kept until reboot", C_DGRAY);
}

static void click_settings(Win *w)
{
    int i;
    for (i = 0; i < 4; i++)
        if (hit(w->x + 6, w->y + 28 + i * 12, 120, 11)) {
            theme = (u8)i;
            pal_theme();
            pal_write(16);
            settings_save();
        }
    for (i = 0; i < 3; i++)
        if (hit(speed_btn_x(w, i), w->y + 92, button_w(speed_name[i]), 12)) {
            mouse_speed = (u8)i;
            settings_save();
        }
}

/* ------------------------------------------------------------------ */
/* Small dialogs: About, Power, Confirm delete, Properties, Message   */
/* ------------------------------------------------------------------ */

static const char *const power_btn[3] = { "Reboot", "Power off", "Cancel" };
static const char *const confirm_btn[2] = { "Delete", "Cancel" };
static const char *const ok_btn[1] = { "OK" };

static void dlg_btn_pos(const Win *w, const char *const *labels, int i, int *bx, int *by)
{
    int x = w->x + 8, k;
    for (k = 0; k < i; k++) x += button_w(labels[k]) + 6;
    *bx = x;
    *by = w->y + w->h - 18;
}

static void draw_dialog_buttons(const Win *w, const char *const *labels, int n)
{
    int i, bx, by;
    for (i = 0; i < n; i++) {
        dlg_btn_pos(w, labels, i, &bx, &by);
        button(bx, by, labels[i], hit(bx, by, button_w(labels[i]), 12));
    }
}

static int dialog_hit(const Win *w, const char *const *labels, int n)
{
    int i, bx, by;
    for (i = 0; i < n; i++) {
        dlg_btn_pos(w, labels, i, &bx, &by);
        if (hit(bx, by, button_w(labels[i]), 12)) return i;
    }
    return -1;
}

static void draw_small(const Win *w)
{
    int x = w->x + 8, y = w->y + 20;
    char buf[32], num[12];
    fill(w->x + 1, w->y + 13, w->w - 2, w->h - 14, C_WIN);
    switch (w->type) {
    case WT_ABOUT:
        text(x, y, "OtherSide OS 5.3", C_TITLE2); y += 12;
        text(x, y, "Based on MikeOS 4.7", C_INK); y += 10;
        text(x, y, "VGA 320x200, 256 col", C_INK); y += 10;
        text(x, y, vm_abs ? "Mouse: absolute" : mouse_ok ? "Mouse: PS/2" : "Mouse: none", C_INK); y += 10;
        str_cpy(buf, "Base memory: ");
        ultoa(base_memory_kb(), num);
        str_cat(buf, num);
        str_cat(buf, " KB");
        text(x, y, buf, C_INK); y += 10;
        text(x, y, "GMU OS Project", C_INK);
        break;
    case WT_POWER:
        text(x, w->y + 22, "Leave OtherSide?", C_INK);
        draw_dialog_buttons(w, power_btn, 3);
        break;
    case WT_CONFIRM:
        str_cpy(buf, "Delete ");
        if (pending_delete >= 0) str_cat(buf, files[pending_delete].name);
        str_cat(buf, "?");
        text(x, w->y + 22, buf, C_INK);
        draw_dialog_buttons(w, confirm_btn, 2);
        break;
    case WT_INFO:
        if (info_file >= 0) {
            const FileEnt *f = &files[info_file];
            text(x, y, f->name, C_TITLE2); y += 12;
            text(x, y, kind_name[f->kind], C_INK); y += 10;
            str_cpy(buf, "Size: ");
            ultoa(f->size, num);
            str_cat(buf, num);
            str_cat(buf, " bytes");
            text(x, y, buf, C_INK); y += 10;
            str_cpy(buf, "First cluster: ");
            ultoa(f->cluster, num);
            str_cat(buf, num);
            text(x, y, buf, C_INK);
        }
        draw_dialog_buttons(w, ok_btn, 1);
        break;
    case WT_MSG:
        text(x, w->y + 18, msg_text, C_INK);
        draw_dialog_buttons(w, ok_btn, 1);
        break;
    }
}

static void do_delete(int wi)
{
    if (pending_delete >= 0) {
        kernel_remove(files[pending_delete].name);
        pending_delete = -1;
        ex_refresh();
    }
    close_win(wi);
}

static void click_small(Win *w, int wi)
{
    int b;
    switch (w->type) {
    case WT_POWER:
        b = dialog_hit(w, power_btn, 3);
        if (b == 0) reboot();
        if (b == 1) power_off();
        if (b == 2) close_win(wi);
        break;
    case WT_CONFIRM:
        b = dialog_hit(w, confirm_btn, 2);
        if (b == 0) do_delete(wi);
        if (b == 1) { pending_delete = -1; close_win(wi); }
        break;
    case WT_INFO:
    case WT_MSG:
        if (dialog_hit(w, ok_btn, 1) == 0) close_win(wi);
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Window drawing + dispatch                                          */
/* ------------------------------------------------------------------ */

static void draw_win(const Win *w, int focused)
{
    char title[32];
    noclip();
    fill(w->x + 4, w->y + 4, w->w, w->h, C_SHADOW);
    clip(w->x, w->y, w->w, w->h);
    fill(w->x, w->y, w->w, w->h, C_WIN);
    frame(w->x, w->y, w->w, w->h, C_INK);
    fill(w->x + 1, w->y + 1, w->w - 2, 12, focused ? C_TITLE : C_TITLE_OFF);
    str_cpy(title, wt_title[w->type]);
    if (w->type == WT_NOTE) { str_cat(title, " - "); str_cat(title, np_title); }
    textn(w->x + 5, w->y + 3, title, (w->w - 20) / 8, C_WHITE);
    fill(w->x + w->w - 12, w->y + 2, 10, 10, C_LRED);
    draw_char(w->x + w->w - 11, w->y + 3, 'x', C_WHITE, 1);

    clip(w->x + 1, w->y + 1, w->w - 2, w->h - 2);
    switch (w->type) {
    case WT_FILES:    draw_files(w); break;
    case WT_NOTE:     draw_note(w); break;
    case WT_CLOCK:    draw_clock(w); break;
    case WT_CALC:     draw_calc(w); break;
    case WT_SETTINGS: draw_settings(w); break;
    default:          draw_small(w); break;
    }
    noclip();
}

static void client_click(int wi)
{
    Win *w = &wins[wi];
    switch (w->type) {
    case WT_FILES:    click_files(w); break;
    case WT_NOTE:     click_note(w); break;
    case WT_CALC:     click_calc(w); break;
    case WT_SETTINGS: click_settings(w); break;
    case WT_CLOCK:
    case WT_ABOUT:    break;
    default:          click_small(w, wi); break;
    }
}

static void client_key(int wi, u8 scan, u8 ch)
{
    Win *w = &wins[wi];
    switch (w->type) {
    case WT_FILES: key_files(w, scan, ch); break;
    case WT_NOTE:  key_note(w, scan); break;
    case WT_CALC:  if (ch) calc_press((char)ch); break;
    case WT_CONFIRM: if (ch == 13) do_delete(wi); break;
    case WT_INFO:
    case WT_MSG:
    case WT_ABOUT:
    case WT_CLOCK:
        if (ch == 13) close_win(wi);
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Desktop icons and start menu                                       */
/* ------------------------------------------------------------------ */

enum { A_FILES, A_TERMINAL, A_CALC, A_CLOCK, A_SETTINGS, A_SNAKE, A_VIDEO,
       A_SOUND, A_DEBIAN, A_POWER, A_CAMERA, A_PAINT, A_GAMES, A_TOOLS, A_TUBE, A_SCREEN, A_ABOUT, A_COUNT };

static const char *const act_label[A_COUNT] = {
    "Files", "Terminal", "Calc", "Clock", "Settings", "Snake", "Video",
    "Sound", "Debian", "Power", "Camera", "Paint", "Games", "Tools", "YouTube", "Screen", "About"
};

#define NICONS 16
#define CELL_W 64
#define CELL_H 36

static int selected = -1;
static int menu_open;

/* columns of 5 (the 3rd stops above the logo), the rest in a 4th column */
static int icon_x(int i) { return 2 + (i < 14 ? i / 5 : 3) * CELL_W; }
static int icon_y(int i) { return 3 + (i < 14 ? i % 5 : i - 14) * CELL_H; }

static void do_action(int a)
{
    menu_open = 0;
    switch (a) {
    case A_FILES:    if (find_win(WT_FILES) < 0) ex_refresh(); open_win(WT_FILES); break;
    case A_TERMINAL: launch("Terminal", 0); break;
    case A_CALC:     open_win(WT_CALC); break;
    case A_CLOCK:    open_win(WT_CLOCK); break;
    case A_SETTINGS: open_win(WT_SETTINGS); break;
    case A_SNAKE:    launch("Snake", "!SNAKE"); break;
    case A_VIDEO:    launch("Video", "!MEDIA.BIN VIDEO"); break;
    case A_SOUND:    launch("Sound", "!MEDIA.BIN FAAH.RAW"); break;
    case A_DEBIAN:   launch("Debian", "BOOTDEBIAN"); break;
    case A_POWER:    open_win(WT_POWER); break;
    case A_ABOUT:    open_win(WT_ABOUT); break;
    case A_CAMERA:   launch("Camera", "!CAMERA.BIN"); break;
    case A_PAINT:    launch("Paint", "!PAINT.BIN"); break;
    case A_GAMES:    launch("Games", "!GAMES.BIN"); break;
    case A_TOOLS:    launch("Tools", "!TOOLS.BIN"); break;
    case A_TUBE:     launch("YouTube", "!TUBE.BIN"); break;
    case A_SCREEN:   launch("PC Screen", "!SCREEN.BIN"); break;
    }
}

static void draw_icon_art(int a, int ox, int oy)
{
    int k;
    switch (a) {
    case A_FILES:
        fill(ox + 2, oy + 3, 9, 3, C_YELLOW);
        fill(ox + 2, oy + 6, 21, 15, C_YELLOW);
        fill(ox + 5, oy + 8, 15, 4, C_WHITE);
        hline(ox + 2, oy + 12, 21, C_BROWN);
        frame(ox + 2, oy + 6, 21, 15, C_BROWN);
        break;
    case A_TERMINAL:
        fill(ox, oy + 2, 24, 20, C_LGRAY);
        fill(ox + 1, oy + 3, 22, 3, C_TITLE);
        fill(ox + 1, oy + 6, 22, 15, C_BLACK);
        text(ox + 3, oy + 9, ">_", C_LGREEN);
        break;
    case A_CALC:
        fill(ox + 3, oy, 18, 24, C_DGRAY);
        fill(ox + 5, oy + 2, 14, 5, C_LGREEN);
        for (k = 0; k < 9; k++)
            fill(ox + 5 + (k % 3) * 5, oy + 9 + (k / 3) * 5, 4, 4, k == 8 ? C_LRED : C_WHITE);
        break;
    case A_CLOCK:
        disc(ox + 12, oy + 12, 11, C_WHITE);
        ring(ox + 12, oy + 12, 11, 10, C_LBLUE, 0);
        line(ox + 12, oy + 12, ox + 12, oy + 4, C_INK);
        line(ox + 12, oy + 12, ox + 18, oy + 12, C_INK);
        break;
    case A_SETTINGS:
        for (k = 0; k < 60; k += 8) {
            int x = ox + 12 + isin60(k) * 10 / 64, y = oy + 12 - icos60(k) * 10 / 64;
            fill(x - 2, y - 2, 4, 4, C_LGRAY);
        }
        ring(ox + 12, oy + 12, 9, 4, C_LGRAY, 0);
        break;
    case A_SNAKE: {
        static const u8 path[][2] = {
            {2,3},{6,3},{10,3},{14,3},{14,7},{14,11},{10,11},{6,11},
            {6,15},{6,19},{10,19},{14,19},{18,19}
        };
        for (k = 0; k < 13; k++)
            fill(ox + path[k][0], oy + path[k][1], 4, 4, k == 12 ? C_GREEN : C_LGREEN);
        fill(ox + 19, oy + 6, 4, 4, C_LRED);
        break;
    }
    case A_VIDEO:
        fill(ox + 1, oy + 4, 22, 16, C_LRED);
        for (k = 0; k < 8; k++)
            fill(ox + 9 + k, oy + 12 - (7 - k) + 1, 1, (7 - k) * 2 - 1, C_WHITE);
        break;
    case A_SOUND:
        fill(ox + 2, oy + 9, 5, 6, C_WHITE);
        for (k = 0; k < 6; k++) fill(ox + 7 + k, oy + 9 - k, 1, 6 + k * 2, C_WHITE);
        ring(ox + 12, oy + 12, 7, 6, C_ACCENT, 3);
        ring(ox + 12, oy + 12, 11, 10, C_ACCENT, 3);
        break;
    case A_DEBIAN:
        ring(ox + 12, oy + 12, 11, 7, C_DEBIAN, 2);
        ring(ox + 12, oy + 12, 5, 3, C_DEBIAN, 0);
        break;
    case A_POWER:
        ring(ox + 12, oy + 12, 11, 8, C_LRED, 1);
        fill(ox + 11, oy + 1, 3, 11, C_LRED);
        break;
    case A_CAMERA:
        fill(ox + 1, oy + 7, 22, 15, C_DGRAY);
        fill(ox + 7, oy + 4, 9, 4, C_DGRAY);
        disc(ox + 12, oy + 14, 6, C_LGRAY);
        disc(ox + 12, oy + 14, 4, C_BLUE);
        fill(ox + 11, oy + 12, 2, 2, C_WHITE);
        fill(ox + 18, oy + 9, 3, 2, C_LRED);
        break;
    case A_PAINT:
        disc(ox + 11, oy + 12, 10, C_FACE);
        disc(ox + 6, oy + 9, 2, C_LRED);
        disc(ox + 11, oy + 6, 2, C_YELLOW);
        disc(ox + 16, oy + 9, 2, C_LGREEN);
        disc(ox + 7, oy + 15, 2, C_LBLUE);
        line(ox + 23, oy + 1, ox + 14, oy + 16, C_BROWN);
        line(ox + 22, oy + 1, ox + 13, oy + 16, C_BROWN);
        break;
    case A_GAMES:
        fill(ox + 1, oy + 7, 22, 12, C_LMAGENTA);
        disc(ox + 3, oy + 15, 4, C_LMAGENTA);
        disc(ox + 20, oy + 15, 4, C_LMAGENTA);
        fill(ox + 4, oy + 10, 6, 2, C_WHITE);
        fill(ox + 6, oy + 8, 2, 6, C_WHITE);
        disc(ox + 17, oy + 10, 1, C_YELLOW);
        disc(ox + 19, oy + 13, 1, C_LCYAN);
        break;
    case A_TOOLS:
        fill(ox + 2, oy + 3, 20, 19, C_INK);
        frame(ox + 2, oy + 3, 20, 19, C_LCYAN);
        for (k = 0; k < 5; k++)
            fill(ox + 5 + k * 3, oy + 18 - (k * 7 % 11), 2, (k * 7 % 11) + 1, C_LGREEN);
        break;
    case A_TUBE:
        fill(ox + 1, oy + 5, 22, 15, C_LRED);
        fill(ox, oy + 6, 24, 13, C_LRED);
        for (k = 0; k < 6; k++) fill(ox + 9 + k, oy + 7 + k, 1, 11 - k * 2, C_WHITE);
        break;
    case A_SCREEN:
        fill(ox, oy + 2, 24, 16, C_LGRAY);
        fill(ox + 2, oy + 4, 20, 12, C_BLUE);
        fill(ox + 4, oy + 6, 7, 5, C_LCYAN);
        fill(ox + 12, oy + 9, 8, 5, C_YELLOW);
        fill(ox + 10, oy + 18, 4, 3, C_LGRAY);
        fill(ox + 6, oy + 21, 12, 2, C_LGRAY);
        break;
    }
}

static void draw_background(void)
{
    int y, i;
    u32 seed = 1234567;
    const char *s = "OtherSide";
    for (y = 0; y < BAR_Y; y++) hline(0, y, W, (u8)(C_GRAD + y * 32 / BAR_Y));
    for (y = 0; y < 70; y++) {
        seed = seed * 1103515245u + 12345u;
        pset((int)((seed >> 8) % W), (int)((seed >> 20) % 120), (y & 3) ? C_BAR_HI : C_STAR);
    }
    for (i = 0; s[i]; i++) draw_char(150 + i * 16, 150, s[i], C_WATERMARK, 2);
    text(254, 168, "OS 5.3", C_WATERMARK);
}

static const u8 icon_act[NICONS] = {
    A_FILES, A_TERMINAL, A_CALC, A_CLOCK, A_SETTINGS, A_SNAKE, A_VIDEO,
    A_SOUND, A_DEBIAN, A_POWER, A_CAMERA, A_PAINT, A_GAMES, A_TOOLS, A_TUBE, A_SCREEN
};

static void draw_icons(void)
{
    int i;
    for (i = 0; i < NICONS; i++) {
        int x = icon_x(i), y = icon_y(i);
        int lw = str_len(act_label[icon_act[i]]) * 8;
        if (i == selected) {
            fill(x, y - 1, CELL_W - 2, CELL_H - 1, C_SEL);
            frame(x, y - 1, CELL_W - 2, CELL_H - 1, C_ACCENT);
        }
        draw_icon_art(icon_act[i], x + (CELL_W - 2 - 24) / 2, y + 1);
        text_shadow(x + (CELL_W - 2 - lw) / 2, y + 26, act_label[icon_act[i]], C_WHITE, 1);
    }
}

static int icon_at(void)
{
    int i;
    for (i = 0; i < NICONS; i++)
        if (hit(icon_x(i), icon_y(i) - 1, CELL_W - 2, CELL_H - 1)) return i;
    return -1;
}

static const u8 menu_items[] = { A_FILES, A_TERMINAL, A_TUBE, A_SCREEN, A_CAMERA, A_PAINT, A_GAMES, A_TOOLS,
                                 A_CALC, A_CLOCK, A_SETTINGS, A_SNAKE, A_DEBIAN, A_ABOUT, A_POWER };
#define MENU_N 15
#define MENU_W 100
#define MENU_Y (BAR_Y - 2 - MENU_N * 11 - 16)

static void draw_menu(void)
{
    int i, h = MENU_N * 11 + 16;
    noclip();
    fill(5, MENU_Y + 3, MENU_W, h, C_SHADOW);
    fill(2, MENU_Y, MENU_W, h, C_WIN);
    frame(2, MENU_Y, MENU_W, h, C_INK);
    fill(3, MENU_Y + 1, MENU_W - 2, 12, C_TITLE2);
    text(6, MENU_Y + 3, "OtherSide", C_WHITE);
    for (i = 0; i < MENU_N; i++) {
        int y = MENU_Y + 15 + i * 11;
        int on = hit(3, y, MENU_W - 2, 11);
        if (on) fill(3, y, MENU_W - 2, 11, C_SEL);
        text(8, y + 2, act_label[menu_items[i]], on ? C_WHITE : C_INK);
    }
}

static int menu_hit(void)
{
    int i;
    for (i = 0; i < MENU_N; i++)
        if (hit(3, MENU_Y + 15 + i * 11, MENU_W - 2, 11)) return menu_items[i];
    return -1;
}

#define TB_X 82
#define TB_W (W - TB_X - 70)

static int tb_button_w(void) { return nwin ? (TB_W / nwin > 60 ? 60 : TB_W / nwin) : 0; }

static void draw_taskbar(void)
{
    char clock[9];
    int i, bw = tb_button_w();
    noclip();
    fill(0, BAR_Y, W, H - BAR_Y, C_BAR);
    hline(0, BAR_Y, W, C_BAR_HI);
    fill(2, BAR_Y + 2, 76, 11, menu_open ? C_TITLE : C_TITLE2);
    frame(2, BAR_Y + 2, 76, 11, C_LMAGENTA);
    text(4, BAR_Y + 4, "OtherSide", C_WHITE);

    for (i = 0; i < nwin; i++) {
        int x = TB_X + i * bw;
        fill(x, BAR_Y + 2, bw - 2, 11, i == nwin - 1 ? C_TITLE : C_BAR_HI);
        clip(x, BAR_Y + 2, bw - 3, 11);
        text(x + 3, BAR_Y + 4, wt_title[wins[i].type], C_WHITE);
        noclip();
    }

    time_str(clock);
    text(W - 8 * 8 - 3, BAR_Y + 4, clock, C_ACCENT);
}

static void draw_scene(void)
{
    int i;
    noclip();
    draw_background();
    draw_icons();
    for (i = 0; i < nwin; i++) draw_win(&wins[i], i == nwin - 1);
    draw_taskbar();
    if (menu_open) draw_menu();
    if (!mouse_ok) { noclip(); text(90, BAR_Y - 10, "No mouse: use keys", C_LRED); }
}

/* ------------------------------------------------------------------ */
/* Splash                                                             */
/* ------------------------------------------------------------------ */

static void chime(void)
{
    static const u16 notes[] = { 523, 659, 784, 1047 };
    int i;
    for (i = 0; i < 4; i++) {
        gmu_speaker_tone(notes[i]);
        wait_ticks(i == 3 ? 5 : 2);
    }
    gmu_speaker_off();
}

static void splash(void)
{
    int i;
    pal_write(0);
    noclip();
    fill(0, 0, W, H, C_BAR);
    for (i = 0; i < 60; i++) hline(0, 40 + i, W, (u8)(C_GRAD + i / 2));
    text_center(46, "OtherSide", C_WHITE, 4);
    text_center(86, "OS 5.3", C_ACCENT, 2);
    text_center(118, "GMU OS Project", C_LGRAY, 1);
    frame(80, 150, 160, 8, C_BAR_HI);
    blit();
    fade(0, 16);
    chime();
    for (i = 0; i < 156; i += 6) {
        fill(82, 152, i, 4, C_ACCENT);
        blit();
        wait_ticks(1);
    }
    fill(82, 152, 156, 4, C_ACCENT);
    blit();
    wait_ticks(4);
    fade(16, 0);
}

/* ------------------------------------------------------------------ */
/* Input                                                              */
/* ------------------------------------------------------------------ */

static void on_press(void)
{
    int i;

    if (menu_open) {
        int a = menu_hit();
        menu_open = 0;
        if (a >= 0) { do_action(a); return; }
        if (hit(2, BAR_Y + 2, 76, 11)) return;     /* start button toggles closed */
    }

    for (i = nwin - 1; i >= 0; i--) {              /* windows, topmost first */
        Win *w = &wins[i];
        if (!hit(w->x, w->y, w->w, w->h)) continue;
        if (i != nwin - 1) { focus_win(i); i = nwin - 1; w = &wins[i]; }
        if (hit(w->x + w->w - 12, w->y, 12, 13)) { close_win(i); return; }
        if (my < w->y + 13) {
            dragging = 1;
            drag_dx = mx - w->x;
            drag_dy = my - w->y;
            return;
        }
        client_click(i);
        return;
    }

    if (my >= BAR_Y) {                              /* taskbar */
        if (mx < 80) { menu_open = 1; return; }
        if (mx >= TB_X && nwin) {
            i = (mx - TB_X) / tb_button_w();
            if (i < nwin) focus_win(i);
        }
        return;
    }

    i = icon_at();                                  /* desktop icons */
    selected = i;
    if (i >= 0 && is_double(100 + i)) do_action(icon_act[i]);
}

static void on_key(u16 key)
{
    u8 scan = (u8)(key >> 8), ch = (u8)key;
    if (scan == 0x3B) { menu_open = !menu_open; return; }     /* F1: start menu */
    if (menu_open && ch == 27) { menu_open = 0; return; }
    if (ch == 9 && nwin > 1) { focus_win(0); return; }        /* Tab: cycle windows */
    if (nwin) {
        if (ch == 27) { close_win(nwin - 1); return; }
        client_key(nwin - 1, scan, ch);
        return;
    }
    if (selected < 0) { selected = 0; if (ch != 13) return; }
    if (scan == GMU_SCAN_DOWN) selected = (selected + 1) % NICONS;
    else if (scan == GMU_SCAN_UP) selected = (selected + NICONS - 1) % NICONS;
    else if (scan == GMU_SCAN_RIGHT || scan == GMU_SCAN_LEFT) selected = (selected + 5) % NICONS;
    else if (ch == 13) do_action(icon_act[selected]);
}

/* ------------------------------------------------------------------ */
/* Main                                                               */
/* ------------------------------------------------------------------ */

u16 desktop_main(void)
{
    u8 prev_btn = 0, last_s = 99;
    int dirty = 1, moved = 1;

    bios_set_mode(0x0013);
    fs_backbuffer();
    font_init();
    settings_load();
    pal_init();

    if (desktop_run_count == 0) splash();

    mouse_init();
    rtc_time(&clk_h, &clk_m, &clk_s);
    draw_scene();
    present();
    fade(0, 16);

    while (!want_exit) {
        u16 key;

        if (mouse_ok && mouse_poll()) moved = 1;

        if ((mbtn & 1) && !(prev_btn & 1)) { on_press(); dirty = 1; }
        if (!(mbtn & 1) && dragging) { dragging = 0; dirty = 1; }
        if (dragging && moved && nwin) {
            Win *w = &wins[nwin - 1];
            w->x = (short)(mx - drag_dx);
            w->y = (short)(my - drag_dy);
            if (w->y < 0) w->y = 0;
            if (w->y > BAR_Y - 14) w->y = BAR_Y - 14;
            if (w->x < -w->w + 30) w->x = (short)(-w->w + 30);
            if (w->x > W - 30) w->x = W - 30;
            dirty = 1;
        }
        if (moved && (nwin || menu_open)) dirty = 1;           /* hover effects */
        prev_btn = mbtn;
        if (want_exit) break;

        key = gmu_check_key();
        if (key) { on_key(key); dirty = 1; }
        if (want_exit) break;

        rtc_time(&clk_h, &clk_m, &clk_s);
        if (clk_s != last_s) { last_s = clk_s; dirty = 1; }

        if (dirty) { draw_scene(); dirty = 0; moved = 1; }
        if (moved) { present(); moved = 0; }
    }

    leave_graphics();
    return exit_result;
}

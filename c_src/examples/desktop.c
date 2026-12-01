/*
 * OtherSide OS 5.0 - graphical desktop (DESKTOP.BIN)
 *
 * VGA mode 13h (320x200, 256 colours), polled PS/2 mouse driver,
 * double-buffered drawing, icons, draggable windows, clock, splash.
 *
 * The kernel loads this at 2000:8000 and calls it. We return:
 *   0                    -> open the full command line
 *   pointer to a string  -> kernel runs that CLI command once, then
 *                           reloads the desktop (e.g. "SNAKE", "VIDEO")
 *
 * Memory used:
 *   2000:8000..         this program, then .bss
 *   2000:FFF0 (down)    our private stack (SS = DS so local pointers work)
 *   3000:0000..F9FF     back buffer (64000 bytes)
 *   A000:0000           VGA framebuffer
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

static void bios_set_mode(u16 mode)
{
    __asm__ volatile ("pushl %%ebp\n\tint $0x10\n\tpopl %%ebp"
                      : "+a"(mode) : : "bx", "cx", "dx", "si", "di", "memory");
}

static u16 ticks(void)
{
    return gmu_get_ticks();
}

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

static u16 base_memory_kb(void)
{
    u16 kb;
    __asm__ volatile ("int $0x12" : "=a"(kb) : : "memory");
    return kb;
}

/* ------------------------------------------------------------------ */
/* Back buffer at 3000:0000, addressed through FS                     */
/* ------------------------------------------------------------------ */

#define W 320
#define H 200

static void fs_backbuffer(void)
{
    __asm__ volatile ("movw $0x3000, %%ax\n\tmovw %%ax, %%fs" : : : "ax");
}

static void fs_restore(void)
{
    __asm__ volatile ("movw %%ds, %%ax\n\tmovw %%ax, %%fs" : : : "ax");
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
/* Palette                                                            */
/* ------------------------------------------------------------------ */

enum {
    C_BLACK = 0, C_BLUE = 1, C_GREEN = 2, C_RED = 4, C_BROWN = 6,
    C_LGRAY = 7, C_DGRAY = 8, C_LBLUE = 9, C_LGREEN = 10, C_LCYAN = 11,
    C_LRED = 12, C_LMAGENTA = 13, C_YELLOW = 14, C_WHITE = 15,
    C_GRAD = 64,            /* 64..95 background gradient */
    C_BAR = 100, C_BAR_HI, C_ACCENT, C_SEL, C_WIN, C_TITLE, C_TITLE2,
    C_INK, C_SHADOW, C_STAR, C_DEBIAN, C_BTN
};

static u8 pal[768];

static void pal_set(u8 i, u8 r, u8 g, u8 b)
{
    pal[i * 3] = r; pal[i * 3 + 1] = g; pal[i * 3 + 2] = b;
}

static void pal_write(u16 level)   /* level 0..16 (16 = full brightness) */
{
    u16 i;
    outb(0x3C8, 0);
    for (i = 0; i < 768; i++) outb(0x3C9, (u8)((pal[i] * level) >> 4));
}

static void pal_init(void)
{
    u16 i;
    outb(0x3C7, 0);
    for (i = 0; i < 768; i++) pal[i] = inb(0x3C9);

    /* Deep indigo at the top fading to violet / teal at the bottom */
    for (i = 0; i < 32; i++) {
        u8 r = (u8)(4 + i * 26 / 31);
        u8 g = (u8)(2 + i * 6 / 31);
        u8 b = (u8)(16 + i * 22 / 31);
        pal_set((u8)(C_GRAD + i), r, g, b);
    }
    pal_set(C_BAR,     5,  4, 12);
    pal_set(C_BAR_HI, 24, 22, 44);
    pal_set(C_ACCENT,  8, 58, 63);
    pal_set(C_SEL,    16, 22, 50);
    pal_set(C_WIN,    54, 54, 60);
    pal_set(C_TITLE,  10, 16, 44);
    pal_set(C_TITLE2, 44,  8, 40);
    pal_set(C_INK,     4,  4, 10);
    pal_set(C_SHADOW,  2,  1,  6);
    pal_set(C_STAR,   50, 50, 63);
    pal_set(C_DEBIAN, 54,  2, 26);
    pal_set(C_BTN,    30, 28, 52);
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

static int str_len(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void text(int x, int y, const char *s, u8 c)
{
    while (*s) { draw_char(x, y, *s++, c, 1); x += 8; }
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

static void utoa(u16 v, char *out)
{
    char tmp[6];
    int n = 0, i;
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = 0;
}

static void str_cat(char *dst, const char *src)
{
    while (*dst) dst++;
    while ((*dst++ = *src++)) { }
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

/* ring with an optional gap where gap(x,y) is true */
static void ring(int cx, int cy, int r_out, int r_in, u8 c, int gap)
{
    int x, y;
    for (y = -r_out; y <= r_out; y++)
        for (x = -r_out; x <= r_out; x++) {
            int d = x * x + y * y;
            if (d > r_out * r_out || d < r_in * r_in) continue;
            if (gap == 1 && y < -3 && x > -4 && x < 4) continue;      /* power */
            if (gap == 2 && x > 2 && y < 0 && y > -x) continue;       /* debian swirl */
            if (gap == 3 && x <= 0) continue;                         /* right arc */
            if (gap == 3 && (y > x || -y > x)) continue;
            pset(cx + x, cy + y, c);
        }
}

/* ------------------------------------------------------------------ */
/* Icons                                                              */
/* ------------------------------------------------------------------ */

enum { IC_TERMINAL, IC_SNAKE, IC_VIDEO, IC_DEBIAN, IC_FILES, IC_SOUND, IC_ABOUT, IC_POWER, IC_COUNT };

static const char *const icon_label[IC_COUNT] = {
    "Terminal", "Snake", "Video", "Debian", "Files", "Sound", "About", "Power"
};

/* Commands the kernel runs for us; 0 = internal action */
static const char *const icon_cmd[IC_COUNT] = {
    0, "SNAKE", "VIDEO", "BOOTDEBIAN", "DIR", "FAAH", 0, 0
};

#define ICON_COLS 4
#define CELL_W 72
#define CELL_H 58
#define GRID_X 16
#define GRID_Y 18

static int icon_x(int i) { return GRID_X + (i % ICON_COLS) * CELL_W; }
static int icon_y(int i) { return GRID_Y + (i / ICON_COLS) * CELL_H; }

static void draw_icon_art(int i, int ox, int oy)
{
    int k;
    switch (i) {
    case IC_TERMINAL:
        fill(ox, oy + 2, 24, 20, C_LGRAY);
        fill(ox + 1, oy + 3, 22, 3, C_TITLE);
        fill(ox + 1, oy + 6, 22, 15, C_BLACK);
        text(ox + 3, oy + 9, ">_", C_LGREEN);
        break;
    case IC_SNAKE: {
        static const u8 path[][2] = {
            {2,3},{6,3},{10,3},{14,3},{14,7},{14,11},{10,11},{6,11},
            {6,15},{6,19},{10,19},{14,19},{18,19}
        };
        for (k = 0; k < 13; k++)
            fill(ox + path[k][0], oy + path[k][1], 4, 4, k == 12 ? C_GREEN : C_LGREEN);
        pset(ox + 20, oy + 20, C_WHITE);
        fill(ox + 19, oy + 6, 4, 4, C_LRED);
        pset(ox + 21, oy + 5, C_GREEN);
        break;
    }
    case IC_VIDEO:
        fill(ox + 1, oy + 4, 22, 16, C_LRED);
        fill(ox + 3, oy + 3, 18, 1, C_LRED);
        fill(ox + 3, oy + 20, 18, 1, C_LRED);
        for (k = 0; k < 8; k++)
            fill(ox + 9 + k, oy + 12 - (7 - k) + 1, 1, (7 - k) * 2 - 1, C_WHITE);
        break;
    case IC_DEBIAN:
        ring(ox + 12, oy + 12, 11, 7, C_DEBIAN, 2);
        ring(ox + 12, oy + 12, 5, 3, C_DEBIAN, 0);
        break;
    case IC_FILES:
        fill(ox + 2, oy + 4, 9, 3, C_YELLOW);
        fill(ox + 2, oy + 7, 21, 14, C_YELLOW);
        hline(ox + 2, oy + 9, 21, C_BROWN);
        frame(ox + 2, oy + 7, 21, 14, C_BROWN);
        break;
    case IC_SOUND:
        fill(ox + 2, oy + 9, 5, 6, C_WHITE);
        for (k = 0; k < 6; k++) fill(ox + 7 + k, oy + 9 - k, 1, 6 + k * 2, C_WHITE);
        ring(ox + 12, oy + 12, 7, 6, C_ACCENT, 3);
        ring(ox + 12, oy + 12, 11, 10, C_ACCENT, 3);
        break;
    case IC_ABOUT:
        disc(ox + 12, oy + 12, 11, C_LBLUE);
        fill(ox + 11, oy + 5, 3, 3, C_WHITE);
        fill(ox + 11, oy + 10, 3, 9, C_WHITE);
        break;
    case IC_POWER:
        ring(ox + 12, oy + 12, 11, 8, C_LRED, 1);
        fill(ox + 11, oy + 1, 3, 11, C_LRED);
        break;
    }
}

/* ------------------------------------------------------------------ */
/* State                                                              */
/* ------------------------------------------------------------------ */

enum { WIN_NONE, WIN_ABOUT, WIN_POWER };

static int mx, my;                 /* mouse position */
static u8 mbtn;                    /* mouse buttons */
static int mouse_ok;
static int selected;
static int win, win_x, win_y, win_w, win_h;
static int dragging, drag_dx, drag_dy;
static int last_click_icon;
static u16 last_click_tick;
static u8 clk_h, clk_m, clk_s;
static int status_msg;             /* 0 none, 1 mouse missing */

/* ------------------------------------------------------------------ */
/* PS/2 mouse, polled through the 8042 (IRQ12 left disabled)          */
/* ------------------------------------------------------------------ */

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

static void kbc_cmd(u8 cmd)
{
    kbc_wait_write();
    outb(0x64, cmd);
}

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
    kbc_cmd(0xA8);                 /* enable aux port */
    kbc_cmd(0x60);                 /* write command byte: */
    kbc_wait_write();
    outb(0x60, 0x45);              /* kbd IRQ on, mouse IRQ off, translate */
    mouse_ok = mouse_send(0xF6);   /* defaults */
    if (mouse_ok) mouse_ok = mouse_send(0xF4);   /* start streaming */
    __asm__ volatile ("sti");
}

static void mouse_shutdown(void)
{
    u16 n;
    __asm__ volatile ("cli");
    mouse_send(0xF5);              /* stop streaming */
    for (n = 0; n < 64 && (inb(0x64) & 0x21) == 0x21; n++) inb(0x60);
    kbc_cmd(0x60);
    kbc_wait_write();
    outb(0x60, 0x65);              /* kbd IRQ on, mouse clock off */
    __asm__ volatile ("sti");
}

static u8 pkt[3];
static int pkt_n;

/* returns 1 if the mouse moved or a button changed */
static int mouse_poll(void)
{
    int changed = 0;
    while ((inb(0x64) & 0x21) == 0x21) {
        u8 b = inb(0x60);
        if (pkt_n == 0 && !(b & 0x08)) continue;      /* resync */
        pkt[pkt_n++] = b;
        if (pkt_n < 3) continue;
        pkt_n = 0;
        if (pkt[0] & 0xC0) continue;                   /* overflow */
        {
            int dx = (int)pkt[1] - ((pkt[0] << 4) & 0x100);
            int dy = (int)pkt[2] - ((pkt[0] << 3) & 0x100);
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
    return changed;
}

/* ------------------------------------------------------------------ */
/* Cursor (drawn into the back buffer just before each blit)          */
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

/* ------------------------------------------------------------------ */
/* Scene                                                              */
/* ------------------------------------------------------------------ */

#define BAR_Y 186

static void draw_background(void)
{
    int y;
    u32 seed = 1234567;
    for (y = 0; y < BAR_Y; y++) hline(0, y, W, (u8)(C_GRAD + y * 32 / BAR_Y));
    for (y = 0; y < 70; y++) {
        seed = seed * 1103515245u + 12345u;
        pset((int)((seed >> 8) % W), (int)((seed >> 20) % 120), (y & 3) ? C_BAR_HI : C_STAR);
    }
}

static void draw_icons(void)
{
    int i;
    for (i = 0; i < IC_COUNT; i++) {
        int x = icon_x(i), y = icon_y(i);
        int lw = str_len(icon_label[i]) * 8;
        if (i == selected) {
            fill(x + 2, y - 3, CELL_W - 4, 46, C_SEL);
            frame(x + 2, y - 3, CELL_W - 4, 46, C_ACCENT);
        }
        draw_icon_art(i, x + (CELL_W - 24) / 2, y);
        text_shadow(x + (CELL_W - lw) / 2, y + 30, icon_label[i], C_WHITE, 1);
    }
}

static void two_digits(char *p, u8 v)
{
    p[0] = (char)('0' + v / 10);
    p[1] = (char)('0' + v % 10);
}

static void draw_taskbar(void)
{
    char clock[9];
    fill(0, BAR_Y, W, H - BAR_Y, C_BAR);
    hline(0, BAR_Y, W, C_BAR_HI);
    fill(2, BAR_Y + 2, 76, 11, C_TITLE2);
    frame(2, BAR_Y + 2, 76, 11, C_LMAGENTA);
    text(4, BAR_Y + 4, "OtherSide", C_WHITE);

    two_digits(clock, clk_h); clock[2] = ':';
    two_digits(clock + 3, clk_m); clock[5] = ':';
    two_digits(clock + 6, clk_s); clock[8] = 0;
    text(W - 8 * 8 - 4, BAR_Y + 4, clock, C_ACCENT);

    if (status_msg == 1) text(86, BAR_Y + 4, "No mouse: keys", C_LRED);
    else text(86, BAR_Y + 4, icon_label[selected], C_LGRAY);
}

static void button(int x, int y, const char *label, int hot)
{
    int w = str_len(label) * 8 + 8;
    fill(x, y, w, 12, hot ? C_TITLE2 : C_BTN);
    frame(x, y, w, 12, C_INK);
    text(x + 4, y + 2, label, C_WHITE);
}

static int button_w(const char *label) { return str_len(label) * 8 + 8; }

static const char *const power_btn[3] = { "Reboot", "Power off", "Cancel" };

static void power_button_pos(int i, int *bx, int *by)
{
    int x = win_x + 8, k;
    for (k = 0; k < i; k++) x += button_w(power_btn[k]) + 6;
    *bx = x;
    *by = win_y + win_h - 18;
}

static void draw_window(void)
{
    const char *title = win == WIN_ABOUT ? "About" : "Power";
    if (win == WIN_NONE) return;

    fill(win_x + 4, win_y + 4, win_w, win_h, C_SHADOW);
    fill(win_x, win_y, win_w, win_h, C_WIN);
    frame(win_x, win_y, win_w, win_h, C_INK);
    fill(win_x + 1, win_y + 1, win_w - 2, 12, dragging ? C_TITLE2 : C_TITLE);
    text(win_x + 5, win_y + 3, title, C_WHITE);
    fill(win_x + win_w - 12, win_y + 2, 10, 10, C_LRED);
    draw_char(win_x + win_w - 11, win_y + 3, 'x', C_WHITE, 1);

    if (win == WIN_ABOUT) {
        char mem[24];
        char num[6];
        mem[0] = 0;
        str_cat(mem, "Base memory: ");
        int y = win_y + 20;
        utoa(base_memory_kb(), num);
        str_cat(mem, num);
        str_cat(mem, " KB");
        text(win_x + 8, y, "OtherSide OS 5.0", C_TITLE2); y += 12;
        text(win_x + 8, y, "Based on MikeOS 4.7", C_INK); y += 10;
        text(win_x + 8, y, "VGA 320x200, 256 col", C_INK); y += 10;
        text(win_x + 8, y, mouse_ok ? "PS/2 mouse: online" : "PS/2 mouse: none", C_INK); y += 10;
        text(win_x + 8, y, mem, C_INK); y += 10;
        text(win_x + 8, y, "GMU OS Project", C_INK);
    } else {
        int i, bx, by;
        text(win_x + 8, win_y + 22, "Leave OtherSide?", C_INK);
        for (i = 0; i < 3; i++) {
            power_button_pos(i, &bx, &by);
            button(bx, by, power_btn[i],
                   mx >= bx && mx < bx + button_w(power_btn[i]) && my >= by && my < by + 12);
        }
    }
}

static void draw_scene(void)
{
    draw_background();
    text_center(140, "OtherSide OS 5.0", C_ACCENT, 2);
    text_center(162, "Double-click or arrows+Enter", C_LGRAY, 1);
    draw_icons();
    draw_taskbar();
    draw_window();
}

static void open_window(int which)
{
    win = which;
    if (which == WIN_ABOUT) { win_w = 184; win_h = 92; }
    else { win_w = 222; win_h = 54; }
    win_x = (W - win_w) / 2;
    win_y = (BAR_Y - win_h) / 2;
    dragging = 0;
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
    fill(0, 0, W, H, C_BAR);
    for (i = 0; i < 60; i++) hline(0, 40 + i, W, (u8)(C_GRAD + i / 2));
    text_center(46, "OtherSide", C_WHITE, 4);
    text_center(86, "OS 5.0", C_ACCENT, 2);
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
/* Actions                                                            */
/* ------------------------------------------------------------------ */

static void leave_graphics(void)
{
    if (mouse_ok) mouse_shutdown();
    fs_restore();
}

static void toast(const char *msg)
{
    int w = str_len(msg) * 8 + 24;
    int x = (W - w) / 2, y = 80;
    fill(x + 3, y + 3, w, 24, C_SHADOW);
    fill(x, y, w, 24, C_TITLE);
    frame(x, y, w, 24, C_ACCENT);
    text(x + 12, y + 8, msg, C_WHITE);
    blit();
}

static void power_off(void)
{
    leave_graphics();
    outw(0x604, 0x2000);           /* QEMU (PIIX4 / ICH9 ACPI) */
    outw(0xB004, 0x2000);          /* older QEMU / Bochs */
    outw(0x4004, 0x3400);          /* VirtualBox */
    fs_backbuffer();
    fill(0, 0, W, H, C_BLACK);
    text_center(96, "It is now safe to turn off.", C_WHITE, 1);
    blit();
    for (;;) __asm__ volatile ("cli\n\thlt");
}

static void reboot(void)
{
    leave_graphics();
    kbc_wait_write();
    outb(0x64, 0xFE);              /* pulse CPU reset line */
    __asm__ volatile ("int $0x19");
}

/* returns 1 if desktop_main should exit with *result */
static int activate(int i, u16 *result)
{
    if (i == IC_ABOUT) { open_window(WIN_ABOUT); return 0; }
    if (i == IC_POWER) { open_window(WIN_POWER); return 0; }

    {
        char msg[32];
        msg[0] = 0;
        str_cat(msg, "Starting ");
        str_cat(msg, icon_label[i]);
        str_cat(msg, "...");
        toast(msg);
    }
    fade(16, 0);
    *result = icon_cmd[i] ? gmu_offset(icon_cmd[i]) : 0;
    return 1;
}

static int icon_at(int x, int y)
{
    int i;
    for (i = 0; i < IC_COUNT; i++) {
        int ix = icon_x(i), iy = icon_y(i);
        if (x >= ix + 4 && x < ix + CELL_W - 4 && y >= iy - 3 && y < iy + 43) return i;
    }
    return -1;
}

static int in_window(int x, int y)
{
    return win != WIN_NONE && x >= win_x && x < win_x + win_w && y >= win_y && y < win_y + win_h;
}

/* ------------------------------------------------------------------ */
/* Main                                                               */
/* ------------------------------------------------------------------ */

u16 desktop_main(void)
{
    u16 result = 0;
    u8 prev_btn = 0;
    u8 last_s = 99;
    int dirty = 1, moved = 1;

    bios_set_mode(0x0013);
    fs_backbuffer();
    font_init();
    pal_init();

    if (desktop_run_count == 0) splash();

    mx = W / 2;
    my = H / 2;
    selected = 0;
    last_click_icon = -1;
    mouse_init();
    status_msg = mouse_ok ? 0 : 1;

    rtc_time(&clk_h, &clk_m, &clk_s);
    draw_scene();
    present();
    fade(0, 16);

    for (;;) {
        u16 key;

        if (mouse_ok && mouse_poll()) moved = 1;

        /* ---- mouse buttons ---- */
        if ((mbtn & 1) && !(prev_btn & 1)) {           /* left press */
            if (win != WIN_NONE && in_window(mx, my)) {
                if (mx >= win_x + win_w - 12 && my < win_y + 12) {
                    win = WIN_NONE;
                } else if (my < win_y + 13) {
                    dragging = 1;
                    drag_dx = mx - win_x;
                    drag_dy = my - win_y;
                } else if (win == WIN_POWER) {
                    int b, bx, by;
                    for (b = 0; b < 3; b++) {
                        power_button_pos(b, &bx, &by);
                        if (mx >= bx && mx < bx + button_w(power_btn[b]) && my >= by && my < by + 12) {
                            if (b == 0) reboot();
                            if (b == 1) power_off();
                            win = WIN_NONE;
                        }
                    }
                }
                dirty = 1;
            } else if (my >= BAR_Y + 2 && mx < 78) {
                open_window(WIN_ABOUT);
                dirty = 1;
            } else {
                int i = icon_at(mx, my);
                if (i >= 0) {
                    u16 now = ticks();
                    if (i == last_click_icon && (u16)(now - last_click_tick) <= 11) {
                        last_click_icon = -1;
                        if (activate(i, &result)) break;
                    } else {
                        last_click_icon = i;
                        last_click_tick = now;
                    }
                    selected = i;
                    dirty = 1;
                }
            }
        }
        if (!(mbtn & 1) && dragging) { dragging = 0; dirty = 1; }
        if (dragging && moved) {
            win_x = mx - drag_dx;
            win_y = my - drag_dy;
            if (win_y < 0) win_y = 0;
            if (win_y > BAR_Y - 14) win_y = BAR_Y - 14;
            if (win_x < -win_w + 30) win_x = -win_w + 30;
            if (win_x > W - 30) win_x = W - 30;
            dirty = 1;
        }
        if (win == WIN_POWER && moved) dirty = 1;      /* button hover */
        prev_btn = mbtn;

        /* ---- keyboard ---- */
        key = gmu_check_key();
        if (key) {
            u8 scan = (u8)(key >> 8), ch = (u8)key;
            if (win != WIN_NONE) {
                if (ch == 27 || ch == 13) win = WIN_NONE;
            } else if (scan == GMU_SCAN_RIGHT) {
                selected = (selected + 1) % IC_COUNT;
            } else if (scan == GMU_SCAN_LEFT) {
                selected = (selected + IC_COUNT - 1) % IC_COUNT;
            } else if (scan == GMU_SCAN_DOWN) {
                selected = (selected + ICON_COLS) % IC_COUNT;
            } else if (scan == GMU_SCAN_UP) {
                selected = (selected + IC_COUNT - ICON_COLS) % IC_COUNT;
            } else if (ch == 13) {
                if (activate(selected, &result)) break;
            }
            dirty = 1;
        }

        /* ---- clock ---- */
        rtc_time(&clk_h, &clk_m, &clk_s);
        if (clk_s != last_s) { last_s = clk_s; dirty = 1; }

        if (dirty) { draw_scene(); dirty = 0; moved = 1; }
        if (moved) { present(); moved = 0; }
    }

    leave_graphics();
    return result;
}

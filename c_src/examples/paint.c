/*
 * OtherSide OS - Paint (PAINT.BIN)
 *
 * Mouse painting program: pencil, brush, spray, line, rectangle, box,
 * circle, flood fill, eraser and colour picker, 32 colours, 3 brush sizes,
 * one level of undo, and "Save PC" which sends the picture to the host
 * (hostlink.py) as a PNG in ~/Pictures/OtherSide.
 *
 * Memory: 3000 back buffer, 6000 canvas, 4000 undo copy, 7000 fill stack.
 */

#include "gui16.h"

GUI_APP(paint_main)

#define SEG_CANVAS 0x6000
#define SEG_UNDO   0x4000
#define SEG_STACK  0x7000
#define CANVAS     ((u32)SEG_CANVAS * 16)
#define TOP 14
#define BOT 184                      /* drawing area is y TOP..BOT-1 */

enum { T_PENCIL, T_BRUSH, T_SPRAY, T_LINE, T_RECT, T_BOX, T_CIRCLE, T_FILL, T_ERASE, T_PICK, T_COUNT };
static const char tool_glyph[T_COUNT] = { 'P', 'B', 'S', '/', 'R', '#', 'O', 'F', 'E', 'K' };
static const char *const tool_name[T_COUNT] = {
    "Pencil", "Brush", "Spray", "Line", "Rectangle", "Filled box", "Circle", "Fill", "Eraser", "Picker"
};

static const u8 swatch[32] = {
    0x00, 0x49, 0x92, 0xDB, 0xFF, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE, 0x9C, 0x1C, 0x14, 0x1F, 0x0B, 0x03,
    0x02, 0x63, 0x83, 0xC3, 0xE3, 0xE6, 0xA0, 0x60, 0x88, 0xC8, 0xED, 0xF6, 0x7E, 0x5F, 0xB7, 0x25
};

static int tool = T_BRUSH, size = 1;
static u8 color = 0x03, color2 = C_WHITE;
static const int size_px[3] = { 1, 3, 6 };

static void canvas_target(void) { draw_target(SEG_CANVAS); }

static void undo_save(void) { bios_move(CANVAS, (u32)SEG_UNDO * 16, 64000); }
static void undo_swap(void)
{
    bios_move(CANVAS, 0x80000, 64000);           /* 8000 = scratch */
    bios_move((u32)SEG_UNDO * 16, CANVAS, 64000);
    bios_move(0x80000, (u32)SEG_UNDO * 16, 64000);
}

static void clip_area(int *y) { if (*y < TOP) *y = TOP; if (*y >= BOT) *y = BOT - 1; }

static void dab(int x, int y, u8 c)
{
    int r = size_px[size];
    if (y < TOP || y >= BOT) return;
    if (tool == T_PENCIL) { pset(x, y, c); return; }
    if (tool == T_ERASE) { fill(x - r - 1, y - r - 1, r * 2 + 3, r * 2 + 3, C_WHITE); return; }
    if (tool == T_SPRAY) {
        int k;
        for (k = 0; k < 6 + r * 3; k++) {
            int dx = (int)(rnd() % (r * 6 + 1)) - r * 3, dy = (int)(rnd() % (r * 6 + 1)) - r * 3;
            if (dx * dx + dy * dy <= r * r * 9 && y + dy >= TOP && y + dy < BOT) pset(x + dx, y + dy, c);
        }
        return;
    }
    if (r == 1) { fill(x, y, 2, 2, c); return; }
    disc(x, y, r, c);
}

static void stroke(int x0, int y0, int x1, int y1, u8 c)
{
    int dx = iabs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -iabs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        dab(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        {
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
}

static void shape(int t, int x0, int y0, int x1, int y1, u8 c)
{
    int x = x0 < x1 ? x0 : x1, y = y0 < y1 ? y0 : y1;
    int w = iabs(x1 - x0) + 1, h = iabs(y1 - y0) + 1;
    int k, r = size_px[size] > 1 ? size_px[size] / 2 : 0;
    switch (t) {
    case T_LINE:
        for (k = -r; k <= r; k++) { line(x0 + k, y0, x1 + k, y1, c); line(x0, y0 + k, x1, y1 + k, c); }
        break;
    case T_RECT:
        for (k = 0; k <= r; k++) frame(x - k, y - k, w + 2 * k, h + 2 * k, c);
        break;
    case T_BOX:
        fill(x, y, w, h, c);
        break;
    case T_CIRCLE: {
        int rr = (int)0, dx = x1 - x0, dy = y1 - y0;
        while ((rr + 1) * (rr + 1) <= dx * dx + dy * dy) rr++;
        for (k = 0; k <= r; k++) ring(x0, y0, rr + k, c);
        break;
    }
    }
}

/* scanline flood fill on the canvas, stack in SEG_STACK */
static void flood(int x, int y, u8 c)
{
    u8 target = pget(x, y);
    u16 sp = 0;
    if (target == c) return;
#define PUSH(px, py) do { if (sp < 0x7FFC) { pokeb(SEG_STACK, sp, (u8)(px)); pokeb(SEG_STACK, (u16)(sp + 1), (u8)((px) >> 8)); \
        pokeb(SEG_STACK, (u16)(sp + 2), (u8)(py)); sp = (u16)(sp + 4); } } while (0)
    PUSH(x, y);
    while (sp) {
        int lx, rx, yy, i, up = 0, dn = 0;
        sp = (u16)(sp - 4);
        lx = peekb(SEG_STACK, sp) | (peekb(SEG_STACK, (u16)(sp + 1)) << 8);
        yy = peekb(SEG_STACK, (u16)(sp + 2));
        if (pget(lx, yy) != target) continue;
        rx = lx;
        while (lx > 0 && pget(lx - 1, yy) == target) lx--;
        while (rx < W - 1 && pget(rx + 1, yy) == target) rx++;
        hline(lx, yy, rx - lx + 1, c);
        for (i = lx; i <= rx; i++) {
            if (yy > TOP) {
                if (pget(i, yy - 1) == target) { if (!up) { PUSH(i, yy - 1); up = 1; } } else up = 0;
            }
            if (yy < BOT - 1) {
                if (pget(i, yy + 1) == target) { if (!dn) { PUSH(i, yy + 1); dn = 1; } } else dn = 0;
            }
        }
    }
#undef PUSH
}

/* ------------------------------------------------------------------ */

static const char *status_msg = "";
static u16 status_t;

static void draw_ui(void)
{
    int i;
    char buf[16];
    /* tool bar */
    fill(0, 0, W, TOP, RGB(1, 1, 1));
    for (i = 0; i < T_COUNT; i++) {
        int x = 2 + i * 15, on = i == tool;
        fill(x, 1, 13, 12, on ? RGB(6, 2, 0) : hit(x, 1, 13, 12) ? RGB(2, 2, 2) : RGB(1, 1, 2));
        draw_char(x + 3, 3, tool_glyph[i], C_WHITE, 1);
    }
    for (i = 0; i < 3; i++) {                        /* sizes */
        int x = 156 + i * 13;
        fill(x, 1, 11, 12, i == size ? RGB(6, 2, 0) : RGB(1, 1, 2));
        disc(x + 5, 7, i == 0 ? 0 : i, C_WHITE);
    }
    button(197, 1, 38, 12, "Undo", RGB(1, 1, 2), C_WHITE);
    button(237, 1, 30, 12, "New", RGB(1, 1, 2), C_WHITE);
    button(269, 1, 36, 12, "Save", RGB(0, 2, 1), C_WHITE);
    draw_char(W - 11, 3, 'x', C_WHITE, 1);

    /* palette bar */
    fill(0, BOT, W, H - BOT, RGB(1, 1, 1));
    fill(3, BOT + 2, 12, 12, color2);
    frame(3, BOT + 2, 12, 12, C_WHITE);
    fill(1, BOT + 0, 10, 10, color);
    frame(1, BOT + 0, 10, 10, C_BLACK);
    for (i = 0; i < 32; i++) {
        int x = 20 + (i % 16) * 9, y = BOT + 1 + (i / 16) * 7;
        fill(x, y, 8, 6, swatch[i]);
        if (swatch[i] == color) frame(x - 1, y - 1, 10, 8, C_WHITE);
    }
    if ((u16)(ticks() - status_t) < 40 && status_msg[0])
        text(168, BOT + 4, status_msg, RGB(7, 6, 0));
    else {
        text(168, BOT + 4, tool_name[tool], RGB(5, 5, 5));
        if (my >= TOP && my < BOT) {
            itoa_s(mx, buf); str_cat(buf, ","); itoa_s(my - TOP, buf + str_len(buf));
            text_right(W - 3, BOT + 4, buf, RGB(4, 4, 4));
        }
    }
}

static void say(const char *s) { status_msg = s; status_t = ticks(); }

static void save_pc(void)
{
    static u8 p[768];
    int t;
    if (!hl_base) { say("No host link"); return; }
    rgb332_palette();
    pal_read(p);
    hl_save(CANVAS, p, 1);
    for (t = 0; t < 300 && !hl_save_done(); t++) vsync();
    say(t < 300 ? "Saved to PC!" : "Save timed out");
}

u16 paint_main(void)
{
    int moved, down = 0, ax = 0, ay = 0, lx = 0, ly = 0, dirty = 1;
    u8 last_b = 0, dc;

    gui_begin();
    hostlink_find();
    canvas_target();
    fill(0, 0, W, H, C_WHITE);
    undo_save();
    fs_backbuffer();

    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key;
        int changed = mouse_poll(), press, release;
        u8 b = mbtn;
        moved = changed;
        press = (b & 3) && !(last_b & 3);
        release = !(b & 3) && (last_b & 3);
        if (ch >= 'a' && ch <= 'z') ch = (u8)(ch - 32);
        if (ch == 27) break;
        if (ch == 26 || ch == 'U') { undo_swap(); dirty = 1; }      /* Ctrl+Z / U */
        if (ch >= '1' && ch <= '3') { size = ch - '1'; dirty = 1; }
        if (key) {
            int k;
            for (k = 0; k < T_COUNT; k++) if (ch == (u8)tool_glyph[k]) { tool = k; dirty = 1; }
        }

        if (press) {
            if (my < TOP) {
                int i;
                if (hit(W - 14, 0, 14, TOP)) break;
                for (i = 0; i < T_COUNT; i++) if (hit(2 + i * 15, 1, 13, 12)) tool = i;
                for (i = 0; i < 3; i++) if (hit(156 + i * 13, 1, 11, 12)) size = i;
                if (hit(197, 1, 38, 12)) undo_swap();
                if (hit(237, 1, 30, 12)) { undo_save(); canvas_target(); fill(0, 0, W, H, C_WHITE); fs_backbuffer(); }
                if (hit(269, 1, 36, 12)) save_pc();
            } else if (my >= BOT) {
                int i;
                for (i = 0; i < 32; i++)
                    if (hit(20 + (i % 16) * 9, BOT + 1 + (i / 16) * 7, 8, 6)) {
                        if (b & 2) color2 = swatch[i]; else color = swatch[i];
                    }
                if (hit(1, BOT, 16, 16)) { u8 t = color; color = color2; color2 = t; }
            } else {
                dc = (b & 2) ? color2 : color;
                undo_save();
                canvas_target();
                if (tool == T_FILL) flood(mx, my, dc);
                else if (tool == T_PICK) { u8 c = pget(mx, my); if (b & 2) color2 = c; else color = c; }
                else if (tool <= T_SPRAY || tool == T_ERASE) { dab(mx, my, dc); down = 1; }
                else down = 2;
                fs_backbuffer();
                ax = lx = mx; ay = ly = my;
            }
            dirty = 1;
        } else if (down == 1 && moved) {
            int y = my;
            clip_area(&y);
            dc = (b & 2) ? color2 : color;
            canvas_target();
            stroke(lx, ly, mx, y, dc);
            fs_backbuffer();
            lx = mx; ly = y;
        } else if (down == 1 && tool == T_SPRAY && (b & 3)) {
            canvas_target();
            dab(mx, my, (b & 2) ? color2 : color);
            fs_backbuffer();
            dirty = 1;
        }
        if (release && down == 2) {
            int y = my;
            clip_area(&y);
            canvas_target();
            shape(tool, ax, ay, mx, y, (last_b & 2) ? color2 : color);
            fs_backbuffer();
        }
        if (release) down = 0;
        last_b = b;

        if (!moved && !dirty && !press && !release && (u16)(ticks() - status_t) > 41) { vsync(); continue; }
        dirty = 0;

        bios_move(CANVAS, 0x30000, 64000);
        if (down == 2) {                                     /* rubber band preview */
            int y = my;
            clip_area(&y);
            shape(tool, ax, ay, mx, y, (b & 2) ? color2 : color);
        }
        draw_ui();
        present();
    }

    gui_end();
    return 0;
}

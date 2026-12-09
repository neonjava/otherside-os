/*
 * OtherSide OS - Browser (BROWSER.BIN): a real web browser inside a 16-bit
 * real-mode OS.
 *
 * hostlink.py runs a headless Chromium on the host (mobile layout, 395x219
 * CSS pixels) and streams the page with the DevTools screencast into the
 * shared-memory PCI device, so pages, scrolling and even YouTube video are
 * live. This app draws the browser chrome (tab, back / forward / reload /
 * home, address bar, scroll bar) and sends clicks, keys and scrolling back.
 *
 *   click / type     go to the page (text fields, links, video controls)
 *   address bar      click it (or Ctrl+L / F6), type a URL or search, Enter
 *   arrows PgUp/PgDn scroll (sent to the page), scroll bar on the right
 *   F5 reload        Ctrl+W or the x button closes the browser
 *
 * usage: BROWSER.BIN [url-or-search]
 */

#include "gui16.h"

GUI_APP(browser_main)

/* UI colours (the page uses 16..255) */
#define B_BLACK  0
#define B_WHITE  1
#define B_FRAME  2      /* tab strip */
#define B_TOOL   3      /* toolbar / active tab */
#define B_INK    4
#define B_GRAY   5
#define B_BLUE   6
#define B_HOVER  7
#define B_FIELD  8
#define B_TRACK  9
#define B_RED   10
#define B_GREEN 11
#define B_YELLOW 12

#define TOP 25          /* page starts here */
#define PW  316         /* page width; 4 px scroll bar to the right */

static void ui_palette(void)
{
    pal_rgb(B_BLACK, 0, 0, 0);
    pal_rgb(B_WHITE, 63, 63, 63);
    pal_rgb(B_FRAME, 50, 52, 56);
    pal_rgb(B_TOOL, 61, 61, 62);
    pal_rgb(B_INK, 8, 8, 9);
    pal_rgb(B_GRAY, 24, 25, 26);
    pal_rgb(B_BLUE, 6, 29, 58);
    pal_rgb(B_HOVER, 54, 55, 57);
    pal_rgb(B_FIELD, 59, 60, 61);
    pal_rgb(B_TRACK, 56, 57, 58);
    pal_rgb(B_RED, 58, 16, 13);
    pal_rgb(B_GREEN, 13, 41, 21);
    pal_rgb(B_YELLOW, 63, 47, 3);
    cur_white = B_WHITE;
    cur_black = B_BLACK;
}

static char url[128];           /* from the host */
static char edit[48];           /* address bar while typing */
static int elen, editing, select_all;
static char typed[48];          /* keys for the page, sent in batches */
static int tlen;

static void icon_arrow(int x, int y, int dir, u8 c)     /* dir -1 back, 1 fwd */
{
    int k;
    hline(x + 2, y + 4, 8, c);
    hline(x + 2, y + 5, 8, c);
    for (k = 0; k < 4; k++) {
        int px = dir < 0 ? x + 2 + k : x + 9 - k;
        fill(px, y + 4 - k, 1, 2 + 2 * k, c);
    }
}

static void icon_reload(int x, int y, u8 c)
{
    ring(x + 6, y + 5, 4, c);
    fill(x + 7, y, 5, 4, B_TOOL);                   /* gap in the circle */
    fill(x + 8, y + 1, 4, 1, c);
    fill(x + 10, y + 1, 1, 3, c);
}

static void icon_stop(int x, int y, u8 c)
{
    line(x + 2, y + 1, x + 10, y + 9, c);
    line(x + 10, y + 1, x + 2, y + 9, c);
}

static void icon_home(int x, int y, u8 c)
{
    int k;
    for (k = 0; k < 5; k++) hline(x + 6 - k, y + k, 1 + 2 * k, c);
    frame(x + 2, y + 5, 9, 6, c);
    fill(x + 5, y + 7, 3, 4, c);
}

static void tool_button(int x, int on, int enabled)
{
    if (on && enabled) disc(x + 6, 17, 7, B_HOVER);
    (void)enabled;
}

static const char *short_url(const char *u)
{
    if (u[0] == 'h' && u[1] == 't' && u[2] == 't' && u[3] == 'p') {
        const char *p = u + 4;
        if (*p == 's') p++;
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') u = p + 3;
    }
    if (u[0] == 'w' && u[1] == 'w' && u[2] == 'w' && u[3] == '.') u += 4;
    return u;
}

static void draw_chrome(int live, u32 flags, const char *title)
{
    int loading = (int)(flags & 1), can_back = (int)(flags & 2), can_fwd = (int)(flags & 4);
    char buf[40];
    int i, n;
    const char *s;

    /* tab strip */
    fill(0, 0, W, 11, B_FRAME);
    fill(4, 2, 132, 9, B_TOOL);
    pset(4, 2, B_FRAME); pset(135, 2, B_FRAME);
    disc(11, 6, 3, loading ? B_BLUE : B_GRAY);
    if (loading) disc(11, 6, 1, B_TOOL);
    for (n = 0; n < 14 && title[n]; n++) buf[n] = title[n];
    buf[n] = 0;
    text(17, 2, n ? buf : "New Tab", B_INK);
    text(126, 2, "x", B_GRAY);
    text(141, 2, "+", B_GRAY);
    fill(W - 15, 0, 15, 11, hit(W - 15, 0, 15, 11) ? B_RED : B_FRAME);
    text(W - 11, 2, "x", hit(W - 15, 0, 15, 11) ? B_WHITE : B_INK);

    /* toolbar */
    fill(0, 11, W, 14, B_TOOL);
    hline(0, 24, W, B_TRACK);
    tool_button(1, hit(1, 11, 14, 13), can_back);
    icon_arrow(1, 12, -1, can_back ? B_INK : B_TRACK);
    tool_button(16, hit(16, 11, 14, 13), can_fwd);
    icon_arrow(16, 12, 1, can_fwd ? B_INK : B_TRACK);
    tool_button(31, hit(31, 11, 14, 13), 1);
    if (loading) icon_stop(31, 12, B_INK); else icon_reload(31, 12, B_INK);
    tool_button(46, hit(46, 11, 14, 13), 1);
    icon_home(46, 12, B_INK);

    /* address bar */
    fill(62, 12, 254, 11, editing ? B_WHITE : B_FIELD);
    disc(64, 17, 5, editing ? B_WHITE : B_FIELD);
    disc(313, 17, 5, editing ? B_WHITE : B_FIELD);
    if (editing) {
        frame(61, 11, 256, 13, B_BLUE);
        i = elen > 29 ? elen - 29 : 0;
        if (select_all && elen) fill(66, 13, (elen - i) * 8, 9, B_BLUE);
        text(66, 14, edit + i, select_all ? B_WHITE : B_INK);
        if (!select_all && ((ticks() >> 3) & 1)) fill(66 + (elen - i) * 8, 13, 1, 9, B_INK);
        if (!elen) text(66, 14, "Search or type URL", B_GRAY);
    } else {
        int secure = url[4] == 's';
        if (live && url[0]) {
            /* padlock */
            frame(66, 13, 5, 4, secure ? B_GRAY : B_RED);
            fill(65, 16, 7, 5, secure ? B_GRAY : B_RED);
            s = short_url(url);
            for (n = 0; n < 29 && s[n]; n++) buf[n] = s[n];
            buf[n] = 0;
            text(76, 14, buf, B_INK);
        } else {
            text(66, 14, "Search or type URL", B_GRAY);
        }
    }

    /* loading bar */
    if (loading) {
        int p = (int)((ticks() * 9) % (W + 60)) - 60;
        fill(p < 0 ? 0 : p, 24, p < 0 ? 60 + p : (p + 60 > W ? W - p : 60), 1, B_BLUE);
    }
}

static void draw_scrollbar(u32 pos, u32 vis)
{
    int th, ty;
    fill(PW, TOP, W - PW, H - TOP, B_TRACK);
    if (vis >= 1000) return;
    th = (int)(vis * (H - TOP) / 1000);
    if (th < 8) th = 8;
    ty = TOP + (int)(pos * (H - TOP) / 1000);
    if (ty + th > H) ty = H - th;
    fill(PW + 1, ty, W - PW - 1, th, B_GRAY);
}

static void start_page(const char *msg, int err)
{
    int k;
    fill(0, TOP, W, H - TOP, B_WHITE);
    /* a little globe */
    disc(160, 78, 22, B_BLUE);
    ring(160, 78, 22, B_INK);
    for (k = -16; k <= 16; k += 8) hline(160 - 20, 78 + k, 41, B_WHITE);
    ring(160, 78, 10, B_WHITE);
    fill(159, 57, 2, 43, B_WHITE);
    text_center(110, "OtherSide Browser", B_INK, 1);
    text_center(124, "real Chromium, streamed into 16-bit", B_GRAY, 1);
    text_center(146, msg, err ? B_RED : B_BLUE, 1);
    if (!hl_base) text_center(160, "start the OS with ./run-otherside.sh", B_GRAY, 1);
}

static int send_text(void)
{
    if (!tlen) return 1;
    typed[tlen] = 0;
    str_cpy(hl_g2.text, typed);
    if (!hl_cmd(33, 0, 0, 0)) return 0;
    tlen = 0;
    return 1;
}

static int go(const char *s)
{
    str_cpy(hl_g2.text, s);
    return hl_cmd(30, 0, 0, 0);
}

u16 browser_main(void)
{
    u32 last = 0, beat_prev = 0, flags = 0, page_seq = 0xFFFFFFFF, spos = 0, svis = 1000;
    u16 t_beat, t_move = 0;
    int alive = 1, have = 0, sent_btn = 0, prev_btn_local = 0, dirty = 1, status = 0, status_prev = -1;
    int pending_arg = 0;
    char arg[48], title[64];

    gui_begin();
    ui_palette();
    hostlink_find();
    t_beat = ticks();
    title[0] = 0;
    get_arg(arg, sizeof arg);
    pending_arg = arg[0] != 0;

    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int moved, clicked, fresh = 0, in_page;

        moved = mouse_poll();
        clicked = (mbtn & 1) && !(prev_btn_local & 1);
        in_page = my >= TOP && mx < PW;

        if (hl_base) {
            hl_want(3);
            status = (int)hl_u32(0x10);
            flags = hl_u32(0x128);
            spos = hl_u32(0x130);
            svis = hl_u32(0x134);
            if ((u16)(ticks() - t_beat) >= 18) {
                alive = hl_u32(0x14) != beat_prev;
                beat_prev = hl_u32(0x14);
                t_beat = ticks();
            }
            if (hl_u32(0x12C) != page_seq) {
                page_seq = hl_u32(0x12C);
                bios_move(hl_base + 0x200, phys_of(url), 128);
                url[127] = 0;
                memcpy(title, hl_hdr + 0x140, 63);
                title[63] = 0;
                dirty = 1;
            }
            if (status == 1 && pending_arg && go(arg)) pending_arg = 0;
        }
        if (key || moved) dirty = 1;

        /* ---- keyboard ---- */
        if (ch == 0x17 || ch == 0x11) break;                       /* Ctrl+W / Ctrl+Q */
        if (ch == 0x0C || scan == 0x40) {                          /* Ctrl+L / F6 */
            editing = 1; select_all = 1;
            str_cpy(edit, url[0] ? short_url(url) : "");
            elen = str_len(edit);
            if (elen > 46) { elen = 46; edit[46] = 0; }
        } else if (editing && key) {
            if (ch == 27) editing = 0;
            else if (ch == 13) {
                if (elen && go(edit)) { editing = 0; url[0] = 0; }
            } else if (ch == 8) {
                if (select_all) { elen = 0; edit[0] = 0; }
                else if (elen) edit[--elen] = 0;
                select_all = 0;
            } else if (ch >= 32 && ch < 127) {
                if (select_all) { elen = 0; select_all = 0; }
                if (elen < 46) { edit[elen++] = (char)ch; edit[elen] = 0; }
            } else if (scan == GMU_SCAN_LEFT || scan == GMU_SCAN_RIGHT) select_all = 0;
        } else if (key && status == 1) {
            if (scan == 0x3F) hl_cmd(37, 0, 0, 0);                 /* F5 */
            else if (ch >= 32 && ch < 127) {
                if (tlen < 46) typed[tlen++] = (char)ch;
            } else {
                u32 vk = 0;
                if (ch == 8 || ch == 9 || ch == 13 || ch == 27) vk = ch;
                else if (scan == 0x49) vk = 33;
                else if (scan == 0x51) vk = 34;
                else if (scan == 0x4F) vk = 35;
                else if (scan == 0x47) vk = 36;
                else if (scan == GMU_SCAN_LEFT) vk = 37;
                else if (scan == GMU_SCAN_UP) vk = 38;
                else if (scan == GMU_SCAN_RIGHT) vk = 39;
                else if (scan == GMU_SCAN_DOWN) vk = 40;
                else if (scan == 0x53) vk = 46;
                if (vk && send_text()) hl_cmd(34, vk, 0, 0);
            }
        }
        send_text();

        /* ---- mouse ---- */
        if (clicked && my < TOP) {
            if (hit(W - 15, 0, 15, 11)) break;
            else if (hit(62, 11, 256, 13)) {
                if (!editing) {
                    editing = 1; select_all = 1;
                    str_cpy(edit, url[0] ? short_url(url) : "");
                    elen = str_len(edit);
                    if (elen > 46) { elen = 46; edit[46] = 0; }
                } else select_all = 0;
            } else if (status == 1) {
                editing = 0;
                if (hit(1, 11, 14, 13)) hl_cmd(35, 0, 0, 0);
                else if (hit(16, 11, 14, 13)) hl_cmd(36, 0, 0, 0);
                else if (hit(31, 11, 14, 13)) hl_cmd((flags & 1) ? 39 : 37, 0, 0, 0);
                else if (hit(46, 11, 14, 13)) hl_cmd(38, 0, 0, 0);
                else if (hit(140, 0, 12, 11)) { editing = 1; select_all = 0; elen = 0; edit[0] = 0; }
            }
        } else if (clicked && my >= TOP && mx >= PW && status == 1) {
            /* scroll bar: page up / down around the thumb */
            int ty = TOP + (int)(spos * (H - TOP) / 1000);
            hl_cmd(32, my < ty ? (u32)-180 : 180, 0, 0);
        } else if (status == 1 && in_page) {
            int b = mbtn & 3;
            if (clicked) editing = 0;
            if (b != sent_btn) {
                if (hl_cmd(31, (u32)mx, (u32)my, (u32)b)) sent_btn = b;
            } else if (moved && (u16)(ticks() - t_move) >= 2) {
                if (hl_cmd(31, (u32)mx, (u32)my, (u32)b)) t_move = ticks();
            }
        }
        prev_btn_local = mbtn;

        /* ---- picture ---- */
        if (hl_base && status == 1 && alive) {
            fresh = hl_frame(&last);
            if (fresh) have = 1;
            if (!fresh && !dirty && !(flags & 1) && !editing && status == status_prev) {
                sleep_us(3000);
                continue;
            }
            if (!have) start_page("Loading...", 0);
        } else {
            have = 0;
            if (!hl_base) start_page("No host link", 1);
            else if (!alive) start_page("Host bridge stopped", 1);
            else if (status == 2) start_page((const char *)hl_hdr + 0x20, 1);
            else start_page((const char *)hl_hdr + 0x20, 0);
            sleep_us(20000);
        }
        status_prev = status;
        dirty = 0;
        draw_chrome(status == 1, flags, title);
        draw_scrollbar(spos, svis);
        present();
    }

    if (hl_base) {
        if (sent_btn) hl_cmd(31, (u32)mx, (u32)my, 0);
        hl_guest[0] = 0;
        hl_push();
    }
    gui_end();
    return 0;
}

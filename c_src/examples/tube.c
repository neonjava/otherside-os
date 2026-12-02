/*
 * OtherSide OS - OtherTube (TUBE.BIN): YouTube in a 16-bit OS.
 *
 * Type a search, pick a video, watch it. The real work happens on the
 * host (hostlink/hostlink.py): yt-dlp searches and finds the stream,
 * ffmpeg decodes it, picks the best 120 colours for every single frame
 * and dithers it to 320x200. We pull each frame (+ its palette) out of
 * the shared-memory PCI device at 30 fps. Sound plays on the host.
 *
 * Two palette halves (16..135 / 136..255) are used alternately, so a new
 * frame's colours never disturb the frame that is still on screen.
 */

#include "gui16.h"

GUI_APP(tube_main)

#define NRES 10
#define PER_PAGE 5
#define ROW_H 36
#define LIST_Y 19

enum { T_IDLE, T_SEARCHING, T_RESULTS, T_LOADING, T_PLAYING, T_PAUSED, T_ENDED, T_ERROR };

/* results screen colours (RGB332 palette) */
#define R_BG     RGB(0, 0, 0)
#define R_BAR    RGB(1, 1, 0)
#define R_BOX    RGB(1, 1, 1)
#define R_SEL    RGB(2, 2, 1)
#define R_GRAY   RGB(4, 4, 2)
#define R_RED    RGB(7, 0, 0)

/* player colours (fixed entries 0..15, video uses 16..255) */
#define P_BLACK  0
#define P_WHITE  1
#define P_BAR    2
#define P_RED    3
#define P_GRAY   4
#define P_DARK   5

static struct { char title[80], channel[32], dur[16]; } res[NRES];
static int nres, sel, page;
static u32 res_seq = 0xFFFFFFFFu;
static char query[40], searched[40];
static int qlen;

static void player_palette(void)
{
    pal_rgb(P_BLACK, 0, 0, 0);
    pal_rgb(P_WHITE, 63, 63, 63);
    pal_rgb(P_BAR, 3, 3, 4);
    pal_rgb(P_RED, 63, 0, 0);
    pal_rgb(P_GRAY, 40, 40, 40);
    pal_rgb(P_DARK, 14, 14, 14);
    cur_white = P_WHITE;
    cur_black = P_BLACK;
}

static void logo(int x, int y)
{
    int k;
    fill(x + 1, y, 18, 12, R_RED);
    fill(x, y + 1, 20, 10, R_RED);
    for (k = 0; k < 5; k++) fill(x + 7 + k, y + 2 + k, 1, 8 - k * 2, C_WHITE);
    text(x + 23, y + 2, "OtherTube", C_WHITE);
}

/* -------------------------------------------------------------- results */

static void load_results(void)
{
    u32 seq = hl_u32(0x114);
    if (seq == res_seq) return;
    res_seq = seq;
    nres = (int)hl_u32(0x108);
    if (nres > NRES) nres = NRES;
    bios_move(hl_base + HL_RESULTS, phys_of(res), sizeof res);
    if (sel >= nres) sel = 0;
}

static void draw_thumb(int i, int x, int y)
{
    int r;
    u32 src = hl_base + HL_THUMBS + (u32)i * 64 * 36;
    for (r = 0; r < 36; r++)
        bios_move(src + (u32)r * 64, 0x30000u + (u32)(y + r) * 320 + x, 64);
}

/* print up to n chars of s; returns how many were used (breaks at a space) */
static int text_n(int x, int y, const char *s, int n, u8 c)
{
    char buf[40];
    int len = str_len(s), k;
    if (len <= n) { text(x, y, s, c); return len; }
    for (k = n; k > n / 2 && s[k] != ' '; k--) { }
    if (s[k] != ' ') k = n;
    memcpy(buf, s, (unsigned)k);
    buf[k] = 0;
    text(x, y, buf, c);
    while (s[k] == ' ') k++;
    return k;
}

static void draw_results(int state)
{
    int i;
    fill(0, 0, W, H, R_BG);
    fill(0, 0, W, 17, R_BAR);
    logo(3, 2);
    /* search box */
    fill(104, 3, 176, 12, R_BOX);
    frame(104, 3, 176, 12, R_GRAY);
    {
        int from = qlen > 20 ? qlen - 20 : 0;
        text(107, 5, query + from, C_WHITE);
        if ((ticks() >> 3) & 1) fill(107 + (qlen - from) * 8, 5, 2, 8, C_WHITE);
        if (!qlen) text(107, 5, "Search YouTube", R_GRAY);
    }
    fill(282, 3, 18, 12, R_SEL);
    ring(289, 8, 4, R_GRAY);
    line(292, 11, 295, 14, R_GRAY);
    draw_char(W - 12, 5, 'x', C_WHITE, 1);

    if (state == T_SEARCHING) {
        text_center(90, "Searching...", C_WHITE, 1);
        return;
    }
    if (state == T_ERROR && !nres) {
        text_center(84, (const char *)hl_hdr + 0x20, R_RED, 1);
        text_center(98, "check your internet", R_GRAY, 1);
        return;
    }
    if (!nres) {
        text_big(160 - 9 * 8, 60, "OtherTube", C_WHITE, 2);
        text_center(88, "Type something and press Enter", R_GRAY, 1);
        text_center(104, "Space pause  <- -> seek  Esc back", R_GRAY, 1);
        text_center(176, "video: yt-dlp + ffmpeg on the host", R_SEL, 1);
        return;
    }
    for (i = 0; i < PER_PAGE; i++) {
        int k = page * PER_PAGE + i, y = LIST_Y + i * ROW_H, used;
        if (k >= nres) break;
        if (k == sel) fill(0, y - 1, W, ROW_H, R_SEL);
        draw_thumb(k, 3, y);
        {
            int dl = str_len(res[k].dur);
            fill(67 - dl * 8 - 2, y + 26, dl * 8 + 2, 10, C_BLACK);
            text(67 - dl * 8 - 1, y + 27, res[k].dur, C_WHITE);
        }
        used = text_n(71, y + 1, res[k].title, 31, C_WHITE);
        if (res[k].title[used]) text_n(71, y + 11, res[k].title + used, 31, C_WHITE);
        text_n(71, y + 24, res[k].channel, 31, R_GRAY);
    }
    if (nres > PER_PAGE) {
        char b[8];
        b[0] = (char)('1' + page); b[1] = '/'; b[2] = (char)('0' + (nres + PER_PAGE - 1) / PER_PAGE); b[3] = 0;
        fill(W - 28, H - 11, 28, 11, R_BAR);
        text(W - 26, H - 10, b, R_GRAY);
    }
}

/* -------------------------------------------------------------- player */

static void play_icon(int x, int y, int paused, u8 c)
{
    int k;
    if (paused)
        for (k = 0; k < 5; k++) fill(x + k, y + k, 1, 10 - k * 2, c);
    else { fill(x, y, 3, 10, c); fill(x + 5, y, 3, 10, c); }
}

static void time_str(u32 s, char *out)
{
    char b[8];
    if (s >= 3600) {
        utoa(s / 3600, out);
        str_cat(out, ":");
        mmss((u16)(s % 3600), b);
        str_cat(out, b);
        return;
    }
    mmss((u16)s, b);
    str_cpy(out, b[0] == '0' ? b + 1 : b);
}

static void overlay(int state)
{
    u32 pos = hl_u32(0x10C), dur = hl_u32(0x110);
    char b[24], t[12];
    int px;
    fill(0, 0, W, 12, P_BAR);
    {
        char title[40];
        memcpy(title, hl_hdr + 0x140, 38);
        title[38] = 0;
        text(4, 2, title, P_WHITE);
    }
    fill(0, 180, W, 20, P_BAR);
    fill(4, 182, 312, 3, P_DARK);
    px = dur ? (int)(pos * 312 / dur) : 0;
    if (px > 312) px = 312;
    fill(4, 182, px, 3, P_RED);
    disc(4 + px, 183, 3, P_RED);
    play_icon(6, 188, state != T_PLAYING, P_WHITE);
    time_str(pos, b);
    str_cat(b, " / ");
    time_str(dur, t);
    str_cat(b, dur ? t : "live");
    text(22, 189, b, P_WHITE);
    text(W - 72, 189, "Esc back", P_GRAY);
}

static void centre_msg(const char *a, const char *b, u8 ca)
{
    fill(60, 80, 200, 36, P_BAR);
    frame(60, 80, 200, 36, P_DARK);
    text_center(86, a, ca, 1);
    if (b) text_center(100, b, P_GRAY, 1);
}

static int player(int idx)
{
    u32 last = 0, alive_prev = 0, pos_prev = 0;
    u16 t_ui = ticks(), t_beat = ticks();
    int have = 0, moved, state = T_LOADING, alive = 1, prev_state = -1, ui_prev = -1, ui;

    hl_cmd(2, (u32)idx, 0, 0);
    fill(0, 0, W, H, P_BLACK);
    player_palette();
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved), fresh;

        hl_want(2);
        state = (int)hl_u32(0x104);
        if ((u16)(ticks() - t_beat) >= 18) {
            alive = hl_u32(0x14) != alive_prev;
            alive_prev = hl_u32(0x14);
            t_beat = ticks();
        }
        if (moved || key) t_ui = ticks();

        if (ch == 27 || ch == 8) { hl_cmd(6, 0, 0, 0); break; }
        if (ch == ' ' || ch == 'k' || ch == 'K') hl_cmd(3, 0, 0, 0);
        if (scan == GMU_SCAN_LEFT) hl_cmd(5, (u32)-10, 0, 0);
        if (scan == GMU_SCAN_RIGHT) hl_cmd(5, 10, 0, 0);
        if (ch == 'j' || ch == 'J') hl_cmd(5, (u32)-30, 0, 0);
        if (ch == 'l' || ch == 'L') hl_cmd(5, 30, 0, 0);
        if (ch >= '0' && ch <= '9') hl_cmd(4, hl_u32(0x110) * (u32)(ch - '0') / 10, 0, 0);
        if (click) {
            if (my >= 178 && hl_u32(0x110))
                hl_cmd(4, (u32)(mx < 4 ? 0 : mx - 4) * hl_u32(0x110) / 312, 0, 0);
            else if (my < 12 && mx > W - 20) { hl_cmd(6, 0, 0, 0); break; }
            else hl_cmd(3, 0, 0, 0);
        }

        ui = (u16)(ticks() - t_ui) < 55 || state != T_PLAYING;
        fresh = hl_frame(&last);
        if (fresh) have = 1;
        else if (!moved && !click && !key && state == prev_state && ui == ui_prev
                 && (!ui || hl_u32(0x10C) == pos_prev)) { sleep_us(2000); continue; }
        else if (have) { last = ~last; hl_frame(&last); }
        prev_state = state;
        ui_prev = ui;
        pos_prev = hl_u32(0x10C);
        if (!have) fill(0, 0, W, H, P_BLACK);

        if (!alive) centre_msg("Host bridge stopped", "hostlink.py is not running", P_RED);
        else if (state == T_LOADING) centre_msg("Loading...", (const char *)hl_hdr + 0x140, P_WHITE);
        else if (state == T_ERROR) centre_msg((const char *)hl_hdr + 0x20, "Esc to go back", P_RED);
        else if (state == T_ENDED) centre_msg("Finished", "Space: replay   Esc: back", P_WHITE);
        else if (state == T_PAUSED) {
            disc(160, 100, 16, P_BAR);
            play_icon(156, 95, 1, P_WHITE);
        }
        if (ui) {
            overlay(state);
            draw_char(W - 11, 2, 'x', P_WHITE, 1);
        }
        present();
    }
    rgb332_palette();
    flush_keys();
    return 0;
}

/* -------------------------------------------------------------- main */

u16 tube_main(void)
{
    int moved, dirty = 1, state = T_IDLE, prev_state = -1;
    u16 t_blink = 0, t_beat;
    u32 beat_prev = 0;
    int alive = 1;

    gui_begin();
    hostlink_find();
    if (!hl_base) {
        fill(0, 0, W, H, R_BG);
        logo(120, 70);
        text_center(96, "No host link", C_WHITE, 1);
        text_center(110, "start the OS with ./run-otherside.sh", R_GRAY, 1);
        present();
        while (!gmu_check_key()) { int c = poll_click(&moved); if (c) break; if (moved) present(); }
        gui_end();
        return 0;
    }
    t_beat = ticks();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved);

        hl_want(2);
        state = (int)hl_u32(0x104);
        load_results();
        if (state != prev_state) { prev_state = state; dirty = 1; }
        if (hl_u32(0x114) != res_seq) dirty = 1;
        if ((u16)(ticks() - t_beat) >= 18) {
            int a = hl_u32(0x14) != beat_prev;
            beat_prev = hl_u32(0x14);
            t_beat = ticks();
            if (a != alive) { alive = a; dirty = 1; }
        }

        if (ch == 27 || (click && hit(W - 16, 0, 16, 17))) break;
        if (ch == 8) { if (qlen) query[--qlen] = 0; dirty = 1; }
        else if (ch == 13) {
            if (qlen && (!nres || !str_eq_ci(query, searched))) {
                str_cpy(searched, query);
                str_cpy(hl_g2.text, query);
                hl_cmd(1, 0, 0, 0);
                sel = page = 0;
            } else if (nres) {
                player(sel);
            }
            dirty = 1;
        } else if (ch >= 32 && ch < 127 && qlen < 38) {
            query[qlen++] = (char)ch;
            query[qlen] = 0;
            dirty = 1;
        }
        if (scan == GMU_SCAN_DOWN && sel < nres - 1) { sel++; dirty = 1; }
        if (scan == GMU_SCAN_UP && sel > 0) { sel--; dirty = 1; }
        if (scan == 0x51 && nres > PER_PAGE) { sel = sel + PER_PAGE < nres ? sel + PER_PAGE : nres - 1; dirty = 1; }
        if (scan == 0x49) { sel = sel >= PER_PAGE ? sel - PER_PAGE : 0; dirty = 1; }
        if (click && hit(282, 3, 18, 12) && qlen) {
            str_cpy(searched, query);
            str_cpy(hl_g2.text, query);
            hl_cmd(1, 0, 0, 0);
            sel = page = 0;
            dirty = 1;
        }
        if (click && hit(W - 28, H - 11, 28, 11) && nres > PER_PAGE) {
            sel = (page + 1) % 2 * PER_PAGE;
            if (sel >= nres) sel = 0;
            dirty = 1;
        } else if (click && my >= LIST_Y && nres && state != T_SEARCHING) {
            int k = page * PER_PAGE + (my - LIST_Y) / ROW_H;
            if (k < nres) { sel = k; player(sel); dirty = 1; }
        }
        page = sel / PER_PAGE;

        if ((u16)(ticks() - t_blink) >= 8) { t_blink = ticks(); dirty = 1; }
        if (!dirty && !moved) { sleep_us(5000); continue; }
        if (dirty) {
            draw_results(state);
            if (!alive) {
                fill(40, 84, 240, 30, R_BAR);
                text_center(88, "Host bridge stopped", R_RED, 1);
                text_center(100, "hostlink.py is not running", R_GRAY, 1);
            }
            dirty = 0;
        }
        present();
    }
    if (hl_base) { hl_guest[0] = 0; hl_push(); }
    gui_end();
    return 0;
}

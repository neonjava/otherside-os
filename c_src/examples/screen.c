/*
 * OtherSide OS - PC Screen (SCREEN.BIN): your real desktop, live, inside
 * a 16-bit real-mode OS.
 *
 * hostlink.py captures the host screen through xdg-desktop-portal and
 * PipeWire (you approve it once), crops it to the part we are looking at,
 * and quantises it to 120 colours per frame. We just copy frames out of
 * the shared-memory PCI device.
 *
 *   view mode     click = zoom in there, right click = zoom out,
 *                 arrows = pan, +/- zoom, 0 = whole screen
 *   control mode  your clicks are sent to the real desktop
 *                 (pointer jumps there - it is the same mouse!)
 */

#include "gui16.h"

GUI_APP(screen_main)

#define P_BLACK  0
#define P_WHITE  1
#define P_BAR    2
#define P_ACCENT 3
#define P_GRAY   4
#define P_DARK   5
#define P_GREEN  6

static void ui_palette(void)
{
    pal_rgb(P_BLACK, 0, 0, 0);
    pal_rgb(P_WHITE, 63, 63, 63);
    pal_rgb(P_BAR, 4, 5, 9);
    pal_rgb(P_ACCENT, 10, 36, 63);
    pal_rgb(P_GRAY, 38, 40, 46);
    pal_rgb(P_DARK, 14, 16, 24);
    pal_rgb(P_GREEN, 10, 54, 20);
    cur_white = P_WHITE;
    cur_black = P_BLACK;
}

static void tb_button(int x, int w, const char *label, int active)
{
    int on = hit(x, 186, w, 13);
    fill(x, 186, w, 13, active ? P_ACCENT : on ? P_DARK : P_BAR);
    frame(x, 186, w, 13, P_DARK);
    text(x + (w - str_len(label) * 8) / 2, 189, label, P_WHITE);
}

static void monitor_art(int cx, int cy)
{
    fill(cx - 40, cy - 28, 80, 52, P_GRAY);
    fill(cx - 36, cy - 24, 72, 44, P_ACCENT);
    fill(cx - 6, cy + 24, 12, 8, P_GRAY);
    fill(cx - 18, cy + 32, 36, 3, P_GRAY);
    text(cx - 16, cy - 6, "16:9", P_WHITE);
}

static void signed_cmd(u32 cmd, int a, int b, int c) { hl_cmd(cmd, (u32)a, (u32)b, (u32)c); }

u16 screen_main(void)
{
    u32 last = 0, beat_prev = 0, inj_prev = 0;
    u16 t_ui, t_beat, t_inj = 0;
    int moved, have = 0, alive = 1, control = 0, sent_btn = 0, prev_btn_local = 0;
    int ui, ui_prev = -1, status_prev = -1;
    char buf[24];

    gui_begin();
    ui_palette();
    hostlink_find();
    t_ui = t_beat = ticks();

    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int clicked, right, fresh, status = 0, can_ctl = 0;
        u32 zoom = 1;

        moved = mouse_poll();
        clicked = (mbtn & 1) && !(prev_btn_local & 1);
        right = (mbtn & 2) && !(prev_btn_local & 2);

        if (hl_base) {
            hl_want(1);
            status = (int)hl_u32(0x10);
            zoom = hl_u32(0x118);
            can_ctl = (int)(hl_u32(0x11C) & 1);
            if ((u16)(ticks() - t_beat) >= 18) {
                alive = hl_u32(0x14) != beat_prev;
                beat_prev = hl_u32(0x14);
                t_beat = ticks();
            }
            if (hl_u32(0x120) != inj_prev) { inj_prev = hl_u32(0x120); t_inj = ticks(); }
        }
        if (!can_ctl) control = 0;
        if (moved || key) t_ui = ticks();
        ui = (u16)(ticks() - t_ui) < 55 || status != 1 || control;

        if (ch >= 'a' && ch <= 'z') ch = (u8)(ch - 32);
        if (ch == 27 || ch == 'Q') break;
        if (ch == 'C' && can_ctl) control = !control;
        if (ch == '+' || ch == '=') signed_cmd(20, 160, 100, 1);
        if (ch == '-' || ch == '_') signed_cmd(20, 160, 100, -1);
        if (ch == '0' || ch == 'F') signed_cmd(20, 160, 100, 0);
        if (scan == GMU_SCAN_LEFT) signed_cmd(21, -48, 0, 0);
        if (scan == GMU_SCAN_RIGHT) signed_cmd(21, 48, 0, 0);
        if (scan == GMU_SCAN_UP) signed_cmd(21, 0, -36, 0);
        if (scan == GMU_SCAN_DOWN) signed_cmd(21, 0, 36, 0);

        /* toolbar (only while visible) */
        if (ui && clicked && my >= 184) {
            if (hit(4, 186, 36, 13)) signed_cmd(20, 160, 100, 0);
            else if (hit(44, 186, 20, 13)) signed_cmd(20, 160, 100, -1);
            else if (hit(68, 186, 20, 13)) signed_cmd(20, 160, 100, 1);
            else if (can_ctl && hit(150, 186, 112, 13)) control = !control;
            else if (hit(W - 20, 186, 16, 13)) break;
            clicked = 0;
        } else if (status == 1 && control) {
            /* click-through: send button changes to the host. A click the
             * host just injected may land on this very window - ignore
             * presses right after an injection so it can't loop. */
            int b = mbtn & 3;
            if ((u16)(ticks() - t_inj) <= 9) b &= sent_btn;    /* releases only */
            if (b != sent_btn && hl_cmd(22, (u32)mx, (u32)my, (u32)b)) sent_btn = b;
            clicked = right = 0;
        } else if (status == 1) {
            if (clicked) signed_cmd(20, mx, my, 1);
            if (right) signed_cmd(20, mx, my, -1);
        }
        prev_btn_local = mbtn;

        /* picture */
        fresh = 0;
        if (hl_base && status == 1 && alive) {
            fresh = hl_frame(&last);
            if (fresh) have = 1;
            else if (!moved && !key && !clicked && !right && ui == ui_prev && status == status_prev) {
                sleep_us(3000);
                continue;
            } else if (have) { last = ~last; hl_frame(&last); }
        } else {
            have = 0;
            fill(0, 0, W, H, P_BAR);
            monitor_art(160, 62);
            fill(30, 112, 260, 50, P_DARK);
            if (!hl_base) {
                text_center(118, "No host link", P_WHITE, 1);
                text_center(132, "start with ./run-otherside.sh", P_GRAY, 1);
            } else if (!alive) {
                text_center(118, "Host bridge stopped", P_WHITE, 1);
                text_center(132, "hostlink.py is not running", P_GRAY, 1);
            } else {
                text_center(118, status == 2 ? "Screen sharing failed" : "Connecting to your PC", P_WHITE, 1);
                text_center(132, (const char *)hl_hdr + 0x20, P_ACCENT, 1);
                text_center(146, "approve the share prompt on your PC", P_GRAY, 1);
            }
            sleep_us(30000);
        }
        ui_prev = ui;
        status_prev = status;

        if (ui && status == 1) {
            fill(0, 0, W, 11, P_BAR);
            disc(6, 5, 3, control ? P_GREEN : P_ACCENT);
            text(13, 2, control ? "CONTROL" : "LIVE", P_WHITE);
            memcpy(buf, hl_hdr + 0x140, 14);
            buf[14] = 0;
            text(80, 2, buf, P_GRAY);
            utoa(hl_u32(0x124) & 0xFFFF, buf);
            str_cat(buf, "x");
            utoa(hl_u32(0x124) >> 16, buf + str_len(buf));
            text_right(W - 4, 2, buf, P_GRAY);

            fill(0, 184, W, 16, P_BAR);
            tb_button(4, 36, "Fit", zoom == 1);
            tb_button(44, 20, "-", 0);
            tb_button(68, 20, "+", 0);
            utoa(zoom, buf);
            str_cat(buf, "x");
            text(94, 189, buf, P_WHITE);
            if (can_ctl) tb_button(150, 112, control ? "Control ON" : "Control off", control);
            else text(130, 189, "view only", P_GRAY);
            tb_button(W - 20, 16, "x", 0);
            if (control) {
                fill(0, 11, W, 11, P_BAR);
                text(4, 13, "clicks go to your real PC  (C = stop)", P_GREEN);
            }
        }
        present();
    }

    if (hl_base) {
        if (sent_btn) hl_cmd(22, (u32)mx, (u32)my, 0);     /* never leave a button held */
        hl_guest[0] = 0;
        hl_push();
    }
    gui_end();
    return 0;
}

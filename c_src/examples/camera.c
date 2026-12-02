/*
 * OtherSide OS - Camera (CAMERA.BIN)
 *
 * Real webcam capture in a 16-bit real-mode OS.
 *
 * The 8086-style BIOS world has no USB video driver, so the host does the
 * capturing: hostlink/hostlink.py reads the webcam with ffmpeg, scales and
 * dithers each frame to 320x200 RGB332 and writes it into a shared-memory
 * file. QEMU maps that file into the guest as an ivshmem PCI device. We
 * find the device by scanning PCI config space, then pull each 64000-byte
 * frame from its BAR (above 1 MB) straight into our back buffer with the
 * BIOS block-move service (int 15h, AH=87h). ~20 fps of live video.
 *
 * Filters are pure palette tricks, so they cost nothing per pixel.
 * Snapshots are kept in RAM (3 slots) and can be saved to the host as PNG.
 *
 * Memory: 3000 back buffer, 4000 freeze frame, 6000/7000/8000 snapshots.
 */

#include "gui16.h"

GUI_APP(camera_main)

/* palette indices the host never puts in a frame: reserved for our UI */
#define UI_WHITE  0x01
#define UI_BAR    0x02
#define UI_ACCENT 0x05
#define UI_GRAY   0x06

#define SEG_FREEZE 0x4000
#define NSHOTS 3
static const u16 shot_seg[NSHOTS] = { 0x6000, 0x7000, 0x8000 };
static u8 shot_filter[NSHOTS];
static int nshots, shot_next;

enum { F_NORMAL, F_GRAY, F_SEPIA, F_NEGATIVE, F_THERMAL, F_NIGHT, F_POP, F_BLUEPRINT, F_COUNT };
static const char *const filter_name[F_COUNT] = {
    "Normal", "Mono", "Sepia", "Negative", "Thermal", "Night", "Pop art", "Blueprint"
};

static u8 pal[768];

static int clamp63(int v) { return v < 0 ? 0 : v > 63 ? 63 : v; }

static void build_palette(int f)
{
    int i;
    for (i = 0; i < 256; i++) {
        int r = ((i >> 5) & 7) * 63 / 7, g = ((i >> 2) & 7) * 63 / 7, b = (i & 3) * 63 / 3;
        int y = (r * 77 + g * 150 + b * 29) >> 8;
        switch (f) {
        case F_GRAY:      r = g = b = y; break;
        case F_SEPIA:     r = clamp63(y + 14); g = clamp63(y + 4); b = clamp63(y - 10); break;
        case F_NEGATIVE:  r = 63 - r; g = 63 - g; b = 63 - b; break;
        case F_THERMAL:
            if (y < 16)      { r = 0;            g = 0;            b = 16 + y * 2; }
            else if (y < 32) { r = (y - 16) * 4; g = 0;            b = 48 - (y - 16) * 3; }
            else if (y < 48) { r = 63;           g = (y - 32) * 4; b = 0; }
            else             { r = 63;           g = 63;           b = (y - 48) * 4; }
            break;
        case F_NIGHT:     r = y / 5; g = clamp63(y * 5 / 4 + 4); b = y / 5; break;
        case F_POP:
            r = r > 31 ? 63 : 0; g = g > 31 ? 63 : 0; b = b > 31 ? 63 : 0;
            if (y < 12) r = g = b = 0;
            break;
        case F_BLUEPRINT: r = y / 3; g = clamp63(y / 2 + 8); b = clamp63(y + 24); break;
        }
        pal[i * 3] = (u8)r; pal[i * 3 + 1] = (u8)g; pal[i * 3 + 2] = (u8)b;
    }
    /* fixed UI colours */
    pal[UI_WHITE * 3] = 63; pal[UI_WHITE * 3 + 1] = 63; pal[UI_WHITE * 3 + 2] = 63;
    pal[UI_BAR * 3] = 4;    pal[UI_BAR * 3 + 1] = 4;    pal[UI_BAR * 3 + 2] = 6;
    pal[UI_ACCENT * 3] = 63; pal[UI_ACCENT * 3 + 1] = 12; pal[UI_ACCENT * 3 + 2] = 12;
    pal[UI_GRAY * 3] = 34;  pal[UI_GRAY * 3 + 1] = 34;  pal[UI_GRAY * 3 + 2] = 38;
}

static void apply_palette(int f)
{
    int i;
    build_palette(f);
    outb(0x3C8, 0);
    for (i = 0; i < 768; i++) outb(0x3C9, pal[i]);
    cur_white = UI_WHITE;
    cur_black = UI_BAR;
}

static void click_sound(void)
{
    int f;
    for (f = 2400; f > 600; f -= 300) { gmu_speaker_tone((u16)f); vsync(); }
    gmu_speaker_off();
}

static void beep(u16 hz, int frames)
{
    gmu_speaker_tone(hz);
    while (frames--) vsync();
    gmu_speaker_off();
}

/* ------------------------------------------------------------------ */

static void ui_button(int x, int y, int w, const char *label, int active)
{
    int on = hit(x, y, w, 14);
    fill(x, y, w, 14, active ? UI_ACCENT : on ? UI_GRAY : UI_BAR);
    frame(x, y, w, 14, UI_GRAY);
    text(x + (w - str_len(label) * 8) / 2, y + 3, label, UI_WHITE);
}

static void shutter_button(int on)
{
    disc(160, 186, 11, UI_WHITE);
    disc(160, 186, 8, on ? UI_ACCENT : UI_BAR);
    disc(160, 186, 6, UI_ACCENT);
}

static void centre_box(const char *a, const char *b)
{
    fill(40, 76, 240, 44, UI_BAR);
    frame(40, 76, 240, 44, UI_GRAY);
    text_center(86, a, UI_WHITE, 1);
    text_center(102, b, UI_GRAY, 1);
}

static void gallery(void)
{
    int k = nshots - 1, dirty = 1, moved;
    char buf[24];
    if (!nshots) return;
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved);
        if (ch == 27 || ch == 'g' || ch == 'G' || (click && hit(W - 14, 0, 14, 12))) break;
        if (scan == GMU_SCAN_LEFT || (click && hit(0, 60, 40, 80))) { k = (k + nshots - 1) % nshots; dirty = 1; }
        if (scan == GMU_SCAN_RIGHT || (click && hit(W - 40, 60, 40, 80))) { k = (k + 1) % nshots; dirty = 1; }
        if (ch == 's' || ch == 'S' || (click && hit(W - 90, 186, 84, 14))) {
            int t;
            fill(W / 2 - 60, 90, 120, 20, UI_BAR);
            text_center(96, "Saving...", UI_WHITE, 1);
            blit();
            apply_palette(shot_filter[k]);
            hl_save((u32)shot_seg[k] * 16, pal, 0);
            for (t = 0; t < 300 && !hl_save_done(); t++) vsync();
            beep(1500, 3);
            dirty = 1;
        }
        if (!dirty && !moved) continue;
        dirty = 0;
        apply_palette(shot_filter[k]);
        bios_move((u32)shot_seg[k] * 16, 0x30000, 64000);
        fill(0, 0, W, 12, UI_BAR);
        str_cpy(buf, "Photo ");
        buf[6] = (char)('1' + k); buf[7] = '/'; buf[8] = (char)('0' + nshots); buf[9] = 0;
        text(4, 2, buf, UI_WHITE);
        text(90, 2, filter_name[shot_filter[k]], UI_GRAY);
        draw_char(W - 11, 2, 'x', UI_WHITE, 1);
        fill(0, 186, W, 14, UI_BAR);
        text(4, 189, "<- ->  browse", UI_GRAY);
        if (hl_base) ui_button(W - 90, 186, 84, "Save PC", 0);
        else text(W - 110, 189, "no host link", UI_GRAY);
        if (hl_base && hl_u32(0x54)) {
            fill(0, 12, W, 10, UI_BAR);
            text(4, 13, "Saved:", UI_ACCENT);
            text(56, 13, (const char *)hl_hdr + 0x60, UI_WHITE);
        }
        present();
    }
    flush_keys();
}

/* ------------------------------------------------------------------ */

u16 camera_main(void)
{
    int filter = F_NORMAL, mirror = 1, frozen = 0, moved, timer = 0, flash = 0, ui = 1;
    u32 last_seq = 0, beat_prev = 0;
    u16 t_beat = 0, t_sec, t_timer = 0, want = 0;
    int fps = 0, frames = 0, bridge_alive = 1, have_frame = 0;
    char buf[40];

    gui_begin();
    apply_palette(filter);
    hostlink_find();
    t_sec = t_beat = ticks();

    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key;
        int click = poll_click(&moved);
        int snap = 0;
        u32 status = 0;

        if (ch >= 'a' && ch <= 'z') ch = (u8)(ch - 32);
        if (ch == 27 || ch == 'Q' || (click && hit(W - 14, 0, 14, 12))) break;

        /* toolbar */
        if (ch == 'F' || (click && hit(4, 179, 76, 14))) { filter = (filter + 1) % F_COUNT; apply_palette(filter); }
        if (ch == 'M' || (click && hit(84, 179, 52, 14))) mirror = !mirror;
        if (ch == ' ' || ch == 13 || (click && hit(148, 174, 24, 24))) snap = 1;
        if (ch == 'P' || (click && hit(184, 179, 52, 14))) {
            frozen = !frozen;
            if (frozen) bios_move(0x30000, (u32)SEG_FREEZE * 16, 64000);
        }
        if (ch == 'T' || (click && hit(240, 179, 36, 14))) { timer = 3; t_timer = ticks(); }
        if (ch == 'G' || (click && hit(280, 179, 36, 14))) {
            gallery();
            apply_palette(filter);
        }
        if (ch == 'H') ui = !ui;

        /* self-timer countdown */
        if (timer && (u16)(ticks() - t_timer) >= 18) {
            t_timer = ticks();
            if (--timer == 0) snap = 1; else beep(880, 2);
        }

        /* talk to the host */
        if (hl_base) {
            hl_guest[0] = ++want;
            hl_guest[2] = (u32)mirror;
            hl_push();
            hl_read_hdr();
            status = hl_u32(0x10);
            if ((u16)(ticks() - t_beat) >= 18) {           /* ~1 s */
                bridge_alive = hl_u32(0x14) != beat_prev;
                beat_prev = hl_u32(0x14);
                t_beat = ticks();
            }
        }

        /* picture */
        if (frozen) {
            bios_move((u32)SEG_FREEZE * 16, 0x30000, 64000);
        } else if (hl_base && status == 1 && bridge_alive) {
            u32 seq = hl_u32(0x08);
            if (seq != last_seq || !have_frame) {
                bios_move(hl_base + HL_FRAME, 0x30000, 64000);
                if (seq != last_seq) frames++;
                last_seq = seq;
                have_frame = 1;
            } else {
                vsync();
                if (!moved && !click && !key && !timer) continue;
                bios_move(hl_base + HL_FRAME, 0x30000, 64000);
            }
        } else {
            have_frame = 0;
            fill(0, 0, W, H, UI_BAR);
            for (frames = 0; frames < 9; frames++)          /* lens graphic */
                ring(160, 70, 10 + frames * 3, frames & 1 ? UI_GRAY : UI_BAR);
            disc(160, 70, 9, UI_ACCENT);
            frames = 0;
            if (!hl_base)
                centre_box("No camera link", "start with ./run-otherside.sh");
            else if (!bridge_alive)
                centre_box("Host bridge stopped", "hostlink.py is not running");
            else if (status == 2)
                centre_box("Camera unavailable", (const char *)hl_hdr + 0x20);
            else
                centre_box("Starting camera...", "waiting for the first frame");
            vsync(); vsync();
        }

        if ((u16)(ticks() - t_sec) >= 18) { fps = frames; frames = 0; t_sec = ticks(); }

        if (snap && (have_frame || frozen)) {
            u16 seg = shot_seg[shot_next];
            bios_move(0x30000, (u32)seg * 16, 64000);
            shot_filter[shot_next] = (u8)filter;
            shot_next = (shot_next + 1) % NSHOTS;
            if (nshots < NSHOTS) nshots++;
            flash = 3;
            click_sound();
        }

        /* overlays */
        if (flash) { flash--; fill(0, 0, W, H, UI_WHITE); }
        if (ui) {
            fill(0, 0, W, 12, UI_BAR);
            disc(7, 5, 3, frozen ? UI_GRAY : UI_ACCENT);
            text(14, 2, frozen ? "PAUSED" : "LIVE", UI_WHITE);
            if (have_frame && !frozen) {
                utoa((u32)fps, buf);
                str_cat(buf, " fps");
                text(70, 2, buf, UI_GRAY);
            }
            text(140, 2, filter_name[filter], UI_ACCENT);
            if (mirror) text(222, 2, "mirror", UI_GRAY);
            draw_char(W - 11, 2, 'x', UI_WHITE, 1);

            fill(0, 176, W, 24, UI_BAR);
            ui_button(4, 179, 76, "Filter", 0);
            ui_button(84, 179, 52, "Flip", mirror);
            shutter_button(hit(148, 174, 24, 24));
            ui_button(184, 179, 52, frozen ? "Play" : "Pause", frozen);
            ui_button(240, 179, 36, "3s", timer != 0);
            ui_button(280, 179, 36, "Pic", 0);
            if (nshots) {                                  /* photo counter */
                disc(312, 178, 5, UI_ACCENT);
                draw_char(309, 175, (char)('0' + nshots), UI_WHITE, 1);
            }
        }
        if (timer) {
            buf[0] = (char)('0' + timer); buf[1] = 0;
            text_big(160 - 16, 70, buf, UI_WHITE, 4);
        }
        present();
    }

    if (hl_base) { hl_guest[0] = 0; hl_push(); }
    gui_end();
    return 0;
}

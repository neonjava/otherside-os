/*
 * OtherSide OS - Tool Pack (TOOLS.BIN)
 *
 *   System Monitor - CPU (CPUID), memory, BIOS, PCI devices, live CPU meter
 *   Piano          - 2-octave keyboard on the PC speaker, record + playback
 *   Fractal        - Mandelbrot explorer, click to zoom, colour cycling
 *   Stopwatch      - stopwatch with laps + countdown timer with alarm
 *   Visuals        - plasma, fire, starfield and code-rain demos
 *   Hex Viewer     - inspect the bytes of any file on the disk
 *
 * TOOLS.BIN [SYSMON|PIANO|FRACTAL|WATCH|VISUALS|HEX] opens one directly.
 */

#include "gui16.h"

GUI_APP(tools_main)

static char nbuf[40];

static void tone(u16 hz, u32 us) { gmu_speaker_tone(hz); sleep_us(us); gmu_speaker_off(); }

static void title_bar(const char *t, u8 c)
{
    fill(0, 0, W, 12, RGB(1, 1, 1));
    text(4, 2, t, c);
    draw_char(W - 11, 2, 'x', C_WHITE, 1);
}

static int want_exit(u16 key, int click) { return (u8)key == 27 || (click && hit(W - 14, 0, 14, 12)); }

/* integer sine, 256 steps per turn, result -127..127 */
static signed char sintab[256];
static void sin_init(void)
{
    int i;
    for (i = 0; i < 128; i++) {
        long d = (long)i * 180 / 128;
        long v = 4 * d * (180 - d) * 127 / (40500 - d * (180 - d));
        sintab[i] = (signed char)v;
        sintab[i + 128] = (signed char)-v;
    }
}

/* ================================================================== */
/* System monitor                                                     */
/* ================================================================== */

static void cpuid(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d)
{
    u32 aa = leaf, bb, cc = 0, dd;
    __asm__ volatile ("cpuid" : "+a"(aa), "=b"(bb), "+c"(cc), "=d"(dd));
    *a = aa; *b = bb; *c = cc; *d = dd;
}

static const char *pci_class(u8 cls, u8 sub)
{
    switch (cls) {
    case 1: return sub == 1 ? "IDE controller" : "Storage";
    case 2: return "Network";
    case 3: return "Display (VGA)";
    case 4: return sub == 1 ? "Audio" : "Multimedia";
    case 5: return "RAM / shared mem";
    case 6: return sub == 0 ? "Host bridge" : sub == 1 ? "ISA bridge" : sub == 0x80 ? "Bridge (ACPI)" : "Bridge";
    case 0xC: return "Serial bus";
    }
    return "Device";
}

static u32 cpu_loop_rate(void)
{
    /* count loop iterations in one timer tick: a rough speed meter */
    u16 t = ticks();
    u32 n = 0;
    while (ticks() == t) { }
    t = ticks();
    while (ticks() == t) n++;
    return n;
}

static void tool_sysmon(void)
{
    char vendor[13], brand[49];
    u32 b, c, d, maxl, feat = 0, sig = 0, maxe;
    u16 conv = 0, ext1 = 0, ext2 = 0, equip;
    char bios_date[9];
    u8 hist[100];
    int moved, k, tab = 0, nh = 0;
    u32 peak = 1;

    cpuid(0, &maxl, &b, &c, &d);
    memcpy(vendor, &b, 4); memcpy(vendor + 4, &d, 4); memcpy(vendor + 8, &c, 4); vendor[12] = 0;
    if (maxl >= 1) cpuid(1, &sig, &b, &c, &feat);
    cpuid(0x80000000u, &maxe, &b, &c, &d);
    brand[0] = 0;
    if (maxe >= 0x80000004u) {
        u32 *p = (u32 *)brand;
        for (k = 0; k < 3; k++) cpuid(0x80000002u + k, &p[k * 4], &p[k * 4 + 1], &p[k * 4 + 2], &p[k * 4 + 3]);
        brand[48] = 0;
    }
    { char *s = brand; while (*s == ' ') s++; if (s != brand) str_cpy(brand, s); }
    if (!brand[0]) str_cpy(brand, "(no brand string)");
    if (str_len(brand) > 37) brand[37] = 0;

    __asm__ volatile ("int $0x12" : "=a"(conv) : : "memory");
    {
        u16 ax = 0xE801, bx = 0, cx = 0, dx = 0;
        __asm__ volatile ("int $0x15" : "+a"(ax), "+b"(bx), "+c"(cx), "+d"(dx) : : "memory", "cc");
        ext1 = cx ? cx : ax; ext2 = dx ? dx : bx;
    }
    __asm__ volatile ("int $0x11" : "=a"(equip) : : "memory");
    for (k = 0; k < 8; k++) bios_date[k] = (char)peekb(0xF000, (u16)(0xFFF5 + k));
    bios_date[8] = 0;
    memset(hist, 0, sizeof hist);

    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        int click = poll_click(&moved), y;
        u32 rate;
        if (want_exit(key, click)) return;
        if ((u8)key == 9 || (click && hit(4, 14, 80, 12))) tab = 0;
        if ((u8)key == 9 && tab == 0 && !click) tab = 1;
        if (click && hit(88, 14, 80, 12)) tab = 1;

        rate = cpu_loop_rate();
        if (rate > peak) peak = rate;
        if (nh < 100) hist[nh++] = (u8)(rate * 40 / peak);
        else { memcpy(hist, hist + 1, 99); hist[99] = (u8)(rate * 40 / peak); }

        fill(0, 0, W, H, RGB(0, 1, 1));
        title_bar("SYSTEM MONITOR", RGB(2, 7, 3));
        fill(4, 14, 80, 12, tab == 0 ? RGB(0, 4, 2) : RGB(1, 1, 1));
        text(12, 16, "Overview", C_WHITE);
        fill(88, 14, 80, 12, tab == 1 ? RGB(0, 4, 2) : RGB(1, 1, 1));
        text(92, 16, "PCI bus", C_WHITE);
        text(180, 16, "Tab: switch", RGB(3, 4, 4));

        if (tab == 0) {
            y = 32;
            text(6, y, "CPU", RGB(2, 7, 3)); text(54, y, vendor, C_WHITE); y += 10;
            text(6, y, brand, RGB(6, 6, 6)); y += 10;
            str_cpy(nbuf, "family "); utoa((sig >> 8) & 15, nbuf + 7);
            str_cat(nbuf, " model "); utoa((sig >> 4) & 15, nbuf + str_len(nbuf));
            text(6, y, nbuf, RGB(5, 5, 5)); y += 10;
            nbuf[0] = 0;
            if (feat & 1) str_cat(nbuf, "FPU ");
            if (feat & (1u << 4)) str_cat(nbuf, "TSC ");
            if (feat & (1u << 23)) str_cat(nbuf, "MMX ");
            if (feat & (1u << 25)) str_cat(nbuf, "SSE ");
            if (feat & (1u << 26)) str_cat(nbuf, "SSE2 ");
            if (feat & (1u << 9)) str_cat(nbuf, "APIC");
            text(6, y, nbuf, RGB(4, 6, 6)); y += 14;

            text(6, y, "RAM", RGB(2, 7, 3));
            utoa(conv, nbuf); str_cat(nbuf, " KB base + ");
            utoa((u32)ext1 + (u32)ext2 * 64, nbuf + str_len(nbuf)); str_cat(nbuf, " KB ext");
            text(54, y, nbuf, C_WHITE); y += 10;
            {
                u32 tot = conv + (u32)ext1 + (u32)ext2 * 64 + 384;
                fill(54, y, 200, 6, RGB(1, 2, 2));
                fill(54, y, (int)(640u * 200u / tot), 6, RGB(2, 7, 3));
                y += 12;
            }
            text(6, y, "BIOS", RGB(2, 7, 3)); text(54, y, bios_date, C_WHITE);
            text(130, y, "floppies:", RGB(5, 5, 5));
            draw_char(206, y, (char)('1' + ((equip >> 6) & 3)), C_WHITE, 1); y += 10;
            {
                u32 t = (u32)peekw(0x40, 0x6C) | ((u32)peekw(0x40, 0x6E) << 16);
                u32 s = t * 10 / 182;
                text(6, y, "Time", RGB(2, 7, 3));
                utoa(s / 3600, nbuf); str_cat(nbuf, "h ");
                utoa(s / 60 % 60, nbuf + str_len(nbuf)); str_cat(nbuf, "m ");
                utoa(s % 60, nbuf + str_len(nbuf)); str_cat(nbuf, "s since midnight");
                text(54, y, nbuf, C_WHITE); y += 14;
            }
            text(6, y, "CPU speed meter (loops/tick)", RGB(2, 7, 3));
            y += 10;
            fill(6, y, 204, 44, C_BLACK);
            for (k = 0; k < nh; k++) fill(8 + k * 2, y + 42 - hist[k], 2, hist[k], RGB(2, 7, 3));
            utoa(rate, nbuf); text(216, y + 10, nbuf, C_WHITE);
            text(216, y + 22, "loops", RGB(4, 4, 4));
        } else {
            u8 bus = 0, dev;
            y = 32;
            text(6, y, "BB:DD  VEND:DEVI  TYPE", RGB(2, 7, 3)); y += 12;
            for (dev = 0; dev < 32 && y < 190; dev++) {
                u32 id = pci_read(bus, dev, 0, 0), cl;
                if ((id & 0xFFFF) == 0xFFFF) continue;
                cl = pci_read(bus, dev, 0, 8);
                hex_str(bus, 2, nbuf); nbuf[2] = ':'; hex_str(dev, 2, nbuf + 3);
                text(6, y, nbuf, C_WHITE);
                hex_str(id & 0xFFFF, 4, nbuf); nbuf[4] = ':'; hex_str(id >> 16, 4, nbuf + 5);
                text(54, y, nbuf, RGB(6, 6, 3));
                text(142, y, (id == 0x11101AF4u) ? "Host link (camera)" : pci_class((u8)(cl >> 24), (u8)(cl >> 16)),
                     RGB(5, 6, 6));
                y += 11;
            }
        }
        present();
    }
}

/* ================================================================== */
/* Piano                                                              */
/* ================================================================== */

/* C4..B5 */
static const u16 note_hz[24] = {
    262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494,
    523, 554, 587, 622, 659, 698, 740, 784, 831, 880, 932, 988
};
static const u8 white_semi[7] = { 0, 2, 4, 5, 7, 9, 11 };
static const char white_keys[16] = "asdfghjkl;'zxcv";   /* 14 used */
static const char black_keys[10] = "wetyuop[]";         /* per gap */

#define PX0 20
#define PY0 60
#define WKW 20
#define WKH 100

static u8 rec_note[256];
static u16 rec_time[256];
static int rec_n;

static int black_at(int i) { int s = i % 7; return s != 2 && s != 6; }  /* black key after white i */

static void tool_piano(void)
{
    int moved, held = -1, octave = 0, recording = 0, playing = 0, pi = 0;
    u16 t_off = 0, rec_t0 = 0, play_t0 = 0;
    static const u8 demo[] = { 4,4,5,7,7,5,4,2,0,0,2,4,4,2,2, 4,4,5,7,7,5,4,2,0,0,2,4,2,0,0 };
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key;
        int click = poll_click(&moved), semi = -1, i;
        if (want_exit(key, click)) break;
        if (ch >= 'A' && ch <= 'Z') ch = (u8)(ch + 32);
        for (i = 0; i < 14; i++) if (ch == (u8)white_keys[i]) semi = (i / 7) * 12 + white_semi[i % 7];
        for (i = 0; i < 9; i++) {
            /* black key i sits after the i-th white key that has one */
            int w = 0, cnt = -1;
            for (w = 0; w < 13; w++) if (black_at(w) && ++cnt == i) break;
            if (ch == (u8)black_keys[i]) semi = (w / 7) * 12 + white_semi[w % 7] + 1;
        }
        if (ch == '-' && octave > -1) octave--;
        if ((ch == '=' || ch == '+') && octave < 1) octave++;
        if (ch == '1' || (click && hit(6, 176, 60, 14))) {
            recording = !recording; playing = 0;
            if (recording) { rec_n = 0; rec_t0 = ticks(); }
        }
        if ((ch == '2' || (click && hit(72, 176, 60, 14))) && rec_n) { playing = 1; recording = 0; pi = 0; play_t0 = ticks(); }
        if (ch == '3' || (click && hit(138, 176, 60, 14))) {
            rec_n = 0;
            for (i = 0; i < (int)sizeof demo; i++) { rec_note[rec_n] = (u8)(demo[i] + 12); rec_time[rec_n++] = (u16)(i * 5 + (i >= 15 ? 5 : 0)); }
            playing = 1; recording = 0; pi = 0; play_t0 = ticks();
        }
        if (click) {                                       /* mouse on keys */
            for (i = 0; i < 13 && semi < 0; i++)
                if (black_at(i) && hit(PX0 + i * WKW + WKW - 6, PY0, 12, 60))
                    semi = (i / 7) * 12 + white_semi[i % 7] + 1;
            for (i = 0; i < 14 && semi < 0; i++)
                if (hit(PX0 + i * WKW, PY0, WKW, WKH)) semi = (i / 7) * 12 + white_semi[i % 7];
        }
        if (playing && pi < rec_n && (u16)(ticks() - play_t0) >= rec_time[pi]) semi = rec_note[pi++] + 100;
        if (playing && pi >= rec_n && (u16)(ticks() - t_off) > 4) playing = 0;

        if (semi >= 0) {
            int s = semi >= 100 ? semi - 100 : semi;
            u16 hz = note_hz[s];
            if (semi < 100) {
                if (octave < 0) hz /= 2;
                if (octave > 0) hz *= 2;
                if (recording && rec_n < 256) { rec_note[rec_n] = (u8)s; rec_time[rec_n++] = (u16)(ticks() - rec_t0); }
            }
            gmu_speaker_tone(hz);
            held = s;
            t_off = ticks();
        }
        if (held >= 0 && (u16)(ticks() - t_off) >= 4) { gmu_speaker_off(); held = -1; }

        fill(0, 0, W, H, RGB(1, 0, 1));
        title_bar("PIANO", RGB(7, 5, 2));
        text(8, 20, "Keys A S D F G H J K L ; ' Z X C", RGB(5, 4, 5));
        text(8, 32, "Sharps W E T Y U O P [ ]", RGB(5, 4, 5));
        text(8, 44, "Octave", RGB(5, 4, 5));
        itoa_s(octave + 4, nbuf); text(64, 44, nbuf, C_WHITE);
        text(84, 44, "(- / +)", RGB(3, 2, 3));
        fill(PX0 - 4, PY0 - 4, 14 * WKW + 8, WKH + 8, RGB(2, 1, 0));
        for (i = 0; i < 14; i++) {
            int s = (i / 7) * 12 + white_semi[i % 7];
            fill(PX0 + i * WKW, PY0, WKW - 1, WKH, s == held ? RGB(7, 5, 2) : RGB(7, 7, 3));
            hline(PX0 + i * WKW, PY0 + WKH - 4, WKW - 1, RGB(5, 5, 2));
            draw_char(PX0 + i * WKW + 6, PY0 + WKH - 14, white_keys[i] >= 'a' ? (char)(white_keys[i] - 32) : white_keys[i],
                      RGB(3, 3, 3), 1);
        }
        for (i = 0; i < 13; i++)
            if (black_at(i)) {
                int s = (i / 7) * 12 + white_semi[i % 7] + 1;
                fill(PX0 + i * WKW + WKW - 6, PY0, 12, 60, s == held ? RGB(7, 3, 0) : RGB(0, 0, 0));
                hline(PX0 + i * WKW + WKW - 5, PY0 + 56, 10, RGB(2, 2, 2));
            }
        button(6, 176, 60, 14, recording ? "Stop" : "Rec", recording ? RGB(6, 0, 0) : RGB(2, 1, 2), C_WHITE);
        button(72, 176, 60, 14, "Play", playing ? RGB(0, 4, 1) : RGB(2, 1, 2), C_WHITE);
        button(138, 176, 60, 14, "Demo", RGB(2, 1, 2), C_WHITE);
        if (recording) { disc(212, 183, 3, RGB(7, 0, 0)); text(220, 179, "recording", RGB(7, 3, 3)); }
        else { utoa((u32)rec_n, nbuf); str_cat(nbuf, " notes"); text(212, 179, nbuf, RGB(5, 4, 5)); }
        present();
        vsync();
    }
    gmu_speaker_off();
}

/* ================================================================== */
/* Fractal                                                            */
/* ================================================================== */

#define FQ 13                         /* fixed point Q13 */
#define FMAXIT 96

static void fractal_palette(int shift)
{
    int i;
    outb(0x3C8, 0);
    outb(0x3C9, 0); outb(0x3C9, 0); outb(0x3C9, 0);
    for (i = 1; i < 255; i++) {
        int k = (i * 4 + shift) & 255;
        outb(0x3C9, (u8)((sintab[k] + 128) >> 2));
        outb(0x3C9, (u8)((sintab[(k + 85) & 255] + 128) >> 2));
        outb(0x3C9, (u8)((sintab[(k + 170) & 255] + 128) >> 2));
    }
    outb(0x3C9, 63); outb(0x3C9, 63); outb(0x3C9, 63);
    cur_white = 255; cur_black = 0;
}

static void tool_fractal(void)
{
    long cx = -(1L << FQ) / 2, cy = 0, span = 3L << FQ;    /* centre, width */
    int row = 12, shift = 0, cycle = 1, zoom = 0;
    u8 lastb = 0;
    fractal_palette(0);
    fill(0, 0, W, H, 0);
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click, rclick, redraw = 0;
        mouse_poll();
        click = (mbtn & 1) && !(lastb & 1);
        rclick = (mbtn & 2) && !(lastb & 2);
        lastb = mbtn;
        if (want_exit(key, click)) break;
        if (click && my >= 12) { cx += (long)(mx - 160) * span / 320; cy += (long)(my - 106) * span / 320; if (span > 64) { span /= 2; zoom++; } redraw = 1; }
        if (rclick || ch == '-') { if (span < (8L << FQ)) { span *= 2; zoom--; } redraw = 1; }
        if ((ch == '+' || ch == '=') && span > 64) { span /= 2; zoom++; redraw = 1; }
        if (scan == GMU_SCAN_LEFT) { cx -= span / 4; redraw = 1; }
        if (scan == GMU_SCAN_RIGHT) { cx += span / 4; redraw = 1; }
        if (scan == GMU_SCAN_UP) { cy -= span / 4; redraw = 1; }
        if (scan == GMU_SCAN_DOWN) { cy += span / 4; redraw = 1; }
        if (ch == 'c' || ch == 'C') cycle = !cycle;
        if (ch == 'r' || ch == 'R') { cx = -(1L << FQ) / 2; cy = 0; span = 3L << FQ; zoom = 0; redraw = 1; }
        if (redraw) row = 12;

        /* render a few rows per frame */
        {
            int n;
            for (n = 0; n < 6 && row < H; n++, row++) {
                int x;
                long ci = cy + (long)(row - 106) * span / 320;
                for (x = 0; x < W; x++) {
                    long cr = cx + (long)(x - 160) * span / 320;
                    long zr = 0, zi = 0, zr2 = 0, zi2 = 0;
                    int it = 0;
                    while (it < FMAXIT && zr2 + zi2 < (4L << FQ)) {
                        zi = ((zr * zi) >> (FQ - 1)) + ci;
                        zr = zr2 - zi2 + cr;
                        zr2 = (zr * zr) >> FQ;
                        zi2 = (zi * zi) >> FQ;
                        it++;
                    }
                    pset(x, row, (u8)(it >= FMAXIT ? 0 : 1 + (it * 5) % 253));
                }
            }
        }
        if (cycle) { shift = (shift + 2) & 255; fractal_palette(shift); }
        fill(0, 0, W, 12, 0);
        text(4, 2, "FRACTAL", 255);
        text(70, 2, "zoom", 255);
        itoa_s(zoom, nbuf); text(108, 2, nbuf, 255);
        text(140, 2, "L-in R-out C R", 255);
        draw_char(W - 11, 2, 'x', 255, 1);
        present();
        if (row >= H) vsync();
    }
    rgb332_palette();
}

/* ================================================================== */
/* Stopwatch / timer                                                  */
/* ================================================================== */

static void big_time(u32 tenths, int y, u8 c)
{
    u32 s = tenths / 10;
    nbuf[0] = (char)('0' + s / 600 % 10); nbuf[1] = (char)('0' + s / 60 % 10); nbuf[2] = ':';
    nbuf[3] = (char)('0' + s % 60 / 10); nbuf[4] = (char)('0' + s % 10); nbuf[5] = '.';
    nbuf[6] = (char)('0' + tenths % 10); nbuf[7] = 0;
    text_center(y + 3, nbuf, C_BLACK, 4);
    text_center(y, nbuf, c, 4);
}

static void tool_watch(void)
{
    int moved, mode = 0, running = 0, nlaps = 0, ringing = 0, i;
    u32 acc = 0, laps[6], set = 300;              /* tenths */
    u16 t0 = 0;
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key;
        int click = poll_click(&moved);
        u32 now = acc;
        if (want_exit(key, click)) break;
        if (ch >= 'a' && ch <= 'z') ch = (u8)(ch - 32);
        if (running) now = acc + (u32)(u16)(ticks() - t0) * 100 / 182;
        if (ch == 9 || (click && hit(60, 16, 96, 14)) || (click && hit(164, 16, 96, 14))) {
            int m = (click && hit(164, 16, 96, 14)) || (ch == 9 && mode == 0) ? 1 : 0;
            if (m != mode) { mode = m; running = 0; acc = 0; nlaps = 0; ringing = 0; }
        }
        if (ch == ' ' || (click && hit(40, 150, 76, 18))) {
            if (running) { acc = now; running = 0; } else { t0 = ticks(); running = 1; ringing = 0; }
        }
        if (ch == 'L' || (click && hit(122, 150, 76, 18))) {
            if (mode == 0 && running && nlaps < 6) laps[nlaps++] = now;
            if (mode == 1 && !running) set = set >= 3600 ? 300 : set + 300;
        }
        if (ch == 'R' || (click && hit(204, 150, 76, 18))) { running = 0; acc = 0; nlaps = 0; ringing = 0; now = 0; }
        if (mode == 1 && running && now >= set) { running = 0; acc = set; ringing = 40; now = set; }

        fill(0, 0, W, H, RGB(0, 1, 2));
        title_bar("STOPWATCH", RGB(3, 6, 7));
        fill(60, 16, 96, 14, mode == 0 ? RGB(0, 3, 3) : RGB(1, 1, 1));
        text(68, 19, "Stopwatch", C_WHITE);
        fill(164, 16, 96, 14, mode == 1 ? RGB(0, 3, 3) : RGB(1, 1, 1));
        text(188, 19, "Timer", C_WHITE);
        if (mode == 0) {
            big_time(now, 50, C_WHITE);
            for (i = 0; i < nlaps; i++) {
                str_cpy(nbuf, "Lap "); nbuf[4] = (char)('1' + i); nbuf[5] = 0;
                text(40 + (i % 3) * 84, 96 + (i / 3) * 12, nbuf, RGB(3, 6, 7));
                {
                    u32 s = laps[i] / 10;
                    char b2[10];
                    b2[0] = (char)('0' + s / 60 % 10); b2[1] = ':'; b2[2] = (char)('0' + s % 60 / 10);
                    b2[3] = (char)('0' + s % 10); b2[4] = '.'; b2[5] = (char)('0' + laps[i] % 10); b2[6] = 0;
                    text(80 + (i % 3) * 84, 96 + (i / 3) * 12, b2, C_WHITE);
                }
            }
        } else {
            u32 left = set > now ? set - now : 0;
            big_time(left, 50, ringing && (ringing & 2) ? RGB(7, 1, 1) : C_WHITE);
            fill(40, 100, 240, 8, RGB(1, 1, 1));
            fill(40, 100, (int)(240 * (set - left) / set), 8, RGB(3, 6, 7));
            text_center(116, ringing ? "TIME'S UP!" : running ? "counting down" : "L: +30 s", RGB(4, 5, 6), 1);
            if (ringing) { ringing--; gmu_speaker_tone((ringing & 4) ? 1760 : 1320); if (!ringing) gmu_speaker_off(); }
        }
        button(40, 150, 76, 18, running ? "Stop" : "Start", running ? RGB(5, 1, 0) : RGB(0, 4, 1), C_WHITE);
        button(122, 150, 76, 18, mode == 0 ? "Lap" : "+30s", RGB(1, 2, 3), C_WHITE);
        button(204, 150, 76, 18, "Reset", RGB(1, 2, 3), C_WHITE);
        text_center(180, "Space start/stop  L  R  Tab", RGB(2, 3, 4), 1);
        present();
        vsync(); vsync();
    }
    gmu_speaker_off();
}

/* ================================================================== */
/* Visuals                                                            */
/* ================================================================== */

#define SEG_FX 0x4000

static void vis_palette(int m)
{
    int i;
    outb(0x3C8, 0);
    for (i = 0; i < 256; i++) {
        int r, g, b;
        if (m == 0) { r = (sintab[i] + 128) >> 2; g = (sintab[(i + 64) & 255] + 128) >> 2; b = (sintab[(i * 2) & 255] + 128) >> 2; }
        else if (m == 1) { r = i < 64 ? i : 63; g = i < 64 ? 0 : i < 128 ? i - 64 : 63; b = i < 128 ? 0 : i < 192 ? i - 128 : 63; if (i < 32) r = i; }
        else if (m == 2) { r = g = b = i >> 2; }
        else { r = 0; g = i >> 2; b = i >> 4; if (i > 240) r = b = g; }
        outb(0x3C9, (u8)r); outb(0x3C9, (u8)g); outb(0x3C9, (u8)b);
    }
    cur_white = 255; cur_black = 0;
}

/* darken every pixel of the back buffer by amt (saturating at 0) */
static void fade_screen(u8 amt)
{
    __asm__ volatile ("xorl %%esi, %%esi\n\tmovl $64000, %%ecx\n"
                      "1:\tmovb %%fs:(%%esi), %%al\n\tsubb %%dl, %%al\n\tjnc 2f\n\txorb %%al, %%al\n"
                      "2:\tmovb %%al, %%fs:(%%esi)\n\tincl %%esi\n\tdecl %%ecx\n\tjnz 1b"
                      : : "d"(amt) : "eax", "ecx", "esi", "memory", "cc");
}

static void tool_visuals(void)
{
    static const char *const names[4] = { "Plasma", "Fire", "Stars", "Code rain" };
    int mode = 0, moved, t = 0, x, y, i;
    static int sx[120], sy[120], sz[120];
    static u8 drop_y[40], drop_s[40];
    vis_palette(0);
    for (i = 0; i < 120; i++) { sx[i] = (int)(rnd() % 640) - 320; sy[i] = (int)(rnd() % 400) - 200; sz[i] = 1 + rnd() % 255; }
    for (i = 0; i < 40; i++) { drop_y[i] = (u8)(rnd() % 25); drop_s[i] = (u8)(1 + rnd() % 3); }
    for (i = 0; i < 64000 / 2; i++) { pokeb(SEG_FX, (u16)(i * 2), 0); pokeb(SEG_FX, (u16)(i * 2 + 1), 0); }
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        int click = poll_click(&moved);
        if ((u8)key == 27 || (click && hit(W - 14, 0, 14, 12))) break;
        if ((u8)key == ' ' || (u8)key == 13 || (click && !hit(W - 14, 0, 14, 12))) {
            mode = (mode + 1) % 4; vis_palette(mode);
            fill(0, 0, W, H, 0);
            for (i = 0; i < 64000 / 2; i++) { pokeb(SEG_FX, (u16)(i * 2), 0); pokeb(SEG_FX, (u16)(i * 2 + 1), 0); }
        }
        t++;
        if (mode == 0) {                                     /* plasma, 2x2 pixels */
            for (y = 0; y < H; y += 2) {
                int a = sintab[(y + t * 2) & 255], c2 = sintab[(y * 2 - t) & 255];
                for (x = 0; x < W; x += 2) {
                    int v = sintab[(x + t * 3) & 255] + a + sintab[((x + y) / 2 + t) & 255] + c2;
                    u8 c = (u8)(v / 4 + t);
                    hline(x, y, 2, c); hline(x, y + 1, 2, c);
                }
            }
        } else if (mode == 1) {                               /* fire, 160x100 cells */
            for (x = 0; x < 160; x++) pokeb(SEG_FX, (u16)(99 * 160 + x), (u8)(rnd() & 1 ? 255 : 40));
            for (y = 0; y < 99; y++)
                for (x = 0; x < 160; x++) {
                    u16 b = (u16)((y + 1) * 160);
                    int s = peekb(SEG_FX, (u16)(b + x)) + peekb(SEG_FX, (u16)(b + (x + 159) % 160)) +
                            peekb(SEG_FX, (u16)(b + (x + 1) % 160)) + peekb(SEG_FX, (u16)(b + ((y + 2 < 100) ? 160 : 0) + x));
                    s = s * 31 / 128;
                    pokeb(SEG_FX, (u16)(y * 160 + x), (u8)(s > 0 ? s : 0));
                }
            for (y = 0; y < 100; y++)
                for (x = 0; x < 160; x++) {
                    u8 c = peekb(SEG_FX, (u16)(y * 160 + x));
                    pset(x * 2, y * 2, c); pset(x * 2 + 1, y * 2, c); pset(x * 2, y * 2 + 1, c); pset(x * 2 + 1, y * 2 + 1, c);
                }
        } else if (mode == 2) {                               /* starfield */
            fill(0, 0, W, H, 0);
            for (i = 0; i < 120; i++) {
                int px, py;
                sz[i] -= 3;
                if (sz[i] <= 1) { sx[i] = (int)(rnd() % 640) - 320; sy[i] = (int)(rnd() % 400) - 200; sz[i] = 255; }
                px = 160 + sx[i] * 64 / sz[i]; py = 100 + sy[i] * 64 / sz[i];
                if (px < 0 || px >= W || py < 0 || py >= H) { sz[i] = 0; continue; }
                {
                    u8 c = (u8)(255 - sz[i]);
                    pset(px, py, c);
                    if (sz[i] < 80) { pset(px + 1, py, c); pset(px, py + 1, c); pset(px + 1, py + 1, c); }
                }
            }
        } else {                                              /* code rain */
            fade_screen(10);
            for (i = 0; i < 40; i++) {
                if (t % drop_s[i]) continue;
                draw_char(i * 8, drop_y[i] * 8, (char)(33 + rnd() % 90), 255, 1);
                if (++drop_y[i] >= 25) { drop_y[i] = 0; drop_s[i] = (u8)(1 + rnd() % 3); }
            }
        }
        if ((u16)t % 200 < 60) {
            text(5, 5, names[mode], 0); text(4, 4, names[mode], 255);
            text(4, 188, "Space: next effect   Esc: exit", 255);
        }
        present();
        vsync();
    }
    rgb332_palette();
}

/* ================================================================== */
/* Hex viewer                                                         */
/* ================================================================== */

#define SEG_FILE 0x6000

static char fnames[64][13];
static u32 fsizes[64];

static int list_files(void)
{
    int i, n = 0, k;
    for (i = 0; i < 224 && n < 64; i++) {
        u16 e = (u16)(i * 32);
        u8 first = peekb(SEG_DISK, e);
        char *d = fnames[n];
        if (first == 0) break;
        if (first == 0xE5 || (peekb(SEG_DISK, (u16)(e + 11)) & 0x18)) continue;
        for (k = 0; k < 8 && peekb(SEG_DISK, (u16)(e + k)) != ' '; k++) *d++ = (char)peekb(SEG_DISK, (u16)(e + k));
        if (peekb(SEG_DISK, (u16)(e + 8)) != ' ') {
            *d++ = '.';
            for (k = 8; k < 11 && peekb(SEG_DISK, (u16)(e + k)) != ' '; k++) *d++ = (char)peekb(SEG_DISK, (u16)(e + k));
        }
        *d = 0;
        fsizes[n] = (u32)peekw(SEG_DISK, (u16)(e + 28)) | ((u32)peekw(SEG_DISK, (u16)(e + 30)) << 16);
        n++;
    }
    return n;
}

static void tool_hex(void)
{
    int n, sel = 0, top = 0, moved, view = 0, i;
    u16 size = 0, off = 0;
    if (!disk_ready && !disk_init()) {
        fill(0, 0, W, H, 0); text_center(96, "Disk read error", RGB(7, 2, 2), 1); present();
        flush_keys(); while (!gmu_check_key()) vsync();
        return;
    }
    n = list_files();
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved);
        if ((click && hit(W - 14, 0, 14, 12))) break;
        if (ch == 27) { if (view) { view = 0; continue; } break; }
        if (!view) {
            if (scan == GMU_SCAN_DOWN && sel < n - 1) sel++;
            if (scan == GMU_SCAN_UP && sel > 0) sel--;
            if (sel < top) top = sel;
            if (sel >= top + 16) top = sel - 15;
            for (i = 0; i < 16 && top + i < n; i++)
                if (click && hit(4, 26 + i * 10, 200, 10)) { if (sel == top + i) ch = 13; sel = top + i; }
            if (ch == 13 && n) {
                load_to(fnames[sel], SEG_FILE, 0);
                size = fsizes[sel] > 65024u ? 65024u : (u16)fsizes[sel];
                off = 0; view = 1;
            }
        } else {
            if (scan == GMU_SCAN_DOWN && off + 128 < size) off = (u16)(off + 8);
            if (scan == GMU_SCAN_UP && off >= 8) off = (u16)(off - 8);
            if ((scan == 0x51 || ch == ' ') && off + 128 < size) off = (u16)(off + 128);          /* PgDn */
            if (scan == 0x49) off = off >= 128 ? (u16)(off - 128) : 0;                             /* PgUp */
            if (click && my > 180) view = 0;
        }
        if (!key && !click && !moved) { vsync(); continue; }

        fill(0, 0, W, H, RGB(0, 0, 1));
        title_bar("HEX VIEWER", RGB(7, 7, 2));
        if (!view) {
            text(4, 15, "Pick a file (Enter / double-click)", RGB(4, 4, 5));
            for (i = 0; i < 16 && top + i < n; i++) {
                int y = 26 + i * 10, s = top + i == sel;
                if (s) fill(4, y - 1, 220, 10, RGB(1, 2, 4));
                text(8, y, fnames[top + i], s ? C_WHITE : RGB(5, 5, 6));
                utoa(fsizes[top + i], nbuf); text_right(220, y, nbuf, RGB(4, 5, 4));
            }
            utoa((u32)n, nbuf); str_cat(nbuf, " files");
            text(236, 26, nbuf, RGB(4, 4, 5));
        } else {
            int r, c2;
            text(100, 2, fnames[sel], C_WHITE);
            for (r = 0; r < 16; r++) {
                u16 o = (u16)(off + r * 8);
                if (o >= size) break;
                hex_str(o, 4, nbuf); text(2, 16 + r * 10, nbuf, RGB(3, 5, 7));
                for (c2 = 0; c2 < 8 && o + c2 < size; c2++) {
                    u8 v = peekb(SEG_FILE, (u16)(o + c2));
                    u8 col = v == 0 ? RGB(2, 2, 3) : v < 32 || v > 126 ? RGB(6, 5, 3) : C_WHITE;
                    hex_str(v, 2, nbuf);
                    text(40 + c2 * 20, 16 + r * 10, nbuf, col);
                    draw_char(208 + c2 * 8, 16 + r * 10, v >= 32 && v < 127 ? (char)v : '.',
                              v >= 32 && v < 127 ? RGB(4, 7, 4) : RGB(2, 3, 2), 1);
                }
            }
            fill(0, 186, W, 14, RGB(1, 1, 1));
            hex_str(off, 4, nbuf); text(4, 189, nbuf, RGB(3, 5, 7));
            text(44, 189, "/", RGB(3, 3, 3)); hex_str(size, 4, nbuf); text(52, 189, nbuf, RGB(3, 5, 7));
            text(100, 189, "Up/Dn PgUp/PgDn  Esc", RGB(4, 4, 5));
        }
        present();
    }
}

/* ================================================================== */

static const char *const tnames[6] = { "System Mon", "Piano", "Fractal", "Stopwatch", "Visuals", "Hex Viewer" };
static const char *const tdescs[6] = { "CPU,RAM,PCI", "Play & record", "Zoom forever", "Laps & timer", "Demo effects", "Inspect files" };

static void tool_art(int i, int x, int y)
{
    int k;
    switch (i) {
    case 0:
        fill(x + 3, y + 4, 24, 20, RGB(0, 2, 1));
        for (k = 0; k < 7; k++) fill(x + 5 + k * 3, y + 20 - (k * 5 % 13), 2, (k * 5 % 13) + 2, RGB(2, 7, 3));
        break;
    case 1:
        for (k = 0; k < 5; k++) fill(x + 3 + k * 5, y + 6, 4, 18, RGB(7, 7, 3));
        fill(x + 6, y + 6, 3, 10, 0); fill(x + 11, y + 6, 3, 10, 0); fill(x + 21, y + 6, 3, 10, 0);
        break;
    case 2:
        disc(x + 17, y + 15, 7, RGB(0, 0, 2)); disc(x + 8, y + 15, 4, RGB(0, 0, 2));
        ring(x + 17, y + 15, 8, RGB(7, 3, 6)); ring(x + 8, y + 15, 5, RGB(3, 6, 7));
        break;
    case 3:
        disc(x + 15, y + 17, 11, C_WHITE); ring(x + 15, y + 17, 11, RGB(3, 6, 7));
        fill(x + 13, y + 2, 5, 3, RGB(3, 6, 7));
        line(x + 15, y + 17, x + 15, y + 9, 0); line(x + 15, y + 17, x + 21, y + 17, 0);
        break;
    case 4:
        for (k = 0; k < 30; k++) hline(x, y + k, 30, (u8)RGB((k / 4) & 7, (7 - k / 4) & 7, 2));
        break;
    case 5:
        text(x + 2, y + 4, "0F", RGB(7, 7, 2)); text(x + 2, y + 16, "A3", RGB(3, 5, 7));
        break;
    }
}

u16 tools_main(void)
{
    char arg[12];
    int sel = 0, direct = -1, g;
    get_arg(arg, sizeof arg);
    if (str_eq_ci(arg, "SYSMON")) direct = 0;
    else if (str_eq_ci(arg, "PIANO")) direct = 1;
    else if (str_eq_ci(arg, "FRACTAL")) direct = 2;
    else if (str_eq_ci(arg, "WATCH")) direct = 3;
    else if (str_eq_ci(arg, "VISUALS")) direct = 4;
    else if (str_eq_ci(arg, "HEX")) direct = 5;

    gui_begin();
    sin_init();
    for (;;) {
        g = direct >= 0 ? direct : launcher("TOOLS", tnames, tdescs, 6, RGB(3, 6, 7), tool_art, &sel);
        if (g < 0) break;
        switch (g) {
        case 0: tool_sysmon(); break;
        case 1: tool_piano(); break;
        case 2: tool_fractal(); break;
        case 3: tool_watch(); break;
        case 4: tool_visuals(); break;
        case 5: tool_hex(); break;
        }
        gmu_speaker_off();
        rgb332_palette();
        if (direct >= 0) break;
    }
    gui_end();
    return 0;
}

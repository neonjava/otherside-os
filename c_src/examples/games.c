/*
 * OtherSide OS - Game Pack (GAMES.BIN)
 *
 *   Mines      - clear the field without hitting a mine (mouse / keys)
 *   Blocks     - falling-block line puzzle
 *   Bricks     - paddle and ball brick breaker
 *   Tic-Tac-Toe- against an unbeatable CPU (minimax)
 *   Life       - Conway's cellular automaton, draw with the mouse
 *
 * GAMES.BIN [MINES|BLOCKS|BRICKS|TTT|LIFE] jumps straight into one game.
 */

#include "gui16.h"

GUI_APP(games_main)

static char nbuf[16];
static u16 best[5];

static void tone(u16 hz, u32 us) { gmu_speaker_tone(hz); sleep_us(us); gmu_speaker_off(); }

static int keyctl(u16 key) { return (u8)key == 27; }

static void banner(const char *a, const char *b, u8 c)
{
    fill(60, 80, 200, 40, C_BLACK);
    frame(60, 80, 200, 40, c);
    text_center(88, a, c, 1);
    text_center(104, b, RGB(5, 5, 5), 1);
}

static void title_bar(const char *t, u8 c)
{
    fill(0, 0, W, 12, RGB(1, 1, 1));
    text(4, 2, t, c);
    draw_char(W - 11, 2, 'x', C_WHITE, 1);
}

/* ================================================================== */
/* Mines                                                              */
/* ================================================================== */

#define MC 16
#define MR 10
#define MCELL 14
#define MX0 48
#define MY0 40
#define NMINES 22

static u8 mine[MR][MC], open_[MR][MC], flag[MR][MC], near_[MR][MC];

static void mines_place(int sx, int sy)
{
    int n = 0, x, y, dx, dy;
    memset(mine, 0, sizeof mine);
    while (n < NMINES) {
        x = rnd() % MC; y = rnd() % MR;
        if (mine[y][x] || (iabs(x - sx) <= 1 && iabs(y - sy) <= 1)) continue;
        mine[y][x] = 1; n++;
    }
    for (y = 0; y < MR; y++)
        for (x = 0; x < MC; x++) {
            n = 0;
            for (dy = -1; dy <= 1; dy++)
                for (dx = -1; dx <= 1; dx++) {
                    int xx = x + dx, yy = y + dy;
                    if (xx >= 0 && yy >= 0 && xx < MC && yy < MR) n += mine[yy][xx];
                }
            near_[y][x] = (u8)n;
        }
}

static int mines_open(int x, int y)
{
    int dx, dy, cnt = 0;
    if (x < 0 || y < 0 || x >= MC || y >= MR || open_[y][x] || flag[y][x]) return 0;
    open_[y][x] = 1; cnt = 1;
    if (mine[y][x]) return -1000;
    if (!near_[y][x])
        for (dy = -1; dy <= 1; dy++)
            for (dx = -1; dx <= 1; dx++) cnt += mines_open(x + dx, y + dy);
    return cnt;
}

static void game_mines(void)
{
    static const u8 numc[9] = { 0, 0x1F, 0x1C, 0xE0, 0x0B, 0x80, 0x13, 0x00, 0x49 };
    int moved, started = 0, over = 0, opened = 0, cx = 0, cy = 0, dirty = 1, flags = 0;
    u16 t0 = 0, secs = 0;
    memset(open_, 0, sizeof open_); memset(flag, 0, sizeof flag); memset(mine, 0, sizeof mine);
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved), rclick = 0, act = -1, x, y;
        static u8 prevr;
        rclick = (mbtn & 2) && !(prevr & 2); prevr = mbtn;
        if (keyctl(key) || (click && hit(W - 14, 0, 14, 12))) return;
        if (scan == GMU_SCAN_LEFT && cx > 0) cx--;
        if (scan == GMU_SCAN_RIGHT && cx < MC - 1) cx++;
        if (scan == GMU_SCAN_UP && cy > 0) cy--;
        if (scan == GMU_SCAN_DOWN && cy < MR - 1) cy++;
        if (key) dirty = 1;
        if (ch == ' ' || ch == 13) act = 0;
        if (ch == 'f' || ch == 'F') act = 1;
        if ((click || rclick) && hit(MX0, MY0, MC * MCELL, MR * MCELL)) {
            cx = (mx - MX0) / MCELL; cy = (my - MY0) / MCELL;
            act = rclick ? 1 : 0;
        }
        if ((click && hit(148, 16, 24, 20)) || ch == 'n' || ch == 'N') {   /* new game */
            memset(open_, 0, sizeof open_); memset(flag, 0, sizeof flag);
            started = over = opened = flags = 0; secs = 0; dirty = 1;
            continue;
        }
        if (act >= 0 && !over) {
            if (act == 1) {
                if (!open_[cy][cx]) { flag[cy][cx] ^= 1; flags += flag[cy][cx] ? 1 : -1; tone(1200, 8000); }
            } else if (!flag[cy][cx]) {
                int r;
                if (!started) { mines_place(cx, cy); started = 1; t0 = ticks(); }
                r = mines_open(cx, cy);
                if (r < 0) {
                    over = 2;
                    for (y = 0; y < MR; y++) for (x = 0; x < MC; x++) if (mine[y][x]) open_[y][x] = 1;
                    tone(120, 300000);
                } else {
                    opened += r;
                    if (r) tone(700, 6000);
                    if (opened == MC * MR - NMINES) {
                        over = 1;
                        if (!best[0] || secs < best[0]) best[0] = secs;
                        tone(988, 90000); tone(1319, 160000);
                    }
                }
            }
            dirty = 1;
        }
        if (started && !over && (u16)((u32)(u16)(ticks() - t0) * 10 / 182) != secs) {
            secs = (u16)((u32)(u16)(ticks() - t0) * 10 / 182); dirty = 1;
        }
        if (!dirty && !moved) { vsync(); continue; }
        dirty = 0;

        fill(0, 0, W, H, RGB(1, 2, 1));
        title_bar("MINES", RGB(3, 7, 2));
        fill(MX0 - 4, 14, MC * MCELL + 8, 24, RGB(0, 1, 0));
        itoa_s(NMINES - flags, nbuf);
        text(MX0 + 2, 22, nbuf, RGB(7, 2, 0));
        utoa(secs, nbuf);
        text_right(MX0 + MC * MCELL - 2, 22, nbuf, RGB(7, 2, 0));
        disc(160, 26, 9, RGB(7, 7, 0));                              /* face button */
        pset(157, 23, 0); pset(163, 23, 0);
        if (over == 2) hline(156, 30, 9, 0);
        else { hline(157, 30, 7, 0); pset(156, 29, 0); pset(164, 29, 0); }
        if (over == 1) { hline(154, 23, 13, 0); }
        for (y = 0; y < MR; y++)
            for (x = 0; x < MC; x++) {
                int px = MX0 + x * MCELL, py = MY0 + y * MCELL;
                if (open_[y][x]) {
                    fill(px, py, MCELL, MCELL, RGB(5, 5, 4));
                    frame(px, py, MCELL, MCELL, RGB(4, 4, 3));
                    if (mine[y][x]) {
                        if (over == 2 && x == cx && y == cy) fill(px + 1, py + 1, MCELL - 2, MCELL - 2, RGB(7, 0, 0));
                        disc(px + 7, py + 7, 4, 0);
                        pset(px + 5, py + 5, C_WHITE);
                    } else if (near_[y][x]) {
                        draw_char(px + 3, py + 3, (char)('0' + near_[y][x]), numc[near_[y][x]], 1);
                    }
                } else {
                    fill(px, py, MCELL, MCELL, RGB(2, 5, 1));
                    hline(px, py, MCELL, RGB(4, 7, 2));
                    fill(px, py, 1, MCELL, RGB(4, 7, 2));
                    hline(px, py + MCELL - 1, MCELL, RGB(1, 3, 0));
                    fill(px + MCELL - 1, py, 1, MCELL, RGB(1, 3, 0));
                    if (flag[y][x]) {
                        fill(px + 5, py + 3, 1, 9, 0);
                        fill(px + 6, py + 3, 5, 4, RGB(7, 0, 0));
                    }
                }
            }
        frame(MX0 + cx * MCELL, MY0 + cy * MCELL, MCELL, MCELL, C_WHITE);
        text(MX0, MY0 + MR * MCELL + 6, "L-click open  R-click/F flag  N new", RGB(4, 6, 3));
        if (over == 1) banner("FIELD CLEARED!", "N or face: new game", RGB(3, 7, 2));
        if (over == 2) banner("BOOM!", "N or face: new game", RGB(7, 2, 0));
        present();
    }
}

/* ================================================================== */
/* Blocks                                                             */
/* ================================================================== */

#define BW 10
#define BH 20
#define BC 9
#define BX0 115
#define BY0 10

static u8 well[BH][BW];
static const u16 piece_shape[7] = { 0x0F00, 0x4460, 0x2260, 0x0660, 0x0C60, 0x06C0, 0x0E40 };
static const u8 piece_col[7] = { 0x1F, 0xF4, 0x13, 0xFC, 0xE0, 0x1C, 0xB3 };

static u16 rotate16(u16 s)
{
    u16 r = 0;
    int x, y;
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++)
            if (s & (0x8000 >> (y * 4 + x))) r |= (u16)(0x8000 >> (x * 4 + (3 - y)));
    return r;
}

static int fits(u16 s, int px, int py)
{
    int x, y;
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++)
            if (s & (0x8000 >> (y * 4 + x))) {
                int xx = px + x, yy = py + y;
                if (xx < 0 || xx >= BW || yy >= BH) return 0;
                if (yy >= 0 && well[yy][xx]) return 0;
            }
    return 1;
}

static void cell3d(int x, int y, int s, u8 c)
{
    fill(x, y, s, s, c);
    hline(x, y, s, (u8)(c | 0x49));
    fill(x, y, 1, s, (u8)(c | 0x49));
    hline(x, y + s - 1, s, (u8)(c & 0x92));
    fill(x + s - 1, y, 1, s, (u8)(c & 0x92));
}

static void draw_piece(u16 s, int px, int py, u8 c, int sz, int ox, int oy)
{
    int x, y;
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++)
            if ((s & (0x8000 >> (y * 4 + x))) && py + y >= 0) cell3d(ox + (px + x) * sz, oy + (py + y) * sz, sz, c);
}

static void game_blocks(void)
{
    int cur, nxt, px, py, over = 0, paused = 0, lines = 0, level = 1, moved;
    u32 score = 0;
    u16 shape, t_fall;
    int x, y;
    memset(well, 0, sizeof well);
    cur = rnd() % 7; nxt = rnd() % 7;
    shape = piece_shape[cur]; px = 3; py = -1;
    t_fall = ticks();
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved), drop = 0;
        if (keyctl(key) || (click && hit(W - 14, 0, 14, 12))) return;
        if (over) {
            if (ch == 13 || ch == ' ' || ch == 'n' || ch == 'N' || click) {
                memset(well, 0, sizeof well); score = 0; lines = 0; level = 1; over = 0;
                cur = rnd() % 7; nxt = rnd() % 7; shape = piece_shape[cur]; px = 3; py = -1;
            }
        } else {
            if (ch == 'p' || ch == 'P') paused = !paused;
            if (!paused) {
                if (scan == GMU_SCAN_LEFT && fits(shape, px - 1, py)) px--;
                if (scan == GMU_SCAN_RIGHT && fits(shape, px + 1, py)) px++;
                if (scan == GMU_SCAN_UP || ch == 'x' || ch == 'X') {
                    u16 r = rotate16(shape);
                    if (cur == 3) r = shape;
                    if (fits(r, px, py)) shape = r;
                    else if (fits(r, px - 1, py)) { shape = r; px--; }
                    else if (fits(r, px + 1, py)) { shape = r; px++; }
                }
                if (scan == GMU_SCAN_DOWN) { drop = 1; score++; }
                if (ch == ' ') { while (fits(shape, px, py + 1)) { py++; score += 2; } drop = 1; }
                {
                    u16 speed = (u16)(level >= 9 ? 1 : 10 - level);
                    if ((u16)(ticks() - t_fall) >= speed) drop = 1;
                }
                if (drop) {
                    t_fall = ticks();
                    if (fits(shape, px, py + 1)) py++;
                    else {
                        int full = 0;
                        for (y = 0; y < 4; y++)
                            for (x = 0; x < 4; x++)
                                if ((shape & (0x8000 >> (y * 4 + x))) && py + y >= 0) well[py + y][px + x] = piece_col[cur];
                        for (y = BH - 1; y >= 0; y--) {
                            int n = 0;
                            for (x = 0; x < BW; x++) n += well[y][x] != 0;
                            if (n == BW) {
                                int yy;
                                for (yy = y; yy > 0; yy--) memcpy(well[yy], well[yy - 1], BW);
                                memset(well[0], 0, BW);
                                full++; y++;
                            }
                        }
                        if (full) {
                            static const u16 pts[5] = { 0, 100, 300, 500, 800 };
                            score += (u32)pts[full] * level;
                            lines += full;
                            level = 1 + lines / 10;
                            tone((u16)(600 + full * 200), 50000);
                        } else tone(200, 8000);
                        cur = nxt; nxt = rnd() % 7;
                        shape = piece_shape[cur]; px = 3; py = -1;
                        if (!fits(shape, px, py)) {
                            over = 1;
                            if (score > best[1]) best[1] = (u16)(score > 65535 ? 65535 : score);
                            tone(150, 250000);
                        }
                    }
                }
            }
        }

        fill(0, 0, W, H, RGB(0, 0, 1));
        for (y = 0; y < H; y += 8) hline(0, y, W, RGB(0, 0, 2));
        title_bar("BLOCKS", RGB(0, 7, 3));
        fill(BX0 - 3, BY0 + 2, BW * BC + 6, BH * BC - 2 + 4, RGB(1, 1, 2));
        fill(BX0, BY0 + 4, BW * BC, BH * BC - 4, C_BLACK);
        for (y = 0; y < BH; y++)
            for (x = 0; x < BW; x++)
                if (well[y][x]) cell3d(BX0 + x * BC, BY0 + y * BC, BC, well[y][x]);
        if (!over) {
            int gy = py;
            while (fits(shape, px, gy + 1)) gy++;
            for (y = 0; y < 4; y++)                                  /* ghost */
                for (x = 0; x < 4; x++)
                    if ((shape & (0x8000 >> (y * 4 + x))) && gy + y >= 0)
                        frame(BX0 + (px + x) * BC, BY0 + (gy + y) * BC, BC, BC, RGB(2, 2, 3));
            draw_piece(shape, px, py, piece_col[cur], BC, BX0, BY0);
        }
        hline(BX0, BY0 + 2, BW * BC, RGB(1, 1, 2));
        text(220, 20, "NEXT", RGB(4, 4, 5));
        fill(220, 30, 44, 30, C_BLACK);
        draw_piece(piece_shape[nxt], 0, 0, piece_col[nxt], 9, 224, 33);
        text(220, 72, "SCORE", RGB(4, 4, 5));  utoa(score, nbuf); text(220, 82, nbuf, C_WHITE);
        text(220, 98, "LINES", RGB(4, 4, 5));  utoa((u32)lines, nbuf); text(220, 108, nbuf, C_WHITE);
        text(220, 124, "LEVEL", RGB(4, 4, 5)); utoa((u32)level, nbuf); text(220, 134, nbuf, C_WHITE);
        text(220, 150, "BEST", RGB(4, 4, 5));  utoa(best[1], nbuf); text(220, 160, nbuf, RGB(7, 6, 0));
        text(6, 40, "<- ->  move", RGB(3, 3, 4));
        text(6, 52, "Up     rotate", RGB(3, 3, 4));
        text(6, 64, "Down   soft", RGB(3, 3, 4));
        text(6, 76, "Space  drop", RGB(3, 3, 4));
        text(6, 88, "P      pause", RGB(3, 3, 4));
        if (paused) banner("PAUSED", "P to continue", RGB(0, 7, 3));
        if (over) banner("GAME OVER", "Enter: play again", RGB(7, 2, 0));
        present();
        vsync();
    }
}

/* ================================================================== */
/* Bricks                                                             */
/* ================================================================== */

#define KC 10
#define KR 6
static u8 brick[KR][KC];

static void game_bricks(void)
{
    static const u8 rowc[KR] = { 0xE0, 0xF0, 0xFC, 0x1C, 0x1F, 0x93 };
    int px = 140, pw = 44, lives = 3, level = 1, left, moved, stuck = 1, over = 0, x, y;
    long bx = 0, by = 0, vx = 0, vy = 0;          /* 1/16 px */
    u32 score = 0;
    flush_keys();
restart:
    for (y = 0; y < KR; y++) for (x = 0; x < KC; x++) brick[y][x] = (u8)(y < 2 && level > 1 ? 2 : 1);
    left = KR * KC;
    stuck = 1;
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key, scan = (u8)(key >> 8);
        int click = poll_click(&moved);
        if (keyctl(key) || (click && hit(W - 14, 0, 14, 12))) return;
        if (over) {
            if (ch == 13 || ch == ' ' || click) { over = 0; lives = 3; level = 1; score = 0; goto restart; }
        } else {
            if (moved) px = mx - pw / 2;
            if (scan == GMU_SCAN_LEFT) px -= 12;
            if (scan == GMU_SCAN_RIGHT) px += 12;
            if (px < 0) px = 0;
            if (px > W - pw) px = W - pw;
            if (stuck) {
                bx = (long)(px + pw / 2) * 16; by = 176L * 16;
                if (ch == ' ' || click) {
                    stuck = 0; vx = 24 + level * 2; vy = -(40 + level * 4);
                    if (rnd() & 1) vx = -vx;
                }
            } else {
                int step;
                for (step = 0; step < 2; step++) {
                    int cx2, cy2;
                    bx += vx / 2; by += vy / 2;
                    if (bx < 32) { bx = 32; vx = -vx; }
                    if (bx > (W - 3) * 16L) { bx = (W - 3) * 16L; vx = -vx; }
                    if (by < 14 * 16L) { by = 14 * 16L; vy = -vy; }
                    cx2 = (int)(bx / 16); cy2 = (int)(by / 16);
                    if (vy > 0 && cy2 >= 180 && cy2 <= 184 && cx2 >= px - 2 && cx2 <= px + pw + 2) {
                        int off = cx2 - (px + pw / 2);
                        vy = -vy;
                        vx = off * 3;
                        if (vx > 60) vx = 60;
                        if (vx < -60) vx = -60;
                        if (vx > -8 && vx < 8) vx = vx < 0 ? -8 : 8;
                        tone(500, 4000);
                    }
                    if (cy2 >= 24 && cy2 < 24 + KR * 10) {
                        int r = (cy2 - 24) / 10, c = (cx2 - 10) / 30;
                        if (c >= 0 && c < KC && brick[r][c]) {
                            if (--brick[r][c] == 0) { left--; score += (u32)(KR - r) * 10; }
                            vy = -vy;
                            tone((u16)(900 + r * 120), 3000);
                        }
                    }
                    if (cy2 > H) {
                        stuck = 1;
                        tone(160, 200000);
                        if (--lives == 0) { over = 1; if (score > best[2]) best[2] = (u16)score; }
                        break;
                    }
                }
                if (!left) { level++; tone(1200, 120000); goto restart; }
            }
        }

        fill(0, 0, W, H, RGB(0, 0, 0));
        title_bar("BRICKS", RGB(7, 4, 0));
        utoa(score, nbuf); text(80, 2, nbuf, C_WHITE);
        text(140, 2, "LV", RGB(4, 4, 4)); utoa((u32)level, nbuf); text(160, 2, nbuf, C_WHITE);
        for (x = 0; x < lives; x++) disc(220 + x * 10, 6, 3, RGB(7, 2, 2));
        for (y = 0; y < KR; y++)
            for (x = 0; x < KC; x++)
                if (brick[y][x]) {
                    int bx2 = 10 + x * 30, by2 = 24 + y * 10;
                    u8 c = brick[y][x] == 2 ? RGB(5, 5, 5) : rowc[y];
                    fill(bx2 + 1, by2 + 1, 28, 8, c);
                    hline(bx2 + 1, by2 + 1, 28, (u8)(c | 0x49));
                    hline(bx2 + 1, by2 + 8, 28, (u8)(c & 0x92));
                }
        fill(px, 182, pw, 5, RGB(5, 5, 7));
        hline(px, 182, pw, C_WHITE);
        disc((int)(bx / 16), (int)(by / 16), 2, C_WHITE);
        if (stuck && !over) text_center(140, "Click or Space to launch", RGB(4, 4, 4), 1);
        if (over) banner("GAME OVER", "Enter: play again", RGB(7, 4, 0));
        utoa(best[2], nbuf); text_right(W - 18, 2, nbuf, RGB(7, 6, 0));
        present();
        vsync();
    }
}

/* ================================================================== */
/* Tic-Tac-Toe                                                        */
/* ================================================================== */

static u8 board[9];

static int winner(void)
{
    static const u8 L[8][3] = { {0,1,2},{3,4,5},{6,7,8},{0,3,6},{1,4,7},{2,5,8},{0,4,8},{2,4,6} };
    int i;
    for (i = 0; i < 8; i++)
        if (board[L[i][0]] && board[L[i][0]] == board[L[i][1]] && board[L[i][1]] == board[L[i][2]])
            return board[L[i][0]];
    for (i = 0; i < 9; i++) if (!board[i]) return 0;
    return 3;
}

static int minimax(int who, int depth)
{
    int w = winner(), i, bestv = who == 2 ? -100 : 100;
    if (w == 2) return 10 - depth;
    if (w == 1) return depth - 10;
    if (w == 3) return 0;
    for (i = 0; i < 9; i++)
        if (!board[i]) {
            int v;
            board[i] = (u8)who;
            v = minimax(3 - who, depth + 1);
            board[i] = 0;
            if (who == 2 ? v > bestv : v < bestv) bestv = v;
        }
    return bestv;
}

static void cpu_move(void)
{
    int i, bi = -1, bv = -100;
    for (i = 0; i < 9; i++)
        if (!board[i]) {
            int v;
            board[i] = 2;
            v = minimax(1, 1);
            board[i] = 0;
            if (v > bv) { bv = v; bi = i; }
        }
    if (bi >= 0) board[bi] = 2;
}

static void game_ttt(void)
{
    int moved, w = 0, dirty = 1, i, wins = 0, losses = 0, draws = 0, first = 0;
    memset(board, 0, sizeof board);
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key;
        int click = poll_click(&moved), cell = -1;
        if (keyctl(key) || (click && hit(W - 14, 0, 14, 12))) return;
        if (w) {
            if (click || ch == 13 || ch == ' ') {
                memset(board, 0, sizeof board); w = 0; dirty = 1;
                first = !first;
                if (first) cpu_move();
            }
        } else {
            if (ch >= '1' && ch <= '9') cell = ch - '1';
            if (click && hit(85, 30, 150, 150)) cell = (my - 30) / 50 * 3 + (mx - 85) / 50;
            if (cell >= 0 && !board[cell]) {
                board[cell] = 1;
                tone(800, 15000);
                if (!(w = winner())) { cpu_move(); tone(500, 15000); w = winner(); }
                if (w == 1) wins++;
                if (w == 2) losses++;
                if (w == 3) draws++;
                dirty = 1;
            }
        }
        if (!dirty && !moved) { vsync(); continue; }
        dirty = 0;
        fill(0, 0, W, H, RGB(1, 0, 2));
        title_bar("TIC-TAC-TOE", RGB(7, 3, 3));
        for (i = 1; i < 3; i++) {
            fill(85 + i * 50 - 1, 32, 3, 146, RGB(4, 3, 6));
            fill(87, 30 + i * 50 - 1, 146, 3, RGB(4, 3, 6));
        }
        for (i = 0; i < 9; i++) {
            int cx = 85 + (i % 3) * 50 + 25, cy = 30 + (i / 3) * 50 + 25, k;
            if (!board[i] && !w && hit(85 + (i % 3) * 50, 30 + (i / 3) * 50, 50, 50))
                disc(cx, cy, 4, RGB(3, 2, 4));
            if (board[i] == 1)
                for (k = -1; k <= 1; k++) {
                    line(cx - 14 + k, cy - 14, cx + 14 + k, cy + 14, RGB(7, 6, 0));
                    line(cx + 14 + k, cy - 14, cx - 14 + k, cy + 14, RGB(7, 6, 0));
                }
            if (board[i] == 2) { ring(cx, cy, 15, 0x1F); ring(cx, cy, 14, 0x1F); ring(cx, cy, 13, 0x1F); }
        }
        text(6, 40, "You  X", RGB(7, 6, 0));
        text(6, 52, "CPU  O", 0x1F);
        text(6, 76, "Won", RGB(5, 5, 5));  utoa((u32)wins, nbuf); text(50, 76, nbuf, C_WHITE);
        text(6, 88, "Lost", RGB(5, 5, 5)); utoa((u32)losses, nbuf); text(50, 88, nbuf, C_WHITE);
        text(6, 100, "Draw", RGB(5, 5, 5)); utoa((u32)draws, nbuf); text(50, 100, nbuf, C_WHITE);
        text(244, 40, "Keys 1-9", RGB(4, 3, 5));
        text(244, 52, "or click", RGB(4, 3, 5));
        if (w == 1) banner("YOU WIN?!", "click: next round", RGB(7, 6, 0));
        if (w == 2) banner("CPU WINS", "click: next round", 0x1F);
        if (w == 3) banner("DRAW", "click: next round", RGB(5, 5, 5));
        present();
    }
}

/* ================================================================== */
/* Life                                                               */
/* ================================================================== */

#define LW 80
#define LH 46
#define LSEG 0x4000
#define LNEXT 0x1000

static u8 lget(u16 base, int x, int y)
{
    if (x < 0) x += LW; else if (x >= LW) x -= LW;
    if (y < 0) y += LH; else if (y >= LH) y -= LH;
    return peekb(LSEG, (u16)(base + y * LW + x));
}

static void game_life(void)
{
    int moved, running = 0, x, y, gen = 0, speed = 2, pop = 0;
    u8 lastb = 0, paint_v = 1;
    u16 t = ticks();
    for (y = 0; y < LH; y++) for (x = 0; x < LW; x++) pokeb(LSEG, (u16)(y * LW + x), (u8)(rnd() % 5 == 0));
    flush_keys();
    for (;;) {
        u16 key = gmu_check_key();
        u8 ch = (u8)key;
        int click = poll_click(&moved), step = 0;
        if (keyctl(key) || (click && hit(W - 14, 0, 14, 12))) return;
        if (ch >= 'a' && ch <= 'z') ch = (u8)(ch - 32);
        if (ch == ' ' || (click && hit(4, 188, 50, 12))) running = !running;
        if (ch == 'N' || (click && hit(58, 188, 42, 12))) step = 1;
        if (ch == 'R' || (click && hit(104, 188, 58, 12))) {
            for (y = 0; y < LH; y++) for (x = 0; x < LW; x++) pokeb(LSEG, (u16)(y * LW + x), (u8)(rnd() % 4 == 0));
            gen = 0;
        }
        if (ch == 'C' || (click && hit(166, 188, 50, 12))) {
            for (y = 0; y < LH; y++) for (x = 0; x < LW; x++) pokeb(LSEG, (u16)(y * LW + x), 0);
            gen = 0; running = 0;
        }
        if (ch == '+' || ch == '=' || (click && hit(220, 188, 12, 12))) { if (speed > 0) speed--; }
        if (ch == '-' || (click && hit(234, 188, 12, 12))) { if (speed < 9) speed++; }
        if ((mbtn & 1) && my >= 12 && my < 12 + LH * 4) {           /* draw */
            int cx = mx / 4, cy = (my - 12) / 4;
            if (!(lastb & 1)) paint_v = (u8)!lget(0, cx, cy);
            pokeb(LSEG, (u16)(cy * LW + cx), paint_v);
        }
        lastb = mbtn;
        if ((running && (u16)(ticks() - t) >= (u16)speed) || step) {
            t = ticks();
            pop = 0;
            for (y = 0; y < LH; y++)
                for (x = 0; x < LW; x++) {
                    int n = lget(0, x - 1, y - 1) + lget(0, x, y - 1) + lget(0, x + 1, y - 1) +
                            lget(0, x - 1, y) + lget(0, x + 1, y) +
                            lget(0, x - 1, y + 1) + lget(0, x, y + 1) + lget(0, x + 1, y + 1);
                    u8 alive = lget(0, x, y);
                    u8 v = (u8)(n == 3 || (alive && n == 2));
                    pokeb(LSEG, (u16)(LNEXT + y * LW + x), v);
                }
            bios_move((u32)LSEG * 16 + LNEXT, (u32)LSEG * 16, LW * LH);
            gen++;
        }
        fill(0, 0, W, H, C_BLACK);
        title_bar("LIFE", RGB(2, 7, 7));
        utoa((u32)gen, nbuf); text(60, 2, "gen", RGB(3, 4, 4)); text(88, 2, nbuf, C_WHITE);
        pop = 0;
        for (y = 0; y < LH; y++)
            for (x = 0; x < LW; x++)
                if (peekb(LSEG, (u16)(y * LW + x))) {
                    fill(x * 4, 12 + y * 4, 3, 3, (u8)RGB(1 + (x * 6 / LW), 7, 2 + (y * 2 / LH)));
                    pop++;
                }
        text(150, 2, "cells", RGB(3, 4, 4)); utoa((u32)pop, nbuf); text(198, 2, nbuf, C_WHITE);
        fill(0, 186, W, 14, RGB(1, 1, 1));
        button(4, 188, 50, 12, running ? "Pause" : "Run", RGB(0, 3, 1), C_WHITE);
        button(58, 188, 42, 12, "Step", RGB(1, 1, 2), C_WHITE);
        button(104, 188, 58, 12, "Random", RGB(1, 1, 2), C_WHITE);
        button(166, 188, 50, 12, "Clear", RGB(1, 1, 2), C_WHITE);
        button(220, 188, 12, 12, "+", RGB(1, 1, 2), C_WHITE);
        button(234, 188, 12, 12, "-", RGB(1, 1, 2), C_WHITE);
        text(252, 190, "draw!", RGB(3, 4, 4));
        present();
        vsync();
    }
}

/* ================================================================== */

static const char *const gnames[5] = { "Mines", "Blocks", "Bricks", "Tic-Tac-Toe", "Life" };
static const char *const gdescs[5] = { "Find mines", "Line puzzle", "Break wall", "Beat the CPU", "Cell automata" };

static void game_art(int i, int x, int y)
{
    switch (i) {
    case 0:
        fill(x + 3, y + 3, 24, 24, RGB(2, 5, 1));
        disc(x + 15, y + 15, 7, 0); pset(x + 12, y + 12, C_WHITE);
        line(x + 6, y + 15, x + 24, y + 15, 0); line(x + 15, y + 6, x + 15, y + 24, 0);
        break;
    case 1:
        cell3d(x + 3, y + 19, 8, 0x1F); cell3d(x + 11, y + 19, 8, 0x1F); cell3d(x + 19, y + 19, 8, 0xE0);
        cell3d(x + 19, y + 11, 8, 0xE0); cell3d(x + 11, y + 3, 8, 0xFC); cell3d(x + 11, y + 11, 8, 0xFC);
        break;
    case 2:
        fill(x + 2, y + 3, 12, 5, 0xE0); fill(x + 16, y + 3, 12, 5, 0xFC);
        fill(x + 2, y + 9, 12, 5, 0x1C); fill(x + 16, y + 9, 12, 5, 0x1F);
        disc(x + 18, y + 19, 2, C_WHITE); fill(x + 8, y + 25, 14, 3, RGB(5, 5, 7));
        break;
    case 3:
        line(x + 4, y + 4, x + 13, y + 13, RGB(7, 6, 0)); line(x + 13, y + 4, x + 4, y + 13, RGB(7, 6, 0));
        ring(x + 22, y + 22, 5, 0x1F);
        line(x + 4, y + 18, x + 13, y + 27, RGB(7, 6, 0)); line(x + 13, y + 18, x + 4, y + 27, RGB(7, 6, 0));
        ring(x + 22, y + 8, 5, 0x1F);
        break;
    case 4: {
        static const u8 g[5] = { 0x08, 0x04, 0x1C, 0, 0 };
        int r, c;
        for (r = 0; r < 3; r++) for (c = 0; c < 5; c++)
            if (g[r] & (0x10 >> c)) fill(x + 5 + c * 5, y + 8 + r * 5, 4, 4, RGB(2, 7, 2));
        fill(x + 5, y + 24, 4, 4, RGB(2, 7, 2)); fill(x + 10, y + 24, 4, 4, RGB(2, 7, 2));
        break;
    }
    }
}

u16 games_main(void)
{
    char arg[12];
    int sel = 0, direct = -1, g;
    get_arg(arg, sizeof arg);
    if (str_eq_ci(arg, "MINES")) direct = 0;
    else if (str_eq_ci(arg, "BLOCKS")) direct = 1;
    else if (str_eq_ci(arg, "BRICKS")) direct = 2;
    else if (str_eq_ci(arg, "TTT")) direct = 3;
    else if (str_eq_ci(arg, "LIFE")) direct = 4;

    gui_begin();
    for (;;) {
        g = direct >= 0 ? direct : launcher("GAMES", gnames, gdescs, 5, RGB(7, 3, 6), game_art, &sel);
        if (g < 0) break;
        switch (g) {
        case 0: game_mines(); break;
        case 1: game_blocks(); break;
        case 2: game_bricks(); break;
        case 3: game_ttt(); break;
        case 4: game_life(); break;
        }
        gmu_speaker_off();
        if (direct >= 0) break;
    }
    gui_end();
    return 0;
}

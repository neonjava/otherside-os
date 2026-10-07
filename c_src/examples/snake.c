/*
 * ==============================================================================
 * GMU OS / OtherSide OS - Snake Game
 * Arrow Mark Controlled Classic Snake
 *
 * Course: UE25CS2304 Operating System with Practice
 * Institution: GM University, Davanagere
 *
 * Controls:
 *   Arrow Keys (Up, Down, Left, Right) or [W, A, S, D]
 *   [P] or [SPACE] - Pause / Resume
 *   [ESC]          - Quit to OS
 * ==============================================================================
 */

#include "gmuos.h"

/* Arena Boundaries (80x25 text screen) */
#define ARENA_X1 2
#define ARENA_X2 77
#define ARENA_Y1 2
#define ARENA_Y2 22

#define MAX_SNAKE_LEN 512

/* Directions */
#define DIR_UP    0
#define DIR_DOWN  1
#define DIR_LEFT  2
#define DIR_RIGHT 3

/* CP437 Box-Drawing Glyphs */
#define GLYPH_HLINE  ((char)205) /* ═ */
#define GLYPH_VLINE  ((char)186) /* ║ */
#define GLYPH_COR_TL ((char)201) /* ╔ */
#define GLYPH_COR_TR ((char)187) /* ╗ */
#define GLYPH_COR_BL ((char)200) /* ╚ */
#define GLYPH_COR_BR ((char)188) /* ╝ */

/* Color Attributes (high nibble = bg, low nibble = fg) */
#define ATTR_BLANK       0x07 /* Light Gray on Black */
#define ATTR_HEADER      0x1F /* Bright White on Blue */
#define ATTR_CONTROLS    0x70 /* Black on Light Gray */
#define ATTR_BORDER      0x0B /* Light Cyan on Black */
#define ATTR_HEAD        0x0E /* Yellow on Black */
#define ATTR_BODY        0x0A /* Light Green on Black */
#define ATTR_FOOD        0x0C /* Light Red on Black */
#define ATTR_STATUS      0x0F /* Bright White on Black */
#define ATTR_FOOTER      0x1E /* Yellow on Blue */
#define ATTR_GAMEOVER    0x4F /* Bright White on Red */
#define ATTR_PAUSE       0x6F /* Bright White on Brown/Orange */

typedef struct {
    gmu_u8 x;
    gmu_u8 y;
} Point;

static Point snake[MAX_SNAKE_LEN];
static gmu_u16 snake_len;
static gmu_u8 current_dir;
static gmu_u8 next_dir;
static Point food;
static gmu_u16 score;
static gmu_u16 high_score;
static gmu_u32 prng_seed;

/* Fast 32-bit LCG random number generator */
static gmu_u16 get_random(gmu_u16 max)
{
    if (max == 0) return 0;
    prng_seed = prng_seed * 1103515245u + 12345u;
    return (gmu_u16)((prng_seed >> 16) % max);
}

/* Print unsigned integer with fixed number of digits */
static void print_uint(gmu_u8 row, gmu_u8 col, gmu_u16 val, gmu_u8 digits, gmu_u8 attr)
{
    char buf[7];
    gmu_u8 i;

    for (i = 0; i < digits; i++) {
        buf[digits - 1 - i] = (char)('0' + (val % 10));
        val /= 10;
    }
    buf[digits] = '\0';
    gmu_put_str(row, col, buf, attr);
}

/* Sound effect: Eat food chirp */
static void play_sound_eat(void)
{
    gmu_u16 start = gmu_get_ticks();
    gmu_speaker_tone(1200);
    while ((gmu_u16)(gmu_get_ticks() - start) < 1) {}
    gmu_speaker_off();
}

/* Sound effect: Game over buzz */
static void play_sound_die(void)
{
    gmu_u16 start;

    start = gmu_get_ticks();
    gmu_speaker_tone(450);
    while ((gmu_u16)(gmu_get_ticks() - start) < 2) {}

    start = gmu_get_ticks();
    gmu_speaker_tone(240);
    while ((gmu_u16)(gmu_get_ticks() - start) < 3) {}

    gmu_speaker_off();
}

/* Spawn food at random unoccupied position */
static void spawn_food(void)
{
    gmu_u16 attempts = 0;
    gmu_u16 i;
    gmu_u8 ok;

    while (attempts < 300) {
        food.x = ARENA_X1 + 1 + get_random(ARENA_X2 - ARENA_X1 - 1);
        food.y = ARENA_Y1 + 1 + get_random(ARENA_Y2 - ARENA_Y1 - 1);

        ok = 1;
        for (i = 0; i < snake_len; i++) {
            if (snake[i].x == food.x && snake[i].y == food.y) {
                ok = 0;
                break;
            }
        }

        if (ok) {
            gmu_put_cell(food.y, food.x, '*', ATTR_FOOD);
            return;
        }
        attempts++;
    }

    food.x = ARENA_X1 + 4;
    food.y = ARENA_Y1 + 4;
    gmu_put_cell(food.y, food.x, '*', ATTR_FOOD);
}

/* Clear entire 80x25 screen */
static void clear_full_screen(void)
{
    gmu_u8 r, c;
    for (r = 0; r < 25; r++) {
        for (c = 0; c < 80; c++) {
            gmu_put_cell(r, c, ' ', ATTR_BLANK);
        }
    }
}

/* Draw top status banner */
static void draw_header(void)
{
    gmu_u8 c;
    for (c = 0; c < 80; c++) {
        gmu_put_cell(0, c, ' ', ATTR_HEADER);
    }
    gmu_put_str(0, 1, "GMU OS SNAKE", ATTR_HEADER);
    gmu_put_str(0, 16, "| Score:", ATTR_HEADER);
    print_uint(0, 25, score, 4, 0x1E);
    gmu_put_str(0, 31, "| High:", ATTR_HEADER);
    print_uint(0, 39, high_score, 4, 0x1E);
    gmu_put_str(0, 45, "| Len:", ATTR_HEADER);
    print_uint(0, 52, snake_len, 3, 0x1A);
    gmu_put_str(0, 57, "| Speed:", ATTR_HEADER);
    print_uint(0, 66, (gmu_u16)(score / 50 + 1), 2, 0x1F);
}

/* Draw arena box and control legend */
static void draw_arena(void)
{
    gmu_u8 r, c;

    /* Row 1: Controller legend */
    for (c = 0; c < 80; c++) {
        gmu_put_cell(1, c, ' ', ATTR_CONTROLS);
    }
    gmu_put_str(1, 2, "Controls: [^] Up  [v] Down  [<] Left  [>] Right / WASD | [P] Pause [ESC] Exit", ATTR_CONTROLS);

    /* Clear inside arena */
    for (r = ARENA_Y1 + 1; r < ARENA_Y2; r++) {
        for (c = ARENA_X1 + 1; c < ARENA_X2; c++) {
            gmu_put_cell(r, c, ' ', ATTR_BLANK);
        }
    }

    /* Top and bottom horizontal borders */
    for (c = ARENA_X1; c <= ARENA_X2; c++) {
        gmu_put_cell(ARENA_Y1, c, GLYPH_HLINE, ATTR_BORDER);
        gmu_put_cell(ARENA_Y2, c, GLYPH_HLINE, ATTR_BORDER);
    }

    /* Left and right vertical borders */
    for (r = ARENA_Y1; r <= ARENA_Y2; r++) {
        gmu_put_cell(r, ARENA_X1, GLYPH_VLINE, ATTR_BORDER);
        gmu_put_cell(r, ARENA_X2, GLYPH_VLINE, ATTR_BORDER);
    }

    /* Four corners */
    gmu_put_cell(ARENA_Y1, ARENA_X1, GLYPH_COR_TL, ATTR_BORDER);
    gmu_put_cell(ARENA_Y1, ARENA_X2, GLYPH_COR_TR, ATTR_BORDER);
    gmu_put_cell(ARENA_Y2, ARENA_X1, GLYPH_COR_BL, ATTR_BORDER);
    gmu_put_cell(ARENA_Y2, ARENA_X2, GLYPH_COR_BR, ATTR_BORDER);

    /* Row 23: Helpful hint */
    for (c = 0; c < 80; c++) {
        gmu_put_cell(23, c, ' ', ATTR_STATUS);
    }
    gmu_put_str(23, 2, "Eat '*' food to grow! Screen edges wrap around. Avoid your own tail!", ATTR_STATUS);

    /* Row 24: Footer */
    for (c = 0; c < 80; c++) {
        gmu_put_cell(24, c, ' ', ATTR_FOOTER);
    }
    gmu_put_str(24, 2, "GM University OS PBL - OtherSide OS 16-bit C Snake", ATTR_FOOTER);
}

/* Head glyph reflecting the travel direction */
static char get_head_char(gmu_u8 dir)
{
    switch (dir) {
        case DIR_UP:    return '^';
        case DIR_DOWN:  return 'v';
        case DIR_LEFT:  return '<';
        case DIR_RIGHT: return '>';
        default:        return '>';
    }
}

/* Initialize game state */
static void init_game(void)
{
    gmu_u16 i;
    gmu_u8 start_x = (ARENA_X1 + ARENA_X2) / 2;
    gmu_u8 start_y = (ARENA_Y1 + ARENA_Y2) / 2;

    snake_len = 5;
    current_dir = DIR_RIGHT;
    next_dir = DIR_RIGHT;
    score = 0;

    for (i = 0; i < snake_len; i++) {
        snake[i].x = start_x - (gmu_u8)i;
        snake[i].y = start_y;
    }

    clear_full_screen();
    draw_header();
    draw_arena();

    /* Draw initial snake */
    for (i = 1; i < snake_len; i++) {
        gmu_put_cell(snake[i].y, snake[i].x, 'o', ATTR_BODY);
    }
    gmu_put_cell(snake[0].y, snake[0].x, get_head_char(current_dir), ATTR_HEAD);

    spawn_food();
}

/* Process keyboard input from arrow keys or WASD */
static void handle_input(gmu_u16 key)
{
    gmu_u8 scan = (gmu_u8)(key >> 8);
    gmu_u8 ch = (gmu_u8)(key & 0xFF);

    if (scan == GMU_SCAN_UP || ch == 'w' || ch == 'W') {
        if (current_dir != DIR_DOWN) {
            next_dir = DIR_UP;
        }
    } else if (scan == GMU_SCAN_DOWN || ch == 's' || ch == 'S') {
        if (current_dir != DIR_UP) {
            next_dir = DIR_DOWN;
        }
    } else if (scan == GMU_SCAN_LEFT || ch == 'a' || ch == 'A') {
        if (current_dir != DIR_RIGHT) {
            next_dir = DIR_LEFT;
        }
    } else if (scan == GMU_SCAN_RIGHT || ch == 'd' || ch == 'D') {
        if (current_dir != DIR_LEFT) {
            next_dir = DIR_RIGHT;
        }
    }
}

/* Pause mode */
static void pause_game(void)
{
    gmu_u16 key;
    gmu_put_str(12, 26, " [ PAUSED - PRESS P TO RESUME ] ", ATTR_PAUSE);

    while (1) {
        key = gmu_wait_key();
        if ((key & 0xFF) == 'p' || (key & 0xFF) == 'P' || (key & 0xFF) == 32) {
            break;
        }
        if ((key & 0xFF) == 27) {
            return;
        }
    }

    /* Restore paused area */
    gmu_put_str(12, 26, "                                ", ATTR_BLANK);

    /* If food was underneath, redraw it */
    if (food.y == 12 && food.x >= 26 && food.x <= 57) {
        gmu_put_cell(food.y, food.x, '*', ATTR_FOOD);
    }
}

/* Display game over dialog */
static gmu_u8 show_game_over(void)
{
    gmu_u16 key;
    gmu_u8 r, c;

    play_sound_die();

    if (score > high_score) {
        high_score = score;
    }

    /* Red background box */
    for (r = 8; r <= 16; r++) {
        for (c = 22; c <= 58; c++) {
            gmu_put_cell(r, c, ' ', ATTR_GAMEOVER);
        }
    }

    /* Box borders */
    for (c = 22; c <= 58; c++) {
        gmu_put_cell(8, c, GLYPH_HLINE, ATTR_GAMEOVER);
        gmu_put_cell(16, c, GLYPH_HLINE, ATTR_GAMEOVER);
    }
    for (r = 8; r <= 16; r++) {
        gmu_put_cell(r, 22, GLYPH_VLINE, ATTR_GAMEOVER);
        gmu_put_cell(r, 58, GLYPH_VLINE, ATTR_GAMEOVER);
    }
    gmu_put_cell(8, 22, GLYPH_COR_TL, ATTR_GAMEOVER);
    gmu_put_cell(8, 58, GLYPH_COR_TR, ATTR_GAMEOVER);
    gmu_put_cell(16, 22, GLYPH_COR_BL, ATTR_GAMEOVER);
    gmu_put_cell(16, 58, GLYPH_COR_BR, ATTR_GAMEOVER);

    gmu_put_str(9, 31, "G A M E   O V E R", ATTR_GAMEOVER);
    gmu_put_str(11, 26, "Final Score :", ATTR_GAMEOVER);
    print_uint(11, 41, score, 4, 0x4E);

    gmu_put_str(12, 26, "High Score  :", ATTR_GAMEOVER);
    print_uint(12, 41, high_score, 4, 0x4E);

    gmu_put_str(14, 25, "[ENTER / SPACE] Play Again", ATTR_GAMEOVER);
    gmu_put_str(15, 25, "[ESC] Return to GMU OS", ATTR_GAMEOVER);

    while (1) {
        key = gmu_wait_key();
        if ((key & 0xFF) == 13 || (key & 0xFF) == 32 || (key & 0xFF) == 'r' || (key & 0xFF) == 'R') {
            return 1; /* Play again */
        }
        if ((key & 0xFF) == 27 || (key & 0xFF) == 'q' || (key & 0xFF) == 'Q') {
            return 0; /* Quit */
        }
    }
}

__attribute__((used, noinline))
void gmu_main(void)
{
    high_score = 0;
    gmu_hide_cursor();
    prng_seed = (gmu_u32)gmu_get_ticks() + 12345u;

play_session:
    init_game();

    while (1) {
        gmu_u16 target_ticks;
        gmu_u16 start_tick;
        gmu_u8 new_x, new_y;
        gmu_u8 eaten = 0;
        gmu_u16 i;

        /* Speed curve based on score */
        if (score >= 120) {
            target_ticks = 1;
        } else if (score >= 50) {
            target_ticks = 2;
        } else {
            target_ticks = 3;
        }

        /* Non-blocking key check during frame tick delay */
        start_tick = gmu_get_ticks();
        while ((gmu_u16)(gmu_get_ticks() - start_tick) < target_ticks) {
            gmu_u16 key = gmu_check_key();
            if (key != 0) {
                gmu_u8 ch = (gmu_u8)(key & 0xFF);
                if (ch == 27) {
                    goto exit_game;
                } else if (ch == 'p' || ch == 'P') {
                    pause_game();
                    start_tick = gmu_get_ticks();
                } else {
                    handle_input(key);
                }
            }
        }

        current_dir = next_dir;

        /* Compute new head position */
        new_x = snake[0].x;
        new_y = snake[0].y;

        if (current_dir == DIR_UP) {
            new_y--;
        } else if (current_dir == DIR_DOWN) {
            new_y++;
        } else if (current_dir == DIR_LEFT) {
            new_x--;
        } else if (current_dir == DIR_RIGHT) {
            new_x++;
        }

        /* Wrap around edges (infinite board) */
        if (new_x <= ARENA_X1) {
            new_x = ARENA_X2 - 1;
        } else if (new_x >= ARENA_X2) {
            new_x = ARENA_X1 + 1;
        }

        if (new_y <= ARENA_Y1) {
            new_y = ARENA_Y2 - 1;
        } else if (new_y >= ARENA_Y2) {
            new_y = ARENA_Y1 + 1;
        }

        /* Self collision */
        for (i = 0; i < snake_len; i++) {
            if (snake[i].x == new_x && snake[i].y == new_y) {
                if (show_game_over()) {
                    goto play_session;
                } else {
                    goto exit_game;
                }
            }
        }

        /* Food collision */
        if (new_x == food.x && new_y == food.y) {
            eaten = 1;
            score += 10;
            if (snake_len < MAX_SNAKE_LEN - 1) {
                snake_len++;
            }
            play_sound_eat();
            draw_header();
        } else {
            /* Erase old tail */
            gmu_put_cell(snake[snake_len - 1].y, snake[snake_len - 1].x, ' ', ATTR_BLANK);
        }

        /* Shift body segments */
        for (i = snake_len - 1; i > 0; i--) {
            snake[i] = snake[i - 1];
        }

        /* Draw old head as body */
        gmu_put_cell(snake[0].y, snake[0].x, 'o', ATTR_BODY);

        /* Draw new head with directional arrow mark */
        snake[0].x = new_x;
        snake[0].y = new_y;
        gmu_put_cell(snake[0].y, snake[0].x, get_head_char(current_dir), ATTR_HEAD);

        if (eaten) {
            spawn_food();
        }
    }

exit_game:
    gmu_speaker_off();
    gmu_show_cursor();
    gmu_clear();
}

GMU_C_ENTRY(gmu_main)

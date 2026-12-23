#include "ui.h"

#include <stdarg.h>
#include <stdbool.h> /* Must precede <curses.h> to prevent PDCurses bool collision */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <curses.h>
#else
#include <ncurses.h>
#endif

enum {
    PAIR_PROD_NORMAL  = 1,
    PAIR_PROD_MATURE  = 2,
    PAIR_PROD_DANGER  = 3,
    PAIR_PROD_TRAPPED = 4,
    PAIR_CONS_NORMAL  = 5,
    PAIR_CONS_STARVE  = 6,
    PAIR_CONS_VETERAN = 7,
    PAIR_WALL         = 8,
    PAIR_BORDER       = 9,
    PAIR_HUD_TITLE    = 10,
    PAIR_HUD_EVENT    = 11
};

static bool g_ui_active = false;
static bool g_has_color = false;
static bool g_atexit_registered = false;

void ui_cleanup(void) {
    if (g_ui_active) {
        g_ui_active = false;
        endwin();
    }
}

bool ui_init(void) {
    if (g_ui_active) {
        return true;
    }
    if (initscr() == NULL) {
        return false;
    }
    g_ui_active = true;

    if (!g_atexit_registered) {
        atexit(ui_cleanup);
        g_atexit_registered = true;
    }

    cbreak();
    noecho();
    curs_set(0);
    keypad(stdscr, TRUE);
    nodelay(stdscr, TRUE);

    g_has_color = false;
    if (has_colors() && start_color() == OK) {
        short bg = COLOR_BLACK;
        if (use_default_colors() == OK) {
            bg = -1;
        }
        init_pair(PAIR_PROD_NORMAL,  COLOR_GREEN,   bg);
        init_pair(PAIR_PROD_MATURE,  COLOR_GREEN,   bg);
        init_pair(PAIR_PROD_DANGER,  COLOR_YELLOW,  bg);
        init_pair(PAIR_PROD_TRAPPED, COLOR_WHITE,   bg);
        init_pair(PAIR_CONS_NORMAL,  COLOR_CYAN,    bg);
        init_pair(PAIR_CONS_STARVE,  COLOR_RED,     bg);
        init_pair(PAIR_CONS_VETERAN, COLOR_YELLOW,  bg);
        init_pair(PAIR_WALL,         COLOR_WHITE,   bg);
        init_pair(PAIR_BORDER,       COLOR_CYAN,    bg);
        init_pair(PAIR_HUD_TITLE,    COLOR_WHITE,   bg);
        init_pair(PAIR_HUD_EVENT,    COLOR_MAGENTA, bg);
        g_has_color = true;
    }

    clear();
    return true;
}

void ui_handle_resize(void) {
#ifdef _WIN32
    resize_term(0, 0);
#endif
    clear();
}

void ui_sleep_ms(int ms) {
    if (ms > 0) {
        napms(ms);
    }
}

UiAction ui_poll_action(void) {
    int ch = getch();
    if (ch == ERR) {
        return UI_KEY_NONE;
    }
    switch (ch) {
        case KEY_RESIZE: return UI_KEY_RESIZE;
        case 0x03:       /* Ctrl+C in raw/cbreak key stream */
        case 'q':
        case 'Q':        return UI_KEY_QUIT;
        case ' ':        return UI_KEY_PAUSE;
        case 'n':
        case 'N':        return UI_KEY_STEP;
        case '+':
        case '=':        return UI_KEY_SPEED_UP;
        case '-':
        case '_':        return UI_KEY_SPEED_DOWN;
        case 'p':        return UI_KEY_ADD_P1;
        case 'P':        return UI_KEY_ADD_P10;
        case 'c':        return UI_KEY_ADD_C1;
        case 'C':        return UI_KEY_ADD_C10;
        case 'm':
        case 'M':        return UI_KEY_TOGGLE_MODE;
        case 'w':        return UI_KEY_ADD_WALL;
        case 'W':        return UI_KEY_CLEAR_WALLS;
        case 'b':
        case 'B':        return UI_KEY_GOD_RAIN;
        case 'x':
        case 'X':        return UI_KEY_GOD_PLAGUE;
        case 'r':
        case 'R':        return UI_KEY_RESET;
        default:         return UI_KEY_NONE;
    }
}

static attr_t color_attr(int pair_id, attr_t extra) {
    if (g_has_color) {
        return (attr_t)COLOR_PAIR(pair_id) | extra;
    }
    return extra;
}

static void draw_clipped_fmt(int row, int col, int term_h, int term_w, const char *fmt, ...) {
    if (row < 0 || row >= term_h || col < 0 || col >= term_w) {
        return;
    }
    char buf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    int max_chars = term_w - col;
    if (max_chars > 0) {
        mvaddnstr(row, col, buf, max_chars);
    }
}

static void draw_cell(const Sim *sim, int screen_r, int screen_c, int r, int c) {
    GridCell cell = sim->grid[r][c];
    char glyph = ' ';
    attr_t attr = A_NORMAL;

    switch (cell.type) {
        case CELL_EMPTY:
            glyph = ' ';
            attr = A_NORMAL;
            break;
        case CELL_WALL:
            glyph = '#';
            attr = color_attr(PAIR_WALL, A_BOLD);
            break;
        case CELL_PRODUCER: {
            Entity p = sim->producers[cell.index];
            if (sim_producer_has_adjacent_consumer(sim, r, c)) {
                /* Dying / threatened producer (Slide 6): bold yellow, no A_BLINK */
                glyph = '!';
                attr = color_attr(PAIR_PROD_DANGER, A_BOLD);
            } else if (sim_producer_is_trapped(sim, r, c)) {
                glyph = '.';
                attr = color_attr(PAIR_PROD_TRAPPED, A_DIM);
            } else if (p.timer >= PRODUCER_BREED_TICKS - 1) {
                glyph = '+';
                attr = color_attr(PAIR_PROD_MATURE, A_BOLD);
            } else {
                glyph = '*';
                attr = color_attr(PAIR_PROD_NORMAL, A_NORMAL);
            }
            break;
        }
        case CELL_CONSUMER: {
            Entity cn = sim->consumers[cell.index];
            if (cn.timer >= CONSUMER_STARVE_TICKS - 1) {
                glyph = 'c';
                attr = color_attr(PAIR_CONS_STARVE, A_BOLD);
            } else if (cn.age >= 12 || cn.eaten_count >= 3) {
                glyph = '@';
                attr = color_attr(PAIR_CONS_VETERAN, A_BOLD);
            } else {
                glyph = 'C';
                attr = color_attr(PAIR_CONS_NORMAL, A_NORMAL);
            }
            break;
        }
        default:
            break;
    }

    attrset(attr);
    mvaddch(screen_r, screen_c, (chtype)(unsigned char)glyph);
}

static void draw_map_grid(const Sim *sim, int top_r, int left_c) {
    for (int r = 0; r < GRID_ROWS; r++) {
        for (int c = 0; c < GRID_COLS; c++) {
            draw_cell(sim, top_r + r, left_c + c, r, c);
        }
    }
    attrset(A_NORMAL);
}

static void draw_box_border(int top_r, int left_c) {
    attrset(color_attr(PAIR_BORDER, A_BOLD));
    mvaddch(top_r, left_c, '+');
    mvaddch(top_r, left_c + GRID_COLS + 1, '+');
    mvaddch(top_r + GRID_ROWS + 1, left_c, '+');
    mvaddch(top_r + GRID_ROWS + 1, left_c + GRID_COLS + 1, '+');

    for (int c = 0; c < GRID_COLS; c++) {
        mvaddch(top_r, left_c + 1 + c, '-');
        mvaddch(top_r + GRID_ROWS + 1, left_c + 1 + c, '-');
    }
    for (int r = 0; r < GRID_ROWS; r++) {
        mvaddch(top_r + 1 + r, left_c, '|');
        mvaddch(top_r + 1 + r, left_c + GRID_COLS + 1, '|');
    }
    attrset(A_NORMAL);
}

static const char *status_label(const Sim *sim, bool paused) {
    if (sim->producer_count == 0 && sim->consumer_count == 0) {
        return "EXTINCT";
    }
    return paused ? "PAUSE  " : "RUN    ";
}

static void draw_ratio_bar(const Sim *sim, int row, int col, int bar_width) {
    if (bar_width < 10) {
        return;
    }
    int p_w = (sim->producer_count * bar_width) / MAX_CELLS;
    int c_w = (sim->consumer_count * bar_width) / MAX_CELLS;
    int w_w = (sim->wall_count * bar_width) / MAX_CELLS;

    if (sim->producer_count > 0 && p_w == 0) {
        p_w = 1;
    }
    if (sim->consumer_count > 0 && c_w == 0) {
        c_w = 1;
    }
    if (sim->wall_count > 0 && w_w == 0) {
        w_w = 1;
    }

    /* Strictly clamp p_w + c_w + w_w <= bar_width so empty_w >= 0 */
    while (p_w + c_w + w_w > bar_width) {
        if (p_w >= c_w && p_w >= w_w && p_w > 0) {
            p_w--;
        } else if (c_w >= w_w && c_w > 0) {
            c_w--;
        } else if (w_w > 0) {
            w_w--;
        } else {
            break;
        }
    }
    int empty_w = bar_width - (p_w + c_w + w_w);
    if (empty_w < 0) {
        empty_w = 0;
    }

    attrset(color_attr(PAIR_HUD_TITLE, A_BOLD));
    mvprintw(row, col, "Ratio [");
    int x = col + 7;

    attrset(color_attr(PAIR_PROD_MATURE, A_BOLD));
    for (int i = 0; i < p_w; i++) {
        mvaddch(row, x++, '#');
    }
    attrset(color_attr(PAIR_CONS_NORMAL, A_BOLD));
    for (int i = 0; i < c_w; i++) {
        mvaddch(row, x++, '=');
    }
    attrset(color_attr(PAIR_WALL, A_BOLD));
    for (int i = 0; i < w_w; i++) {
        mvaddch(row, x++, '%');
    }
    attrset(A_DIM);
    for (int i = 0; i < empty_w; i++) {
        mvaddch(row, x++, '.');
    }

    attrset(color_attr(PAIR_HUD_TITLE, A_BOLD));
    mvprintw(row, x, "] P:%4d C:%4d W:%3d",
             sim->producer_count, sim->consumer_count, sim->wall_count);
    attrset(A_NORMAL);
}

static void draw_sparkline_row(const Sim *sim, int row, int col, bool is_producer) {
    static const char LEVELS[7] = { '_', '.', '-', '=', '+', '^', '#' };
    char buf[HISTORY_LEN + 1];

    uint16_t max_val = 0;
    for (int k = 0; k < sim->history_count; k++) {
        HistoryPoint hp;
        if (sim_get_history(sim, k, &hp)) {
            uint16_t val = is_producer ? hp.producers : hp.consumers;
            if (val > max_val) {
                max_val = val;
            }
        }
    }

    int pad = HISTORY_LEN - sim->history_count;
    for (int i = 0; i < pad; i++) {
        buf[i] = ' ';
    }
    for (int k = 0; k < sim->history_count; k++) {
        HistoryPoint hp;
        sim_get_history(sim, k, &hp);
        uint16_t val = is_producer ? hp.producers : hp.consumers;
        if (max_val == 0 || val == 0) {
            buf[pad + k] = '_';
        } else {
            int level = (int)((uint32_t)val * 6U / (uint32_t)max_val);
            if (level < 1) {
                level = 1;
            }
            if (level > 6) {
                level = 6;
            }
            buf[pad + k] = LEVELS[level];
        }
    }
    buf[HISTORY_LEN] = '\0';

    attrset(color_attr(PAIR_HUD_TITLE, A_BOLD));
    mvprintw(row, col, "%s [", is_producer ? "Trend P" : "Trend C");
    attrset(color_attr(is_producer ? PAIR_PROD_MATURE : PAIR_CONS_NORMAL, A_BOLD));
    mvaddnstr(row, col + 9, buf, HISTORY_LEN);
    attrset(color_attr(PAIR_HUD_TITLE, A_NORMAL));
    if (sim->history_count == 0) {
        mvprintw(row, col + 9 + HISTORY_LEN, "] (wait)  ");
    } else {
        mvprintw(row, col + 9 + HISTORY_LEN, "] max:%4u", (unsigned)max_val);
    }
    attrset(A_NORMAL);
}

void ui_render(const Sim *sim, const UiViewState *view) {
    if (!g_ui_active || sim == NULL || view == NULL) {
        return;
    }

    int term_h = 0;
    int term_w = 0;
    getmaxyx(stdscr, term_h, term_w);
    erase();

    /* Terminal too small (< 24x80) */
    if (term_h < GRID_ROWS || term_w < GRID_COLS) {
        int mid_r = term_h / 2;
        attrset(color_attr(PAIR_CONS_STARVE, A_BOLD));
        draw_clipped_fmt(mid_r > 1 ? mid_r - 1 : 0, 1, term_h, term_w,
                         "Terminal too small (%dx%d). Need >= 80x24 (84x34 full).",
                         term_w, term_h);
        attrset(A_NORMAL);
        if (mid_r + 1 < term_h) {
            draw_clipped_fmt(mid_r + 1, 1, term_h, term_w,
                             "Resize window to resume, or press 'q' to quit.");
        }
        refresh();
        return;
    }

    const char *mode_str = sim->random_walk_mode ? "RAND" : "HUNT";
    const char *state_str = status_label(sim, view->paused);
    const char *evt = (view->event_msg != NULL) ? view->event_msg : "";

    /* Mode 1: Full Dashboard (>= 34 rows x 84 cols) */
    if (term_h >= 34 && term_w >= 84) {
        attrset(color_attr(PAIR_HUD_TITLE, A_BOLD));
        draw_clipped_fmt(0, 1, term_h, term_w,
                         "ECO SIM 24x80 | Tick:%6llu | P:%4d C:%4d W:%3d | Mode:%s | %4dms | %s",
                         (unsigned long long)sim->tick,
                         sim->producer_count, sim->consumer_count, sim->wall_count,
                         mode_str, view->speed_ms, state_str);

        attrset(A_NORMAL);
        draw_clipped_fmt(1, 1, term_h, term_w,
                         "Born(P/C):%llu/%llu Eat:%llu Starve:%llu Fail:%llu | P:*+!. C:Cc@ Wall:#",
                         (unsigned long long)sim->stats.total_producers_born,
                         (unsigned long long)sim->stats.total_consumers_born,
                         (unsigned long long)sim->stats.total_eaten,
                         (unsigned long long)sim->stats.total_starved,
                         (unsigned long long)sim->stats.total_failed_clones);

        draw_box_border(2, 1);
        draw_map_grid(sim, 3, 2);

        draw_ratio_bar(sim, 28, 1, 50);
        draw_sparkline_row(sim, 29, 1, true);
        draw_sparkline_row(sim, 30, 1, false);

        attrset(A_NORMAL);
        draw_clipped_fmt(31, 1, term_h, term_w,
                         "[Space]Pause [n]Step [+/-]Speed [p/P]+1/10P [c/C]+1/10C [r]Reset [q]Quit");
        draw_clipped_fmt(32, 1, term_h, term_w,
                         "[m]Hunt/Rand [w/W]Wall/Clr [b]Rain(+50P) [x]Plague(-50%%C) %s",
                         sim->strict_clone_space ? "(StrictClone)" : "(RelaxedClone)");

        attrset(color_attr(PAIR_HUD_EVENT, A_BOLD));
        draw_clipped_fmt(33, 1, term_h, term_w, "Event: %s", evt);
        attrset(A_NORMAL);
        refresh();
        return;
    }

    /* Mode 2: Standard Bordered Mode (29..33 rows and >= 82 cols) */
    if (term_h >= 29 && term_w >= 82) {
        attrset(color_attr(PAIR_HUD_TITLE, A_BOLD));
        draw_clipped_fmt(0, 1, term_h, term_w,
                         "ECO SIM | Tick:%5llu | P:%4d C:%4d W:%3d | %s | %4dms | %s",
                         (unsigned long long)sim->tick,
                         sim->producer_count, sim->consumer_count, sim->wall_count,
                         mode_str, view->speed_ms, state_str);

        draw_box_border(1, 0);
        draw_map_grid(sim, 2, 1);

        draw_ratio_bar(sim, 27, 1, 48);

        attrset(color_attr(PAIR_HUD_EVENT, A_BOLD));
        draw_clipped_fmt(28, 1, term_h, term_w,
                         "[Space/n/+/-/p/c/m/w/W/b/x/r/q] %s", evt);
        attrset(A_NORMAL);
        refresh();
        return;
    }

    /* Mode 3: Compact Borderless Mode (24..28 rows or 80..81 cols) */
    draw_map_grid(sim, 0, 0);
    if (term_h >= 25) {
        attrset(color_attr(PAIR_HUD_TITLE, A_BOLD));
        draw_clipped_fmt(24, 0, term_h, term_w,
                         "T:%llu P:%d C:%d W:%d [%s] %dms %s %s",
                         (unsigned long long)sim->tick,
                         sim->producer_count, sim->consumer_count, sim->wall_count,
                         mode_str, view->speed_ms, state_str, evt);
        attrset(A_NORMAL);
    }
    if (term_h >= 26) {
        draw_clipped_fmt(25, 0, term_h, term_w,
                         "Keys: Space n +/- p/P c/C m w/W b x r q (enlarge to 84x34 for chart)");
    }
    refresh();
}

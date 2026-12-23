#ifndef ECO_UI_H
#define ECO_UI_H

#include "sim.h"

#include <stdbool.h>

typedef enum {
    UI_KEY_NONE = 0,
    UI_KEY_RESIZE,
    UI_KEY_QUIT,
    UI_KEY_PAUSE,
    UI_KEY_STEP,
    UI_KEY_SPEED_UP,
    UI_KEY_SPEED_DOWN,
    UI_KEY_ADD_P1,
    UI_KEY_ADD_P10,
    UI_KEY_ADD_C1,
    UI_KEY_ADD_C10,
    UI_KEY_TOGGLE_MODE,
    UI_KEY_ADD_WALL,
    UI_KEY_CLEAR_WALLS,
    UI_KEY_GOD_RAIN,
    UI_KEY_GOD_PLAGUE,
    UI_KEY_RESET
} UiAction;

typedef struct {
    bool        paused;
    int         speed_ms;
    const char *event_msg;
} UiViewState;

/* Initialize curses screen; registers atexit(ui_cleanup). Returns false on failure. */
bool ui_init(void);

/* Idempotent terminal restoration */
void ui_cleanup(void);

/* Render current simulation frame adaptively to terminal dimensions */
void ui_render(const Sim *sim, const UiViewState *view);

/* Non-blocking single action poll (returns UI_KEY_NONE when queue is empty) */
UiAction ui_poll_action(void);

/* Handle terminal resize event (synchronizes PDCurses LINES/COLS) */
void ui_handle_resize(void);

/* Short sleep slice (ms) for responsive non-blocking polling */
void ui_sleep_ms(int ms);

#endif /* ECO_UI_H */

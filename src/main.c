#include "input.h"
#include "sim.h"
#include "ui.h"

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define POLL_SLICE_MS 20
#define SPEED_STEP_MS 50

static volatile sig_atomic_t g_quit_requested = 0;

#ifdef _WIN32
static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT ||
        ctrl_type == CTRL_CLOSE_EVENT) {
        g_quit_requested = 1;
        return TRUE;
    }
    return FALSE;
}
#else
static void posix_signal_handler(int sig) {
    (void)sig;
    g_quit_requested = 1;
}
#endif

static void install_signal_handlers(void) {
#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#else
    signal(SIGINT, posix_signal_handler);
    signal(SIGTERM, posix_signal_handler);
#endif
}

static int clamp_speed(int ms) {
    if (ms < SPEED_MIN_MS) {
        return SPEED_MIN_MS;
    }
    if (ms > SPEED_MAX_MS) {
        return SPEED_MAX_MS;
    }
    return ms;
}

static void print_final_summary(const Sim *sim) {
    printf("\n=== 2D Ecosystem Simulator Summary ===\n");
    printf("Final Tick          : %llu\n", (unsigned long long)sim->tick);
    printf("Initial (P / C)     : %d / %d\n", sim->init_producers, sim->init_consumers);
    printf("Final   (P / C / W) : %d / %d / %d\n",
           sim->producer_count, sim->consumer_count, sim->wall_count);
    printf("Producers Born      : %llu\n", (unsigned long long)sim->stats.total_producers_born);
    printf("Consumers Cloned    : %llu\n", (unsigned long long)sim->stats.total_consumers_born);
    printf("Total Eaten         : %llu\n", (unsigned long long)sim->stats.total_eaten);
    printf("Total Starved       : %llu\n", (unsigned long long)sim->stats.total_starved);
    printf("Failed Clones       : %llu\n", (unsigned long long)sim->stats.total_failed_clones);
    printf("Behavior Mode       : %s (%s)\n",
           sim->random_walk_mode ? "Random Walk" : "Hunt Mode",
           sim->strict_clone_space ? "Strict Clone Space" : "Relaxed Clone Space");
    printf("Seed                : %llu\n", (unsigned long long)sim->initial_seed);
    printf("======================================\n");
}

int main(int argc, char **argv) {
    CliOptions opts;
    char err_buf[160];
    CliParseResult res = parse_cli_args(argc, argv, &opts, err_buf, sizeof(err_buf));

    if (res == CLI_HELP) {
        print_cli_usage(stdout, argv[0]);
        return 0;
    }
    if (res == CLI_ERROR) {
        fprintf(stderr, "Error: %s\n\n", err_buf);
        print_cli_usage(stderr, argv[0]);
        return 1;
    }

    int init_p = opts.producers;
    int init_c = opts.consumers;

    if (!opts.has_producers || !opts.has_consumers) {
        printf("===================================================\n");
        printf("  2D Ecosystem Simulator (24x80 = %d cells)\n", MAX_CELLS);
        printf("  Producers (* + ! .) vs. Consumers (C c @)\n");
        printf("===================================================\n");
    }

    if (!opts.has_producers) {
        int max_p = opts.has_consumers ? (MAX_CELLS - init_c) : MAX_CELLS;
        char prompt[96];
        snprintf(prompt, sizeof(prompt), "Enter initial Producers (0..%d): ", max_p);
        if (!prompt_int_in_range(stdin, stdout, prompt, 0, max_p, &init_p)) {
            printf("\nEOF received. Exiting safely.\n");
            return 0;
        }
    }

    if (!opts.has_consumers) {
        int max_c = MAX_CELLS - init_p;
        char prompt[96];
        snprintf(prompt, sizeof(prompt), "Enter initial Consumers (0..%d): ", max_c);
        if (!prompt_int_in_range(stdin, stdout, prompt, 0, max_c, &init_c)) {
            printf("\nEOF received. Exiting safely.\n");
            return 0;
        }
    }

    uint64_t seed = opts.has_seed
        ? opts.seed
        : ((uint64_t)time(NULL) ^ ((uint64_t)(uintptr_t)&opts >> 3));

    Sim sim;
    SimConfig cfg = sim_default_config(seed);
    cfg.random_walk_mode = opts.random_walk;
    cfg.strict_clone_space = opts.strict_clone_space;

    if (!sim_init(&sim, init_p, init_c, &cfg)) {
        fprintf(stderr, "Error: Failed to initialize simulation.\n");
        return 1;
    }

    if (!ui_init()) {
        fprintf(stderr, "Error: Failed to initialize curses terminal UI.\n");
        return 1;
    }

    /* Register after ui_init() so Windows LIFO Ctrl handler runs before PDCurses */
    install_signal_handlers();

    char event_msg[128];
    if (init_p == 0 && init_c == 0) {
        snprintf(event_msg, sizeof(event_msg),
                 "Empty sandbox ready. Press p/c/b to add organisms!");
    } else {
        snprintf(event_msg, sizeof(event_msg),
                 "Started (P=%d, C=%d, Seed=%llu). Press Space to pause.",
                 init_p, init_c, (unsigned long long)seed);
    }

    UiViewState view;
    view.paused = false;
    view.speed_ms = clamp_speed(opts.speed_ms);
    view.event_msg = event_msg;

    int elapsed_ms = 0;
    bool running = true;
    bool dirty = true;

    while (running && !g_quit_requested) {
        /* Drain all queued key events in this 20ms slice */
        UiAction act;
        while ((act = ui_poll_action()) != UI_KEY_NONE) {
            dirty = true;
            switch (act) {
                case UI_KEY_RESIZE:
                    ui_handle_resize();
                    break;
                case UI_KEY_QUIT:
                    running = false;
                    break;
                case UI_KEY_PAUSE:
                    view.paused = !view.paused;
                    if (view.paused) {
                        snprintf(event_msg, sizeof(event_msg),
                                 "Paused (press n to step 1 tick)");
                    } else {
                        snprintf(event_msg, sizeof(event_msg), "Resumed");
                    }
                    break;
                case UI_KEY_STEP:
                    view.paused = true;
                    sim_step(&sim);
                    elapsed_ms = 0;
                    snprintf(event_msg, sizeof(event_msg),
                             "Single step -> Tick %llu", (unsigned long long)sim.tick);
                    break;
                case UI_KEY_SPEED_UP:
                    view.speed_ms = clamp_speed(view.speed_ms - SPEED_STEP_MS);
                    snprintf(event_msg, sizeof(event_msg),
                             "Speed up: %d ms/tick", view.speed_ms);
                    break;
                case UI_KEY_SPEED_DOWN:
                    view.speed_ms = clamp_speed(view.speed_ms + SPEED_STEP_MS);
                    snprintf(event_msg, sizeof(event_msg),
                             "Slow down: %d ms/tick", view.speed_ms);
                    break;
                case UI_KEY_ADD_P1:
                    if (sim_spawn_random(&sim, CELL_PRODUCER)) {
                        snprintf(event_msg, sizeof(event_msg), "Added +1 Producer");
                    } else {
                        snprintf(event_msg, sizeof(event_msg), "Map is full! Cannot add Producer.");
                    }
                    break;
                case UI_KEY_ADD_P10: {
                    int n = sim_spawn_random_batch(&sim, CELL_PRODUCER, 10);
                    if (n > 0) {
                        snprintf(event_msg, sizeof(event_msg), "Added +%d Producers", n);
                    } else {
                        snprintf(event_msg, sizeof(event_msg), "Map is full! Cannot add Producers.");
                    }
                    break;
                }
                case UI_KEY_ADD_C1:
                    if (sim_spawn_random(&sim, CELL_CONSUMER)) {
                        snprintf(event_msg, sizeof(event_msg), "Added +1 Consumer");
                    } else {
                        snprintf(event_msg, sizeof(event_msg), "Map is full! Cannot add Consumer.");
                    }
                    break;
                case UI_KEY_ADD_C10: {
                    int n = sim_spawn_random_batch(&sim, CELL_CONSUMER, 10);
                    if (n > 0) {
                        snprintf(event_msg, sizeof(event_msg), "Added +%d Consumers", n);
                    } else {
                        snprintf(event_msg, sizeof(event_msg), "Map is full! Cannot add Consumers.");
                    }
                    break;
                }
                case UI_KEY_TOGGLE_MODE: {
                    bool rw = sim_toggle_random_walk(&sim);
                    snprintf(event_msg, sizeof(event_msg),
                             "Consumer mode switched to %s",
                             rw ? "RAND (Pure Random Walk)" : "HUNT (Predator Hunt)");
                    break;
                }
                case UI_KEY_ADD_WALL: {
                    int n = sim_place_random_wall(&sim, WALL_MAX_LEN);
                    if (n > 0) {
                        snprintf(event_msg, sizeof(event_msg),
                                 "God Wall: placed %d stone blocks", n);
                    } else {
                        snprintf(event_msg, sizeof(event_msg),
                                 "Map is full! Cannot place wall.");
                    }
                    break;
                }
                case UI_KEY_CLEAR_WALLS: {
                    int n = sim_clear_walls(&sim);
                    if (n > 0) {
                        snprintf(event_msg, sizeof(event_msg),
                                 "Cleared %d stone blocks", n);
                    } else {
                        snprintf(event_msg, sizeof(event_msg),
                                 "No walls to clear");
                    }
                    break;
                }
                case UI_KEY_GOD_RAIN: {
                    int n = sim_god_rain(&sim);
                    if (n > 0) {
                        snprintf(event_msg, sizeof(event_msg),
                                 "God Rain: +%d Producers spawned!", n);
                    } else {
                        snprintf(event_msg, sizeof(event_msg),
                                 "Map is full! God Rain had no empty space.");
                    }
                    break;
                }
                case UI_KEY_GOD_PLAGUE: {
                    int k = sim_god_plague(&sim);
                    if (k > 0) {
                        snprintf(event_msg, sizeof(event_msg),
                                 "God Plague: removed %d Consumers (-50%%)", k);
                    } else {
                        snprintf(event_msg, sizeof(event_msg),
                                 "Plague skipped: <= 1 Consumer remains.");
                    }
                    break;
                }
                case UI_KEY_RESET:
                    sim_reset(&sim);
                    elapsed_ms = 0;
                    snprintf(event_msg, sizeof(event_msg),
                             "Reset to P=%d, C=%d (walls & chart cleared)",
                             sim.init_producers, sim.init_consumers);
                    break;
                default:
                    break;
            }
            if (!running) {
                break;
            }
        }

        if (!running || g_quit_requested) {
            break;
        }

        bool extinct = (sim.producer_count == 0 && sim.consumer_count == 0);
        if (!view.paused && !extinct && elapsed_ms >= view.speed_ms) {
            sim_step(&sim);
            elapsed_ms = 0;
            dirty = true;
            if (sim.producer_count == 0 && sim.consumer_count == 0) {
                snprintf(event_msg, sizeof(event_msg),
                         "Ecosystem extinct at Tick %llu! Press p/c/b to revive or r to reset.",
                         (unsigned long long)sim.tick);
            }
        }

        if (dirty) {
            ui_render(&sim, &view);
            dirty = false;
        }

        ui_sleep_ms(POLL_SLICE_MS);
        if (!view.paused && !extinct) {
            elapsed_ms += POLL_SLICE_MS;
        }
    }

    ui_cleanup();
    print_final_summary(&sim);
    return 0;
}

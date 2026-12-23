#ifndef ECO_SIM_H
#define ECO_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GRID_ROWS             24
#define GRID_COLS             80
#define MAX_CELLS             (GRID_ROWS * GRID_COLS)
#define HISTORY_LEN           60

#define PRODUCER_BREED_TICKS  4
#define CONSUMER_STARVE_TICKS 4

#define WALL_MAX_LEN          12
#define RAIN_SPAWN_COUNT      50

#define SPEED_MIN_MS          50
#define SPEED_MAX_MS          2000
#define SPEED_DEFAULT_MS      250

/* 8-neighbor offsets matching Slide 2:
 * 0:TL, 1:U, 2:TR, 3:R, 4:BR, 5:D, 6:BL, 7:L
 */
extern const int DIR_DR[8];
extern const int DIR_DC[8];

typedef enum {
    CELL_EMPTY    = 0,
    CELL_PRODUCER = 1,
    CELL_CONSUMER = 2,
    CELL_WALL     = 3
} CellType;

typedef struct {
    uint8_t type;  /* CellType */
    int16_t index; /* Index in producers[] or consumers[]; -1 for empty/wall */
} GridCell;

typedef struct {
    uint8_t  r;
    uint8_t  c;
    uint8_t  timer;       /* Producer: breed_timer; Consumer: starve_timer */
    uint16_t age;
    uint16_t eaten_count; /* Consumer only */
    uint64_t last_tick;
} Entity;

typedef struct {
    uint16_t producers;
    uint16_t consumers;
} HistoryPoint;

typedef struct {
    uint64_t seed;
    bool     random_walk_mode;
    bool     strict_clone_space;
} SimConfig;

typedef struct {
    uint64_t total_producers_born;
    uint64_t total_consumers_born;
    uint64_t total_eaten;
    uint64_t total_starved;
    uint64_t total_failed_clones;
} SimStats;

typedef struct {
    GridCell     grid[GRID_ROWS][GRID_COLS];
    Entity       producers[MAX_CELLS];
    int          producer_count;
    Entity       consumers[MAX_CELLS];
    int          consumer_count;

    uint16_t     empty_cells[MAX_CELLS];
    int16_t      pos_in_empty[MAX_CELLS];
    int          empty_count;
    int          wall_count;

    HistoryPoint history[HISTORY_LEN];
    int          history_head;
    int          history_count;

    uint64_t     tick;
    uint64_t     rng_state;
    uint64_t     initial_seed;

    int          init_producers;
    int          init_consumers;
    bool         random_walk_mode;
    bool         strict_clone_space;

    SimStats     stats;
} Sim;

/* Default configuration helper */
SimConfig sim_default_config(uint64_t seed);

/* Initialization and reset */
bool sim_init(Sim *sim, int init_p, int init_c, const SimConfig *cfg);
void sim_reset(Sim *sim);

/* Advance simulation by one tick */
void sim_step(Sim *sim);

/* Deterministic placement/removal helpers (for tests and internal setup) */
bool sim_in_bounds(int r, int c);
bool sim_place_producer_at(Sim *sim, int r, int c, uint8_t timer);
bool sim_place_consumer_at(Sim *sim, int r, int c, uint8_t timer);
bool sim_place_wall_at(Sim *sim, int r, int c);
bool sim_remove_cell_at(Sim *sim, int r, int c);

/* Runtime spawning & God Mode actions */
bool sim_spawn_random(Sim *sim, CellType type);
int  sim_spawn_random_batch(Sim *sim, CellType type, int count);
int  sim_place_random_wall(Sim *sim, int max_len);
int  sim_clear_walls(Sim *sim);
int  sim_god_rain(Sim *sim);
int  sim_god_plague(Sim *sim);
bool sim_toggle_random_walk(Sim *sim);

/* Query helpers for UI & analytics */
bool sim_producer_has_adjacent_consumer(const Sim *sim, int r, int c);
bool sim_producer_is_trapped(const Sim *sim, int r, int c);
bool sim_get_history(const Sim *sim, int offset_from_oldest, HistoryPoint *out);

/* PRNG utility */
uint64_t sim_rng_next(Sim *sim);

/* Debug / verification invariant checker */
bool sim_check_invariants(const Sim *sim);

#endif /* ECO_SIM_H */

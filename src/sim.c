#include "sim.h"

#include <string.h>

#define RNG_FALLBACK_STATE 0x9E3779B97F4A7C15ULL

const int DIR_DR[8] = { -1, -1, -1,  0,  1,  1,  1,  0 };
const int DIR_DC[8] = { -1,  0,  1,  1,  1,  0, -1, -1 };

static uint64_t splitmix64_next(uint64_t *state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

static void rng_seed(Sim *sim, uint64_t seed) {
    uint64_t sm = seed;
    uint64_t st = splitmix64_next(&sm);
    if (st == 0) {
        st = RNG_FALLBACK_STATE;
    }
    sim->rng_state = st;
}

uint64_t sim_rng_next(Sim *sim) {
    uint64_t x = sim->rng_state;
    if (x == 0) {
        x = RNG_FALLBACK_STATE;
    }
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    sim->rng_state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static int rng_range(Sim *sim, int bound) {
    if (bound <= 1) {
        return 0;
    }
    uint64_t b = (uint64_t)bound;
    uint64_t threshold = (0ULL - b) % b;
    uint64_t v;
    do {
        v = sim_rng_next(sim);
    } while (v < threshold);
    return (int)(v % b);
}

static inline uint16_t cell_id(int r, int c) {
    return (uint16_t)(r * GRID_COLS + c);
}

bool sim_in_bounds(int r, int c) {
    return r >= 0 && r < GRID_ROWS && c >= 0 && c < GRID_COLS;
}

static void empty_pool_add(Sim *sim, int r, int c) {
    uint16_t id = cell_id(r, c);
    int pos = sim->empty_count++;
    sim->empty_cells[pos] = id;
    sim->pos_in_empty[id] = (int16_t)pos;
}

static void empty_pool_remove(Sim *sim, int r, int c) {
    uint16_t id = cell_id(r, c);
    int pos = sim->pos_in_empty[id];
    int last_pos = --sim->empty_count;
    if (pos != last_pos) {
        uint16_t moved_id = sim->empty_cells[last_pos];
        sim->empty_cells[pos] = moved_id;
        sim->pos_in_empty[moved_id] = (int16_t)pos;
    }
    sim->pos_in_empty[id] = -1;
}

static bool spawn_producer_internal(Sim *sim, int r, int c, uint8_t timer, uint64_t last_tick) {
    if (!sim_in_bounds(r, c) || sim->grid[r][c].type != CELL_EMPTY) {
        return false;
    }
    if (sim->producer_count >= MAX_CELLS) {
        return false;
    }
    empty_pool_remove(sim, r, c);
    int idx = sim->producer_count++;
    sim->producers[idx].r = (uint8_t)r;
    sim->producers[idx].c = (uint8_t)c;
    sim->producers[idx].timer = (timer > PRODUCER_BREED_TICKS) ? PRODUCER_BREED_TICKS : timer;
    sim->producers[idx].age = 0;
    sim->producers[idx].eaten_count = 0;
    sim->producers[idx].last_tick = last_tick;

    sim->grid[r][c].type = CELL_PRODUCER;
    sim->grid[r][c].index = (int16_t)idx;
    return true;
}

static bool spawn_consumer_internal(Sim *sim, int r, int c, uint8_t timer, uint64_t last_tick) {
    if (!sim_in_bounds(r, c) || sim->grid[r][c].type != CELL_EMPTY) {
        return false;
    }
    if (sim->consumer_count >= MAX_CELLS) {
        return false;
    }
    empty_pool_remove(sim, r, c);
    int idx = sim->consumer_count++;
    sim->consumers[idx].r = (uint8_t)r;
    sim->consumers[idx].c = (uint8_t)c;
    sim->consumers[idx].timer = (timer >= CONSUMER_STARVE_TICKS) ? (CONSUMER_STARVE_TICKS - 1) : timer;
    sim->consumers[idx].age = 0;
    sim->consumers[idx].eaten_count = 0;
    sim->consumers[idx].last_tick = last_tick;

    sim->grid[r][c].type = CELL_CONSUMER;
    sim->grid[r][c].index = (int16_t)idx;
    return true;
}

static void remove_producer_at(Sim *sim, int idx) {
    Entity dead = sim->producers[idx];
    sim->grid[dead.r][dead.c].type = CELL_EMPTY;
    sim->grid[dead.r][dead.c].index = -1;
    empty_pool_add(sim, dead.r, dead.c);

    int last = --sim->producer_count;
    if (idx != last) {
        Entity moved = sim->producers[last];
        sim->producers[idx] = moved;
        sim->grid[moved.r][moved.c].index = (int16_t)idx;
    }
}

static void remove_consumer_at(Sim *sim, int idx) {
    Entity dead = sim->consumers[idx];
    sim->grid[dead.r][dead.c].type = CELL_EMPTY;
    sim->grid[dead.r][dead.c].index = -1;
    empty_pool_add(sim, dead.r, dead.c);

    int last = --sim->consumer_count;
    if (idx != last) {
        Entity moved = sim->consumers[last];
        sim->consumers[idx] = moved;
        sim->grid[moved.r][moved.c].index = (int16_t)idx;
    }
}

static void move_entity_to_empty(Sim *sim, CellType type, int idx, int nr, int nc) {
    Entity *e = (type == CELL_PRODUCER) ? &sim->producers[idx] : &sim->consumers[idx];
    int old_r = e->r;
    int old_c = e->c;

    sim->grid[old_r][old_c].type = CELL_EMPTY;
    sim->grid[old_r][old_c].index = -1;
    empty_pool_add(sim, old_r, old_c);

    empty_pool_remove(sim, nr, nc);
    sim->grid[nr][nc].type = (uint8_t)type;
    sim->grid[nr][nc].index = (int16_t)idx;
    e->r = (uint8_t)nr;
    e->c = (uint8_t)nc;
}

static void record_history(Sim *sim) {
    sim->history[sim->history_head].producers = (uint16_t)sim->producer_count;
    sim->history[sim->history_head].consumers = (uint16_t)sim->consumer_count;
    sim->history_head = (sim->history_head + 1) % HISTORY_LEN;
    if (sim->history_count < HISTORY_LEN) {
        sim->history_count++;
    }
}

SimConfig sim_default_config(uint64_t seed) {
    SimConfig cfg;
    cfg.seed = seed;
    cfg.random_walk_mode = false;
    cfg.strict_clone_space = true;
    return cfg;
}

static void clear_world_state(Sim *sim) {
    sim->producer_count = 0;
    sim->consumer_count = 0;
    sim->wall_count = 0;
    sim->empty_count = MAX_CELLS;
    sim->history_head = 0;
    sim->history_count = 0;
    sim->tick = 0;
    memset(&sim->stats, 0, sizeof(sim->stats));
    memset(sim->history, 0, sizeof(sim->history));

    for (int r = 0; r < GRID_ROWS; r++) {
        for (int c = 0; c < GRID_COLS; c++) {
            uint16_t id = cell_id(r, c);
            sim->grid[r][c].type = CELL_EMPTY;
            sim->grid[r][c].index = -1;
            sim->empty_cells[id] = id;
            sim->pos_in_empty[id] = (int16_t)id;
        }
    }
}

bool sim_init(Sim *sim, int init_p, int init_c, const SimConfig *cfg) {
    if (sim == NULL) {
        return false;
    }
    if (init_p < 0 || init_c < 0 || init_p > MAX_CELLS || init_c > MAX_CELLS - init_p) {
        return false;
    }

    memset(sim, 0, sizeof(*sim));

    SimConfig eff = (cfg != NULL) ? *cfg : sim_default_config(1ULL);
    sim->initial_seed = eff.seed;
    sim->init_producers = init_p;
    sim->init_consumers = init_c;
    sim->random_walk_mode = eff.random_walk_mode;
    sim->strict_clone_space = eff.strict_clone_space;

    rng_seed(sim, eff.seed);
    clear_world_state(sim);

    for (int i = 0; i < init_p; i++) {
        sim_spawn_random(sim, CELL_PRODUCER);
    }
    for (int i = 0; i < init_c; i++) {
        sim_spawn_random(sim, CELL_CONSUMER);
    }
    return true;
}

void sim_reset(Sim *sim) {
    if (sim == NULL) {
        return;
    }
    uint64_t next_seed = sim_rng_next(sim);
    int init_p = sim->init_producers;
    int init_c = sim->init_consumers;
    bool random_walk = sim->random_walk_mode;
    bool strict_clone = sim->strict_clone_space;

    SimConfig cfg;
    cfg.seed = next_seed;
    cfg.random_walk_mode = random_walk;
    cfg.strict_clone_space = strict_clone;
    sim_init(sim, init_p, init_c, &cfg);
}

bool sim_place_producer_at(Sim *sim, int r, int c, uint8_t timer) {
    if (sim == NULL) {
        return false;
    }
    return spawn_producer_internal(sim, r, c, timer, sim->tick);
}

bool sim_place_consumer_at(Sim *sim, int r, int c, uint8_t timer) {
    if (sim == NULL) {
        return false;
    }
    return spawn_consumer_internal(sim, r, c, timer, sim->tick);
}

bool sim_place_wall_at(Sim *sim, int r, int c) {
    if (sim == NULL || !sim_in_bounds(r, c) || sim->grid[r][c].type != CELL_EMPTY) {
        return false;
    }
    empty_pool_remove(sim, r, c);
    sim->grid[r][c].type = CELL_WALL;
    sim->grid[r][c].index = -1;
    sim->wall_count++;
    return true;
}

bool sim_remove_cell_at(Sim *sim, int r, int c) {
    if (sim == NULL || !sim_in_bounds(r, c)) {
        return false;
    }
    GridCell cell = sim->grid[r][c];
    if (cell.type == CELL_PRODUCER) {
        remove_producer_at(sim, cell.index);
        return true;
    }
    if (cell.type == CELL_CONSUMER) {
        remove_consumer_at(sim, cell.index);
        return true;
    }
    if (cell.type == CELL_WALL) {
        sim->grid[r][c].type = CELL_EMPTY;
        sim->grid[r][c].index = -1;
        empty_pool_add(sim, r, c);
        sim->wall_count--;
        return true;
    }
    return false;
}

bool sim_spawn_random(Sim *sim, CellType type) {
    if (sim == NULL || sim->empty_count <= 0) {
        return false;
    }
    if (type != CELL_PRODUCER && type != CELL_CONSUMER) {
        return false;
    }
    int pick = rng_range(sim, sim->empty_count);
    uint16_t id = sim->empty_cells[pick];
    int r = id / GRID_COLS;
    int c = id % GRID_COLS;
    if (type == CELL_PRODUCER) {
        return spawn_producer_internal(sim, r, c, 0, sim->tick);
    }
    return spawn_consumer_internal(sim, r, c, 0, sim->tick);
}

int sim_spawn_random_batch(Sim *sim, CellType type, int count) {
    if (sim == NULL || count <= 0) {
        return 0;
    }
    int spawned = 0;
    for (int i = 0; i < count; i++) {
        if (!sim_spawn_random(sim, type)) {
            break;
        }
        spawned++;
    }
    return spawned;
}

int sim_place_random_wall(Sim *sim, int max_len) {
    static const int CARD_DR[4] = { 0,  0,  1, -1 };
    static const int CARD_DC[4] = { 1, -1,  0,  0 };

    if (sim == NULL || max_len <= 0 || sim->empty_count <= 0) {
        return 0;
    }
    int pick = rng_range(sim, sim->empty_count);
    uint16_t start_id = sim->empty_cells[pick];
    int r = start_id / GRID_COLS;
    int c = start_id % GRID_COLS;

    int dir = rng_range(sim, 4);
    int placed = 0;
    for (int step = 0; step < max_len; step++) {
        if (!sim_in_bounds(r, c) || sim->grid[r][c].type != CELL_EMPTY) {
            break;
        }
        if (!sim_place_wall_at(sim, r, c)) {
            break;
        }
        placed++;
        r += CARD_DR[dir];
        c += CARD_DC[dir];
    }
    return placed;
}

int sim_clear_walls(Sim *sim) {
    if (sim == NULL || sim->wall_count == 0) {
        return 0;
    }
    int cleared = 0;
    for (int r = 0; r < GRID_ROWS; r++) {
        for (int c = 0; c < GRID_COLS; c++) {
            if (sim->grid[r][c].type == CELL_WALL) {
                sim->grid[r][c].type = CELL_EMPTY;
                sim->grid[r][c].index = -1;
                empty_pool_add(sim, r, c);
                sim->wall_count--;
                cleared++;
            }
        }
    }
    return cleared;
}

int sim_god_rain(Sim *sim) {
    return sim_spawn_random_batch(sim, CELL_PRODUCER, RAIN_SPAWN_COUNT);
}

int sim_god_plague(Sim *sim) {
    if (sim == NULL || sim->consumer_count <= 1) {
        return 0;
    }
    int kill_count = sim->consumer_count / 2;
    for (int k = 0; k < kill_count; k++) {
        int idx = rng_range(sim, sim->consumer_count);
        remove_consumer_at(sim, idx);
    }
    return kill_count;
}

bool sim_toggle_random_walk(Sim *sim) {
    if (sim == NULL) {
        return false;
    }
    sim->random_walk_mode = !sim->random_walk_mode;
    return sim->random_walk_mode;
}

static void step_one_producer(Sim *sim, int idx) {
    Entity *p = &sim->producers[idx];
    if (p->age < UINT16_MAX) {
        p->age++;
    }
    if (p->timer < PRODUCER_BREED_TICKS) {
        p->timer++;
    }

    int empty_dirs[8];
    int k = 0;
    for (int d = 0; d < 8; d++) {
        int nr = p->r + DIR_DR[d];
        int nc = p->c + DIR_DC[d];
        if (sim_in_bounds(nr, nc) && sim->grid[nr][nc].type == CELL_EMPTY) {
            empty_dirs[k++] = d;
        }
    }

    if (p->timer >= PRODUCER_BREED_TICKS) {
        if (k == 0) {
            return; /* Trapped: cannot breed or move; timer stays saturated at 4 */
        }
        int dir = empty_dirs[rng_range(sim, k)];
        int old_r = p->r;
        int old_c = p->c;
        int nr = old_r + DIR_DR[dir];
        int nc = old_c + DIR_DC[dir];

        move_entity_to_empty(sim, CELL_PRODUCER, idx, nr, nc);
        p->timer = 0;

        if (spawn_producer_internal(sim, old_r, old_c, 0, sim->tick)) {
            sim->stats.total_producers_born++;
        }
    } else if (k >= 1) {
        int dir = empty_dirs[rng_range(sim, k)];
        int nr = p->r + DIR_DR[dir];
        int nc = p->c + DIR_DC[dir];
        move_entity_to_empty(sim, CELL_PRODUCER, idx, nr, nc);
    }
}

static bool try_spawn_consumer_adjacent(Sim *sim, int r, int c, int exclude_r, int exclude_c) {
    int empty_dirs[8];
    int k = 0;
    for (int d = 0; d < 8; d++) {
        int nr = r + DIR_DR[d];
        int nc = c + DIR_DC[d];
        if (!sim_in_bounds(nr, nc)) {
            continue;
        }
        if (nr == exclude_r && nc == exclude_c) {
            continue;
        }
        if (sim->grid[nr][nc].type == CELL_EMPTY) {
            empty_dirs[k++] = d;
        }
    }
    if (k == 0) {
        sim->stats.total_failed_clones++;
        return false;
    }
    int dir = empty_dirs[rng_range(sim, k)];
    int nr = r + DIR_DR[dir];
    int nc = c + DIR_DC[dir];
    if (spawn_consumer_internal(sim, nr, nc, 0, sim->tick)) {
        sim->stats.total_consumers_born++;
        return true;
    }
    sim->stats.total_failed_clones++;
    return false;
}

static bool step_one_consumer(Sim *sim, int idx) {
    Entity *c = &sim->consumers[idx];
    if (c->age < UINT16_MAX) {
        c->age++;
    }

    int prod_dirs[8];
    int empty_dirs[8];
    int valid_dirs[8];
    int pk = 0;
    int ek = 0;
    int vk = 0;

    for (int d = 0; d < 8; d++) {
        int nr = c->r + DIR_DR[d];
        int nc = c->c + DIR_DC[d];
        if (!sim_in_bounds(nr, nc)) {
            continue;
        }
        uint8_t cell_type = sim->grid[nr][nc].type;
        if (cell_type == CELL_PRODUCER) {
            prod_dirs[pk++] = d;
            valid_dirs[vk++] = d;
        } else if (cell_type == CELL_EMPTY) {
            empty_dirs[ek++] = d;
            valid_dirs[vk++] = d;
        }
    }

    int chosen_dir = -1;
    bool ate = false;

    if (!sim->random_walk_mode) {
        if (pk > 0) {
            chosen_dir = prod_dirs[rng_range(sim, pk)];
            ate = true;
        } else if (ek > 0) {
            chosen_dir = empty_dirs[rng_range(sim, ek)];
        }
    } else {
        if (vk > 0) {
            chosen_dir = valid_dirs[rng_range(sim, vk)];
            int nr = c->r + DIR_DR[chosen_dir];
            int nc = c->c + DIR_DC[chosen_dir];
            ate = (sim->grid[nr][nc].type == CELL_PRODUCER);
        }
    }

    if (ate) {
        int old_r = c->r;
        int old_c = c->c;
        int nr = old_r + DIR_DR[chosen_dir];
        int nc = old_c + DIR_DC[chosen_dir];

        int prod_idx = sim->grid[nr][nc].index;
        remove_producer_at(sim, prod_idx);

        move_entity_to_empty(sim, CELL_CONSUMER, idx, nr, nc);
        c->timer = 0;
        if (c->eaten_count < UINT16_MAX) {
            c->eaten_count++;
        }
        sim->stats.total_eaten++;

        int excl_r = sim->strict_clone_space ? old_r : -1;
        int excl_c = sim->strict_clone_space ? old_c : -1;
        try_spawn_consumer_adjacent(sim, nr, nc, excl_r, excl_c);
        return false;
    }

    c->timer++;
    if (c->timer >= CONSUMER_STARVE_TICKS) {
        sim->stats.total_starved++;
        remove_consumer_at(sim, idx);
        return true;
    }

    if (chosen_dir >= 0) {
        int nr = c->r + DIR_DR[chosen_dir];
        int nc = c->c + DIR_DC[chosen_dir];
        move_entity_to_empty(sim, CELL_CONSUMER, idx, nr, nc);
    }
    return false;
}

void sim_step(Sim *sim) {
    if (sim == NULL) {
        return;
    }
    sim->tick++;

    /* 1. Update all producers */
    int i = 0;
    while (i < sim->producer_count) {
        if (sim->producers[i].last_tick == sim->tick) {
            i++;
            continue;
        }
        sim->producers[i].last_tick = sim->tick;
        step_one_producer(sim, i);
        i++;
    }

    /* 2. Update all consumers (forward swap-remove loop) */
    i = 0;
    while (i < sim->consumer_count) {
        if (sim->consumers[i].last_tick == sim->tick) {
            i++;
            continue;
        }
        sim->consumers[i].last_tick = sim->tick;
        bool died = step_one_consumer(sim, i);
        if (!died) {
            i++;
        }
    }

    /* 3. Record tick snapshot into history ring buffer */
    record_history(sim);
}

bool sim_producer_has_adjacent_consumer(const Sim *sim, int r, int c) {
    if (sim == NULL || !sim_in_bounds(r, c)) {
        return false;
    }
    for (int d = 0; d < 8; d++) {
        int nr = r + DIR_DR[d];
        int nc = c + DIR_DC[d];
        if (sim_in_bounds(nr, nc) && sim->grid[nr][nc].type == CELL_CONSUMER) {
            return true;
        }
    }
    return false;
}

bool sim_producer_is_trapped(const Sim *sim, int r, int c) {
    if (sim == NULL || !sim_in_bounds(r, c)) {
        return false;
    }
    for (int d = 0; d < 8; d++) {
        int nr = r + DIR_DR[d];
        int nc = c + DIR_DC[d];
        if (sim_in_bounds(nr, nc) && sim->grid[nr][nc].type == CELL_EMPTY) {
            return false;
        }
    }
    return true;
}

bool sim_get_history(const Sim *sim, int offset_from_oldest, HistoryPoint *out) {
    if (sim == NULL || out == NULL) {
        return false;
    }
    if (offset_from_oldest < 0 || offset_from_oldest >= sim->history_count) {
        return false;
    }
    int idx = (sim->history_head - sim->history_count + offset_from_oldest + HISTORY_LEN) % HISTORY_LEN;
    *out = sim->history[idx];
    return true;
}

bool sim_check_invariants(const Sim *sim) {
    if (sim == NULL) {
        return false;
    }
    if (sim->producer_count < 0 || sim->consumer_count < 0 ||
        sim->wall_count < 0 || sim->empty_count < 0) {
        return false;
    }
    if (sim->producer_count + sim->consumer_count + sim->wall_count + sim->empty_count != MAX_CELLS) {
        return false;
    }
    if (sim->history_count < 0 || sim->history_count > HISTORY_LEN) {
        return false;
    }
    if (sim->history_head < 0 || sim->history_head >= HISTORY_LEN) {
        return false;
    }
    if (sim->rng_state == 0) {
        return false;
    }

    int count_empty = 0;
    int count_prod = 0;
    int count_cons = 0;
    int count_wall = 0;

    for (int r = 0; r < GRID_ROWS; r++) {
        for (int c = 0; c < GRID_COLS; c++) {
            uint16_t id = cell_id(r, c);
            GridCell cell = sim->grid[r][c];
            int16_t epos = sim->pos_in_empty[id];

            switch (cell.type) {
                case CELL_EMPTY:
                    if (cell.index != -1) {
                        return false;
                    }
                    if (epos < 0 || epos >= sim->empty_count || sim->empty_cells[epos] != id) {
                        return false;
                    }
                    count_empty++;
                    break;
                case CELL_PRODUCER:
                    if (epos != -1) {
                        return false;
                    }
                    if (cell.index < 0 || cell.index >= sim->producer_count) {
                        return false;
                    }
                    if (sim->producers[cell.index].r != r || sim->producers[cell.index].c != c) {
                        return false;
                    }
                    count_prod++;
                    break;
                case CELL_CONSUMER:
                    if (epos != -1) {
                        return false;
                    }
                    if (cell.index < 0 || cell.index >= sim->consumer_count) {
                        return false;
                    }
                    if (sim->consumers[cell.index].r != r || sim->consumers[cell.index].c != c) {
                        return false;
                    }
                    count_cons++;
                    break;
                case CELL_WALL:
                    if (cell.index != -1 || epos != -1) {
                        return false;
                    }
                    count_wall++;
                    break;
                default:
                    return false;
            }
        }
    }

    if (count_empty != sim->empty_count || count_prod != sim->producer_count ||
        count_cons != sim->consumer_count || count_wall != sim->wall_count) {
        return false;
    }

    for (int i = 0; i < sim->producer_count; i++) {
        Entity p = sim->producers[i];
        if (!sim_in_bounds(p.r, p.c)) {
            return false;
        }
        if (sim->grid[p.r][p.c].type != CELL_PRODUCER || sim->grid[p.r][p.c].index != i) {
            return false;
        }
        if (p.timer > PRODUCER_BREED_TICKS) {
            return false;
        }
    }

    for (int i = 0; i < sim->consumer_count; i++) {
        Entity c = sim->consumers[i];
        if (!sim_in_bounds(c.r, c.c)) {
            return false;
        }
        if (sim->grid[c.r][c.c].type != CELL_CONSUMER || sim->grid[c.r][c.c].index != i) {
            return false;
        }
        if (c.timer >= CONSUMER_STARVE_TICKS) {
            return false;
        }
    }

    for (int i = 0; i < sim->empty_count; i++) {
        uint16_t id = sim->empty_cells[i];
        if (id >= MAX_CELLS) {
            return false;
        }
        if (sim->pos_in_empty[id] != i) {
            return false;
        }
        int r = id / GRID_COLS;
        int c = id % GRID_COLS;
        if (sim->grid[r][c].type != CELL_EMPTY) {
            return false;
        }
    }

    return true;
}

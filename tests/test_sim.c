#ifdef NDEBUG
#undef NDEBUG
#endif
#include "input.h"
#include "sim.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_init_and_invariants(void) {
    Sim sim;
    SimConfig cfg = sim_default_config(42ULL);

    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim.producer_count == 0 && sim.consumer_count == 0 && sim.empty_count == MAX_CELLS);
    assert(sim.tick == 0 && sim.history_count == 0);
    assert(sim_check_invariants(&sim));

    assert(sim_init(&sim, MAX_CELLS, 0, &cfg));
    assert(sim.producer_count == MAX_CELLS && sim.empty_count == 0);
    assert(sim_check_invariants(&sim));

    assert(sim_init(&sim, 0, MAX_CELLS, &cfg));
    assert(sim.consumer_count == MAX_CELLS && sim.empty_count == 0);
    assert(sim_check_invariants(&sim));

    assert(sim_init(&sim, 1000, 920, &cfg));
    assert(sim.producer_count == 1000 && sim.consumer_count == 920 && sim.empty_count == 0);
    assert(sim_check_invariants(&sim));

    /* Invalid parameters must be rejected */
    assert(!sim_init(NULL, 10, 10, &cfg));
    assert(!sim_init(&sim, -1, 0, &cfg));
    assert(!sim_init(&sim, 0, -1, &cfg));
    assert(!sim_init(&sim, MAX_CELLS + 1, 0, &cfg));
    assert(!sim_init(&sim, 1000, 921, &cfg));
}

static void test_directions_and_corners(void) {
    const int expected_dr[8] = { -1, -1, -1,  0,  1,  1,  1,  0 };
    const int expected_dc[8] = { -1,  0,  1,  1,  1,  0, -1, -1 };
    for (int d = 0; d < 8; d++) {
        assert(DIR_DR[d] == expected_dr[d]);
        assert(DIR_DC[d] == expected_dc[d]);
    }

    Sim sim;
    SimConfig cfg = sim_default_config(12345ULL);
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_producer_at(&sim, 0, 0, 0));
    assert(sim_place_producer_at(&sim, 0, GRID_COLS - 1, 0));
    assert(sim_place_producer_at(&sim, GRID_ROWS - 1, 0, 0));
    assert(sim_place_producer_at(&sim, GRID_ROWS - 1, GRID_COLS - 1, 0));
    assert(sim_check_invariants(&sim));

    for (int t = 0; t < 100; t++) {
        sim_step(&sim);
        assert(sim_check_invariants(&sim));
        for (int i = 0; i < sim.producer_count; i++) {
            assert(sim_in_bounds(sim.producers[i].r, sim.producers[i].c));
        }
    }
}

static void test_producer_breed_timing_and_saturation(void) {
    /* 1. Open map exact timing: Tick 1..3 count == 1; Tick 4 count == 2 */
    Sim sim;
    SimConfig cfg = sim_default_config(77ULL);
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_producer_at(&sim, 12, 40, 0));
    assert(sim_check_invariants(&sim));

    for (int t = 1; t <= 3; t++) {
        sim_step(&sim);
        assert(sim.tick == (uint64_t)t);
        assert(sim.producer_count == 1);
        assert(sim.producers[0].timer == (uint8_t)t);
        assert(sim.producers[0].age == (uint16_t)t);
        assert(sim_check_invariants(&sim));
    }

    /* Tick 4: breed into 2, neither acts twice */
    sim_step(&sim);
    assert(sim.tick == 4);
    assert(sim.producer_count == 2);
    assert(sim.stats.total_producers_born == 1);
    assert(sim.producers[0].timer == 0 && sim.producers[0].age == 4 && sim.producers[0].last_tick == 4);
    assert(sim.producers[1].timer == 0 && sim.producers[1].age == 0 && sim.producers[1].last_tick == 4);
    assert(sim_check_invariants(&sim));

    /* 2. Trapped producer for 300 ticks (>256): no uint8_t overflow, breeds on tick 301 when freed */
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_producer_at(&sim, 10, 10, 0));
    for (int d = 0; d < 8; d++) {
        assert(sim_place_wall_at(&sim, 10 + DIR_DR[d], 10 + DIR_DC[d]));
    }
    assert(sim_check_invariants(&sim));

    for (int t = 1; t <= 300; t++) {
        sim_step(&sim);
        assert(sim.producer_count == 1);
        assert(sim.producers[0].r == 10 && sim.producers[0].c == 10);
        if (t >= 4) {
            assert(sim.producers[0].timer == PRODUCER_BREED_TICKS);
        }
        assert(sim_check_invariants(&sim));
    }

    /* Remove one neighbor wall -> immediate breed on tick 301 */
    assert(sim_remove_cell_at(&sim, 10, 11));
    sim_step(&sim);
    assert(sim.producer_count == 2);
    assert(sim.producers[0].r == 10 && sim.producers[0].c == 11 && sim.producers[0].timer == 0);
    assert(sim.producers[1].r == 10 && sim.producers[1].c == 10 && sim.producers[1].timer == 0);
    assert(sim_check_invariants(&sim));
}

static void test_consumer_eat_clone_starve_and_swap_remove(void) {
    /* 1. Starvation exact timing: Tick 1..3 alive, Tick 4 dead */
    Sim sim;
    SimConfig cfg = sim_default_config(99ULL);
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_consumer_at(&sim, 12, 40, 0));

    for (int t = 1; t <= 3; t++) {
        sim_step(&sim);
        assert(sim.consumer_count == 1);
        assert(sim.consumers[0].timer == (uint8_t)t);
        assert(sim_check_invariants(&sim));
    }
    sim_step(&sim);
    assert(sim.consumer_count == 0);
    assert(sim.stats.total_starved == 1);
    assert(sim_check_invariants(&sim));

    /* 2. Consumer starving (timer==3) eats adjacent producer on Tick 4 -> survives & clones */
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_consumer_at(&sim, 10, 10, 3));
    assert(sim_place_producer_at(&sim, 10, 11, 0));
    /* Surround producer except consumer's side and one extra empty cell (10,12) so producer stays put */
    for (int d = 0; d < 8; d++) {
        int wr = 10 + DIR_DR[d];
        int wc = 11 + DIR_DC[d];
        if ((wr == 10 && wc == 10) || (wr == 10 && wc == 12)) {
            continue;
        }
        assert(sim_place_wall_at(&sim, wr, wc));
    }
    /* Block (10,12) with wall too? Wait: if producer has no empty neighbor, it stays at (10,11).
     * Leave (9,11) empty after producer? Actually if we surround consumer & producer carefully:
     * Let producer be trapped at (10,11) on tick 1? No, we need 1 empty neighbor around (10,11) for clone.
     * Even simpler: put walls around (10,11) except (10,10) [consumer] and (9,10) [empty, adjacent to BOTH].
     * Wait: if (9,10) is empty, producer moves to (9,10), which is STILL adjacent to consumer at (10,10)!
     */
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_consumer_at(&sim, 10, 10, 3));
    assert(sim_place_producer_at(&sim, 10, 11, 0));
    /* Block all neighbors of (10,11) except (9,10) which is also adjacent to (10,10) */
    for (int d = 0; d < 8; d++) {
        int wr = 10 + DIR_DR[d];
        int wc = 11 + DIR_DC[d];
        if ((wr == 10 && wc == 10) || (wr == 9 && wc == 10)) {
            continue;
        }
        assert(sim_place_wall_at(&sim, wr, wc));
    }
    sim_step(&sim);
    assert(sim.producer_count == 0);
    assert(sim.consumer_count == 2);
    assert(sim.stats.total_eaten == 1);
    assert(sim.stats.total_consumers_born == 1);
    assert(sim.stats.total_starved == 0);
    assert(sim.consumers[0].timer == 0 && sim.consumers[0].eaten_count == 1);
    assert(sim.consumers[1].timer == 0 && sim.consumers[1].age == 0);
    assert(sim_check_invariants(&sim));

    /* 3. Strict clone space failure: producer at (10,10) surrounded on 7 sides by walls,
     *    consumer at (10,9). Producer cannot move. Consumer eats (10,10), vacated (10,9)
     *    is excluded under strict_clone_space=true -> clone fails! */
    cfg = sim_default_config(101ULL);
    cfg.strict_clone_space = true;
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_producer_at(&sim, 10, 10, 0));
    assert(sim_place_consumer_at(&sim, 10, 9, 0));
    for (int d = 0; d < 8; d++) {
        int wr = 10 + DIR_DR[d];
        int wc = 10 + DIR_DC[d];
        if (wr == 10 && wc == 9) {
            continue;
        }
        assert(sim_place_wall_at(&sim, wr, wc));
    }
    sim_step(&sim);
    assert(sim.producer_count == 0);
    assert(sim.consumer_count == 1);
    assert(sim.consumers[0].r == 10 && sim.consumers[0].c == 10);
    assert(sim.stats.total_eaten == 1);
    assert(sim.stats.total_failed_clones == 1);
    assert(sim.stats.total_consumers_born == 0);
    assert(sim_check_invariants(&sim));

    /* Same setup with strict_clone_space=false -> clones into vacated (10,9) */
    cfg.strict_clone_space = false;
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_producer_at(&sim, 10, 10, 0));
    assert(sim_place_consumer_at(&sim, 10, 9, 0));
    for (int d = 0; d < 8; d++) {
        int wr = 10 + DIR_DR[d];
        int wc = 10 + DIR_DC[d];
        if (wr == 10 && wc == 9) {
            continue;
        }
        assert(sim_place_wall_at(&sim, wr, wc));
    }
    sim_step(&sim);
    assert(sim.producer_count == 0);
    assert(sim.consumer_count == 2);
    assert(sim.stats.total_eaten == 1);
    assert(sim.stats.total_failed_clones == 0);
    assert(sim.stats.total_consumers_born == 1);
    assert(sim_check_invariants(&sim));

    /* 4. Same-tick birth + death Swap-Remove interaction test:
     *    - consumers[0]: eats & clones -> appends newborn at tail consumers[3] (age 0, last_tick=1)
     *    - consumers[1]: starves & dies -> swaps newborn consumers[3] into index 1!
     *    - consumers[2]: isolated alive -> must execute once (age 1, timer 1)
     */
    cfg = sim_default_config(202ULL);
    cfg.strict_clone_space = false;
    assert(sim_init(&sim, 0, 0, &cfg));
    /* Consumer 0 at (2, 2) with trapped producer at (2, 3) */
    assert(sim_place_consumer_at(&sim, 2, 2, 0));
    assert(sim_place_producer_at(&sim, 2, 3, 0));
    for (int d = 0; d < 8; d++) {
        int wr = 2 + DIR_DR[d];
        int wc = 3 + DIR_DC[d];
        if (wr == 2 && wc == 2) {
            continue;
        }
        assert(sim_place_wall_at(&sim, wr, wc));
    }
    /* Consumer 1 at (10, 10) starving (timer=3) */
    assert(sim_place_consumer_at(&sim, 10, 10, 3));
    /* Consumer 2 at (20, 70) healthy (timer=0) */
    assert(sim_place_consumer_at(&sim, 20, 70, 0));

    sim_step(&sim);
    assert(sim.producer_count == 0);
    assert(sim.consumer_count == 3);
    assert(sim.stats.total_eaten == 1);
    assert(sim.stats.total_consumers_born == 1);
    assert(sim.stats.total_starved == 1);
    assert(sim_check_invariants(&sim));

    /* Verify exact ages:
     * - consumers[0] (original eater): age == 1, eaten_count == 1
     * - consumers[1] (swapped-in newborn): age == 0, timer == 0, last_tick == 1
     * - consumers[2] (original healthy): age == 1, timer == 1
     */
    assert(sim.consumers[0].age == 1 && sim.consumers[0].eaten_count == 1);
    assert(sim.consumers[1].age == 0 && sim.consumers[1].timer == 0 && sim.consumers[1].last_tick == 1);
    assert(sim.consumers[2].age == 1 && sim.consumers[2].timer == 1);

    /* Also test death at index 0 swapping an UN-STEPPED consumer from tail into index 0 */
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_consumer_at(&sim, 5, 5, 3));   /* index 0: dies */
    assert(sim_place_consumer_at(&sim, 15, 15, 0)); /* index 1: alive */
    assert(sim_place_consumer_at(&sim, 20, 60, 0)); /* index 2: swapped into 0, MUST still step! */
    sim_step(&sim);
    assert(sim.consumer_count == 2);
    assert(sim.consumers[0].age == 1 && sim.consumers[0].timer == 1 && sim.consumers[0].last_tick == 1);
    assert(sim.consumers[1].age == 1 && sim.consumers[1].timer == 1 && sim.consumers[1].last_tick == 1);
    assert(sim_check_invariants(&sim));

    /* 5. Producer moves BEFORE consumer in the same tick */
    cfg = sim_default_config(303ULL);
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_place_consumer_at(&sim, 10, 10, 0));
    assert(sim_place_producer_at(&sim, 10, 12, 0));
    /* Surround producer at (10,12) on all sides EXCEPT (10,11) so it MUST move to (10,11) */
    for (int d = 0; d < 8; d++) {
        int wr = 10 + DIR_DR[d];
        int wc = 12 + DIR_DC[d];
        if (wr == 10 && wc == 11) {
            continue;
        }
        assert(sim_place_wall_at(&sim, wr, wc));
    }
    /* On tick 1: producer moves (10,12)->(10,11), then consumer at (10,10) immediately eats (10,11) */
    sim_step(&sim);
    assert(sim.producer_count == 0);
    assert(sim.stats.total_eaten == 1);
    assert(sim.consumers[0].r == 10 && sim.consumers[0].c == 11);
    assert(sim_check_invariants(&sim));
}

static void test_full_map_spawn_and_reproducibility(void) {
    Sim s1, s2;
    SimConfig cfg = sim_default_config(20261224ULL);

    /* Full map spawn rejection */
    assert(sim_init(&s1, MAX_CELLS, 0, &cfg));
    assert(!sim_spawn_random(&s1, CELL_PRODUCER));
    assert(!sim_spawn_random(&s1, CELL_CONSUMER));
    assert(sim_spawn_random_batch(&s1, CELL_PRODUCER, 10) == 0);
    assert(sim_check_invariants(&s1));

    /* Reproducibility in Hunt Mode */
    cfg.random_walk_mode = false;
    assert(sim_init(&s1, 200, 40, &cfg));
    assert(sim_init(&s2, 200, 40, &cfg));
    for (int t = 0; t < 120; t++) {
        sim_step(&s1);
        sim_step(&s2);
    }
    assert(memcmp(&s1, &s2, sizeof(Sim)) == 0);

    /* Reproducibility in Random Walk Mode */
    cfg.random_walk_mode = true;
    assert(sim_init(&s1, 200, 40, &cfg));
    assert(sim_init(&s2, 200, 40, &cfg));
    for (int t = 0; t < 120; t++) {
        sim_step(&s1);
        sim_step(&s2);
    }
    assert(memcmp(&s1, &s2, sizeof(Sim)) == 0);
}

static void test_input_foolproofing(void) {
    int v = -1;
    uint64_t u = 0;

    /* Invalid ints */
    assert(!parse_int_in_range(NULL, 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("   \t\n", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("abc", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("-1", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("1921", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("12abc", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("3.14", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("999999999999999999999999", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("+", 0, MAX_CELLS, &v));
    assert(!parse_int_in_range("-", 0, MAX_CELLS, &v));

    /* Valid ints */
    assert(parse_int_in_range("0", 0, MAX_CELLS, &v) && v == 0);
    assert(parse_int_in_range("1920", 0, MAX_CELLS, &v) && v == 1920);
    assert(parse_int_in_range(" 42 \n", 0, MAX_CELLS, &v) && v == 42);
    assert(parse_int_in_range("+5", 0, MAX_CELLS, &v) && v == 5);
    assert(parse_int_in_range("-0", 0, MAX_CELLS, &v) && v == 0);

    /* Strict uint64 seed parsing */
    assert(!parse_u64_strict("-5", &u));
    assert(!parse_u64_strict(" -1 ", &u));
    assert(!parse_u64_strict("abc", &u));
    assert(!parse_u64_strict("12x", &u));
    assert(!parse_u64_strict("99999999999999999999999999999", &u));
    assert(parse_u64_strict("0", &u) && u == 0);
    assert(parse_u64_strict(" 18446744073709551615 ", &u) && u == UINT64_MAX);
    assert(parse_u64_strict("+123", &u) && u == 123);

    /* CLI parsing */
    CliOptions opts;
    char err[128];

    char *bad_seed[] = { "eco_sim", "--seed", "-5" };
    assert(parse_cli_args(3, bad_seed, &opts, err, sizeof(err)) == CLI_ERROR);

    char *bad_speed[] = { "eco_sim", "--speed", "-10" };
    assert(parse_cli_args(3, bad_speed, &opts, err, sizeof(err)) == CLI_ERROR);

    char *bad_sum[] = { "eco_sim", "-p", "1000", "-c", "921" };
    assert(parse_cli_args(5, bad_sum, &opts, err, sizeof(err)) == CLI_ERROR);

    char *good_args[] = { "eco_sim", "-p", "100", "-c", "20", "--seed", "77",
                          "--speed", "100", "--random-walk", "--relaxed-clone" };
    assert(parse_cli_args(11, good_args, &opts, err, sizeof(err)) == CLI_OK);
    assert(opts.has_producers && opts.producers == 100);
    assert(opts.has_consumers && opts.consumers == 20);
    assert(opts.has_seed && opts.seed == 77ULL);
    assert(opts.speed_ms == 100);
    assert(opts.random_walk == true);
    assert(opts.strict_clone_space == false);

    /* Overlong line (>256 chars) draining + recovery + EOF handling via temp file */
    const char *tmp_path = "test_sim_input_tmp.txt";
    FILE *fp = fopen(tmp_path, "w+b");
    assert(fp != NULL);
    for (int i = 0; i < 400; i++) {
        fputc('9', fp);
    }
    fputc('\n', fp);
    fputs("abc\n", fp);
    fputs(" 123 \n", fp);
    rewind(fp);

    int prompted = -1;
    assert(prompt_int_in_range(fp, NULL, NULL, 0, MAX_CELLS, &prompted));
    assert(prompted == 123);
    /* Next prompt hits EOF */
    assert(!prompt_int_in_range(fp, NULL, NULL, 0, MAX_CELLS, &prompted));
    fclose(fp);
    remove(tmp_path);
}

static void test_god_mode_reset_ring_buffer_and_zero_seed(void) {
    /* 1. PRNG zero seed guard */
    Sim sim;
    SimConfig cfg = sim_default_config(0ULL);
    assert(sim_init(&sim, 10, 5, &cfg));
    assert(sim.rng_state != 0);
    uint64_t r1 = sim_rng_next(&sim);
    uint64_t r2 = sim_rng_next(&sim);
    assert(r1 != 0 || r2 != 0);
    assert(r1 != r2);
    assert(sim_check_invariants(&sim));

    /* 2. Walls: blocking + random wall + clear walls */
    cfg = sim_default_config(555ULL);
    assert(sim_init(&sim, 0, 0, &cfg));
    int w_placed = sim_place_random_wall(&sim, WALL_MAX_LEN);
    assert(w_placed >= 1 && w_placed <= WALL_MAX_LEN);
    assert(sim.wall_count == w_placed);
    assert(sim.empty_count == MAX_CELLS - w_placed);
    assert(sim_check_invariants(&sim));

    int w_cleared = sim_clear_walls(&sim);
    assert(w_cleared == w_placed);
    assert(sim.wall_count == 0 && sim.empty_count == MAX_CELLS);
    assert(sim_check_invariants(&sim));

    /* Full map wall returns 0 */
    assert(sim_init(&sim, MAX_CELLS, 0, &cfg));
    assert(sim_place_random_wall(&sim, WALL_MAX_LEN) == 0);
    assert(sim_god_rain(&sim) == 0);
    assert(sim_check_invariants(&sim));

    /* 3. Rain and Plague edge cases */
    assert(sim_init(&sim, 0, 0, &cfg));
    assert(sim_god_plague(&sim) == 0);
    assert(sim_god_rain(&sim) == RAIN_SPAWN_COUNT);
    assert(sim.producer_count == RAIN_SPAWN_COUNT);
    assert(sim_check_invariants(&sim));

    /* C == 1: plague kills 0 to preserve last consumer */
    assert(sim_init(&sim, 0, 1, &cfg));
    assert(sim_god_plague(&sim) == 0);
    assert(sim.consumer_count == 1);
    assert(sim_check_invariants(&sim));

    /* C == 11: plague kills exactly 5, leaves 6 */
    assert(sim_init(&sim, 0, 11, &cfg));
    assert(sim_god_plague(&sim) == 5);
    assert(sim.consumer_count == 6);
    assert(sim_check_invariants(&sim));

    /* 4. Mode toggle */
    assert(sim.random_walk_mode == false);
    assert(sim_toggle_random_walk(&sim) == true);
    assert(sim.random_walk_mode == true);
    assert(sim_toggle_random_walk(&sim) == false);

    /* 5. Ring buffer history across 150 ticks (> HISTORY_LEN = 60) */
    cfg = sim_default_config(888ULL);
    assert(sim_init(&sim, 120, 20, &cfg));
    uint16_t rec_p[150];
    uint16_t rec_c[150];
    for (int t = 0; t < 150; t++) {
        sim_step(&sim);
        rec_p[t] = (uint16_t)sim.producer_count;
        rec_c[t] = (uint16_t)sim.consumer_count;
    }
    assert(sim.history_count == HISTORY_LEN);
    for (int k = 0; k < HISTORY_LEN; k++) {
        HistoryPoint hp;
        assert(sim_get_history(&sim, k, &hp));
        int expected_t = 150 - HISTORY_LEN + k;
        assert(hp.producers == rec_p[expected_t]);
        assert(hp.consumers == rec_c[expected_t]);
    }
    HistoryPoint oob;
    assert(!sim_get_history(&sim, -1, &oob));
    assert(!sim_get_history(&sim, HISTORY_LEN, &oob));

    /* 6. sim_reset() integration after walls, rain, plague, and steps */
    sim_place_random_wall(&sim, WALL_MAX_LEN);
    sim_god_rain(&sim);
    sim_god_plague(&sim);
    assert(sim_check_invariants(&sim));

    sim_reset(&sim);
    assert(sim.tick == 0);
    assert(sim.wall_count == 0);
    assert(sim.history_count == 0);
    assert(sim.producer_count == 120);
    assert(sim.consumer_count == 20);
    assert(sim.empty_count == MAX_CELLS - 140);
    assert(sim.stats.total_eaten == 0 && sim.stats.total_starved == 0);
    assert(sim_check_invariants(&sim));
}

static void test_stress_and_long_run(void) {
    const uint64_t seeds[3] = { 1ULL, 424242ULL, 9876543210ULL };
    const int init_p[3] = { 900, 300, 1500 };
    const int init_c[3] = { 900, 60, 420 };

    for (int s = 0; s < 3; s++) {
        Sim sim;
        SimConfig cfg = sim_default_config(seeds[s]);
        assert(sim_init(&sim, init_p[s], init_c[s], &cfg));
        assert(sim_check_invariants(&sim));

        for (int t = 1; t <= 1000; t++) {
            /* Periodically exercise God Mode actions under stress */
            if (t % 97 == 0) {
                sim_place_random_wall(&sim, WALL_MAX_LEN);
            }
            if (t % 211 == 0) {
                sim_clear_walls(&sim);
            }
            if (t % 131 == 0) {
                sim_god_rain(&sim);
            }
            if (t % 173 == 0) {
                sim_god_plague(&sim);
            }
            if (t % 199 == 0) {
                sim_toggle_random_walk(&sim);
            }
            if (t % 53 == 0) {
                sim_spawn_random_batch(&sim, CELL_PRODUCER, 10);
                sim_spawn_random_batch(&sim, CELL_CONSUMER, 5);
            }

            sim_step(&sim);
            assert(sim_check_invariants(&sim));
        }
    }
}

int main(void) {
    test_init_and_invariants();
    test_directions_and_corners();
    test_producer_breed_timing_and_saturation();
    test_consumer_eat_clone_starve_and_swap_remove();
    test_full_map_spawn_and_reproducibility();
    test_input_foolproofing();
    test_god_mode_reset_ring_buffer_and_zero_seed();
    test_stress_and_long_run();

    printf("ALL 8 UNIT TEST SUITES PASSED!\n");
    return 0;
}

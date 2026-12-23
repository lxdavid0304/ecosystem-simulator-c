#include "input.h"
#include "sim.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static const char *skip_ws(const char *s) {
    while (*s != '\0' && isspace((unsigned char)*s)) {
        s++;
    }
    return s;
}

bool parse_int_in_range(const char *str, int min_val, int max_val, int *out) {
    if (str == NULL || out == NULL || min_val > max_val) {
        return false;
    }
    const char *p = skip_ws(str);
    if (*p == '\0') {
        return false;
    }

    const char *digits = p;
    if (*digits == '+' || *digits == '-') {
        digits++;
    }
    if (!isdigit((unsigned char)*digits)) {
        return false;
    }

    errno = 0;
    char *endptr = NULL;
    long long val = strtoll(p, &endptr, 10);
    if (errno == ERANGE || endptr == p) {
        return false;
    }
    const char *tail = skip_ws(endptr);
    if (*tail != '\0') {
        return false;
    }
    if (val < (long long)min_val || val > (long long)max_val) {
        return false;
    }

    *out = (int)val;
    return true;
}

bool parse_u64_strict(const char *str, uint64_t *out) {
    if (str == NULL || out == NULL) {
        return false;
    }
    const char *p = skip_ws(str);
    if (*p == '\0' || *p == '-') {
        return false;
    }

    const char *digits = p;
    if (*digits == '+') {
        digits++;
    }
    if (!isdigit((unsigned char)*digits)) {
        return false;
    }

    errno = 0;
    char *endptr = NULL;
    unsigned long long val = strtoull(p, &endptr, 10);
    if (errno == ERANGE || endptr == p) {
        return false;
    }
    const char *tail = skip_ws(endptr);
    if (*tail != '\0') {
        return false;
    }

    *out = (uint64_t)val;
    return true;
}

ReadLineStatus read_line_safe(FILE *fp, char *buf, size_t buf_size) {
    if (fp == NULL || buf == NULL || buf_size < 2) {
        return READ_EOF;
    }
    if (fgets(buf, (int)buf_size, fp) == NULL) {
        buf[0] = '\0';
        return READ_EOF;
    }

    size_t len = strlen(buf);
    bool truncated = false;
    if (len > 0 && buf[len - 1] == '\n') {
        buf[--len] = '\0';
    } else if (!feof(fp)) {
        truncated = true;
        int ch;
        while ((ch = fgetc(fp)) != '\n' && ch != EOF) {
            /* discard remainder of overlong line */
        }
    }

    if (len > 0 && buf[len - 1] == '\r') {
        buf[--len] = '\0';
    }

    return truncated ? READ_OVERFLOW_TRUNCATED : READ_OK;
}

bool prompt_int_in_range(FILE *in, FILE *out, const char *prompt,
                         int min_val, int max_val, int *result) {
    if (in == NULL || result == NULL || min_val > max_val) {
        return false;
    }
    char line[256];
    for (;;) {
        if (out != NULL && prompt != NULL) {
            fprintf(out, "%s", prompt);
            fflush(out);
        }
        ReadLineStatus st = read_line_safe(in, line, sizeof(line));
        if (st == READ_EOF) {
            return false;
        }
        if (st == READ_OVERFLOW_TRUNCATED) {
            if (out != NULL) {
                fprintf(out, "  [Error] Input too long. Please enter an integer in [%d, %d].\n",
                        min_val, max_val);
            }
            continue;
        }
        int val = 0;
        if (parse_int_in_range(line, min_val, max_val, &val)) {
            *result = val;
            return true;
        }
        if (out != NULL) {
            fprintf(out, "  [Error] Invalid integer. Please enter a number in [%d, %d].\n",
                    min_val, max_val);
        }
    }
}

void cli_options_init(CliOptions *opts) {
    if (opts == NULL) {
        return;
    }
    opts->has_producers = false;
    opts->producers = 0;
    opts->has_consumers = false;
    opts->consumers = 0;
    opts->has_seed = false;
    opts->seed = 0;
    opts->speed_ms = SPEED_DEFAULT_MS;
    opts->random_walk = false;
    opts->strict_clone_space = true;
}

static void set_err(char *buf, size_t size, const char *msg) {
    if (buf != NULL && size > 0) {
        snprintf(buf, size, "%s", msg);
    }
}

CliParseResult parse_cli_args(int argc, char **argv, CliOptions *opts,
                              char *err_buf, size_t err_buf_size) {
    if (opts == NULL) {
        set_err(err_buf, err_buf_size, "Internal error: null options");
        return CLI_ERROR;
    }
    cli_options_init(opts);
    if (err_buf != NULL && err_buf_size > 0) {
        err_buf[0] = '\0';
    }

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            return CLI_HELP;
        } else if (strcmp(arg, "-p") == 0 || strcmp(arg, "--producers") == 0) {
            if (i + 1 >= argc) {
                set_err(err_buf, err_buf_size, "Missing value for --producers");
                return CLI_ERROR;
            }
            if (!parse_int_in_range(argv[++i], 0, MAX_CELLS, &opts->producers)) {
                set_err(err_buf, err_buf_size, "Invalid --producers value (expected 0..1920)");
                return CLI_ERROR;
            }
            opts->has_producers = true;
        } else if (strcmp(arg, "-c") == 0 || strcmp(arg, "--consumers") == 0) {
            if (i + 1 >= argc) {
                set_err(err_buf, err_buf_size, "Missing value for --consumers");
                return CLI_ERROR;
            }
            if (!parse_int_in_range(argv[++i], 0, MAX_CELLS, &opts->consumers)) {
                set_err(err_buf, err_buf_size, "Invalid --consumers value (expected 0..1920)");
                return CLI_ERROR;
            }
            opts->has_consumers = true;
        } else if (strcmp(arg, "--seed") == 0) {
            if (i + 1 >= argc) {
                set_err(err_buf, err_buf_size, "Missing value for --seed");
                return CLI_ERROR;
            }
            if (!parse_u64_strict(argv[++i], &opts->seed)) {
                set_err(err_buf, err_buf_size, "Invalid --seed value (expected non-negative uint64)");
                return CLI_ERROR;
            }
            opts->has_seed = true;
        } else if (strcmp(arg, "--speed") == 0) {
            if (i + 1 >= argc) {
                set_err(err_buf, err_buf_size, "Missing value for --speed");
                return CLI_ERROR;
            }
            if (!parse_int_in_range(argv[++i], SPEED_MIN_MS, SPEED_MAX_MS, &opts->speed_ms)) {
                set_err(err_buf, err_buf_size, "Invalid --speed value (expected 50..2000 ms)");
                return CLI_ERROR;
            }
        } else if (strcmp(arg, "--random-walk") == 0) {
            opts->random_walk = true;
        } else if (strcmp(arg, "--relaxed-clone") == 0) {
            opts->strict_clone_space = false;
        } else {
            if (err_buf != NULL && err_buf_size > 0) {
                snprintf(err_buf, err_buf_size, "Unknown option: %s", arg);
            }
            return CLI_ERROR;
        }
    }

    if (opts->has_producers && opts->has_consumers &&
        opts->consumers > MAX_CELLS - opts->producers) {
        set_err(err_buf, err_buf_size,
                "Total organisms (producers + consumers) exceeds map capacity (1920)");
        return CLI_ERROR;
    }

    return CLI_OK;
}

void print_cli_usage(FILE *out, const char *prog_name) {
    if (out == NULL) {
        return;
    }
    const char *name = (prog_name != NULL && prog_name[0] != '\0') ? prog_name : "eco_sim";
    fprintf(out,
            "Usage: %s [options]\n"
            "  -p, --producers <N>   Initial producers (0..%d)\n"
            "  -c, --consumers <N>   Initial consumers (0..%d)\n"
            "      --seed <U64>      Deterministic RNG seed (non-negative integer)\n"
            "      --speed <MS>      Tick interval in ms (%d..%d, default %d)\n"
            "      --random-walk     Use pure random-walk consumers instead of Hunt Mode\n"
            "      --relaxed-clone   Allow consumer clone on the cell just vacated\n"
            "  -h, --help            Show this help message\n",
            name, MAX_CELLS, MAX_CELLS, SPEED_MIN_MS, SPEED_MAX_MS, SPEED_DEFAULT_MS);
}

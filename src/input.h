#ifndef ECO_INPUT_H
#define ECO_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum {
    READ_OK = 0,
    READ_EOF = 1,
    READ_OVERFLOW_TRUNCATED = 2
} ReadLineStatus;

typedef enum {
    CLI_OK = 0,
    CLI_HELP = 1,
    CLI_ERROR = 2
} CliParseResult;

typedef struct {
    bool     has_producers;
    int      producers;
    bool     has_consumers;
    int      consumers;
    bool     has_seed;
    uint64_t seed;
    int      speed_ms;
    bool     random_walk;
    bool     strict_clone_space;
} CliOptions;

/* Strict numeric parsers */
bool parse_int_in_range(const char *str, int min_val, int max_val, int *out);
bool parse_u64_strict(const char *str, uint64_t *out);

/* Safe line reader (drains remainder on overlong lines) */
ReadLineStatus read_line_safe(FILE *fp, char *buf, size_t buf_size);

/* Interactive foolproof integer prompt; returns false on EOF */
bool prompt_int_in_range(FILE *in, FILE *out, const char *prompt,
                         int min_val, int max_val, int *result);

/* CLI parser */
void cli_options_init(CliOptions *opts);
CliParseResult parse_cli_args(int argc, char **argv, CliOptions *opts,
                              char *err_buf, size_t err_buf_size);
void print_cli_usage(FILE *out, const char *prog_name);

#endif /* ECO_INPUT_H */

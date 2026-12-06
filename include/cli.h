/* Command-line parsing and static help/banner text. */
#ifndef FS_CLI_H
#define FS_CLI_H

#include <stdbool.h>
#include <stdio.h>

typedef struct {
    bool show_help;
    bool show_github;
    bool human;
    bool tree;
    bool users;
    bool groups;
    bool perms;
    const char *path; /* NULL means the current working directory */
} CliOptions;

typedef enum {
    CLI_OK,
    CLI_ERROR
} CliStatus;

/* Prints an error for unknown flags or extra arguments and returns CLI_ERROR. */
CliStatus cli_parse(int argc, char **argv, CliOptions *options);
void cli_print_usage(FILE *stream);
void cli_print_github(FILE *stream);

#endif /* FS_CLI_H */

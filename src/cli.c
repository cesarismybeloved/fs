#include "cli.h"

#include <string.h>

#include "colors.h"
#include "errors.h"
#include "fs.h"

/* Exact-match table. Short and long forms are listed explicitly rather than
 * parsed as clusters, because "-tree" and "-perms" are single flags. */
static bool apply_flag(const char *arg, CliOptions *options) {
    if (strcmp(arg, "--help") == 0) {
        options->show_help = true;
    } else if (strcmp(arg, "--github") == 0) {
        options->show_github = true;
    } else if (strcmp(arg, "-h") == 0 || strcmp(arg, "--human") == 0) {
        options->human = true;
    } else if (strcmp(arg, "-t") == 0 || strcmp(arg, "-tree") == 0
               || strcmp(arg, "--tree") == 0) {
        options->tree = true;
    } else if (strcmp(arg, "-u") == 0 || strcmp(arg, "--users") == 0) {
        options->users = true;
    } else if (strcmp(arg, "-g") == 0 || strcmp(arg, "--groups") == 0) {
        options->groups = true;
    } else if (strcmp(arg, "-perms") == 0 || strcmp(arg, "--perms") == 0) {
        options->perms = true;
    } else {
        return false;
    }
    return true;
}

CliStatus cli_parse(int argc, char **argv, CliOptions *options) {
    memset(options, 0, sizeof *options);
    bool options_ended = false;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (!options_ended && strcmp(arg, "--") == 0) {
            options_ended = true;
            continue;
        }
        if (!options_ended && arg[0] == '-' && arg[1] != '\0') {
            if (!apply_flag(arg, options)) {
                error_printf("unknown option '%s' (try --help)", arg);
                return CLI_ERROR;
            }
            continue;
        }
        if (options->path != NULL) {
            error_printf("only one path may be given (extra argument '%s')", arg);
            return CLI_ERROR;
        }
        options->path = arg;
    }
    return CLI_OK;
}

static void print_flag_line(FILE *stream, const char *flags, const char *description) {
    fprintf(stream, "  %s%-18s%s %s%s%s\n",
            color_for(COLOR_KEY), flags, color_reset(),
            color_for(COLOR_SECONDARY), description, color_reset());
}

void cli_print_usage(FILE *stream) {
    fprintf(stream, "%sUsage:%s fs [flags] [path]\n\n", color_for(COLOR_HELP_HEADING),
            color_reset());
    fprintf(stream,
            "Inspect the filesystem, mount, ownership and effective access for a path.\n"
            "If no path is given, the current working directory is used.\n\n");

    fprintf(stream, "%sFlags:%s\n", color_for(COLOR_HELP_HEADING), color_reset());
    print_flag_line(stream, "-h, --human", "human-readable sizes and permission text");
    print_flag_line(stream, "-t, -tree, --tree", "centered tree view of the results");
    print_flag_line(stream, "-u, --users", "only user information");
    print_flag_line(stream, "-g, --groups", "only group information");
    print_flag_line(stream, "-perms, --perms", "only effective permissions of this process");
    print_flag_line(stream, "--github", "show the project repository banner");
    print_flag_line(stream, "--help", "show this help");
    fputc('\n', stream);
    fprintf(stream, "%sNote:%s -h means human-readable output, not help.\n",
            color_for(COLOR_SECONDARY), color_reset());
}

void cli_print_github(FILE *stream) {
    fprintf(stream, "%sSource:%s %s\n\n", color_for(COLOR_KEY), color_reset(), FS_REPO_URL);
    fprintf(stream, "%sIdea or Issue?%s\n", color_for(COLOR_ACCENT), color_reset());
    fprintf(stream, "Report at:\n%s\n", FS_REPO_URL);
}

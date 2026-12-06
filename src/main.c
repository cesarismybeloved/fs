#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "cli.h"
#include "colors.h"
#include "errors.h"
#include "inspect.h"
#include "output.h"

static void report_path_error(const char *path, int status) {
    switch (status) {
    case ENOENT:
        error_printf("path does not exist: '%s'", path);
        break;
    case EACCES:
        error_printf("permission denied while resolving: '%s'", path);
        break;
    case ENAMETOOLONG:
        error_printf("path is too long: '%s'", path);
        break;
    case EINVAL:
        error_printf("invalid path: '%s'", path);
        break;
    case ENOMEM:
        error_printf("out of memory while inspecting '%s'", path);
        break;
    default:
        error_printf("cannot inspect '%s': %s", path, strerror(status));
        break;
    }
}

int main(int argc, char **argv) {
    colors_init_from_environment(isatty(STDOUT_FILENO) == 1);

    CliOptions options;
    if (cli_parse(argc, argv, &options) == CLI_ERROR) {
        return 2;
    }
    if (options.show_help) {
        cli_print_usage(stdout);
        return 0;
    }
    if (options.show_github) {
        cli_print_github(stdout);
        return 0;
    }

    const char *path = options.path != NULL ? options.path : ".";
    InspectionReport report;
    int status = inspection_run(path, &report);
    if (status != 0) {
        report_path_error(path, status);
        inspection_report_free(&report);
        return 1;
    }

    output_render(stdout, &report, &options);
    inspection_report_free(&report);
    return 0;
}

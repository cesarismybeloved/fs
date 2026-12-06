#include "colors.h"

#include <stdlib.h>
#include <string.h>

/* The palette is the only place escape sequences are defined. Codes are
 * 256-colour (38;5;N). Labels are bold where the spec calls for emphasis. */
static const char *const palette[COLOR_ROLE_COUNT] = {
    [COLOR_ERROR_LABEL] = "\x1b[1;38;5;196m",    /* red */
    [COLOR_ERROR_TEXT] = "\x1b[38;5;217m",       /* light pink */
    [COLOR_WARNING_LABEL] = "\x1b[1;38;5;226m",  /* yellow */
    [COLOR_WARNING_TEXT] = "\x1b[38;5;198m",     /* hot pink */
    [COLOR_SECTION] = "\x1b[1;38;5;141m",        /* purple */
    [COLOR_KEY] = "\x1b[38;5;51m",               /* cyan */
    [COLOR_VALUE] = "\x1b[38;5;120m",            /* green */
    [COLOR_ACCENT] = "\x1b[38;5;213m",           /* pink */
    [COLOR_SECONDARY] = "\x1b[38;5;244m",        /* dark gray */
    [COLOR_HELP_HEADING] = "\x1b[1;38;5;213m",   /* pink, bold */
    [COLOR_GRANTED] = "\x1b[38;5;120m",          /* green */
    [COLOR_DENIED] = "\x1b[38;5;217m",           /* light pink */
};

static const char reset_sequence[] = "\x1b[0m";

/* Process-wide switch, written once at startup. Documented exception to
 * the no-global-state rule: every writer needs the same answer. */
static bool colors_on = false;

void colors_init_from_environment(bool stdout_is_tty) {
    const char *no_color = getenv("NO_COLOR");
    const char *term = getenv("TERM");

    colors_on = stdout_is_tty
             && !(no_color != NULL && *no_color != '\0')
             && term != NULL
             && strcmp(term, "dumb") != 0;
}

void colors_set_enabled(bool enabled) {
    colors_on = enabled;
}

bool colors_enabled(void) {
    return colors_on;
}

const char *color_for(ColorRole role) {
    return colors_on ? palette[role] : "";
}

const char *color_reset(void) {
    return colors_on ? reset_sequence : "";
}

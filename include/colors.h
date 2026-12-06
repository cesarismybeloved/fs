/* Centralised terminal colour handling. No other module emits escape codes. */
#ifndef FS_COLORS_H
#define FS_COLORS_H

#include <stdbool.h>

typedef enum {
    COLOR_ERROR_LABEL,
    COLOR_ERROR_TEXT,
    COLOR_WARNING_LABEL,
    COLOR_WARNING_TEXT,
    COLOR_SECTION,
    COLOR_KEY,
    COLOR_VALUE,
    COLOR_ACCENT,
    COLOR_SECONDARY,
    COLOR_HELP_HEADING,
    COLOR_GRANTED,
    COLOR_DENIED,
    COLOR_ROLE_COUNT
} ColorRole;

/* Colour is enabled only when stdout is a terminal, NO_COLOR is unset or
 * empty, and TERM is set and not "dumb". */
void colors_init_from_environment(bool stdout_is_tty);
void colors_set_enabled(bool enabled); /* for tests and embedding */
bool colors_enabled(void);
const char *color_for(ColorRole role); /* "" when colour is disabled */
const char *color_reset(void);         /* "" when colour is disabled */

#endif /* FS_COLORS_H */

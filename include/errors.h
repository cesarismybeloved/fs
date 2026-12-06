/* Diagnostics (non-fatal messages) and printing of errors and warnings. */
#ifndef FS_ERRORS_H
#define FS_ERRORS_H

#include <stdbool.h>
#include <stddef.h>

#if defined(__GNUC__) || defined(__clang__)
#define FS_PRINTF(fmt_index, args_index) \
    __attribute__((format(printf, fmt_index, args_index)))
#else
#define FS_PRINTF(fmt_index, args_index)
#endif

/* Messages collected during inspection. Optional-feature failures end up
 * here instead of aborting the whole run. */
typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} Diagnostics;

void diagnostics_init(Diagnostics *d);
void diagnostics_free(Diagnostics *d);
bool diagnostics_add(Diagnostics *d, const char *fmt, ...) FS_PRINTF(2, 3);

/* Print "fs: error: ..." / "fs: warning: ..." to stderr. */
void error_printf(const char *fmt, ...) FS_PRINTF(1, 2);
void warning_printf(const char *fmt, ...) FS_PRINTF(1, 2);

#endif /* FS_ERRORS_H */

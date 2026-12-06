#include "errors.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "colors.h"

void diagnostics_init(Diagnostics *d) {
    d->items = NULL;
    d->count = 0;
    d->capacity = 0;
}

void diagnostics_free(Diagnostics *d) {
    for (size_t i = 0; i < d->count; i++) {
        free(d->items[i]);
    }
    free(d->items);
    diagnostics_init(d);
}

bool diagnostics_add(Diagnostics *d, const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    int length = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (length < 0) {
        return false;
    }

    char *message = malloc((size_t)length + 1);
    if (message == NULL) {
        return false;
    }
    va_start(ap, fmt);
    vsnprintf(message, (size_t)length + 1, fmt, ap);
    va_end(ap);

    if (d->count == d->capacity) {
        size_t new_capacity = d->capacity == 0 ? 8 : d->capacity * 2;
        char **items = realloc(d->items, new_capacity * sizeof *items);
        if (items == NULL) {
            free(message);
            return false;
        }
        d->items = items;
        d->capacity = new_capacity;
    }
    d->items[d->count++] = message;
    return true;
}

static void print_labelled(FILE *stream, ColorRole label_role, ColorRole text_role,
                           const char *label, const char *fmt, va_list ap)
    FS_PRINTF(5, 0);
static void print_labelled(FILE *stream, ColorRole label_role, ColorRole text_role,
                           const char *label, const char *fmt, va_list ap) {
    fprintf(stream, "%sfs: %s:%s %s", color_for(label_role), label, color_reset(),
            color_for(text_role));
    vfprintf(stream, fmt, ap);
    fprintf(stream, "%s\n", color_reset());
}

void error_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    print_labelled(stderr, COLOR_ERROR_LABEL, COLOR_ERROR_TEXT, "error", fmt, ap);
    va_end(ap);
}

void warning_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    print_labelled(stderr, COLOR_WARNING_LABEL, COLOR_WARNING_TEXT, "warning", fmt, ap);
    va_end(ap);
}

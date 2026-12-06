#include "mount.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* mountinfo lines look like:
 *   36 35 98:0 /mnt1 /mnt2 rw,noatime shared:1 - ext4 /dev/root rw
 * Optional fields are variable in count, terminated by a lone "-".
 * The kernel escapes space, tab, newline and backslash as \ooo. */

static char *dup_or_null(const char *text) {
    return text != NULL ? strdup(text) : NULL;
}

static bool is_octal_digit(char c) {
    return c >= '0' && c <= '7';
}

static void unescape_in_place(char *text) {
    char *read = text;
    char *write = text;

    while (*read != '\0') {
        if (read[0] == '\\' && is_octal_digit(read[1]) && is_octal_digit(read[2])
            && is_octal_digit(read[3])) {
            unsigned value = (unsigned)(read[1] - '0') * 64u
                           + (unsigned)(read[2] - '0') * 8u
                           + (unsigned)(read[3] - '0');
            if (value <= 255u) {
                *write++ = (char)value;
                read += 4;
                continue;
            }
        }
        *write++ = *read++;
    }
    *write = '\0';
}

/* Splits on single spaces in place. Returns NULL once the input is exhausted. */
static char *next_field(char **cursor) {
    char *p = *cursor;

    while (*p == ' ') {
        p++;
    }
    if (*p == '\0') {
        *cursor = p;
        return NULL;
    }

    char *start = p;
    while (*p != ' ' && *p != '\0') {
        p++;
    }
    if (*p == ' ') {
        *p = '\0';
        p++;
    }
    *cursor = p;
    return start;
}

static bool parse_device_numbers(const char *text, unsigned long *major_out,
                                 unsigned long *minor_out) {
    const char *colon = strchr(text, ':');
    if (colon == NULL) {
        return false;
    }

    char *end = NULL;
    errno = 0;
    unsigned long major = strtoul(text, &end, 10);
    if (end != colon || errno != 0) {
        return false;
    }

    unsigned long minor = strtoul(colon + 1, &end, 10);
    if (*end != '\0' || errno != 0) {
        return false;
    }

    *major_out = major;
    *minor_out = minor;
    return true;
}

void mount_entry_free(MountEntry *entry) {
    free(entry->mount_point);
    free(entry->fs_type);
    free(entry->source);
    free(entry->mount_options);
    free(entry->super_options);
    memset(entry, 0, sizeof *entry);
}

bool mount_parse_line(const char *line, MountEntry *out) {
    char *buffer = strdup(line);
    if (buffer == NULL) {
        return false;
    }
    size_t length = strlen(buffer);
    if (length > 0 && buffer[length - 1] == '\n') {
        buffer[length - 1] = '\0';
    }

    char *cursor = buffer;
    /* Fields: mount ID, parent ID, major:minor, root, mount point, options. */
    char *fields[6];
    for (size_t i = 0; i < 6; i++) {
        fields[i] = next_field(&cursor);
    }

    char *token = NULL;
    if (fields[2] != NULL && fields[4] != NULL && fields[5] != NULL) {
        do {
            token = next_field(&cursor);
        } while (token != NULL && strcmp(token, "-") != 0);
    }
    char *fs_type = token != NULL ? next_field(&cursor) : NULL;
    char *source = fs_type != NULL ? next_field(&cursor) : NULL;
    char *super_options = source != NULL ? next_field(&cursor) : NULL;

    unsigned long major = 0;
    unsigned long minor = 0;
    if (fs_type == NULL || source == NULL || fields[2] == NULL || fields[4] == NULL
        || fields[5] == NULL || !parse_device_numbers(fields[2], &major, &minor)) {
        free(buffer);
        return false;
    }

    unescape_in_place(fields[4]);
    unescape_in_place(source);
    if (super_options != NULL) {
        unescape_in_place(super_options);
    }

    memset(out, 0, sizeof *out);
    out->mount_point = dup_or_null(fields[4]);
    out->fs_type = dup_or_null(fs_type);
    out->source = dup_or_null(source);
    out->mount_options = dup_or_null(fields[5]);
    out->super_options = dup_or_null(super_options != NULL ? super_options : "");
    out->dev_major = major;
    out->dev_minor = minor;
    free(buffer);

    if (out->mount_point == NULL || out->fs_type == NULL || out->source == NULL
        || out->mount_options == NULL || out->super_options == NULL) {
        mount_entry_free(out);
        return false;
    }
    return true;
}

void mount_table_init(MountTable *table) {
    table->entries = NULL;
    table->count = 0;
    table->capacity = 0;
}

void mount_table_free(MountTable *table) {
    for (size_t i = 0; i < table->count; i++) {
        mount_entry_free(&table->entries[i]);
    }
    free(table->entries);
    mount_table_init(table);
}

static int append_entry(MountTable *table, MountEntry *entry) {
    if (table->count == table->capacity) {
        size_t new_capacity = table->capacity == 0 ? 32 : table->capacity * 2;
        MountEntry *entries = realloc(table->entries, new_capacity * sizeof *entries);
        if (entries == NULL) {
            return ENOMEM;
        }
        table->entries = entries;
        table->capacity = new_capacity;
    }
    table->entries[table->count++] = *entry;
    return 0;
}

int mount_table_load(const char *path, MountTable *table) {
    mount_table_init(table);

    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return errno;
    }

    char *line = NULL;
    size_t line_capacity = 0;
    ssize_t read_length;
    int status = 0;

    while ((read_length = getline(&line, &line_capacity, file)) != -1) {
        MountEntry entry;
        if (!mount_parse_line(line, &entry)) {
            continue; /* skip malformed lines rather than failing */
        }
        status = append_entry(table, &entry);
        if (status != 0) {
            mount_entry_free(&entry);
            break;
        }
    }

    if (status == 0 && ferror(file)) {
        status = EIO;
    }

    free(line);
    fclose(file);
    if (status != 0) {
        mount_table_free(table);
    }
    return status;
}

static bool mount_point_covers(const char *mount_point, const char *path) {
    size_t length = strlen(mount_point);
    if (length == 0) {
        return false;
    }
    if (strcmp(mount_point, "/") == 0) {
        return path[0] == '/';
    }
    if (strncmp(path, mount_point, length) != 0) {
        return false;
    }
    return path[length] == '\0' || path[length] == '/';
}

const MountEntry *mount_table_find(const MountTable *table, const char *resolved_path) {
    const MountEntry *best = NULL;
    size_t best_length = 0;

    for (size_t i = 0; i < table->count; i++) {
        const MountEntry *candidate = &table->entries[i];
        if (!mount_point_covers(candidate->mount_point, resolved_path)) {
            continue;
        }
        size_t length = strlen(candidate->mount_point);
        /* ">=" lets a later (stacked, topmost) mount win on equal length. */
        if (best == NULL || length >= best_length) {
            best = candidate;
            best_length = length;
        }
    }
    return best;
}

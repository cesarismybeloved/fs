/* Mount table parsing from /proc/self/mountinfo (Linux and Android/Termux). */
#ifndef FS_MOUNT_H
#define FS_MOUNT_H

#include <stdbool.h>
#include <stddef.h>

#define MOUNTINFO_PATH "/proc/self/mountinfo"

typedef struct {
    char *mount_point;   /* decoded */
    char *fs_type;
    char *source;        /* device node or name reported by the kernel */
    char *mount_options;
    char *super_options; /* may be an empty string */
    unsigned long dev_major;
    unsigned long dev_minor;
} MountEntry;

typedef struct {
    MountEntry *entries;
    size_t count;
    size_t capacity;
} MountTable;

void mount_table_init(MountTable *table);
void mount_table_free(MountTable *table);

/* Returns 0 on success or an errno value. Malformed lines are skipped. */
int mount_table_load(const char *path, MountTable *table);

/* Longest mount point that covers resolved_path on a path-component
 * boundary. Returns NULL when nothing matches. */
const MountEntry *mount_table_find(const MountTable *table, const char *resolved_path);

/* Parse one mountinfo line. On success the entry owns its strings and
 * must be released with mount_entry_free(). */
bool mount_parse_line(const char *line, MountEntry *out);
void mount_entry_free(MountEntry *entry);

#endif /* FS_MOUNT_H */

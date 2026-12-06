#include "output.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "colors.h"
#include "errors.h"
#include "groups.h"
#include "permissions.h"
#include "users.h"

/* Design: the builders below turn the report into one list of Entry values,
 * already filtered by the requested view. The renderers only lay that list
 * out. Nothing in this file reads the filesystem or the process state. */

typedef enum {
    SEC_FILESYSTEM,
    SEC_OWNERSHIP,
    SEC_PROCESS,
    SEC_ACCESS,
    SEC_WARNINGS,
    SEC_COUNT
} Section;

/* View categories. An entry is shown when it shares a bit with the selection. */
enum {
    CAT_USERS = 1u << 0,
    CAT_GROUPS = 1u << 1,
    CAT_PERMS = 1u << 2,
    CAT_FS = 1u << 3,
    CAT_ALL = 0x0Fu
};

typedef struct {
    Section section;
    unsigned categories;
    char *key;
    char *value;
} Entry;

typedef struct {
    Entry *items;
    size_t count;
    size_t capacity;
    unsigned selection;
} EntryList;

/* ---- Small string helpers ----------------------------------------------- */

static char *format_value(const char *fmt, ...) FS_PRINTF(1, 2);

static char *format_value(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int length = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (length < 0) {
        return NULL;
    }

    char *text = malloc((size_t)length + 1);
    if (text == NULL) {
        return NULL;
    }
    va_start(ap, fmt);
    vsnprintf(text, (size_t)length + 1, fmt, ap);
    va_end(ap);
    return text;
}

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
    bool failed;
} StrBuf;

static void strbuf_append(StrBuf *b, const char *text) {
    size_t extra = strlen(text);
    size_t needed = b->length + extra + 1;

    if (needed > b->capacity) {
        size_t capacity = b->capacity == 0 ? 64 : b->capacity;
        while (capacity < needed) {
            if (capacity > SIZE_MAX / 2) {
                b->failed = true;
                return;
            }
            capacity *= 2;
        }
        char *data = realloc(b->data, capacity);
        if (data == NULL) {
            b->failed = true;
            return;
        }
        b->data = data;
        b->capacity = capacity;
    }
    memcpy(b->data + b->length, text, extra);
    b->length += extra;
    b->data[b->length] = '\0';
}

/* Returns the built string, or NULL if any append failed. */
static char *strbuf_release(StrBuf *b) {
    if (b->failed) {
        free(b->data);
        b->data = NULL;
        return NULL;
    }
    if (b->data == NULL) {
        return strdup("");
    }
    char *result = b->data;
    b->data = NULL;
    b->length = 0;
    b->capacity = 0;
    return result;
}

/* ---- Byte and permission formatting ------------------------------------ */

void output_format_bytes(unsigned long long bytes, bool human, char *buf, size_t size) {
    if (!human) {
        snprintf(buf, size, "%llu bytes", bytes);
        return;
    }

    static const char *const units[] = {"B", "KB", "MB", "GB", "TB", "PB", "EB"};
    double value = (double)bytes;
    size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < sizeof units / sizeof units[0]) {
        value /= 1024.0;
        unit++;
    }

    if (unit == 0) {
        snprintf(buf, size, "%llu B", bytes);
    } else {
        snprintf(buf, size, "%.1f %s", value, units[unit]);
    }
}

static char *bytes_value(unsigned long long bytes, bool human) {
    char buffer[64];
    output_format_bytes(bytes, human, buffer, sizeof buffer);
    return strdup(buffer);
}

static void strbuf_add_word(StrBuf *b, const char *word) {
    if (b->length > 0) {
        strbuf_append(b, ", ");
    }
    strbuf_append(b, word);
}

/* "read, write, execute" for one mode-bit class, or "none". */
static char *describe_class_bits(mode_t mode, unsigned shift) {
    unsigned bits = (unsigned)(mode >> shift) & 7u;
    StrBuf b = {0};

    if ((bits & 4u) != 0) {
        strbuf_add_word(&b, "read");
    }
    if ((bits & 2u) != 0) {
        strbuf_add_word(&b, "write");
    }
    if ((bits & 1u) != 0) {
        strbuf_add_word(&b, "execute");
    }
    if (b.length == 0) {
        strbuf_append(&b, "none");
    }
    return strbuf_release(&b);
}

static char *mode_value(mode_t mode, bool human) {
    char symbolic[11];
    permission_format_mode(mode, symbolic);

    if (!human) {
        return format_value("%04o %s", (unsigned)(mode & 07777u), symbolic);
    }

    char *owner = describe_class_bits(mode, 6);
    char *group = describe_class_bits(mode, 3);
    char *other = describe_class_bits(mode, 0);
    char *value = NULL;
    if (owner != NULL && group != NULL && other != NULL) {
        value = format_value("%s (owner: %s; group: %s; other: %s)", symbolic, owner, group,
                             other);
    }
    free(owner);
    free(group);
    free(other);
    return value;
}

/* ---- Entry list --------------------------------------------------------- */

static void entry_list_init(EntryList *list, unsigned selection) {
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
    list->selection = selection;
}

static void entry_list_free(EntryList *list) {
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].key);
        free(list->items[i].value);
    }
    free(list->items);
    entry_list_init(list, 0);
}

/* Takes ownership of value. Entries are added in section order, so each
 * section occupies a contiguous run of the list. */
static void add_entry(EntryList *list, Section section, unsigned categories, const char *key,
                      char *value) {
    if (value == NULL) {
        return; /* allocation failure: drop the line rather than abort */
    }
    if ((categories & list->selection) == 0) {
        free(value);
        return;
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? 32 : list->capacity * 2;
        Entry *items = realloc(list->items, capacity * sizeof *items);
        if (items == NULL) {
            free(value);
            return;
        }
        list->items = items;
        list->capacity = capacity;
    }

    char *key_copy = strdup(key);
    if (key_copy == NULL) {
        free(value);
        return;
    }
    Entry *entry = &list->items[list->count++];
    entry->section = section;
    entry->categories = categories;
    entry->key = key_copy;
    entry->value = value;
}

static void add_text(EntryList *list, Section section, unsigned categories, const char *key,
                     const char *text) {
    add_entry(list, section, categories, key, text != NULL ? strdup(text) : NULL);
}

/* Human form combines "name (id)". Raw form keeps the id and adds the name
 * on its own line, so numeric values stay available for scripts. */
static void add_identity(EntryList *list, Section section, unsigned categories,
                         const char *label, unsigned long id, const char *name,
                         const char *name_label, bool human) {
    if (human) {
        char *value = name != NULL ? format_value("%s (%lu)", name, id)
                                   : format_value("%lu (unresolved)", id);
        add_entry(list, section, categories, label, value);
        return;
    }
    add_entry(list, section, categories, label, format_value("%lu", id));
    add_text(list, section, categories, name_label,
             name != NULL ? name : "unresolved (no database entry)");
}

/* ---- Section builders --------------------------------------------------- */

static char *block_device_value(const FilesystemInfo *fs) {
    if (!fs->mount_known || fs->source == NULL) {
        return strdup("unknown (no mount entry)");
    }
    if (fs->block_device_source) {
        return format_value("yes: %s", fs->source);
    }
    return format_value("no: source '%s' is not a /dev node", fs->source);
}

static const char *backing_value(const FilesystemInfo *fs) {
    if (!fs->mount_known) {
        return "unknown (no mount entry)";
    }
    if (fs->virtual_or_logical) {
        return "virtual or logical (not backed directly by a block device)";
    }
    if (fs->block_device_source) {
        return "block-device backed";
    }
    return "unknown (source is not a /dev node)";
}

static void add_storage(EntryList *list, const FilesystemInfo *fs, bool human) {
    if (!fs->storage_known) {
        add_text(list, SEC_FILESYSTEM, CAT_FS, "Storage", "unavailable (see warnings)");
        return;
    }

    add_entry(list, SEC_FILESYSTEM, CAT_FS, "Total size",
              bytes_value(fs->total_bytes, human));

    char *used = bytes_value(fs->used_bytes, human);
    char *used_line = NULL;
    if (used != NULL && fs->total_bytes > 0) {
        double percent = (double)fs->used_bytes * 100.0 / (double)fs->total_bytes;
        used_line = format_value("%s (%.1f%%)", used, percent);
    }
    free(used);
    add_entry(list, SEC_FILESYSTEM, CAT_FS, "Used", used_line);

    add_entry(list, SEC_FILESYSTEM, CAT_FS, "Free (incl. reserved)",
              bytes_value(fs->free_bytes, human));
    add_entry(list, SEC_FILESYSTEM, CAT_FS, "Available to you",
              bytes_value(fs->available_bytes, human));
}

static void build_filesystem(EntryList *list, const InspectionReport *report, bool human) {
    const FilesystemInfo *fs = &report->filesystem;

    add_text(list, SEC_FILESYSTEM, CAT_FS, "Requested path", report->requested_path);
    add_text(list, SEC_FILESYSTEM, CAT_FS, "Resolved path", report->resolved_path);
    add_text(list, SEC_FILESYSTEM, CAT_FS, "Filesystem type",
             fs->fs_type != NULL ? fs->fs_type : "unknown");
    add_text(list, SEC_FILESYSTEM, CAT_FS, "Mount point",
             fs->mount_point != NULL ? fs->mount_point : "unknown");
    add_text(list, SEC_FILESYSTEM, CAT_FS, "Mount source",
             fs->source != NULL ? fs->source : "unknown");
    add_entry(list, SEC_FILESYSTEM, CAT_FS, "Block device", block_device_value(fs));
    add_text(list, SEC_FILESYSTEM, CAT_FS, "Physical partition",
             "not determined (partition identity is not inspected)");
    add_text(list, SEC_FILESYSTEM, CAT_FS, "Backing", backing_value(fs));

    if (fs->mount_known) {
        add_entry(list, SEC_FILESYSTEM, CAT_FS, "Mount device id",
                  format_value("%lu:%lu", fs->mount_major, fs->mount_minor));
    }
    add_entry(list, SEC_FILESYSTEM, CAT_FS, "Device id (st_dev)",
              format_value("0x%llx", fs->st_device));
    if (fs->fsid_known) {
        add_entry(list, SEC_FILESYSTEM, CAT_FS, "Filesystem id",
                  format_value("0x%llx", fs->fsid));
    }
    if (fs->mount_options != NULL) {
        add_text(list, SEC_FILESYSTEM, CAT_FS, "Mount options", fs->mount_options);
    }
    if (fs->super_options != NULL && fs->super_options[0] != '\0') {
        add_text(list, SEC_FILESYSTEM, CAT_FS, "Superblock options", fs->super_options);
    }
    if (fs->read_only_known) {
        add_text(list, SEC_FILESYSTEM, CAT_FS, "Read-only", fs->read_only ? "yes" : "no");
    }
    add_storage(list, fs, human);
}

static void build_ownership(EntryList *list, const InspectionReport *report, bool human) {
    const ObjectInfo *object = &report->object;

    add_identity(list, SEC_OWNERSHIP, CAT_USERS, "Owner", object->uid, object->owner_name,
                 "Owner name", human);
    add_identity(list, SEC_OWNERSHIP, CAT_GROUPS, "Group", object->gid, object->group_name,
                 "Group name", human);
    add_entry(list, SEC_OWNERSHIP, CAT_FS, "Mode", mode_value(object->mode, human));
    add_text(list, SEC_OWNERSHIP, CAT_USERS, "Owner relation",
             object->owner_is_process ? "current process is the owner"
                                      : "current process is not the owner");
    add_text(list, SEC_OWNERSHIP, CAT_GROUPS, "Group relation",
             object->group_is_process ? "current process is in this group"
                                      : "current process is not in this group");
}

static char *acl_label(const AclEntry *entry) {
    switch (entry->tag) {
    case ACL_TAG_USER: {
        char *name = user_name_for_uid((uid_t)entry->id);
        char *label = name != NULL ? format_value("user %s", name)
                                   : format_value("user uid %lu", (unsigned long)entry->id);
        free(name);
        return label;
    }
    case ACL_TAG_GROUP: {
        char *name = group_name_for_gid((gid_t)entry->id);
        char *label = name != NULL ? format_value("group %s", name)
                                   : format_value("group gid %lu", (unsigned long)entry->id);
        free(name);
        return label;
    }
    default:
        return format_value("%s", acl_tag_name(entry->tag));
    }
}

static void add_acl_entries(EntryList *list, const AclList *acl) {
    for (size_t i = 0; i < acl->count; i++) {
        const AclEntry *entry = &acl->entries[i];
        char permissions[4];
        acl_format_perm(entry->perm, permissions);

        unsigned categories = CAT_PERMS;
        if (entry->tag == ACL_TAG_USER) {
            categories |= CAT_USERS;
        } else if (entry->tag == ACL_TAG_GROUP) {
            categories |= CAT_GROUPS;
        }

        char *label = acl_label(entry);
        if (label == NULL) {
            continue;
        }
        char *key = format_value("ACL %s", label);
        add_text(list, SEC_ACCESS, categories, key != NULL ? key : "ACL", permissions);
        free(key);
        free(label);
    }
}

static void build_process(EntryList *list, const InspectionReport *report, bool human) {
    const ProcessIdentity *process = &report->process;

    add_identity(list, SEC_PROCESS, CAT_USERS, "Real uid", process->real_uid,
                 process->username, "Username", human);
    add_identity(list, SEC_PROCESS, CAT_USERS, "Effective uid", process->effective_uid,
                 process->effective_username, "Effective username", human);
    add_identity(list, SEC_PROCESS, CAT_GROUPS, "Primary gid", process->real_gid,
                 process->primary_group, "Primary group", human);
    char *effective_group = group_name_for_gid(process->effective_gid);
    add_identity(list, SEC_PROCESS, CAT_GROUPS, "Effective gid", process->effective_gid,
                 effective_group, "Effective group", human);
    free(effective_group);
    add_text(list, SEC_PROCESS, CAT_USERS, "Superuser",
             process->effective_uid == 0 ? "yes" : "no");

    if (process->supplementary_count == 0) {
        add_text(list, SEC_PROCESS, CAT_GROUPS, "Supplementary groups", "none");
        return;
    }

    StrBuf ids = {0};
    StrBuf names = {0};
    for (size_t i = 0; i < process->supplementary_count; i++) {
        unsigned long gid = (unsigned long)process->supplementary_gids[i];
        const char *name = process->supplementary_names[i];

        char *id_text = format_value("%lu", gid);
        if (i > 0) {
            strbuf_append(&ids, ", ");
            strbuf_append(&names, ", ");
        }
        if (id_text != NULL) {
            strbuf_append(&ids, id_text);
        }
        strbuf_append(&names, name != NULL ? name : "?");
        free(id_text);
    }

    if (human) {
        StrBuf combined = {0};
        for (size_t i = 0; i < process->supplementary_count; i++) {
            unsigned long gid = (unsigned long)process->supplementary_gids[i];
            const char *name = process->supplementary_names[i];
            char *item = name != NULL ? format_value("%s (%lu)", name, gid)
                                      : format_value("%lu (unresolved)", gid);
            if (i > 0) {
                strbuf_append(&combined, ", ");
            }
            if (item != NULL) {
                strbuf_append(&combined, item);
            }
            free(item);
        }
        add_entry(list, SEC_PROCESS, CAT_GROUPS, "Supplementary groups",
                  strbuf_release(&combined));
    } else {
        add_entry(list, SEC_PROCESS, CAT_GROUPS, "Supplementary gids", strbuf_release(&ids));
        add_entry(list, SEC_PROCESS, CAT_GROUPS, "Supplementary names", strbuf_release(&names));
    }
    free(ids.data);
    free(names.data);
}

static const char *access_word(AccessResult result) {
    switch (result) {
    case ACCESS_ALLOWED:
        return "allowed";
    case ACCESS_DENIED:
        return "denied";
    case ACCESS_UNKNOWN:
    default:
        return "unknown (check failed)";
    }
}

/* Denial despite mode bits is the case that most often confuses users:
 * it usually means an ACL, a read-only mount or a policy is in effect. */
static char *effective_value(AccessResult result, bool metadata_grants) {
    if (result == ACCESS_DENIED && metadata_grants) {
        return strdup("denied, although mode bits grant it (ACL, read-only mount or policy)");
    }
    return strdup(access_word(result));
}

static char *traversal_value(const AccessAnalysis *access) {
    if (access->traverse_result == ACCESS_DENIED) {
        return format_value("denied at %s",
                            access->blocking_directory != NULL ? access->blocking_directory
                                                               : "an ancestor");
    }
    return strdup(access_word(access->traverse_result));
}

static void build_access(EntryList *list, const InspectionReport *report, bool human) {
    const AccessAnalysis *access = &report->access;
    const ObjectInfo *object = &report->object;

    add_text(list, SEC_ACCESS, CAT_PERMS, "Path", report->resolved_path);
    add_text(list, SEC_ACCESS, CAT_PERMS, "Mode-bit class",
             permission_class_name(access->mode_class));

    if (human) {
        add_entry(list, SEC_ACCESS, CAT_PERMS, "Metadata grants",
                  format_value("read %s, write %s, execute %s",
                               access->class_read ? "yes" : "no",
                               access->class_write ? "yes" : "no",
                               access->class_exec ? "yes" : "no"));
    } else {
        add_entry(list, SEC_ACCESS, CAT_PERMS, "Metadata grants",
                  format_value("%c%c%c", access->class_read ? 'r' : '-',
                               access->class_write ? 'w' : '-',
                               access->class_exec ? 'x' : '-'));
    }

    add_entry(list, SEC_ACCESS, CAT_PERMS, "Read",
              effective_value(access->read_result, access->class_read));
    add_entry(list, SEC_ACCESS, CAT_PERMS, "Write",
              effective_value(access->write_result, access->class_write));
    add_entry(list, SEC_ACCESS, CAT_PERMS,
              object->is_directory ? "Search (execute)" : "Execute",
              effective_value(access->exec_result, access->class_exec));
    add_entry(list, SEC_ACCESS, CAT_PERMS, "Traversal (ancestors)", traversal_value(access));

    if (access->superuser) {
        add_text(list, SEC_ACCESS, CAT_PERMS, "Superuser",
                 "yes: ordinary permission checks are bypassed; results are not representative");
    }

    if (report->object.acl_known) {
        add_text(list, SEC_ACCESS, CAT_PERMS, "ACL",
                 object->acl.extended ? "extended entries present (listed below)"
                                      : "none beyond mode bits");
        add_acl_entries(list, &object->acl);
    } else {
        add_text(list, SEC_ACCESS, CAT_PERMS, "ACL", "unavailable (see warnings)");
    }

    add_text(list, SEC_ACCESS, CAT_PERMS, "Basis",
             "kernel access check with effective IDs; includes ACLs and mount flags");
}

static void build_warnings(EntryList *list, const InspectionReport *report) {
    for (size_t i = 0; i < report->warnings.count; i++) {
        add_text(list, SEC_WARNINGS, CAT_ALL, "warning", report->warnings.items[i]);
    }
}

static unsigned selection_for(const CliOptions *options) {
    if (!options->users && !options->groups && !options->perms) {
        return CAT_ALL;
    }
    unsigned selection = 0;
    if (options->users) {
        selection |= CAT_USERS;
    }
    if (options->groups) {
        selection |= CAT_GROUPS;
    }
    if (options->perms) {
        selection |= CAT_PERMS;
    }
    return selection;
}

static void build_entries(EntryList *list, const InspectionReport *report,
                          const CliOptions *options) {
    entry_list_init(list, selection_for(options));
    build_filesystem(list, report, options->human);
    build_ownership(list, report, options->human);
    build_process(list, report, options->human);
    build_access(list, report, options->human);
    build_warnings(list, report);
}

/* ---- Plain renderer ----------------------------------------------------- */

static const char *section_title(Section section) {
    switch (section) {
    case SEC_FILESYSTEM:
        return "Filesystem";
    case SEC_OWNERSHIP:
        return "Ownership";
    case SEC_PROCESS:
        return "Process";
    case SEC_ACCESS:
        return "Access";
    case SEC_WARNINGS:
        return "Warnings";
    case SEC_COUNT:
    default:
        return "";
    }
}

static void render_plain(FILE *out, const EntryList *list) {
    bool first_section = true;
    int current = -1;

    for (size_t i = 0; i < list->count; i++) {
        const Entry *entry = &list->items[i];
        if ((int)entry->section != current) {
            current = (int)entry->section;
            if (!first_section) {
                fputc('\n', out);
            }
            first_section = false;
            fprintf(out, "%s%s%s\n", color_for(COLOR_SECTION), section_title(entry->section),
                    color_reset());
        }

        ColorRole value_role = entry->section == SEC_WARNINGS ? COLOR_WARNING_TEXT
                                                              : COLOR_VALUE;
        fprintf(out, "  %s%-24s%s %s%s%s\n", color_for(COLOR_KEY), entry->key, color_reset(),
                color_for(value_role), entry->value, color_reset());
    }
}

/* ---- Tree renderer ------------------------------------------------------
 *
 * A vertical tree: the path is the root, each section hangs from the spine,
 * and entries sit centred beneath their section. Long values wrap, so the
 * tree stays within about 80 columns. Every line is centred on TREE_AXIS.
 */

#define TREE_AXIS 40  /* spine column; lines are centred on it */
#define TREE_WRAP 60  /* maximum display columns per wrapped line */

static void put_spaces(FILE *out, size_t count) {
    for (size_t i = 0; i < count; i++) {
        fputc(' ', out);
    }
}

/* Index one past the last byte of at most max_columns code points starting at pos. */
static size_t wrap_end(const char *text, size_t pos, size_t max_columns) {
    size_t columns = 0;
    size_t i = pos;
    for (; text[i] != '\0'; i++) {
        if (((unsigned char)text[i] & 0xC0u) != 0x80u) { /* code point start */
            if (columns == max_columns) {
                return i;
            }
            columns++;
        }
    }
    return i;
}

static void print_centred(FILE *out, const char *text, size_t length, ColorRole role) {
    size_t columns = 0;
    for (size_t i = 0; i < length; i++) {
        if (((unsigned char)text[i] & 0xC0u) != 0x80u) {
            columns++;
        }
    }
    size_t left = columns / 2 < TREE_AXIS ? TREE_AXIS - columns / 2 : 0;
    put_spaces(out, left);
    fprintf(out, "%s%.*s%s\n", color_for(role), (int)length, text, color_reset());
}

/* Prints text wrapped at spaces where possible, each line centred. */
static void print_wrapped_centred(FILE *out, const char *text, ColorRole role) {
    size_t pos = 0;
    while (text[pos] != '\0') {
        size_t end = wrap_end(text, pos, TREE_WRAP);
        size_t line_end = end;
        size_t next = end;

        if (text[end] != '\0') {
            /* Prefer the last space inside the window; otherwise cut hard. */
            for (size_t j = end; j > pos; j--) {
                if (text[j - 1] == ' ') {
                    line_end = j - 1;
                    next = j;
                    break;
                }
            }
        }
        if (line_end > pos) {
            print_centred(out, text + pos, line_end - pos, role);
        }
        pos = next;
    }
}

static void print_spine(FILE *out) {
    put_spaces(out, TREE_AXIS);
    fprintf(out, "%s|%s\n", color_for(COLOR_SECONDARY), color_reset());
}

static void render_tree(FILE *out, const InspectionReport *report, const EntryList *list) {
    const char *root = report->resolved_path != NULL ? report->resolved_path : "fs";
    print_wrapped_centred(out, root, COLOR_ACCENT);

    bool any_section = false;
    for (int section = 0; section < SEC_COUNT; section++) {
        bool has_entries = false;
        for (size_t i = 0; i < list->count && !has_entries; i++) {
            has_entries = (int)list->items[i].section == section;
        }
        if (!has_entries) {
            continue;
        }

        print_spine(out);
        print_centred(out, section_title((Section)section), strlen(section_title((Section)section)),
                      COLOR_SECTION);
        print_spine(out);

        for (size_t i = 0; i < list->count; i++) {
            const Entry *entry = &list->items[i];
            if ((int)entry->section != section) {
                continue;
            }
            char *line = format_value("%s: %s", entry->key, entry->value);
            if (line != NULL) {
                ColorRole role = entry->section == SEC_WARNINGS ? COLOR_WARNING_TEXT
                                                                : COLOR_VALUE;
                print_wrapped_centred(out, line, role);
                free(line);
            }
        }
        any_section = true;
    }
    if (any_section) {
        print_spine(out);
    }
}

/* ---- Entry point -------------------------------------------------------- */

void output_render(FILE *stream, const InspectionReport *report, const CliOptions *options) {
    EntryList list;
    build_entries(&list, report, options);

    if (options->tree) {
        render_tree(stream, report, &list);
    } else {
        render_plain(stream, &list);
    }

    entry_list_free(&list);
}

/* Unit and integration tests for fs. No test requires root: assertions that
 * depend on the effective UID are written for both cases. Fixtures live in a
 * fresh temporary directory that is removed at the end of each test. */

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>

#include "cli.h"
#include "colors.h"
#include "errors.h"
#include "filesystem.h"
#include "groups.h"
#include "inspect.h"
#include "mount.h"
#include "output.h"
#include "permissions.h"
#include "users.h"

/* File-type bits are XSI rather than strict POSIX.1-2008 on glibc, so they
 * may be hidden under -std=c11. The octal values are fixed on all targets. */
#ifndef S_IFMT
#define S_IFMT 0170000
#endif
#ifndef S_IFREG
#define S_IFREG 0100000
#endif
#ifndef S_IFDIR
#define S_IFDIR 0040000
#endif

static int checks_run = 0;
static int checks_failed = 0;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        checks_run++;                                                               \
        if (!(cond)) {                                                              \
            checks_failed++;                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                           \
    } while (0)

#define CHECK_STR(actual, expected)                                                 \
    do {                                                                            \
        const char *check_actual_ = (actual);                                       \
        checks_run++;                                                               \
        if (check_actual_ == NULL || strcmp(check_actual_, (expected)) != 0) {      \
            checks_failed++;                                                        \
            fprintf(stderr, "%s:%d: expected \"%s\", got \"%s\"\n", __FILE__,       \
                    __LINE__, (expected), check_actual_ ? check_actual_ : "(null)"); \
        }                                                                           \
    } while (0)

/* ---- Temporary fixture ------------------------------------------------- */

typedef struct {
    char path[PATH_MAX];
} Fixture;

static bool fixture_create(Fixture *fixture) {
    const char *base = getenv("TMPDIR");
    if (base == NULL || *base == '\0') {
        base = "/tmp";
    }
    int written = snprintf(fixture->path, sizeof fixture->path, "%s/fs-test-XXXXXX", base);
    if (written < 0 || (size_t)written >= sizeof fixture->path) {
        return false;
    }
    return mkdtemp(fixture->path) != NULL;
}

static void fixture_remove(const Fixture *fixture) {
    /* Fixtures create at most two levels, so a fixed cleanup list suffices. */
    char nested[PATH_MAX + 32];
    const char *names[] = {"file.txt", "link", "sub/inner.txt", "sub/locked/secret.txt",
                           "sub/locked", "sub"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        snprintf(nested, sizeof nested, "%s/%s", fixture->path, names[i]);
        chmod(nested, 0700); /* restore access so the entry can be removed */
        if (unlink(nested) != 0) {
            rmdir(nested);
        }
    }
    rmdir(fixture->path);
}

/* Returns a heap-allocated "base/name"; the caller frees it. */
static char *path_join(const char *base, const char *name) {
    size_t length = strlen(base) + strlen(name) + 2;
    char *joined = malloc(length);
    if (joined != NULL) {
        snprintf(joined, length, "%s/%s", base, name);
    }
    return joined;
}

static bool write_file(const char *path, const char *contents) {
    FILE *file = fopen(path, "w");
    if (file == NULL) {
        return false;
    }
    fputs(contents, file);
    return fclose(file) == 0;
}

/* ---- CLI ---------------------------------------------------------------- */

static void test_cli_defaults(void) {
    char *argv[] = {"fs", NULL};
    CliOptions options;
    CHECK(cli_parse(1, argv, &options) == CLI_OK);
    CHECK(options.path == NULL);
    CHECK(!options.human && !options.tree && !options.users && !options.groups
          && !options.perms && !options.show_help && !options.show_github);
}

static void test_cli_human_is_not_help(void) {
    char *argv[] = {"fs", "-h"};
    CliOptions options;
    CHECK(cli_parse(2, argv, &options) == CLI_OK);
    CHECK(options.human);
    CHECK(!options.show_help);
}

static void test_cli_tree_aliases(void) {
    const char *forms[] = {"-t", "-tree", "--tree"};
    for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        char *argv[] = {"fs", (char *)forms[i]};
        CliOptions options;
        CHECK(cli_parse(2, argv, &options) == CLI_OK);
        CHECK(options.tree);
    }
}

static void test_cli_perms_and_views(void) {
    char *perms_argv[] = {"fs", "-perms"};
    CliOptions options;
    CHECK(cli_parse(2, perms_argv, &options) == CLI_OK && options.perms);

    char *views_argv[] = {"fs", "-u", "--groups"};
    CHECK(cli_parse(3, views_argv, &options) == CLI_OK);
    CHECK(options.users && options.groups && !options.perms);
}

static void test_cli_path_and_double_dash(void) {
    char *argv[] = {"fs", "--", "-odd-name"};
    CliOptions options;
    CHECK(cli_parse(3, argv, &options) == CLI_OK);
    CHECK(options.path != NULL && strcmp(options.path, "-odd-name") == 0);
}

static void test_cli_rejects_bad_input(void) {
    char *unknown[] = {"fs", "-z"};
    CliOptions options;
    CHECK(cli_parse(2, unknown, &options) == CLI_ERROR);

    char *extra[] = {"fs", "/", "/tmp"};
    CHECK(cli_parse(3, extra, &options) == CLI_ERROR);
}

/* ---- Mount table -------------------------------------------------------- */

static void test_mount_parse_optional_fields(void) {
    const char *line =
        "36 35 98:0 /mnt1 /mnt2 rw,noatime master:1 - ext3 /dev/root rw,errors=continue\n";
    MountEntry entry;
    CHECK(mount_parse_line(line, &entry));
    CHECK_STR(entry.mount_point, "/mnt2");
    CHECK_STR(entry.fs_type, "ext3");
    CHECK_STR(entry.source, "/dev/root");
    CHECK_STR(entry.mount_options, "rw,noatime");
    CHECK_STR(entry.super_options, "rw,errors=continue");
    CHECK(entry.dev_major == 98 && entry.dev_minor == 0);
    mount_entry_free(&entry);
}

static void test_mount_decodes_octal_escapes(void) {
    const char *line = "40 36 0:40 / /mnt/with\\040space ro - tmpfs tmpfs rw\n";
    MountEntry entry;
    CHECK(mount_parse_line(line, &entry));
    CHECK_STR(entry.mount_point, "/mnt/with space");
    mount_entry_free(&entry);
}

static void test_mount_rejects_malformed(void) {
    MountEntry entry;
    CHECK(!mount_parse_line("garbage", &entry));
    CHECK(!mount_parse_line("1 2 3:4 / /mp rw", &entry)); /* no separator */
    CHECK(!mount_parse_line("1 2 x:y / /mp rw - ext4 /dev/a rw", &entry));
}

static MountTable build_table(const char *const *lines, size_t count) {
    MountTable table;
    mount_table_init(&table);
    table.entries = calloc(count, sizeof *table.entries);
    for (size_t i = 0; table.entries != NULL && i < count; i++) {
        if (mount_parse_line(lines[i], &table.entries[i])) {
            table.count++;
        }
    }
    return table;
}

static void test_mount_longest_prefix_wins(void) {
    const char *lines[] = {
        "1 0 8:1 / / rw - ext4 /dev/sda1 rw",
        "2 1 8:2 / /data rw - ext4 /dev/sda2 rw",
        "3 2 8:3 / /data/app rw - f2fs /dev/sda3 rw",
    };
    MountTable table = build_table(lines, sizeof lines / sizeof lines[0]);
    CHECK(table.count == 3);

    const MountEntry *hit = mount_table_find(&table, "/data/app/files/x");
    CHECK(hit != NULL && strcmp(hit->mount_point, "/data/app") == 0);

    hit = mount_table_find(&table, "/data/other");
    CHECK(hit != NULL && strcmp(hit->mount_point, "/data") == 0);

    /* "/database" shares a string prefix with "/data" but is not under it. */
    hit = mount_table_find(&table, "/database");
    CHECK(hit != NULL && strcmp(hit->mount_point, "/") == 0);

    mount_table_free(&table);
}

static void test_mount_empty_table(void) {
    MountTable table;
    mount_table_init(&table);
    CHECK(mount_table_find(&table, "/anything") == NULL);
}

/* ---- Storage arithmetic ------------------------------------------------- */

static void test_storage_from_statvfs(void) {
    struct statvfs sv;
    memset(&sv, 0, sizeof sv);
    sv.f_frsize = 4096;
    sv.f_bsize = 4096;
    sv.f_blocks = 100;
    sv.f_bfree = 40;
    sv.f_bavail = 30;

    FilesystemInfo info;
    filesystem_info_init(&info);
    CHECK(storage_from_statvfs(&sv, &info));
    CHECK(info.storage_known);
    CHECK(info.total_bytes == 409600ULL);
    CHECK(info.free_bytes == 163840ULL);
    CHECK(info.available_bytes == 122880ULL);
    CHECK(info.used_bytes == 245760ULL);
    filesystem_info_free(&info);
}

static void test_storage_falls_back_to_block_size(void) {
    struct statvfs sv;
    memset(&sv, 0, sizeof sv);
    sv.f_bsize = 512;
    sv.f_blocks = 8;
    sv.f_bfree = 8;
    sv.f_bavail = 8;

    FilesystemInfo info;
    filesystem_info_init(&info);
    CHECK(storage_from_statvfs(&sv, &info));
    CHECK(info.total_bytes == 4096ULL && info.used_bytes == 0ULL);
    filesystem_info_free(&info);
}

static void test_storage_rejects_inconsistent_or_overflowing(void) {
    struct statvfs sv;
    FilesystemInfo info;
    filesystem_info_init(&info);

    memset(&sv, 0, sizeof sv);
    sv.f_frsize = 4096;
    sv.f_blocks = 10;
    sv.f_bfree = 20; /* more free than total */
    CHECK(!storage_from_statvfs(&sv, &info));
    CHECK(!info.storage_known);

    memset(&sv, 0, sizeof sv);
    /* Largest representable values for each field: the product overflows
     * unsigned long long on both 32- and 64-bit targets. */
    sv.f_frsize = 0xFFFFFFFFu;
    sv.f_blocks = (fsblkcnt_t)-1;
    sv.f_bfree = 1;
    CHECK(!storage_from_statvfs(&sv, &info));
    CHECK(!info.storage_known);

    filesystem_info_free(&info);
}

static void test_checked_mul(void) {
    unsigned long long out = 0;
    CHECK(checked_mul_u64(1ULL << 20, 1ULL << 20, &out) && out == (1ULL << 40));
    CHECK(!checked_mul_u64(ULLONG_MAX, 2ULL, &out));
    CHECK(checked_mul_u64(0ULL, ULLONG_MAX, &out) && out == 0ULL);
}

static void test_virtual_type_classification(void) {
    CHECK(filesystem_type_is_virtual("tmpfs"));
    CHECK(filesystem_type_is_virtual("fuse.sdcardfs"));
    CHECK(!filesystem_type_is_virtual("ext4"));
    CHECK(!filesystem_type_is_virtual(NULL));
}

/* ---- Permissions -------------------------------------------------------- */

static void test_mode_string_formatting(void) {
    char text[11];
    permission_format_mode(S_IFREG | 0755, text);
    CHECK_STR(text, "-rwxr-xr-x");

    permission_format_mode(S_IFDIR | 0700, text);
    CHECK_STR(text, "drwx------");

    permission_format_mode(S_IFREG | 04755, text);
    CHECK_STR(text, "-rwsr-xr-x");

    permission_format_mode(S_IFDIR | 01777, text);
    CHECK_STR(text, "drwxrwxrwt");

    permission_format_mode(S_IFREG | 0644, text);
    CHECK_STR(text, "-rw-r--r--");
}

static void test_class_selection_order(void) {
    gid_t groups[] = {500, 600};

    /* Owner wins even when group or other bits would grant more. */
    CHECK(permission_class(1000, 1000, 1000, 1000, NULL, 0) == PERM_CLASS_OWNER);
    CHECK(permission_class(1000, 500, 1000, 1000, NULL, 0) == PERM_CLASS_OWNER);
    CHECK(permission_class(1, 600, 1000, 1000, groups, 2) == PERM_CLASS_GROUP);
    CHECK(permission_class(1, 700, 1000, 1000, groups, 2) == PERM_CLASS_OTHER);
}

static void test_bits_for_class(void) {
    bool read, write, exec;
    permission_bits_for_class(0754, PERM_CLASS_OWNER, &read, &write, &exec);
    CHECK(read && write && exec);
    permission_bits_for_class(0754, PERM_CLASS_GROUP, &read, &write, &exec);
    CHECK(read && !write && exec);
    permission_bits_for_class(0754, PERM_CLASS_OTHER, &read, &write, &exec);
    CHECK(read && !write && !exec);
}

static void test_effective_access_on_fixture(void) {
    Fixture fixture;
    CHECK(fixture_create(&fixture));

    char *file = path_join(fixture.path, "file.txt");
    CHECK(write_file(file, "data"));
    CHECK(chmod(file, 0600) == 0);

    /* The owner can always read and write its own 0600 file. */
    CHECK(permission_check(file, R_OK) == ACCESS_ALLOWED);
    CHECK(permission_check(file, W_OK) == ACCESS_ALLOWED);

    /* Without root, a mode of 0000 must deny reads even to the owner. */
    CHECK(chmod(file, 0000) == 0);
    if (geteuid() != 0) {
        CHECK(permission_check(file, R_OK) == ACCESS_DENIED);
    }
    CHECK(chmod(file, 0600) == 0);
    free(file);
    fixture_remove(&fixture);
}

static void test_traversal_denied_by_ancestor(void) {
    Fixture fixture;
    CHECK(fixture_create(&fixture));

    char *locked = path_join(fixture.path, "sub");
    CHECK(mkdir(locked, 0700) == 0);
    char *secret = path_join(locked, "inner.txt");
    CHECK(write_file(secret, "x"));

    /* Removing search permission from the ancestor blocks traversal. */
    CHECK(chmod(locked, 0600) == 0);
    char *blocking = NULL;
    AccessResult traversal = permission_check_traversal(secret, &blocking);
    if (geteuid() != 0) {
        CHECK(traversal == ACCESS_DENIED);
        CHECK(blocking != NULL && strcmp(blocking, locked) == 0);
    } else {
        CHECK(traversal == ACCESS_ALLOWED); /* root bypasses search checks */
    }
    free(blocking);

    CHECK(chmod(locked, 0700) == 0);
    free(locked);
    free(secret);
    fixture_remove(&fixture);
}

static void test_acl_parse_extended(void) {
    /* version 2, then USER_OBJ rw-, USER 1001 r--, GROUP_OBJ r--, MASK rw-, OTHER ---. */
    unsigned char blob[4 + 5 * 8] = {
        2, 0, 0, 0,
        0x01, 0x00, 0x06, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
        0x02, 0x00, 0x04, 0x00, 0xE9, 0x03, 0x00, 0x00,
        0x04, 0x00, 0x04, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
        0x10, 0x00, 0x06, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
        0x20, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
    };
    AclList list;
    CHECK(acl_parse(blob, sizeof blob, &list));
    CHECK(list.count == 5);
    CHECK(list.extended);
    CHECK(list.entries[1].tag == ACL_TAG_USER && list.entries[1].id == 1001u);
    CHECK(list.entries[1].perm == 4);
    acl_list_free(&list);
}

static void test_acl_parse_minimal_and_invalid(void) {
    unsigned char minimal[4 + 3 * 8] = {
        2, 0, 0, 0,
        0x01, 0x00, 0x07, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
        0x04, 0x00, 0x05, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
        0x20, 0x00, 0x04, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
    };
    AclList list;
    CHECK(acl_parse(minimal, sizeof minimal, &list));
    CHECK(!list.extended);
    acl_list_free(&list);

    unsigned char wrong_version[4] = {3, 0, 0, 0};
    CHECK(!acl_parse(wrong_version, sizeof wrong_version, &list));

    unsigned char truncated[6] = {2, 0, 0, 0, 1, 0};
    CHECK(!acl_parse(truncated, sizeof truncated, &list));

    unsigned char unknown_tag[4 + 8] = {2, 0, 0, 0, 0x40, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!acl_parse(unknown_tag, sizeof unknown_tag, &list));
}

/* ---- Users and groups --------------------------------------------------- */

static void test_process_identity(void) {
    ProcessIdentity identity;
    Diagnostics diag;
    diagnostics_init(&diag);

    CHECK(process_identity_collect(&identity, &diag));
    CHECK(identity.real_uid == getuid());
    CHECK(identity.effective_uid == geteuid());
    CHECK(identity.supplementary_count == 0 || identity.supplementary_names != NULL);

    process_identity_free(&identity);
    diagnostics_free(&diag);
}

static void test_unresolvable_ids_return_null(void) {
    /* 4294967294 is not a valid entry in any normal passwd or group database. */
    char *name = user_name_for_uid((uid_t)4294967294u);
    CHECK(name == NULL);
    free(name);

    char *group = group_name_for_gid((gid_t)4294967294u);
    CHECK(group == NULL);
    free(group);
}

static void test_group_membership_list(void) {
    gid_t groups[] = {10, 20, 30};
    CHECK(group_list_contains(groups, 3, 20) == 1);
    CHECK(group_list_contains(groups, 3, 99) == 0);
    CHECK(group_list_contains(NULL, 0, 1) == 0);
}

/* ---- Inspection engine -------------------------------------------------- */

static void test_inspect_regular_file(void) {
    Fixture fixture;
    CHECK(fixture_create(&fixture));

    char *file = path_join(fixture.path, "file.txt");
    CHECK(write_file(file, "hello"));

    InspectionReport report;
    CHECK(inspection_run(file, &report) == 0);
    CHECK(report.resolved_path != NULL);
    CHECK(strcmp(report.requested_path, file) == 0);
    CHECK(!report.object.is_directory);
    CHECK(report.object.uid == geteuid() || geteuid() == 0);
    CHECK(report.access.read_result == ACCESS_ALLOWED);
    CHECK(report.filesystem.st_device != 0ULL);
    inspection_report_free(&report);

    free(file);
    fixture_remove(&fixture);
}

static void test_inspect_missing_path(void) {
    InspectionReport report;
    CHECK(inspection_run("/this/path/does/not/exist/anywhere", &report) == ENOENT);
    inspection_report_free(&report);

    CHECK(inspection_run("", &report) == EINVAL);
    inspection_report_free(&report);
}

static void test_inspect_follows_symlinks(void) {
    Fixture fixture;
    CHECK(fixture_create(&fixture));

    char *file = path_join(fixture.path, "file.txt");
    char *link_path = path_join(fixture.path, "link");
    CHECK(write_file(file, "x"));
    CHECK(symlink(file, link_path) == 0);

    InspectionReport report;
    CHECK(inspection_run(link_path, &report) == 0);
    /* realpath() resolves the link; the requested path is kept as typed. */
    char *expected = realpath(file, NULL);
    CHECK(expected != NULL && report.resolved_path != NULL
          && strcmp(report.resolved_path, expected) == 0);
    CHECK(strcmp(report.requested_path, link_path) == 0);
    free(expected);
    inspection_report_free(&report);

    free(file);
    free(link_path);
    fixture_remove(&fixture);
}

static void test_inspect_relative_current_directory(void) {
    InspectionReport report;
    CHECK(inspection_run(".", &report) == 0);
    char *cwd = realpath(".", NULL);
    CHECK(cwd != NULL && report.resolved_path != NULL && strcmp(cwd, report.resolved_path) == 0);
    free(cwd);
    inspection_report_free(&report);
}

/* ---- Output ------------------------------------------------------------- */

static void test_format_bytes(void) {
    char text[64];
    output_format_bytes(1536ULL, true, text, sizeof text);
    CHECK_STR(text, "1.5 KB");

    output_format_bytes(1023ULL, true, text, sizeof text);
    CHECK_STR(text, "1023 B");

    output_format_bytes(0ULL, true, text, sizeof text);
    CHECK_STR(text, "0 B");

    output_format_bytes(1536ULL, false, text, sizeof text);
    CHECK_STR(text, "1536 bytes");
}

static char *read_stream(FILE *stream) {
    long length;
    if (fseek(stream, 0, SEEK_END) != 0 || (length = ftell(stream)) < 0) {
        return NULL;
    }
    rewind(stream);
    char *buffer = malloc((size_t)length + 1);
    if (buffer == NULL) {
        return NULL;
    }
    size_t bytes_read = fread(buffer, 1, (size_t)length, stream);
    buffer[bytes_read] = '\0';
    return buffer;
}

/* Renders a report into a temporary stream and returns the captured text. */
static char *render_to_string(const InspectionReport *report, const CliOptions *options) {
    FILE *stream = tmpfile();
    if (stream == NULL) {
        return NULL;
    }
    output_render(stream, report, options);
    fflush(stream);
    char *text = read_stream(stream);
    fclose(stream);
    return text;
}

static void test_output_without_color_has_no_escapes(void) {
    colors_set_enabled(false);

    InspectionReport report;
    CHECK(inspection_run(".", &report) == 0);

    CliOptions options = {0};
    char *plain = render_to_string(&report, &options);
    options.tree = true;
    char *tree = render_to_string(&report, &options);
    options.human = true;
    char *human_tree = render_to_string(&report, &options);

    CHECK(plain != NULL && strchr(plain, '\x1b') == NULL);
    CHECK(tree != NULL && strchr(tree, '\x1b') == NULL);
    CHECK(human_tree != NULL && strchr(human_tree, '\x1b') == NULL);
    CHECK(plain != NULL && strstr(plain, "Filesystem") != NULL);
    CHECK(tree != NULL && strstr(tree, "Access") != NULL);
    CHECK(tree != NULL && strchr(tree, '|') != NULL);

    free(plain);
    free(tree);
    free(human_tree);
    inspection_report_free(&report);
}

static void test_output_with_color_has_escapes(void) {
    colors_set_enabled(true);

    InspectionReport report;
    CHECK(inspection_run(".", &report) == 0);
    CliOptions options = {0};
    char *plain = render_to_string(&report, &options);
    CHECK(plain != NULL && strchr(plain, '\x1b') != NULL);

    free(plain);
    inspection_report_free(&report);
    colors_set_enabled(false);
}

static void test_no_color_environment_variable(void) {
    setenv("NO_COLOR", "1", 1);
    colors_init_from_environment(true);
    CHECK(!colors_enabled());

    unsetenv("NO_COLOR");
    setenv("TERM", "dumb", 1);
    colors_init_from_environment(true);
    CHECK(!colors_enabled());

    setenv("TERM", "xterm-256color", 1);
    colors_init_from_environment(false);
    CHECK(!colors_enabled()); /* not a terminal */

    colors_init_from_environment(true);
    CHECK(colors_enabled());
    colors_set_enabled(false);
}

static void test_human_view_names_identities(void) {
    colors_set_enabled(false);

    InspectionReport report;
    CHECK(inspection_run(".", &report) == 0);
    CliOptions options = {0};
    options.human = true;
    options.users = true;
    char *text = render_to_string(&report, &options);
    CHECK(text != NULL && strstr(text, "Owner") != NULL);
    CHECK(text != NULL && strstr(text, "Filesystem") == NULL); /* -u hides storage */
    free(text);

    inspection_report_free(&report);
}

/* ---- Diagnostics -------------------------------------------------------- */

static void test_diagnostics_collect_and_free(void) {
    Diagnostics diag;
    diagnostics_init(&diag);
    for (int i = 0; i < 20; i++) {
        CHECK(diagnostics_add(&diag, "message %d", i));
    }
    CHECK(diag.count == 20);
    CHECK_STR(diag.items[19], "message 19");
    diagnostics_free(&diag);
    CHECK(diag.count == 0 && diag.items == NULL);
}

/* ---- Runner ------------------------------------------------------------- */

typedef void (*TestFn)(void);

static const struct {
    const char *name;
    TestFn run;
} tests[] = {
    {"cli defaults", test_cli_defaults},
    {"cli -h is human, not help", test_cli_human_is_not_help},
    {"cli tree aliases", test_cli_tree_aliases},
    {"cli perms and views", test_cli_perms_and_views},
    {"cli path and --", test_cli_path_and_double_dash},
    {"cli rejects bad input", test_cli_rejects_bad_input},
    {"mount optional fields", test_mount_parse_optional_fields},
    {"mount octal escapes", test_mount_decodes_octal_escapes},
    {"mount malformed lines", test_mount_rejects_malformed},
    {"mount longest prefix", test_mount_longest_prefix_wins},
    {"mount empty table", test_mount_empty_table},
    {"storage from statvfs", test_storage_from_statvfs},
    {"storage block size fallback", test_storage_falls_back_to_block_size},
    {"storage rejects bad figures", test_storage_rejects_inconsistent_or_overflowing},
    {"checked multiplication", test_checked_mul},
    {"virtual type classification", test_virtual_type_classification},
    {"mode string", test_mode_string_formatting},
    {"class selection order", test_class_selection_order},
    {"bits for class", test_bits_for_class},
    {"effective access on fixture", test_effective_access_on_fixture},
    {"traversal denied by ancestor", test_traversal_denied_by_ancestor},
    {"acl parse extended", test_acl_parse_extended},
    {"acl parse minimal and invalid", test_acl_parse_minimal_and_invalid},
    {"process identity", test_process_identity},
    {"unresolvable ids", test_unresolvable_ids_return_null},
    {"group membership list", test_group_membership_list},
    {"inspect regular file", test_inspect_regular_file},
    {"inspect missing path", test_inspect_missing_path},
    {"inspect follows symlinks", test_inspect_follows_symlinks},
    {"inspect current directory", test_inspect_relative_current_directory},
    {"format bytes", test_format_bytes},
    {"output without colour", test_output_without_color_has_no_escapes},
    {"output with colour", test_output_with_color_has_escapes},
    {"NO_COLOR and TERM", test_no_color_environment_variable},
    {"human view names identities", test_human_view_names_identities},
    {"diagnostics", test_diagnostics_collect_and_free},
};

int main(void) {
    colors_set_enabled(false);
    size_t count = sizeof tests / sizeof tests[0];
    for (size_t i = 0; i < count; i++) {
        int before = checks_failed;
        tests[i].run();
        printf("%-34s %s\n", tests[i].name, checks_failed == before ? "ok" : "FAILED");
    }
    printf("\n%d checks, %d failed, %zu tests\n", checks_run, checks_failed, count);
    return checks_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

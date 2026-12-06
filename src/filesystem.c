#include "filesystem.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Types that do not map to a directly attached block device. FUSE-based
 * mounts are included: they are logical and may be remote. */
static const char *const virtual_types[] = {
    "proc", "sysfs", "devtmpfs", "devpts", "tmpfs", "ramfs", "cgroup",
    "cgroup2", "mqueue", "pstore", "securityfs", "debugfs", "tracefs",
    "configfs", "bpf", "nsfs", "overlay", "hugetlbfs", "fuse", "fusectl",
    "binfmt_misc", "autofs", "rpc_pipefs", "efivarfs", "selinuxfs",
};

void filesystem_info_init(FilesystemInfo *info) {
    memset(info, 0, sizeof *info);
}

void filesystem_info_free(FilesystemInfo *info) {
    free(info->fs_type);
    free(info->source);
    free(info->mount_point);
    free(info->mount_options);
    free(info->super_options);
    filesystem_info_init(info);
}

bool checked_mul_u64(unsigned long long a, unsigned long long b, unsigned long long *out) {
    if (a != 0 && b > ULLONG_MAX / a) {
        return false;
    }
    *out = a * b;
    return true;
}

bool storage_from_statvfs(const struct statvfs *sv, FilesystemInfo *info) {
    /* POSIX: f_frsize is the fundamental unit; fall back to f_bsize. */
    unsigned long long unit = sv->f_frsize != 0 ? sv->f_frsize : sv->f_bsize;
    unsigned long long blocks = sv->f_blocks;
    unsigned long long free_blocks = sv->f_bfree;
    unsigned long long avail_blocks = sv->f_bavail;

    if (unit == 0 || free_blocks > blocks) {
        return false;
    }

    unsigned long long total, used, free_bytes, available;
    if (!checked_mul_u64(blocks, unit, &total)
        || !checked_mul_u64(blocks - free_blocks, unit, &used)
        || !checked_mul_u64(free_blocks, unit, &free_bytes)
        || !checked_mul_u64(avail_blocks, unit, &available)) {
        return false;
    }

    info->total_bytes = total;
    info->used_bytes = used;
    info->free_bytes = free_bytes;
    info->available_bytes = available;
    info->storage_known = true;
    return true;
}

bool filesystem_type_is_virtual(const char *fs_type) {
    if (fs_type == NULL) {
        return false;
    }
    if (strncmp(fs_type, "fuse.", 5) == 0) {
        return true;
    }
    for (size_t i = 0; i < sizeof virtual_types / sizeof virtual_types[0]; i++) {
        if (strcmp(fs_type, virtual_types[i]) == 0) {
            return true;
        }
    }
    return false;
}

static char *copy_string(const char *text) {
    return text != NULL ? strdup(text) : NULL;
}

static void copy_mount_facts(FilesystemInfo *info, const MountEntry *mount) {
    info->fs_type = copy_string(mount->fs_type);
    info->source = copy_string(mount->source);
    info->mount_point = copy_string(mount->mount_point);
    info->mount_options = copy_string(mount->mount_options);
    info->super_options = copy_string(mount->super_options);
    info->mount_major = mount->dev_major;
    info->mount_minor = mount->dev_minor;
    info->mount_known = true;
    info->block_device_source = strncmp(mount->source, "/dev/", 5) == 0;
    info->virtual_or_logical = filesystem_type_is_virtual(mount->fs_type);
}

static void collect_statvfs(const char *resolved_path, FilesystemInfo *info, Diagnostics *diag) {
    struct statvfs sv;
    if (statvfs(resolved_path, &sv) != 0) {
        diagnostics_add(diag, "storage information unavailable: %s", strerror(errno));
        return;
    }

    if (!storage_from_statvfs(&sv, info)) {
        diagnostics_add(diag, "storage figures are inconsistent or overflow; not reported");
    }

    info->fsid = (unsigned long long)sv.f_fsid;
    info->fsid_known = true;

#ifdef ST_RDONLY
    info->read_only = (sv.f_flag & ST_RDONLY) != 0;
    info->read_only_known = true;
#endif
}

static void apply_read_only_fallback(FilesystemInfo *info) {
    /* Used when statvfs lacks ST_RDONLY: the mount option "ro" is the fallback. */
    if (info->read_only_known || info->mount_options == NULL) {
        return;
    }
    const char *options = info->mount_options;
    size_t length = strlen(options);
    /* Walk comma-separated tokens looking for an exact "ro". */
    size_t start = 0;
    for (size_t i = 0; i <= length; i++) {
        if (options[i] == ',' || options[i] == '\0') {
            if (i - start == 2 && strncmp(options + start, "ro", 2) == 0) {
                info->read_only = true;
            } else if (i - start == 2 && strncmp(options + start, "rw", 2) == 0) {
                info->read_only = false;
            }
            start = i + 1;
        }
    }
    info->read_only_known = true;
}

int filesystem_collect(const char *resolved_path, const MountTable *mounts,
                       dev_t device, FilesystemInfo *info, Diagnostics *diag) {
    filesystem_info_init(info);
    info->st_device = (unsigned long long)device;

    collect_statvfs(resolved_path, info, diag);

    const MountEntry *mount = mount_table_find(mounts, resolved_path);
    if (mount != NULL) {
        copy_mount_facts(info, mount);
    } else {
        diagnostics_add(diag, "no mount entry covers this path; filesystem type is unknown");
    }

    apply_read_only_fallback(info);
    return 0;
}

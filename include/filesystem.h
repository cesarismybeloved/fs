/* Filesystem and storage information for an inspected path. */
#ifndef FS_FILESYSTEM_H
#define FS_FILESYSTEM_H

#include <stdbool.h>
#include <sys/statvfs.h>
#include <sys/types.h>

#include "errors.h"
#include "mount.h"

typedef struct {
    /* Mount-table facts (NULL when no mount entry matched). */
    char *fs_type;
    char *source;
    char *mount_point;
    char *mount_options;
    char *super_options;
    unsigned long mount_major;
    unsigned long mount_minor;
    bool mount_known;

    /* Derived classification. */
    bool block_device_source;  /* source is a /dev/ node name */
    bool virtual_or_logical;   /* type is virtual, or FUSE-style logical */

    /* st_dev of the inspected path, as an opaque value. */
    unsigned long long st_device;

    /* statvfs facts. */
    bool fsid_known;
    unsigned long long fsid;
    bool read_only_known;
    bool read_only;
    bool storage_known;
    unsigned long long total_bytes;
    unsigned long long used_bytes;
    unsigned long long free_bytes;      /* f_bfree: includes root-reserved */
    unsigned long long available_bytes; /* f_bavail: usable by this user */
} FilesystemInfo;

void filesystem_info_init(FilesystemInfo *info);
void filesystem_info_free(FilesystemInfo *info);

/* Returns false on overflow or inconsistent counts. */
bool checked_mul_u64(unsigned long long a, unsigned long long b, unsigned long long *out);

/* Fills the storage fields from statvfs data. Returns false, and leaves
 * storage_known false, if the numbers cannot be trusted. */
bool storage_from_statvfs(const struct statvfs *sv, FilesystemInfo *info);

bool filesystem_type_is_virtual(const char *fs_type);

/* Collects everything for one resolved path. Failures are recorded as
 * diagnostics; the function returns 0 unless it cannot continue. */
int filesystem_collect(const char *resolved_path, const MountTable *mounts,
                       dev_t device, FilesystemInfo *info, Diagnostics *diag);

#endif /* FS_FILESYSTEM_H */

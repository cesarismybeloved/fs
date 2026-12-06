/* Inspection engine: collects all data for one path. Holds no presentation logic. */
#ifndef FS_INSPECT_H
#define FS_INSPECT_H

#include <stdbool.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "errors.h"
#include "filesystem.h"
#include "permissions.h"
#include "users.h"

typedef struct {
    uid_t uid;
    gid_t gid;
    mode_t mode;
    dev_t device;
    ino_t inode;
    bool is_directory;
    char *owner_name;   /* NULL if unresolvable */
    char *group_name;   /* NULL if unresolvable */
    bool owner_is_process;  /* effective UID equals file owner */
    bool group_is_process;  /* process is in the file's group */
    AclList acl;
    bool acl_known;
} ObjectInfo;

typedef struct {
    char *requested_path;  /* exactly as the user supplied it */
    char *resolved_path;   /* realpath() result */
    FilesystemInfo filesystem;
    ObjectInfo object;
    ProcessIdentity process;
    AccessAnalysis access;
    Diagnostics warnings;
} InspectionReport;

/* Returns 0, or the errno from resolving or stat-ing the path. Optional
 * failures become warnings. The report must be released with
 * inspection_report_free() on success and on failure. */
int inspection_run(const char *requested_path, InspectionReport *report);
void inspection_report_free(InspectionReport *report);

#endif /* FS_INSPECT_H */

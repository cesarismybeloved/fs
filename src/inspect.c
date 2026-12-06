#include "inspect.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "groups.h"
#include "mount.h"

static void object_info_init(ObjectInfo *object) {
    memset(object, 0, sizeof *object);
    acl_list_init(&object->acl);
}

static void object_info_free(ObjectInfo *object) {
    free(object->owner_name);
    free(object->group_name);
    acl_list_free(&object->acl);
    object_info_init(object);
}

static void collect_object(const char *resolved_path, const struct stat *st,
                           ObjectInfo *object, Diagnostics *diag) {
    object->uid = st->st_uid;
    object->gid = st->st_gid;
    object->mode = st->st_mode;
    object->device = st->st_dev;
    object->inode = st->st_ino;
    object->is_directory = S_ISDIR(st->st_mode);
    object->owner_name = user_name_for_uid(st->st_uid);
    object->group_name = group_name_for_gid(st->st_gid);

    int status = acl_read(resolved_path, &object->acl);
    if (status == 0) {
        object->acl_known = true;
    } else if (status == ENOTSUP) {
        diagnostics_add(diag, "ACL inspection is not supported on this platform");
    } else {
        diagnostics_add(diag, "ACL information unavailable: %s", strerror(status));
    }
}

static void analyze_access(const char *resolved_path, InspectionReport *report) {
    const ProcessIdentity *process = &report->process;
    ObjectInfo *object = &report->object;
    AccessAnalysis *access = &report->access;

    access->mode_class = permission_class(object->uid, object->gid, process->effective_uid,
                                          process->effective_gid, process->supplementary_gids,
                                          process->supplementary_count);
    permission_bits_for_class(object->mode, access->mode_class, &access->class_read,
                              &access->class_write, &access->class_exec);

    object->owner_is_process = process->effective_uid == object->uid;
    object->group_is_process = process->effective_gid == object->gid
        || group_list_contains(process->supplementary_gids, process->supplementary_count,
                               object->gid);

    access->superuser = process->effective_uid == 0;
    access->read_result = permission_check(resolved_path, R_OK);
    access->write_result = permission_check(resolved_path, W_OK);
    access->exec_result = permission_check(resolved_path, X_OK);
    access->traverse_result = permission_check_traversal(resolved_path,
                                                         &access->blocking_directory);
}

int inspection_run(const char *requested_path, InspectionReport *report) {
    memset(report, 0, sizeof *report);
    diagnostics_init(&report->warnings);
    process_identity_init(&report->process);
    filesystem_info_init(&report->filesystem);
    object_info_init(&report->object);

    if (requested_path == NULL || *requested_path == '\0') {
        return EINVAL;
    }
    report->requested_path = strdup(requested_path);
    if (report->requested_path == NULL) {
        return ENOMEM;
    }

    /* realpath() resolves symlinks and "..", and fails for missing paths. */
    report->resolved_path = realpath(requested_path, NULL);
    if (report->resolved_path == NULL) {
        return errno != 0 ? errno : ENOENT;
    }

    struct stat st;
    if (stat(report->resolved_path, &st) != 0) {
        return errno;
    }

    collect_object(report->resolved_path, &st, &report->object, &report->warnings);
    if (!process_identity_collect(&report->process, &report->warnings)) {
        diagnostics_add(&report->warnings, "process identity is incomplete");
    }

    MountTable mounts;
    int mount_status = mount_table_load(MOUNTINFO_PATH, &mounts);
    if (mount_status != 0) {
        diagnostics_add(&report->warnings, "mount information unavailable (%s): %s",
                        MOUNTINFO_PATH, strerror(mount_status));
        mount_table_init(&mounts);
    } else if (mounts.count == 0) {
        diagnostics_add(&report->warnings, "mount information is empty");
    }

    filesystem_collect(report->resolved_path, &mounts, st.st_dev, &report->filesystem,
                       &report->warnings);
    mount_table_free(&mounts);

    analyze_access(report->resolved_path, report);
    return 0;
}

void inspection_report_free(InspectionReport *report) {
    free(report->requested_path);
    free(report->resolved_path);
    filesystem_info_free(&report->filesystem);
    object_info_free(&report->object);
    process_identity_free(&report->process);
    free(report->access.blocking_directory);
    diagnostics_free(&report->warnings);
    memset(report, 0, sizeof *report);
}

#include "users.h"

#include <errno.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "groups.h"

#define NAME_BUFFER_LIMIT (1024u * 1024u)

char *user_name_for_uid(uid_t uid) {
    long hint = sysconf(_SC_GETPW_R_SIZE_MAX);
    size_t size = hint > 0 ? (size_t)hint : 1024;

    for (;;) {
        char *buffer = malloc(size);
        if (buffer == NULL) {
            return NULL;
        }

        struct passwd entry;
        struct passwd *result = NULL;
        int status = getpwuid_r(uid, &entry, buffer, size, &result);
        if (status == 0 && result != NULL) {
            char *name = strdup(result->pw_name);
            free(buffer);
            return name;
        }

        free(buffer);
        if (status != ERANGE || size >= NAME_BUFFER_LIMIT) {
            return NULL; /* Android app UIDs often have no passwd entry. */
        }
        size *= 2;
    }
}

void process_identity_init(ProcessIdentity *identity) {
    memset(identity, 0, sizeof *identity);
}

void process_identity_free(ProcessIdentity *identity) {
    free(identity->username);
    free(identity->effective_username);
    free(identity->primary_group);
    free(identity->supplementary_gids);
    if (identity->supplementary_names != NULL) {
        for (size_t i = 0; i < identity->supplementary_count; i++) {
            free(identity->supplementary_names[i]);
        }
        free(identity->supplementary_names);
    }
    process_identity_init(identity);
}

static bool collect_supplementary(ProcessIdentity *identity, Diagnostics *diag) {
    int total = getgroups(0, NULL);
    if (total < 0) {
        diagnostics_add(diag, "supplementary groups unavailable: %s", strerror(errno));
        return false;
    }
    if (total == 0) {
        return true;
    }

    gid_t *gids = malloc((size_t)total * sizeof *gids);
    if (gids == NULL) {
        return false;
    }
    int filled = getgroups(total, gids);
    if (filled < 0) {
        diagnostics_add(diag, "supplementary groups unavailable: %s", strerror(errno));
        free(gids);
        return false;
    }

    char **names = calloc((size_t)filled, sizeof *names);
    if (names == NULL) {
        free(gids);
        return false;
    }

    identity->supplementary_gids = gids;
    identity->supplementary_names = names;
    identity->supplementary_count = (size_t)filled;
    for (size_t i = 0; i < identity->supplementary_count; i++) {
        names[i] = group_name_for_gid(gids[i]);
        if (names[i] == NULL) {
            identity->unresolved_groups++;
        }
    }
    if (identity->unresolved_groups > 0) {
        /* One summary line; per-group warnings would be noise on Android. */
        diagnostics_add(diag, "%zu supplementary group(s) have no name in the group database",
                        identity->unresolved_groups);
    }
    return true;
}

bool process_identity_collect(ProcessIdentity *identity, Diagnostics *diag) {
    process_identity_init(identity);

    identity->real_uid = getuid();
    identity->effective_uid = geteuid();
    identity->real_gid = getgid();
    identity->effective_gid = getegid();

    identity->username = user_name_for_uid(identity->real_uid);
    identity->effective_username = user_name_for_uid(identity->effective_uid);
    identity->primary_group = group_name_for_gid(identity->real_gid);

    if (identity->username == NULL) {
        diagnostics_add(diag, "current user %lu has no name in the passwd database",
                        (unsigned long)identity->real_uid);
    }
    return collect_supplementary(identity, diag);
}

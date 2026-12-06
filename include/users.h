/* User identity of the current process and user name resolution. */
#ifndef FS_USERS_H
#define FS_USERS_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#include "errors.h"

typedef struct {
    uid_t real_uid;
    uid_t effective_uid;
    gid_t real_gid;
    gid_t effective_gid;
    char *username;            /* real UID name; NULL if unresolvable */
    char *effective_username;  /* effective UID name; NULL if unresolvable */
    char *primary_group;       /* real GID name; NULL if unresolvable */
    gid_t *supplementary_gids;
    char **supplementary_names; /* entries may be NULL */
    size_t supplementary_count;
    size_t unresolved_groups;   /* supplementary groups without a name */
} ProcessIdentity;

void process_identity_init(ProcessIdentity *identity);
void process_identity_free(ProcessIdentity *identity);
bool process_identity_collect(ProcessIdentity *identity, Diagnostics *diag);

/* Malloc'd user name for uid, or NULL. The caller frees the result. */
char *user_name_for_uid(uid_t uid);

#endif /* FS_USERS_H */

/* Group name resolution. */
#ifndef FS_GROUPS_H
#define FS_GROUPS_H

#include <stddef.h>
#include <sys/types.h>

/* Returns a malloc'd group name, or NULL if the GID has no group entry
 * or the lookup fails. The caller frees the result. */
char *group_name_for_gid(gid_t gid);

/* True if gid appears in the given list. */
int group_list_contains(const gid_t *groups, size_t count, gid_t gid);

#endif /* FS_GROUPS_H */

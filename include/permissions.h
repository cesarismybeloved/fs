/* Permission analysis: mode-bit classes, kernel access checks, traversal and ACLs. */
#ifndef FS_PERMISSIONS_H
#define FS_PERMISSIONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/types.h>

typedef enum {
    PERM_CLASS_OWNER,
    PERM_CLASS_GROUP,
    PERM_CLASS_OTHER
} PermClass;

typedef enum {
    ACCESS_ALLOWED,
    ACCESS_DENIED,
    ACCESS_UNKNOWN
} AccessResult;

/* ACL tag values as stored in the Linux posix_acl_access xattr. */
enum {
    ACL_TAG_USER_OBJ = 0x01,
    ACL_TAG_USER = 0x02,
    ACL_TAG_GROUP_OBJ = 0x04,
    ACL_TAG_GROUP = 0x08,
    ACL_TAG_MASK = 0x10,
    ACL_TAG_OTHER = 0x20
};

/* One POSIX ACL entry. */
typedef struct {
    uint16_t tag;
    uint16_t perm; /* 4 = read, 2 = write, 1 = execute */
    uint32_t id;   /* uid or gid for named entries */
} AclEntry;

typedef struct {
    AclEntry *entries;
    size_t count;
    bool extended; /* has named user, named group or mask entries */
} AclList;

typedef struct {
    PermClass mode_class;               /* mode-bit class for this process */
    bool class_read, class_write, class_exec; /* metadata grants to that class */
    AccessResult read_result;
    AccessResult write_result;
    AccessResult exec_result;           /* search permission for directories */
    AccessResult traverse_result;       /* search permission on ancestors */
    char *blocking_directory;           /* first ancestor that denies search */
    bool superuser;                     /* effective UID 0 bypasses DAC checks */
} AccessAnalysis;

PermClass permission_class(uid_t file_uid, gid_t file_gid, uid_t euid, gid_t egid,
                           const gid_t *groups, size_t group_count);
void permission_bits_for_class(mode_t mode, PermClass cls,
                               bool *read, bool *write, bool *exec);
const char *permission_class_name(PermClass cls);

/* Writes the ls-style string, e.g. "drwxr-xr-x", into out[11] + NUL. */
void permission_format_mode(mode_t mode, char out[11]);

/* Kernel access check with the effective IDs (AT_EACCESS when available). */
AccessResult permission_check(const char *path, int mask);

/* Search permission on every ancestor of resolved_path, from / downward.
 * On denial, *blocking_directory receives a malloc'd path (or NULL). */
AccessResult permission_check_traversal(const char *resolved_path, char **blocking_directory);

void acl_list_init(AclList *list);
void acl_list_free(AclList *list);

/* Returns 0 on success (including "no ACL"), ENOTSUP where the platform
 * has no ACL interface, or another errno value. */
int acl_read(const char *path, AclList *list);

/* Parses a Linux posix_acl_access xattr blob. Returns false if malformed. */
bool acl_parse(const unsigned char *buffer, size_t length, AclList *list);

const char *acl_tag_name(uint16_t tag);
void acl_format_perm(uint16_t perm, char out[4]);

#endif /* FS_PERMISSIONS_H */

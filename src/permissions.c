#include "permissions.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The sticky bit is not part of the strict POSIX.1-2008 header set on glibc,
 * but its value (01000) is fixed across all UNIX-like targets. */
#ifndef S_ISVTX
#define S_ISVTX 01000
#endif

#ifdef __linux__
#include <sys/xattr.h>
#define ACL_XATTR_NAME "system.posix_acl_access"
#endif

/* Linux ACL xattr layout (little-endian): u32 version, then 8-byte entries
 * of u16 tag, u16 perm, u32 id. */
#define ACL_VERSION 2u
#define ACL_HEADER_SIZE 4u
#define ACL_ENTRY_SIZE 8u
#define ACL_MAX_XATTR_SIZE (64u * 1024u)

/* ---- Mode bits -------------------------------------------------------- */

PermClass permission_class(uid_t file_uid, gid_t file_gid, uid_t euid, gid_t egid,
                           const gid_t *groups, size_t group_count) {
    /* POSIX class selection: owner first, then group, then other. Only the
     * first matching class applies, even if other bits would grant more. */
    if (euid == file_uid) {
        return PERM_CLASS_OWNER;
    }
    if (egid == file_gid) {
        return PERM_CLASS_GROUP;
    }
    for (size_t i = 0; i < group_count; i++) {
        if (groups[i] == file_gid) {
            return PERM_CLASS_GROUP;
        }
    }
    return PERM_CLASS_OTHER;
}

void permission_bits_for_class(mode_t mode, PermClass cls,
                               bool *read, bool *write, bool *exec) {
    unsigned shift = cls == PERM_CLASS_OWNER ? 6u : (cls == PERM_CLASS_GROUP ? 3u : 0u);
    unsigned bits = (unsigned)(mode >> shift) & 7u;
    *read = (bits & 4u) != 0;
    *write = (bits & 2u) != 0;
    *exec = (bits & 1u) != 0;
}

const char *permission_class_name(PermClass cls) {
    switch (cls) {
    case PERM_CLASS_OWNER:
        return "owner";
    case PERM_CLASS_GROUP:
        return "group";
    case PERM_CLASS_OTHER:
    default:
        return "other";
    }
}

static char triplet_read(mode_t mode, mode_t bit) {
    return (mode & bit) != 0 ? 'r' : '-';
}

static char triplet_write(mode_t mode, mode_t bit) {
    return (mode & bit) != 0 ? 'w' : '-';
}

static char triplet_exec(mode_t mode, mode_t exec_bit, mode_t special_bit,
                         char exec_char, char special_char) {
    bool exec = (mode & exec_bit) != 0;
    bool special = (mode & special_bit) != 0;
    if (special) {
        return exec ? special_char : (char)(special_char - ('a' - 'A'));
    }
    return exec ? exec_char : '-';
}

void permission_format_mode(mode_t mode, char out[11]) {
    char type = '?';
    if (S_ISDIR(mode)) {
        type = 'd';
    } else if (S_ISLNK(mode)) {
        type = 'l';
    } else if (S_ISREG(mode)) {
        type = '-';
    } else if (S_ISCHR(mode)) {
        type = 'c';
    } else if (S_ISBLK(mode)) {
        type = 'b';
    } else if (S_ISFIFO(mode)) {
        type = 'p';
    } else if (S_ISSOCK(mode)) {
        type = 's';
    }

    out[0] = type;
    out[1] = triplet_read(mode, S_IRUSR);
    out[2] = triplet_write(mode, S_IWUSR);
    out[3] = triplet_exec(mode, S_IXUSR, S_ISUID, 'x', 's');
    out[4] = triplet_read(mode, S_IRGRP);
    out[5] = triplet_write(mode, S_IWGRP);
    out[6] = triplet_exec(mode, S_IXGRP, S_ISGID, 'x', 's');
    out[7] = triplet_read(mode, S_IROTH);
    out[8] = triplet_write(mode, S_IWOTH);
    out[9] = triplet_exec(mode, S_IXOTH, S_ISVTX, 'x', 't');
    out[10] = '\0';
}

/* ---- Kernel access checks -------------------------------------------- */

AccessResult permission_check(const char *path, int mask) {
#if defined(AT_EACCESS)
    /* Uses effective IDs. Plain access() would use the real UID instead. */
    int status = faccessat(AT_FDCWD, path, mask, AT_EACCESS);
#else
    int status = access(path, mask);
#endif
    if (status == 0) {
        return ACCESS_ALLOWED;
    }
    switch (errno) {
    case EACCES:
    case EPERM:
    case EROFS:
    case ETXTBSY:
        return ACCESS_DENIED;
    default:
        return ACCESS_UNKNOWN;
    }
}

AccessResult permission_check_traversal(const char *resolved_path, char **blocking_directory) {
    *blocking_directory = NULL;

    AccessResult result = permission_check("/", X_OK);
    if (result == ACCESS_DENIED) {
        *blocking_directory = strdup("/");
        return result;
    }

    size_t length = strlen(resolved_path);
    char *prefix = malloc(length + 1);
    if (prefix == NULL) {
        return ACCESS_UNKNOWN;
    }

    /* Each '/' ends an ancestor directory. The final component is the
     * target itself, so it is not searched here. */
    for (size_t i = 1; i < length && result == ACCESS_ALLOWED; i++) {
        if (resolved_path[i] != '/') {
            continue;
        }
        memcpy(prefix, resolved_path, i);
        prefix[i] = '\0';
        result = permission_check(prefix, X_OK);
        if (result == ACCESS_DENIED) {
            *blocking_directory = strdup(prefix);
        }
    }

    free(prefix);
    return result;
}

/* ---- ACLs -------------------------------------------------------------- */

void acl_list_init(AclList *list) {
    list->entries = NULL;
    list->count = 0;
    list->extended = false;
}

void acl_list_free(AclList *list) {
    free(list->entries);
    acl_list_init(list);
}

static uint32_t read_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static uint16_t read_le16(const unsigned char *p) {
    return (uint16_t)((unsigned)p[0] | ((unsigned)p[1] << 8));
}

static bool is_known_tag(uint16_t tag) {
    return tag == ACL_TAG_USER_OBJ || tag == ACL_TAG_USER || tag == ACL_TAG_GROUP_OBJ
        || tag == ACL_TAG_GROUP || tag == ACL_TAG_MASK || tag == ACL_TAG_OTHER;
}

bool acl_parse(const unsigned char *buffer, size_t length, AclList *list) {
    acl_list_init(list);

    if (length < ACL_HEADER_SIZE || (length - ACL_HEADER_SIZE) % ACL_ENTRY_SIZE != 0) {
        return false;
    }
    if (read_le32(buffer) != ACL_VERSION) {
        return false;
    }

    size_t count = (length - ACL_HEADER_SIZE) / ACL_ENTRY_SIZE;
    AclEntry *entries = NULL;
    if (count > 0) {
        entries = calloc(count, sizeof *entries);
        if (entries == NULL) {
            return false;
        }
    }

    for (size_t i = 0; i < count; i++) {
        const unsigned char *p = buffer + ACL_HEADER_SIZE + i * ACL_ENTRY_SIZE;
        entries[i].tag = read_le16(p);
        entries[i].perm = read_le16(p + 2);
        entries[i].id = read_le32(p + 4);
        if (!is_known_tag(entries[i].tag)) {
            free(entries);
            return false;
        }
        if (entries[i].tag == ACL_TAG_USER || entries[i].tag == ACL_TAG_GROUP
            || entries[i].tag == ACL_TAG_MASK) {
            list->extended = true;
        }
    }

    list->entries = entries;
    list->count = count;
    return true;
}

int acl_read(const char *path, AclList *list) {
    acl_list_init(list);

#ifdef __linux__
    ssize_t size = getxattr(path, ACL_XATTR_NAME, NULL, 0);
    if (size < 0) {
        /* ENODATA: no ACL stored. Anything else is a real failure. */
        return errno == ENODATA ? 0 : errno;
    }
    if (size == 0) {
        return 0;
    }
    if ((size_t)size > ACL_MAX_XATTR_SIZE) {
        return EOVERFLOW;
    }

    unsigned char *buffer = malloc((size_t)size);
    if (buffer == NULL) {
        return ENOMEM;
    }
    ssize_t received = getxattr(path, ACL_XATTR_NAME, buffer, (size_t)size);
    if (received < 0) {
        int saved = errno;
        free(buffer);
        return saved;
    }

    bool parsed = acl_parse(buffer, (size_t)received, list);
    free(buffer);
    return parsed ? 0 : EINVAL;
#else
    (void)path;
    return ENOTSUP;
#endif
}

const char *acl_tag_name(uint16_t tag) {
    switch (tag) {
    case ACL_TAG_USER_OBJ:
        return "owner";
    case ACL_TAG_USER:
        return "user";
    case ACL_TAG_GROUP_OBJ:
        return "owning group";
    case ACL_TAG_GROUP:
        return "group";
    case ACL_TAG_MASK:
        return "mask";
    case ACL_TAG_OTHER:
        return "other";
    default:
        return "unknown";
    }
}

void acl_format_perm(uint16_t perm, char out[4]) {
    out[0] = (perm & 4u) != 0 ? 'r' : '-';
    out[1] = (perm & 2u) != 0 ? 'w' : '-';
    out[2] = (perm & 1u) != 0 ? 'x' : '-';
    out[3] = '\0';
}

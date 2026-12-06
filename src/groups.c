#include "groups.h"

#include <errno.h>
#include <grp.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NAME_BUFFER_LIMIT (1024u * 1024u)

char *group_name_for_gid(gid_t gid) {
    /* getgrgid_r needs a caller buffer; grow it on ERANGE up to a limit. */
    long hint = sysconf(_SC_GETGR_R_SIZE_MAX);
    size_t size = hint > 0 ? (size_t)hint : 1024;

    for (;;) {
        char *buffer = malloc(size);
        if (buffer == NULL) {
            return NULL;
        }

        struct group entry;
        struct group *result = NULL;
        int status = getgrgid_r(gid, &entry, buffer, size, &result);
        if (status == 0 && result != NULL) {
            char *name = strdup(result->gr_name);
            free(buffer);
            return name;
        }

        free(buffer);
        if (status != ERANGE || size >= NAME_BUFFER_LIMIT) {
            return NULL; /* no such group, or the lookup failed */
        }
        size *= 2;
    }
}

int group_list_contains(const gid_t *groups, size_t count, gid_t gid) {
    for (size_t i = 0; i < count; i++) {
        if (groups[i] == gid) {
            return 1;
        }
    }
    return 0;
}

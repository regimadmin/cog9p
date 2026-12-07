/*
 * include/plan9cog/oscompat.h
 *
 * Portable ISO C99 / Plan 9 / Inferno compatibility helpers.
 * Avoids POSIX-only extensions (e.g., strdup) so libplan9cog builds cleanly
 * under strict ISO C99 (-std=c99 -Wall -Wextra -Werror), Plan 9, and Inferno.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef PLAN9COG_OSCOMPAT_H
#define PLAN9COG_OSCOMPAT_H

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline char *cog_strdup(const char *s)
{
    size_t len;
    char *copy;
    if (!s) return NULL;
    len = strlen(s);
    copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len + 1);
    return copy;
}

static inline char *cog_strndup(const char *s, size_t n)
{
    size_t len = 0;
    char *copy;
    if (!s) return NULL;
    while (len < n && s[len] != '\0') len++;
    copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len);
    copy[len] = '\0';
    return copy;
}

#ifdef __cplusplus
}
#endif

#endif /* PLAN9COG_OSCOMPAT_H */

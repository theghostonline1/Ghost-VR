// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a title's lookup finds in a tree with .pw-symlinks tables, with prospero-win's own table code (pw_wine_cwd.c,
// kit012's revision): a missing name makes it read the tables of the directories on the way, once each, and try again.
// (pw_wine_cwd_libc.c does the same around the PS5's calls; it needs the linker's --wrap, which the Mac's has not.)
// usage: quest_link_lookup PATH...   prints the path a name really is, or "-".
#include "pw_wine_cwd.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int load_table(const char *directory)
{
    static char body[4096];   // the real reader's limit
    char path[PATH_MAX];
    struct stat st;
    FILE *f;
    size_t n;

    if (stat(directory, &st) || !S_ISDIR(st.st_mode) || pw_cwd_probe_directory(directory) <= 0) return 0;
    snprintf(path, sizeof path, "%s/" PW_CWD_LINK_TABLE, directory);
    if (!(f = fopen(path, "rb"))) return 0;
    n = fread(body, 1, sizeof body, f);
    fclose(f);
    return pw_cwd_links_parse(directory, body, n);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        char full[PW_CWD_PATH_MAX], folded[PW_CWD_PATH_MAX], part[PW_CWD_PATH_MAX];
        struct stat st;
        int found = 0;

        for (int tries = 0; tries < 8 && !found; tries++) {
            int added = 0;
            if (pw_cwd_follow(argv[i], 1, full, sizeof full)) break;
            if (!stat(full, &st)) { found = 1; break; }
            for (const char *slash = strchr(argv[i] + 1, '/'); slash; slash = strchr(slash + 1, '/')) {
                memcpy(part, argv[i], (size_t)(slash - argv[i]));
                part[slash - argv[i]] = 0;
                if (!pw_cwd_follow(part, 1, full, sizeof full) && !pw_cwd_fold(full, folded, sizeof folded)) added += load_table(folded);
            }
            if (!added) break;
        }
        printf("%s\n", found ? full : "-");
    }
    return 0;
}

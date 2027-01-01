/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * console.c: holds the simulated GPU to a real PS5: test_qssr's "c" pictures against what JohninNL's PS5_QSSRProbe read back
 * from a base PS5 on 13.60 with the same input (its README, 2026-12-30).
 *
 *     console <folder> */
#include <CommonCrypto/CommonDigest.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

enum { W = 1920, H = 1080 };

int main(int c, char **v)
{
    char path[1200], line[200];
    if (c < 2)
        return 2;
    snprintf(path, sizeof path, "%s/pictures.mem", v[1]);
    const int fd = open(path, O_RDONLY);
    const off_t size = lseek(fd, 0, SEEK_END);
    const uint8_t *m = mmap(NULL, (size_t)size, PROT_READ, MAP_PRIVATE, fd, 0);
    snprintf(path, sizeof path, "%s/frames.txt", v[1]);
    FILE *f = fopen(path, "r");
    if (fd < 0 || m == MAP_FAILED || !f)
        return perror(path), 2;
    const uint32_t *o[2] = {0}, *in = NULL;
    for (int n = 0; n < 2 && fgets(line, sizeof line, f); n++) {
        unsigned long long at, out, from;
        unsigned used;
        if (sscanf(line, "%llx %u %llx %llx", &at, &used, &out, &from) != 4)
            return 2;
        o[n] = (const uint32_t *)(const void *)(m + (out - 0x400000000)), in = (const uint32_t *)(const void *)(m + (from - 0x400000000));
    }
    if (!o[1])
        return 2;
    uint8_t sha[32];
    CC_SHA256(o[0], W * H * 4, sha);
    for (int d = -1; d < 2; d++) {
        unsigned same = 0, near = 0;
        for (int y = 0; y < H; y++)
            for (int x = d < 0 ? 1 : 0; x < W - (d > 0); x++) {
                const uint32_t a = o[0][y * W + x], b = in[y * W + x + d];
                int most = 0;
                for (int k = 0; k < 24; k += 8) {
                    const int e = (int)(a >> k & 255) - (int)(b >> k & 255);
                    most = e > most ? e : -e > most ? -e : most;
                }
                same += a == b, near += most <= 1;
            }
        printf("qssr console: out[x] is in[x%+d] on %.4f%% (within 1: %.4f%%)\n", d, 100.0 * same / (W * H), 100.0 * near / (W * H)); /* there: +1, 98.48% */
    }
    unsigned other = 0;
    for (int i = 0; i < W * H; i++)
        other += o[0][i] != o[1][i];
    static const uint8_t first[4] = {0x25, 0x20, 0xCC, 0xEF}, last[4] = {0x40, 0xE7, 0x90, 0xAF}; /* as much of it as he wrote down */
    const int same = !memcmp(sha, first, 4) && !memcmp(sha + 28, last, 4);
    /* the second is drawn with the first one's history: a few pixels are rounded the other way there */
    const int kept = other > 734931 - 50 && other < 734931 + 50;
    printf("qssr console: the first picture is %s a PS5 drew, the second differs from it on %u pixels (there: 734931)\n", same ? "bit for bit the one" : "NOT the one", other);
    if (!same || !kept)
        return printf("qssr: FAIL, not what the console draws\n"), 1;
    return 0;
}

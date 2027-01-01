/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * look.c: how good the pictures are that the simulated GPU drew: against the same scene drawn with 64 samples a pixel, next
 * to what plain scaling makes of the game's picture. Louder is better (PSNR, dB). Also writes the last one to look at.
 *
 *     look <folder> <width> <height> <finished width> <finished height> [the least it must be better by, dB [how bright]] */
#include "scene.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>

static float from_half(uint16_t h) { _Float16 f; memcpy(&f, &h, 2); return (float)f; }
static float shown(float x) { return powf(x > 0 ? x < 1 ? x : 1 : 0, 1 / 2.2f); }
static void image(const char *folder, const char *name, const float *p, uint32_t w, uint32_t h)
{
    char path[1200];
    snprintf(path, sizeof path, "%s/%s.ppm", folder, name);
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (size_t i = 0; i < (size_t)w * h * 3; i++)
        fputc((int)lrintf(shown(p[i]) * 255), f);
    fclose(f);
}
int main(int c, char **v)
{
    if (c < 6)
        return 2;
    const uint32_t iw = (uint32_t)atoi(v[2]), ih = (uint32_t)atoi(v[3]), w = (uint32_t)atoi(v[4]), h = (uint32_t)atoi(v[5]);
    char path[1200], line[200];
    snprintf(path, sizeof path, "%s/pictures.mem", v[1]);
    const int fd = open(path, O_RDONLY);
    const off_t size = lseek(fd, 0, SEEK_END);
    const uint8_t *m = mmap(NULL, (size_t)size, PROT_READ, MAP_PRIVATE, fd, 0);
    snprintf(path, sizeof path, "%s/frames.txt", v[1]);
    FILE *f = fopen(path, "r");
    if (fd < 0 || m == MAP_FAILED || !f)
        return perror(path), 2;
    const float bright = c > 7 ? (float)atof(v[7]) : 1;
    float *truth = malloc((size_t)w * h * 12), *ours = malloc((size_t)w * h * 12), *plain = malloc((size_t)w * h * 12);
    uint32_t n = 0;
    double last = 0, base = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned long long at, out, in;
        unsigned used;
        if (sscanf(line, "%llx %u %llx %llx", &at, &used, &out, &in) != 4)
            continue;
        const uint16_t *o = (const uint16_t *)(m + (out - 0x400000000)), *g = (const uint16_t *)(m + (in - 0x400000000));
        double e = 0, b = 0, dark = 0;
        for (uint32_t y = 0; y < h; y++)
            for (uint32_t x = 0; x < w; x++) {
                const size_t i = (size_t)y * w + x;
                float t[3] = {0}, k[3];
                for (int s = 0; s < 64; s++) {
                    scene_at(((float)x + ((float)(s % 8) + 0.5f) / 8) / (float)h, ((float)y + ((float)(s / 8) + 0.5f) / 8) / (float)h, (float)n, k);
                    for (int q = 0; q < 3; q++)
                        t[q] += k[q] / 64;
                }
                const float gx = ((float)x + 0.5f) * (float)iw / (float)w - 0.5f, gy = ((float)y + 0.5f) * (float)ih / (float)h - 0.5f;
                const int x0 = (int)floorf(gx), y0 = (int)floorf(gy);
                for (int q = 0; q < 3; q++) {
                    float p = 0;
                    for (int j = 0; j < 4; j++) {
                        int px = x0 + (j & 1), py = y0 + (j >> 1);
                        px = px < 0 ? 0 : px >= (int)iw ? (int)iw - 1 : px, py = py < 0 ? 0 : py >= (int)ih ? (int)ih - 1 : py;
                        p += from_half(g[4 * ((size_t)py * iw + (size_t)px) + (size_t)q]) * (j & 1 ? gx - (float)x0 : 1 - gx + (float)x0) * (j >> 1 ? gy - (float)y0 : 1 - gy + (float)y0);
                    }
                    const float a = from_half(o[4 * i + (size_t)q]) / bright;
                    p /= bright;
                    truth[3 * i + (size_t)q] = t[q], ours[3 * i + (size_t)q] = a, plain[3 * i + (size_t)q] = p;
                    const double d1 = shown(a) - shown(t[q]), d2 = shown(p) - shown(t[q]);
                    e += d1 * d1, b += d2 * d2, dark += a - t[q];
                }
            }
        last = -10 * log10(e / (3.0 * w * h)), base = -10 * log10(b / (3.0 * w * h));
        printf("qssr: picture %2u: %.2f dB, plain scaling %.2f dB, brighter by %+.4f\n", n, last, base, dark / (3.0 * w * h));
        n++;
    }
    image(v[1], "true", truth, w, h), image(v[1], "qssr", ours, w, h), image(v[1], "plain", plain, w, h);
    if (c > 6 && !(last >= base + atof(v[6])))
        return printf("qssr: FAIL, no better than plain scaling\n"), 1;
    return 0;
}

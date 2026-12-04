// The compute pipelines the pairs prewarm (vk_pipe_pairs.c) found stuck in this GPU's driver, remembered for the next
// starts. On AMD's Windows driver 127-136 of the copy's compute programs never come back from the compiler (#1031
// #1041 #1066: 628 of 764 in 2 s, then nothing for 940 s in a setup's warm step), and every start waited the 20 s
// stall cut for them (#1051): 22-35 s before the window in 21 of 79 AMD Windows starts of 0.1.17-0.1.21. The ones still
// in the driver when the prewarm stalls go to pipeline-pairs.stuck beside pipeline-pairs.bin, under the device and
// driver key (vk_gpu_key_of): later prewarms on that driver queue them no more, as the stall left them before (a
// dispatch still builds one if the game asks). A new driver gives another key and tries them all again.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "platform/platform.h"
#include "vk_gpu_check.h"
#include "vk_pipe_internal.h"

enum { STUCK_MAX = 1024 };

typedef struct { uint8_t key[32]; uint32_t first; } StuckRec;

static struct {
    char path[PLAT_PATH_MAX * 3], dev[VK_GPU_CACHE_KEY_MAX];
    StuckRec r[STUCK_MAX];
    int n, loaded;
} S;

static int hex_byte(const char *s) {
    int v = 0;
    for (int i = 0; i < 2; i++) {
        char c = s[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}

void stuck_load(const char *pairs_path) {
    S.n = 0, S.loaded = 1;
    snprintf(S.path, sizeof S.path, "%s", pairs_path);
    char *dot = strrchr(S.path, '.');
    if (dot) snprintf(dot, sizeof S.path - (size_t)(dot - S.path), ".stuck");
    const VkCtx *c = vk_ctx();
    if (!c) return;
    vk_gpu_key_of(&c->props, S.dev, sizeof S.dev);
    uint64_t size = 0;
    char *text = (char *)plat_file_read(S.path, &size);
    if (!text) return;
    char *buf = realloc(text, size + 1);
    if (!buf) {
        free(text);
        return;
    }
    buf[size] = 0;
    char *save = NULL, *line = strtok_r(buf, "\r\n", &save);
    if (!line || strcmp(line, S.dev)) {   // another GPU or driver: every program is tried again
        if (line) rt_log("vk_pipeline: pairs prewarm: %s is for another GPU or driver; trying its programs again", S.path);
        free(buf);
        return;
    }
    while ((line = strtok_r(NULL, "\r\n", &save)) && S.n < STUCK_MAX) {
        StuckRec *s = &S.r[S.n];
        int ok = strlen(line) > 65 && line[64] == ' ';
        for (int i = 0; ok && i < 32; i++) {
            int v = hex_byte(line + 2 * i);
            if (v < 0) ok = 0;
            else s->key[i] = (uint8_t)v;
        }
        if (ok) s->first = (uint32_t)strtoul(line + 65, NULL, 10), S.n++;
    }
    free(buf);
    if (S.n) rt_log("vk_pipeline: pairs prewarm: %d compute programs stuck in this driver before are not queued (%s)", S.n, S.path);
}

int stuck_has(const uint8_t key[32], uint32_t first) {
    for (int i = 0; i < S.n; i++)
        if (S.r[i].first == first && !memcmp(S.r[i].key, key, 32)) return 1;
    return 0;
}

void stuck_add(const uint8_t key[32], uint32_t first) {
    if (!S.loaded || S.n >= STUCK_MAX || stuck_has(key, first)) return;
    memcpy(S.r[S.n].key, key, 32);
    S.r[S.n++].first = first;
}

void stuck_write(void) {
    if (!S.loaded || !S.dev[0] || !S.n) return;
    size_t cap = sizeof S.dev + 2 + (size_t)S.n * 80, len = 0;
    char *out = malloc(cap);
    if (!out) return;
    len += (size_t)snprintf(out + len, cap - len, "%s\n", S.dev);
    for (int i = 0; i < S.n; i++) {
        for (int b = 0; b < 32; b++) len += (size_t)snprintf(out + len, cap - len, "%02x", S.r[i].key[b]);
        len += (size_t)snprintf(out + len, cap - len, " %u\n", S.r[i].first);
    }
    if (!plat_file_write_atomic(S.path, out, len)) rt_log("vk_pipeline: cannot write %s", S.path);
    else rt_log("vk_pipeline: pairs prewarm: %d compute programs stuck in this driver, kept in %s", S.n, S.path);
    free(out);
}

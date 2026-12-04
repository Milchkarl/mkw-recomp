// The save data's size and free space, which 1.9.0's main imports (nn::fs::GetSaveDataSize and nn::fs::GetFreeSpaceSize;
// 1.0.0 and 1.8.0 call neither, found by comparing the import lists of main). Unreplaced, the SDK's own versions open the
// fs service by IPC: svc 0x1f in nn::sm::Initialize, the first frame of a 1.9.0 start (g190c, 03/12/2026).
// The game asks both before saving a replay: main+0xf1bc10 takes the save's size minus what it holds minus the free space
// of "save", 0x8000 bytes when that is negative, rounded up to 16 KiB, as the room the file system itself needs; and
// main+0x8e9d60 reads the free space alone. The host directory has no size of its own and the dump no control.nacp, so
// the figures are mkw-neo's (MIT, dm/host/hle_fs.c, its fallback without control data): 256 MiB of data with a 16 MiB
// journal, and 256 MiB free on any mount.
#include <stdint.h>

#include "fs.h"
#include "host.h"

#define SAVE_SIZE (256ll << 20)
#define SAVE_JOURNAL (16ll << 20)
#define FREE_SPACE (256ll << 20)

// nn::Result nn::fs::GetSaveDataSize(int64_t *size, int64_t *journal, const nn::account::Uid &uid)
static void ov_save_data_size(Cpu *c) {
    int64_t *size = arg_p(c, 0), *journal = arg_p(c, 1);
    if (!size || !journal) {
        ret_x(c, FS_R_INVALID_ARGUMENT);
        return;
    }
    *size = SAVE_SIZE;
    *journal = SAVE_JOURNAL;
    ret_x(c, 0);
}

// nn::Result nn::fs::GetFreeSpaceSize(int64_t *out, const char *path): path is a mount name ("save") or a path in it
static void ov_free_space_size(Cpu *c) {
    int64_t *out = arg_p(c, 0);
    if (!out || !arg_p(c, 1)) {
        ret_x(c, FS_R_INVALID_ARGUMENT);
        return;
    }
    *out = FREE_SPACE;
    ret_x(c, 0);
}

HOST_OVERRIDE("_ZN2nn2fs15GetSaveDataSizeEPlS1_RKNS_7account3UidE", ov_save_data_size);
HOST_OVERRIDE("_ZN2nn2fs16GetFreeSpaceSizeEPlPKc", ov_free_space_size);

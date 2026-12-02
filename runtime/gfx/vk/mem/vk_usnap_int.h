// What vk_usnap.c shares with vk_usnap_take.c: the uniform ranges a submission binds, collected and sorted.
#ifndef VK_USNAP_INT_H
#define VK_USNAP_INT_H
#include <stdint.h>

#include "nvn_api.h"

#define ALIGN 256u
// MAX_RANGE: the largest storage or vertex range copied (MKW_USNAP_SSBO / MKW_USNAP_VBUF): a tree's per-instance data is
// double-buffered in two halves of 80 KiB (nvn_api_obj.c MKW_ACQUIRE_GPU), which the copy has to hold for the game to
// run ahead of the GPU. Uniform blocks stay at UBO_RANGE, all a binding can show a shader.
#define MAX_RANGE (256u << 10)
#define UBO_RANGE (64u << 10)
#define CALL_DEPTH 16

typedef struct { uint64_t lo, hi; } Rng;
typedef struct { Rng *r; int n, cap; } RngVec;

void usnap_collect(RngVec *v, const op_hdr *h, int depth);   // every OP_BIND_UBO range, aligned out to ALIGN
void usnap_sort(RngVec *v);                                  // by lo

// MKW_USNAP_AT_SUBMIT (vk_usnap_take.c): the bytes of a submission's uniform ranges as the submit found them.
typedef struct UsnapTake UsnapTake;
UsnapTake *usnap_take_pop(const uint64_t *handles, int n);   // the replay thread: the one vk_usnap_take_use set; NULL none
const uint8_t *usnap_take_bytes(const UsnapTake *t, uint64_t lo, uint64_t hi);   // NULL: not taken
void usnap_take_free(UsnapTake *t);
void usnap_take_cmp_extra(const UsnapTake *t);   // MKW_USNAP_CMP_X: storage and vertex ranges rewritten since the submit
int usnap_dynamic(uint64_t addr, uint64_t size);   // a range in a CPU_UNCACHED pool (the game's per-frame ring)
int usnap_ssbo_wanted(const p_bind_buf *b);       // MKW_USNAP_SSBO: this binding goes into the snapshot
int usnap_take_compare(void);   // MKW_USNAP_CMP: taken only to count what changed before the recording
#endif

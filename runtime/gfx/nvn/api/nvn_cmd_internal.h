// Internal interface of the command-buffer front end (nvn_api_cmd.c and nvn_api_state.c): the record helpers the
// render-state entry points use.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "gfx.h"
#include "host.h"
#include "nvn_api.h"

static inline cmd_t *cmd_of(const Cpu *c) { return arg_p(c, 0); }

void *cmd_rec(cmd_t *o, uint32_t op, size_t payload);   // a zeroed payload of one record
#define REC(o, OP, T) ((T *)cmd_rec((o), (OP), sizeof(T)))
// Array-carrying binds take the prefix fields plus n elements; the replay reads only the first n.
#define RECN(o, OP, T, ARR, N) ((T *)cmd_rec((o), (OP), offsetof(T, ARR) + sizeof(((T *)0)->ARR[0]) * (size_t)(N)))
void cmd_hw_fix(cmd_t *o, size_t bytes);
// nvn_rec_census.c, MKW_REC_CENSUS: the lead of each submit's draws over their recordings' end
int nvn_rc_on(void);
void nvn_rc_begin(const void *cmd);
void nvn_rc_inline(const void *cmd, uint64_t handle);
void nvn_rc_end(const void *cmd, const uint8_t *copy);
void nvn_rc_def(uint64_t reads, uint64_t changed);
void nvn_rc_submit(const uint64_t *handles, int n);
int nvn_rf_on(void);                 // nvn_rec_fixed.c: MKW_REC_CENSUS=fixed, what the recordings called again hold
void nvn_rf_call(uint64_t handle);   // a recording called (inlined) into another
void nvn_rf_submit(void);            // every submit: the census line every 1500
void nvn_rs_op(const uint8_t *p);    // nvn_rec_seq.c: MKW_REC_CENSUS=seq, each op of a submit as resolve_deferred walks it
void nvn_rs_end(void);               // the submit's walk done: compared with the previous big submit
void cmd_copy_view(view_t *dst, uint8_t *has, const NVNtextureView *v);
const tex_t *cmd_tex_pin(const NVNtexture *nt);
uint64_t cmd_pin_count(void);   // texture pins kept (MKW_PRIV_LOG)
// nvn_cmd_copies.c: the recording copies behind command handles. by_command: keyed by command memory (a recording made
// without control memory), released when the game adds that command memory again; otherwise by control memory.
uint8_t *cmd_copy_flatten(const uint8_t *p, size_t n);   // the recording [p, p + n) copied into one checked block
uint8_t *cmd_seg_resize(uint8_t *seg, size_t used, size_t cap, size_t *got);   // a recording buffer (a block)
void cmd_seg_free(uint8_t *seg);
int cmd_copy_takes(size_t n);                 // MKW_REC_HANDOVER: a recording of n bytes hands its buffer over
uint8_t *cmd_copy_take(uint8_t *seg, size_t n);   // the recording in its buffer becomes the copy, checked
void cmd_copy_add(int by_command, uintptr_t lo, uintptr_t hi, uint8_t *copy);
void cmd_copies_release(int by_command, uintptr_t lo, uintptr_t hi);
uint64_t cmd_copy_touch(uint64_t handle, uint64_t now, const char *what);   // marked used by submission now; its bytes
uint64_t cmd_submit_next(void);                                             // the next submission's number
void cmd_copies_claim_async(const uint64_t *handles, uint64_t *out, int n, uint64_t now);
void cmd_copy_set_deferred(uint64_t handle, int some);

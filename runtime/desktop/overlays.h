/* PES11PORT — recompiled MWo3 code overlays.
 *
 * The game's overlay manager copies an overlay (0x80-byte "MWo3" header, then
 * code and data) to its fixed load address and calls into it. Each overlay was
 * recompiled ahead of time (tools/ovl_recomp.py); what remains at run time is
 * to make the dispatch table agree with what is actually in guest memory,
 * because several overlays are linked at the same addresses and replace each
 * other.
 */
#ifndef PES11_OVERLAYS_H
#define PES11_OVERLAYS_H

#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint32_t    id;          /* MWo3 header +0x04 */
    uint32_t    load;        /* address of the header; the image follows at +0x80 */
    uint32_t    code_size;
    const char *name;
    void      (*reg)(void);  /* registers this overlay's functions for dispatch */
} pes11_overlay;

/* Generated: build/gen_ovl/overlays_registry.c */
extern const pes11_overlay pes11_overlays[];
extern const int pes11_overlay_count;

/* Hook the firmware call the manager makes after every load, so the dispatch
 * table follows the overlays in memory. Call once, after psp_hle_init(). */
void pes11_overlays_init(void);

/* Compare guest memory against the registry and (un)register accordingly. */
void pes11_overlays_sync(void);

#endif

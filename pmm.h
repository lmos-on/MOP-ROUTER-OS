// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#ifndef PMM_H
#define PMM_H

#include <stdint.h>

/* ----------------------------------------------------------------------------
 *  MOP OS - Physical Memory Manager (Step 2.2) : 4 KiB bitmap allocator
 *
 *  DATA STRUCTURE
 *  The allocator tracks every 4 KiB physical page with ONE bit. The bitmap is
 *  an array of 64-bit words; the whole physical range is split into
 *  (total_mem / PAGE_SIZE) pages, so the bitmap must hold that many bits.
 *      BIT MEANING :  1 = page is RESERVED/used,     0 = page is FREE.
 *  Indexing is pure arithmetic on the physical address:
 *      page_number = phys_addr >> 12            (divide by 4096)
 *      word_index  = page_number >> 6           (which 64-bit word)
 *      bit_in_word = page_number & 63           (bit within that word)
 *  Set/reset/test bit [page_number]:
 *      bitmap[word_index] |=   (1ULL << bit_in_word)   -> mark used
 *      bitmap[word_index] &= ~(1ULL << bit_in_word)    -> mark free
 *      (bitmap[word_index] >> bit_in_word) & 1          -> query
 * ------------------------------------------------------------------------- */

#define PAGE_SIZE                4096UL
#define MiB                      (1024UL * 1024UL)

/* Physical RAM size presented to the PMM; keep this in sync with run.ps1 and
 * the usable range in pmm.c until the UEFI memory map is passed to the kernel. */
#define PMM_MEM_SIZE             (256UL * MiB)

/* Page / bitmap sizing for PMM_MEM_SIZE. */
#define PMM_MAX_PAGES            (PMM_MEM_SIZE / PAGE_SIZE)   /* 65536 pages  */
#define PMM_BITMAP_QWORDS        ((PMM_MAX_PAGES + 63) / 64)  /* 1024 qwords */
#define PMM_BITMAP_BYTES         (PMM_BITMAP_QWORDS * 8)      /* 8192 bytes  */

/* ----------------------------------------------------------------------------
 *  E820 / E801-style memory-map descriptor. A real bootloader would collect
 *  these from INT 0x15, EAX=0xE820 and hand the table to the kernel; for now
 *  the bootstrap uses a hardcoded snapshot (see pmm.c: pmm_mem_map[]) that
 *  models QEMU's default layout. type: 1 = usable, 2 = reserved, ... (E820).
 * ------------------------------------------------------------------------- */
struct PmmMemRegion
{
    uint64_t  base;     /* starting physical address           */
    uint64_t  length;   /* length in bytes                     */
    uint32_t  type;     /* E820 memory type (1=usable,2=reserved) */
} __attribute__((packed));

/* Initialize the PMM: internal bitmap stored in the kernel .bss image (or
 * caller-supplied buffer). All memory starts RESERVED, then usable ranges
 * from the memory map are freed, then critical system structures are pinned
 * back as reserved.
 *   mem_size      = total physical RAM in bytes.
 *   bitmap_buffer = 64-bit-aligned storage, PMM_BITMAP_BYTES long (or NULL to
 *                   use the internal static buffer). */
void      pmm_init(uint64_t mem_size, uint64_t* bitmap_buffer);

/* Storage backing pmm_init when bitmap_buffer == NULL. */
uint64_t* pmm_bitmap_storage(void);

/* Allocate one 4 KiB block. Returns its physical address (== virtual in the
 * identity map), or NULL when the bitmap is exhausted. */
void*     pmm_alloc_block(void);

/* Free one 4 KiB block. ptr must be page-aligned and inside PMM_MEM_SIZE. */
void      pmm_free_block(void* ptr);

/* Query memory footprints. */
uint64_t  pmm_get_free_memory(void);
uint64_t  pmm_get_used_memory(void);
uint64_t  pmm_get_total_memory(void);

#endif
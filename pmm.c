// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#include "pmm.h"
#include "spinlock.h"
#include "kprintf.h"

/* ============================================================================
 *  MOP OS - PMM : Physical Memory Manager, 4 KiB bitmap allocator
 *  (Step 2.2)
 *
 *  BITMAP ENCODING
 *  One bit per physical 4 KiB page. Page p of physical address A holds:
 *      p      = A / PAGE_SIZE            (A >> 12)
 *      word   = p / 64                   (p >> 6)  -> index into bitmap[]
 *      bit    = p % 64                   (p & 63)  -> mask within that word
 *  bitmap[word] bit (bit) == 1  -> page RESERVED / USED
 *  bitmap[word] bit (bit) == 0  -> page FREE
 *
 *  The whole address space is covered, so memory accounting is exact:
 *  free  = (# of 0 bits) * PAGE_SIZE
 *  used  = total_mem - free
 * ========================================================================== */

/* Default backing store for the bitmap if the caller passes NULL. Lives in
 * the kernel .bss image; pages covering it are pinned reserved in pmm_init.
 * 4096-byte alignment puts each word on a dedicated cache line boundary and
 * gives the "one page per bitmap page" mapping a clean identity. */
#define PMM_ALIGN __attribute__((aligned(PAGE_SIZE)))
#define PMM_FIRST_ALLOC_PAGE (0x00200000ULL / PAGE_SIZE)
static uint64_t s_default_bitmap[PMM_BITMAP_QWORDS] PMM_ALIGN;

static uint64_t* s_bitmap;      /* active bitmap (caller or internal). */
static uint64_t  s_mem_size;    /* system RAM in bytes (PMM_MEM_SIZE). */
static uint64_t  s_pages;       /* s_mem_size / PAGE_SIZE.             */
static uint64_t  s_qwords;      /* s_pages / 64 (rounded up).          */

/* Step 10.2: bitmap word updates are read-modify-write - two CPUs grabbing
 * the same word would hand out the same page. Short irq-safe critical
 * sections (no sleeps, no nested locks: leaf in the lock order). */
static spinlock_t pmm_lock;

/* ----------------------------------------------------------------------------
 *  Bootstrap memory map (hardcoded E820 snapshot, QEMU default 256 MiB).
 *  GNU/Linux-style ranges; type 1 = Usable, 2 = Reserved.
 *  THIS IS THE SINGLE SOURCE OF TRUTH for which physical RAM exists.
 * ------------------------------------------------------------------------- */
static const struct PmmMemRegion pmm_mem_map[] =
{
    { 0x00000000, 0x0009FC00, 1 },   /*  0B  .. 639KiB   : real-mode (partly usable) */
    { 0x0009FC00, 0x00000400, 2 },   /*  639KiB..640KiB  : EBDA                       */
    { 0x000A0000, 0x00020000, 2 },   /*  640KiB..768KiB  : VGA frame buffer           */
    { 0x000C0000, 0x00020000, 2 },   /*  768KiB..896KiB  : Option ROM / VGA BIOS       */
    { 0x000E0000, 0x00020000, 2 },   /*  896KiB..1MiB    : motherboard BIOS ROM        */
    { 0x00100000, 0x0FF00000, 1 },   /*  1MiB ..256MiB   : main usable RAM             */
};

/* ---- Bitmap primitives ---------------------------------------------------- */

/* Word/bit decomposition of a physical page number. */
static inline uint64_t pmm_word_of(uint64_t page) { return page >> 6; }
static inline uint64_t pmm_bit_of (uint64_t page) { return page & 63; }

static inline void pmm_set_reserved(uint64_t page)
{
    s_bitmap[pmm_word_of(page)] |= (1ULL << pmm_bit_of(page));
}

static inline void pmm_set_free(uint64_t page)
{
    s_bitmap[pmm_word_of(page)] &= ~(1ULL << pmm_bit_of(page));
}

/* Mark every page in [base, base+len) as RESERVED. Unaligned ranges are
 * clamped to whatever fraction of a page falls inside them. */
static void pmm_reserve_range(uint64_t base, uint64_t length)
{
    uint64_t p0 = base >> 12;                       /* first page touched  */
    uint64_t p1 = (base + length + PAGE_SIZE - 1) >> 12;   /* page AFTER last */
    uint64_t p;
    if (p1 > s_pages) p1 = s_pages;
    for (p = p0; p < p1; p++)
        pmm_set_reserved(p);
}

/* Free every page in [base, base+len). Used only on usable-map ranges. */
static void pmm_free_range(uint64_t base, uint64_t length)
{
    uint64_t p0 = base >> 12;
    uint64_t p1 = (base + length + PAGE_SIZE - 1) >> 12;
    uint64_t p;
    if (p1 > s_pages) p1 = s_pages;
    for (p = p0; p < p1; p++)
        pmm_set_free(p);
}

/* ---- Public API ----------------------------------------------------------- */

uint64_t* pmm_bitmap_storage(void)
{
    return s_default_bitmap;
}

void pmm_init(uint64_t mem_size, uint64_t* bitmap_buffer)
{
    uint64_t i;

    spinlock_init(&pmm_lock);

    s_mem_size = mem_size;
    s_pages    = mem_size / PAGE_SIZE;
    s_qwords   = (s_pages + 63) / 64;
    s_bitmap   = bitmap_buffer ? bitmap_buffer : s_default_bitmap;

    /* 1. Everything is reserved by default. The bitmap lives in kernel .bss
     *    (already zeroed), but we need 1s everywhere - write first, free
     *    later. */
    for (i = 0; i < s_qwords; i++)
        s_bitmap[i] = ~0ULL;

    /* 2. Free what the hardware actually reports as Usable. */
    for (i = 0; i < sizeof(pmm_mem_map) / sizeof(pmm_mem_map[0]); i++)
    {
        if (pmm_mem_map[i].type == 1)
            pmm_free_range(pmm_mem_map[i].base, pmm_mem_map[i].length);
    }

    /* 3. Pin system-critical structures back to RESERVED.
     *
     *    Conventional bootstrap policy: the ENTIRE first MiB (0x0..0x100000)
     *    is off-limits as a single lump - it contains the real-mode IVT/BDA,
     *    our PML4/PDPT/PD (0x1000/0x2000/0x3000), the IDT (0x5000), the boot
     *    chain + kernel staging (0x7C00..), the early kernel stack (0x90000),
     *    and the VGA frame buffer (0xA0000..0xC0000). Freeing small islands
     *    inside it is not worth the fragmentation - this is what every
     *    classical PMM (e.g. Linux's legacy zone) does. */
    pmm_reserve_range(0x00000000, 0x00100000);      /* 0x0      .. 0x100000 */

    /* The kernel binary itself: link base 0x100000 .. __image_end. We pin a
     * full MiB so the PMM never hands out pages that overlap .data/.bss or
     * the kernel's own page tables that grow with it. Note: the 1 MiB lump
     * above makes the first *free* page 0x200000, which the Step 2.2 self
     * test asserts (expects b1/b2/b3 == 0x200000/0x201000/0x202000). */
    pmm_reserve_range(0x00100000, 0x00100000);      /* 0x100000 .. 0x200000 */

    /* 4. Sanity: the bitmap itself is part of the kernel image reservation
     *    above, so the PMM can never hand it out. */
}

void* pmm_alloc_block(void)
{
    uint64_t w, bit, page;
    uint64_t f;
    void*    ret = 0;

    spinlock_acquire(&pmm_lock, &f);
    for (w = 0; w < s_qwords; w++)
    {
        if (s_bitmap[w] == ~0ULL)
            continue;                       /* this word: all pages used. */
        /* Find the least-significant 0 bit (a free page). If the word held a
         * free bit the check above guarantees ~bit exists -> BSF is defined. */
        bit = (uint64_t)__builtin_ctzll(~s_bitmap[w]);
        page = (w << 6) | bit;
        if (page >= s_pages) {
            ret = 0;                        /* beyond declared RAM. */
            break;
        }
        if (page < PMM_FIRST_ALLOC_PAGE) {
            /* Bootstrap tables, the AP trampoline, and early stacks stay
             * reserved even if a bad free corrupts their bitmap bits. */
            s_bitmap[w] |= (1ULL << bit);
            continue;
        }
        s_bitmap[w] |= (1ULL << bit);       /* reserve it. */
        ret = (void*)(page << 12);
        if (page < 0x200) {
            kprintf("PMM: alloc returning low page=0x%llx phys=0x%llx\n",
                    (unsigned long long)page, (unsigned long long)page << 12);
        }
        break;
    }
    spinlock_release(&pmm_lock, f);
    return ret;
}

void pmm_free_block(void* ptr)
{
    uint64_t page = (uint64_t)ptr >> 12;
    uint64_t f;

    if (page >= s_pages)
        return;                             /* out of the managed range. */
    if (page < (0x00200000ULL >> 12)) {
        kprintf("PMM: refused free of reserved low frame 0x%x\r\n",
                (unsigned)(page << 12));
        return;
    }
    spinlock_acquire(&pmm_lock, &f);
    s_bitmap[pmm_word_of(page)] &= ~(1ULL << pmm_bit_of(page));
    spinlock_release(&pmm_lock, f);
}

uint64_t pmm_get_free_memory(void)
{
    uint64_t w, free_bits = 0;
    uint64_t f, ret;

    spinlock_acquire(&pmm_lock, &f);
    for (w = 0; w < s_qwords; w++)
        free_bits += (uint64_t)__builtin_popcountll(~s_bitmap[w]);
    ret = free_bits * PAGE_SIZE;
    spinlock_release(&pmm_lock, f);
    return ret;
}

uint64_t pmm_get_used_memory(void)
{
    return s_mem_size - pmm_get_free_memory();
}

uint64_t pmm_get_total_memory(void)
{
    return s_mem_size;
}
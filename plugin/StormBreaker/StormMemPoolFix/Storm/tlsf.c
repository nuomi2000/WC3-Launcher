/*
 * Two Level Segregated Fit memory allocator (TLSF 3.1)
 * Copyright (c) 2006-2016, Matthew Conte. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 * See licenses/StormBreaker.TLSF.BSD.txt for the full license text.
 */
#include "tlsf.h"

#include <intrin.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN64) || defined(__x86_64__) || defined(__LP64__)
#define SB_POOL_64BIT 1
#endif

enum {
    SB_SL_LOG2 = 5,
#if defined(SB_POOL_64BIT)
    SB_ALIGN_LOG2 = 3,
    SB_FL_MAX = 32,
#else
    SB_ALIGN_LOG2 = 2,
    SB_FL_MAX = 30,
#endif
    SB_ALIGN_SIZE = (1 << SB_ALIGN_LOG2),
    SB_SL_COUNT = (1 << SB_SL_LOG2),
    SB_FL_SHIFT = (SB_SL_LOG2 + SB_ALIGN_LOG2),
    SB_FL_COUNT = (SB_FL_MAX - SB_FL_SHIFT + 1),
    SB_SMALL_BLOCK = (1 << SB_FL_SHIFT)
};

typedef struct sb_block_t {
    struct sb_block_t* prev_phys;
    size_t size_and_flags;
    struct sb_block_t* next_free;
    struct sb_block_t* prev_free;
} sb_block_t;

static const size_t kFlagFree = (size_t)1u;
static const size_t kFlagPrevFree = (size_t)2u;
static const size_t kFlagMask = (size_t)3u;
static const size_t kHeaderOverhead = sizeof(size_t);
static const size_t kUserOffset = offsetof(sb_block_t, size_and_flags) + sizeof(size_t);
static const size_t kMinBlockSize = sizeof(sb_block_t) - sizeof(sb_block_t*);
static const size_t kMaxBlockSize = ((size_t)1u) << SB_FL_MAX;

typedef struct sb_control_t {
    sb_block_t sentinel;
    unsigned int fl_bitmap;
    unsigned int sl_bitmap[SB_FL_COUNT];
    sb_block_t* free_lists[SB_FL_COUNT][SB_SL_COUNT];
} sb_control_t;

static int sb_ffs32(unsigned int mask) {
    unsigned long idx;
    return _BitScanForward(&idx, mask) ? (int)idx : -1;
}

static int sb_fls32(unsigned int mask) {
    unsigned long idx;
    return _BitScanReverse(&idx, mask) ? (int)idx : -1;
}

static int sb_fls_size(size_t v) {
#if defined(SB_POOL_64BIT)
    unsigned long idx;
    return _BitScanReverse64(&idx, (unsigned __int64)v) ? (int)idx : -1;
#else
    return sb_fls32((unsigned int)v);
#endif
}

static size_t sb_get_size(const sb_block_t* b) {
    return b->size_and_flags & ~kFlagMask;
}

static void sb_set_size(sb_block_t* b, size_t sz) {
    b->size_and_flags = sz | (b->size_and_flags & kFlagMask);
}

static int sb_is_free(const sb_block_t* b) {
    return (b->size_and_flags & kFlagFree) != 0;
}

static int sb_is_prev_free(const sb_block_t* b) {
    return (b->size_and_flags & kFlagPrevFree) != 0;
}

static int sb_is_last(const sb_block_t* b) {
    return sb_get_size(b) == 0;
}

static void* sb_to_ptr(const sb_block_t* b) {
    return (void*)((unsigned char*)b + kUserOffset);
}

static sb_block_t* sb_from_ptr(const void* p) {
    return (sb_block_t*)((unsigned char*)p - kUserOffset);
}

static sb_block_t* sb_offset_block(const void* p, ptrdiff_t delta) {
    return (sb_block_t*)((uintptr_t)p + (uintptr_t)delta);
}

static sb_block_t* sb_next_phys(const sb_block_t* b) {
    return sb_offset_block(sb_to_ptr(b), (ptrdiff_t)(sb_get_size(b) - kHeaderOverhead));
}

static sb_block_t* sb_link_next(sb_block_t* b) {
    sb_block_t* next = sb_next_phys(b);
    next->prev_phys = b;
    return next;
}

static void sb_mark_free(sb_block_t* b) {
    sb_block_t* next = sb_link_next(b);
    next->size_and_flags |= kFlagPrevFree;
    b->size_and_flags |= kFlagFree;
}

static void sb_mark_used(sb_block_t* b) {
    sb_block_t* next = sb_next_phys(b);
    next->size_and_flags &= ~kFlagPrevFree;
    b->size_and_flags &= ~kFlagFree;
}

static size_t sb_align_up(size_t v, size_t align) {
    return (v + (align - 1)) & ~(align - 1);
}

static size_t sb_align_down(size_t v, size_t align) {
    return v & ~(align - 1);
}

static void* sb_align_ptr(const void* p, size_t align) {
    return (void*)(((uintptr_t)p + (align - 1)) & ~(align - 1));
}

static size_t sb_adjust_size(size_t bytes, size_t align) {
    if (!bytes || !align || bytes >= kMaxBlockSize || bytes > SIZE_MAX - (align - 1)) return 0;
    const size_t aligned = sb_align_up(bytes, align);
    if (aligned >= kMaxBlockSize) return 0;
    return aligned < kMinBlockSize ? kMinBlockSize : aligned;
}

static void sb_map_insert(size_t bytes, int* fl_out, int* sl_out) {
    if (bytes < SB_SMALL_BLOCK) {
        *fl_out = 0;
        *sl_out = (int)bytes / (SB_SMALL_BLOCK / SB_SL_COUNT);
    } else {
        int fl = sb_fls_size(bytes);
        int sl = (int)(bytes >> (fl - SB_SL_LOG2)) ^ (1 << SB_SL_LOG2);
        *fl_out = fl - (SB_FL_SHIFT - 1);
        *sl_out = sl;
    }
}

static void sb_map_search(size_t bytes, int* fl_out, int* sl_out) {
    if (bytes >= SB_SMALL_BLOCK) {
        const size_t step = (((size_t)1u) << (sb_fls_size(bytes) - SB_SL_LOG2)) - 1u;
        bytes += step;
    }
    sb_map_insert(bytes, fl_out, sl_out);
}

static void sb_list_remove(sb_control_t* ctrl, sb_block_t* b, int fl, int sl) {
    sb_block_t* prev = b->prev_free;
    sb_block_t* next = b->next_free;
    next->prev_free = prev;
    prev->next_free = next;
    if (ctrl->free_lists[fl][sl] == b) {
        ctrl->free_lists[fl][sl] = next;
        if (next == &ctrl->sentinel) {
            ctrl->sl_bitmap[fl] &= ~(1u << sl);
            if (!ctrl->sl_bitmap[fl]) {
                ctrl->fl_bitmap &= ~(1u << fl);
            }
        }
    }
}

static void sb_list_insert(sb_control_t* ctrl, sb_block_t* b, int fl, int sl) {
    sb_block_t* head = ctrl->free_lists[fl][sl];
    b->next_free = head;
    b->prev_free = &ctrl->sentinel;
    head->prev_free = b;
    ctrl->free_lists[fl][sl] = b;
    ctrl->fl_bitmap |= (1u << fl);
    ctrl->sl_bitmap[fl] |= (1u << sl);
}

static void sb_block_remove(sb_control_t* ctrl, sb_block_t* b) {
    int fl = 0, sl = 0;
    sb_map_insert(sb_get_size(b), &fl, &sl);
    sb_list_remove(ctrl, b, fl, sl);
}

static void sb_block_insert(sb_control_t* ctrl, sb_block_t* b) {
    int fl = 0, sl = 0;
    sb_map_insert(sb_get_size(b), &fl, &sl);
    sb_list_insert(ctrl, b, fl, sl);
}

static int sb_can_split(const sb_block_t* b, size_t needed) {
    return sb_get_size(b) >= sizeof(sb_block_t) + needed;
}

static sb_block_t* sb_split(sb_block_t* b, size_t needed) {
    sb_block_t* tail = sb_offset_block(sb_to_ptr(b), (ptrdiff_t)(needed - kHeaderOverhead));
    const size_t tail_size = sb_get_size(b) - (needed + kHeaderOverhead);
    tail->size_and_flags = 0;
    sb_set_size(tail, tail_size);
    sb_set_size(b, needed);
    sb_mark_free(tail);
    return tail;
}

static sb_block_t* sb_absorb(sb_block_t* prev, sb_block_t* cur) {
    prev->size_and_flags += sb_get_size(cur) + kHeaderOverhead;
    sb_link_next(prev);
    return prev;
}

static sb_block_t* sb_coalesce_prev(sb_control_t* ctrl, sb_block_t* b) {
    if (sb_is_prev_free(b)) {
        sb_block_t* prev = b->prev_phys;
        sb_block_remove(ctrl, prev);
        b = sb_absorb(prev, b);
    }
    return b;
}

static sb_block_t* sb_coalesce_next(sb_control_t* ctrl, sb_block_t* b) {
    sb_block_t* next = sb_next_phys(b);
    if (sb_is_free(next)) {
        sb_block_remove(ctrl, next);
        b = sb_absorb(b, next);
    }
    return b;
}

static void sb_trim_free(sb_control_t* ctrl, sb_block_t* b, size_t needed) {
    if (sb_can_split(b, needed)) {
        sb_block_t* tail = sb_split(b, needed);
        sb_link_next(b);
        tail->size_and_flags |= kFlagPrevFree;
        sb_block_insert(ctrl, tail);
    }
}

static void sb_trim_used(sb_control_t* ctrl, sb_block_t* b, size_t needed) {
    if (sb_can_split(b, needed)) {
        sb_block_t* tail = sb_split(b, needed);
        tail->size_and_flags &= ~kFlagPrevFree;
        tail = sb_coalesce_next(ctrl, tail);
        sb_block_insert(ctrl, tail);
    }
}

static sb_block_t* sb_find_free(sb_control_t* ctrl, size_t needed) {
    if (!needed) return 0;
    int fl = 0, sl = 0;
    sb_map_search(needed, &fl, &sl);
    if (fl >= SB_FL_COUNT) return 0;

    unsigned int sl_map = ctrl->sl_bitmap[fl] & (~0u << sl);
    if (!sl_map) {
        const unsigned int fl_map = ctrl->fl_bitmap & (~0u << (fl + 1));
        if (!fl_map) return 0;
        fl = sb_ffs32(fl_map);
        sl_map = ctrl->sl_bitmap[fl];
    }
    sl = sb_ffs32(sl_map);
    sb_block_t* b = ctrl->free_lists[fl][sl];
    sb_list_remove(ctrl, b, fl, sl);
    return b;
}

static void* sb_prepare_used(sb_control_t* ctrl, sb_block_t* b, size_t needed) {
    if (!b) return 0;
    sb_trim_free(ctrl, b, needed);
    sb_mark_used(b);
    return sb_to_ptr(b);
}

void tlsf_toggle_optimized_memory_locality(int enable) {
    (void)enable;
}

size_t tlsf_size(void) { return sizeof(sb_control_t); }
size_t tlsf_align_size(void) { return SB_ALIGN_SIZE; }
size_t tlsf_block_size_min(void) { return kMinBlockSize; }
size_t tlsf_block_size_max(void) { return kMaxBlockSize; }
size_t tlsf_pool_overhead(void) { return 2 * kHeaderOverhead; }
size_t tlsf_alloc_overhead(void) { return kHeaderOverhead; }

size_t tlsf_allocation_pool_size(size_t bytes, size_t align) {
    if (!bytes || !align || (align & (align - 1)) != 0) return 0;
    if (align < SB_ALIGN_SIZE) align = SB_ALIGN_SIZE;
    if (bytes > SIZE_MAX - (SB_ALIGN_SIZE - 1)) return 0;

    size_t adjusted = sb_adjust_size(bytes, SB_ALIGN_SIZE);
    if (!adjusted) return 0;

    size_t searchable = adjusted;
    if (align > SB_ALIGN_SIZE) {
        const size_t gap_min = sizeof(sb_block_t);
        if (adjusted > SIZE_MAX - align || adjusted + align > SIZE_MAX - gap_min) return 0;
        size_t with_gap = adjusted + align + gap_min;
        if (with_gap > SIZE_MAX - (align - 1)) return 0;
        searchable = sb_adjust_size(with_gap, align);
        if (!searchable) return 0;
    }

    if (searchable >= SB_SMALL_BLOCK) {
        const int shift = sb_fls_size(searchable) - SB_SL_LOG2;
        const size_t round = (((size_t)1u) << shift) - 1u;
        if (searchable > SIZE_MAX - round) return 0;
        searchable += round;
    }
    if (searchable >= kMaxBlockSize || searchable > SIZE_MAX - (SB_ALIGN_SIZE - 1)) return 0;
    searchable = sb_align_up(searchable, SB_ALIGN_SIZE);
    if (searchable > SIZE_MAX - tlsf_pool_overhead()) return 0;
    return searchable + tlsf_pool_overhead();
}

tlsf_t tlsf_create(void* mem) {
    if (!mem || ((uintptr_t)mem & (SB_ALIGN_SIZE - 1)) != 0) return 0;
    sb_control_t* ctrl = (sb_control_t*)mem;
    ctrl->sentinel.next_free = &ctrl->sentinel;
    ctrl->sentinel.prev_free = &ctrl->sentinel;
    ctrl->fl_bitmap = 0;
    for (int i = 0; i < SB_FL_COUNT; ++i) {
        ctrl->sl_bitmap[i] = 0;
        for (int j = 0; j < SB_SL_COUNT; ++j) {
            ctrl->free_lists[i][j] = &ctrl->sentinel;
        }
    }
    return (tlsf_t)ctrl;
}

tlsf_t tlsf_create_with_pool(void* mem, size_t bytes) {
    if (bytes < tlsf_size()) return 0;
    tlsf_t tlsf = tlsf_create(mem);
    if (tlsf && !tlsf_add_pool(tlsf, (char*)mem + tlsf_size(), bytes - tlsf_size())) {
        return 0;
    }
    return tlsf;
}

void tlsf_destroy(tlsf_t tlsf) {
    (void)tlsf;
}

pool_t tlsf_get_pool(tlsf_t tlsf) {
    return (pool_t)((char*)tlsf + tlsf_size());
}

pool_t tlsf_add_pool(tlsf_t tlsf, void* mem, size_t bytes) {
    const size_t overhead = tlsf_pool_overhead();
    if (!tlsf || !mem || bytes < overhead || ((uintptr_t)mem & (SB_ALIGN_SIZE - 1)) != 0) return 0;
    const size_t pool_bytes = sb_align_down(bytes - overhead, SB_ALIGN_SIZE);
    if (pool_bytes < kMinBlockSize || pool_bytes >= kMaxBlockSize) return 0;

    sb_block_t* b = sb_offset_block(mem, -(ptrdiff_t)kHeaderOverhead);
    b->size_and_flags = pool_bytes | kFlagFree;
    sb_block_insert((sb_control_t*)tlsf, b);

    sb_block_t* sentinel = sb_link_next(b);
    sentinel->size_and_flags = kFlagPrevFree;
    return mem;
}

void tlsf_remove_pool(tlsf_t tlsf, pool_t pool) {
    if (!tlsf || !pool || !tlsf_pool_is_empty(pool)) return;
    sb_control_t* ctrl = (sb_control_t*)tlsf;
    sb_block_t* b = sb_offset_block(pool, -(ptrdiff_t)kHeaderOverhead);
    int fl = 0, sl = 0;
    sb_map_insert(sb_get_size(b), &fl, &sl);
    sb_list_remove(ctrl, b, fl, sl);
}

void* tlsf_malloc(tlsf_t tlsf, size_t size) {
    if (!tlsf) return 0;
    sb_control_t* ctrl = (sb_control_t*)tlsf;
    const size_t adjust = sb_adjust_size(size, SB_ALIGN_SIZE);
    sb_block_t* b = sb_find_free(ctrl, adjust);
    return sb_prepare_used(ctrl, b, adjust);
}

void* tlsf_memalign(tlsf_t tlsf, size_t align, size_t size) {
    if (!tlsf || !align || (align & (align - 1)) != 0) return 0;
    if (align <= SB_ALIGN_SIZE) return tlsf_malloc(tlsf, size);
    sb_control_t* ctrl = (sb_control_t*)tlsf;
    const size_t adjust = sb_adjust_size(size, SB_ALIGN_SIZE);
    if (!adjust) return 0;
    const size_t gap_min = sizeof(sb_block_t);
    if (adjust > SIZE_MAX - align || adjust + align > SIZE_MAX - gap_min) return 0;
    const size_t needed = sb_adjust_size(adjust + align + gap_min, align);
    if (!needed) return 0;

    sb_block_t* b = sb_find_free(ctrl, needed);
    if (b) {
        void* ptr = sb_to_ptr(b);
        void* aligned = sb_align_ptr(ptr, align);
        size_t gap = (size_t)((uintptr_t)aligned - (uintptr_t)ptr);
        if (gap && gap < gap_min) {
            const size_t rem = gap_min - gap;
            const size_t off = rem > align ? rem : align;
            aligned = sb_align_ptr((void*)((uintptr_t)aligned + off), align);
            gap = (size_t)((uintptr_t)aligned - (uintptr_t)ptr);
        }
        if (gap) {
            if (sb_can_split(b, gap)) {
                sb_block_t* tail = sb_split(b, gap - kHeaderOverhead);
                tail->size_and_flags |= kFlagPrevFree;
                sb_link_next(b);
                sb_block_insert(ctrl, b);
                b = tail;
            }
        }
    }
    return sb_prepare_used(ctrl, b, adjust);
}

void tlsf_free(tlsf_t tlsf, void* ptr) {
    if (!ptr) return;
    sb_control_t* ctrl = (sb_control_t*)tlsf;
    sb_block_t* b = sb_from_ptr(ptr);
    sb_mark_free(b);
    b = sb_coalesce_prev(ctrl, b);
    b = sb_coalesce_next(ctrl, b);
    sb_block_insert(ctrl, b);
}

void* tlsf_realloc(tlsf_t tlsf, void* ptr, size_t size) {
    sb_control_t* ctrl = (sb_control_t*)tlsf;
    if (ptr && size == 0) {
        tlsf_free(tlsf, ptr);
        return 0;
    }
    if (!ptr) {
        return tlsf_malloc(tlsf, size);
    }
    sb_block_t* b = sb_from_ptr(ptr);
    sb_block_t* next = sb_next_phys(b);
    const size_t cur = sb_get_size(b);
    const size_t combined = cur + sb_get_size(next) + kHeaderOverhead;
    const size_t adjust = sb_adjust_size(size, SB_ALIGN_SIZE);
    if (!adjust) return 0;

    if (adjust > cur && (!sb_is_free(next) || adjust > combined)) {
        void* p = tlsf_malloc(tlsf, size);
        if (p) {
            memcpy(p, ptr, cur < size ? cur : size);
            tlsf_free(tlsf, ptr);
        }
        return p;
    }
    if (adjust > cur) {
        sb_coalesce_next(ctrl, b);
        sb_mark_used(b);
    }
    sb_trim_used(ctrl, b, adjust);
    return ptr;
}

void* tlsf_realloc_in_place(tlsf_t tlsf, void* ptr, size_t size) {
    if (!tlsf || !ptr || size == 0) return 0;
    sb_control_t* ctrl = (sb_control_t*)tlsf;
    sb_block_t* b = sb_from_ptr(ptr);
    sb_block_t* next = sb_next_phys(b);
    const size_t cur = sb_get_size(b);
    const size_t adjust = sb_adjust_size(size, SB_ALIGN_SIZE);
    if (!adjust) return 0;

    if (adjust > cur) {
        const size_t combined = cur + sb_get_size(next) + kHeaderOverhead;
        if (!sb_is_free(next) || adjust > combined) return 0;
        sb_coalesce_next(ctrl, b);
        sb_mark_used(b);
    }
    sb_trim_used(ctrl, b, adjust);
    return ptr;
}

size_t tlsf_block_size(void* ptr) {
    return ptr ? sb_get_size(sb_from_ptr(ptr)) : 0;
}

int tlsf_block_is_free(void* ptr) {
    return ptr ? sb_is_free(sb_from_ptr(ptr)) : 1;
}

int tlsf_block_is_valid_in_range(void* ptr, void* range_base, size_t range_size) {
    const size_t overhead = tlsf_pool_overhead();
    if (!ptr || !range_base || range_size < overhead + kMinBlockSize) return 0;
    const uintptr_t addr = (uintptr_t)ptr;
    const uintptr_t begin = (uintptr_t)range_base;
    if ((begin & (SB_ALIGN_SIZE - 1)) != 0 || begin < kHeaderOverhead || range_size > UINTPTR_MAX - begin) return 0;
    const size_t pool_bytes = sb_align_down(range_size - overhead, SB_ALIGN_SIZE);
    if (pool_bytes < kMinBlockSize || pool_bytes >= kMaxBlockSize) return 0;
    const uintptr_t floor = begin - kHeaderOverhead;
    const uintptr_t sentinel_addr = begin + pool_bytes;
    if (addr < begin + kHeaderOverhead || addr >= sentinel_addr || (addr & (SB_ALIGN_SIZE - 1)) != 0) return 0;

    sb_block_t* b = sb_from_ptr(ptr);
    if ((uintptr_t)b < floor || (uintptr_t)b >= sentinel_addr) return 0;
    const size_t sz = sb_get_size(b);
    if (sz < kMinBlockSize || sz >= kMaxBlockSize || (sz & (SB_ALIGN_SIZE - 1)) != 0 || sz < kHeaderOverhead) return 0;
    if (sz - kHeaderOverhead > sentinel_addr - addr) return 0;

    sb_block_t* next = sb_next_phys(b);
    if ((uintptr_t)next < floor || (uintptr_t)next > sentinel_addr || sb_is_prev_free(next) || sb_is_free(b))
        return 0;
    if (sb_is_prev_free(b)) {
        if ((uintptr_t)b == floor)
            return 0;
        sb_block_t* prev = b->prev_phys;
        if (!prev || (uintptr_t)prev < floor || (uintptr_t)prev >= (uintptr_t)b || !sb_is_free(prev) || sb_next_phys(prev) != b)
            return 0;
    }
    return 1;
}

void tlsf_walk_pool(pool_t pool, tlsf_walker walker, void* user) {
    if (!pool || !walker) return;
    sb_block_t* b = sb_offset_block(pool, -(ptrdiff_t)kHeaderOverhead);
    while (b && !sb_is_last(b)) {
        walker(sb_to_ptr(b), sb_get_size(b), !sb_is_free(b), user);
        b = sb_next_phys(b);
    }
}

int tlsf_pool_is_empty(pool_t pool) {
    if (!pool) return 0;
    sb_block_t* b = sb_offset_block(pool, -(ptrdiff_t)kHeaderOverhead);
    if (!sb_is_free(b) || sb_is_last(b)) return 0;
    sb_block_t* next = sb_next_phys(b);
    return next && sb_is_last(next) && !sb_is_free(next);
}

int tlsf_check(tlsf_t tlsf) {
    sb_control_t* ctrl = (sb_control_t*)tlsf;
    for (int i = 0; i < SB_FL_COUNT; ++i) {
        for (int j = 0; j < SB_SL_COUNT; ++j) {
            const int fl_bit = (ctrl->fl_bitmap & (1u << i)) != 0;
            const int sl_list = (int)ctrl->sl_bitmap[i];
            const int sl_bit = (sl_list & (1u << j)) != 0;
            const sb_block_t* b = ctrl->free_lists[i][j];

            if (!fl_bit && sl_bit) return -1;
            if (!sl_bit) {
                if (b != &ctrl->sentinel) return -1;
                continue;
            }
            if (!sl_list || b == &ctrl->sentinel) return -1;
            while (b != &ctrl->sentinel) {
                int fli = 0, sli = 0;
                if (!sb_is_free(b) || sb_is_prev_free(b)) return -1;
                const sb_block_t* next = sb_next_phys(b);
                if (sb_is_free(next) || !sb_is_prev_free(next)) return -1;
                if (sb_get_size(b) < kMinBlockSize) return -1;
                sb_map_insert(sb_get_size(b), &fli, &sli);
                if (fli != i || sli != j) return -1;
                b = b->next_free;
            }
        }
    }
    return 0;
}

typedef struct {
    int prev_status;
    int status;
} sb_integrity_t;

static void sb_integrity_walker(void* ptr, size_t size, int used, void* user) {
    (void)used;
    sb_block_t* b = sb_from_ptr(ptr);
    sb_integrity_t* integ = (sb_integrity_t*)user;
    const int prev = sb_is_prev_free(b) ? 1 : 0;
    const int cur = sb_is_free(b) ? 1 : 0;
    if (integ->prev_status != prev || size != sb_get_size(b)) {
        integ->status--;
    }
    integ->prev_status = cur;
}

int tlsf_check_pool(pool_t pool) {
    sb_integrity_t integ = { 0, 0 };
    tlsf_walk_pool(pool, sb_integrity_walker, &integ);
    return integ.status;
}

void InitThreadCache(void) {}
void* AllocateFromCache(size_t size) { (void)size; return 0; }
bool TryReturnToCache(void* ptr, size_t size) { (void)ptr; (void)size; return false; }
void CleanupThreadCache(void) {}
void CleanupAllThreadCaches(void) {}

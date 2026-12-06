/*
 * Two Level Segregated Fit memory allocator (TLSF 3.1)
 * Copyright (c) 2006-2016, Matthew Conte. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 * See licenses/StormBreaker.TLSF.BSD.txt for the full license text.
 */
#ifndef STORMBREAKER_TLSF_H
#define STORMBREAKER_TLSF_H

#include <stdbool.h>
#include <stddef.h>

#if defined(__cplusplus)
extern "C" {
#endif

typedef void* tlsf_t;
typedef void* pool_t;
typedef void (*tlsf_walker)(void* ptr, size_t size, int used, void* user);

tlsf_t tlsf_create(void* mem);
tlsf_t tlsf_create_with_pool(void* mem, size_t bytes);
void tlsf_destroy(tlsf_t tlsf);
pool_t tlsf_get_pool(tlsf_t tlsf);

pool_t tlsf_add_pool(tlsf_t tlsf, void* mem, size_t bytes);
void tlsf_remove_pool(tlsf_t tlsf, pool_t pool);

void* tlsf_malloc(tlsf_t tlsf, size_t bytes);
void* tlsf_memalign(tlsf_t tlsf, size_t align, size_t bytes);
void* tlsf_realloc(tlsf_t tlsf, void* ptr, size_t size);
void* tlsf_realloc_in_place(tlsf_t tlsf, void* ptr, size_t size);
void tlsf_free(tlsf_t tlsf, void* ptr);

void tlsf_toggle_optimized_memory_locality(int enable);

size_t tlsf_block_size(void* ptr);
int tlsf_block_is_free(void* ptr);
int tlsf_block_is_valid_in_range(void* ptr, void* range_base, size_t range_size);

size_t tlsf_size(void);
size_t tlsf_align_size(void);
size_t tlsf_block_size_min(void);
size_t tlsf_block_size_max(void);
size_t tlsf_pool_overhead(void);
size_t tlsf_alloc_overhead(void);
size_t tlsf_allocation_pool_size(size_t bytes, size_t align);

void tlsf_walk_pool(pool_t pool, tlsf_walker walker, void* user);
int tlsf_pool_is_empty(pool_t pool);
int tlsf_check(tlsf_t tlsf);
int tlsf_check_pool(pool_t pool);

void InitThreadCache(void);
void* AllocateFromCache(size_t size);
bool TryReturnToCache(void* ptr, size_t size);
void CleanupThreadCache(void);
void CleanupAllThreadCaches(void);

#if defined(__cplusplus)
}
#endif

#endif

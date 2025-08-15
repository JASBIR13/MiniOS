#include "allocator.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

// Simple allocation statistics
static size_t total_allocated_bytes = 0;
static size_t active_allocations = 0;

// Internal header to store size before user pointer
typedef struct {
    size_t size;
} alloc_header_t;

void *mini_malloc(size_t size) {
    if (size == 0) {
        fprintf(stderr, "[Allocator] Warning: mini_malloc(0)\n");
        return NULL;
    }

    alloc_header_t *header = malloc(sizeof(alloc_header_t) + size);
    if (!header) {
        fprintf(stderr, "[Allocator] ERROR: Out of memory allocating %zu bytes\n", size);
        exit(EXIT_FAILURE);
    }

    header->size = size;
    total_allocated_bytes += size;
    active_allocations++;

    return (void *)(header + 1); // Return pointer after header
}

void mini_free(void *ptr) {
    if (!ptr) return;

    alloc_header_t *header = (alloc_header_t *)ptr - 1;
    total_allocated_bytes -= header->size;
    active_allocations--;

    free(header);
}

void *mini_calloc(size_t nmemb, size_t size) {
    size_t total_size = nmemb * size;
    void *ptr = mini_malloc(total_size);
    if (ptr) memset(ptr, 0, total_size);
    return ptr;
}

void *mini_realloc(void *ptr, size_t size) {
    if (!ptr) {
        return mini_malloc(size);
    }
    if (size == 0) {
        mini_free(ptr);
        return NULL;
    }

    alloc_header_t *header = (alloc_header_t *)ptr - 1;
    size_t old_size = header->size;

    alloc_header_t *new_header = realloc(header, sizeof(alloc_header_t) + size);
    if (!new_header) {
        fprintf(stderr, "[Allocator] ERROR: Out of memory reallocating to %zu bytes\n", size);
        exit(EXIT_FAILURE);
    }

    total_allocated_bytes -= old_size;
    total_allocated_bytes += size;
    new_header->size = size;

    return (void *)(new_header + 1);
}

size_t mini_total_allocated(void) {
    return total_allocated_bytes;
}

size_t mini_allocation_count(void) {
    return active_allocations;
}

void mini_allocator_stats(void) {
    printf("[Allocator Stats] Active allocations: %zu, Total bytes: %zu\n",
           active_allocations, total_allocated_bytes);
}

void mini_allocator_reset(void) {
    total_allocated_bytes = 0;
    active_allocations = 0;
}

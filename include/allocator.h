#ifndef ALLOCATOR_H
#define ALLOCATOR_H

#include <stddef.h> // size_t

// Allocator API
void  *mini_malloc(size_t size);
void   mini_free(void *ptr);
void  *mini_calloc(size_t nmemb, size_t size);
void  *mini_realloc(void *ptr, size_t size);

// Debug / Tracking
size_t mini_total_allocated(void);  // Total bytes allocated (net)
size_t mini_allocation_count(void); // Active allocations
void   mini_allocator_stats(void);  // Print stats to stdout

// Optional: cleanup function for tests or shutdown
void   mini_allocator_reset(void);

#endif // ALLOCATOR_H

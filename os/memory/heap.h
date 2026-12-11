#ifndef PROJECT141_HEAP_H
#define PROJECT141_HEAP_H

#include <stdint.h>

#define HEAP_MAX_BYTES (64ULL * 1024ULL * 1024ULL)

int heap_init(void);
void *kmalloc(uint64_t size);
int kfree(void *pointer);
uint64_t heap_total_bytes(void);
uint64_t heap_free_bytes(void);

#endif

#ifndef ARENA_H
#define ARENA_H

#include <stddef.h>

#define ARENA_BLOCK_SIZE (1 << 20)  /* 1 MiB per block */

typedef struct ArenaBlock {
        char *data;
        size_t used;
        size_t capacity;
        struct ArenaBlock *next;
} ArenaBlock;

typedef struct {
        ArenaBlock *head;           /* First block (for iteration) */
        ArenaBlock *current;        /* Current allocation target */
        size_t total_allocated;     /* Total bytes across all blocks */
} Arena;

Arena  arena_create(void);
char  *arena_alloc(Arena *a, size_t nbytes);
char  *arena_strdup(Arena *a, const char *s);
void   arena_destroy(Arena *a);

#endif /* ARENA_H */

#include "arena.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARENA_ALIGN (_Alignof(max_align_t))

static ArenaBlock *arena_block_create(size_t capacity) {
  ArenaBlock *b = malloc(sizeof(ArenaBlock));
  if (!b) {
    fprintf(stderr, "navio: out of memory (arena block header)\n");
    return NULL;
  }
  b->data = malloc(capacity);
  if (!b->data) {
    fprintf(stderr, "navio: out of memory (arena block %zu bytes)\n",
            capacity);
    free(b);
    return NULL;
  }
  b->used = 0;
  b->capacity = capacity;
  b->next = NULL;
  return b;
}

Arena arena_create(void) {
  Arena a;
  a.head = arena_block_create(ARENA_INITIAL_BLOCK_SIZE);
  a.current = a.head;
  a.total_allocated = 0;
  return a;
}

static char *arena_alloc_new_block(Arena *a, size_t nbytes) {
  /* New block. Oversize requests get their own exactly-sized block. */
  size_t cap = nbytes > ARENA_BLOCK_SIZE ? nbytes : ARENA_BLOCK_SIZE;
  ArenaBlock *b = arena_block_create(cap);
  if (!b)
    return NULL;

  if (a->current)
    a->current->next = b;
  else
    a->head = b;
  a->current = b;

  char *ptr = b->data;
  b->used = nbytes;
  a->total_allocated += nbytes;
  return ptr;
}

char *arena_alloc(Arena *a, size_t nbytes) {
  if (nbytes == 0)
    return NULL;

  /* Align up to the platform's strictest alignment. */
  nbytes = (nbytes + (ARENA_ALIGN - 1)) & ~(size_t)(ARENA_ALIGN - 1);

  if (a->current) {
    size_t aligned_used =
        (a->current->used + (ARENA_ALIGN - 1)) & ~(size_t)(ARENA_ALIGN - 1);
    if (aligned_used + nbytes <= a->current->capacity) {
      char *ptr = a->current->data + aligned_used;
      a->current->used = aligned_used + nbytes;
      a->total_allocated += nbytes;
      return ptr;
    }
  }

  return arena_alloc_new_block(a, nbytes);
}

char *arena_strdup_len(Arena *a, const char *s, size_t len) {
  size_t need = len + 1;
  char *ptr;

  if (a->current && (a->current->used + need <= a->current->capacity)) {
    ptr = a->current->data + a->current->used;
    a->current->used += need;
    a->total_allocated += need;
  } else {
    ptr = arena_alloc_new_block(a, need);
    if (!ptr)
      return NULL;
  }

  if (len > 0)
    memcpy(ptr, s, len);
  ptr[len] = '\0';
  return ptr;
}

char *arena_strdup(Arena *a, const char *s) {
  return arena_strdup_len(a, s, strlen(s));
}

void arena_destroy(Arena *a) {
  ArenaBlock *b = a->head;
  while (b) {
    ArenaBlock *next = b->next;
    free(b->data);
    free(b);
    b = next;
  }
  a->head = NULL;
  a->current = NULL;
  a->total_allocated = 0;
}

#ifndef STATE_H
#define STATE_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"

/* --- Candidate Storage --- */

typedef struct {
  const char *text; /* Pointer into arena (not owned) */
  uint16_t len;     /* Cached strlen(text) */
} Candidate;

/* Chunked candidate storage. Candidates are loaded before scoring starts,
 * then remain immutable for the lifetime of the UI. */
#define CANDIDATE_CHUNK_SIZE 4096
#define MAX_CANDIDATE_CHUNKS 4096 /* up to ~16M candidates */

/* --- Fuzzy Match Result --- */

typedef struct {
  int index; /* Index into the candidate stream (use appstate_candidate). */
  int score;
} MatchEntry;

/* --- Query Buffer --- */

#define QUERY_CAP 256

typedef struct {
  char buf[QUERY_CAP];
  size_t len;
} QueryBuf;

/* --- Top-Level Application State --- */

typedef struct {
  /* Candidate Pool */
  Candidate **candidate_chunks; /* heap, length MAX_CANDIDATE_CHUNKS */
  size_t candidate_count;
  Arena candidate_arena;
  size_t scan_errors;

  /* Query */
  QueryBuf query;

  /* Match Results (main thread only after swap) */
  MatchEntry *matches;
  size_t match_count;
  size_t match_cap;

  /* Async Scorer */
  pthread_t scorer_tid;
  pthread_mutex_t scorer_mutex;
  pthread_cond_t scorer_cond;
  unsigned int query_version;  /* Incremented on every query change */
  unsigned int scored_version; /* Last version the scorer completed */
  MatchEntry *staged_matches;  /* Scorer writes; main thread swaps */
  size_t staged_match_count;
  size_t staged_match_cap;
  bool results_ready;
  bool scorer_stop;

  /* Selection / Scrolling */
  int selected_idx;
  int scroll_offset;

  /* Terminal Geometry */
  int term_rows;
  int term_cols;
  int visible_rows;

  /* Control Flags */
  bool running;
  bool dirty;
} AppState;

void appstate_init(AppState *s);
void appstate_destroy(AppState *s);
void appstate_add_candidates(AppState *s, const char **paths, size_t count);

/* Random access to an immutable candidate. */
static inline const Candidate *appstate_candidate(const AppState *s, size_t i) {
  return &s->candidate_chunks[i / CANDIDATE_CHUNK_SIZE]
                             [i % CANDIDATE_CHUNK_SIZE];
}

#endif /* STATE_H */

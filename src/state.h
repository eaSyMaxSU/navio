#ifndef STATE_H
#define STATE_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"

/* --- Candidate Storage --- */

typedef struct {
  const char *text;   /* Pointer into arena (not owned) */
  uint32_t mask_lo;   /* Lower 32 bits of 48-bit ASCII presence mask */
  uint16_t mask_hi;   /* Upper 16 bits of 48-bit ASCII presence mask */
  uint16_t len;       /* Cached strlen(text) */
} Candidate;

/* Compute a 48-bit case-insensitive ASCII character presence mask. */
uint64_t candidate_char_mask(const char *s, size_t len);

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
  Candidate **candidate_chunks; /* heap, grows up to MAX_CANDIDATE_CHUNKS */
  size_t chunk_count;
  size_t chunk_cap;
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
  int wakeup_pipe[2];                  /* Self-pipe: scorer/SIGWINCH -> main */
  _Atomic unsigned int query_version;  /* Incremented on every query change */
  unsigned int scored_version;         /* Last version the scorer completed */
  MatchEntry *staged_matches;          /* Scorer writes; main thread swaps */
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
void appstate_add_candidate_len(AppState *s, const char *text, size_t len);
void appstate_add_candidates(AppState *s, const char **paths, size_t count);
void appstate_wakeup_signal(AppState *s);
void appstate_wakeup_drain(AppState *s);

/* Random access to an immutable candidate. */
static inline const Candidate *appstate_candidate(const AppState *s, size_t i) {
  return &s->candidate_chunks[i / CANDIDATE_CHUNK_SIZE]
                             [i % CANDIDATE_CHUNK_SIZE];
}

#endif /* STATE_H */

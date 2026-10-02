#include "state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INITIAL_MATCH_CAP 4096

void appstate_init(AppState *s) {
  memset(s, 0, sizeof(*s));

  s->candidate_arena = arena_create();

  s->candidate_chunks = calloc(MAX_CANDIDATE_CHUNKS, sizeof(Candidate *));
  if (!s->candidate_chunks) {
    fprintf(stderr, "navio: out of memory (candidate chunk index)\n");
    exit(2);
  }

  s->match_cap = INITIAL_MATCH_CAP;
  s->matches = malloc(s->match_cap * sizeof(MatchEntry));
  if (!s->matches) {
    fprintf(stderr, "navio: out of memory (matches)\n");
    exit(2);
  }

  s->staged_match_cap = INITIAL_MATCH_CAP;
  s->staged_matches = malloc(s->staged_match_cap * sizeof(MatchEntry));
  if (!s->staged_matches) {
    fprintf(stderr, "navio: out of memory (staged matches)\n");
    exit(2);
  }

  pthread_mutex_init(&s->scorer_mutex, NULL);
  pthread_cond_init(&s->scorer_cond, NULL);

  s->running = true;
  s->dirty = true;
}

void appstate_destroy(AppState *s) {
  if (s->candidate_chunks) {
    for (size_t i = 0; i < MAX_CANDIDATE_CHUNKS; i++)
      free(s->candidate_chunks[i]);
    free(s->candidate_chunks);
  }
  free(s->matches);
  free(s->staged_matches);
  arena_destroy(&s->candidate_arena);
  pthread_mutex_destroy(&s->scorer_mutex);
  pthread_cond_destroy(&s->scorer_cond);
  memset(s, 0, sizeof(*s));
}

void appstate_add_candidates(AppState *s, const char **paths, size_t count) {
  for (size_t i = 0; i < count; i++) {
    size_t chunk_idx = s->candidate_count / CANDIDATE_CHUNK_SIZE;
    if (chunk_idx >= MAX_CANDIDATE_CHUNKS) {
      fprintf(stderr, "navio: candidate limit reached (%zu)\n",
              (size_t)MAX_CANDIDATE_CHUNKS * CANDIDATE_CHUNK_SIZE);
      s->scan_errors++;
      break;
    }
    if (!s->candidate_chunks[chunk_idx]) {
      s->candidate_chunks[chunk_idx] =
          malloc(CANDIDATE_CHUNK_SIZE * sizeof(Candidate));
      if (!s->candidate_chunks[chunk_idx]) {
        fprintf(stderr, "navio: out of memory (candidate chunk)\n");
        s->scan_errors++;
        break;
      }
    }

    char *dup = arena_strdup(&s->candidate_arena, paths[i]);
    if (!dup) {
      fprintf(stderr, "navio: out of memory (candidate string)\n");
      s->scan_errors++;
      continue;
    }
    size_t len = strlen(dup);
    Candidate *slot =
        &s->candidate_chunks[chunk_idx][s->candidate_count %
                                        CANDIDATE_CHUNK_SIZE];
    slot->text = dup;
    slot->len = (uint16_t)(len > UINT16_MAX ? UINT16_MAX : len);
    s->candidate_count++;
  }
}

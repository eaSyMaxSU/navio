#include "scorer.h"
#include "fuzzy.h"
#include "state.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCORER_SORT_LIMIT 4096

static int match_entry_cmp(const void *a, const void *b) {
  const MatchEntry *ma = (const MatchEntry *)a;
  const MatchEntry *mb = (const MatchEntry *)b;
  /* Safe descending comparison: avoids integer overflow. */
  int score_cmp = (mb->score > ma->score) - (mb->score < ma->score);
  if (score_cmp != 0)
    return score_cmp;
  return (ma->index > mb->index) - (ma->index < mb->index);
}

static void match_entry_swap(MatchEntry *a, MatchEntry *b) {
  MatchEntry tmp = *a;
  *a = *b;
  *b = tmp;
}

static size_t match_partition(MatchEntry *buf, size_t left, size_t right,
                              size_t pivot_idx) {
  MatchEntry pivot = buf[pivot_idx];
  match_entry_swap(&buf[pivot_idx], &buf[right]);

  size_t store = left;
  for (size_t i = left; i < right; i++) {
    if (match_entry_cmp(&buf[i], &pivot) < 0) {
      match_entry_swap(&buf[store], &buf[i]);
      store++;
    }
  }

  match_entry_swap(&buf[store], &buf[right]);
  return store;
}

static void sort_best_matches(MatchEntry *buf, size_t count) {
  if (count <= 1)
    return;

  size_t sort_count = count;
  if (sort_count > SCORER_SORT_LIMIT) {
    size_t nth = SCORER_SORT_LIMIT - 1;
    size_t left = 0;
    size_t right = count - 1;

    while (left < right) {
      size_t pivot = left + (right - left) / 2;
      size_t pos = match_partition(buf, left, right, pivot);

      if (pos == nth)
        break;
      if (nth < pos) {
        if (pos == 0)
          break;
        right = pos - 1;
      } else {
        left = pos + 1;
      }
    }

    sort_count = SCORER_SORT_LIMIT;
  }

  qsort(buf, sort_count, sizeof(MatchEntry), match_entry_cmp);
}

static bool reserve_match_buffer(MatchEntry **buf, size_t *cap, size_t needed) {
  if (needed <= *cap)
    return true;

  size_t new_cap = *cap ? *cap : 4096;
  while (new_cap < needed) {
    if (new_cap > ((size_t)-1) / 2) {
      new_cap = needed;
      break;
    }
    new_cap *= 2;
  }

  if (new_cap > ((size_t)-1) / sizeof(MatchEntry))
    return false;

  MatchEntry *tmp = realloc(*buf, new_cap * sizeof(MatchEntry));
  if (!tmp)
    return false;

  *buf = tmp;
  *cap = new_cap;
  return true;
}

void scorer_signal_locked(AppState *state) {
  state->query_version++;
  pthread_cond_signal(&state->scorer_cond);
}

void scorer_kick(AppState *state) {
  pthread_mutex_lock(&state->scorer_mutex);
  scorer_signal_locked(state);
  pthread_mutex_unlock(&state->scorer_mutex);
}

void *scorer_thread_fn(void *arg) {
  AppState *state = (AppState *)arg;
  FuzzyContext ctx = fuzzy_ctx_create();

  /* Thread-local state for incremental filtering. */
  char prev_query[QUERY_CAP] = {0};
  size_t prev_qlen = 0;
  MatchEntry *prev_matches = NULL;
  size_t prev_match_count = 0;
  size_t prev_match_cap = 0;
  MatchEntry *work_matches = NULL;
  size_t work_match_count = 0;
  size_t work_match_cap = 0;

  for (;;) {
    pthread_mutex_lock(&state->scorer_mutex);
    while (!state->scorer_stop &&
           state->query_version == state->scored_version) {
      pthread_cond_wait(&state->scorer_cond, &state->scorer_mutex);
    }
    if (state->scorer_stop) {
      pthread_mutex_unlock(&state->scorer_mutex);
      break;
    }

    /* Snapshot the current query under scorer_mutex. */
    unsigned int target_version = state->query_version;
    char query[QUERY_CAP];
    size_t qlen = state->query.len;
    memcpy(query, state->query.buf, qlen);
    pthread_mutex_unlock(&state->scorer_mutex);

    size_t total = state->candidate_count;

    work_match_count = 0;

    bool oom = false;

    if (qlen == 0) {
      if (!reserve_match_buffer(&work_matches, &work_match_cap, total)) {
        fprintf(stderr, "navio: out of memory (match buffer)\n");
        oom = true;
      }
      for (size_t i = 0; i < total && !oom; i++) {
        work_matches[work_match_count].index = (int)i;
        work_matches[work_match_count].score = 0;
        work_match_count++;
      }
    } else {
      bool incremental =
          (prev_qlen > 0 && qlen == prev_qlen + 1 && prev_match_count > 0 &&
           memcmp(query, prev_query, prev_qlen) == 0);

      size_t search_count = incremental ? prev_match_count : total;
      bool stale = false;
      for (size_t i = 0; i < search_count && !stale && !oom; i++) {
        if ((i & 0xFF) == 0) {
          pthread_mutex_lock(&state->scorer_mutex);
          if (state->query_version != target_version)
            stale = true;
          pthread_mutex_unlock(&state->scorer_mutex);
          if (stale)
            break;
        }

        int cand_idx = incremental ? prev_matches[i].index : (int)i;
        const Candidate *c = appstate_candidate(state, (size_t)cand_idx);
        const char *text = c->text;
        uint16_t clen = c->len;

        int s = fuzzy_score_ctx(&ctx, query, qlen, text, clen);
        if (s >= 0) {
          if (work_match_count >= work_match_cap &&
              !reserve_match_buffer(&work_matches, &work_match_cap,
                                    work_match_count + 1)) {
            fprintf(stderr, "navio: out of memory (match buffer)\n");
            oom = true;
            break;
          }
          work_matches[work_match_count].index = cand_idx;
          work_matches[work_match_count].score = s;
          work_match_count++;
        }
      }

      if (stale)
        continue;

      sort_best_matches(work_matches, work_match_count);
    }

    /* Publish only if our target_version is still current. */
    pthread_mutex_lock(&state->scorer_mutex);
    if (state->query_version == target_version) {
      if (oom) {
        state->scored_version = target_version;
        pthread_mutex_unlock(&state->scorer_mutex);
        continue;
      }

      if (reserve_match_buffer(&state->staged_matches, &state->staged_match_cap,
                               work_match_count)) {
        if (work_match_count > 0)
          memcpy(state->staged_matches, work_matches,
                 work_match_count * sizeof(MatchEntry));
        state->staged_match_count = work_match_count;
        state->results_ready = true;
      } else {
        fprintf(stderr, "navio: out of memory (staged matches)\n");
        state->staged_match_count = 0;
        state->results_ready = false;
      }

      if (reserve_match_buffer(&prev_matches, &prev_match_cap,
                               work_match_count)) {
        if (work_match_count > 0)
          memcpy(prev_matches, work_matches,
                 work_match_count * sizeof(MatchEntry));
        prev_match_count = work_match_count;
        memcpy(prev_query, query, qlen);
        prev_qlen = qlen;
      } else {
        prev_match_count = 0;
        prev_qlen = 0;
      }

      state->scored_version = target_version;
    }
    pthread_mutex_unlock(&state->scorer_mutex);
  }

  free(prev_matches);
  free(work_matches);
  fuzzy_ctx_destroy(&ctx);
  return NULL;
}

void scorer_consume_results(AppState *state) {
  pthread_mutex_lock(&state->scorer_mutex);
  if (!state->results_ready) {
    pthread_mutex_unlock(&state->scorer_mutex);
    return;
  }

  MatchEntry *tmp = state->matches;
  size_t tmp_cap = state->match_cap;

  state->matches = state->staged_matches;
  state->match_count = state->staged_match_count;
  state->match_cap = state->staged_match_cap;

  state->staged_matches = tmp;
  state->staged_match_count = 0;
  state->staged_match_cap = tmp_cap;

  state->selected_idx = 0;
  state->scroll_offset = 0;

  state->results_ready = false;
  pthread_mutex_unlock(&state->scorer_mutex);

  state->dirty = true;
}

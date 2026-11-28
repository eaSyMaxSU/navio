#include "scorer.h"
#include "fuzzy.h"
#include "state.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCORER_SORT_LIMIT 4096
#define SCORER_HIST_MAX 4096

static inline bool match_better(MatchEntry a, MatchEntry b) {
  return a.score != b.score ? a.score > b.score : a.index < b.index;
}

static inline void match_entry_swap(MatchEntry *a, MatchEntry *b) {
  MatchEntry tmp = *a;
  *a = *b;
  *b = tmp;
}

/* Median-of-three pivot selection placed at buf[mid]. */
static inline MatchEntry median3_pivot(MatchEntry *buf, size_t lo, size_t hi) {
  size_t mid = lo + (hi - lo) / 2;
  if (match_better(buf[mid], buf[lo]))
    match_entry_swap(&buf[lo], &buf[mid]);
  if (match_better(buf[hi], buf[lo]))
    match_entry_swap(&buf[lo], &buf[hi]);
  if (match_better(buf[hi], buf[mid]))
    match_entry_swap(&buf[mid], &buf[hi]);
  return buf[mid];
}

static void match_insertion_sort(MatchEntry *buf, size_t n) {
  for (size_t i = 1; i < n; i++) {
    MatchEntry key = buf[i];
    size_t j = i;
    while (j > 0 && match_better(key, buf[j - 1])) {
      buf[j] = buf[j - 1];
      j--;
    }
    buf[j] = key;
  }
}

static void match_sift_down(MatchEntry *buf, size_t start, size_t end) {
  size_t root = start;
  for (;;) {
    size_t child = 2 * root + 1;
    if (child >= end)
      break;
    if (child + 1 < end && match_better(buf[child], buf[child + 1]))
      child++;
    if (match_better(buf[root], buf[child])) {
      match_entry_swap(&buf[root], &buf[child]);
      root = child;
    } else {
      break;
    }
  }
}

static void match_heapsort(MatchEntry *buf, size_t n) {
  if (n <= 1)
    return;
  for (size_t i = n / 2; i > 0; i--)
    match_sift_down(buf, i - 1, n);
  for (size_t end = n - 1; end > 0; end--) {
    match_entry_swap(&buf[0], &buf[end]);
    match_sift_down(buf, 0, end);
  }
}

static void match_introsort_rec(MatchEntry *buf, size_t n, int depth_limit) {
  while (n > 16) {
    if (depth_limit == 0) {
      match_heapsort(buf, n);
      return;
    }
    depth_limit--;

    MatchEntry pivot = median3_pivot(buf, 0, n - 1);
    size_t i = 0;
    size_t j = n - 1;
    for (;;) {
      while (match_better(buf[i], pivot))
        i++;
      while (match_better(pivot, buf[j]))
        j--;
      if (i >= j)
        break;
      match_entry_swap(&buf[i], &buf[j]);
      i++;
      j--;
    }

    size_t left_n = j + 1;
    size_t right_n = n - left_n;
    if (left_n < right_n) {
      match_introsort_rec(buf, left_n, depth_limit);
      buf += left_n;
      n = right_n;
    } else {
      match_introsort_rec(buf + left_n, right_n, depth_limit);
      n = left_n;
    }
  }
  match_insertion_sort(buf, n);
}

static void match_introsort(MatchEntry *buf, size_t n) {
  if (n <= 1)
    return;
  int depth_limit = 0;
  for (size_t k = n; k > 1; k >>= 1)
    depth_limit += 2;
  match_introsort_rec(buf, n, depth_limit);
}

/* Partition buf[0..n) so that the best `k` elements sit in buf[0..k). */
static void match_quickselect(MatchEntry *buf, size_t n, size_t k) {
  if (k == 0 || k >= n)
    return;
  size_t lo = 0;
  size_t hi = n - 1;
  while (lo < hi) {
    if (hi - lo <= 16) {
      match_insertion_sort(buf + lo, hi - lo + 1);
      return;
    }
    MatchEntry pivot = median3_pivot(buf, lo, hi);
    size_t i = lo;
    size_t j = hi;
    for (;;) {
      while (match_better(buf[i], pivot))
        i++;
      while (match_better(pivot, buf[j]))
        j--;
      if (i >= j)
        break;
      match_entry_swap(&buf[i], &buf[j]);
      i++;
      j--;
    }
    if (k <= j + 1)
      hi = j;
    else
      lo = j + 1;
  }
}

static void sort_best_matches(MatchEntry *buf, size_t count, int max_score) {
  if (count <= 1)
    return;

  if (count <= SCORER_SORT_LIMIT) {
    match_introsort(buf, count);
    return;
  }

  /* O(N) score-histogram threshold pass for typical bounded fuzzy scores. */
  if (max_score >= 0 && max_score < SCORER_HIST_MAX) {
    uint32_t hist[SCORER_HIST_MAX];
    memset(hist, 0, (size_t)(max_score + 1) * sizeof(uint32_t));
    for (size_t i = 0; i < count; i++) {
      int sc = buf[i].score;
      if (sc >= 0 && sc <= max_score)
        hist[sc]++;
    }

    size_t acc = 0;
    int thresh = 0;
    for (int s = max_score; s >= 0; s--) {
      acc += hist[s];
      if (acc >= SCORER_SORT_LIMIT) {
        thresh = s;
        break;
      }
    }

    /* 3-way partition preserving all elements:
     *   [0..lt):      score > thresh
     *   [lt..gt):     score == thresh
     *   [gt..count):  score < thresh */
    size_t lt = 0;
    size_t i = 0;
    size_t gt = count;
    while (i < gt) {
      int sc = buf[i].score;
      if (sc > thresh) {
        match_entry_swap(&buf[lt], &buf[i]);
        lt++;
        i++;
      } else if (sc < thresh) {
        gt--;
        match_entry_swap(&buf[i], &buf[gt]);
      } else {
        i++;
      }
    }

    size_t need_from_eq = SCORER_SORT_LIMIT - lt;
    size_t eq_len = gt - lt;
    if (eq_len > need_from_eq)
      match_quickselect(buf + lt, eq_len, need_from_eq);

    match_introsort(buf, lt);
    match_introsort(buf + lt, need_from_eq);
    return;
  }

  match_quickselect(buf, count, SCORER_SORT_LIMIT);
  match_introsort(buf, SCORER_SORT_LIMIT);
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

static bool reserve_index_buffer(int **buf, size_t *cap, size_t needed) {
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

  if (new_cap > ((size_t)-1) / sizeof(int))
    return false;

  int *tmp = realloc(*buf, new_cap * sizeof(int));
  if (!tmp)
    return false;

  *buf = tmp;
  *cap = new_cap;
  return true;
}

void scorer_signal_locked(AppState *state) {
  atomic_fetch_add_explicit(&state->query_version, 1, memory_order_release);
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
  int *prev_indices = NULL;
  size_t prev_match_count = 0;
  size_t prev_match_cap = 0;
  MatchEntry *work_matches = NULL;
  size_t work_match_count = 0;
  size_t work_match_cap = 0;

  for (;;) {
    pthread_mutex_lock(&state->scorer_mutex);
    while (!state->scorer_stop &&
           atomic_load_explicit(&state->query_version, memory_order_relaxed) ==
               state->scored_version) {
      pthread_cond_wait(&state->scorer_cond, &state->scorer_mutex);
    }
    if (state->scorer_stop) {
      pthread_mutex_unlock(&state->scorer_mutex);
      break;
    }

    /* Snapshot the current query under scorer_mutex. */
    unsigned int target_version =
        atomic_load_explicit(&state->query_version, memory_order_relaxed);
    char query[QUERY_CAP];
    size_t qlen = state->query.len;
    memcpy(query, state->query.buf, qlen);
    pthread_mutex_unlock(&state->scorer_mutex);

    size_t total = state->candidate_count;
    work_match_count = 0;
    bool oom = false;
    bool stale = false;

    if (qlen == 0) {
      if (!reserve_match_buffer(&work_matches, &work_match_cap, total)) {
        fprintf(stderr, "navio: out of memory (match buffer)\n");
        oom = true;
      }
      for (size_t i = 0; i < total && !oom; i++) {
        work_matches[i].index = (int)i;
        work_matches[i].score = 0;
      }
      if (!oom)
        work_match_count = total;
    } else {
      bool is_prefix_ext = (prev_qlen > 0 && qlen >= prev_qlen &&
                            memcmp(query, prev_query, prev_qlen) == 0);

      if (is_prefix_ext && prev_match_count == 0) {
        /* Extending a zero-match query always produces zero matches. */
        work_match_count = 0;
      } else {
        FuzzyQuery fq;
        fuzzy_query_init(&fq, query, qlen);
        uint64_t qmask = candidate_char_mask(query, qlen);
        uint32_t qmask_lo = (uint32_t)qmask;
        uint16_t qmask_hi = (uint16_t)(qmask >> 32);

        int max_score = 0;

        if (is_prefix_ext) {
          for (size_t i = 0; i < prev_match_count; i++) {
            if ((i & 0xFF) == 0 &&
                atomic_load_explicit(&state->query_version,
                                     memory_order_relaxed) != target_version) {
              stale = true;
              break;
            }

            int cand_idx = prev_indices[i];
            const Candidate *c = appstate_candidate(state, (size_t)cand_idx);
            if ((c->mask_lo & qmask_lo) != qmask_lo ||
                (c->mask_hi & qmask_hi) != qmask_hi)
              continue;

            int s = fuzzy_score_prepared(&ctx, &fq, c->text, c->len);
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
              if (s > max_score)
                max_score = s;
            }
          }
        } else {
          /* Full scan: walk candidate chunks sequentially for cache locality. */
          size_t cand_base = 0;
          for (size_t ci = 0; ci < state->chunk_count && !stale && !oom; ci++) {
            const Candidate *chunk = state->candidate_chunks[ci];
            size_t rem = total - cand_base;
            size_t chunk_len =
                rem < CANDIDATE_CHUNK_SIZE ? rem : CANDIDATE_CHUNK_SIZE;

            for (size_t j = 0; j < chunk_len; j++) {
              if ((j & 0xFF) == 0 &&
                  atomic_load_explicit(&state->query_version,
                                       memory_order_relaxed) !=
                      target_version) {
                stale = true;
                break;
              }

              const Candidate *c = &chunk[j];
              if ((c->mask_lo & qmask_lo) != qmask_lo ||
                  (c->mask_hi & qmask_hi) != qmask_hi)
                continue;

              int s = fuzzy_score_prepared(&ctx, &fq, c->text, c->len);
              if (s >= 0) {
                if (work_match_count >= work_match_cap &&
                    !reserve_match_buffer(&work_matches, &work_match_cap,
                                          work_match_count + 1)) {
                  fprintf(stderr, "navio: out of memory (match buffer)\n");
                  oom = true;
                  break;
                }
                work_matches[work_match_count].index = (int)(cand_base + j);
                work_matches[work_match_count].score = s;
                work_match_count++;
                if (s > max_score)
                  max_score = s;
              }
            }
            cand_base += chunk_len;
          }
        }

        if (stale)
          continue;

        if (!oom) {
          /* Save matching indices outside scorer_mutex before sorting/swapping. */
          if (reserve_index_buffer(&prev_indices, &prev_match_cap,
                                   work_match_count)) {
            for (size_t i = 0; i < work_match_count; i++)
              prev_indices[i] = work_matches[i].index;
            prev_match_count = work_match_count;
            memcpy(prev_query, query, qlen);
            prev_qlen = qlen;
          } else {
            prev_match_count = 0;
            prev_qlen = 0;
          }

          sort_best_matches(work_matches, work_match_count, max_score);
        }
      }
    }

    if (qlen == 0 && !oom) {
      prev_match_count = 0;
      prev_qlen = 0;
    }

    /* Publish via O(1) pointer swap if our target_version is still current. */
    bool published = false;
    pthread_mutex_lock(&state->scorer_mutex);
    if (atomic_load_explicit(&state->query_version, memory_order_relaxed) ==
        target_version) {
      if (oom) {
        state->scored_version = target_version;
      } else {
        MatchEntry *old_staged = state->staged_matches;
        size_t old_staged_cap = state->staged_match_cap;

        state->staged_matches = work_matches;
        state->staged_match_count = work_match_count;
        state->staged_match_cap = work_match_cap;

        work_matches = old_staged;
        work_match_cap = old_staged_cap;

        state->results_ready = true;
        state->scored_version = target_version;
        published = true;
      }
    }
    pthread_mutex_unlock(&state->scorer_mutex);

    if (published)
      appstate_wakeup_signal(state);
  }

  free(prev_indices);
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

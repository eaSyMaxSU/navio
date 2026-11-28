#include "../src/scorer.h"
#include "../src/state.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Set the query and bump query_version; returns the new query_version. */
static unsigned int set_query(AppState *s, const char *q) {
  pthread_mutex_lock(&s->scorer_mutex);
  size_t qlen = strlen(q);
  if (qlen > QUERY_CAP - 1)
    qlen = QUERY_CAP - 1;
  memcpy(s->query.buf, q, qlen);
  s->query.buf[qlen] = '\0';
  s->query.len = qlen;
  s->query_version++;
  unsigned int v = s->query_version;
  pthread_cond_signal(&s->scorer_cond);
  pthread_mutex_unlock(&s->scorer_mutex);
  return v;
}

/* Wait until the scorer has processed at least `min_version`. Times out
 * after ~5s. */
static void wait_until_scored(AppState *s, unsigned int min_version) {
  for (int tries = 0; tries < 5000; tries++) {
    pthread_mutex_lock(&s->scorer_mutex);
    unsigned int sv = s->scored_version;
    pthread_mutex_unlock(&s->scorer_mutex);
    if (sv >= min_version)
      return;
    usleep(1000);
  }
  assert(0 && "scorer did not progress");
}

static void stop_scorer(AppState *s, pthread_t tid) {
  pthread_mutex_lock(&s->scorer_mutex);
  s->scorer_stop = true;
  pthread_cond_signal(&s->scorer_cond);
  pthread_mutex_unlock(&s->scorer_mutex);
  pthread_join(tid, NULL);
}

/* Find the position of cand_idx within state.matches[0..match_count). */
static int find_in_matches(AppState *s, int cand_idx) {
  for (size_t i = 0; i < s->match_count; i++) {
    if (s->matches[i].index == cand_idx)
      return (int)i;
  }
  return -1;
}

static void test_empty_query_returns_all(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"main.c", "helper.c", "xyz.h"};
  appstate_add_candidates(&s, paths, 3);

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int v = set_query(&s, "");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  assert(s.match_count == 3);

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_empty_query_returns_all\n");
}

static void test_query_filters_and_ranks(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"helper.c", "main.c", "xyz.h"};
  appstate_add_candidates(&s, paths, 3);

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int v = set_query(&s, "main");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);

  assert(s.match_count >= 1);
  /* main.c (index 1) should rank first. */
  assert(s.matches[0].index == 1);

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_query_filters_and_ranks\n");
}

static void test_no_match_yields_empty(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"alpha.v", "beta.v"};
  appstate_add_candidates(&s, paths, 2);

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int v = set_query(&s, "ZZZ");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  assert(s.match_count == 0);

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_no_match_yields_empty\n");
}

static void test_equal_scores_keep_candidate_order(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"same.c", "same.c", "same.c"};
  appstate_add_candidates(&s, paths, 3);

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int v = set_query(&s, "same");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);

  assert(s.match_count == 3);
  assert(s.matches[0].index == 0);
  assert(s.matches[1].index == 1);
  assert(s.matches[2].index == 2);

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_equal_scores_keep_candidate_order\n");
}

static void test_large_equal_scores_keep_top_window_ordered(void) {
  AppState s;
  appstate_init(&s);

  for (int i = 0; i < 5000; i++) {
    const char *paths[] = {"same.c"};
    appstate_add_candidates(&s, paths, 1);
  }

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int v = set_query(&s, "same");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);

  assert(s.match_count == 5000);
  for (int i = 0; i < 32; i++)
    assert(s.matches[i].index == i);

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_large_equal_scores_keep_top_window_ordered\n");
}

/* Incremental filtering: typing an extra char narrows the prior set. */
static void test_incremental_narrowing(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"alpha.v", "beta.v", "gamma.v", "delta.v"};
  appstate_add_candidates(&s, paths, 4);

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int v = set_query(&s, "a");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  size_t prev = s.match_count;
  assert(prev >= 1);

  v = set_query(&s, "al");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  /* Narrowing must produce no more matches than before. */
  assert(s.match_count <= prev);
  assert(find_in_matches(&s, 0) >= 0); /* alpha.v still matches */

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_incremental_narrowing\n");
}

/* Old results must not overwrite newer ones: rapid query churn shouldn't
 * leave the staged_matches in a stale state by the time we consume. */
static void test_query_churn(void) {
  AppState s;
  appstate_init(&s);

  /* Lots of candidates so scoring isn't instantaneous. */
  for (int i = 0; i < 5000; i++) {
    char buf[64];
    snprintf(buf, sizeof(buf), "fixture_%05d.c", i);
    const char *paths[] = {buf};
    appstate_add_candidates(&s, paths, 1);
  }

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int last = 0;
  for (int k = 0; k < 20; k++) {
    char q[16];
    snprintf(q, sizeof(q), "fixture_%d", k);
    last = set_query(&s, q);
  }

  wait_until_scored(&s, last);
  scorer_consume_results(&s);

  /* After the churn, results must correspond to the last query.
   * It scored "fixture_19" — every candidate "fixture_NNNNN" with a '1'
   * then '9' in order should match (most candidates). */
  assert(s.match_count > 0);

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_query_churn\n");
}

static void test_incremental_multi_char_and_zero_match(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"alpha_beta.c", "alpha_gamma.c", "delta.c"};
  appstate_add_candidates(&s, paths, 3);

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int v = set_query(&s, "a");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  assert(s.match_count == 3);

  /* Jump +3 chars at once while staying a prefix extension. */
  v = set_query(&s, "alph");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  assert(s.match_count == 2);

  /* Transition to zero matches, then extend further. */
  v = set_query(&s, "alphz");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  assert(s.match_count == 0);

  v = set_query(&s, "alphzz");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  assert(s.match_count == 0);

  /* Backspacing back to a matching query recovers results. */
  v = set_query(&s, "alph");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);
  assert(s.match_count == 2);

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_incremental_multi_char_and_zero_match\n");
}

static void test_large_varied_scores_ranking(void) {
  AppState s;
  appstate_init(&s);

  for (int i = 0; i < 6000; i++) {
    const char *p = (i % 100 == 0) ? "main.c"
                    : (i % 10 == 0) ? "src/main.c"
                                    : "xxmxxaxxixxn.c";
    appstate_add_candidates(&s, &p, 1);
  }

  pthread_t tid;
  assert(pthread_create(&tid, NULL, scorer_thread_fn, &s) == 0);

  unsigned int v = set_query(&s, "main");
  wait_until_scored(&s, v);
  scorer_consume_results(&s);

  assert(s.match_count == 6000);
  /* Top 4096 must be strictly ordered by descending score, ascending index. */
  for (size_t i = 1; i < 4096; i++) {
    assert(s.matches[i - 1].score > s.matches[i].score ||
           (s.matches[i - 1].score == s.matches[i].score &&
            s.matches[i - 1].index < s.matches[i].index));
  }
  /* First 60 matches must be the exact "main.c" entries at 0, 100, 200... */
  for (int k = 0; k < 60; k++)
    assert(s.matches[k].index == k * 100);

  stop_scorer(&s, tid);
  appstate_destroy(&s);
  printf("  PASS: test_large_varied_scores_ranking\n");
}

int main(void) {
  printf("=== Scorer Tests ===\n");
  test_empty_query_returns_all();
  test_query_filters_and_ranks();
  test_no_match_yields_empty();
  test_equal_scores_keep_candidate_order();
  test_large_equal_scores_keep_top_window_ordered();
  test_incremental_narrowing();
  test_query_churn();
  test_incremental_multi_char_and_zero_match();
  test_large_varied_scores_ranking();
  printf("All scorer tests passed.\n");
  return 0;
}

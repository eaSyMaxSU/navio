#include "../src/state.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_init_defaults(void) {
  AppState s;
  appstate_init(&s);

  assert(s.candidate_count == 0);
  assert(s.candidate_chunks != NULL);
  assert(s.match_count == 0);
  assert(s.match_cap > 0);
  assert(s.matches != NULL);
  assert(s.running == true);
  assert(s.dirty == true);
  assert(s.query.len == 0);
  assert(s.selected_idx == 0);
  assert(s.scroll_offset == 0);
  assert(s.scan_errors == 0);
  assert(s.query_version == 0);
  assert(s.scored_version == 0);
  assert(s.results_ready == false);
  assert(s.scorer_stop == false);

  appstate_destroy(&s);

  /* After destroy, the index pointer is cleared. */
  assert(s.candidate_chunks == NULL);

  printf("  PASS: test_init_defaults\n");
}

static void test_add_single_candidate(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"src/main.c"};
  appstate_add_candidates(&s, paths, 1);

  assert(s.candidate_count == 1);
  const Candidate *c = appstate_candidate(&s, 0);
  assert(strcmp(c->text, "src/main.c") == 0);
  assert(c->len == 10);

  appstate_destroy(&s);
  printf("  PASS: test_add_single_candidate\n");
}

static void test_add_batch_candidates(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"file_a.v", "file_b.sv", "file_c.c", "file_d.py"};
  appstate_add_candidates(&s, paths, 4);

  assert(s.candidate_count == 4);
  assert(strcmp(appstate_candidate(&s, 0)->text, "file_a.v") == 0);
  assert(strcmp(appstate_candidate(&s, 1)->text, "file_b.sv") == 0);
  assert(strcmp(appstate_candidate(&s, 2)->text, "file_c.c") == 0);
  assert(strcmp(appstate_candidate(&s, 3)->text, "file_d.py") == 0);

  assert(appstate_candidate(&s, 0)->len == 8);
  assert(appstate_candidate(&s, 1)->len == 9);
  assert(appstate_candidate(&s, 2)->len == 8);
  assert(appstate_candidate(&s, 3)->len == 9);

  appstate_destroy(&s);
  printf("  PASS: test_add_batch_candidates\n");
}

/* Crossing the chunk boundary exercises the chunk-allocation path and
 * verifies that lock-free index computation lands in the right chunk. */
static void test_grow_across_chunk_boundary(void) {
  AppState s;
  appstate_init(&s);

  size_t total = CANDIDATE_CHUNK_SIZE + 100;

  for (size_t i = 0; i < total; i++) {
    char buf[64];
    snprintf(buf, sizeof(buf), "path/to/file_%05zu.v", i);
    const char *paths[] = {buf};
    appstate_add_candidates(&s, paths, 1);
  }

  assert(s.candidate_count == total);

  /* Boundaries: 0, last-of-first-chunk, first-of-second-chunk, last */
  char expected[64];
  snprintf(expected, sizeof(expected), "path/to/file_%05d.v", 0);
  assert(strcmp(appstate_candidate(&s, 0)->text, expected) == 0);

  snprintf(expected, sizeof(expected), "path/to/file_%05d.v",
           CANDIDATE_CHUNK_SIZE - 1);
  assert(strcmp(appstate_candidate(&s, CANDIDATE_CHUNK_SIZE - 1)->text,
                expected) == 0);

  snprintf(expected, sizeof(expected), "path/to/file_%05d.v",
           CANDIDATE_CHUNK_SIZE);
  assert(strcmp(appstate_candidate(&s, CANDIDATE_CHUNK_SIZE)->text,
                expected) == 0);

  snprintf(expected, sizeof(expected), "path/to/file_%05zu.v", total - 1);
  assert(strcmp(appstate_candidate(&s, total - 1)->text, expected) == 0);

  appstate_destroy(&s);
  printf("  PASS: test_grow_across_chunk_boundary\n");
}

static void test_destroy_cleans_up(void) {
  AppState s;
  appstate_init(&s);

  const char *paths[] = {"a.v", "b.v", "c.v"};
  appstate_add_candidates(&s, paths, 3);

  appstate_destroy(&s);

  assert(s.candidate_chunks == NULL);
  assert(s.matches == NULL);
  assert(s.candidate_count == 0);
  assert(s.match_count == 0);

  printf("  PASS: test_destroy_cleans_up\n");
}

static void test_multiple_batches(void) {
  AppState s;
  appstate_init(&s);

  const char *batch1[] = {"alpha.v", "beta.v"};
  const char *batch2[] = {"gamma.v", "delta.v", "epsilon.v"};
  appstate_add_candidates(&s, batch1, 2);
  appstate_add_candidates(&s, batch2, 3);

  assert(s.candidate_count == 5);
  assert(strcmp(appstate_candidate(&s, 0)->text, "alpha.v") == 0);
  assert(strcmp(appstate_candidate(&s, 4)->text, "epsilon.v") == 0);

  appstate_destroy(&s);
  printf("  PASS: test_multiple_batches\n");
}

static void test_very_long_path_truncated_len_field(void) {
  AppState s;
  appstate_init(&s);

  /* Build a path longer than UINT16_MAX so the len field clamps. */
  size_t big = 70000;
  char *big_path = malloc(big + 1);
  assert(big_path != NULL);
  memset(big_path, 'a', big);
  big_path[big] = '\0';

  const char *paths[] = {big_path};
  appstate_add_candidates(&s, paths, 1);
  assert(s.candidate_count == 1);
  assert(appstate_candidate(&s, 0)->len == UINT16_MAX);

  free(big_path);
  appstate_destroy(&s);
  printf("  PASS: test_very_long_path_truncated_len_field\n");
}

int main(void) {
  printf("=== State Tests ===\n");
  test_init_defaults();
  test_add_single_candidate();
  test_add_batch_candidates();
  test_grow_across_chunk_boundary();
  test_destroy_cleans_up();
  test_multiple_batches();
  test_very_long_path_truncated_len_field();
  printf("All state tests passed.\n");
  return 0;
}

#include "../src/fuzzy.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static FuzzyContext ctx;

static int score(const char *query, const char *candidate) {
  return fuzzy_score_ctx(&ctx, query, strlen(query), candidate,
                         strlen(candidate));
}

static int positions(const char *query, const char *candidate, size_t *out,
                     size_t cap) {
  return fuzzy_match_positions(&ctx, query, strlen(query), candidate,
                               strlen(candidate), out, cap);
}

static int positions_greedy(const char *query, const char *candidate,
                            size_t *out, size_t cap) {
  return fuzzy_match_positions_greedy(query, strlen(query), candidate,
                                      strlen(candidate), out, cap);
}

static void test_exact_match_scores_highest(void) {
  int s1 = score("main.c", "main.c");
  int s2 = score("main.c", "src/main.c");

  assert(s1 > 0);
  assert(s1 > s2);
  assert(s2 > 0);
  printf("  PASS: test_exact_match_scores_highest (exact=%d, prefix=%d)\n", s1,
         s2);
}

static void test_no_match_returns_negative(void) {
  assert(score("xyz", "main.c") == -1);
  assert(score("zzz", "abcdef") == -1);
  printf("  PASS: test_no_match_returns_negative\n");
}

static void test_empty_query_matches_all(void) {
  assert(score("", "anything.v") == 0);
  assert(score("", "") == 0);
  printf("  PASS: test_empty_query_matches_all\n");
}

static void test_case_insensitive(void) {
  assert(score("main", "Main.c") > 0);
  assert(score("MAIN", "main.c") > 0);
  printf("  PASS: test_case_insensitive\n");
}

static void test_boundary_bonus(void) {
  int s1 = score("mc", "main.c");
  int s2 = score("mc", "mmmmmc");

  assert(s1 > 0);
  assert(s2 > 0);
  assert(s1 > s2);
  printf("  PASS: test_boundary_bonus\n");
}

static void test_partial_ordering(void) {
  int s1 = score("top", "top_module.v");
  int s2 = score("top", "src/rtl/topology_checker.v");

  assert(s1 > 0);
  assert(s2 > 0);
  assert(s1 > s2);
  printf("  PASS: test_partial_ordering\n");
}

static void test_consecutive_bonus(void) {
  int s1 = score("abc", "abcdef");
  int s2 = score("abc", "axbxcxdx");

  assert(s1 > 0);
  assert(s2 > 0);
  assert(s1 > s2);
  printf("  PASS: test_consecutive_bonus\n");
}

static void test_camelcase_bonus(void) {
  int s1 = score("tc", "TopController");
  int s2 = score("tc", "ttttttc");

  assert(s1 > 0);
  assert(s2 > 0);
  assert(s1 > s2);
  printf("  PASS: test_camelcase_bonus\n");
}

static void test_long_candidate(void) {
  char long_path[2048];
  memset(long_path, 'a', 2000);
  long_path[2000] = '\0';
  long_path[500] = 'x';
  long_path[1000] = 'y';
  long_path[1500] = 'z';

  int s = score("xyz", long_path);
  assert(s > 0);
  printf("  PASS: test_long_candidate\n");
}

static void test_query_longer_than_candidate(void) {
  assert(score("longquery", "abc") == -1);
  printf("  PASS: test_query_longer_than_candidate\n");
}

static void test_single_char_query(void) {
  assert(score("m", "main.c") > 0);
  assert(score("z", "main.c") == -1);
  printf("  PASS: test_single_char_query\n");
}

static void test_match_positions_basic(void) {
  size_t pos[256];
  int count = positions("mc", "main.c", pos, 256);
  assert(count == 2);
  assert(pos[0] == 0); /* 'm' at index 0 */
  assert(pos[1] == 5); /* 'c' at index 5 */
  printf("  PASS: test_match_positions_basic\n");
}

static void test_match_positions_empty_and_no_match(void) {
  size_t pos[256];
  assert(positions("", "anything", pos, 256) == 0);
  assert(positions("xyz", "abc", pos, 256) == 0);
  printf("  PASS: test_match_positions_empty_and_no_match\n");
}

/* B2: positions must reflect the DP's chosen alignment, not a left-greedy
 * walk. In "Xab_ab" the leftmost match "ab" is at indices 1,2 (no
 * boundary, no first-char bonus). After the '_' boundary, "ab" lives at
 * indices 4,5 — the DP's preferred alignment because the 'a' earns the
 * boundary bonus. Greedy would have returned [1,2]. */
static void test_match_positions_prefer_boundary(void) {
  size_t pos[256];
  int count = positions("ab", "Xab_ab", pos, 256);
  assert(count == 2);
  assert(pos[0] == 4);
  assert(pos[1] == 5);
  printf("  PASS: test_match_positions_prefer_boundary\n");
}

/* Consecutive trailing match beats scattered leading match.
 * Greedy returns [0,3,6]; DP traces through the '/' boundary to [10,11,12]. */
static void test_match_positions_prefer_consecutive(void) {
  size_t pos[256];
  int count = positions("abc", "axxbxxcxx/abc", pos, 256);
  assert(count == 3);
  assert(pos[0] == 10);
  assert(pos[1] == 11);
  assert(pos[2] == 12);
  printf("  PASS: test_match_positions_prefer_consecutive\n");
}

/* Positions must always be in strictly ascending order. */
static void test_match_positions_sorted(void) {
  size_t pos[256];
  int count = positions("mxy", "amxyxy", pos, 256);
  assert(count == 3);
  for (int i = 1; i < count; i++)
    assert(pos[i] > pos[(i)-1]);
  printf("  PASS: test_match_positions_sorted\n");
}

/* Case-insensitive position recovery. */
static void test_match_positions_case_insensitive(void) {
  size_t pos[256];
  int count = positions("mC", "Main.c", pos, 256);
  assert(count == 2);
  assert(pos[0] == 0);
  assert(pos[1] == 5);
  printf("  PASS: test_match_positions_case_insensitive\n");
}

static void test_greedy_positions_basic(void) {
  size_t pos[256];
  int count = positions_greedy("abc", "a_b_c", pos, 256);
  assert(count == 3);
  assert(pos[0] == 0);
  assert(pos[1] == 2);
  assert(pos[2] == 4);

  count = positions_greedy("az", "a_b_c", pos, 256);
  assert(count == 0);
  printf("  PASS: test_greedy_positions_basic\n");
}

int main(void) {
  printf("=== Fuzzy Tests ===\n");
  ctx = fuzzy_ctx_create();

  test_exact_match_scores_highest();
  test_no_match_returns_negative();
  test_empty_query_matches_all();
  test_case_insensitive();
  test_boundary_bonus();
  test_partial_ordering();
  test_consecutive_bonus();
  test_camelcase_bonus();
  test_long_candidate();
  test_query_longer_than_candidate();
  test_single_char_query();
  test_match_positions_basic();
  test_match_positions_empty_and_no_match();
  test_match_positions_prefer_boundary();
  test_match_positions_prefer_consecutive();
  test_match_positions_sorted();
  test_match_positions_case_insensitive();
  test_greedy_positions_basic();

  fuzzy_ctx_destroy(&ctx);
  printf("All fuzzy tests passed.\n");
  return 0;
}

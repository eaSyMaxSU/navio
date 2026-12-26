#include "fuzzy.h"
#include "matcher.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned seed, cases;

static void check(FuzzyContext *ctx, const unsigned char *q, size_t m,
                  const unsigned char *c, size_t n) {
  FuzzyQuery fq;
  size_t expected[300];
  uint64_t actual[301];
  fuzzy_query_init(&fq, (const char *)q, m);
  int want = fuzzy_score_prepared(ctx, &fq, (const char *)c, n);
  int count = fuzzy_match_positions_greedy((const char *)q, m, (const char *)c,
                                           n, expected, m);
  int got = blood_match(q, m, c, n, actual, 301);
  if (blood_last_trap_code() || want != got || actual[0] != (size_t)count ||
      memcmp(expected, actual + 1, count * sizeof(*expected))) {
    fprintf(stderr, "seed %u case %u: expected score %d, got %d\n", seed,
            cases, want, got);
    exit(1);
  }
  cases++;
}

int main(int argc, char **argv) {
  seed = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 42;
  srand(seed);
  FuzzyContext ctx = fuzzy_ctx_create();
  unsigned char q[300], c[4100];
  memset(c, 'a', sizeof(c));
  memset(q, 'A', sizeof(q));
  check(&ctx, q, 300, c, 4100);
  check(&ctx, q, 257, c, 256);
  q[1] = 'b';
  c[4096] = 'B';
  check(&ctx, q, 2, c, 4097);
  c[4095] = 'b';
  check(&ctx, q, 2, c, 4096);

  const unsigned char alphabet[] = "aAbBcC/._- \x80\xff";
  for (int t = 0; t < 100000; t++) {
    size_t n = rand() % 129, m = rand() % 17;
    for (size_t i = 0; i < n; i++)
      c[i] = t % 2 ? alphabet[rand() % sizeof(alphabet)] : rand() % 256;
    // Mix unrelated queries with guaranteed subsequences and exact-case flips.
    if (t % 3 && m <= n) {
      size_t j = 0;
      for (size_t i = 0; i < m; i++) {
        j += rand() % (n - j - (m - i) + 1);
        q[i] = c[j++];
        if ((q[i] | 32) >= 'a' && (q[i] | 32) <= 'z' && rand() % 2)
          q[i] ^= 32;
      }
    } else {
      for (size_t i = 0; i < m; i++)
        q[i] = alphabet[rand() % sizeof(alphabet)];
    }
    check(&ctx, q, m, c, n);
  }
  fuzzy_ctx_destroy(&ctx);
  printf("%u cases matched (seed %u)\n", cases, seed);
}

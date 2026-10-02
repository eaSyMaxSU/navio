/* libFuzzer harness for the fuzzy scorer + position recovery.
 *
 * Layout of the input data:
 *   byte 0:        qlen   (capped at MIN(255, size - 1))
 *   bytes [1..1+qlen):     query
 *   bytes [1+qlen..size):  candidate
 *
 * Build:  make fuzz
 * Run:    ./build_fuzz/fuzz_fuzzy -max_total_time=60
 */

#include "fuzzy.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 2)
    return 0;

  size_t qlen = data[0];
  if (qlen > size - 1)
    qlen = size - 1;
  size_t clen = size - 1 - qlen;
  if (clen == 0)
    return 0;
  if (clen > 4096)
    clen = 4096;

  /* The harness allocates a fresh context per call. Slow, but keeps
   * the inputs hermetic; libFuzzer wants determinism. */
  FuzzyContext ctx = fuzzy_ctx_create();

  const char *query = (const char *)(data + 1);
  const char *cand = (const char *)(data + 1 + qlen);

  int score = fuzzy_score_ctx(&ctx, query, qlen, cand, clen);
  (void)score;

  size_t positions[256];
  int n = fuzzy_match_positions(&ctx, query, qlen, cand, clen, positions,
                                sizeof(positions) / sizeof(positions[0]));

  /* Invariants we'd like to hold even on adversarial input:
   *  - returned position count fits in pos_cap
   *  - positions are strictly ascending
   *  - positions are within the candidate
   */
  if (n < 0 || (size_t)n > sizeof(positions) / sizeof(positions[0]))
    __builtin_trap();
  for (int i = 1; i < n; i++) {
    if (positions[i] <= positions[i - 1])
      __builtin_trap();
  }
  for (int i = 0; i < n; i++) {
    if (positions[i] >= clen)
      __builtin_trap();
  }

  fuzzy_ctx_destroy(&ctx);
  return 0;
}

#ifndef FUZZY_H
#define FUZZY_H

#include <stddef.h>

/* Scoring constants */
#define SCORE_MATCH 16
#define SCORE_GAP_START -3
#define SCORE_GAP_EXTEND -1
#define SCORE_BOUNDARY_BONUS 8
#define SCORE_CAMELCASE_BONUS 4
#define SCORE_CONSECUTIVE_BONUS 4
#define SCORE_FIRST_CHAR_BONUS 6

/* Pre-allocated DP buffers */
typedef struct {
  int *H_prev;
  int *H_curr;
  int *gap_prev;
  int *gap_curr;
  size_t buf_cap;
} FuzzyContext;

FuzzyContext fuzzy_ctx_create(void);
void fuzzy_ctx_destroy(FuzzyContext *ctx);

/* Returns match score, or -1 if no match */
int fuzzy_score_ctx(FuzzyContext *ctx, const char *query, size_t qlen,
                    const char *candidate, size_t clen);

/* Compute match positions for highlighting.
 * Writes matched candidate indices into pos_out (up to pos_cap).
 * Returns the number of positions written, or 0 on no match. */
int fuzzy_match_positions(FuzzyContext *ctx, const char *query, size_t qlen,
                          const char *candidate, size_t clen, size_t *pos_out,
                          size_t pos_cap);

/* Cheaper allocation-free positions for rendering. */
int fuzzy_match_positions_greedy(const char *query, size_t qlen,
                                 const char *candidate, size_t clen,
                                 size_t *pos_out, size_t pos_cap);

#endif /* FUZZY_H */

#include "fuzzy.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FUZZY_MAX_COLS 4096 /* PATH_MAX */

static inline int max_int(int a, int b) { return a > b ? a : b; }

static inline int is_boundary(const char *s, size_t j) {
  if (j == 0)
    return 1;
  char prev = s[j - 1];
  return prev == '/' || prev == '.' || prev == '_' || prev == '-' ||
         prev == ' ';
}

static inline int is_camelcase(const char *s, size_t j) {
  if (j == 0)
    return 0;
  return islower((unsigned char)s[j - 1]) && isupper((unsigned char)s[j]);
}

/* Compute the match bonus for query[i] aligned at candidate[j-1].
 * Caller has already confirmed tolower(query[i]) == tolower(candidate[j-1]).
 * prev_diag is H[i-1][j-1] (or 0 when i == 0). */
static inline int compute_match_bonus(const char *query, size_t i,
                                      const char *candidate, size_t j,
                                      int prev_diag, int is_first_row) {
  int bonus = SCORE_MATCH;
  if (is_boundary(candidate, j - 1))
    bonus += SCORE_BOUNDARY_BONUS;
  if (is_camelcase(candidate, j - 1))
    bonus += SCORE_CAMELCASE_BONUS;
  if (j - 1 == 0)
    bonus += SCORE_FIRST_CHAR_BONUS;
  if (!is_first_row && prev_diag > 0)
    bonus += SCORE_CONSECUTIVE_BONUS;
  if (query[i] == candidate[j - 1])
    bonus += 1;
  return bonus;
}

FuzzyContext fuzzy_ctx_create(void) {
  FuzzyContext ctx;
  ctx.buf_cap = FUZZY_MAX_COLS + 1;
  ctx.H_prev = malloc(ctx.buf_cap * sizeof(int));
  ctx.H_curr = malloc(ctx.buf_cap * sizeof(int));
  ctx.gap_prev = malloc(ctx.buf_cap * sizeof(int));
  ctx.gap_curr = malloc(ctx.buf_cap * sizeof(int));

  if (!ctx.H_prev || !ctx.H_curr || !ctx.gap_prev || !ctx.gap_curr) {
    fprintf(stderr, "navio: out of memory (fuzzy context)\n");
    exit(2);
  }

  return ctx;
}

void fuzzy_ctx_destroy(FuzzyContext *ctx) {
  free(ctx->H_prev);
  free(ctx->H_curr);
  free(ctx->gap_prev);
  free(ctx->gap_curr);
  ctx->H_prev = ctx->H_curr = ctx->gap_prev = ctx->gap_curr = NULL;
}

int fuzzy_score_ctx(FuzzyContext *ctx, const char *query, size_t qlen,
                    const char *candidate, size_t clen) {
  if (qlen == 0)
    return 0;

  if (clen == 0 || qlen > clen)
    return -1;

  if (clen >= ctx->buf_cap) {
    clen = ctx->buf_cap - 1;
    if (qlen > clen)
      return -1;
  }

  /* Quick rejection: all query chars must appear in candidate in order. */
  {
    size_t qi = 0;
    for (size_t ci = 0; ci < clen && qi < qlen; ci++) {
      if (tolower((unsigned char)query[qi]) ==
          tolower((unsigned char)candidate[ci]))
        qi++;
    }
    if (qi < qlen)
      return -1;
  }

  size_t cols = clen + 1;

  for (size_t j = 0; j < cols; j++) {
    ctx->H_prev[j] = 0;
    ctx->gap_prev[j] = INT_MIN / 2;
  }

  int best_score = 0;

  for (size_t i = 0; i < qlen; i++) {
    char ql = (char)tolower((unsigned char)query[i]);

    ctx->H_curr[0] = 0;
    ctx->gap_curr[0] = INT_MIN / 2;

    int row_has_match = 0;

    for (size_t j = 1; j <= clen; j++) {
      char cl = (char)tolower((unsigned char)candidate[j - 1]);

      ctx->gap_curr[j] = max_int(ctx->H_curr[j - 1] + SCORE_GAP_START,
                                 ctx->gap_curr[j - 1] + SCORE_GAP_EXTEND);

      if (ql == cl) {
        int bonus = compute_match_bonus(query, i, candidate, j,
                                        ctx->H_prev[j - 1], i == 0);
        int h = ctx->H_prev[j - 1] + bonus;
        ctx->H_curr[j] = max_int(h, 0);
        row_has_match = 1;
      } else {
        ctx->H_curr[j] = 0;
      }

      ctx->H_curr[j] = max_int(ctx->H_curr[j], ctx->gap_curr[j]);
    }

    if (!row_has_match)
      return -1;

    if (i == qlen - 1) {
      for (size_t j = 1; j <= clen; j++) {
        if (ctx->H_curr[j] > best_score)
          best_score = ctx->H_curr[j];
      }
    }

    int *tmp = ctx->H_prev;
    ctx->H_prev = ctx->H_curr;
    ctx->H_curr = tmp;
    tmp = ctx->gap_prev;
    ctx->gap_prev = ctx->gap_curr;
    ctx->gap_curr = tmp;
  }

  return best_score > 0 ? best_score : -1;
}

/* Greedy leftmost-position fallback. Used when traceback can't recover
 * a full alignment (rare; happens when Smith-Waterman clamping "restarts"
 * the path and the DP's best score uses only a suffix of the query). */
int fuzzy_match_positions_greedy(const char *query, size_t qlen,
                                 const char *candidate, size_t clen,
                                 size_t *pos_out, size_t pos_cap) {
  size_t qi = 0;
  int count = 0;
  for (size_t ci = 0; ci < clen && qi < qlen && (size_t)count < pos_cap; ci++) {
    if (tolower((unsigned char)query[qi]) ==
        tolower((unsigned char)candidate[ci])) {
      pos_out[count++] = ci;
      qi++;
    }
  }
  return qi == qlen ? count : 0;
}

int fuzzy_match_positions(FuzzyContext *ctx, const char *query, size_t qlen,
                          const char *candidate, size_t clen, size_t *pos_out,
                          size_t pos_cap) {
  (void)ctx; /* Traceback allocates its own tables. */

  if (qlen == 0 || pos_cap == 0)
    return 0;
  if (clen == 0 || qlen > clen)
    return 0;
  if (clen >= FUZZY_MAX_COLS + 1)
    clen = FUZZY_MAX_COLS;
  if (qlen > clen)
    return 0;

  /* Pre-filter: all query chars must appear in order. */
  {
    size_t qi = 0;
    for (size_t ci = 0; ci < clen && qi < qlen; ci++) {
      if (tolower((unsigned char)query[qi]) ==
          tolower((unsigned char)candidate[ci]))
        qi++;
    }
    if (qi < qlen)
      return 0;
  }

  size_t cols = clen + 1;

  /* Guard against overflow when computing the table size. */
  if (qlen > ((size_t)-1) / cols ||
      qlen * cols > ((size_t)-1) / sizeof(int))
    return fuzzy_match_positions_greedy(query, qlen, candidate, clen, pos_out,
                                        pos_cap);

  int *H = malloc(qlen * cols * sizeof(int));
  int *gap = malloc(qlen * cols * sizeof(int));
  if (!H || !gap) {
    free(H);
    free(gap);
    return fuzzy_match_positions_greedy(query, qlen, candidate, clen, pos_out,
                                        pos_cap);
  }

  /* Forward DP: store full tables for traceback. */
  for (size_t i = 0; i < qlen; i++) {
    char ql = (char)tolower((unsigned char)query[i]);
    H[i * cols + 0] = 0;
    gap[i * cols + 0] = INT_MIN / 2;
    for (size_t j = 1; j <= clen; j++) {
      char cl = (char)tolower((unsigned char)candidate[j - 1]);

      int prev_H_row = H[i * cols + (j - 1)];
      int prev_gap_row = gap[i * cols + (j - 1)];
      int g = max_int(prev_H_row + SCORE_GAP_START,
                      prev_gap_row + SCORE_GAP_EXTEND);
      gap[i * cols + j] = g;

      int m = 0;
      if (ql == cl) {
        int prev_diag = (i > 0) ? H[(i - 1) * cols + (j - 1)] : 0;
        int bonus = compute_match_bonus(query, i, candidate, j, prev_diag,
                                        i == 0);
        m = prev_diag + bonus;
        if (m < 0)
          m = 0;
      }

      int cell = max_int(m, g);
      if (cell < 0)
        cell = 0;
      H[i * cols + j] = cell;
    }
  }

  /* Find best score in the final row. */
  int best = 0;
  size_t best_j = 0;
  for (size_t j = 1; j <= clen; j++) {
    if (H[(qlen - 1) * cols + j] > best) {
      best = H[(qlen - 1) * cols + j];
      best_j = j;
    }
  }

  int out_count = 0;
  size_t *positions_rev = malloc(qlen * sizeof(size_t));
  if (best > 0 && best_j > 0 && positions_rev) {
    int npos = 0;
    long i = (long)qlen - 1;
    size_t j = best_j;

    while (i >= 0 && j > 0 && npos < (int)qlen) {
      int cell = H[(size_t)i * cols + j];
      if (cell <= 0)
        break;

      char ql = (char)tolower((unsigned char)query[i]);
      char cl = (char)tolower((unsigned char)candidate[j - 1]);

      int m_val = -1;
      if (ql == cl) {
        int prev_diag = (i > 0) ? H[((size_t)i - 1) * cols + (j - 1)] : 0;
        int bonus = compute_match_bonus(query, (size_t)i, candidate, j,
                                        prev_diag, i == 0);
        m_val = prev_diag + bonus;
        if (m_val < 0)
          m_val = 0;
      }
      int g_val = gap[(size_t)i * cols + j];

      /* The cell value is max(m_val, g_val). Prefer the match path on ties
       * because that's what produces a position. */
      if (m_val >= 0 && m_val == cell && m_val >= g_val) {
        positions_rev[npos++] = j - 1;
        i--;
        j--;
      } else {
        j--; /* gap-extend: stay in row, move left */
      }
    }

    if (npos == (int)qlen) {
      for (int k = npos - 1; k >= 0 && (size_t)out_count < pos_cap; k--)
        pos_out[out_count++] = positions_rev[k];
    }
  }

  free(H);
  free(gap);
  free(positions_rev);

  if (out_count == 0) {
    /* Traceback didn't recover a full alignment (rare). Fall back to
     * leftmost-greedy so the user still gets reasonable highlights. */
    return fuzzy_match_positions_greedy(query, qlen, candidate, clen, pos_out,
                                        pos_cap);
  }

  return out_count;
}

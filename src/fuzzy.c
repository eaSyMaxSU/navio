#include "fuzzy.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FUZZY_MAX_COLS 4096 /* PATH_MAX */

/* ASCII-only case folding table (matches C-locale tolower). */
static const uint8_t LOWER_LUT[256] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
    0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23,
    0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b,
    0x3c, 0x3d, 0x3e, 0x3f, 0x40, 'a',  'b',  'c',  'd',  'e',  'f',  'g',
    'h',  'i',  'j',  'k',  'l',  'm',  'n',  'o',  'p',  'q',  'r',  's',
    't',  'u',  'v',  'w',  'x',  'y',  'z',  0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
    0x60, 'a',  'b',  'c',  'd',  'e',  'f',  'g',  'h',  'i',  'j',  'k',
    'l',  'm',  'n',  'o',  'p',  'q',  'r',  's',  't',  'u',  'v',  'w',
    'x',  'y',  'z',  0x7b, 0x7c, 0x7d, 0x7e, 0x7f, 0x80, 0x81, 0x82, 0x83,
    0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x8b, 0x8c, 0x8d, 0x8e, 0x8f,
    0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0x9b,
    0x9c, 0x9d, 0x9e, 0x9f, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf, 0xb0, 0xb1, 0xb2, 0xb3,
    0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xbb, 0xbc, 0xbd, 0xbe, 0xbf,
    0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb,
    0xcc, 0xcd, 0xce, 0xcf, 0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7,
    0xd8, 0xd9, 0xda, 0xdb, 0xdc, 0xdd, 0xde, 0xdf, 0xe0, 0xe1, 0xe2, 0xe3,
    0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xeb, 0xec, 0xed, 0xee, 0xef,
    0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb,
    0xfc, 0xfd, 0xfe, 0xff};

/* Boundary delimiter table: '/', '.', '_', '-', ' '. */
static const uint8_t BOUNDARY_LUT[256] = {
    [' '] = 1, ['-'] = 1, ['.'] = 1, ['/'] = 1, ['_'] = 1};

static inline int max_int(int a, int b) { return a > b ? a : b; }

static inline int is_ascii_lower(unsigned char c) {
  return c >= 'a' && c <= 'z';
}

static inline int is_ascii_upper(unsigned char c) {
  return c >= 'A' && c <= 'Z';
}

/* Position-only bonus for candidate[idx] (independent of query row). */
static inline int static_match_bonus(const char *s, size_t idx) {
  if (idx == 0)
    return SCORE_MATCH + SCORE_BOUNDARY_BONUS + SCORE_FIRST_CHAR_BONUS;
  unsigned char prev = (unsigned char)s[idx - 1];
  int bonus = SCORE_MATCH;
  if (BOUNDARY_LUT[prev])
    bonus += SCORE_BOUNDARY_BONUS;
  else if (is_ascii_lower(prev) && is_ascii_upper((unsigned char)s[idx]))
    bonus += SCORE_CAMELCASE_BONUS;
  return bonus;
}

static inline int compute_match_bonus(const char *query, size_t i,
                                      const char *candidate, size_t j,
                                      int prev_diag, int is_first_row) {
  int bonus = static_match_bonus(candidate, j - 1);
  if (!is_first_row && prev_diag > 0)
    bonus += SCORE_CONSECUTIVE_BONUS;
  if (query[i] == candidate[j - 1])
    bonus += 1;
  return bonus;
}

FuzzyContext fuzzy_ctx_create(void) {
  FuzzyContext ctx;
  ctx.buf_cap = FUZZY_MAX_COLS + 1;

  size_t h_bytes = ctx.buf_cap * sizeof(int);
  size_t total_bytes = h_bytes + ctx.buf_cap;
  char *block = malloc(total_bytes);
  if (!block) {
    fprintf(stderr, "navio: out of memory (fuzzy context)\n");
    exit(2);
  }

  ctx.H = (int *)block;
  ctx.cand_lower = (uint8_t *)(block + h_bytes);
  return ctx;
}

void fuzzy_ctx_destroy(FuzzyContext *ctx) {
  free(ctx->H);
  ctx->H = NULL;
  ctx->cand_lower = NULL;
  ctx->buf_cap = 0;
}

void fuzzy_query_init(FuzzyQuery *fq, const char *query, size_t qlen) {
  fq->raw = query;
  if (qlen > sizeof(fq->lower))
    qlen = sizeof(fq->lower);
  fq->len = qlen;
  for (size_t i = 0; i < qlen; i++)
    fq->lower[i] = LOWER_LUT[(unsigned char)query[i]];
}

static int fuzzy_score_impl(FuzzyContext *ctx, const char *query,
                            const uint8_t *qlower, size_t qlen,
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

  /* Fast path for 1-character queries: no gap can beat a match, and index 0
   * earns SCORE_BOUNDARY_BONUS + SCORE_FIRST_CHAR_BONUS (30/31 > max 25 for
   * any later index), so a match at index 0 is immediately optimal. */
  if (qlen == 1) {
    char q0 = query[0];
    uint8_t ql0 = qlower[0];
    unsigned char c0 = (unsigned char)candidate[0];
    if (LOWER_LUT[c0] == ql0)
      return SCORE_MATCH + SCORE_BOUNDARY_BONUS + SCORE_FIRST_CHAR_BONUS +
             (candidate[0] == q0);

    int best = -1;
    unsigned char prev = c0;
    for (size_t j = 1; j < clen; j++) {
      unsigned char cur = (unsigned char)candidate[j];
      if (LOWER_LUT[cur] == ql0) {
        int b = SCORE_MATCH;
        if (BOUNDARY_LUT[prev])
          b += SCORE_BOUNDARY_BONUS;
        else if (is_ascii_lower(prev) && is_ascii_upper(cur))
          b += SCORE_CAMELCASE_BONUS;
        if (candidate[j] == q0)
          b += 1;
        if (b > best) {
          best = b;
          if (best == SCORE_MATCH + SCORE_BOUNDARY_BONUS + 1)
            return best;
        }
      }
      prev = cur;
    }
    return best;
  }

  /* Quick rejection + single-pass candidate lowercasing into L1-resident buf. */
  uint8_t *cand_lower = ctx->cand_lower;
  {
    size_t qi = 0;
    uint8_t target = qlower[0];
    size_t ci = 0;
    for (; ci < clen; ci++) {
      uint8_t cl = LOWER_LUT[(unsigned char)candidate[ci]];
      cand_lower[ci] = cl;
      if (cl == target) {
        if (++qi == qlen) {
          ci++;
          break;
        }
        target = qlower[qi];
      }
    }
    if (qi < qlen)
      return -1;
    for (; ci < clen; ci++)
      cand_lower[ci] = LOWER_LUT[(unsigned char)candidate[ci]];
  }

  int *H = ctx->H;

  /* Row 0: prev_diag is always 0, so H[] is initialized directly in place. */
  {
    char q0 = query[0];
    uint8_t ql0 = qlower[0];
    int gap = INT_MIN / 2;
    int prev_h = 0;
    for (size_t j = 0; j < clen; j++) {
      int g_start = prev_h + SCORE_GAP_START;
      int g_ext = gap + SCORE_GAP_EXTEND;
      gap = g_start > g_ext ? g_start : g_ext;
      int cur = gap > 0 ? gap : 0;
      if (cand_lower[j] == ql0) {
        int b = static_match_bonus(candidate, j) + (candidate[j] == q0);
        if (b > cur)
          cur = b;
      }
      H[j] = cur;
      prev_h = cur;
    }
  }

  /* Interior rows 1 .. qlen-2: single-row in-place DP with scalar gap. */
  for (size_t i = 1; i + 1 < qlen; i++) {
    char qc = query[i];
    uint8_t ql = qlower[i];
    int gap = INT_MIN / 2;
    int prev_h = 0;
    int prev_diag = 0;
    for (size_t j = 0; j < clen; j++) {
      int old_h = H[j];
      int g_start = prev_h + SCORE_GAP_START;
      int g_ext = gap + SCORE_GAP_EXTEND;
      gap = g_start > g_ext ? g_start : g_ext;
      int cur = gap > 0 ? gap : 0;
      if (cand_lower[j] == ql) {
        int b = static_match_bonus(candidate, j) + (candidate[j] == qc) +
                (prev_diag > 0 ? SCORE_CONSECUTIVE_BONUS : 0);
        int h = prev_diag + b;
        if (h > cur)
          cur = h;
      }
      H[j] = cur;
      prev_h = cur;
      prev_diag = old_h;
    }
  }

  /* Final row qlen-1: track best_score directly without storing H[j]. */
  int best_score = 0;
  {
    size_t i = qlen - 1;
    char qc = query[i];
    uint8_t ql = qlower[i];
    int gap = INT_MIN / 2;
    int prev_h = 0;
    int prev_diag = 0;
    for (size_t j = 0; j < clen; j++) {
      int old_h = H[j];
      int g_start = prev_h + SCORE_GAP_START;
      int g_ext = gap + SCORE_GAP_EXTEND;
      gap = g_start > g_ext ? g_start : g_ext;
      int cur = gap > 0 ? gap : 0;
      if (cand_lower[j] == ql) {
        int b = static_match_bonus(candidate, j) + (candidate[j] == qc) +
                (prev_diag > 0 ? SCORE_CONSECUTIVE_BONUS : 0);
        int h = prev_diag + b;
        if (h > cur)
          cur = h;
      }
      prev_h = cur;
      prev_diag = old_h;
      if (cur > best_score)
        best_score = cur;
    }
  }

  return best_score > 0 ? best_score : -1;
}

int fuzzy_score_prepared(FuzzyContext *ctx, const FuzzyQuery *fq,
                         const char *candidate, size_t clen) {
  return fuzzy_score_impl(ctx, fq->raw, fq->lower, fq->len, candidate, clen);
}

int fuzzy_score_ctx(FuzzyContext *ctx, const char *query, size_t qlen,
                    const char *candidate, size_t clen) {
  if (qlen == 0)
    return 0;
  if (clen == 0 || qlen > clen)
    return -1;
  if (qlen <= 256) {
    uint8_t qlower[256];
    for (size_t i = 0; i < qlen; i++)
      qlower[i] = LOWER_LUT[(unsigned char)query[i]];
    return fuzzy_score_impl(ctx, query, qlower, qlen, candidate, clen);
  }

  uint8_t *qlower = malloc(qlen);
  if (!qlower)
    return -1;
  for (size_t i = 0; i < qlen; i++)
    qlower[i] = LOWER_LUT[(unsigned char)query[i]];
  int res = fuzzy_score_impl(ctx, query, qlower, qlen, candidate, clen);
  free(qlower);
  return res;
}

/* Greedy leftmost-position fallback. Used when traceback can't recover
 * a full alignment (rare; happens when Smith-Waterman clamping "restarts"
 * the path and the DP's best score uses only a suffix of the query). */
int fuzzy_match_positions_greedy(const char *query, size_t qlen,
                                 const char *candidate, size_t clen,
                                 size_t *pos_out, size_t pos_cap) {
  if (qlen == 0 || pos_cap == 0)
    return 0;
  size_t qi = 0;
  int count = 0;
  uint8_t target = LOWER_LUT[(unsigned char)query[0]];
  for (size_t ci = 0; ci < clen && (size_t)count < pos_cap; ci++) {
    if (LOWER_LUT[(unsigned char)candidate[ci]] == target) {
      pos_out[count++] = ci;
      if (++qi == qlen)
        break;
      target = LOWER_LUT[(unsigned char)query[qi]];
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
    uint8_t target = LOWER_LUT[(unsigned char)query[0]];
    for (size_t ci = 0; ci < clen; ci++) {
      if (LOWER_LUT[(unsigned char)candidate[ci]] == target) {
        if (++qi == qlen)
          break;
        target = LOWER_LUT[(unsigned char)query[qi]];
      }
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
    uint8_t ql = LOWER_LUT[(unsigned char)query[i]];
    H[i * cols + 0] = 0;
    gap[i * cols + 0] = INT_MIN / 2;
    for (size_t j = 1; j <= clen; j++) {
      uint8_t cl = LOWER_LUT[(unsigned char)candidate[j - 1]];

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

      uint8_t ql = LOWER_LUT[(unsigned char)query[i]];
      uint8_t cl = LOWER_LUT[(unsigned char)candidate[j - 1]];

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

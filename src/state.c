#include "state.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define INITIAL_MATCH_CAP 256
#define INITIAL_CHUNK_CAP 16
#define CANDIDATE_MASK_MAX_LEN 4096

/* Lookup table mapping each byte to its bit position (0..47) in the 48-bit
 * case-insensitive ASCII presence mask:
 *   0..25:  'a'..'z' / 'A'..'Z'
 *   26..35: '0'..'9'
 *   36..42: '/', '.', '_', '-', ' ', ':', '='
 *   43..47: all other bytes folded into 5 buckets */
static const uint8_t CHAR_MASK_SHIFT[256] = {
    43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43,
    44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44,
    /* 0x20: ' ' */ 40, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47,
    /* 0x2D: '-' */ 39, /* 0x2E: '.' */ 37, /* 0x2F: '/' */ 36,
    /* 0x30..0x39: '0'..'9' */ 26, 27, 28, 29, 30, 31, 32, 33, 34, 35,
    /* 0x3A: ':' */ 41, 47, 43, /* 0x3D: '=' */ 42, 45, 46,
    /* 0x40: '@' */ 47,
    /* 0x41..0x5A: 'A'..'Z' */ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
    13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,
    /* 0x5B..0x5E */ 44, 45, 46, 47, /* 0x5F: '_' */ 38, /* 0x60 */ 44,
    /* 0x61..0x7A: 'a'..'z' */ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
    13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,
    /* 0x7B..0x7F */ 46, 47, 43, 44, 45,
    /* 0x80..0xFF */
    46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46,
    47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47,
    43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43,
    44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44,
    45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45,
    46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46,
    47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47,
    43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43, 44, 45, 46, 47, 43};

uint64_t candidate_char_mask(const char *s, size_t len) {
  if (len > CANDIDATE_MASK_MAX_LEN)
    len = CANDIDATE_MASK_MAX_LEN;
  uint64_t m0 = 0, m1 = 0, m2 = 0, m3 = 0;
  size_t i = 0;
  for (; i + 4 <= len; i += 4) {
    m0 |= (uint64_t)1 << CHAR_MASK_SHIFT[(unsigned char)s[i]];
    m1 |= (uint64_t)1 << CHAR_MASK_SHIFT[(unsigned char)s[i + 1]];
    m2 |= (uint64_t)1 << CHAR_MASK_SHIFT[(unsigned char)s[i + 2]];
    m3 |= (uint64_t)1 << CHAR_MASK_SHIFT[(unsigned char)s[i + 3]];
  }
  uint64_t m = m0 | m1 | m2 | m3;
  for (; i < len; i++)
    m |= (uint64_t)1 << CHAR_MASK_SHIFT[(unsigned char)s[i]];
  return m;
}

static void set_fd_nonblock_cloexec(int fd) {
  int flags = fcntl(fd, F_GETFL);
  if (flags >= 0)
    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  int fdflags = fcntl(fd, F_GETFD);
  if (fdflags >= 0)
    (void)fcntl(fd, F_SETFD, fdflags | FD_CLOEXEC);
}

void appstate_init(AppState *s) {
  memset(s, 0, sizeof(*s));
  s->wakeup_pipe[0] = -1;
  s->wakeup_pipe[1] = -1;

  s->candidate_arena = arena_create();

  s->chunk_cap = INITIAL_CHUNK_CAP;
  s->candidate_chunks = calloc(s->chunk_cap, sizeof(Candidate *));
  if (!s->candidate_chunks) {
    fprintf(stderr, "navio: out of memory (candidate chunk index)\n");
    exit(2);
  }

  s->match_cap = INITIAL_MATCH_CAP;
  s->matches = malloc(s->match_cap * sizeof(MatchEntry));
  if (!s->matches) {
    fprintf(stderr, "navio: out of memory (matches)\n");
    exit(2);
  }

  s->staged_match_cap = INITIAL_MATCH_CAP;
  s->staged_matches = malloc(s->staged_match_cap * sizeof(MatchEntry));
  if (!s->staged_matches) {
    fprintf(stderr, "navio: out of memory (staged matches)\n");
    exit(2);
  }

  if (pipe(s->wakeup_pipe) == 0) {
    set_fd_nonblock_cloexec(s->wakeup_pipe[0]);
    set_fd_nonblock_cloexec(s->wakeup_pipe[1]);
  } else {
    s->wakeup_pipe[0] = -1;
    s->wakeup_pipe[1] = -1;
  }

  pthread_mutex_init(&s->scorer_mutex, NULL);
  pthread_cond_init(&s->scorer_cond, NULL);

  s->running = true;
  s->dirty = true;
}

void appstate_destroy(AppState *s) {
  if (s->candidate_chunks) {
    for (size_t i = 0; i < s->chunk_count; i++)
      free(s->candidate_chunks[i]);
    free(s->candidate_chunks);
  }
  free(s->matches);
  free(s->staged_matches);
  arena_destroy(&s->candidate_arena);
  if (s->wakeup_pipe[0] >= 0)
    close(s->wakeup_pipe[0]);
  if (s->wakeup_pipe[1] >= 0)
    close(s->wakeup_pipe[1]);
  pthread_mutex_destroy(&s->scorer_mutex);
  pthread_cond_destroy(&s->scorer_cond);
  memset(s, 0, sizeof(*s));
  s->wakeup_pipe[0] = -1;
  s->wakeup_pipe[1] = -1;
}

void appstate_wakeup_signal(AppState *s) {
  if (s->wakeup_pipe[1] < 0)
    return;
  char b = 1;
  ssize_t n;
  do {
    n = write(s->wakeup_pipe[1], &b, 1);
  } while (n < 0 && errno == EINTR);
}

void appstate_wakeup_drain(AppState *s) {
  if (s->wakeup_pipe[0] < 0)
    return;
  char buf[64];
  for (;;) {
    ssize_t n = read(s->wakeup_pipe[0], buf, sizeof(buf));
    if (n <= 0) {
      if (n < 0 && errno == EINTR)
        continue;
      break;
    }
  }
}

void appstate_add_candidate_len(AppState *s, const char *text, size_t len) {
  size_t chunk_idx = s->candidate_count / CANDIDATE_CHUNK_SIZE;
  if (chunk_idx >= MAX_CANDIDATE_CHUNKS) {
    fprintf(stderr, "navio: candidate limit reached (%zu)\n",
            (size_t)MAX_CANDIDATE_CHUNKS * CANDIDATE_CHUNK_SIZE);
    s->scan_errors++;
    return;
  }
  if (chunk_idx >= s->chunk_cap) {
    size_t new_cap = s->chunk_cap * 2;
    if (new_cap > MAX_CANDIDATE_CHUNKS)
      new_cap = MAX_CANDIDATE_CHUNKS;
    Candidate **tmp =
        realloc(s->candidate_chunks, new_cap * sizeof(Candidate *));
    if (!tmp) {
      fprintf(stderr, "navio: out of memory (candidate chunk index)\n");
      s->scan_errors++;
      return;
    }
    memset(tmp + s->chunk_cap, 0, (new_cap - s->chunk_cap) * sizeof(Candidate *));
    s->candidate_chunks = tmp;
    s->chunk_cap = new_cap;
  }
  if (!s->candidate_chunks[chunk_idx]) {
    s->candidate_chunks[chunk_idx] =
        malloc(CANDIDATE_CHUNK_SIZE * sizeof(Candidate));
    if (!s->candidate_chunks[chunk_idx]) {
      fprintf(stderr, "navio: out of memory (candidate chunk)\n");
      s->scan_errors++;
      return;
    }
    if (chunk_idx + 1 > s->chunk_count)
      s->chunk_count = chunk_idx + 1;
  }

  char *dup = arena_strdup_len(&s->candidate_arena, text, len);
  if (!dup) {
    fprintf(stderr, "navio: out of memory (candidate string)\n");
    s->scan_errors++;
    return;
  }

  uint64_t mask = candidate_char_mask(dup, len);
  Candidate *slot =
      &s->candidate_chunks[chunk_idx][s->candidate_count %
                                      CANDIDATE_CHUNK_SIZE];
  slot->text = dup;
  slot->mask_lo = (uint32_t)mask;
  slot->mask_hi = (uint16_t)(mask >> 32);
  slot->len = (uint16_t)(len > UINT16_MAX ? UINT16_MAX : len);
  s->candidate_count++;
}

void appstate_add_candidates(AppState *s, const char **paths, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (s->candidate_count / CANDIDATE_CHUNK_SIZE >= MAX_CANDIDATE_CHUNKS) {
      fprintf(stderr, "navio: candidate limit reached (%zu)\n",
              (size_t)MAX_CANDIDATE_CHUNKS * CANDIDATE_CHUNK_SIZE);
      s->scan_errors++;
      break;
    }
    appstate_add_candidate_len(s, paths[i], strlen(paths[i]));
  }
}

#include "../src/render_buf.h"
#include "../src/render.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void test_init_zeroes_len(void) {
  RenderBuf rb;
  rb.len = 12345;
  rbuf_init(&rb);
  assert(rb.len == 0);
  printf("  PASS: test_init_zeroes_len\n");
}

static void test_append_basic(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  rbuf_append(&rb, "hello", 5);
  assert(rb.len == 5);
  assert(memcmp(rb.buf, "hello", 5) == 0);
  rbuf_append(&rb, " world", 6);
  assert(rb.len == 11);
  assert(memcmp(rb.buf, "hello world", 11) == 0);
  printf("  PASS: test_append_basic\n");
}

/* Appending past capacity must truncate, not overflow. */
static void test_append_truncates_at_capacity(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  char filler[1024];
  memset(filler, 'X', sizeof(filler));
  for (int i = 0; i < 100; i++)
    rbuf_append(&rb, filler, sizeof(filler));
  assert(rb.len <= RENDER_BUF_SIZE);
  printf("  PASS: test_append_truncates_at_capacity\n");
}

static void test_appendf_basic(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  rbuf_appendf(&rb, "%d/%zu", 3, (size_t)10);
  assert(rb.len == 4);
  assert(memcmp(rb.buf, "3/10", 4) == 0);
  printf("  PASS: test_appendf_basic\n");
}

static void test_appendf_no_write_when_full(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  rb.len = RENDER_BUF_SIZE;
  rbuf_appendf(&rb, "should not be written");
  assert(rb.len == RENDER_BUF_SIZE);
  printf("  PASS: test_appendf_no_write_when_full\n");
}

static void test_flush_writes_then_empties(void) {
  int fds[2];
  assert(pipe(fds) == 0);

  RenderBuf rb;
  rbuf_init(&rb);
  rbuf_append(&rb, "abc", 3);
  rbuf_flush(&rb, fds[1]);

  assert(rb.len == 0);

  char out[8] = {0};
  ssize_t n = read(fds[0], out, sizeof(out));
  assert(n == 3);
  assert(memcmp(out, "abc", 3) == 0);

  close(fds[0]);
  close(fds[1]);
  printf("  PASS: test_flush_writes_then_empties\n");
}

static void test_flush_empty_is_noop(void) {
  int fds[2];
  assert(pipe(fds) == 0);

  RenderBuf rb;
  rbuf_init(&rb);
  rbuf_flush(&rb, fds[1]);
  /* Make read non-blocking via O_NONBLOCK then verify EAGAIN. */
  int flags = fcntl(fds[0], F_GETFL);
  fcntl(fds[0], F_SETFL, flags | O_NONBLOCK);
  char out[4];
  ssize_t n = read(fds[0], out, sizeof(out));
  assert(n < 0);

  close(fds[0]);
  close(fds[1]);
  printf("  PASS: test_flush_empty_is_noop\n");
}

/* --- Highlighting --- */

/* Captures everything in the buffer into a stack string for comparison. */
static void to_str(const RenderBuf *rb, char *out, size_t cap) {
  size_t n = rb->len < cap - 1 ? rb->len : cap - 1;
  memcpy(out, rb->buf, n);
  out[n] = '\0';
}

static void test_highlight_no_positions(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  rbuf_append_highlighted(&rb, "main.c", 6, NULL, 0, 80, 0);
  char out[64];
  to_str(&rb, out, sizeof(out));
  assert(strcmp(out, "main.c") == 0);
  printf("  PASS: test_highlight_no_positions\n");
}

static void test_highlight_single_run(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  size_t pos[] = {0, 1};
  rbuf_append_highlighted(&rb, "main.c", 6, pos, 2, 80, 0);
  /* Expected: "\033[1m" + "ma" + "\033[22m" + "in.c" */
  char out[64];
  to_str(&rb, out, sizeof(out));
  assert(strstr(out, "\033[1m") != NULL);
  assert(strstr(out, "ma") != NULL);
  assert(strstr(out, "\033[22m") != NULL);
  /* The reset must come before "in.c". */
  const char *reset = strstr(out, "\033[22m");
  const char *tail = strstr(out, "in.c");
  assert(reset < tail);
  printf("  PASS: test_highlight_single_run\n");
}

static void test_highlight_multiple_runs(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  size_t pos[] = {0, 5};
  rbuf_append_highlighted(&rb, "main.c", 6, pos, 2, 80, 0);
  char out[128];
  to_str(&rb, out, sizeof(out));
  /* Should contain two highlight starts: positions 0 and 5. */
  const char *first = strstr(out, "\033[1m");
  assert(first != NULL);
  const char *second = strstr(first + 1, "\033[1m");
  assert(second != NULL);
  printf("  PASS: test_highlight_multiple_runs\n");
}

static void test_highlight_left_truncation(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  /* "abcdefghij" with max_width=5 should produce the UTF-8 ellipsis (3
   * bytes) plus 4 trailing characters. */
  rbuf_append_highlighted(&rb, "abcdefghij", 10, NULL, 0, 5, 1);
  char out[64];
  to_str(&rb, out, sizeof(out));
  /* Bytes: ellipsis (3) + 4 chars = 7 bytes */
  assert(rb.len == 7);
  assert((unsigned char)out[0] == 0xe2);
  assert((unsigned char)out[1] == 0x80);
  assert((unsigned char)out[2] == 0xa6);
  assert(memcmp(out + 3, "ghij", 4) == 0);
  printf("  PASS: test_highlight_left_truncation\n");
}

/* When truncation drops some positions, the highlight scanner must
 * still produce a well-formed (balanced) escape sequence. */
static void test_highlight_truncation_drops_positions(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  size_t pos[] = {0, 9};
  rbuf_append_highlighted(&rb, "abcdefghij", 10, pos, 2, 5, 1);
  char out[64];
  to_str(&rb, out, sizeof(out));
  /* The 'j' at position 9 is in the visible window and highlighted. */
  assert(strstr(out, "\033[1m") != NULL);
  /* Every highlight start must have a matching reset. Count them. */
  int starts = 0, resets = 0;
  for (size_t i = 0; i + 5 <= rb.len; i++) {
    if (i + 4 <= rb.len && memcmp(rb.buf + i, "\033[1m", 4) == 0)
      starts++;
    if (memcmp(rb.buf + i, "\033[22m", 5) == 0)
      resets++;
  }
  assert(starts > 0);
  assert(resets >= starts);
  printf("  PASS: test_highlight_truncation_drops_positions\n");
}

static void test_highlight_sanitizes_control_bytes(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  const char text[] = {'a', '\033', '[', '3', '1', 'm', '\t', 'b', '\0'};
  rbuf_append_highlighted(&rb, text, 8, NULL, 0, 80, 0);

  char out[64];
  to_str(&rb, out, sizeof(out));
  assert(strcmp(out, "a [31m b") == 0);
  for (size_t i = 0; i < rb.len; i++)
    assert((unsigned char)rb.buf[i] != 0x1b);

  printf("  PASS: test_highlight_sanitizes_control_bytes\n");
}

static void test_highlight_small_widths(void) {
  RenderBuf rb;
  rbuf_init(&rb);
  rbuf_append_highlighted(&rb, "abc", 3, NULL, 0, 0, 1);
  rbuf_append_highlighted(&rb, "abc", 3, NULL, 0, -1, 1);
  assert(rb.len == 0);
  rbuf_append_highlighted(&rb, "abc", 3, NULL, 0, 1, 0);
  assert(rb.len == 1 && rb.buf[0] == 'a');
  rbuf_init(&rb);
  rbuf_append_highlighted(&rb, "abc", 3, NULL, 0, 1, 1);
  assert(rb.len == 3 && memcmp(rb.buf, "\xe2\x80\xa6", 3) == 0);
}

/* Capture real frames without a pipe capacity limit, including large frames. */
static size_t capture_frame(AppState *state, char *out, size_t cap) {
  FILE *capture = tmpfile();
  assert(capture != NULL);
  int saved = dup(STDERR_FILENO);
  assert(saved >= 0);
  assert(dup2(fileno(capture), STDERR_FILENO) >= 0);
  FuzzyContext ctx = {0};
  render_frame(state, &ctx);
  assert(dup2(saved, STDERR_FILENO) >= 0);
  close(saved);
  rewind(capture);
  size_t len = fread(out, 1, cap - 1, capture);
  assert(!ferror(capture) && feof(capture));
  out[len] = '\0';
  fclose(capture);
  assert(!state->dirty);
  return len;
}

/* Strip only well-formed CSI sequences, measuring terminal cells and rows. */
static void frame_text(const char *frame, char *out, int rows, int cols) {
  int row = 1, col = 0;
  while (*frame) {
    if (*frame == '\033') {
      assert(frame[1] == '[');
      frame += 2;
      while (*frame >= 0x20 && *frame <= 0x3f)
        frame++;
      assert(*frame >= 0x40 && *frame <= 0x7e);
      frame++;
    } else if (*frame == '\r') {
      col = 0;
      frame++;
    } else if (*frame == '\n') {
      assert(++row <= rows);
      *out++ = *frame++;
    } else {
      if ((unsigned char)*frame == 0xe2) {
        assert(memcmp(frame, "\xe2\x80\xa6", 3) == 0);
        memcpy(out, frame, 3);
        out += 3;
        frame += 3;
      } else {
        assert(*frame >= 0x20 && *frame <= 0x7e);
        *out++ = *frame++;
      }
      assert(++col < cols); /* Never print in the autowrap column. */
    }
  }
  *out = '\0';
}

static void test_frame_layout_and_resize(void) {
  AppState state;
  appstate_init(&state);
  const char *candidates[] = {"alpha", "beta", "gamma"};
  appstate_add_candidates(&state, candidates, 3);
  for (int i = 0; i < 3; i++)
    state.matches[i] = (MatchEntry){.index = i, .score = 0};
  state.match_count = 3;
  render_resize(&state, 24, 80);
  char frame[4096], plain[4096];
  capture_frame(&state, frame, sizeof(frame));
  frame_text(frame, plain, 24, 80);
  assert(strcmp(plain, " search\n alpha\n beta\n gamma") == 0);
  assert(strstr(frame, "\033[7malpha\033[0m") != NULL);
  assert(capture_frame(&state, frame, sizeof(frame)) == 0);

  strcpy(state.query.buf, "aa");
  state.query.len = 2;
  state.match_count = 1;
  state.dirty = true;
  capture_frame(&state, frame, sizeof(frame));
  frame_text(frame, plain, 24, 80);
  assert(strcmp(plain, " aa\n alpha") == 0);
  /* Ending bold must preserve selection through unmatched characters. */
  assert(strstr(frame, "\033[7m\033[1ma\033[22mlph\033[1ma\033[22m\033[0m"));

  state.match_count = 0;
  state.dirty = true;
  capture_frame(&state, frame, sizeof(frame));
  frame_text(frame, plain, 24, 80);
  assert(strcmp(plain, " aa\n No matches") == 0);

  state.match_count = 3;
  state.selected_idx = 2;
  render_resize(&state, 3, 80);
  assert(state.visible_rows == 1 && state.scroll_offset == 2);
  capture_frame(&state, frame, sizeof(frame));
  frame_text(frame, plain, 2, 80);
  assert(strstr(plain, "gamma") != NULL);

  memset(state.query.buf, 'a', QUERY_CAP - 1);
  state.query.len = QUERY_CAP - 1;
  state.query.buf[state.query.len] = '\0';
  for (int rows = 1; rows <= 4; rows++) {
    for (int cols = 1; cols <= 12; cols++) {
      render_resize(&state, rows, cols);
      capture_frame(&state, frame, sizeof(frame));
      frame_text(frame, plain, rows, cols);
      char cursor[32];
      snprintf(cursor, sizeof(cursor), "\033[%dG", cols > 1 ? cols : 1);
      assert(strstr(frame, cursor) != NULL);
    }
  }
  appstate_destroy(&state);

  appstate_init(&state);
  render_resize(&state, 24, 80);
  capture_frame(&state, frame, sizeof(frame));
  frame_text(frame, plain, 24, 80);
  assert(strcmp(plain, " search\n No items") == 0);
  appstate_destroy(&state);
}

static void test_inline_window_height(void) {
  assert(render_window_rows(1) == 1);
  assert(render_window_rows(3) == 2);
  assert(render_window_rows(11) == 10);
  assert(render_window_rows(200) == MAX_TUI_ROWS);
  assert(MAX_TUI_ROWS == 10);

  AppState state;
  appstate_init(&state);
  const char *candidates[] = {"c"};
  appstate_add_candidates(&state, candidates, 1);
  for (int i = 0; i < 50; i++)
    state.matches[i] = (MatchEntry){.index = 0, .score = 0};
  state.match_count = 50;
  render_resize(&state, 60, 80);
  assert(state.visible_rows == 9);

  char frame[8192], plain[8192];
  capture_frame(&state, frame, sizeof(frame));
  frame_text(frame, plain, MAX_TUI_ROWS, 80);
  /* Inline: no absolute positioning or alternate screen, and the cursor
   * returns from the last match row to the search line. */
  assert(strstr(frame, "\033[H") == NULL);
  assert(strstr(frame, "1049") == NULL);
  assert(strstr(frame, "\033[9A\033[2G") != NULL);
  appstate_destroy(&state);
  printf("  PASS: test_inline_window_height\n");
}

static void test_large_frame_keeps_cursor_restore(void) {
  AppState state;
  appstate_init(&state);
  char candidate[4096];
  memset(candidate, 'a', sizeof(candidate) - 1);
  candidate[sizeof(candidate) - 1] = '\0';
  const char *candidates[] = {candidate};
  appstate_add_candidates(&state, candidates, 1);
  for (int i = 0; i < MAX_TUI_ROWS - 1; i++)
    state.matches[i] = (MatchEntry){.index = 0, .score = 0};
  state.match_count = MAX_TUI_ROWS - 1;
  render_resize(&state, 24, 5000);
  char frame[100000], plain[100000];
  size_t len = capture_frame(&state, frame, sizeof(frame));
  assert(len > RENDER_BUF_SIZE);
  frame_text(frame, plain, 24, 5000);
  assert(strcmp(frame + len - 6, "\033[?25h") == 0);
  appstate_destroy(&state);
}

int main(void) {
  printf("=== Render Tests ===\n");
  test_init_zeroes_len();
  test_append_basic();
  test_append_truncates_at_capacity();
  test_appendf_basic();
  test_appendf_no_write_when_full();
  test_flush_writes_then_empties();
  test_flush_empty_is_noop();
  test_highlight_no_positions();
  test_highlight_single_run();
  test_highlight_multiple_runs();
  test_highlight_left_truncation();
  test_highlight_truncation_drops_positions();
  test_highlight_sanitizes_control_bytes();
  test_highlight_small_widths();
  test_frame_layout_and_resize();
  test_large_frame_keeps_cursor_restore();
  test_inline_window_height();
  printf("All render tests passed.\n");
  return 0;
}

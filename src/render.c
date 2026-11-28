#include "render.h"
#include "fuzzy.h"
#include "render_buf.h"
#include "state.h"

#include <string.h>
#include <unistd.h>

int render_window_rows(int term_rows) {
  int rows = term_rows - 1;
  if (rows > MAX_TUI_ROWS)
    rows = MAX_TUI_ROWS;
  return rows > 0 ? rows : 1;
}

void render_resize(AppState *state, int rows, int cols) {
  state->term_rows = rows > 0 ? rows : 1;
  state->term_cols = cols > 0 ? cols : 1;
  state->visible_rows = render_window_rows(state->term_rows) - 1;
  if (state->visible_rows < 1)
    state->visible_rows = 1;

  if (state->selected_idx < state->scroll_offset)
    state->scroll_offset = state->selected_idx;
  if (state->selected_idx >= state->scroll_offset + state->visible_rows)
    state->scroll_offset = state->selected_idx - state->visible_rows + 1;
  state->dirty = true;
}

void render_frame(AppState *state, FuzzyContext *fctx) {
  (void)fctx;
  if (!state->dirty)
    return;

  RenderBuf rb;
  rbuf_init(&rb);

  rbuf_append(&rb, "\033[?25l", 6);
  rbuf_append(&rb, "\r\033[0m\033[2K", 9);

  /* Leave the last column free to avoid terminal autowrap. */
  int width = state->term_cols - 2;
  if (width < 0)
    width = 0;
  int padding = state->term_cols > 1 ? 1 : 0;
  rbuf_append(&rb, " ", (size_t)padding);

  size_t query_len = state->query.len;
  if (query_len > (size_t)width)
    query_len = (size_t)width;
  if (state->query.len > 0) {
    rbuf_append(&rb, state->query.buf + state->query.len - query_len,
                query_len);
  } else {
    rbuf_append(&rb, "\033[2m", 4);
    rbuf_append(&rb, "search", (size_t)(width < 6 ? width : 6));
    rbuf_append(&rb, "\033[0m", 4);
  }

  int visible = state->visible_rows;
  if (render_window_rows(state->term_rows) < 2)
    visible = 0;
  size_t remaining = 0;
  if (state->scroll_offset >= 0 &&
      (size_t)state->scroll_offset < state->match_count)
    remaining = state->match_count - (size_t)state->scroll_offset;
  if (remaining > 0 && remaining < (size_t)visible)
    visible = (int)remaining;
  if (remaining == 0 && visible > 0)
    visible = 1;

  int lines_down = 0;
  for (int row = 0; row < visible; row++) {
    rbuf_append(&rb, "\r\n\033[2K", 6);
    lines_down++;
    rbuf_append(&rb, " ", (size_t)padding);

    if (remaining == 0) {
      const char *message = state->candidate_count == 0 ? "No items" : "No matches";
      size_t len = strlen(message);
      if (len > (size_t)width)
        len = (size_t)width;
      rbuf_append(&rb, "\033[2m", 4);
      rbuf_append(&rb, message, len);
      rbuf_append(&rb, "\033[0m", 4);
      break;
    }

    int match_idx = state->scroll_offset + row;
    MatchEntry *me = &state->matches[match_idx];
    const Candidate *c = appstate_candidate(state, (size_t)me->index);
    size_t positions[QUERY_CAP];
    int pos_count = 0;
    if (state->query.len > 0) {
      pos_count = fuzzy_match_positions_greedy(
          state->query.buf, state->query.len, c->text, c->len,
          positions, QUERY_CAP);
    }

    /* Reserve a complete row, bold runs, and cursor cleanup. */
    if (rb.len + c->len + (size_t)pos_count * 9 + 256 > RENDER_BUF_SIZE)
      rbuf_flush(&rb, STDERR_FILENO);

    if (match_idx == state->selected_idx)
      rbuf_append(&rb, "\033[7m", 4);
    rbuf_append_highlighted(&rb, c->text, c->len, positions, pos_count,
                            width, c->len > width);
    rbuf_append(&rb, "\033[0m", 4);
  }

  rbuf_append(&rb, "\033[J", 3);
  /* Return to the window's first line using relative movement only. */
  if (lines_down > 0)
    rbuf_appendf(&rb, "\033[%dA", lines_down);
  rbuf_appendf(&rb, "\033[%zuG", query_len + (size_t)padding + 1);
  rbuf_append(&rb, "\033[?25h", 6);
  rbuf_flush(&rb, STDERR_FILENO);
  state->dirty = false;
}

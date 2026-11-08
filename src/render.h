#ifndef RENDER_H
#define RENDER_H

#include "fuzzy.h"
#include "state.h"

/* Inline window height (search line + match rows) */
#define MAX_TUI_ROWS 10

/* Window height for a terminal with `term_rows` rows. One terminal row is
 * kept for the line the cursor was on when the window opened. */
int render_window_rows(int term_rows);

/* Update the viewport and keep the selected row visible after a resize. */
void render_resize(AppState *state, int rows, int cols);

/* Render the current state to stderr as an inline window. The cursor must be
 * on the window's first line; it is left there, at the query cursor column.
 * Only draws if state->dirty is true; clears dirty flag after render.
 * fctx is kept in the signature for renderer/scorer API stability. */
void render_frame(AppState *state, FuzzyContext *fctx);

#endif /* RENDER_H */

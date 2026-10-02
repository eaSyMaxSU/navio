#ifndef RENDER_H
#define RENDER_H

#include "fuzzy.h"
#include "state.h"

/* Maximum TUI rows (prompt + match rows) */
#define MAX_TUI_ROWS 20

/* Update the viewport and keep the selected row visible after a resize. */
void render_resize(AppState *state, int rows, int cols);

/* Render the current state to stderr.
 * Only draws if state->dirty is true; clears dirty flag after render.
 * fctx is kept in the signature for renderer/scorer API stability. */
void render_frame(AppState *state, FuzzyContext *fctx);

#endif /* RENDER_H */

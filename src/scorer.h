#ifndef SCORER_H
#define SCORER_H

#include "state.h"

/* Scorer thread entry point. arg is AppState *. */
void *scorer_thread_fn(void *arg);

/* Signal the scorer that the query has changed. Caller MUST hold
 * scorer_mutex. */
void scorer_signal_locked(AppState *state);

/* Convenience: lock + signal + unlock. */
void scorer_kick(AppState *state);

/* Swap published scoring results into state->matches. Main thread only. */
void scorer_consume_results(AppState *state);

#endif /* SCORER_H */

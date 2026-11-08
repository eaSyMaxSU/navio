#include "args.h"
#include "arena.h"
#include "fs_scanner.h"
#include "fuzzy.h"
#include "input.h"
#include "render.h"
#include "scorer.h"
#include "state.h"
#include "terminal.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

#define STDIN_BATCH_SIZE 512
#define STDIN_LINE_CAP 4096

/* ------------------------------------------------------------------ */
/*  Pipe mode: read candidates from stdin                               */
/* ------------------------------------------------------------------ */

static bool load_from_stdin(AppState *state) {
  char *line = NULL;
  size_t line_cap = 0;
  ssize_t len;

  const char *batch[STDIN_BATCH_SIZE];
  char (*batch_buf)[STDIN_LINE_CAP] = malloc(STDIN_BATCH_SIZE * STDIN_LINE_CAP);
  if (!batch_buf) {
    fprintf(stderr, "navio: out of memory (stdin buffer)\n");
    return false;
  }
  size_t batch_count = 0;
  size_t truncated = 0;

  while ((len = getline(&line, &line_cap, stdin)) > 0) {
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
      line[--len] = '\0';

    if (len == 0)
      continue;

    if ((size_t)len >= STDIN_LINE_CAP) {
      truncated++;
      len = STDIN_LINE_CAP - 1;
      line[len] = '\0';
    }

    memcpy(batch_buf[batch_count], line, (size_t)len + 1);
    batch[batch_count] = batch_buf[batch_count];
    batch_count++;

    if (batch_count == STDIN_BATCH_SIZE) {
      appstate_add_candidates(state, batch, batch_count);
      batch_count = 0;
    }
  }

  if (batch_count > 0)
    appstate_add_candidates(state, batch, batch_count);

  free(line);
  free(batch_buf);

  if (truncated > 0)
    state->scan_errors += truncated;

  if (truncated > 0)
    fprintf(stderr, "navio: %zu input line%s exceeded %d bytes and were"
                    " truncated\n",
            truncated, truncated == 1 ? "" : "s", STDIN_LINE_CAP - 1);

  /* Reopen stdin from /dev/tty for interactive input */
  FILE *tty = fopen("/dev/tty", "r");
  if (!tty) {
    fprintf(stderr, "navio: no controlling tty for interactive input\n");
    return false;
  }

  if (dup2(fileno(tty), STDIN_FILENO) < 0) {
    fprintf(stderr, "navio: failed to reopen stdin from /dev/tty\n");
    fclose(tty);
    return false;
  }
  fclose(tty);
  return true;
}

static bool validate_root_dir(const char *root_path) {
  struct stat root_st;
  if (stat(root_path, &root_st) != 0) {
    fprintf(stderr, "navio: cannot stat '%s'\n", root_path);
    return false;
  }
  if (!S_ISDIR(root_st.st_mode)) {
    fprintf(stderr, "navio: '%s' is not a directory\n", root_path);
    return false;
  }

  DIR *root_dir = opendir(root_path);
  if (!root_dir) {
    fprintf(stderr, "navio: cannot open directory '%s'\n", root_path);
    return false;
  }
  closedir(root_dir);
  return true;
}

/* ------------------------------------------------------------------ */
/*  Cleanup helper                                                      */
/* ------------------------------------------------------------------ */

static void shutdown_app(AppState *state, FuzzyContext *fctx) {
  pthread_mutex_lock(&state->scorer_mutex);
  state->scorer_stop = true;
  pthread_mutex_unlock(&state->scorer_mutex);
  scorer_kick(state);
  pthread_join(state->scorer_tid, NULL);
  fuzzy_ctx_destroy(fctx);
  appstate_destroy(state);
}

/* ------------------------------------------------------------------ */
/*  Main event loop                                                     */
/* ------------------------------------------------------------------ */

int main(int argc, char **argv) {
  const char *directory_path;

  switch (args_parse(argc, argv, &directory_path)) {
  case ARGS_OK:
    break;
  case ARGS_HELP:
    return 0;
  case ARGS_ERROR:
    return 2;
  }

  if (!directory_path && isatty(STDIN_FILENO)) {
    fprintf(stderr, "navio: expected piped candidates or -dir <path>\n");
    args_print_usage(stderr);
    return 2;
  }

  AppState state;
  appstate_init(&state);

  if (!directory_path) {
    if (!load_from_stdin(&state)) {
      appstate_destroy(&state);
      return 2;
    }
  } else {
    if (!validate_root_dir(directory_path)) {
      appstate_destroy(&state);
      return 2;
    }

    if (!fs_load_directories(&state, directory_path)) {
      appstate_destroy(&state);
      return 2;
    }
  }

  terminal_enable_raw();
  WinSize ws = terminal_get_size();
  render_resize(&state, ws.rows, ws.cols);
  terminal_begin_inline(render_window_rows(ws.rows));

  FuzzyContext fctx = fuzzy_ctx_create();

  if (pthread_create(&state.scorer_tid, NULL, scorer_thread_fn, &state) != 0) {
    fprintf(stderr, "navio: failed to create scorer thread\n");
    terminal_disable_raw();
    fuzzy_ctx_destroy(&fctx);
    appstate_destroy(&state);
    return 2;
  }

  scorer_kick(&state);
  state.dirty = true;
  render_frame(&state, &fctx);

  int exit_code = 1; /* default: cancelled */

  while (state.running) {
    if (terminal_resize_pending()) {
      ws = terminal_get_size();
      render_resize(&state, ws.rows, ws.cols);
    }

    scorer_consume_results(&state);

    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    struct timeval tv = {.tv_sec = 0, .tv_usec = 16000};

    int ready = select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv);
    if (ready < 0) {
      if (errno == EINTR)
        continue;
      break;
    }

    if (ready > 0) {
      KeyEvent key = input_read_key(STDIN_FILENO);

      switch (key.type) {
      case KEY_NONE:
        break;

      case KEY_CTRL_C:
      case KEY_ESC:
        state.running = false;
        break;

      case KEY_ENTER:
        state.running = false;
        if (state.match_count > 0) {
          int idx = state.matches[state.selected_idx].index;
          const char *selected = appstate_candidate(&state, (size_t)idx)->text;
          terminal_disable_raw();
          printf("%s\n", selected);
          fflush(stdout);
          exit_code = 0;
        }
        break;

      case KEY_BACKSPACE:
      case KEY_CTRL_H:
        pthread_mutex_lock(&state.scorer_mutex);
        if (state.query.len > 0) {
          state.query.len--;
          state.query.buf[state.query.len] = '\0';
          scorer_signal_locked(&state);
          state.dirty = true;
        }
        pthread_mutex_unlock(&state.scorer_mutex);
        break;

      case KEY_CTRL_U:
        pthread_mutex_lock(&state.scorer_mutex);
        state.query.len = 0;
        state.query.buf[0] = '\0';
        scorer_signal_locked(&state);
        state.dirty = true;
        pthread_mutex_unlock(&state.scorer_mutex);
        break;

      case KEY_CTRL_W: {
        pthread_mutex_lock(&state.scorer_mutex);
        while (state.query.len > 0 &&
               state.query.buf[state.query.len - 1] == ' ')
          state.query.len--;
        while (state.query.len > 0 &&
               state.query.buf[state.query.len - 1] != ' ' &&
               state.query.buf[state.query.len - 1] != '/')
          state.query.len--;
        state.query.buf[state.query.len] = '\0';
        scorer_signal_locked(&state);
        state.dirty = true;
        pthread_mutex_unlock(&state.scorer_mutex);
        break;
      }

      case KEY_UP:
      case KEY_CTRL_P:
        if (state.match_count > 0) {
          state.selected_idx--;
          if (state.selected_idx < 0)
            state.selected_idx = (int)state.match_count - 1;
          if (state.selected_idx < state.scroll_offset)
            state.scroll_offset = state.selected_idx;
          if (state.selected_idx >= state.scroll_offset + state.visible_rows)
            state.scroll_offset = state.selected_idx - state.visible_rows + 1;
          state.dirty = true;
        }
        break;

      case KEY_DOWN:
      case KEY_CTRL_N:
        if (state.match_count > 0) {
          state.selected_idx++;
          if ((size_t)state.selected_idx >= state.match_count)
            state.selected_idx = 0;
          if (state.selected_idx < state.scroll_offset)
            state.scroll_offset = state.selected_idx;
          if (state.selected_idx >= state.scroll_offset + state.visible_rows)
            state.scroll_offset = state.selected_idx - state.visible_rows + 1;
          state.dirty = true;
        }
        break;

      default:
        if (key.ch >= 0x20 && key.ch <= 0x7E) {
          pthread_mutex_lock(&state.scorer_mutex);
          if (state.query.len < QUERY_CAP - 1) {
            state.query.buf[state.query.len++] = key.ch;
            state.query.buf[state.query.len] = '\0';
            scorer_signal_locked(&state);
            state.dirty = true;
          }
          pthread_mutex_unlock(&state.scorer_mutex);
        }
        break;
      }
    }

    render_frame(&state, &fctx);
  }

  terminal_disable_raw();
  shutdown_app(&state, &fctx);
  return exit_code;
}

#include "args.h"
#include "arena.h"
#include "fs_scanner.h"
#include "input.h"
#include "render.h"
#include "scorer.h"
#include "state.h"
#include "terminal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

#define STDIN_READ_CHUNK 65536
#define STDIN_LINE_CAP 4096

/* ------------------------------------------------------------------ */
/*  Pipe mode: read candidates from stdin                               */
/* ------------------------------------------------------------------ */

static void emit_stdin_line(AppState *state, const char *p, size_t len,
                            size_t *truncated) {
  while (len > 0 && p[len - 1] == '\r')
    len--;
  if (len == 0)
    return;
  if (len >= STDIN_LINE_CAP) {
    (*truncated)++;
    len = STDIN_LINE_CAP - 1;
  }
  appstate_add_candidate_len(state, p, len);
}

static bool load_from_stdin(AppState *state) {
  char *read_buf = malloc(STDIN_READ_CHUNK);
  if (!read_buf) {
    fprintf(stderr, "navio: out of memory (stdin buffer)\n");
    return false;
  }

  char carry[STDIN_LINE_CAP];
  size_t carry_len = 0;
  bool line_truncating = false;
  size_t truncated = 0;

  for (;;) {
    ssize_t n = read(STDIN_FILENO, read_buf, STDIN_READ_CHUNK);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      break;
    }
    if (n == 0)
      break;

    const char *p = read_buf;
    const char *end = read_buf + n;

    while (p < end) {
      const char *nl = memchr(p, '\n', (size_t)(end - p));
      if (carry_len == 0 && !line_truncating && nl != NULL) {
        /* Fast path: complete line inside read_buf with zero intermediate copy. */
        emit_stdin_line(state, p, (size_t)(nl - p), &truncated);
        p = nl + 1;
        continue;
      }

      const char *seg_end = nl ? nl : end;
      size_t seg_len = (size_t)(seg_end - p);

      if (!line_truncating) {
        size_t space = (STDIN_LINE_CAP - 1) - carry_len;
        if (seg_len <= space) {
          memcpy(carry + carry_len, p, seg_len);
          carry_len += seg_len;
        } else {
          if (space > 0) {
            memcpy(carry + carry_len, p, space);
            carry_len += space;
          }
          /* Only mark truncated if a non-CR byte spills past STDIN_LINE_CAP-1. */
          for (size_t k = space; k < seg_len; k++) {
            if (p[k] != '\r') {
              line_truncating = true;
              break;
            }
          }
        }
      }

      if (nl) {
        if (line_truncating) {
          truncated++;
          appstate_add_candidate_len(state, carry, STDIN_LINE_CAP - 1);
        } else {
          emit_stdin_line(state, carry, carry_len, &truncated);
        }
        carry_len = 0;
        line_truncating = false;
        p = nl + 1;
      } else {
        p = end;
      }
    }
  }

  if (line_truncating) {
    truncated++;
    appstate_add_candidate_len(state, carry, STDIN_LINE_CAP - 1);
  } else if (carry_len > 0) {
    emit_stdin_line(state, carry, carry_len, &truncated);
  }

  free(read_buf);

  if (truncated > 0) {
    state->scan_errors += truncated;
    fprintf(stderr, "navio: %zu input line%s exceeded %d bytes and were"
                    " truncated\n",
            truncated, truncated == 1 ? "" : "s", STDIN_LINE_CAP - 1);
  }

  /* Reopen stdin from /dev/tty for interactive input. */
  int tty_fd = open("/dev/tty", O_RDONLY);
  if (tty_fd < 0) {
    fprintf(stderr, "navio: no controlling tty for interactive input\n");
    return false;
  }

  if (dup2(tty_fd, STDIN_FILENO) < 0) {
    fprintf(stderr, "navio: failed to reopen stdin from /dev/tty\n");
    close(tty_fd);
    return false;
  }
  close(tty_fd);
  return true;
}

static bool load_from_dir(AppState *state, const char *root_path) {
  DIR *d = opendir(root_path);
  if (!d) {
    struct stat root_st;
    if (stat(root_path, &root_st) != 0)
      fprintf(stderr, "navio: cannot stat '%s'\n", root_path);
    else if (!S_ISDIR(root_st.st_mode))
      fprintf(stderr, "navio: '%s' is not a directory\n", root_path);
    else
      fprintf(stderr, "navio: cannot open directory '%s'\n", root_path);
    return false;
  }

  bool ok = fs_load_from_dir(state, d);
  closedir(d);
  return ok;
}

static bool populate_initial_matches(AppState *state) {
  size_t total = state->candidate_count;
  if (total == 0) {
    state->match_count = 0;
    return true;
  }

  if (total > state->match_cap) {
    if (total > ((size_t)-1) / sizeof(MatchEntry)) {
      fprintf(stderr, "navio: out of memory (initial matches)\n");
      return false;
    }
    MatchEntry *tmp = realloc(state->matches, total * sizeof(MatchEntry));
    if (!tmp) {
      fprintf(stderr, "navio: out of memory (initial matches)\n");
      return false;
    }
    state->matches = tmp;
    state->match_cap = total;
  }

  for (size_t i = 0; i < total; i++) {
    state->matches[i].index = (int)i;
    state->matches[i].score = 0;
  }
  state->match_count = total;
  return true;
}

static bool stdin_has_pending_byte(void) {
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(STDIN_FILENO, &fds);
  struct timeval tv = {.tv_sec = 0, .tv_usec = 0};
  return select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) > 0;
}

/* ------------------------------------------------------------------ */
/*  Cleanup helper                                                      */
/* ------------------------------------------------------------------ */

static void shutdown_app(AppState *state) {
  terminal_set_wakeup_fd(-1);
  pthread_mutex_lock(&state->scorer_mutex);
  state->scorer_stop = true;
  pthread_mutex_unlock(&state->scorer_mutex);
  scorer_kick(state);
  pthread_join(state->scorer_tid, NULL);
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
    if (!load_from_dir(&state, directory_path)) {
      appstate_destroy(&state);
      return 2;
    }
  }

  if (!populate_initial_matches(&state)) {
    appstate_destroy(&state);
    return 2;
  }

  terminal_enable_raw();
  terminal_set_wakeup_fd(state.wakeup_pipe[1]);
  WinSize ws = terminal_get_size();
  render_resize(&state, ws.rows, ws.cols);
  terminal_begin_inline(render_window_rows(ws.rows));

  /* Paint the populated initial view before spawning the scorer thread. */
  state.dirty = true;
  render_frame(&state, NULL);

  if (pthread_create(&state.scorer_tid, NULL, scorer_thread_fn, &state) != 0) {
    fprintf(stderr, "navio: failed to create scorer thread\n");
    terminal_set_wakeup_fd(-1);
    terminal_disable_raw();
    appstate_destroy(&state);
    return 2;
  }

  int exit_code = 1; /* default: cancelled */

  while (state.running) {
    if (terminal_resize_pending()) {
      ws = terminal_get_size();
      render_resize(&state, ws.rows, ws.cols);
    }

    scorer_consume_results(&state);
    render_frame(&state, NULL);

    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    int max_fd = STDIN_FILENO;
    int wake_fd = state.wakeup_pipe[0];
    if (wake_fd >= 0) {
      FD_SET(wake_fd, &fds);
      if (wake_fd > max_fd)
        max_fd = wake_fd;
    }

    struct timeval fallback_tv = {.tv_sec = 0, .tv_usec = 16000};
    int ready = select(max_fd + 1, &fds, NULL, NULL,
                       wake_fd >= 0 ? NULL : &fallback_tv);
    if (ready < 0) {
      if (errno == EINTR)
        continue;
      break;
    }

    if (wake_fd >= 0 && FD_ISSET(wake_fd, &fds))
      appstate_wakeup_drain(&state);

    if (ready > 0 && FD_ISSET(STDIN_FILENO, &fds)) {
      bool query_changed = false;
      int burst = 0;

      do {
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
            const char *selected =
                appstate_candidate(&state, (size_t)idx)->text;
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
            query_changed = true;
            state.dirty = true;
          }
          pthread_mutex_unlock(&state.scorer_mutex);
          break;

        case KEY_CTRL_U:
          pthread_mutex_lock(&state.scorer_mutex);
          if (state.query.len > 0) {
            state.query.len = 0;
            state.query.buf[0] = '\0';
            query_changed = true;
            state.dirty = true;
          }
          pthread_mutex_unlock(&state.scorer_mutex);
          break;

        case KEY_CTRL_W:
          pthread_mutex_lock(&state.scorer_mutex);
          if (state.query.len > 0) {
            while (state.query.len > 0 &&
                   state.query.buf[state.query.len - 1] == ' ')
              state.query.len--;
            while (state.query.len > 0 &&
                   state.query.buf[state.query.len - 1] != ' ' &&
                   state.query.buf[state.query.len - 1] != '/')
              state.query.len--;
            state.query.buf[state.query.len] = '\0';
            query_changed = true;
            state.dirty = true;
          }
          pthread_mutex_unlock(&state.scorer_mutex);
          break;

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
              query_changed = true;
              state.dirty = true;
            }
            pthread_mutex_unlock(&state.scorer_mutex);
          }
          break;
        }

        burst++;
      } while (state.running && burst < 64 && stdin_has_pending_byte());

      if (query_changed && state.running)
        scorer_kick(&state);
    }
  }

  terminal_disable_raw();
  shutdown_app(&state);
  return exit_code;
}

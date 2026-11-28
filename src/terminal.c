#include "terminal.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

static struct termios original_termios;
static volatile sig_atomic_t raw_mode_enabled = 0;
static volatile sig_atomic_t resize_flag = 0;
static volatile sig_atomic_t inline_active = 0;
static volatile sig_atomic_t wakeup_fd = -1;
static int atexit_registered = 0;

static void sigwinch_handler(int sig) {
  (void)sig;
  int saved_errno = errno;
  resize_flag = 1;
  int fd = (int)wakeup_fd;
  if (fd >= 0) {
    char b = 1;
    ssize_t unused = write(fd, &b, 1);
    (void)unused;
  }
  errno = saved_errno;
}

void terminal_set_wakeup_fd(int fd) { wakeup_fd = (sig_atomic_t)fd; }

static int retry_tcsetattr(int fd, int when, const struct termios *tio) {
  int r;
  do {
    r = tcsetattr(fd, when, tio);
  } while (r < 0 && errno == EINTR);
  return r;
}

static void retry_write(int fd, const void *buf, size_t len) {
  const char *p = buf;
  size_t off = 0;
  while (off < len) {
    ssize_t n = write(fd, p + off, len - off);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      return;
    }
    off += (size_t)n;
  }
}

static void signal_cleanup(int sig) {
  /* Async-signal-safe: tcsetattr, write, signal, raise are all listed in
   * POSIX as safe. raw_mode_enabled is sig_atomic_t. */
  terminal_disable_raw();
  signal(sig, SIG_DFL);
  raise(sig);
}

void terminal_enable_raw(void) {
  if (raw_mode_enabled)
    return;

  if (tcgetattr(STDIN_FILENO, &original_termios) < 0) {
    perror("navio: tcgetattr");
    exit(2);
  }

  struct termios raw = original_termios;
  raw.c_iflag &= ~(unsigned long)(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
  raw.c_oflag &= ~(unsigned long)(OPOST);
  raw.c_cflag |= (unsigned long)(CS8);
  raw.c_lflag &= ~(unsigned long)(ECHO | ICANON | IEXTEN | ISIG);
  raw.c_cc[VMIN] = 0;
  raw.c_cc[VTIME] = 0;

  if (retry_tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) < 0) {
    perror("navio: tcsetattr");
    exit(2);
  }

  raw_mode_enabled = 1;

  if (!atexit_registered) {
    atexit(terminal_disable_raw);
    atexit_registered = 1;
  }

  struct sigaction sa;
  sa.sa_handler = sigwinch_handler;
  sa.sa_flags = SA_RESTART;
  sigemptyset(&sa.sa_mask);
  if (sigaction(SIGWINCH, &sa, NULL) < 0)
    perror("navio: sigaction(SIGWINCH)");

  /* Cleanup handlers. signal() returns SIG_ERR on failure; we report
   * but do not abort — the binary still runs, just without graceful
   * terminal restore on signal. */
  if (signal(SIGTERM, signal_cleanup) == SIG_ERR)
    perror("navio: signal(SIGTERM)");
  if (signal(SIGQUIT, signal_cleanup) == SIG_ERR)
    perror("navio: signal(SIGQUIT)");
  if (signal(SIGSEGV, signal_cleanup) == SIG_ERR)
    perror("navio: signal(SIGSEGV)");
  if (signal(SIGBUS, signal_cleanup) == SIG_ERR)
    perror("navio: signal(SIGBUS)");
  if (signal(SIGPIPE, SIG_IGN) == SIG_ERR)
    perror("navio: signal(SIGPIPE)");
}

void terminal_begin_inline(int height) {
  if (!raw_mode_enabled || inline_active)
    return;
  if (height < 1)
    height = 1;

  /* Line feeds scroll the screen when needed so `height` lines exist below
   * the cursor line; moving back up keeps the original column. Then save
   * the origin and place the cursor at the start of the window's first
   * line, directly below the origin. */
  char buf[64];
  int len = 0;
  for (int i = 0; i < height && len < (int)sizeof(buf) - 24; i++)
    buf[len++] = '\n';
  len += snprintf(buf + len, sizeof(buf) - (size_t)len,
                  "\033[%dA\0337\033[B\r", len);
  retry_write(STDERR_FILENO, buf, (size_t)len);
  inline_active = 1;
}

void terminal_disable_raw(void) {
  if (!raw_mode_enabled)
    return;
  if (inline_active) {
    /* Restore the origin, clear the window below it, and return. */
    static const char clear_window[] = "\0338\033[B\r\033[0m\033[J\0338";
    retry_write(STDERR_FILENO, clear_window, sizeof(clear_window) - 1);
    inline_active = 0;
  }
  retry_write(STDERR_FILENO, "\033[?25h", 6);    /* Show cursor */
  retry_tcsetattr(STDIN_FILENO, TCSAFLUSH, &original_termios);
  raw_mode_enabled = 0;
}

WinSize terminal_get_size(void) {
  struct winsize ws;
  WinSize size = {.rows = 24, .cols = 80};

  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 ||
      ioctl(STDERR_FILENO, TIOCGWINSZ, &ws) == 0) {
    if (ws.ws_row > 0)
      size.rows = ws.ws_row;
    if (ws.ws_col > 0)
      size.cols = ws.ws_col;
  }

  return size;
}

int terminal_resize_pending(void) {
  if (resize_flag) {
    resize_flag = 0;
    return 1;
  }
  return 0;
}

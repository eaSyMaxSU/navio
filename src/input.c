#include "input.h"

#include <sys/select.h>
#include <unistd.h>

/* Read one byte with a millisecond timeout. Returns the byte read, or
 * -1 on timeout/error. */
static int read_byte_timeout(int fd, int timeout_ms) {
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(fd, &fds);

  struct timeval tv;
  tv.tv_sec = timeout_ms / 1000;
  tv.tv_usec = (timeout_ms % 1000) * 1000;

  int ret = select(fd + 1, &fds, NULL, NULL, &tv);
  if (ret <= 0)
    return -1;

  unsigned char c;
  ssize_t n = read(fd, &c, 1);
  if (n != 1)
    return -1;

  return c;
}

/* True for a CSI "final byte" (in the 0x40-0x7E range, per ECMA-48). */
static int is_csi_final(int c) { return c >= 0x40 && c <= 0x7E; }

/* Parse a CSI sequence after ESC '['.
 *
 * Handles arrow keys (CSI A/B/C/D) and Delete (CSI 3 ~). All other CSI
 * sequences are drained to the ECMA-48 final byte (0x40-0x7E) and
 * reported as KEY_NONE so their trailing bytes do not leak into the
 * query stream. */
static KeyEvent parse_csi(int fd) {
  KeyEvent ev = {.type = KEY_NONE, .ch = 0};

  int c = read_byte_timeout(fd, 50);
  if (c < 0)
    return ev;

  switch (c) {
  case 'A':
    ev.type = KEY_UP;
    return ev;
  case 'B':
    ev.type = KEY_DOWN;
    return ev;
  case 'C':
    ev.type = KEY_RIGHT;
    return ev;
  case 'D':
    ev.type = KEY_LEFT;
    return ev;
  case '3': {
    int t = read_byte_timeout(fd, 50);
    if (t == '~') {
      ev.type = KEY_DELETE;
      return ev;
    }
    /* Fall through to draining if 3 was the start of a longer sequence. */
    while (t >= 0 && !is_csi_final(t))
      t = read_byte_timeout(fd, 50);
    return ev;
  }
  }

  /* Unknown leading byte: if it's already a final byte we're done,
   * otherwise drain to the final byte. */
  if (is_csi_final(c))
    return ev;

  int next;
  while ((next = read_byte_timeout(fd, 50)) >= 0) {
    if (is_csi_final(next))
      return ev;
  }
  return ev;
}

KeyEvent input_read_key(int fd) {
  KeyEvent ev = {.type = KEY_NONE, .ch = 0};

  unsigned char c;
  ssize_t n = read(fd, &c, 1);
  if (n != 1)
    return ev;

  /* ESC (0x1B): standalone press, or the start of an escape sequence
   * such as an arrow key. */
  if (c == 0x1B) {
    int next = read_byte_timeout(fd, 50);
    if (next == '[')
      return parse_csi(fd);
    ev.type = KEY_ESC;
    return ev;
  }

  /* Other C0 control characters (0x01 - 0x1A). */
  if (c <= 0x1A) {
    switch (c) {
    case 0x03:
      ev.type = KEY_CTRL_C;
      break;
    case 0x08:
      ev.type = KEY_CTRL_H;
      break;
    case 0x09:
      ev.type = KEY_TAB;
      break;
    case 0x0A: /* LF */
    case 0x0D: /* CR */
      ev.type = KEY_ENTER;
      break;
    case 0x0E:
      ev.type = KEY_CTRL_N;
      break;
    case 0x10:
      ev.type = KEY_CTRL_P;
      break;
    case 0x15:
      ev.type = KEY_CTRL_U;
      break;
    case 0x17:
      ev.type = KEY_CTRL_W;
      break;
    default:
      break;
    }
    return ev;
  }

  /* Backspace */
  if (c == 0x7F) {
    ev.type = KEY_BACKSPACE;
    return ev;
  }

  /* Printable ASCII (0x20 - 0x7E) */
  if (c >= 0x20 && c <= 0x7E) {
    ev.type = (KeyType)c;
    ev.ch = (char)c;
    return ev;
  }

  /* Non-ASCII bytes (0x80-0xFF) — discard */
  return ev;
}

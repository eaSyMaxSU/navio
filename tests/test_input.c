#include "../src/input.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Drive input_read_key by piping bytes through a real fd. */
typedef struct {
  int read_fd;
  int write_fd;
} Pipe;

static Pipe make_pipe(void) {
  int fds[2];
  assert(pipe(fds) == 0);
  /* Non-blocking on the read side isn't necessary; input_read_key uses
   * select() with a timeout internally. */
  Pipe p = {.read_fd = fds[0], .write_fd = fds[1]};
  return p;
}

static void close_pipe(Pipe *p) {
  close(p->read_fd);
  close(p->write_fd);
}

static void send_bytes(int fd, const char *bytes, size_t n) {
  ssize_t w = write(fd, bytes, n);
  (void)w;
}

static KeyEvent read_via_pipe(const char *bytes, size_t n) {
  Pipe p = make_pipe();
  send_bytes(p.write_fd, bytes, n);
  KeyEvent ev = input_read_key(p.read_fd);
  close_pipe(&p);
  return ev;
}

static void test_printable_ascii(void) {
  KeyEvent ev = read_via_pipe("a", 1);
  assert(ev.ch == 'a');
  printf("  PASS: test_printable_ascii\n");
}

static void test_enter_cr(void) {
  KeyEvent ev = read_via_pipe("\r", 1);
  assert(ev.type == KEY_ENTER);
  printf("  PASS: test_enter_cr\n");
}

static void test_enter_lf(void) {
  KeyEvent ev = read_via_pipe("\n", 1);
  assert(ev.type == KEY_ENTER);
  printf("  PASS: test_enter_lf\n");
}

static void test_ctrl_c(void) {
  KeyEvent ev = read_via_pipe("\x03", 1);
  assert(ev.type == KEY_CTRL_C);
  printf("  PASS: test_ctrl_c\n");
}

static void test_ctrl_combos(void) {
  assert(read_via_pipe("\x08", 1).type == KEY_CTRL_H);
  assert(read_via_pipe("\x09", 1).type == KEY_TAB);
  assert(read_via_pipe("\x0e", 1).type == KEY_CTRL_N);
  assert(read_via_pipe("\x10", 1).type == KEY_CTRL_P);
  assert(read_via_pipe("\x15", 1).type == KEY_CTRL_U);
  assert(read_via_pipe("\x17", 1).type == KEY_CTRL_W);
  printf("  PASS: test_ctrl_combos\n");
}

static void test_backspace_7f(void) {
  KeyEvent ev = read_via_pipe("\x7f", 1);
  assert(ev.type == KEY_BACKSPACE);
  printf("  PASS: test_backspace_7f\n");
}

static void test_arrow_up(void) {
  KeyEvent ev = read_via_pipe("\x1b[A", 3);
  assert(ev.type == KEY_UP);
  printf("  PASS: test_arrow_up\n");
}

static void test_arrow_down(void) {
  KeyEvent ev = read_via_pipe("\x1b[B", 3);
  assert(ev.type == KEY_DOWN);
  printf("  PASS: test_arrow_down\n");
}

static void test_arrow_left_right(void) {
  assert(read_via_pipe("\x1b[D", 3).type == KEY_LEFT);
  assert(read_via_pipe("\x1b[C", 3).type == KEY_RIGHT);
  printf("  PASS: test_arrow_left_right\n");
}

static void test_delete_key(void) {
  KeyEvent ev = read_via_pipe("\x1b[3~", 4);
  assert(ev.type == KEY_DELETE);
  printf("  PASS: test_delete_key\n");
}

/* Standalone ESC (no following byte before timeout) exits navio. */
static void test_standalone_esc(void) {
  KeyEvent ev = read_via_pipe("\x1b", 1);
  assert(ev.type == KEY_ESC);
  printf("  PASS: test_standalone_esc\n");
}

/* Unknown CSI sequences must be drained to the ECMA-48 final byte so
 * trailing parameter bytes do not leak back into the query. */
static void test_unknown_csi_is_drained(void) {
  /* CSI 200~ (bracketed-paste start) followed by 'a': the first read
   * must consume the whole CSI, and the second must recover the 'a'. */
  Pipe p = make_pipe();
  send_bytes(p.write_fd, "\x1b[200~a", 7);
  KeyEvent first = input_read_key(p.read_fd);
  KeyEvent second = input_read_key(p.read_fd);
  close_pipe(&p);
  assert(first.type == KEY_NONE);
  assert(second.ch == 'a');
  printf("  PASS: test_unknown_csi_is_drained\n");
}

/* Non-ASCII bytes are dropped silently. */
static void test_high_bit_dropped(void) {
  KeyEvent ev = read_via_pipe("\xc3", 1);
  assert(ev.type == KEY_NONE);
  printf("  PASS: test_high_bit_dropped\n");
}

int main(void) {
  printf("=== Input Tests ===\n");
  test_printable_ascii();
  test_enter_cr();
  test_enter_lf();
  test_ctrl_c();
  test_ctrl_combos();
  test_backspace_7f();
  test_arrow_up();
  test_arrow_down();
  test_arrow_left_right();
  test_delete_key();
  test_standalone_esc();
  test_unknown_csi_is_drained();
  test_high_bit_dropped();
  printf("All input tests passed.\n");
  return 0;
}

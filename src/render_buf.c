#include "render_buf.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void rbuf_init(RenderBuf *rb) { rb->len = 0; }

void rbuf_append(RenderBuf *rb, const char *s, size_t n) {
  if (rb->len + n > RENDER_BUF_SIZE)
    n = RENDER_BUF_SIZE - rb->len;
  memcpy(rb->buf + rb->len, s, n);
  rb->len += n;
}

void rbuf_appendf(RenderBuf *rb, const char *fmt, ...) {
  if (rb->len >= RENDER_BUF_SIZE)
    return;

  size_t remaining = RENDER_BUF_SIZE - rb->len;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(rb->buf + rb->len, remaining, fmt, ap);
  va_end(ap);
  if (n < 0)
    return;

  size_t written = (size_t)n;
  if (written >= remaining)
    rb->len = RENDER_BUF_SIZE;
  else
    rb->len += written;
}

void rbuf_flush(RenderBuf *rb, int fd) {
  size_t off = 0;
  while (off < rb->len) {
    ssize_t n = write(fd, rb->buf + off, rb->len - off);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      break;
    }
    off += (size_t)n;
  }
  rb->len = 0;
}

static void rbuf_append_display_char(RenderBuf *rb, unsigned char c) {
  if (c >= 0x20 && c <= 0x7e)
    rbuf_append(rb, (const char *)&c, 1);
  else
    rbuf_append(rb, " ", 1);
}

void rbuf_append_highlighted(RenderBuf *rb, const char *text, int text_len,
                             const size_t *positions, int pos_count,
                             int max_width, int truncate_left) {
  if (max_width <= 0 || text_len <= 0)
    return;

  int start = 0;
  int display_len = text_len < max_width ? text_len : max_width;

  if (truncate_left && text_len > max_width) {
    start = text_len - max_width + 1;
    display_len = max_width - 1;
    rbuf_append(rb, "\xe2\x80\xa6", 3); /* UTF-8 ellipsis */
  }

  /* positions are sorted ascending; advance past anything before start */
  int p_idx = 0;
  while (p_idx < pos_count && (int)positions[p_idx] < start)
    p_idx++;

  int end = start + display_len;
  if (end > text_len)
    end = text_len;

  int in_highlight = 0;
  for (int i = start; i < end; i++) {
    int is_match = (p_idx < pos_count && (int)positions[p_idx] == i);
    if (is_match)
      p_idx++;

    if (is_match && !in_highlight) {
      rbuf_append(rb, "\033[1m", 4);
      in_highlight = 1;
    } else if (!is_match && in_highlight) {
      rbuf_append(rb, "\033[22m", 5);
      in_highlight = 0;
    }

    rbuf_append_display_char(rb, (unsigned char)text[i]);
  }

  if (in_highlight)
    rbuf_append(rb, "\033[22m", 5);
}

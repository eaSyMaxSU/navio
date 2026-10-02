#ifndef RENDER_BUF_H
#define RENDER_BUF_H

#include <stddef.h>

/* A fixed-capacity append buffer. The renderer fills one of these in
 * memory, then flushes it in batches with the cursor hidden. */

#define RENDER_BUF_SIZE (16 * 1024)

typedef struct {
  char buf[RENDER_BUF_SIZE];
  size_t len;
} RenderBuf;

void rbuf_init(RenderBuf *rb);
void rbuf_append(RenderBuf *rb, const char *s, size_t n);
void rbuf_appendf(RenderBuf *rb, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* Flush the buffer to fd, retrying on EINTR and short writes. Always
 * leaves the buffer empty. */
void rbuf_flush(RenderBuf *rb, int fd);

/* Render `text[start..start+display_len)` with the indices in
 * `positions` (sorted ascending) highlighted. If truncate_left is set
 * and text_len > max_width, an ellipsis is prepended and the leftmost
 * characters are dropped. Otherwise the right edge is clipped. Nonpositive
 * widths write nothing. Bold matches preserve the caller's reverse-video style;
 * nonprintable bytes occupy a space without emitting terminal controls. */
void rbuf_append_highlighted(RenderBuf *rb, const char *text, int text_len,
                             const size_t *positions, int pos_count,
                             int max_width, int truncate_left);

#endif /* RENDER_BUF_H */

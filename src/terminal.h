#ifndef TERMINAL_H
#define TERMINAL_H

typedef struct {
    int rows;
    int cols;
} WinSize;

void terminal_enable_raw(void);
/* Restores the terminal. If an inline window is active, it is cleared and
 * the cursor returns to where it was before the window opened. */
void terminal_disable_raw(void);

/* Opens an inline window of `height` lines directly below the cursor line,
 * scrolling the screen if needed, and leaves the cursor on its first line. */
void terminal_begin_inline(int height);
WinSize terminal_get_size(void);

/* Returns non-zero if SIGWINCH was received since last call, and clears the
  * flag */
int terminal_resize_pending(void);

/* Register a non-blocking pipe write end to wake select() on SIGWINCH.
 * Pass -1 to unregister. */
void terminal_set_wakeup_fd(int fd);

#endif /* TERMINAL_H */

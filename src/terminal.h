#ifndef TERMINAL_H
#define TERMINAL_H

typedef struct {
    int rows;
    int cols;
} WinSize;

void terminal_enable_raw(void);
void terminal_disable_raw(void);
WinSize terminal_get_size(void);

/* Returns non-zero if SIGWINCH was received since last call, and clears the
  * flag */
int terminal_resize_pending(void);

#endif /* TERMINAL_H */

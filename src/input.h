#ifndef INPUT_H
#define INPUT_H

typedef enum {
    KEY_NONE = 0,

    /* Special keys */
    KEY_ENTER = 256,
    KEY_BACKSPACE,
    KEY_DELETE,
    KEY_TAB,
    KEY_ESC, /* Standalone ESC / Ctrl-[ */

    /* Arrow keys */
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,

    /* Control combinations */
    KEY_CTRL_C,
    KEY_CTRL_N,
    KEY_CTRL_P,
    KEY_CTRL_U,
    KEY_CTRL_W,
    KEY_CTRL_H,
} KeyType;

typedef struct {
    KeyType type;
    char ch; /* The ASCII character (valid for printable keys) */
} KeyEvent;

/* Read a complete key event from fd. Uses select() internally for
  * escape sequence timeout handling. */
KeyEvent input_read_key(int fd);

#endif /* INPUT_H */

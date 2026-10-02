#ifndef FS_SCANNER_H
#define FS_SCANNER_H

#include <stdbool.h>

#include "state.h"

/* Load the immediate child directories of root_path. */
bool fs_load_directories(AppState *state, const char *root_path);

#endif /* FS_SCANNER_H */

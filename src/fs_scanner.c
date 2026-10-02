#include "fs_scanner.h"
#include "state.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/stat.h>

static void scanner_note_error(AppState *state) {
  state->scan_errors++;
}

bool fs_load_directories(AppState *state, const char *root_path) {
  DIR *d = opendir(root_path);
  if (!d) {
    fprintf(stderr, "navio: cannot open directory '%s'\n", root_path);
    return false;
  }
  int dfd = dirfd(d);

  struct dirent *entry;
  while ((entry = readdir(d)) != NULL) {
    const char *name = entry->d_name;

    if (name[0] == '.')
      continue;

    struct stat st;
    if (fstatat(dfd, name, &st, AT_SYMLINK_NOFOLLOW) < 0) {
      scanner_note_error(state);
      continue;
    }

    if (S_ISLNK(st.st_mode)) {
      if (fstatat(dfd, name, &st, 0) < 0)
        continue;
    }

    if (!S_ISDIR(st.st_mode))
      continue;

    const char *candidate[] = {name};
    appstate_add_candidates(state, candidate, 1);
  }

  closedir(d);
  return true;
}

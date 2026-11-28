#include "fs_scanner.h"
#include "state.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void scanner_note_error(AppState *state) { state->scan_errors++; }

bool fs_load_from_dir(AppState *state, DIR *d) {
  int dfd = dirfd(d);

  struct dirent *entry;
  while ((entry = readdir(d)) != NULL) {
    const char *name = entry->d_name;

    if (name[0] == '.')
      continue;

#ifdef DT_DIR
    unsigned char dt = entry->d_type;
    if (dt == DT_DIR) {
      /* Already confirmed directory (includes mount points/bind mounts). */
    } else if (dt == DT_LNK) {
      struct stat st;
      if (fstatat(dfd, name, &st, 0) < 0 || !S_ISDIR(st.st_mode))
        continue;
    } else if (dt == DT_UNKNOWN) {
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
    } else {
      /* DT_REG, DT_FIFO, DT_CHR, DT_BLK, DT_SOCK: skip without stat. */
      continue;
    }
#else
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
#endif

    appstate_add_candidate_len(state, name, strlen(name));
  }

  return true;
}

bool fs_load_directories(AppState *state, const char *root_path) {
  DIR *d = opendir(root_path);
  if (!d) {
    fprintf(stderr, "navio: cannot open directory '%s'\n", root_path);
    return false;
  }

  bool ok = fs_load_from_dir(state, d);
  closedir(d);
  return ok;
}

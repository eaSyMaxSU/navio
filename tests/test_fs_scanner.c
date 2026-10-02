#include "../src/fs_scanner.h"
#include "../src/state.h"

#include <assert.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void make_file(const char *path) {
  FILE *f = fopen(path, "w");
  assert(f != NULL);
  fputs("x\n", f);
  fclose(f);
}

static int contains_candidate(const AppState *state, const char *text) {
  for (size_t i = 0; i < state->candidate_count; i++) {
    if (strcmp(appstate_candidate(state, i)->text, text) == 0)
      return 1;
  }
  return 0;
}

static void remove_tree(const char *path) {
  struct stat st;
  if (lstat(path, &st) != 0)
    return;

  if (!S_ISDIR(st.st_mode)) {
    unlink(path);
    return;
  }

  DIR *d = opendir(path);
  if (d) {
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
      const char *name = entry->d_name;
      if (name[0] == '.' &&
          (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
        continue;

      char child[PATH_MAX];
      int n = snprintf(child, sizeof(child), "%s/%s", path, name);
      if (n >= 0 && (size_t)n < sizeof(child))
        remove_tree(child);
    }
    closedir(d);
  }
  rmdir(path);
}

static void test_loads_only_immediate_directories(void) {
  char root[] = "/tmp/navio_dir_test_XXXXXX";
  assert(mkdtemp(root) != NULL);

  char path[PATH_MAX];
  snprintf(path, sizeof(path), "%s/a", root);
  assert(mkdir(path, 0700) == 0);
  snprintf(path, sizeof(path), "%s/a/nested", root);
  assert(mkdir(path, 0700) == 0);
  snprintf(path, sizeof(path), "%s/widget", root);
  assert(mkdir(path, 0700) == 0);
  snprintf(path, sizeof(path), "%s/plain.v", root);
  make_file(path);

  AppState state;
  appstate_init(&state);
  assert(fs_load_directories(&state, root));

  assert(state.scan_errors == 0);
  assert(state.candidate_count == 2);
  assert(contains_candidate(&state, "a"));
  assert(contains_candidate(&state, "widget"));
  assert(!contains_candidate(&state, "a/nested"));
  assert(!contains_candidate(&state, "plain.v"));

  appstate_destroy(&state);
  remove_tree(root);
  printf("  PASS: test_loads_only_immediate_directories\n");
}

static void test_includes_symlinked_directories(void) {
  char root[] = "/tmp/navio_dir_symlink_XXXXXX";
  assert(mkdtemp(root) != NULL);

  const char *targets[] = {"target_a", "target_b", "target_c"};
  const char *links[] = {"link_alpha", "link_beta", "link_gamma"};
  char path[PATH_MAX];
  for (size_t i = 0; i < 3; i++) {
    snprintf(path, sizeof(path), "%s/%s", root, targets[i]);
    assert(mkdir(path, 0700) == 0);
    snprintf(path, sizeof(path), "%s/%s", root, links[i]);
    assert(symlink(targets[i], path) == 0);
  }

  AppState state;
  appstate_init(&state);
  assert(fs_load_directories(&state, root));

  assert(state.scan_errors == 0);
  assert(state.candidate_count == 6);
  for (size_t i = 0; i < 3; i++) {
    assert(contains_candidate(&state, targets[i]));
    assert(contains_candidate(&state, links[i]));
  }

  appstate_destroy(&state);
  remove_tree(root);
  printf("  PASS: test_includes_symlinked_directories\n");
}

static void test_skips_non_directory_symlinks(void) {
  char root[] = "/tmp/navio_dir_links_XXXXXX";
  assert(mkdtemp(root) != NULL);

  char path[PATH_MAX];
  snprintf(path, sizeof(path), "%s/file", root);
  make_file(path);
  snprintf(path, sizeof(path), "%s/file_link", root);
  assert(symlink("file", path) == 0);
  snprintf(path, sizeof(path), "%s/dangling", root);
  assert(symlink("missing", path) == 0);

  AppState state;
  appstate_init(&state);
  assert(fs_load_directories(&state, root));

  assert(state.scan_errors == 0);
  assert(state.candidate_count == 0);

  appstate_destroy(&state);
  remove_tree(root);
  printf("  PASS: test_skips_non_directory_symlinks\n");
}

static void test_skips_hidden_directories(void) {
  char root[] = "/tmp/navio_dir_hidden_XXXXXX";
  assert(mkdtemp(root) != NULL);

  char path[PATH_MAX];
  snprintf(path, sizeof(path), "%s/.hidden", root);
  assert(mkdir(path, 0700) == 0);
  snprintf(path, sizeof(path), "%s/visible", root);
  assert(mkdir(path, 0700) == 0);

  AppState state;
  appstate_init(&state);
  assert(fs_load_directories(&state, root));

  assert(state.candidate_count == 1);
  assert(contains_candidate(&state, "visible"));
  assert(!contains_candidate(&state, ".hidden"));

  appstate_destroy(&state);
  remove_tree(root);
  printf("  PASS: test_skips_hidden_directories\n");
}

static void test_includes_mount_points(void) {
  struct stat st;
  if (stat("/dev", &st) != 0 || !S_ISDIR(st.st_mode)) {
    printf("  SKIP: test_includes_mount_points\n");
    return;
  }

  AppState state;
  appstate_init(&state);
  assert(fs_load_directories(&state, "/"));
  assert(contains_candidate(&state, "dev"));
  appstate_destroy(&state);
  printf("  PASS: test_includes_mount_points\n");
}

int main(void) {
  printf("=== Filesystem Scanner Tests ===\n");
  test_loads_only_immediate_directories();
  test_includes_symlinked_directories();
  test_skips_non_directory_symlinks();
  test_skips_hidden_directories();
  test_includes_mount_points();
  printf("All filesystem scanner tests passed.\n");
  return 0;
}

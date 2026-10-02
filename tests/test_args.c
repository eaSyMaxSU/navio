#include "../src/args.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef struct {
  int saved_out;
  int saved_err;
  int devnull;
} Silencer;

static void silence_begin(Silencer *s) {
  fflush(stdout);
  fflush(stderr);
  s->devnull = open("/dev/null", O_WRONLY);
  assert(s->devnull >= 0);
  s->saved_out = dup(STDOUT_FILENO);
  s->saved_err = dup(STDERR_FILENO);
  assert(s->saved_out >= 0 && s->saved_err >= 0);
  assert(dup2(s->devnull, STDOUT_FILENO) >= 0);
  assert(dup2(s->devnull, STDERR_FILENO) >= 0);
}

static void silence_end(Silencer *s) {
  fflush(stdout);
  fflush(stderr);
  assert(dup2(s->saved_out, STDOUT_FILENO) >= 0);
  assert(dup2(s->saved_err, STDERR_FILENO) >= 0);
  close(s->saved_out);
  close(s->saved_err);
  close(s->devnull);
}

static void test_no_args_selects_pipe_mode(void) {
  const char *path = (const char *)1;
  char *argv[] = {(char *)"navio"};
  assert(args_parse(1, argv, &path) == ARGS_OK);
  assert(path == NULL);
  printf("  PASS: test_no_args_selects_pipe_mode\n");
}

static void test_dir_with_path(void) {
  const char *path;
  char *argv[] = {(char *)"navio", (char *)"-dir", (char *)"/var"};
  assert(args_parse(3, argv, &path) == ARGS_OK);
  assert(strcmp(path, "/var") == 0);
  printf("  PASS: test_dir_with_path\n");
}

static void test_error(char **argv, int argc) {
  Silencer s;
  silence_begin(&s);
  const char *path;
  ArgsResult result = args_parse(argc, argv, &path);
  silence_end(&s);
  assert(result == ARGS_ERROR);
}

static void test_dir_missing_path_errors(void) {
  char *argv[] = {(char *)"navio", (char *)"-dir"};
  test_error(argv, 2);
  printf("  PASS: test_dir_missing_path_errors\n");
}

static void test_removed_file_mode_errors(void) {
  char *argv[] = {(char *)"navio", (char *)"-f", (char *)"."};
  test_error(argv, 3);
  printf("  PASS: test_removed_file_mode_errors\n");
}

static void test_extra_argument_errors(void) {
  char *argv[] = {(char *)"navio", (char *)"-dir", (char *)"/var",
                  (char *)"extra"};
  test_error(argv, 4);
  printf("  PASS: test_extra_argument_errors\n");
}

static void test_help(const char *option) {
  Silencer s;
  silence_begin(&s);
  const char *path;
  char *argv[] = {(char *)"navio", (char *)option};
  ArgsResult result = args_parse(2, argv, &path);
  silence_end(&s);
  assert(result == ARGS_HELP);
}

int main(void) {
  printf("=== Args Tests ===\n");
  test_no_args_selects_pipe_mode();
  test_dir_with_path();
  test_dir_missing_path_errors();
  test_removed_file_mode_errors();
  test_extra_argument_errors();
  test_help("-h");
  test_help("--help");
  printf("  PASS: help options\n");
  printf("All args tests passed.\n");
  return 0;
}

#include "args.h"

#include <string.h>

void args_print_usage(FILE *out) {
  fprintf(out, "Usage: navio -dir <path>\n");
  fprintf(out, "       command | navio\n");
  fprintf(out, "\nOptions:\n");
  fprintf(out, "  -dir <path>  Fuzzy find directories at <path>"
               " (single level)\n");
  fprintf(out, "  -h, --help   Show this help message\n");
}

ArgsResult args_parse(int argc, char **argv, const char **directory_path) {
  *directory_path = NULL;

  if (argc == 1)
    return ARGS_OK;

  if (argc == 2 &&
      (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
    args_print_usage(stdout);
    return ARGS_HELP;
  }

  if (strcmp(argv[1], "-dir") == 0) {
    if (argc < 3) {
      fprintf(stderr, "navio: -dir requires a path argument\n");
    } else if (argc > 3) {
      fprintf(stderr, "navio: unexpected argument '%s'\n", argv[3]);
    } else {
      *directory_path = argv[2];
      return ARGS_OK;
    }
  } else {
    fprintf(stderr, "navio: unknown argument '%s'\n", argv[1]);
  }

  args_print_usage(stderr);
  return ARGS_ERROR;
}

#ifndef ARGS_H
#define ARGS_H

#include <stdio.h>

typedef enum {
  ARGS_OK = 0,    /* Proceed normally. */
  ARGS_HELP = 1,  /* -h/--help was supplied; usage printed to stdout. */
  ARGS_ERROR = 2, /* Bad argument; diagnostic printed to stderr. */
} ArgsResult;

void args_print_usage(FILE *out);

/* Parse argv. A NULL directory path selects piped-candidate mode. */
ArgsResult args_parse(int argc, char **argv, const char **directory_path);

#endif /* ARGS_H */

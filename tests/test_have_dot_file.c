/* Copyright (c) 2025 Jakub Juszczakiewicz
 * All rights reserved.
 */

#include "../src/strs.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct {
  const char * input;
  int result;
} const tests_01[] =
{
  { "/test1/test2", 0 },
  { "/test1/test2/", 0 },
  { "/.test1/test2", -1 },
  { "/test1/.test2", -1 },
  { "/test1/test2/.", -1 },
  { "/test1/test2/test3/test4/.test5", -1 },
};
const size_t tests_01_len = sizeof(tests_01) / sizeof(tests_01[0]);

int main(void)
{
  for (size_t i = 0; i < tests_01_len; i++) {
    int result = check_have_dot_file(tests_01[i].input,
        strlen(tests_01[i].input));

    if (result != tests_01[i].result) {
      fprintf(stderr, "Test %zu failed\n", i + 1);
      fprintf(stderr, "%d != %d\n", result, tests_01[i].result);
      fprintf(stderr, "\"%s\"\n", tests_01[i].input);
      return 1;
    }
  }

  return 0;
}

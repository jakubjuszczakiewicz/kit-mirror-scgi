/* Copyright (c) 2025 Jakub Juszczakiewicz
 * All rights reserved.
 */

#include "../src/strs.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct {
  const char * input;
  const char * output;
  size_t result;
} const tests_01[] =
{
  { "", "", 0 },
  { "a", "a", 1 },
  { "abc", "abc", 3 },
  { "ab c", "ab+c", 4 },
  { "ab!c", "ab%21c", 6 },
  { "abąc", "ab%C4%85c", 9 },
  { "łabąć", "%C5%82ab%C4%85%C4%87", 20 },
};
const size_t tests_01_len = sizeof(tests_01) / sizeof(tests_01[0]);

int main(void)
{
  for (size_t i = 0; i < tests_01_len; i++) {
    size_t in_len = strlen(tests_01[i].input);
    size_t len = urlencode_strlen(tests_01[i].input, in_len);

    if (tests_01[i].result != len) {
      fprintf(stderr, "Test (01a) %zu failed\n", i + 1);
      fprintf(stderr, "%zu != %zu\n", len, tests_01[i].result);
      return 1;
    }
    char * output = malloc(len + 1);
    memset(output, '!', len + 1);
    len = urlencode(output, tests_01[i].input, in_len);
    output[len] = 0;
    if (tests_01[i].result != len) {
      fprintf(stderr, "Test (01b) %zu failed\n", i + 1);
      fprintf(stderr, "%zu != %zu\n", len, tests_01[i].result);
      return 1;
    }
    if (memcmp(output, tests_01[i].output, len + 1)) {
      fprintf(stderr, "Test (01c) %zu failed\n", i + 1);
      fprintf(stderr, "\"%s\" != \"%s\"\n", output, tests_01[i].output);
      return 1;
    }
    free(output);
  }

  return 0;
}

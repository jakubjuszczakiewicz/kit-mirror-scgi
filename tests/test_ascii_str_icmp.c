/* Copyright (c) 2025 Jakub Juszczakiewicz
 * All rights reserved.
 */

#include "../src/strs.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct {
  const char * input1;
  const char * input2;
  int result;
} const tests_01[] =
{
  { "", "", 0 },
  { "a", "a", 0 },
  { "a", "A", 0 },
  { "Z", "z", 0 },
  { "abcd", "AbcD", 0 },
  { "abcd", "bcde", -1 },
  { "cdef", "bcde", 1 },
  { "ABCD", "bcde", -1 },
  { "CDEF", "bcde", 1 },
  { "abcd", "cdef", -2 },
  { "cdef", "abcd", 2 },
  { "abcd", "abcf", -2 },
  { "abcd", "abcb", 2 },
};
const size_t tests_01_len = sizeof(tests_01) / sizeof(tests_01[0]);

int main(void)
{
  for (size_t i = 0; i < tests_01_len; i++) {
    int result = ascii_str_icmp(tests_01[i].input1, tests_01[i].input2);

    if (result != tests_01[i].result) {
      fprintf(stderr, "Test %zu failed\n", i + 1);
      fprintf(stderr, "%d != %d\n", result, tests_01[i].result);
      fprintf(stderr, "\"%s\" != \"%s\"\n", tests_01[i].input1,
          tests_01[i].input2);
      return 1;
    }
  }

  return 0;
}

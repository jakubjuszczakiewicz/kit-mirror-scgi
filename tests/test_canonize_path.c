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
} const tests_01[] =
{
  { "test", "/test"},
  { "/test", "/test"},
  { "/test/", "/test/"},
  { "test/", "/test/"},
  { "test1/test2", "/test1/test2"},
  { "/test1/test2", "/test1/test2"},
  { "/test1/test2/", "/test1/test2/"},
  { "/test1/.", "/test1"},
  { "/test1/..", "/"},
  { "/test1/../test2", "/test2"},
  { "/test1/../../test2", "/test2"},
  { "/test1/../../../../../../test2", "/test2"},
  { "/test1/.././.././../test2", "/test2"},
  { "/test1/.././.././../test2/", "/test2/"},
  { "/test1/.././.././../test2/..", "/"},
  { ".././.././../test2/", "/test2/"},
  { ".././.././../test2/..", "/"},
  { "./.././.././../test2/", "/test2/"},
  { "./.././.././../test2/..", "/"},
  { "/.././.././../test2/", "/test2/"},
  { "/.././.././../test2/..", "/"},
  { "/.././.././../test2/../test3", "/test3"},
};
const size_t tests_01_len = sizeof(tests_01) / sizeof(tests_01[0]);

int main(void)
{
  for (size_t i = 0; i < tests_01_len; i++) {
    size_t len = strlen(tests_01[i].output);
    char * output = malloc(len + 1);
    canonize_path(output, tests_01[i].input);
    if (strcmp(output, tests_01[i].output)) {
      fprintf(stderr, "Test %zu failed\n", i + 1);
      fprintf(stderr, "\"%s\" != \"%s\"\n", output, tests_01[i].output);
      return 1;
    }
    free(output);
  }

  return 0;
}

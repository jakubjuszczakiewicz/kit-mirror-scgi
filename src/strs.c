/* Copyright (c) 2025 Jakub Juszczakiewicz
 * All rights reserved.
 */

#include "strs.h"
#include <string.h>

#define URLENCODE_RESERVED      "!*'();:@&=+$,/?#[]"
#define URLENCODE_UNSAFE        "\"<>#%{}|\\^~"
#define URLENCODE_ESCAPE_CHARS  URLENCODE_RESERVED URLENCODE_UNSAFE

const char HEX[] = "0123456789ABCDEF";

size_t urlencode_strlen(const char * input, size_t len)
{
  size_t out = 0;
  for (size_t i = 0; i < len; i++) {
    char ch = input[i];
    if ((ch < ' ') || (ch > 127) || (strchr(URLENCODE_ESCAPE_CHARS, ch)))
      out += 3;
    else
      out++;
  }

  return out;
}

size_t urlencode(char * output, const char * input, size_t len)
{
  size_t out = 0;
  for (size_t i = 0; i < len; i++) {
    char ch = input[i];
    if (ch == ' ') {
      output[out] = '+';
      out++;
    } else if ((ch < ' ') || (ch > 127) || (strchr(URLENCODE_ESCAPE_CHARS, ch))) {
      output[out] = '%';
      output[out + 1] = HEX[(ch >> 4) & 0x0F];
      output[out + 2] = HEX[ch & 0x0F];
      out += 3;
    } else {
      output[out] = ch;
      out++;
    }
  }

  return out;
}

void canonize_path(char * output, const char * input)
{
  char * ptr = output;
  *ptr++ = '/';

  while (*input) {
    char * ptr2 = strchr(input, '/');
    size_t nextdirname_len;
    if(!ptr2) {
      nextdirname_len = strlen(input);
    } else {
      nextdirname_len = ptr2 - input;
    }
    if (nextdirname_len == 0) {
      input++;
      continue;
    }
    if (nextdirname_len > 2) {
      memcpy(ptr, input, nextdirname_len);
      input += nextdirname_len;
      ptr += nextdirname_len;
      if (ptr2) {
        *ptr++ = '/';
        *input++;
      } else {
        break;
      }
      continue;
    }

    if ((nextdirname_len == 1) && (strncmp(input, ".", 1) == 0)) {
      input += 1;
      if (ptr > output + 1)
        ptr--;
      continue;
    } else if ((nextdirname_len == 2) && (strncmp(input, "..", 2) == 0)) {
      input += 2;
      if (ptr > output + 1)
        ptr--;
      while ((ptr > output + 1) && (*(ptr - 1) != '/'))
        ptr--;
      continue;
    }
  }

  *ptr = 0;
}

int ascii_str_icmp(const char * a, const char * b)
{
  while (*a && *b) {
    char ach = *a;
    char bch = *b;

    if (ach == bch) {
      a++;
      b++;
      continue;
    }

    if ((ach >= 'a') && (ach <= 'z'))
      ach -= 'a' - 'A';
    if ((bch >= 'a') && (bch <= 'z'))
      bch -= 'a' - 'A';

    if (ach == bch) {
      a++;
      b++;
      continue;
    }

    return ach - bch;
  }

  return *a - *b;
}

int check_have_dot_file(const char * uri, size_t len)
{
  for (size_t i = 0; i < len; i++) {
    if (uri[i] == '/') {
      if (i + 1 < len) {
        if (uri[i + 1] == '.')
          return -1;
      }
    }
  }

  return 0;
}

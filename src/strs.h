/* Copyright (c) 2025 Jakub Juszczakiewicz
 * All rights reserved.
 */

#pragma once
#include <stdint.h>
#include <stddef.h>
#include "strs.h"

size_t urlencode_strlen(const char * input, size_t len);
size_t urlencode(char * output, const char * input, size_t len);
void canonize_path(char * output, const char * input);
int ascii_str_icmp(const char * a, const char * b);
int check_have_dot_file(const char * uri, size_t len);

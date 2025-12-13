# Copyright (c) 2025 Jakub Juszczakiewicz
# All rights reserved.

enable_testing()

add_executable(test_version "test_version.c" "../src/version.c")
add_test(NAME test_version COMMAND test_version)

add_executable(test_urlencode "test_urlencode.c" "../src/strs.c")
add_test(NAME test_urlencode COMMAND test_urlencode)

add_executable(test_canonize_path "test_canonize_path.c" "../src/strs.c")
add_test(NAME test_canonize_path COMMAND test_canonize_path)

add_executable(test_ascii_str_icmp "test_ascii_str_icmp.c" "../src/strs.c")
add_test(NAME test_ascii_str_icmp COMMAND test_ascii_str_icmp)

add_executable(test_have_dot_file "test_have_dot_file.c" "../src/strs.c")
add_test(NAME test_have_dot_file COMMAND test_have_dot_file)

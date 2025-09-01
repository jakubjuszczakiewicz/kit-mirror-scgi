/* Copyright (c) 2025 Jakub Juszczakiewicz
 * All rights reserved.
 */

#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <pthread.h>
#include <semaphore.h>
#include <dirent.h>

#include "tcp.h"
#include "unix.h"
#include "mimedb.h"
#include "version.h"
#include "xattr.h"
#include "common.h"

#define MAX_PARALLEL_REQUESTS 1024
#define MAX_URI_LENGTH 1024
#define MAX_FILE_PATH 2048
#define MAX_HEADER_LINE_SIZE 2048
#define MAX_RESPONS_BUFFER_SIZE (1024 * 128)
#define MAX_ETAG_LENGTH 48
#define MAX_DOMAIN_LENGTH 64

#define DIRENT_CACHE_SIZE 10

#define MAX_DESC_LENGTH 256
#define MAX_FNAME       256

#define HEADER_CONTENT_TYPE     "Content-Type: %s\r\n"
#define HEADER_CONTENT_TYPE_PT  "Content-Type: text/plain\r\n"
#define HEADER_CONTENT_LENGHT   "Content-Length: %llu\r\n"
#define HEADER_ETAG             "ETag: \"%s\"\r\n"
#define HEADER_X_KIT_SERVICE    "X-KIT-Service: kit-mirror-scgi/%s\r\n"
#define HEADER_ACCEPT_RANGES_NO "Accept-Ranges: none\r\n"
#define HEADER_DIR_LOCATION     "Location: %s/\r\n"

#define XATTR_COUNTER_NAME      "kitcounter"
#define XATTR_304_COUNTER_NAME  "kit304counter"
#define XATTR_DESC_NAME         "kitdesc"

#ifdef XATTR_OS
#define HTML_DIR_HEAD           "<!DOCTYPE html>"\
                                "<html>" \
                                  "<head>" \
                                    "<meta charset=\"utf-8\"/>" \
                                    "<title>Index of %s</title>" \
                                  "</head>" \
                                  "<body>" \
                                    "<table>" \
                                      "<tr>" \
                                        "<td>name</td>" \
                                        "<td>size</td>" \
                                        "<td>downloaded</td>" \
                                        "<td></td>" \
                                      "</tr>"
#define HTML_DIR_ENTRY_DIR            "<tr>" \
                                        "<td><a href=\"%s\">%s</a></td>" \
                                        "<td>&lt;DIR&gt;</td>" \
                                        "<td></td>" \
                                        "<td>%s</td>" \
                                      "</tr>"
#define HTML_DIR_ENTRY_FILE           "<tr>" \
                                        "<td><a href=\"%s\">%s</a></td>" \
                                        "<td>%llu</td>" \
                                        "<td>%lu</td>" \
                                        "<td>%s</td>" \
                                      "</tr>"
#define HTML_UP_DIR                   "<tr>" \
                                        "<td><a href=\"..\">..</a></td>" \
                                        "<td>&lt;UP&gt;</td>" \
                                        "<td></td>" \
                                        "<td></td>" \
                                      "</tr>"
#else
#define HTML_DIR_HEAD           "<!DOCTYPE html>"\
                                "<html>" \
                                  "<head>" \
                                    "<meta charset=\"utf-8\"/>" \
                                    "<title>Index of %s</title>" \
                                  "</head>" \
                                  "<body>" \
                                    "<table>" \
                                      "<tr>" \
                                        "<td>name</td>" \
                                        "<td>size</td>" \
                                      "</tr>"
#define HTML_DIR_ENTRY_DIR            "<tr>" \
                                        "<td><a href=\"%s\">%s</a></td>" \
                                        "<td>&lt;DIR&gt;</td>" \
                                      "</tr>"
#define HTML_DIR_ENTRY_FILE           "<tr>" \
                                        "<td><a href=\"%s\">%s</a></td>" \
                                        "<td>%llu</td>" \
                                      "</tr>"
#define HTML_UP_DIR                   "<tr>" \
                                        "<td><a href=\"..\">..</a></td>" \
                                        "<td>&lt;UP&gt;</td>" \
                                      "</tr>"
#endif
#define HTML_DIR_TAIL                 "</table>" \
                                    "</body>"\
                                  "</html>"

#define URLENCODE_RESERVED      "!*'();:@&=+$,/?#[]"
#define URLENCODE_UNSAFE        " \"<>#%{}|\\^~"
#define URLENCODE_ESCAPE_CHARS  URLENCODE_RESERVED URLENCODE_UNSAFE

#ifdef HAVE_LOGS
#ifndef PRINTF_LOG
#define PRINTF_LOG(format, ...) if (printf_log_ptr) { printf_log_ptr(format, __VA_ARGS__); }
#endif
#else
#define PRINTF_LOG(format, ...)
#endif

enum method
{
  METHOD_UNKNOWN,
  METHOD_GET,
  METHOD_HEAD,
  METHOD_OTHER,
};

struct fileinfo
{
  unsigned char type;
  uint8_t name_len;
  char name[MAX_FNAME];
  uint64_t size;
#ifdef XATTR_OS
  uint64_t xattr_downloaded;
  uint8_t xattr_desc_len;
  char xattr_desc[MAX_DESC_LENGTH];
#endif
};

struct request_desc
{
  long headers_length;
  char uri[MAX_URI_LENGTH];
  char etag[MAX_ETAG_LENGTH];
  char domain[MAX_DOMAIN_LENGTH];
  enum method method;
  char buffer[MAX_HEADER_LINE_SIZE];
  size_t buffer_fill;

  int response_sock;
  struct fileinfo * files;
  size_t files_count;
  size_t files_idx;
  char response_buffer[MAX_RESPONS_BUFFER_SIZE];
  size_t response_buffer_size;
};

const char * domain_valid_char =
    "abcdefghijklmnopqrstuvwxyz0123456789.-ABCDEFGHIJKLMNOPQRSTUVWXYZ";

const char HEX[] = "0123456789ABCDEF";

volatile int end_now;

const char * files_dir = NULL;
size_t files_dir_len = 0;

const char * tcp_listen = NULL;
uint16_t tcp_port = 0;

const char * unix_listen;

const char * pid_file;
const char * log_file;

#ifdef HAVE_LOGS
void (*printf_log_ptr)(const char * format, ...) = NULL;
int log_fd = 0;
#endif

struct pollfd fds[MAX_PARALLEL_REQUESTS * 2 + 2];
nfds_t fds_fill_listen;
nfds_t fds_fill;

struct request_desc request_descs[MAX_PARALLEL_REQUESTS];

static void update_xattr_counter(int fd, const char * name)
{
  if (!has_xattr_support())
    return;

  char counter_str[16];
  ssize_t len = get_user_fxattr(fd, name, counter_str,
    sizeof(counter_str) - 1);
  if (len > 0) {
    counter_str[len] = 0;
    unsigned long long l = strtoull(counter_str, NULL, 10) + 1;
    len = snprintf(counter_str, sizeof(counter_str) - 1, "%llu", l);
    update_user_fxattr(fd, name, counter_str, len);
  } else {
    counter_str[0] = '1';
    counter_str[1] = 0;
    len = 1;
    create_user_fxattr(fd, name, counter_str, len);
  }
}

#ifdef HAVE_LOGS
static void printf_log(const char * format, ...)
{
  struct tm tm;
  time_t now;

  time(&now);
  gmtime_r(&now, &tm);

  char timestamp[26];
  asctime_r(&tm, timestamp);

  va_list ap;
  va_start(ap, format);
  int n = vsnprintf(NULL, 0, format, ap);
  va_end(ap);

  if (n < 0)
    return;

  size_t ofs = strlen(timestamp) - 1;
  char * log = alloca(n + 4 + ofs);
  memcpy(log, timestamp, ofs);
  memcpy(log + ofs, "  ", 2);
  va_start(ap, format);
  vsnprintf(log + ofs + 2, n + 1, format, ap);
  va_end(ap);
  strcat(log, "\n");

  write(log_fd, log, n + 4 + ofs);
}
#endif

static void signal_exit(int unused)
{
  (void)unused;
  end_now = 1;
}

static int get_fsize_and_mod_time(struct timespec * ts, uint64_t * fsize,
    const char * path)
{
  struct stat st;
  int r = stat(path, &st);
  if (r < 0)
    return r;

  if ((st.st_mode & S_IFMT) == S_IFDIR) {
    *fsize = 0;
    memcpy(ts, &st.st_mtim, sizeof(*ts));
    return 1;
  }

  if ((st.st_mode & S_IFMT) != S_IFREG) {
    errno = ENOENT;
    return -1;
  }

  memcpy(ts, &st.st_mtim, sizeof(*ts));
  *fsize = st.st_size;

  return 0;
}

static int response_invalid_request(struct request_desc * desc)
{
  desc->response_buffer_size = snprintf(desc->response_buffer,
      MAX_RESPONS_BUFFER_SIZE,
      "Status: 400 Bad Request\r\n"
      HEADER_CONTENT_TYPE_PT
      HEADER_X_KIT_SERVICE
      "\r\n", version_str);
  return 0;
}

static int response_not_found(struct request_desc * desc)
{
  desc->response_buffer_size = snprintf(desc->response_buffer,
      MAX_RESPONS_BUFFER_SIZE,
      "Status: 404 Not Found\r\n"
      HEADER_CONTENT_TYPE_PT
      HEADER_X_KIT_SERVICE
      "\r\n", version_str);
  return 0;
}

static int response_ise(struct request_desc * desc)
{
  desc->response_buffer_size = snprintf(desc->response_buffer,
      MAX_RESPONS_BUFFER_SIZE,
      "Status: 500 Internal Server Error\r\n"
      HEADER_CONTENT_TYPE_PT
      HEADER_X_KIT_SERVICE
      "\r\n", version_str);
  return 0;
}

static int response_plain(struct request_desc * desc, const char * path,
    uint64_t fsize, const char * mime, const char * etag)
{
  desc->response_buffer_size = snprintf(desc->response_buffer,
      MAX_RESPONS_BUFFER_SIZE,
      "Status: 200 OK\r\n"
      HEADER_CONTENT_TYPE
      HEADER_CONTENT_LENGHT
      HEADER_ETAG
      HEADER_ACCEPT_RANGES_NO
      HEADER_X_KIT_SERVICE
      "\r\n", mime, (unsigned long long)fsize, etag, version_str);
  if (desc->method == METHOD_GET) {
    desc->response_sock = open(path, O_RDONLY);
    if (desc->response_sock < 0)
      return -1;
    update_xattr_counter(desc->response_sock, XATTR_COUNTER_NAME);
    PRINTF_LOG("200 GET \"%s\" size: %lluB", path, fsize);
  }

  return 0;
}

#ifdef XATTR_OS
static int xattr_get_values(const char * path, size_t output_desc_max_len,
    char * output_desc, uint64_t * output_counter)
{
  if (!has_xattr_support())
    return -1;

  int fd = open(path, O_RDONLY);
  char counter_str[16];
  ssize_t len = get_user_fxattr(fd, XATTR_COUNTER_NAME, counter_str,
    sizeof(counter_str) - 1);
  unsigned long long l = 0;

  if (len > 0) {
    counter_str[len] = 0;
    *output_counter = strtoull(counter_str, NULL, 10);
  } else {
    *output_counter = 0;
  }

  output_desc[0] = 0;
  len = get_user_fxattr(fd, XATTR_DESC_NAME, output_desc, output_desc_max_len);
  if (len >= 0) {
    output_desc[len] = 0;
  } else {
    output_desc[0] = 0;
  }

  close(fd);

  return 0;
}
#endif

static int fileinfo_cmp(const void * aptr, const void * bptr)
{
  const struct fileinfo * a = (const struct fileinfo *)aptr;
  const struct fileinfo * b = (const struct fileinfo *)bptr;

  if ((a->type == DT_UNKNOWN) || (b->type == DT_UNKNOWN))
    return strcmp(a->name, b->name);

  if (a->type == b->type)
    return strcmp(a->name, b->name);

  if (a->type == DT_DIR)
    return -1;
  return 1;
}

static ssize_t getdir(const char * path, struct fileinfo ** output)
{
  DIR * dirp = opendir(path);
  if (dirp == NULL)
    return -1;

  struct fileinfo * files = NULL;
  size_t files_size = 0;

  struct fileinfo dirent_cache[DIRENT_CACHE_SIZE];
  size_t dirent_cache_fill = 0;
  struct dirent * ent;
  struct timespec ts;
  char fullpath[PATH_MAX];
  strcpy(fullpath, path);
  size_t fullpath_len = strlen(path);

  while ((ent = readdir(dirp)) != NULL) {
    if (ent->d_name[0] == '.')
      continue;
    dirent_cache[dirent_cache_fill].type = ent->d_type;
    size_t len = strlen(ent->d_name);
    dirent_cache[dirent_cache_fill].name_len = len;
    memcpy(dirent_cache[dirent_cache_fill].name, ent->d_name, len + 1);

    strcpy(&fullpath[fullpath_len], ent->d_name);
    int r = get_fsize_and_mod_time(&ts, &dirent_cache[dirent_cache_fill].size,
        fullpath);
    if (ent->d_type == DT_LNK) {
      if (r == 1) {
        dirent_cache[dirent_cache_fill].type = DT_DIR;
      } else if (r == 0) {
        dirent_cache[dirent_cache_fill].type = DT_REG;
      }
    }

#ifdef XATTR_OS
    xattr_get_values(fullpath, MAX_DESC_LENGTH,
        dirent_cache[dirent_cache_fill].xattr_desc,
        &dirent_cache[dirent_cache_fill].xattr_downloaded);
    dirent_cache[dirent_cache_fill].xattr_desc_len =
        strlen(dirent_cache[dirent_cache_fill].xattr_desc);
#endif
    dirent_cache_fill++;
    if (dirent_cache_fill == DIRENT_CACHE_SIZE) {
      if (files_size > 0) {
        files = realloc(files, sizeof(struct fileinfo) *
          (files_size + DIRENT_CACHE_SIZE));
      } else {
        files = malloc(sizeof(struct fileinfo) *
          (files_size + DIRENT_CACHE_SIZE));
      }
      memcpy(&files[files_size], dirent_cache,
          sizeof(struct fileinfo) * DIRENT_CACHE_SIZE);
      dirent_cache_fill = 0;
      files_size += DIRENT_CACHE_SIZE;
    }
  }

  if (dirent_cache_fill > 0) {
    if (files_size > 0) {
        files = realloc(files, sizeof(struct fileinfo) *
          (files_size + dirent_cache_fill));
      } else {
        files = malloc(sizeof(struct fileinfo) * dirent_cache_fill);
      }
      memcpy(&files[files_size], dirent_cache,
          sizeof(struct fileinfo) * dirent_cache_fill);
      files_size += dirent_cache_fill;
      dirent_cache_fill = 0;
  }
  closedir(dirp);

  qsort(files, files_size, sizeof(struct fileinfo), fileinfo_cmp);

  *output = files;
  return files_size;
}

static int response_dir(struct request_desc * desc, const char * path)
{
  size_t urilen = strlen(desc->uri);
  if (urilen > 1) {
    if (desc->uri[urilen - 1] != '/') {
      desc->response_buffer_size = snprintf(desc->response_buffer,
        MAX_RESPONS_BUFFER_SIZE,
        "Status: 302 Found\r\n"
        HEADER_DIR_LOCATION
        HEADER_X_KIT_SERVICE
        "\r\n", desc->uri, version_str);
      PRINTF_LOG("302 Found \"%s\" %c", desc->uri, desc->uri[urilen - 1]);
      return 0;
    }
  }

  desc->response_buffer_size = snprintf(desc->response_buffer,
    MAX_RESPONS_BUFFER_SIZE,
    "Status: 200 OK\r\n"
    HEADER_ACCEPT_RANGES_NO
    HEADER_X_KIT_SERVICE
    "\r\n", version_str);
  if (desc->method == METHOD_GET) {
    struct fileinfo * files;
    ssize_t count = getdir(path, &files);
    if (count < 0)
      return -1;
    desc->files = files;
    desc->files_count = count;
    desc->files_idx = 0;
    desc->response_buffer_size +=
        snprintf(desc->response_buffer + desc->response_buffer_size,
        MAX_RESPONS_BUFFER_SIZE - desc->response_buffer_size,
        HTML_DIR_HEAD,
        desc->uri);
    if (desc->uri[1]) {
      size_t len = strlen(HTML_UP_DIR);
      memcpy(desc->response_buffer + desc->response_buffer_size, HTML_UP_DIR,
          len);
      desc->response_buffer_size += len;
    }
    PRINTF_LOG("200 GET \"%s\" files: %llu", desc->uri, count);
  }

  return 0;
}

static size_t urlencode_strlen(const char * input, size_t len)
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

static size_t urlencode(char * output, const char * input, size_t len)
{
  size_t out = 0;
  for (size_t i = 0; i < len; i++) {
    char ch = input[i];
    if ((ch < ' ') || (ch > 127) || (strchr(URLENCODE_ESCAPE_CHARS, ch))) {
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

static int response_not_modified(struct request_desc * desc, const char * path,
    const char * mime, const char * etag)
{
  desc->response_buffer_size = snprintf(desc->response_buffer,
      MAX_RESPONS_BUFFER_SIZE,
      "Status: 304 Not Modified\r\n"
      HEADER_CONTENT_TYPE
      HEADER_ETAG
      HEADER_ACCEPT_RANGES_NO
      HEADER_X_KIT_SERVICE
      "\r\n", mime, etag, version_str);

  PRINTF_LOG("304 Plain GET \"%s\" etag: %s", path, etag);
  if (has_xattr_support()) {
    int f = open(path, O_RDONLY);
    update_xattr_counter(f, XATTR_304_COUNTER_NAME);
    close(f);
  }
  if (desc->files) {
    free(desc->files);
  }

  return 0;
}

static void check_dir(const char * dirname)
{
  size_t str_len = strlen(dirname);
  char * str = alloca(str_len + 1);
  memcpy(str, dirname, str_len);
  str[str_len] = 0;

  char * pos = strrchr(str, '/');
  size_t counter = 0;
  struct stat st;

  while (pos > str) {
    *pos = 0;

    int r = stat(str, &st);
    if (r == 0)
      break;
    counter++;
    pos = strrchr(str, '/');
  }

  mode_t m = S_IRWXU | S_IXGRP | S_IRGRP;
  for (; counter > 0; counter--) {
    str[strlen(str)] = '/';
    if (mkdir(str, m) < 0)
      break;
  }
}

static int is_dir(const char * path)
{
  struct stat st;
  int r = stat(path, &st);
  if (r != 0)
    return -1;
  if ((st.st_mode & S_IFMT) == S_IFDIR)
    return 0;
  return 1;
}

static void canonize_path(char * output, const char * input)
{
  char * ptr = output;
  if (*input != '/')
    *ptr++ = '/';

  while (*input) {
    if (*input == '/') {
      if (strcmp(input, "/./") == 0) {
        input += 2;
      } else if (strcmp(input, "/../") == 0) {
        input += 3;
        while ((ptr > output) && (*(ptr - 1) != '/'))
          ptr--;
        continue;
      } else if (strcmp(input, "/.") == 0) {
        output[0] = 0;
        output[1] = 0;
        return;
      } else if (*ptr == '/') {
        input++;
        continue;
      }
    }
    *ptr++ = *input++;
  }

  *ptr = 0;
}

static int choose_file_or_dir(struct request_desc * desc)
{
  const char * uri = desc->uri;
  const size_t uri_len = strlen(uri);
  const char * host = desc->domain;
  size_t host_len = host[0];
  host++;

  char * plain_path = alloca(files_dir_len + host_len + uri_len + 2);
  memcpy(plain_path, files_dir, files_dir_len);
  if (host_len) {
    plain_path[files_dir_len] = '/';
    memcpy(plain_path + files_dir_len + 1, host, host_len);
    plain_path[files_dir_len + host_len + 1] = 0;
    if (is_dir(plain_path) != 0) {
      host_len = 0;
    } else {
      host_len++;
    }
  }

  memcpy(plain_path + files_dir_len + host_len, uri, uri_len);
  plain_path[files_dir_len + host_len + uri_len] = 0;

  struct timespec plain_ts;
  uint64_t plain_fsize;
  int r = get_fsize_and_mod_time(&plain_ts, &plain_fsize, plain_path);
  if (r < 0) {
    if (errno == ENOENT) {
      return response_not_found(desc);
    }
    return response_invalid_request(desc);
  }
  if (r == 1) {
    return response_dir(desc, plain_path);
  }

  char * etag;
  SSPRINTF(etag, "%08llX%08lX", (unsigned long long)plain_ts.tv_sec,
      plain_ts.tv_nsec);

  if (strcmp(etag, desc->etag) == 0) {
    return response_not_modified(desc, plain_path,
        get_mime_from_ext(plain_path), etag);
  }

  return response_plain(desc, plain_path, plain_fsize,
      get_mime_from_ext(plain_path), etag);
}

static int response_file(struct request_desc * desc)
{
  if ((desc->method == METHOD_UNKNOWN) || (desc->uri[0] == 0)) {
    return response_invalid_request(desc);
  }

  return choose_file_or_dir(desc);
}

static int ascii_str_icmp(const char * a, const char * b)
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
      a -= 'a' - 'Z';
    if ((bch >= 'a') && (bch <= 'z'))
      b -= 'a' - 'Z';

    if (ach == bch) {
      a++;
      b++;
      continue;
    }

    break;
  }

  return *a - *b;
}

static int check_have_dot_file(const char * uri, size_t len)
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

static int process_header_content_length(struct request_desc * desc,
    const char * value)
{
  char * ch;
  long l = strtol(value, &ch, 10);
  if ((l != 0) || (*ch != 0))
    return -1;
  return 0;
}

int process_header_scgi(struct request_desc * desc, const char * value,
    size_t value_len)
{
  if ((value_len != 1) || (value[0] != '1'))
    return -1;
  return 0;
}

int process_header_request_method(struct request_desc * desc,
    const char * value)
{
  if (ascii_str_icmp(value, "GET") == 0)
    desc->method = METHOD_GET;
  else if (ascii_str_icmp(value, "HEAD") == 0)
    desc->method = METHOD_HEAD;
  else {
    desc->method = METHOD_OTHER;
    return -1;
  }

  return 0;
}

static int process_header_request_uri(struct request_desc * desc,
    const char * value, size_t value_len)
{
  if (value[0] != '/')
    return -1;
  size_t len = value_len;
  char * ptr = strchr(value, '?');

  if (ptr && (ptr - value < len))
    len = ptr - value;

  if (len + 1 > MAX_URI_LENGTH)
    return -1;

  char * str = alloca(len + 1);
  size_t o = 0;
  for (size_t i = 0; i < len; i++, o++) {
    if (value[i] == '%') {
      if (i + 2 >= len)
        return -1;
      int x = hex2byte(&value[i + 1]);
      if (x < 0)
        return -1;
      i += 2;
      str[o] = x;
    } else {
      str[o] = value[i];
    }
  }
  str[o] = 0;

  canonize_path(desc->uri, str);
  return check_have_dot_file(desc->uri, strlen(desc->uri));
}

static int process_header_if_none_match(struct request_desc * desc,
    const char * value, size_t value_len)
{
  if (value[0] != '\"')
    return 0;

  if (value[value_len - 1] != '\"')
    return 0;

  if (value_len > MAX_ETAG_LENGTH)
    return 0;

  memcpy(desc->etag, &value[1], value_len - 2);
  desc->etag[value_len - 1] = 0;

  return 0;
}

static int process_header_host(struct request_desc * desc, const char * value)
{
  char * domain = desc->domain;
  *domain++ = 0;

  for (char ch = *value; (ch = *value); value++) {
    if (strchr(domain_valid_char, ch) == NULL)
      return -1;
    *domain++ = ch;
    if (domain - desc->domain == sizeof(desc->domain))
      return -1;
  }
  if (domain - desc->domain == 1)
    return -1;

  *domain = 0;
  desc->domain[0] = domain - desc->domain - 1;

  return 0;
}

static int process_header(struct request_desc * desc, const char * name,
    const char * value, size_t value_len)
{
  if (ascii_str_icmp(name, "CONTENT_LENGTH") == 0)
    return process_header_content_length(desc, value);
  if (ascii_str_icmp(name, "SCGI") == 0)
    return process_header_scgi(desc, value, value_len);
  if (ascii_str_icmp(name, "REQUEST_METHOD") == 0)
    return process_header_request_method(desc, value);
  if (ascii_str_icmp(name, "REQUEST_URI") == 0)
    return process_header_request_uri(desc, value, value_len);
  if (ascii_str_icmp(name, "HTTP_IF_NONE_MATCH") == 0)
    return process_header_if_none_match(desc, value, value_len);
  if (ascii_str_icmp(name, "SERVER_NAME") == 0)
    return process_header_host(desc, value);

  return 0;
}

static int process_headers(struct request_desc * desc, int infd)
{
  size_t r = read(infd, desc->buffer + desc->buffer_fill,
      sizeof(desc->buffer) - desc->buffer_fill);
  if ((r < 0) || ((r == 0) && (desc->headers_length == 0)))
    return -1;

  if (r == 0) {
    return response_invalid_request(desc);
  }

  desc->buffer_fill += r;

  char * ptr = desc->buffer;
  if (desc->headers_length == 0) {
    char * ch;
    unsigned long len = strtoul(ptr, &ch, 10);
    if (*ch != ':')
      return response_invalid_request(desc);

    desc->headers_length = len;
    ptr = ch + 1;
  }

  char * buf_end = desc->buffer + desc->buffer_fill;

  for(;desc->headers_length >= 0;) {
    if (*ptr == ',')
      return response_file(desc);

    size_t max = buf_end - ptr;
    size_t len1 = strnlen(ptr, max);
    if (len1 == max)
      break;

    max -= len1 + 1;
    size_t len2 = strnlen(ptr + len1 + 1, max);
    if (len2 == max)
      break;

    if (process_header(desc, ptr, ptr + len1 + 1, len2) < 0)
      return response_invalid_request(desc);

    ptr += len1 + len2 + 2;
    desc->headers_length -= len1 + len2 + 2;
  }

  if (desc->headers_length < 0)
    return -1;

  size_t len = buf_end - ptr;
  memmove(desc->buffer, ptr, len);
  desc->buffer_fill = len;

  return r;
}

static int add_next_direntry(char * html_output, long free_bytes,
    struct fileinfo * info)
{
  PRINTF_LOG("Add next file: %s %zu", info->name, free_bytes);

  size_t urlencfname_len = urlencode_strlen(info->name, info->name_len);
  char * urlencfname = alloca(urlencfname_len + 1);
  urlencode(urlencfname, info->name, info->name_len);
  urlencfname[urlencfname_len] = 0;
#ifdef XATTR_OS
  if (info->type == DT_DIR) {
    int r = snprintf(NULL, 0, HTML_DIR_ENTRY_DIR, urlencfname, info->name,
        info->xattr_desc);
    if (r < free_bytes) {
      return snprintf(html_output, free_bytes, HTML_DIR_ENTRY_DIR, urlencfname,
          info->name, info->xattr_desc);
    }
  } else {
    int r = snprintf(NULL, 0, HTML_DIR_ENTRY_FILE, urlencfname, info->name,
        info->xattr_downloaded, info->xattr_desc);
    if (r < free_bytes) {
      return snprintf(html_output, free_bytes, HTML_DIR_ENTRY_FILE, urlencfname,
          info->name, info->size, info->xattr_downloaded, info->xattr_desc);
    }
  }
  return 0;
#else
  if (info->type == DT_DIR) {
    int r = snprintf(NULL, 0, HTML_DIR_ENTRY_DIR, urlencfname, info->name);
    if (r < free_bytes) {
      return snprintf(html_output, free_bytes, HTML_DIR_ENTRY_DIR, urlencfname,
          info->name);
    }
  } else {
    int r = snprintf(NULL, 0, HTML_DIR_ENTRY_FILE, urlencfname, info->name);
    if (r < free_bytes) {
      return snprintf(html_output, free_bytes, HTML_DIR_ENTRY_FILE, urlencfname,
          info->name, info->size);
    }
  }
  return 0;
#endif
}

static int add_up_direntry(char * html_output, long free_bytes)
{
  const char * updir_html = HTML_UP_DIR;
  size_t len = strlen(HTML_UP_DIR);
  if (len > free_bytes)
    return 0;
  memcpy(html_output, updir_html, len);
  return len;
}

static ssize_t write_dir_output(struct request_desc * desc, int outfd)
{
  if (desc->response_buffer_size == 0) {
    if (desc->files_idx == desc->files_count) {
      strcpy(desc->response_buffer, HTML_DIR_TAIL);
      desc->response_buffer_size = strlen(HTML_DIR_TAIL);
      desc->files_idx++;
    } else if (desc->files_idx > desc->files_count) {
      return -1;
    } else {
      int r;
      char * buf = desc->response_buffer;
      size_t freebytes = MAX_RESPONS_BUFFER_SIZE;
      while((desc->files_idx < desc->files_count) &&
          (r = add_next_direntry(buf, freebytes,
          &desc->files[desc->files_idx]))) {
        buf += r;
        freebytes -= r;
        desc->files_idx++;
        desc->response_buffer_size += r;
      }
    }
  }

  ssize_t w = write(outfd, desc->response_buffer, desc->response_buffer_size);
  if (w > 0) {
    if (w < desc->response_buffer_size) {
      memmove(desc->response_buffer, &desc->response_buffer[w],
          desc->response_buffer_size - w);
    }
    desc->response_buffer_size -= w;
  }
  return w;
}

static ssize_t write_output(struct request_desc * desc, int outfd)
{
  if (desc->files) {
    return write_dir_output(desc, outfd);
  }

  if (desc->response_buffer_size == 0) {
    if (desc->response_sock) {
      ssize_t r = read(desc->response_sock, desc->response_buffer,
          MAX_RESPONS_BUFFER_SIZE);
      if (r <= 0) {
        return -1;
      }
      desc->response_buffer_size = r;
    } else {
      return -1;
    }
  }

  ssize_t w = write(outfd, desc->response_buffer, desc->response_buffer_size);
  if (w > 0) {
    if (w < desc->response_buffer_size) {
      memmove(desc->response_buffer, &desc->response_buffer[w],
          desc->response_buffer_size - w);
    }
    desc->response_buffer_size -= w;
  }
  return w;
}

static void usage(const char * argv0)
{
  fprintf(stderr, "Krypto-IT HTTP/SCGI mirror service.\n");
  fprintf(stderr, "Usage:\n");
  fprintf(stderr, "%s [args...] <source_dir> <unix_socket_path>\n",
      argv0);
  fprintf(stderr, "%s [args...] <source_dir> <listen_ip>"
      " <tcp_port>\n", argv0);
  fprintf(stderr, "%s [args...] <source_dir> <unix_socket_path>"
      " <listen_ip> <tcp_port>\n\n", argv0);
  fprintf(stderr, "[args...]:\n");
  fprintf(stderr, " [-pidfile file.pid] - pid file path\n");
  fprintf(stderr, " [-logfile file.log] - log file path\n");
  fprintf(stderr, "\nVersion: %s\n", version_str);
  exit(1);
}

int main(int argc, char * argv[])
{
  if (argc < 3) {
    usage(argv[0]);
  }

  int arg_start = 1;
  for (; arg_start + 1 < argc; arg_start++) {
    if (argv[arg_start][0] != '-')
      break;
    if (strcmp(argv[arg_start], "-pidfile") == 0) {
      arg_start++;
      pid_file = argv[arg_start];
    } else if (strcmp(argv[arg_start], "-logfile") == 0) {
      arg_start++;
      log_file = argv[arg_start];
    }
  }

  if (arg_start + 1 >= argc) {
    usage(argv[0]);
  }

  files_dir = argv[arg_start];
  files_dir_len = strlen(files_dir);

  if (argc - arg_start == 2) {
    unix_listen = argv[arg_start + 1];
  } else if (argc - arg_start == 3) {
    tcp_listen = argv[arg_start + 1];
    tcp_port = atoi(argv[arg_start + 2]);
  } else if (argc - arg_start == 4) {
    unix_listen = argv[arg_start + 1];
    tcp_listen = argv[arg_start + 2];
    tcp_port = atoi(argv[arg_start + 3]);
  } else
    usage(argv[0]);

  daemon(0, 0);

  if (pid_file) {
    FILE * f = fopen(pid_file, "w");
    if (f) {
      size_t p = getpid();
      fprintf(f, "%zu", p);
      fclose(f);
    }
  }

#ifdef HAVE_LOGS
  if (log_file) {
    log_fd = open(log_file, O_CREAT | O_APPEND | O_NDELAY | O_WRONLY,
        S_IRUSR | S_IWUSR | S_IRGRP);
    if (log_fd > 0) {
      printf_log_ptr = printf_log;
    }
  }
#endif

  if (unix_listen) {
    fds[fds_fill].fd = open_unix_listen(unix_listen);
    fds[fds_fill].events = POLLIN;
    fds[fds_fill].revents = 0;
    fds_fill++;
  }

  if (tcp_listen) {
    fds[fds_fill].fd = open_tcp_listen(tcp_listen, tcp_port);
    fds[fds_fill].events = POLLIN;
    fds[fds_fill].revents = 0;
    fds_fill++;
  }

  signal(SIGTERM, signal_exit);
  signal(SIGINT, signal_exit);
  signal(SIGPIPE, SIG_IGN);

  fds_fill_listen = fds_fill;
  int cleanup;

  time_t last = 0;
  for (end_now = 0;!end_now;) {
    poll(fds, fds_fill, 100);
    cleanup = 0;

    for (nfds_t i = 0; i + i + fds_fill_listen < fds_fill; i++) {
      struct pollfd * current_fd = &fds[fds_fill_listen + i + i];
      struct request_desc * current_desc = &request_descs[i];

      if (current_fd->revents & POLLIN) {
        int r = process_headers(current_desc, current_fd->fd);
        if (r < 0) {
          close(current_fd->fd);
          current_fd->fd = 0;
          current_fd->events = 0;
          memset(current_desc, 0, sizeof(*current_desc));
          cleanup++;
          continue;
        }
        if (r == 0) {
          current_fd->events = POLLOUT;
          if ((current_desc->files == NULL) && (current_desc->response_sock)) {
            current_fd[1].fd = current_desc->response_sock;
            current_fd[1].events = POLLIN;
          } else {
            current_fd[1].fd = 0;
            current_fd[1].events = 0;
          }
        }
      } else if (current_fd->revents & (POLLERR | POLLHUP)) {
        close(current_fd->fd);
        current_fd->fd = 0;
        current_fd->events = 0;
        current_fd[1].fd = 0;
        current_fd[1].events = 0;
        if (current_desc->files)
          free(current_desc->files);
        memset(current_desc, 0, sizeof(*current_desc));
        cleanup++;
      } else if (current_fd->revents & POLLOUT) {
        if (current_desc->files || (current_desc->response_sock == 0)) {
          ssize_t r = write_output(current_desc, current_fd->fd);
          if (r < 0) {
            close(current_fd->fd);
            current_fd->fd = 0;
            current_fd->events = 0;
            current_fd[1].fd = 0;
            current_fd[1].events = 0;
            if (current_desc->files)
              free(current_desc->files);
            memset(current_desc, 0, sizeof(*current_desc));
            cleanup++;
          }
        } else if (((current_fd[1].revents & POLLIN) != 0) ||
            (current_desc->response_buffer_size)) {
          ssize_t r = write_output(current_desc, current_fd->fd);
          if (r < 0) {
            close(current_fd->fd);
            current_fd->fd = 0;
            current_fd->events = 0;
            close(current_desc->response_sock);
            current_fd[1].fd = 0;
            current_fd[1].events = 0;
            memset(current_desc, 0, sizeof(*current_desc));
            cleanup++;
          }
        } else if (current_fd[1].events & POLLIN) {
          current_fd->events = 0;
        } else if ((current_fd[1].fd == 0) &&
            (current_desc->response_buffer_size == 0)) {
          close(current_fd->fd);
            current_fd->fd = 0;
            current_fd->events = 0;
            close(current_desc->response_sock);
            current_fd[1].events = 0;
            memset(current_desc, 0, sizeof(*current_desc));
            cleanup++;
        }
      } else if (current_fd[1].revents & POLLIN) {
        current_fd->events = POLLOUT;
      } else if (current_fd[1].revents & (POLLERR | POLLHUP)) {
        write_output(current_desc, current_fd->fd);
        close(current_fd->fd);
        current_fd->fd = 0;
        current_fd->events = 0;
        close(current_desc->response_sock);
        current_fd[1].fd = 0;
        current_fd[1].events = 0;
        memset(current_desc, 0, sizeof(*current_desc));
        cleanup++;
      }
    }
    if (cleanup) {
      for (; (fds_fill_listen + 2 < fds_fill) && (fds[fds_fill - 2].fd == 0)
        && (fds[fds_fill - 1].fd == 0); fds_fill -= 2);
    }

    for (nfds_t i = 0; i < fds_fill_listen; i++) {
      struct pollfd * current_fd = &fds[i];

      if ((current_fd->revents & POLLIN) == 0)
        continue;

      int sock = accept(current_fd->fd, NULL, NULL);
      if (sock > 0) {
        size_t idx;
        for (idx = fds_fill_listen; fds[idx].fd != 0; idx += 2);

        fds[idx].fd = sock;
        fds[idx + 1].fd = 0;
        fds[idx].events = POLLIN;
        fds[idx + 1].events = 0;
        if (idx >= fds_fill)
          fds_fill = idx + 2;
      }
    }
  }

  for (nfds_t i = 0; (i < fds_fill_listen); i++)
    close(fds[i].fd);

  if (unix_listen) {
    unlink(unix_listen);
  }
#ifdef HAVE_LOGS
  if (log_fd > 0) {
    close(log_fd);
  }
#endif
  if (pid_file) {
    unlink(pid_file);
  }

  return 0;
}

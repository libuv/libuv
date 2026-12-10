/* Copyright libuv project contributors. All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include "uv.h"
#include "task.h"
#include <stdio.h>

#define IPV4_COUNT 3
#define IPV6_COUNT 9
#define ITERATIONS 1000000

static const uint8_t ipv4[][4] = {
    {192, 0, 2, 1},
    {198, 51, 100, 1},
    {203, 0, 113, 1}
};

static const uint8_t ipv6[][16] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 192, 0, 2, 1},
    {32, 1, 13, 184, 69, 0, 49, 0, 128, 78, 86, 108, 166, 55, 23, 40},
    {32, 1, 13, 184, 0, 0, 49, 0, 128, 78, 86, 108, 166, 55, 23, 40},
    {32, 1, 13, 184, 0, 0, 0, 0, 128, 78, 86, 108, 166, 55, 23, 40},
    {32, 1, 13, 184, 0, 0, 0, 0, 0, 0, 86, 108, 166, 55, 23, 40},
    {32, 1, 13, 184, 0, 0, 0, 0, 0, 0, 0, 0, 166, 55, 23, 40},
    {32, 1, 13, 184, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 23, 40},
    {32, 1, 13, 184, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
};

static const char *ipv4_str[] = {
    "192.0.2.1",
    "198.51.100.1",
    "203.0.113.1",
};

static const char *ipv6_str[] = {
    "::1",
    "::ffff:192.0.2.1",
    "2001:db8:4500:3100:804e:546c:a637:1728",
    "2001:db8::3100:804e:546c:a637:1728",
    "2001:db8::804e:546c:a637:1728",
    "2001:db8::546c:a637:1728",
    "2001:db8::a637:1728",
    "2001:db8::1728",
    "2001:db8::"
};


BENCHMARK_IMPL(inet_ntop4) {
  char dst[16];
  for (int n = 0; n < IPV4_COUNT; ++n) {
    uint64_t ns = uv_hrtime();
    for (int i = 0; i < ITERATIONS; ++i)
      uv_inet_ntop(AF_INET, ipv4[n], dst, 16);
    ns = (uv_hrtime() - ns) / ITERATIONS;
    fprintf(stderr, "%12s %luns (%.1fM/s)\n", ipv4_str[n], ns, 1e3 / ns);
    fflush(stderr);
  }
  MAKE_VALGRIND_HAPPY(uv_default_loop());
  return 0;
}


BENCHMARK_IMPL(inet_ntop6) {
  char dst[40];
  for (int n = 0; n < IPV6_COUNT; ++n) {
    uint64_t ns = uv_hrtime();
    for (int i = 0; i < ITERATIONS; ++i)
      uv_inet_ntop(AF_INET6, ipv6[n], dst, 40);
    ns = (uv_hrtime() - ns) / ITERATIONS;
    fprintf(stderr, "%38s %luns (%.1fM/s)\n", ipv6_str[n], ns, 1e3 / ns);
    fflush(stderr);
  }
  MAKE_VALGRIND_HAPPY(uv_default_loop());
  return 0;
}


BENCHMARK_IMPL(inet_pton4) {
  uint8_t dst[4];
  for (int n = 0; n < IPV4_COUNT; ++n) {
    uint64_t ns = uv_hrtime();
    for (int i = 0; i < ITERATIONS; ++i)
      uv_inet_pton(AF_INET, ipv4_str[n], dst);
    ns = (uv_hrtime() - ns) / ITERATIONS;
    fprintf(stderr, "%12s %luns (%.1fM/s)\n", ipv4_str[n], ns, 1e3 / ns);
    fflush(stderr);
  }
  MAKE_VALGRIND_HAPPY(uv_default_loop());
  return 0;
}


BENCHMARK_IMPL(inet_pton6) {
  uint8_t dst[16];
  for (int n = 0; n < IPV6_COUNT; ++n) {
    uint64_t ns = uv_hrtime();
    for (int i = 0; i < ITERATIONS; ++i)
      uv_inet_pton(AF_INET6, ipv6_str[n], dst);
    ns = (uv_hrtime() - ns) / ITERATIONS;
    fprintf(stderr, "%38s %luns (%.1fM/s)\n", ipv6_str[n], ns, 1e3 / ns);
    fflush(stderr);
  }
  MAKE_VALGRIND_HAPPY(uv_default_loop());
  return 0;
}

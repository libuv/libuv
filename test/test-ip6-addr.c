/* Copyright Joyent, Inc. and other Node contributors. All rights reserved.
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
#include <string.h>

#ifdef __linux__
# include <sys/socket.h>
# include <net/if.h>
#endif


TEST_IMPL(ip6_addr_link_local) {
#if defined(__CYGWIN__) || defined(__MSYS__)
  /* FIXME: Does Cygwin support this?  */
  RETURN_SKIP("FIXME: This test needs more investigation on Cygwin");
#endif
  char string_address[INET6_ADDRSTRLEN];
  uv_interface_address_t* addresses;
  uv_interface_address_t* address;
  struct sockaddr_in6 addr;
  unsigned int iface_index;
  const char* device_name;
  /* 40 bytes address, 16 bytes device name, plus reserve. */
  char scoped_addr[128];
  size_t scoped_addr_len;
  char interface_id[UV_IF_NAMESIZE];
  size_t interface_id_len;
  int count;
  int ix;
  int r;

  ASSERT_OK(uv_interface_addresses(&addresses, &count));

  for (ix = 0; ix < count; ix++) {
    address = addresses + ix;

    if (address->address.address6.sin6_family != AF_INET6)
      continue;

    ASSERT_OK(uv_inet_ntop(AF_INET6,
                           &address->address.address6.sin6_addr,
                           string_address,
                           sizeof(string_address)));

    /* Skip addresses that are not link-local. */
    if (strncmp(string_address, "fe80::", 6) != 0)
      continue;

    iface_index = address->address.address6.sin6_scope_id;
    device_name = address->name;

    scoped_addr_len = sizeof(scoped_addr);
    ASSERT_OK(uv_if_indextoname(iface_index,
                                scoped_addr,
                                &scoped_addr_len));
#ifndef _WIN32
    /* This assert fails on Windows, as Windows semantics are different. */
    ASSERT_OK(strcmp(device_name, scoped_addr));
#endif

    interface_id_len = sizeof(interface_id);
    r = uv_if_indextoiid(iface_index, interface_id, &interface_id_len);
    ASSERT_OK(r);
#ifdef _WIN32
    /* On Windows, the interface identifier is the numeric string of the index. */
    ASSERT_EQ(strtoul(interface_id, NULL, 10), iface_index);
#else
    /* On Unix/Linux, the interface identifier is the interface device name. */
    ASSERT_OK(strcmp(device_name, interface_id));
#endif

    snprintf(scoped_addr,
             sizeof(scoped_addr),
             "%s%%%s",
             string_address,
             interface_id);

    fprintf(stderr, "Testing link-local address %s "
            "(iface_index: 0x%02x, device_name: %s)\n",
            scoped_addr,
            iface_index,
            device_name);
    fflush(stderr);

    ASSERT_OK(uv_ip6_addr(scoped_addr, TEST_PORT, &addr));
    fprintf(stderr, "Got scope_id 0x%2x\n", (unsigned)addr.sin6_scope_id);
    fflush(stderr);
    ASSERT_EQ(iface_index, addr.sin6_scope_id);
  }

  uv_free_interface_addresses(addresses, count);

  scoped_addr_len = sizeof(scoped_addr);
  ASSERT_NE(0, uv_if_indextoname((unsigned int)-1,
                                 scoped_addr,
                                 &scoped_addr_len));

  MAKE_VALGRIND_HAPPY(uv_default_loop());
  return 0;
}


#define VERIFY(A, B)                                                          \
    ASSERT_OK(uv_inet_pton(AF_INET6, A, addr));                               \
    ASSERT_OK(memcmp(addr, B, 16));                                           \

TEST_IMPL(ip6_pton) {
  static const uint8_t ipv6[][16] = {
      {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
      {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1},
      {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 192, 0, 2, 1},
      {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 192, 0, 2, 1},
      {32, 1, 13, 184, 69, 0, 49, 0, 128, 78, 84, 108, 166, 55, 23, 40},
      {0, 0, 0, 0, 13, 184, 49, 0, 128, 78, 84, 108, 166, 55, 23, 40},
      {32, 1, 0, 0, 0, 0, 49, 0, 128, 78, 84, 108, 166, 55, 23, 40},
      {32, 1, 13, 184, 0, 0, 0, 0, 128, 78, 84, 108, 166, 55, 23, 40},
      {32, 1, 13, 184, 69, 0, 0, 0, 0, 0, 84, 108, 166, 55, 23, 40},
      {32, 1, 13, 184, 69, 0, 49, 0, 0, 0, 0, 0, 166, 55, 23, 40},
      {32, 1, 13, 184, 69, 0, 49, 0, 128, 78, 0, 0, 0, 0, 23, 40},
      {32, 1, 13, 184, 69, 0, 49, 0, 128, 78, 84, 108, 0, 0, 0, 0},
      {0, 0, 0, 0, 0, 0, 49, 0, 128, 78, 84, 108, 166, 55, 23, 40},
      {32, 1, 0, 0, 0, 0, 0, 0, 128, 78, 84, 108, 166, 55, 23, 40},
      {32, 1, 13, 184, 0, 0, 0, 0, 0, 0, 84, 108, 166, 55, 23, 40},
      {32, 1, 13, 184, 69, 0, 0, 0, 0, 0, 0, 0, 166, 55, 23, 40},
      {32, 1, 13, 184, 69, 0, 49, 0, 0, 0, 0, 0, 0, 0, 23, 40},
      {32, 1, 13, 184, 69, 0, 49, 0, 128, 78, 0, 0, 0, 0, 0, 0},
      {0, 0, 0, 0, 0, 0, 0, 0, 128, 78, 84, 108, 166, 55, 23, 40},
      {32, 1, 0, 0, 0, 0, 0, 0, 0, 0, 84, 108, 166, 55, 23, 40},
      {32, 1, 13, 184, 0, 0, 0, 0, 0, 0, 0, 0, 166, 55, 23, 40},
      {32, 1, 13, 184, 69, 0, 0, 0, 0, 0, 0, 0, 0, 0, 23, 40},
      {32, 1, 13, 184, 69, 0, 49, 0, 0, 0, 0, 0, 0, 0, 0, 0},
      {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 84, 108, 166, 55, 23, 40},
      {32, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 166, 55, 23, 40},
      {32, 1, 13, 184, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 23, 40},
      {32, 1, 13, 184, 69, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
      {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 166, 55, 23, 40},
      {32, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 23, 40},
      {32, 1, 13, 184, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
      {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 23, 40},
      {32, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
  };
  static const char *ipv6_str[] = {
      "::",
      "::1",
      "::192.0.2.1",
      "::ffff:192.0.2.1",
      "2001:db8:4500:3100:804e:546c:a637:1728",
      "::db8:3100:804e:546c:a637:1728",
      "2001::3100:804e:546c:a637:1728",
      "2001:db8::804e:546c:a637:1728",
      "2001:db8:4500::546c:a637:1728",
      "2001:db8:4500:3100::a637:1728",
      "2001:db8:4500:3100:804e::1728",
      "2001:db8:4500:3100:804e:546c::",
      "::3100:804e:546c:a637:1728",
      "2001::804e:546c:a637:1728",
      "2001:db8::546c:a637:1728",
      "2001:db8:4500::a637:1728",
      "2001:db8:4500:3100::1728",
      "2001:db8:4500:3100:804e::",
      "::804e:546c:a637:1728",
      "2001::546c:a637:1728",
      "2001:db8::a637:1728",
      "2001:db8:4500::1728",
      "2001:db8:4500:3100::",
      "::546c:a637:1728",
      "2001::a637:1728",
      "2001:db8::1728",
      "2001:db8:4500::",
      "::166.55.23.40",
      "2001::1728",
      "2001:db8::",
      "::1728",
      "2001::",
      "2001:db8:4500:3100:804e:546c:166.55.23.40",
      "::db8:3100:804e:546c:166.55.23.40",
      "2001::3100:804e:546c:166.55.23.40",
      "2001:db8::804e:546c:166.55.23.40",
      "2001:db8:4500::546c:166.55.23.40",
      "2001:db8:4500:3100::166.55.23.40",
      "::3100:804e:546c:166.55.23.40",
      "2001::804e:546c:166.55.23.40",
      "2001:db8::546c:166.55.23.40",
      "2001:db8:4500::166.55.23.40",
      "::804e:546c:166.55.23.40",
      "2001::546c:166.55.23.40",
      "2001:db8::166.55.23.40",
      "::546c:166.55.23.40",
      "2001::166.55.23.40",
      ":2001:db8::1",
      "2001:db8::1:",
      "2001",
      "20010db8::1",
      "2001:db8:::1",
      "2001:db8:4500:3100:804e:546c:abcd:166.55.23.40",
      "2001:db8::1:0::2",
      "2001:db8:4500:3100:804e:546c:a637:17281234",
      "2001:db8:4500:3100:804e:546c:a637:1728:1234",
      "2001:db8:4500:3100:804e:546c:a637:1728::",
      "0::1:1:1:1:1:1:1",
      "2001:db8:4500:3100:804e:546c:a637",
      "192.0.2.1",
      "166.55.23.40::"
  };
  uint8_t addr[16];

  /* Test bad inputs */
  for (int i = 47; i < 61; ++i) {
    ASSERT_NE(0, uv_inet_pton(AF_INET6, ipv6_str[i], addr));
  }

  /* Test embedded interface name */
  VERIFY("2001:db8::%en1", ipv6[29])
  VERIFY("2001:db8::%%%%", ipv6[29])
  VERIFY("2001:db8::%en1:1.2.3.4", ipv6[29])

  /* Verify outputs */
  for (int i = 0; i < 32; ++i) {
    VERIFY(ipv6_str[i], ipv6[i])
  }
  VERIFY("2001:db8:4500:3100:804e:546c:166.55.23.40", ipv6[4])
  VERIFY("::db8:3100:804e:546c:166.55.23.40", ipv6[5])
  VERIFY("2001::3100:804e:546c:166.55.23.40", ipv6[6])
  VERIFY("2001:db8::804e:546c:166.55.23.40", ipv6[7])
  VERIFY("2001:db8:4500::546c:166.55.23.40", ipv6[8])
  VERIFY("2001:db8:4500:3100::166.55.23.40", ipv6[9])
  VERIFY("::3100:804e:546c:166.55.23.40", ipv6[12])
  VERIFY("2001::804e:546c:166.55.23.40", ipv6[13])
  VERIFY("2001:db8::546c:166.55.23.40", ipv6[14])
  VERIFY("2001:db8:4500::166.55.23.40", ipv6[15])
  VERIFY("::804e:546c:166.55.23.40", ipv6[18])
  VERIFY("2001::546c:166.55.23.40", ipv6[19])
  VERIFY("2001:db8::166.55.23.40", ipv6[20])
  VERIFY("::546c:166.55.23.40", ipv6[23])
  VERIFY("2001::166.55.23.40", ipv6[24])

  MAKE_VALGRIND_HAPPY(uv_default_loop());
  return 0;
}

#undef VERIFY

TEST_IMPL(ip6_sin6_len) {
  struct sockaddr_in6 s;
  ASSERT_OK(uv_ip6_addr("::", 0, &s));
#ifdef SIN6_LEN
  ASSERT_EQ(s.sin6_len, sizeof(s));
#endif
  return 0;
}

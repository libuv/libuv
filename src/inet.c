/*
 * Copyright (c) 2004 by Internet Systems Consortium, Inc. ("ISC")
 * Copyright (c) 1996-1999 by Internet Software Consortium.
 * Copyright (c) 2012-2026 by libuv project contributors.
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND ISC DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS.  IN NO EVENT SHALL ISC BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT
 * OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

/* Partially derived from Ada:
 * https://github.com/ada-url/ada/blob/v4.1.1/include/ada/checkers-inl.h
 * https://github.com/ada-url/ada/blob/v4.1.1/include/ada/url_ip-inl.h
 * https://github.com/ada-url/ada/blob/v4.1.1/src/serializers.cpp
 */

#include "uv.h"
#include "uv-common.h"

#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#if !defined(_WIN32)
# include <net/if.h> /* if_nametoindex */
#endif

/* INET6_ADDRSTRLEN is needed for a full IPv4-mapped IPv6 address
 * for the given platform plus a NUL byte. In posix this is defined to be 46.
 * On Windows this buffer needs 65 bytes for additional optional
 * formatting marks that may be present.
 */
#define UV__INET_ADDRSTRLEN         16
#define UV__INET6_ADDRSTRLEN        65


static int inet_ntop4(const uint8_t *src, char *dst, size_t size);
static int inet_ntop6(const uint8_t *src, char *dst, size_t size);
static int inet_pton4(const char *src, void *dst);
static int inet_pton6(const char *src, void *dst);


int uv_inet_ntop(int af, const void* src, char* dst, size_t size) {
  switch (af) {
  case AF_INET:
    return (inet_ntop4(src, dst, size));
  case AF_INET6:
    return (inet_ntop6(src, dst, size));
  default:
    return UV_EAFNOSUPPORT;
  }
  /* NOTREACHED */
}


static inline char *write_octet(char *p, uint8_t v) {
  static const char pairs[] =
      "000102030405060708091011121314151617181920212223242526272829303132333435"
      "363738394041424344454647484950515253545556575859606162636465666768697071"
      "72737475767778798081828384858687888990919293949596979899";
  if (v < 10) {
    *p++ = '0' + v;
  } else if (v < 100) {
    memcpy(p, &pairs[v * 2], 2);
    p += 2;
  } else {
    *p++ = '0' + v / 100;
    memcpy(p, &pairs[v % 100 * 2], 2);
    p += 2;
  }
  return p;
}


static int inet_ntop4(const uint8_t *src, char *dst, size_t size) {
  char tmp[UV__INET_ADDRSTRLEN], *p = tmp;
  p = write_octet(p, src[0]);
  *p++ = '.';
  p = write_octet(p, src[1]);
  *p++ = '.';
  p = write_octet(p, src[2]);
  *p++ = '.';
  p = write_octet(p, src[3]);
  *p++ = '\0';
  if ((size_t)(p - tmp) > size)
    return UV_ENOSPC;
  memcpy(dst, tmp, p - tmp);
  return 0;
}


static inline char *write_piece(char *p, uint16_t v) {
  static const char hex[] = "0123456789abcdef";
  if (v >= 0x1000) {
    *p++ = hex[(v >> 12) & 0xF];
    *p++ = hex[(v >> 8) & 0xF];
    *p++ = hex[(v >> 4) & 0xF];
    *p++ = hex[v & 0xF];
  } else if (v >= 0x100) {
    *p++ = hex[(v >> 8) & 0xF];
    *p++ = hex[(v >> 4) & 0xF];
    *p++ = hex[v & 0xF];
  } else if (v >= 0x10) {
    *p++ = hex[(v >> 4) & 0xF];
    *p++ = hex[v & 0xF];
  } else {
    *p++ = hex[v & 0xF];
  }
  return p;
}


static int inet_ntop6(const uint8_t *src, char *dst, size_t size) {
  uint16_t pieces[8];
  char tmp[40], *p = tmp;
  int zs = -1, zl = 0;

  /* Find the start (zs) and length (zl) of the longest run of zeroes */
  for (int i = 0, z = 0; i < 8; ++i) {
    uint16_t v;
    memcpy(&v, &src[i * 2], 2);
    if (v == 0) {
      if (++z > zl) {
        zs = i - z + 1;
        zl = z;
      }
    } else {
      z = 0;
    }
    pieces[i] = ntohs(v);
  }

  if (zs == 0 && ((zl == 5 && pieces[5] == 0xFFFF) || zl == 6)) {
    /* IPv4-compatible or IPv4-mapped IPv6 address */
    memcpy(p, "::ffff:", 8);
    p += zl == 5 ? 7 : 2;
    inet_ntop4(&src[12], p, UV__INET_ADDRSTRLEN);
    p += strlen(p) + 1;
  } else if (zl < 2) {
    /* Address without "::" */
    p = write_piece(p, pieces[0]);
    for (int i = 1; i < 8; ++i) {
      *p++ = ':';
      p = write_piece(p, pieces[i]);
    }
    *p++ = '\0';
  } else {
    /* Address with "::" */
    if (zs == 0)
      *p++ = ':';
    for (int i = 0; i < zs; ++i) {
      p = write_piece(p, pieces[i]);
      *p++ = ':';
    }
    for (int i = zs + zl; i < 8; ++i) {
      *p++ = ':';
      p = write_piece(p, pieces[i]);
    }
    if (zs + zl == 8)
      *p++ = ':';
    *p++ = '\0';
  }

  if ((size_t)(p - tmp) > size)
    return UV_ENOSPC;
  memcpy(dst, tmp, p - tmp);
  return 0;
}


int uv_inet_pton(int af, const char* src, void* dst) {
  if (src == NULL || dst == NULL)
    return UV_EINVAL;

  switch (af) {
  case AF_INET:
    return (inet_pton4(src, dst));
  case AF_INET6: {
    const char *p;
    p = strchr(src, '%');
    if (p != NULL) {
      int len;
      char s[UV__INET6_ADDRSTRLEN];
      len = p - src;
      if (len > UV__INET6_ADDRSTRLEN-1)
        return UV_EINVAL;
      memcpy(s, src, len);
      s[len] = '\0';
      return inet_pton6(s, dst);
    } else
      return inet_pton6(src, dst);
  }
  default:
    return UV_EAFNOSUPPORT;
  }
  /* NOTREACHED */
}


static int inet_pton4(const char *src, void *dst) {
  uint8_t tmp[4], *p = tmp;
  char c;
  for (int i = 0; i < 4; ++i) {
    int v;
    c = *src++;
    if (c >= '0' && c <= '9') {
      v = c - '0';
      c = *src++;
      if (c >= '0' && c <= '9') {
        if (v == 0)
          return UV_EINVAL;
        v = 10 * v + c - '0';
        c = *src++;
        if (c >= '0' && c <= '9') {
          v = 10 * v + c - '0';
          if (v > 255)
            return UV_EINVAL;
          c = *src++;
        }
      }
    } else {
      return UV_EINVAL;
    }
    if (i < 3 && c != '.')
      return UV_EINVAL;
    *p++ = v;
  }
  if (c != '\0')
    return UV_EINVAL;
  memcpy(dst, tmp, 4);
  return 0;
}


static int inet_pton6(const char *src, void *dst) {
  /* Case-insensitive ASCII code to hex digit lookup table */
  static const signed char hex[] = {
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 1, 2, 3, 4, 5, 6, 7,
      8, 9, -1, -1, -1, -1, -1, -1, -1, 10, 11, 12, 13, 14, 15, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, 10, 11, 12, 13, 14, 15, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
  };
  uint16_t tmp[8], *p = tmp, *pend = tmp + 8, *pzero = NULL;

  /* Stray leading ':' is invalid but "::" is not */
  if (src[0] == ':' && src[1] != ':')
    return UV_EINVAL;

  for (;;) {
    const char *start = src;
    unsigned char c = *src++;
    if (hex[c] >= 0) {
      int v = hex[c];
      c = *src++;
      if (hex[c] >= 0) {
        v = (v << 4) | hex[c];
        c = *src++;
        if (hex[c] >= 0) {
          v = (v << 4) | hex[c];
          c = *src++;
          if (hex[c] >= 0) {
            v = (v << 4) | hex[c];
            c = *src++;
          }
        }
      }
      if (c == '.') {  /* Embedded IPv4 address */
        if (pend - p < 2 || inet_pton4(start, p))
          return UV_EINVAL;
        p += 2;
        break;  /* inet_pton4() succeeded so it's the end of src */
      }
      *p++ = htons(v);
    }
    if (c == ':') {
      if (*src == ':') {
        if (p == pend || pzero)
          return UV_EINVAL;
        *p++ = 0;  /* "::" takes one hex piece */
        pzero = p;
        ++src;
        if (*src == '\0')
          break;
      }
      if (p == pend || hex[(unsigned char)*src] < 0)
        return UV_EINVAL;
      continue;
    }
    if (c == '\0')
      break;
    return UV_EINVAL;
  }

  if (pzero) {
    /* Expand compressed zeroes */
    size_t hole = pend - p;
    while (--p >= pzero)
      *(p + hole) = *p;
    memset(pzero, 0, hole * 2);
  } else if (p < pend) {
    return UV_EINVAL;
  }

  memcpy(dst, tmp, 16);
  return 0;
}


int uv_ip4_addr(const char* ip, int port, uv_sockaddr_in_t* addr) {
  memset(addr, 0, sizeof(*addr));
  addr->sin_family = AF_INET;
  addr->sin_port = htons(port);
#ifdef SIN6_LEN
  addr->sin_len = sizeof(*addr);
#endif
  return uv_inet_pton(AF_INET, ip, &(addr->sin_addr.s_addr));
}


int uv_ip6_addr(const char* ip, int port, uv_sockaddr_in6_t* addr) {
  char address_part[UV__INET6_ADDRSTRLEN];
  size_t address_part_size;
  const char* zone_index;

  memset(addr, 0, sizeof(*addr));
  addr->sin6_family = AF_INET6;
  addr->sin6_port = htons(port);
#ifdef SIN6_LEN
  addr->sin6_len = sizeof(*addr);
#endif

  zone_index = strchr(ip, '%');
  if (zone_index != NULL) {
    address_part_size = zone_index - ip;
    if (address_part_size >= sizeof(address_part))
      address_part_size = sizeof(address_part) - 1;

    memcpy(address_part, ip, address_part_size);
    address_part[address_part_size] = '\0';
    ip = address_part;

    zone_index++; /* skip '%' */
    /* NOTE: unknown interface (id=0) is silently ignored */
#ifdef _WIN32
    addr->sin6_scope_id = atoi(zone_index);
#else
    addr->sin6_scope_id = if_nametoindex(zone_index);
#endif
  }

  return uv_inet_pton(AF_INET6, ip, &addr->sin6_addr);
}


int uv_ip4_name(const uv_sockaddr_in_t* src, char* dst, size_t size) {
  return uv_inet_ntop(AF_INET, &src->sin_addr, dst, size);
}


int uv_ip6_name(const uv_sockaddr_in6_t* src, char* dst, size_t size) {
  return uv_inet_ntop(AF_INET6, &src->sin6_addr, dst, size);
}


int uv_ip_name(const uv_sockaddr_t* src, char *dst, size_t size) {
  switch (src->sa_family) {
  case AF_INET:
    return uv_inet_ntop(AF_INET, &((uv_sockaddr_in_t*)src)->sin_addr,
                        dst, size);
  case AF_INET6:
    return uv_inet_ntop(AF_INET6, &((uv_sockaddr_in6_t*)src)->sin6_addr,
                        dst, size);
  default:
    return UV_EAFNOSUPPORT;
  }
}

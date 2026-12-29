/* Copyright The libuv project and contributors. All rights reserved.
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

/* This blank UV_EXTERN squelches "‘uv_wtf8_to_utf16’ redeclared without
 * dllimport attribute: previous dllimport ignored" warnings. We neither want
 * or need dllimport or dllexport, we just include the source file verbatim.
 * It's kind of sloppy because we end up with duplicate symbols, one in
 * libuv.dll and one in this translation unit, but it works out fine in
 * the end.
 */
#define UV_EXTERN
#include "task.h"
#define uv__malloc malloc
#include "../src/idna.c"
#include <string.h>

TEST_IMPL(utf8_decode1) {
  static const char invalid[][5] = {
    "\xE2\x41\x42",
    "\xE2\xC1\xC2",
    "\xF1\x41\x42\x80",
    "\xF1\x41\x80\x42",
    "\xF1\x80\x41\x42",
    "\xF1\xC1\xC2\x80",
    "\xF1\xC1\x80\xC2",
    "\xF1\x80\xC1\xC2",
    "\xF1\x01\x41\xC1"
  };
  static const char truncated[][4] = {
    "\xC3",
    "\xE2\x80",
    "\xF0\x90",
    "\xF4\x8F\xBF"
  };
  const char* p;
  char b[32];
  size_t j;
  int i;

  /* ASCII. */
  p = b;
  snprintf(b, sizeof(b), "%c\x7F", 0x00);
  ASSERT_OK(uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 1);
  ASSERT_EQ(127, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 2);

  /* Two-byte sequences. */
  p = b;
  snprintf(b, sizeof(b), "%s", "\xC2\x80\xDF\xBF");
  ASSERT_EQ(128, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 2);
  ASSERT_EQ(0x7FF, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 4);

  /* Three-byte sequences. */
  p = b;
  snprintf(b, sizeof(b), "%s", "\xE0\xA0\x80\xEF\xBF\xBF");
  ASSERT_EQ(0x800, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 3);
  ASSERT_EQ(0xFFFF, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 6);

  /* Four-byte sequences. */
  p = b;
  snprintf(b, sizeof(b), "%s", "\xF0\x90\x80\x80\xF4\x8F\xBF\xBF");
  ASSERT_EQ(0x10000, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 4);
  ASSERT_EQ(0x10FFFF, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 8);

  /* Four-byte sequences > U+10FFFF; disallowed. */
  p = b;
  snprintf(b, sizeof(b), "%s", "\xF4\x90\xC0\xC0\xF7\xBF\xBF\xBF");
  ASSERT_EQ((unsigned) -1, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 4);
  ASSERT_EQ((unsigned) -1, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 8);

  /* Overlong; disallowed. */
  p = b;
  snprintf(b, sizeof(b), "%s", "\xC0\x80\xC1\x80");
  ASSERT_EQ((unsigned) -1, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 2);
  ASSERT_EQ((unsigned) -1, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 4);

  /* Surrogate pairs; disallowed. */
  p = b;
  snprintf(b, sizeof(b), "%s", "\xED\xA0\x80\xED\xA3\xBF");
  ASSERT_EQ((unsigned) -1, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 3);
  ASSERT_EQ((unsigned) -1, uv__utf8_decode1(&p, b + sizeof(b)));
  ASSERT_PTR_EQ(p, b + 6);

  /* Simply illegal. */
  p = b;
  snprintf(b, sizeof(b), "%s", "\xF8\xF9\xFA\xFB\xFC\xFD\xFE\xFF");

  for (i = 1; i <= 8; i++) {
    ASSERT_EQ((unsigned) -1, uv__utf8_decode1(&p, b + sizeof(b)));
    ASSERT_PTR_EQ(p, b + i);
  }

  /* Invalid continuation bytes must not cancel each other out. */
  for (j = 0; j < ARRAY_SIZE(invalid); j++) {
    p = invalid[j];
    ASSERT_EQ((unsigned) -1,
              uv__utf8_decode1(&p, invalid[j] + strlen(invalid[j])));
    ASSERT_PTR_EQ(p, invalid[j] + strlen(invalid[j]));
  }

  /* A sequence cut short by the end of the input is not a shorter one. */
  for (j = 0; j < ARRAY_SIZE(truncated); j++) {
    p = truncated[j];
    ASSERT_EQ((unsigned) -1,
              uv__utf8_decode1(&p, truncated[j] + strlen(truncated[j])));
    ASSERT_PTR_EQ(p, truncated[j] + 1);
  }

  return 0;
}

TEST_IMPL(utf8_decode1_overrun) {
  const char* p;
  char b[1];
  char c[1];

  /* Single byte. */
  p = b;
  b[0] = 0x7F;
  ASSERT_EQ(0x7F, uv__utf8_decode1(&p, b + 1));
  ASSERT_PTR_EQ(p, b + 1);

  /* Multi-byte. */
  p = b;
  b[0] = 0xC0;
  ASSERT_EQ((unsigned) -1, uv__utf8_decode1(&p, b + 1));
  ASSERT_PTR_EQ(p, b + 1);

  b[0] = 0x7F;
  ASSERT_EQ(UV_EINVAL, uv__idna_toascii(b, b + 0, c, c + 1));
  ASSERT_EQ(UV_EINVAL, uv__idna_toascii(b, b + 1, c, c + 1));

  return 0;
}

/* Doesn't work on z/OS because that platform uses EBCDIC, not ASCII. */
#ifndef __MVS__

#define F(input, err)                                                         \
  do {                                                                        \
    char d[256] = {0};                                                        \
    static const char s[] = "" input "";                                      \
    ASSERT_EQ(err, uv__idna_toascii(s, s + sizeof(s) - 1, d, d + sizeof(d))); \
  } while (0)

#define T(input, expected)                                                    \
  do {                                                                        \
    long n;                                                                   \
    char d1[256] = {0};                                                       \
    char d2[256] = {0};                                                       \
    static const char s[] = "" input "";                                      \
    n = uv__idna_toascii(s, s + sizeof(s) - 1, d1, d1 + sizeof(d1));          \
    ASSERT_EQ(n, sizeof(expected));                                           \
    ASSERT_OK(memcmp(d1, expected, n));                                       \
    /* Sanity check: encoding twice should not change the output. */          \
    n = uv__idna_toascii(d1, d1 + strlen(d1), d2, d2 + sizeof(d2));           \
    ASSERT_EQ(n, sizeof(expected));                                           \
    ASSERT_OK(memcmp(d2, expected, n));                                       \
    ASSERT_OK(memcmp(d1, d2, sizeof(d2)));                                    \
  } while (0)

TEST_IMPL(idna_toascii) {
  /* Illegal inputs. */
  F("\xC0\x80\xC1\x80", UV_EINVAL);  /* Overlong UTF-8 sequence. */
  F("\xC0\x80\xC1\x80.com", UV_EINVAL);  /* Overlong UTF-8 sequence. */
  F("", UV_EINVAL);
  F("\xE2\x41\x42", UV_EINVAL);
  F("\xE2\xC1\xC2.com", UV_EINVAL);
  F("\xF1\x41\x42\x80", UV_EINVAL);
  F("\xF1\x41\x80\x42.com", UV_EINVAL);
  F("\xF1\x80\x41\x42", UV_EINVAL);
  F("\xF1\x01\x41\xC1.com", UV_EINVAL);
  F("\xE2\x80", UV_EINVAL);  /* Truncated UTF-8 sequence. */
  F("example.\xF0\x90", UV_EINVAL);  /* Truncated UTF-8 sequence. */
  F("\xF4\x8F\xBF", UV_EINVAL);  /* Truncated UTF-8 sequence. */
  /* No conversion. */
  T(".", ".");
  T(".com", ".com");
  T("example", "example");
  T("example-", "example-");
  T("straße.de", "xn--strae-oqa.de");
  /* Test cases adapted from punycode.js. Most are from RFC 3492. */
  T("foo.bar", "foo.bar");
  T("mañana.com", "xn--maana-pta.com");
  T("example.com.", "example.com.");
  T("bücher.com", "xn--bcher-kva.com");
  T("café.com", "xn--caf-dma.com");
  T("café.café.com", "xn--caf-dma.xn--caf-dma.com");
  T("☃-⌘.com", "xn----dqo34k.com");
  T("퐀☃-⌘.com", "xn----dqo34kn65z.com");
  T("💩.la", "xn--ls8h.la");
  T("mañana.com", "xn--maana-pta.com");
  T("mañana。com", "xn--maana-pta.com");
  T("mañana．com", "xn--maana-pta.com");
  T("mañana｡com", "xn--maana-pta.com");
  T("ü", "xn--tda");
  T(".ü", ".xn--tda");
  T("ü.ü", "xn--tda.xn--tda");
  T("ü.ü.", "xn--tda.xn--tda.");
  T("üëäö♥", "xn--4can8av2009b");
  T("Willst du die Blüthe des frühen, die Früchte des späteren Jahres",
    "xn--Willst du die Blthe des frhen, "
    "die Frchte des spteren Jahres-x9e96lkal");
  T("ليهمابتكلموشعربي؟", "xn--egbpdaj6bu4bxfgehfvwxn");
  T("他们为什么不说中文", "xn--ihqwcrb4cv8a8dqg056pqjye");
  T("他們爲什麽不說中文", "xn--ihqwctvzc91f659drss3x8bo0yb");
  T("Pročprostěnemluvíčesky", "xn--Proprostnemluvesky-uyb24dma41a");
  T("למההםפשוטלאמדבריםעברית", "xn--4dbcagdahymbxekheh6e0a7fei0b");
  T("यहलोगहिन्दीक्योंनहींबोलसकतेहैं",
    "xn--i1baa7eci9glrd9b2ae1bj0hfcgg6iyaf8o0a1dig0cd");
  T("なぜみんな日本語を話してくれないのか",
    "xn--n8jok5ay5dzabd5bym9f0cm5685rrjetr6pdxa");
  T("세계의모든사람들이한국어를이해한다면얼마나좋을까",
    "xn--989aomsvi5e83db1d2a355cv1e0vak1d"
    "wrv93d5xbh15a0dt30a5jpsd879ccm6fea98c");
  T("почемужеонинеговорятпорусски", "xn--b1abfaaepdrnnbgefbadotcwatmq2g4l");
  T("PorquénopuedensimplementehablarenEspañol",
    "xn--PorqunopuedensimplementehablarenEspaol-fmd56a");
  T("TạisaohọkhôngthểchỉnóitiếngViệt",
    "xn--TisaohkhngthchnitingVit-kjcr8268qyxafd2f1b9g");
  T("3年B組金八先生", "xn--3B-ww4c5e180e575a65lsy2b");
  T("安室奈美恵-with-SUPER-MONKEYS",
    "xn---with-SUPER-MONKEYS-pc58ag80a8qai00g7n9n");
  T("Hello-Another-Way-それぞれの場所",
    "xn--Hello-Another-Way--fc4qua05auwb3674vfr0b");
  T("ひとつ屋根の下2", "xn--2-u9tlzr9756bt3uc0v");
  T("MajiでKoiする5秒前", "xn--MajiKoi5-783gue6qz075azm5e");
  T("パフィーdeルンバ", "xn--de-jg4avhby1noc0d");
  T("そのスピードで", "xn--d9juau41awczczp");
  T("-> $1.00 <-", "-> $1.00 <-");
  /* Test cases from https://unicode.org/reports/tr46/ */
  T("faß.de", "xn--fa-hia.de");
  T("βόλος.com", "xn--nxasmm1c.com");
  T("ශ්‍රී.com", "xn--10cl1a0b660p.com");
  T("نامه‌ای.com", "xn--mgba3gch31f060k.com");
  /* Non-ASCII dot separators between pure-ASCII labels. */
  T("example。com", "example.com");
  T("。com", ".com");
  T("example。", "example.");
  T("。", ".");
  /* Mixed ASCII and IDN multi-label hostnames. */
  T("api.café.service.example.com", "api.xn--caf-dma.service.example.com");
  /* First-step Punycode damp boundary (delta = 6300 = 9 * 700). */
  T("\xE1\xA4\x9C\xE1\xA5\x84", "xn--9efzf");
  /* Pure-ASCII SWAR length & high-bit boundary sweep (1..35 bytes). */
  {
    char in[40];
    char out[40];
    size_t len;
    size_t pos;
    ssize_t rc;

    for (len = 1; len <= 35; len++) {
      for (pos = 0; pos < len; pos++)
        in[pos] = (char) ('a' + (pos % 26));
      if (len > 4)
        in[len / 2] = '.';

      /* Exact buffer fit: capacity == len + 1. */
      memset(out, 0x5A, sizeof(out));
      rc = uv__idna_toascii(in, in + len, out, out + len + 1);
      ASSERT_EQ(rc, (ssize_t) (len + 1));
      ASSERT_OK(memcmp(out, in, len));
      ASSERT_EQ(out[len], '\0');
      ASSERT_EQ((unsigned char) out[len + 1], 0x5A);

      /* One byte short: capacity == len must fail with UV_EINVAL. */
      memset(out, 0x5A, sizeof(out));
      rc = uv__idna_toascii(in, in + len, out, out + len);
      ASSERT_EQ(rc, UV_EINVAL);
      ASSERT_EQ((unsigned char) out[len], 0x5A);

      /* Flip bit 7 at every single byte offset in [0, len). */
      for (pos = 0; pos < len; pos++) {
        char saved = in[pos];
        in[pos] = (char) (saved | 0x80);
        ASSERT_EQ(UV_EINVAL,
                  uv__idna_toascii(in, in + len, out, out + sizeof(out)));
        in[pos] = saved;
      }
    }
  }
  /* Embedded NUL and 0x7F remain pure ASCII. */
  {
    static const char nul_in[] = { 'a', '\0', 'b', 0x7F };
    char out[16];
    ssize_t rc;

    rc = uv__idna_toascii(nul_in, nul_in + sizeof(nul_in), out,
                          out + sizeof(out));
    ASSERT_EQ(rc, (ssize_t) (sizeof(nul_in) + 1));
    ASSERT_OK(memcmp(out, nul_in, sizeof(nul_in)));
    ASSERT_EQ(out[sizeof(nul_in)], '\0');
  }
  /* IDN labels at and above the 64-codepoint stack-cache cutoff. */
  T("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaé",
    "xn--aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa-1pf");
  T("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaé",
    "xn--aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa-2sf");
  T("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaé",
    "xn--aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa-3vf");
  T("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    "aaaaaaaaaaaa\xC2\x80éê中.example.com",
    "xn--aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    "aaaaaaaaaaaaaaaa-gca403fjc49109f.example.com");
  /* Tight output buffer on mixed IDN label must fail cleanly in bounds. */
  {
    static const char mixed[] = "caf\xC3\xA9.example.com";
    char out[16];

    memset(out, 0x5A, sizeof(out));
    ASSERT_EQ(UV_EINVAL,
              uv__idna_toascii(mixed, mixed + sizeof(mixed) - 1, out,
                               out + 14));
    ASSERT_EQ((unsigned char) out[14], 0x5A);
  }
  /* Punycode delta overflow (>3856 ASCII + U+10FFFF) returns UV_E2BIG. */
  {
    char big[3904];
    char out[256];

    memset(big, 'a', 3900);
    big[3900] = (char) 0xF4;
    big[3901] = (char) 0x8F;
    big[3902] = (char) 0xBF;
    big[3903] = (char) 0xBF;
    ASSERT_EQ(UV_E2BIG,
              uv__idna_toascii(big, big + sizeof(big), out, out + sizeof(out)));
  }
  return 0;
}

#undef T

#endif  /* __MVS__ */

TEST_IMPL(wtf8) {
  static const char input[] = "ᜄȺy𐞲:𞢢𘴇𐀀'¥3̞[<i$";
  uint16_t buf[32];
  ssize_t len;

  len = uv_wtf8_length_as_utf16(input);
  ASSERT_GT(len, 0);
  ASSERT_LT(len, ARRAY_SIZE(buf));
  uv_wtf8_to_utf16(input, buf, len);

  /* Test 0x10FFFF, max unicode character */
  static const char input_max[] = "\xF4\x8F\xBF\xBF";

  len = uv_wtf8_length_as_utf16(input_max);
  ASSERT_GT(len, 0);
  ASSERT_LT(len, ARRAY_SIZE(buf));
  uv_wtf8_to_utf16(input_max, buf, len);

  /* Invalid start byte for UTF-8/WTF-8 sequence */
  ASSERT_EQ(UV_EINVAL, uv_wtf8_length_as_utf16("\xFF"));

  /* Overlong 3- and 4-byte encodings of '/' must be rejected. */
  ASSERT_EQ(UV_EINVAL, uv_wtf8_length_as_utf16("\xE0\x80\xAF"));
  ASSERT_EQ(UV_EINVAL, uv_wtf8_length_as_utf16("\xF0\x80\x80\xAF"));

  /* The shortest 3- and 4-byte encodings, and a lone surrogate, are valid. */
  ASSERT_EQ(2, uv_wtf8_length_as_utf16("\xE0\xA0\x80"));
  ASSERT_EQ(3, uv_wtf8_length_as_utf16("\xF0\x90\x80\x80"));
  ASSERT_EQ(2, uv_wtf8_length_as_utf16("\xED\xA0\x80"));
  return 0;
}

TEST_IMPL(utf16_to_wtf8_exact_fill) {
  /* Regression test for the off-by-one NUL write in uv_utf16_to_wtf8().
   *
   * The API contract says target_len_ptr excludes space for the NUL terminator.
   * The caller must pass (buffer_size - 1) so that the NUL written at
   * target[target_len] stays in bounds.
   *
   * U+4E2D encodes to 3 UTF-8 bytes (0xE4 0xB8 0xAD). With a buffer of size N
   * (divisible by 3) and N/3 input characters, the worst-case output exactly
   * fills the data portion. Passing target_len = N - 1 must keep the NUL inside
   * the buffer, and passing target_len = N would write one byte past the end.
   */
  static const size_t sizes[] = { 3, 6, 48, 96, 192 };
  size_t i;

  for (i = 0; i < ARRAY_SIZE(sizes); i++) {
    size_t buf_size = sizes[i];
    size_t num_chars = buf_size / 3;
    char mem[200];
    uint16_t utf16[200];
    char* target;
    size_t target_len;
    size_t j;

    ASSERT_NOT_NULL(mem);
    ASSERT_NOT_NULL(utf16);

    /* Fill entire region including canary with 0xAA. */
    memset(mem, 0xAA, buf_size + 1);
    for (j = 0; j < num_chars; j++)
      utf16[j] = 0x4E2D;  /* U+4E2D (中) — 3-byte UTF-8 */

    /* Correct usage: target_len = buf_size - 1 reserves space for NUL. */
    target = mem;
    target_len = buf_size - 1;
    uv_utf16_to_wtf8(utf16, num_chars, &target, &target_len);

    /* NUL must land inside the buffer; canary byte must be untouched. */
    ASSERT_EQ((unsigned char) mem[buf_size], 0xAA);
  }

  return 0;
}


TEST_IMPL(utf16_to_wtf8_enobufs_len) {
  static const uint16_t u2[] = { 0x00E9, 0 };          /* 2-byte UTF-8 */
  static const uint16_t u3[] = { 0x4E2D, 0 };          /* 3-byte UTF-8 */
  static const uint16_t u4[] = { 0xD83D, 0xDE00, 0 };  /* 4-byte UTF-8 */
  static const uint16_t multi[] = { 0x0041, 0x4E2D, 0 }; /* 1 + 3 = 4 bytes */
  char buf[16];
  char* target;
  size_t len;
  size_t cap;

  /* 2-byte char into 1-byte capacity */
  target = buf;
  len = 1;
  ASSERT_EQ(UV_ENOBUFS, uv_utf16_to_wtf8(u2, 1, &target, &len));
  ASSERT_EQ(2, len);

  /* 3-byte char into 0, 1, 2-byte capacity (both explicit and NUL-terminated) */
  for (cap = 0; cap < 3; cap++) {
    target = buf;
    len = cap;
    ASSERT_EQ(UV_ENOBUFS, uv_utf16_to_wtf8(u3, 1, &target, &len));
    ASSERT_EQ(3, len);

    target = buf;
    len = cap;
    ASSERT_EQ(UV_ENOBUFS, uv_utf16_to_wtf8(u3, -1, &target, &len));
    ASSERT_EQ(3, len);
  }

  /* 4-byte surrogate pair into 0, 1, 2, 3-byte capacity */
  for (cap = 0; cap < 4; cap++) {
    target = buf;
    len = cap;
    ASSERT_EQ(UV_ENOBUFS, uv_utf16_to_wtf8(u4, 2, &target, &len));
    ASSERT_EQ(4, len);

    target = buf;
    len = cap;
    ASSERT_EQ(UV_ENOBUFS, uv_utf16_to_wtf8(u4, -1, &target, &len));
    ASSERT_EQ(4, len);
  }

  /* ASCII followed by 4-byte surrogate pair overflowing mid-pair */
  {
    static const uint16_t ascii_u4[] = { 0x0041, 0xD83D, 0xDE00, 0 };
    target = buf;
    len = 2;
    ASSERT_EQ(UV_ENOBUFS, uv_utf16_to_wtf8(ascii_u4, 3, &target, &len));
    ASSERT_EQ(5, len);
  }

  /* Retry using the reported length must succeed with exact output */
  target = buf;
  len = 2;
  ASSERT_EQ(UV_ENOBUFS, uv_utf16_to_wtf8(u3, 1, &target, &len));
  ASSERT_EQ(3, len);
  ASSERT_OK(uv_utf16_to_wtf8(u3, 1, &target, &len));
  ASSERT_EQ(3, len);
  ASSERT_MEM_EQ(buf, "\xE4\xB8\xAD\0", 4);

  /* Multi-char input where 2nd char overflows still reports exact length */
  target = buf;
  len = 2;
  ASSERT_EQ(UV_ENOBUFS, uv_utf16_to_wtf8(multi, 2, &target, &len));
  ASSERT_EQ(4, len);

  return 0;
}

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

#ifdef _WIN32
# include <io.h>
# include <windows.h>
#else /*  Unix */
# include <fcntl.h>
# include <unistd.h>
# if defined(__linux__) && !defined(__ANDROID__) || defined(__GNU__)
#  include <pty.h>
# elif defined(__OpenBSD__) || defined(__NetBSD__) || defined(__APPLE__)
#  include <util.h>
# elif defined(__FreeBSD__) || defined(__DragonFly__)
#  include <libutil.h>
# elif defined(__HAIKU__)
#  include <pty.h>
# endif
#endif

#include <string.h>
#include <errno.h>


TEST_IMPL(tty) {
  int r, width, height;
  int ttyin_fd, ttyout_fd;
  uv_tty_t tty_in, tty_out;
  uv_loop_t* loop = uv_default_loop();

  /* Make sure we have an FD that refers to a tty */
#ifdef _WIN32
  HANDLE handle;
  handle = CreateFileA("conin$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(handle, INVALID_HANDLE_VALUE);
  ttyin_fd = _open_osfhandle((intptr_t) handle, 0);

  handle = CreateFileA("conout$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(handle, INVALID_HANDLE_VALUE);
  ttyout_fd = _open_osfhandle((intptr_t) handle, 0);

#else /* unix */
  ttyin_fd = open("/dev/tty", O_RDONLY, 0);
  if (ttyin_fd < 0) {
    fprintf(stderr, "Cannot open /dev/tty as read-only: %s\n", strerror(errno));
    fflush(stderr);
    return TEST_SKIP;
  }

  ttyout_fd = open("/dev/tty", O_WRONLY, 0);
  if (ttyout_fd < 0) {
    fprintf(stderr, "Cannot open /dev/tty as write-only: %s\n", strerror(errno));
    fflush(stderr);
    return TEST_SKIP;
  }
#endif

  ASSERT_GE(ttyin_fd, 0);
  ASSERT_GE(ttyout_fd, 0);

  ASSERT_EQ(UV_UNKNOWN_HANDLE, uv_guess_handle(-1));

  ASSERT_EQ(UV_TTY, uv_guess_handle(ttyin_fd));
  ASSERT_EQ(UV_TTY, uv_guess_handle(ttyout_fd));

  r = uv_tty_init(loop, &tty_in, ttyin_fd, 1);  /* Readable. */
  ASSERT_OK(r);
  ASSERT(uv_is_readable((uv_stream_t*) &tty_in));
  ASSERT(!uv_is_writable((uv_stream_t*) &tty_in));

  r = uv_tty_init(loop, &tty_out, ttyout_fd, 0);  /* Writable. */
  ASSERT_OK(r);
  ASSERT(!uv_is_readable((uv_stream_t*) &tty_out));
  ASSERT(uv_is_writable((uv_stream_t*) &tty_out));

  r = uv_tty_get_winsize(&tty_out, &width, &height);
  ASSERT_OK(r);

  printf("width=%d height=%d\n", width, height);

  if (width == 0 && height == 0) {
   /* Some environments such as containers or Jenkins behave like this
    * sometimes */
    MAKE_VALGRIND_HAPPY(loop);
    return TEST_SKIP;
  }

  ASSERT_GT(width, 0);
  ASSERT_GT(height, 0);

  r = uv_tty_set_mode(&tty_in, (uv_tty_mode_t) -1);
  ASSERT_EQ(r, UV_EINVAL);

  /* Turn on raw mode. */
  r = uv_tty_set_mode(&tty_in, UV_TTY_MODE_RAW);
  ASSERT_OK(r);

  /* Turn off raw mode. */
  r = uv_tty_set_mode(&tty_in, UV_TTY_MODE_NORMAL);
  ASSERT_OK(r);

  /* Calling uv_tty_reset_mode() repeatedly should not clobber errno. */
  errno = 0;
  ASSERT_OK(uv_tty_reset_mode());
  ASSERT_OK(uv_tty_reset_mode());
  ASSERT_OK(uv_tty_reset_mode());
  ASSERT_OK(errno);

  /* TODO check the actual mode! */

  uv_close((uv_handle_t*) &tty_in, NULL);
  uv_close((uv_handle_t*) &tty_out, NULL);

  uv_run(loop, UV_RUN_DEFAULT);

  MAKE_VALGRIND_HAPPY(uv_default_loop());
  return 0;
}


#ifdef _WIN32
static void tty_raw_alloc(uv_handle_t* handle, size_t size, uv_buf_t* buf) {
  buf->base = malloc(size);
  buf->len = size;
}

static void tty_raw_read(uv_stream_t* tty_in, ssize_t nread, const uv_buf_t* buf) {
  if (nread > 0) {
    ASSERT_EQ(1, nread );
    ASSERT_EQ(buf->base[0], ' ');
    uv_close((uv_handle_t*) tty_in, NULL);
  } else {
    ASSERT_OK(nread);
  }
}

TEST_IMPL(tty_raw) {
  int r;
  int ttyin_fd;
  uv_tty_t tty_in;
  uv_loop_t* loop = uv_default_loop();
  HANDLE handle;
  INPUT_RECORD record;
  DWORD written;

  /* Make sure we have an FD that refers to a tty */
  handle = CreateFileA("conin$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(handle, INVALID_HANDLE_VALUE);
  ttyin_fd = _open_osfhandle((intptr_t) handle, 0);
  ASSERT_GE(ttyin_fd, 0);
  ASSERT_EQ(UV_TTY, uv_guess_handle(ttyin_fd));

  r = uv_tty_init(loop, &tty_in, ttyin_fd, 1);  /* Readable. */
  ASSERT_OK(r);
  ASSERT(uv_is_readable((uv_stream_t*) &tty_in));
  ASSERT(!uv_is_writable((uv_stream_t*) &tty_in));

  r = uv_read_start((uv_stream_t*)&tty_in, tty_raw_alloc, tty_raw_read);
  ASSERT_OK(r);

  /* Give uv_tty_line_read_thread time to block on ReadConsoleW */
  Sleep(100);

  /* Turn on raw mode. */
  r = uv_tty_set_mode(&tty_in, UV_TTY_MODE_RAW);
  ASSERT_OK(r);

  /* Write ' ' that should be read in raw mode */
  record.EventType = KEY_EVENT;
  record.Event.KeyEvent.bKeyDown = TRUE;
  record.Event.KeyEvent.wRepeatCount = 1;
  record.Event.KeyEvent.wVirtualKeyCode = VK_SPACE;
  record.Event.KeyEvent.wVirtualScanCode = MapVirtualKeyW(VK_SPACE, MAPVK_VK_TO_VSC);
  record.Event.KeyEvent.uChar.UnicodeChar = L' ';
  record.Event.KeyEvent.dwControlKeyState = 0;
  WriteConsoleInputW(handle, &record, 1, &written);

  uv_run(loop, UV_RUN_DEFAULT);

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}

static int tty_sigwinch_count;

static void tty_sigwinch_alloc(uv_handle_t* handle,
                               size_t size,
                               uv_buf_t* buf) {
  static char slab[64];
  buf->base = slab;
  buf->len = sizeof(slab);
}

static void tty_sigwinch_read(uv_stream_t* stream,
                              ssize_t nread,
                              const uv_buf_t* buf) {
  ASSERT_GE(nread, 0);
}

static void tty_sigwinch_cb(uv_signal_t* handle, int signum) {
  ASSERT_EQ(SIGWINCH, signum);
  tty_sigwinch_count++;
}

static void tty_sigwinch_timer_cb(uv_timer_t* timer) {
  uv_stop(timer->loop);
}

static void tty_sigwinch_inject(HANDLE conin, COORD size) {
  INPUT_RECORD record;
  DWORD written;

  memset(&record, 0, sizeof(record));
  record.EventType = WINDOW_BUFFER_SIZE_EVENT;
  record.Event.WindowBufferSizeEvent.dwSize = size;
  ASSERT(WriteConsoleInputW(conin, &record, 1, &written));
  ASSERT_EQ(1, written);
}

static void tty_sigwinch_run(uv_loop_t* loop, uv_timer_t* timer) {
  ASSERT_OK(uv_timer_start(timer, tty_sigwinch_timer_cb, 250, 0));
  ASSERT_NE(0, uv_run(loop, UV_RUN_DEFAULT));
}

TEST_IMPL(tty_sigwinch_resize_record) {
  uv_loop_t* loop = uv_default_loop();
  CONSOLE_SCREEN_BUFFER_INFO info;
  uv_signal_t sigwinch;
  uv_timer_t timer;
  uv_tty_t tty_in;
  uv_tty_t tty_out;
  HANDLE conin;
  HANDLE conout;
  DWORD mode;
  int ttyin_fd;
  int ttyout_fd;
  int before;
  int width;
  int height;

  conin = CreateFileA("conin$",
                      GENERIC_READ | GENERIC_WRITE,
                      FILE_SHARE_READ | FILE_SHARE_WRITE,
                      NULL,
                      OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL,
                      NULL);
  ASSERT_PTR_NE(conin, INVALID_HANDLE_VALUE);
  conout = CreateFileA("conout$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(conout, INVALID_HANDLE_VALUE);
  ASSERT(GetConsoleScreenBufferInfo(conout, &info));

  /* conhost merges a resize record into a queued one, so start empty. */
  ASSERT(FlushConsoleInputBuffer(conin));

  ttyin_fd = _open_osfhandle((intptr_t) conin, 0);
  ASSERT_GE(ttyin_fd, 0);
  ttyout_fd = _open_osfhandle((intptr_t) conout, 0);
  ASSERT_GE(ttyout_fd, 0);

  ASSERT_OK(uv_tty_init(loop, &tty_in, ttyin_fd, 1));
  ASSERT_OK(uv_tty_init(loop, &tty_out, ttyout_fd, 0));
  ASSERT_OK(uv_tty_set_mode(&tty_in, UV_TTY_MODE_RAW));
  ASSERT_OK(uv_read_start((uv_stream_t*) &tty_in,
                          tty_sigwinch_alloc,
                          tty_sigwinch_read));

  /* conhost only queues resize records while a SIGWINCH watcher exists. */
  ASSERT(GetConsoleMode(conin, &mode));
  ASSERT_EQ(0, mode & ENABLE_WINDOW_INPUT);
  ASSERT_OK(uv_signal_init(loop, &sigwinch));
  ASSERT_OK(uv_signal_start(&sigwinch, tty_sigwinch_cb, SIGWINCH));
  ASSERT(GetConsoleMode(conin, &mode));
  ASSERT_NE(0, mode & ENABLE_WINDOW_INPUT);
  ASSERT_OK(uv_timer_init(loop, &timer));

  /* A resize record is reported even when the size matches: conhost merges
   * queued records, so it may be all that is left of a resize that went back
   * to the original size. */
  tty_sigwinch_count = 0;
  tty_sigwinch_inject(conin, info.dwSize);
  tty_sigwinch_run(loop, &timer);
  ASSERT_GE(tty_sigwinch_count, 1);

  /* Asking for the size does not make a pending record any less of a
   * change: another part of the program may still be waiting for it. */
  before = tty_sigwinch_count;
  tty_sigwinch_inject(conin, info.dwSize);
  ASSERT_OK(uv_tty_get_winsize(&tty_out, &width, &height));
  tty_sigwinch_run(loop, &timer);
  ASSERT_GT(tty_sigwinch_count, before);

  ASSERT_OK(uv_signal_stop(&sigwinch));
  ASSERT(GetConsoleMode(conin, &mode));
  ASSERT_EQ(0, mode & ENABLE_WINDOW_INPUT);

  uv_close((uv_handle_t*) &tty_in, NULL);
  uv_close((uv_handle_t*) &tty_out, NULL);
  uv_close((uv_handle_t*) &sigwinch, NULL);
  uv_close((uv_handle_t*) &timer, NULL);
  ASSERT_OK(uv_run(loop, UV_RUN_DEFAULT));

  uv_tty_reset_mode();
  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}

TEST_IMPL(tty_empty_write) {
  int r;
  int ttyout_fd;
  uv_tty_t tty_out;
  char dummy[1];
  uv_buf_t bufs[1];
  uv_loop_t* loop;

  /* Make sure we have an FD that refers to a tty */
  HANDLE handle;

  loop = uv_default_loop();

  handle = CreateFileA("conout$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(handle, INVALID_HANDLE_VALUE);
  ttyout_fd = _open_osfhandle((intptr_t) handle, 0);

  ASSERT_GE(ttyout_fd, 0);

  ASSERT_EQ(UV_TTY, uv_guess_handle(ttyout_fd));

  r = uv_tty_init(loop, &tty_out, ttyout_fd, 0);  /* Writable. */
  ASSERT_OK(r);
  ASSERT(!uv_is_readable((uv_stream_t*) &tty_out));
  ASSERT(uv_is_writable((uv_stream_t*) &tty_out));

  bufs[0].len = 0;
  bufs[0].base = &dummy[0];

  r = uv_try_write((uv_stream_t*) &tty_out, bufs, 1);
  ASSERT_OK(r);

  uv_close((uv_handle_t*) &tty_out, NULL);

  uv_run(loop, UV_RUN_DEFAULT);

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}

TEST_IMPL(tty_large_write) {
  int r;
  int ttyout_fd;
  uv_tty_t tty_out;
  char dummy[10000];
  uv_buf_t bufs[1];
  uv_loop_t* loop;

  /* Make sure we have an FD that refers to a tty */
  HANDLE handle;

  loop = uv_default_loop();

  handle = CreateFileA("conout$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(handle, INVALID_HANDLE_VALUE);
  ttyout_fd = _open_osfhandle((intptr_t) handle, 0);

  ASSERT_GE(ttyout_fd, 0);

  ASSERT_EQ(UV_TTY, uv_guess_handle(ttyout_fd));

  r = uv_tty_init(loop, &tty_out, ttyout_fd, 0);  /* Writable. */
  ASSERT_OK(r);

  memset(dummy, '.', sizeof(dummy) - 1);
  dummy[sizeof(dummy) - 1] = '\n';

  bufs[0] = uv_buf_init(dummy, sizeof(dummy));

  r = uv_try_write((uv_stream_t*) &tty_out, bufs, 1);
  ASSERT_EQ(10000, r);

  uv_close((uv_handle_t*) &tty_out, NULL);

  uv_run(loop, UV_RUN_DEFAULT);

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}

TEST_IMPL(tty_raw_cancel) {
  int r;
  int ttyin_fd;
  uv_tty_t tty_in;
  HANDLE handle;

  /* Make sure we have an FD that refers to a tty */
  handle = CreateFileA("conin$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(handle, INVALID_HANDLE_VALUE);
  ttyin_fd = _open_osfhandle((intptr_t) handle, 0);
  ASSERT_GE(ttyin_fd, 0);
  ASSERT_EQ(UV_TTY, uv_guess_handle(ttyin_fd));

  r = uv_tty_init(uv_default_loop(), &tty_in, ttyin_fd, 1);  /* Readable. */
  ASSERT_OK(r);
  r = uv_tty_set_mode(&tty_in, UV_TTY_MODE_RAW);
  ASSERT_OK(r);
  r = uv_read_start((uv_stream_t*)&tty_in, tty_raw_alloc, tty_raw_read);
  ASSERT_OK(r);

  r = uv_read_stop((uv_stream_t*) &tty_in);
  ASSERT_OK(r);

  MAKE_VALGRIND_HAPPY(uv_default_loop());
  return 0;
}

static int tty_ctrl_z_read_cb_calls;
static HANDLE tty_ctrl_z_conin;

static void tty_ctrl_z_write_key(WORD virtual_key_code,
                                 WCHAR unicode_char,
                                 DWORD control_key_state) {
  INPUT_RECORD record;
  DWORD written;

  record.EventType = KEY_EVENT;
  record.Event.KeyEvent.bKeyDown = TRUE;
  record.Event.KeyEvent.wRepeatCount = 1;
  record.Event.KeyEvent.wVirtualKeyCode = virtual_key_code;
  record.Event.KeyEvent.wVirtualScanCode =
      MapVirtualKeyW(virtual_key_code, MAPVK_VK_TO_VSC);
  record.Event.KeyEvent.uChar.UnicodeChar = unicode_char;
  record.Event.KeyEvent.dwControlKeyState = control_key_state;

  ASSERT(WriteConsoleInputW(tty_ctrl_z_conin, &record, 1, &written));
  ASSERT_EQ(1, written);
}

static void tty_ctrl_z_read(uv_stream_t* tty_in,
                            ssize_t nread,
                            const uv_buf_t* buf) {
  free(buf->base);

  switch (++tty_ctrl_z_read_cb_calls) {
  case 1:
    ASSERT_EQ(UV_EOF, nread);
    ASSERT(!uv_is_active((uv_handle_t*) tty_in));

    ASSERT_OK(uv_read_start(tty_in, tty_raw_alloc, tty_ctrl_z_read));
    ASSERT(uv_is_active((uv_handle_t*) tty_in));

    tty_ctrl_z_write_key('X', L'x', 0);
    tty_ctrl_z_write_key(VK_RETURN, L'\r', 0);
    break;

  case 2:
    ASSERT_GT(nread, 0);
    uv_close((uv_handle_t*) tty_in, NULL);
    break;

  default:
    ASSERT(0 && "unexpected read callback");
  }
}

TEST_IMPL(tty_ctrl_z_eof) {
  int r;
  int ttyin_fd;
  uv_tty_t tty_in;
  uv_loop_t* loop = uv_default_loop();
  HANDLE handle;

  /* Make sure we have an FD that refers to a tty */
  handle = CreateFileA("conin$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(handle, INVALID_HANDLE_VALUE);
  ttyin_fd = _open_osfhandle((intptr_t) handle, 0);
  ASSERT_GE(ttyin_fd, 0);
  ASSERT_EQ(UV_TTY, uv_guess_handle(ttyin_fd));
  tty_ctrl_z_conin = handle;

  r = uv_tty_init(loop, &tty_in, ttyin_fd, 1);  /* Readable. */
  ASSERT_OK(r);

  /* Line-buffered mode, i.e. the ReadConsoleW() code path. */
  r = uv_tty_set_mode(&tty_in, UV_TTY_MODE_NORMAL);
  ASSERT_OK(r);

  r = uv_read_start((uv_stream_t*) &tty_in, tty_raw_alloc, tty_ctrl_z_read);
  ASSERT_OK(r);

  /* Give uv_tty_line_read_thread time to block on ReadConsoleW */
  Sleep(100);

  tty_ctrl_z_write_key('Z', 0x1a, LEFT_CTRL_PRESSED);

  /* ReadConsoleW() only returns once the line is committed. */
  tty_ctrl_z_write_key(VK_RETURN, L'\r', 0);

  uv_run(loop, UV_RUN_DEFAULT);

  ASSERT_EQ(2, tty_ctrl_z_read_cb_calls);

  /* uv_close() shut the tty fd, so reopen to clean up. Other tests share this
   * console and must not see input this test left behind. */
  handle = CreateFileA("conin$",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       NULL);
  ASSERT_PTR_NE(handle, INVALID_HANDLE_VALUE);
  ASSERT(FlushConsoleInputBuffer(handle));
  ASSERT(CloseHandle(handle));

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}
#endif


TEST_IMPL(tty_file) {
#ifndef _WIN32
  uv_loop_t loop;
  uv_tty_t tty;
  uv_tty_t tty_ro;
  uv_tty_t tty_wo;
  int fd;

  ASSERT_OK(uv_loop_init(&loop));

  fd = open("test/fixtures/empty_file", O_RDONLY);
  if (fd != -1) {
    ASSERT_EQ(UV_EINVAL, uv_tty_init(&loop, &tty, fd, 1));
    ASSERT_OK(close(fd));
    /* test EBADF handling */
    ASSERT_EQ(UV_EINVAL, uv_tty_init(&loop, &tty, fd, 1));
  }

/* Bug on AIX where '/dev/random' returns 1 from isatty() */
#ifndef _AIX
  fd = open("/dev/random", O_RDONLY);
  if (fd != -1) {
    ASSERT_EQ(UV_EINVAL, uv_tty_init(&loop, &tty, fd, 1));
    ASSERT_OK(close(fd));
  }
#endif /* _AIX */

  fd = open("/dev/zero", O_RDONLY);
  if (fd != -1) {
    ASSERT_EQ(UV_EINVAL, uv_tty_init(&loop, &tty, fd, 1));
    ASSERT_OK(close(fd));
  }

  fd = open("/dev/tty", O_RDWR);
  if (fd != -1) {
    ASSERT_OK(uv_tty_init(&loop, &tty, fd, 1));
    ASSERT_OK(close(fd)); /* TODO: it's indeterminate who owns fd now */
    ASSERT(uv_is_readable((uv_stream_t*) &tty));
    ASSERT(uv_is_writable((uv_stream_t*) &tty));
    uv_close((uv_handle_t*) &tty, NULL);
    ASSERT(!uv_is_readable((uv_stream_t*) &tty));
    ASSERT(!uv_is_writable((uv_stream_t*) &tty));
  }

  fd = open("/dev/tty", O_RDONLY);
  if (fd != -1) {
    ASSERT_OK(uv_tty_init(&loop, &tty_ro, fd, 1));
    ASSERT_OK(close(fd)); /* TODO: it's indeterminate who owns fd now */
    ASSERT(uv_is_readable((uv_stream_t*) &tty_ro));
    ASSERT(!uv_is_writable((uv_stream_t*) &tty_ro));
    uv_close((uv_handle_t*) &tty_ro, NULL);
    ASSERT(!uv_is_readable((uv_stream_t*) &tty_ro));
    ASSERT(!uv_is_writable((uv_stream_t*) &tty_ro));
  }

  fd = open("/dev/tty", O_WRONLY);
  if (fd != -1) {
    ASSERT_OK(uv_tty_init(&loop, &tty_wo, fd, 0));
    ASSERT_OK(close(fd)); /* TODO: it's indeterminate who owns fd now */
    ASSERT(!uv_is_readable((uv_stream_t*) &tty_wo));
    ASSERT(uv_is_writable((uv_stream_t*) &tty_wo));
    uv_close((uv_handle_t*) &tty_wo, NULL);
    ASSERT(!uv_is_readable((uv_stream_t*) &tty_wo));
    ASSERT(!uv_is_writable((uv_stream_t*) &tty_wo));
  }


  ASSERT_OK(uv_run(&loop, UV_RUN_DEFAULT));

  MAKE_VALGRIND_HAPPY(&loop);
#endif
  return 0;
}

TEST_IMPL(tty_pty) {
/* TODO(gengjiawen): Fix test on QEMU. */
#if defined(__QEMU__)
  RETURN_SKIP("Test does not currently work in QEMU");
#endif
#if defined(__APPLE__)                            || \
    defined(__DragonFly__)                        || \
    defined(__FreeBSD__)                          || \
    (defined(__linux__) && !defined(__ANDROID__)) || \
    defined(__NetBSD__)                           || \
    defined(__OpenBSD__)
  int master_fd, slave_fd, r;
  uv_loop_t loop;
  uv_tty_t master_tty, slave_tty;

  r = openpty(&master_fd, &slave_fd, NULL, NULL, NULL);
  if (r != 0)
    RETURN_SKIP("No pty available, skipping.");

  ASSERT_OK(uv_loop_init(&loop));
  ASSERT_OK(uv_tty_init(&loop, &slave_tty, slave_fd, 0));
  ASSERT_OK(uv_tty_init(&loop, &master_tty, master_fd, 0));
  ASSERT(uv_is_readable((uv_stream_t*) &slave_tty));
  ASSERT(uv_is_writable((uv_stream_t*) &slave_tty));
  ASSERT(uv_is_readable((uv_stream_t*) &master_tty));
  ASSERT(uv_is_writable((uv_stream_t*) &master_tty));

  r = uv_tty_set_mode(&slave_tty, (uv_tty_mode_t) -1);
  ASSERT_EQ(r, UV_EINVAL);

  /* Check if the file descriptor was reopened. If it is,
   * UV_HANDLE_BLOCKING_WRITES (value 0x100000) isn't set on flags.
   */
  ASSERT_OK((slave_tty.flags & 0x100000));
  /* The master_fd of a pty should never be reopened.
   */
  ASSERT(master_tty.flags & 0x100000);
  ASSERT_OK(close(slave_fd));
  uv_close((uv_handle_t*) &slave_tty, NULL);
  ASSERT_OK(close(master_fd));
  uv_close((uv_handle_t*) &master_tty, NULL);

  ASSERT_OK(uv_run(&loop, UV_RUN_DEFAULT));

  MAKE_VALGRIND_HAPPY(&loop);
#endif
  return 0;
}

#if !defined(__ANDROID__) && !defined(_WIN32)
static int tty_pty_partial_read_count;

static void tty_pty_partial_feeder(void *arg) {
  static char buf[1<<13];
  ssize_t n;
  ssize_t r;
  int fd;
  int i;

  fd = *(int *)arg;
  memset(buf, 'x', sizeof(buf));
  for (i = 0; i < 8; i++) {
    for (n = 0; n < (int) sizeof(buf); n += r) {
      do
        r = write(fd, &buf[n], sizeof(buf) - n);
      while (r == -1 && errno == EINTR);
      ASSERT_GT(r, 0);
    }
  }
  ASSERT_OK(close(fd));
}

static void tty_pty_partial_alloc_cb(uv_handle_t* handle,
                                     size_t suggested_size,
                                     uv_buf_t *buf) {
  static char slab[1<<16];
  *buf = uv_buf_init(slab, sizeof(slab));
}

static void tty_pty_partial_read_cb(uv_stream_t* stream,
                                    ssize_t nread,
                                    const uv_buf_t *buf) {
  if (nread > 0)
    tty_pty_partial_read_count += nread;
  else
    uv_close((uv_handle_t*) stream, NULL);
}
#endif  /* !defined(__ANDROID__) && !defined(_WIN32) */

TEST_IMPL(tty_pty_partial) {
#if !defined(_AIX)        && \
    !defined(__ANDROID__) && \
    !defined(__MVS__)     && \
    !defined(_WIN32)
  int master_fd, slave_fd;
  uv_tty_t master_tty;
  uv_thread_t tid;
  uv_loop_t loop;
  int i;

  /* This test is not 100% deterministic. If the bug it is testing for is
   * present, then it fails about 1 in 3 times, that's why it runs in a loop.
   */
  for (i = 0; i < 50; i++) {
    if (openpty(&master_fd, &slave_fd, NULL, NULL, NULL))
      RETURN_SKIP("No pty available, skipping.");

    tty_pty_partial_read_count = 0;
    ASSERT_OK(uv_loop_init(&loop));
    ASSERT_OK(uv_tty_init(&loop, &master_tty, master_fd, 0));
    ASSERT_OK(uv_read_start((uv_stream_t*) &master_tty,
                            tty_pty_partial_alloc_cb,
                            tty_pty_partial_read_cb));
    ASSERT(uv_is_readable((uv_stream_t*) &master_tty));
    ASSERT(uv_is_writable((uv_stream_t*) &master_tty));
    ASSERT_OK(uv_thread_create(&tid, tty_pty_partial_feeder, &slave_fd));
    ASSERT_OK(uv_run(&loop, UV_RUN_DEFAULT));
    ASSERT_OK(uv_thread_join(&tid));
    ASSERT_EQ(tty_pty_partial_read_count, 65536);
    MAKE_VALGRIND_HAPPY(&loop);
  }
#endif
  return 0;
}

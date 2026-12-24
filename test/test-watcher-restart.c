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

#ifndef _WIN32
# include <sys/socket.h>
# include <unistd.h>
#endif

static uv_tcp_t peers[2];
static uv_write_t write_reqs[2];
static char slab[64];
static char big[65536];
static int victim = -1;
static int nreads[2];


static void alloc_cb(uv_handle_t* handle, size_t size, uv_buf_t* buf) {
  *buf = uv_buf_init(slab, sizeof(slab));
}


static void write_cb(uv_write_t* req, int status) {
  ASSERT_EQ(status, UV_ECANCELED);
}


static void read_cb(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
  int i;

  if (nread == 0)
    return;

  ASSERT_GT(nread, 0);
  i = stream == (uv_stream_t*) &peers[1];
  nreads[i]++;

  if (victim == -1) {
    /* The other peer's read event is still pending in this kevent() batch. Its
     * queued write keeps pevents != 0, so kqueue will delete the read filter.
     */
    victim = 1 - i;
    ASSERT_OK(uv_read_stop((uv_stream_t*) &peers[victim]));
  }
}


static void close_socket(uv_os_sock_t sock) {
#ifdef _WIN32
  ASSERT_OK(closesocket(sock));
#else
  ASSERT_OK(close(sock));
#endif
}


/* Stop reading in the same poll that delivers the read event, then start again
 * before the next poll. The event must be registered with kqueue again.
 */
TEST_IMPL(watcher_read_restart_same_poll) {
  uv_loop_t* loop;
  uv_os_sock_t fds[2][2];
  uv_buf_t buf;
  int i;

  loop = uv_default_loop();
  buf = uv_buf_init(big, sizeof(big));

  for (i = 0; i < 2; i++) {
    ASSERT_OK(uv_socketpair(SOCK_STREAM, 0, fds[i], 0, UV_NONBLOCK_PIPE));
    ASSERT_OK(uv_tcp_init(loop, &peers[i]));
    ASSERT_OK(uv_tcp_open(&peers[i], fds[i][1]));

    /* Fill the send buffer so that the uv_write() stays queued. */
    while (uv_try_write((uv_stream_t*) &peers[i], &buf, 1) > 0);
    ASSERT_OK(uv_write(&write_reqs[i],
                       (uv_stream_t*) &peers[i],
                       &buf,
                       1,
                       write_cb));

    ASSERT_EQ(1, send(fds[i][0], "x", 1, 0));
    ASSERT_OK(uv_read_start((uv_stream_t*) &peers[i], alloc_cb, read_cb));
  }

  uv_run(loop, UV_RUN_NOWAIT);
  ASSERT_NE(victim, -1);
  ASSERT_OK(nreads[victim]);

  /* Restart before the next poll flushes the watcher queue. */
  ASSERT_OK(uv_read_start((uv_stream_t*) &peers[victim], alloc_cb, read_cb));
  uv_run(loop, UV_RUN_NOWAIT);
  ASSERT_EQ(1, nreads[victim]);

  for (i = 0; i < 2; i++)
    uv_close((uv_handle_t*) &peers[i], NULL);

  uv_run(loop, UV_RUN_DEFAULT);

  for (i = 0; i < 2; i++)
    close_socket(fds[i][0]);

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}

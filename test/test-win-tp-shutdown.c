/* Copyright libuv contributors. All rights reserved.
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

/* Exercises uv__win_work_submit() and uv__win_tp_cleanup() on Windows by
 * running concurrent and repeated non-overlapped pipe I/O (which submits
 * blocking ReadFile/WriteFile callbacks to the managed cleanup group and
 * reuses pooled PTP_WORK wrappers, including re-submitting uv_write() from
 * inside write_cb) followed by uv_library_shutdown(). */

#include "uv.h"
#include "task.h"

#ifdef _WIN32

#include <fcntl.h>
#include <io.h>
#include <string.h>

#define NPAIRS 2
#define NROUNDTRIPS 20

typedef struct {
  uv_pipe_t reader;
  uv_pipe_t writer;
  uv_write_t write_req;
  char read_buf[16];
  int read_done;
  int write_done;
  int roundtrips;
  int writes;
  int closes;
} pipe_pair_t;

static pipe_pair_t pairs[NPAIRS];
static const char ping_msg[] = "PING";

static void close_cb(uv_handle_t* handle) {
  pipe_pair_t* pair = (pipe_pair_t*) handle->data;
  pair->closes++;
}

static void alloc_cb(uv_handle_t* handle, size_t suggested, uv_buf_t* buf) {
  pipe_pair_t* pair = (pipe_pair_t*) handle->data;
  (void) suggested;
  buf->base = pair->read_buf;
  buf->len = sizeof(pair->read_buf);
}

static void advance(pipe_pair_t* pair);

static void write_cb(uv_write_t* req, int status) {
  pipe_pair_t* pair = (pipe_pair_t*) req->data;
  ASSERT_OK(status);
  pair->writes++;
  pair->write_done = 1;
  advance(pair);
}

static void start_write(pipe_pair_t* pair) {
  uv_buf_t buf = uv_buf_init((char*) ping_msg, sizeof(ping_msg) - 1);
  pair->write_req.data = pair;
  ASSERT_OK(uv_write(&pair->write_req,
                     (uv_stream_t*) &pair->writer,
                     &buf,
                     1,
                     write_cb));
}

static void read_cb(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
  pipe_pair_t* pair = (pipe_pair_t*) stream->data;

  ASSERT_EQ(nread, (ssize_t) (sizeof(ping_msg) - 1));
  ASSERT_MEM_EQ(buf->base, ping_msg, sizeof(ping_msg) - 1);

  pair->read_done = 1;
  advance(pair);
}

/* Wait for both the write and read completions before reusing write_req or
 * closing handles, since non-overlapped pipe I/O runs on separate threads. */
static void advance(pipe_pair_t* pair) {
  if (!pair->read_done || !pair->write_done)
    return;

  pair->read_done = 0;
  pair->write_done = 0;
  pair->roundtrips++;

  if (pair->roundtrips < NROUNDTRIPS) {
    start_write(pair);
  } else {
    ASSERT_OK(uv_read_stop((uv_stream_t*) &pair->reader));
    uv_close((uv_handle_t*) &pair->reader, close_cb);
    uv_close((uv_handle_t*) &pair->writer, close_cb);
  }
}

TEST_IMPL(win_tp_shutdown) {
  uv_loop_t* loop;
  HANDLE rhandle;
  HANDLE whandle;
  int rfd;
  int wfd;
  int i;

  loop = uv_default_loop();

  for (i = 0; i < NPAIRS; i++) {
    ASSERT_NE(0, CreatePipe(&rhandle, &whandle, NULL, 0));
    rfd = _open_osfhandle((intptr_t) rhandle, _O_RDONLY | _O_BINARY);
    wfd = _open_osfhandle((intptr_t) whandle, _O_WRONLY | _O_BINARY);
    ASSERT_GE(rfd, 0);
    ASSERT_GE(wfd, 0);

    ASSERT_OK(uv_pipe_init(loop, &pairs[i].reader, 0));
    ASSERT_OK(uv_pipe_init(loop, &pairs[i].writer, 0));
    pairs[i].reader.data = &pairs[i];
    pairs[i].writer.data = &pairs[i];
    ASSERT_OK(uv_pipe_open(&pairs[i].reader, rfd));
    ASSERT_OK(uv_pipe_open(&pairs[i].writer, wfd));

    ASSERT_OK(uv_read_start((uv_stream_t*) &pairs[i].reader,
                            alloc_cb,
                            read_cb));
    start_write(&pairs[i]);
  }

  ASSERT_OK(uv_run(loop, UV_RUN_DEFAULT));

  for (i = 0; i < NPAIRS; i++) {
    ASSERT_EQ(NROUNDTRIPS, pairs[i].roundtrips);
    ASSERT_EQ(NROUNDTRIPS, pairs[i].writes);
    ASSERT_EQ(2, pairs[i].closes);
  }

  /* Calls uv_loop_close() and uv_library_shutdown(), which waits for all
   * managed threadpool callbacks and console resize threads to exit. */
  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}

#else

TEST_IMPL(win_tp_shutdown) {
  RETURN_SKIP("Test not implemented on Unix.");
}

#endif

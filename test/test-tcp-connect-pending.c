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
# include <netinet/in.h>
# include <sys/socket.h>
# include <unistd.h>

static uv_tcp_t client;
static uv_connect_t connect_req;
static uv_write_t write_req;
static uv_shutdown_t shutdown_req;
static struct sockaddr_in addr;
static int listen_fd;
static int filler_fd;
static int connect_cb_called;
static int connect_status;
static int write_cb_called;
static int shutdown_cb_called;
static int close_cb_called;


/* Start a listener with a full accept queue, so that the next connection
 * attempt stays pending until the queued connection is accepted.
 */
static void start_listener(void) {
  socklen_t addrlen;

  ASSERT_OK(uv_ip4_addr("127.0.0.1", 0, &addr));
  listen_fd = socket(AF_INET, SOCK_STREAM, 0);
  ASSERT_GE(listen_fd, 0);
  ASSERT_OK(bind(listen_fd, (struct sockaddr*) &addr, sizeof(addr)));
  ASSERT_OK(listen(listen_fd, 0));
  addrlen = sizeof(addr);
  ASSERT_OK(getsockname(listen_fd, (struct sockaddr*) &addr, &addrlen));

  filler_fd = socket(AF_INET, SOCK_STREAM, 0);
  ASSERT_GE(filler_fd, 0);
  ASSERT_OK(connect(filler_fd, (struct sockaddr*) &addr, sizeof(addr)));
}


static void stop_listener(void) {
  ASSERT_OK(close(filler_fd));
  ASSERT_OK(close(listen_fd));
}


static void close_cb(uv_handle_t* handle) {
  ASSERT_PTR_EQ(handle, &client);
  close_cb_called++;
}


static void connect_cb(uv_connect_t* req, int status) {
  struct sockaddr_storage peer;
  int namelen;

  ASSERT_PTR_EQ(req, &connect_req);
  connect_cb_called++;
  connect_status = status;

  /* A successful connect must leave the socket connected. */
  if (status == 0) {
    namelen = sizeof(peer);
    ASSERT_OK(uv_tcp_getpeername(&client, (struct sockaddr*) &peer, &namelen));
  } else if (!uv_is_closing((uv_handle_t*) &client)) {
    uv_close((uv_handle_t*) &client, close_cb);
  }
}


static void write_cb(uv_write_t* req, int status) {
  ASSERT_PTR_EQ(req, &write_req);
  ASSERT_EQ(status, UV_ECANCELED);
  write_cb_called++;
}


static void shutdown_cb(uv_shutdown_t* req, int status) {
  ASSERT_PTR_EQ(req, &shutdown_req);
  shutdown_cb_called++;

  if (connect_status == 0)
    ASSERT_OK(status);

  if (!uv_is_closing((uv_handle_t*) &client))
    uv_close((uv_handle_t*) &client, close_cb);
}
#endif


TEST_IMPL(tcp_connect_pending_write_cancel) {
#ifdef _WIN32
  RETURN_SKIP("UNIX-only test.");
#else
  uv_buf_t buf;
  uv_loop_t* loop;

  loop = uv_default_loop();
  start_listener();

  buf = uv_buf_init("PING", 4);
  ASSERT_OK(uv_tcp_init(loop, &client));
  ASSERT_OK(uv_tcp_connect(&connect_req,
                           &client,
                           (const struct sockaddr*) &addr,
                           connect_cb));
  ASSERT_OK(uv_write(&write_req, (uv_stream_t*) &client, &buf, 1, write_cb));
  ASSERT_OK(uv_cancel((uv_req_t*) &write_req));

  /* Cancelling the write must not complete the pending connect but the
   * write callback should run right away.
   */
  uv_run(loop, UV_RUN_NOWAIT);
  ASSERT_EQ(1, write_cb_called);

  if (!uv_is_closing((uv_handle_t*) &client))
    uv_close((uv_handle_t*) &client, close_cb);
  ASSERT_OK(uv_run(loop, UV_RUN_DEFAULT));

  ASSERT_EQ(1, connect_cb_called);
  ASSERT_EQ(1, write_cb_called);
  ASSERT_EQ(1, close_cb_called);

  stop_listener();

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
#endif
}


TEST_IMPL(tcp_connect_pending_shutdown) {
#ifdef _WIN32
  RETURN_SKIP("UNIX-only test.");
#else
  uv_loop_t* loop;
  int fd;

  loop = uv_default_loop();
  start_listener();

  ASSERT_OK(uv_tcp_init(loop, &client));
  ASSERT_OK(uv_tcp_connect(&connect_req,
                           &client,
                           (const struct sockaddr*) &addr,
                           connect_cb));
  ASSERT_OK(uv_shutdown(&shutdown_req, (uv_stream_t*) &client, shutdown_cb));

  /* Requesting a shutdown must not complete the pending connect. */
  uv_run(loop, UV_RUN_NOWAIT);

  /* Make room in the accept queue so the connect can complete. */
  fd = accept(listen_fd, NULL, NULL);
  ASSERT_GE(fd, 0);
  ASSERT_OK(close(fd));

  /* The shutdown should happen once the connect completes. */
  ASSERT_OK(uv_run(loop, UV_RUN_DEFAULT));

  ASSERT_EQ(1, connect_cb_called);
  ASSERT_EQ(1, shutdown_cb_called);
  ASSERT_EQ(1, close_cb_called);

  stop_listener();

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
#endif
}

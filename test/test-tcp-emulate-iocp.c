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

/* Tests UV_HANDLE_EMULATE_IOCP: accept, read, and write on sockets already
 * bound to another completion port. uv_tcp_open() falls back to emulation
 * when it cannot bind the socket to the loop's IOCP. */

#include "uv.h"
#include "task.h"

#ifdef _WIN32

#include <stdlib.h>
#include <string.h>
#define NROUNDTRIPS 5

static uv_tcp_t server;
static uv_tcp_t incoming;
static uv_tcp_t client;
static uv_write_t write_req;
static uv_shutdown_t shutdown_req;

static char write_buffer[] = "PING";
static char client_read_buffer[sizeof(write_buffer)];
static char incoming_read_buffer[sizeof(write_buffer)];

static int connection_cb_called;
static int server_close_cb_called;
static int incoming_close_cb_called;
static int client_close_cb_called;
static int write_cb_called;
static int shutdown_cb_called;
static int read_cb_called;
static int roundtrips_done;

static HANDLE other_port;

static void close_cb(uv_handle_t* handle) {
  if (handle == (uv_handle_t*) &server)
    server_close_cb_called++;
  else if (handle == (uv_handle_t*) &incoming)
    incoming_close_cb_called++;
  else if (handle == (uv_handle_t*) &client)
    client_close_cb_called++;
  else
    ASSERT(0 && "unexpected close_cb handle");
}

static void shutdown_cb(uv_shutdown_t* req, int status) {
  ASSERT_OK(status);
  shutdown_cb_called++;
  uv_close((uv_handle_t*) &incoming, close_cb);
  uv_close((uv_handle_t*) &client, close_cb);
  uv_close((uv_handle_t*) &server, close_cb);
}

static void write_cb(uv_write_t* req, int status) {
  ASSERT_OK(status);
  write_cb_called++;
}

static void alloc_cb(uv_handle_t* handle, size_t suggested, uv_buf_t* buf) {
  if (handle == (uv_handle_t*) &incoming) {
    buf->base = incoming_read_buffer;
    buf->len = sizeof(incoming_read_buffer);
  } else {
    ASSERT_PTR_EQ(handle, (uv_handle_t*) &client);
    buf->base = client_read_buffer;
    buf->len = sizeof(client_read_buffer);
  }
}

static void free_write_req_and_check(uv_write_t* req, int status) {
  ASSERT_OK(status);
  free(req);
}

/* Echoes back what the client wrote. Accepted connections use the loop's
 * IOCP normally; only the accept itself was emulated. */
static void incoming_read_cb(uv_stream_t* stream,
                             ssize_t nread,
                             const uv_buf_t* buf) {
  uv_write_t* req;

  if (nread == 0)
    return; /* EAGAIN */

  if (nread < 0) {
    uv_read_stop(stream);
    return;
  }

  ASSERT_EQ(nread, sizeof(write_buffer));
  ASSERT_MEM_EQ(buf->base, write_buffer, sizeof(write_buffer));

  req = malloc(sizeof(*req));
  ASSERT_NOT_NULL(req);
  ASSERT_OK(uv_write(req, stream, buf, 1, free_write_req_and_check));
}

static void connection_cb(uv_stream_t* s, int status) {
  ASSERT_OK(status);
  connection_cb_called++;

  ASSERT_OK(uv_tcp_init(s->loop, &incoming));
  ASSERT_OK(uv_accept(s, (uv_stream_t*) &incoming));
  ASSERT_OK(uv_read_start((uv_stream_t*) &incoming, alloc_cb, incoming_read_cb));
}

/* Checks the echo, then starts another round trip or shuts down. */
static void client_read_cb(uv_stream_t* stream,
                           ssize_t nread,
                           const uv_buf_t* buf) {
  if (nread == 0)
    return; /* EAGAIN */

  ASSERT_EQ(nread, sizeof(write_buffer));
  ASSERT_MEM_EQ(buf->base, write_buffer, sizeof(write_buffer));
  read_cb_called++;
  roundtrips_done++;

  uv_read_stop(stream);

  if (roundtrips_done < NROUNDTRIPS) {
    uv_buf_t wbuf = uv_buf_init(write_buffer, sizeof(write_buffer));
    ASSERT_OK(uv_write(&write_req,
                       stream,
                       &wbuf,
                       1,
                       write_cb));
    ASSERT_OK(uv_read_start(stream, alloc_cb, client_read_cb));
  } else {
    ASSERT_OK(uv_shutdown(&shutdown_req, stream, shutdown_cb));
  }
}

static void client_write_cb(uv_write_t* req, int status) {
  ASSERT_OK(status);
  write_cb_called++;
  ASSERT_OK(uv_read_start((uv_stream_t*) &client, alloc_cb, client_read_cb));
}

TEST_IMPL(tcp_emulate_iocp) {
  struct sockaddr_in addr;
  SOCKET listen_sock;
  SOCKET client_sock;
  int addr_len;
  uv_buf_t wbuf;
  uv_loop_t* loop;

  loop = uv_default_loop();

  /* Stands in for a completion port owned by someone else. */
  other_port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
  ASSERT_NOT_NULL(other_port);

  /* Server: emulated accept. */
  listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  ASSERT_NE(listen_sock, INVALID_SOCKET);

  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  ASSERT_OK(bind(listen_sock, (struct sockaddr*) &addr, sizeof(addr)));
  ASSERT_OK(listen(listen_sock, 128));

  addr_len = sizeof(addr);
  ASSERT_OK(getsockname(listen_sock, (struct sockaddr*) &addr, &addr_len));

  ASSERT_NOT_NULL(CreateIoCompletionPort((HANDLE) listen_sock,
                                         other_port,
                                         0,
                                         0));

  ASSERT_OK(uv_tcp_init(loop, &server));
  ASSERT_OK(uv_tcp_open(&server, (uv_os_sock_t) listen_sock));
  ASSERT_OK(uv_listen((uv_stream_t*) &server, 128, connection_cb));

  /* Client: emulated read and write. */
  client_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  ASSERT_NE(client_sock, INVALID_SOCKET);
  ASSERT_OK(connect(client_sock, (struct sockaddr*) &addr, sizeof(addr)));
  ASSERT_NOT_NULL(CreateIoCompletionPort((HANDLE) client_sock,
                                         other_port,
                                         0,
                                         0));

  ASSERT_OK(uv_tcp_init(loop, &client));
  ASSERT_OK(uv_tcp_open(&client, (uv_os_sock_t) client_sock));

  wbuf = uv_buf_init(write_buffer, sizeof(write_buffer));
  ASSERT_OK(uv_write(&write_req, (uv_stream_t*) &client, &wbuf, 1, client_write_cb));

  ASSERT_OK(uv_run(loop, UV_RUN_DEFAULT));

  ASSERT_EQ(1, connection_cb_called);
  ASSERT_EQ(NROUNDTRIPS, read_cb_called);
  ASSERT_EQ(NROUNDTRIPS, write_cb_called);
  ASSERT_EQ(1, shutdown_cb_called);
  ASSERT_EQ(1, server_close_cb_called);
  ASSERT_EQ(1, incoming_close_cb_called);
  ASSERT_EQ(1, client_close_cb_called);

  /* Nothing should have been posted to the other port. */
  {
    DWORD bytes;
    ULONG_PTR key;
    OVERLAPPED* ov;
    ASSERT_EQ(0, GetQueuedCompletionStatus(other_port, &bytes, &key, &ov, 0));
    ASSERT_EQ(WAIT_TIMEOUT, GetLastError());
  }

  CloseHandle(other_port);

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}

#else

TEST_IMPL(tcp_emulate_iocp) {
  RETURN_SKIP("Test not implemented on Unix.");
}

#endif

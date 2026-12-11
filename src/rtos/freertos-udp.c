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

/* UDP on top of FreeRTOS-Plus-TCP.
 *
 * All sockets are non-blocking from libuv's point of view: every call into
 * the stack uses FREERTOS_MSG_DONTWAIT. The IP task wakes up the event loop by
 * giving the loop's semaphore (FREERTOS_SO_SET_SEMAPHORE) when a datagram has
 * been queued on a socket. There is no such notification when network buffers
 * become available again, so sends that fail for lack of buffers are retried
 * every tick; see uv__udp_io_blocked().
 */

#include "uv.h"
#include "uv-common.h"
#include "freertos-internal.h"

#include "FreeRTOS.h"
#include "semphr.h"

/* uv-common.h and FreeRTOSIPConfigDefaults.h both define it. */
#undef STATIC_ASSERT

#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"

#include <string.h>

#if ipconfigSOCKET_HAS_USER_SEMAPHORE == 0
#error "libuv requires ipconfigSOCKET_HAS_USER_SEMAPHORE"
#endif

#define UV__UDP_IPV4_MAX_PAYLOAD                                              \
  (ipconfigNETWORK_MTU - (ipSIZE_OF_IPv4_HEADER + ipSIZE_OF_UDP_HEADER))

#if ipconfigUSE_IPv6 != 0
#define UV__UDP_IPV6_MAX_PAYLOAD                                              \
  (ipconfigNETWORK_MTU - (ipSIZE_OF_IPv6_HEADER + ipSIZE_OF_UDP_HEADER))
#endif

static int uv__udp_err(int32_t err) {
  switch (-err) {
  case pdFREERTOS_ERRNO_EWOULDBLOCK: return UV_EAGAIN;
  case pdFREERTOS_ERRNO_EINTR: return UV_EINTR;
  case pdFREERTOS_ERRNO_EINVAL: return UV_EINVAL;
  case pdFREERTOS_ERRNO_ENOMEM: return UV_ENOMEM;
  case pdFREERTOS_ERRNO_ENOBUFS: return UV_ENOBUFS;
  case pdFREERTOS_ERRNO_ENOPROTOOPT: return UV_ENOPROTOOPT;
  case pdFREERTOS_ERRNO_EADDRINUSE: return UV_EADDRINUSE;
  case pdFREERTOS_ERRNO_EADDRNOTAVAIL: return UV_EADDRNOTAVAIL;
  case pdFREERTOS_ERRNO_EAFNOSUPPORT: return UV_EAFNOSUPPORT;
  case pdFREERTOS_ERRNO_ENOTCONN: return UV_ENOTCONN;
  case pdFREERTOS_ERRNO_ECANCELED: return UV_ECANCELED;
  default: return UV_EIO;
  }
}

static int uv__udp_is_ipv6(const uv_udp_t* handle) {
  return (handle->flags & UV_HANDLE_IPV6) != 0;
}

static unsigned int uv__udp_addrlen(int family) {
  if (family == AF_INET)
    return sizeof(uv_sockaddr_in_t);
  if (family == AF_INET6)
    return sizeof(uv_sockaddr_in6_t);
  return 0;
}

static int uv__udp_to_freertos(const uv_sockaddr_t* src,
                               struct freertos_sockaddr* dst) {
  const uv_sockaddr_in_t* in;
#if ipconfigUSE_IPv6 != 0
  const uv_sockaddr_in6_t* in6;
#endif

  memset(dst, 0, sizeof(*dst));
  dst->sin_len = sizeof(*dst);
  switch (src->sa_family) {
  case AF_INET:
    in = (const uv_sockaddr_in_t*) src;
    dst->sin_family = FREERTOS_AF_INET;
    dst->sin_port = in->sin_port;
    dst->sin_address.ulIP_IPv4 = in->sin_addr.s_addr;
    return 0;
#if ipconfigUSE_IPv6 != 0
  case AF_INET6:
    in6 = (const uv_sockaddr_in6_t*) src;
    dst->sin_family = FREERTOS_AF_INET6;
    dst->sin_port = in6->sin6_port;
    dst->sin_flowinfo = in6->sin6_flowinfo;
    memcpy(dst->sin_address.xIP_IPv6.ucBytes,
           in6->sin6_addr.s6_addr,
           sizeof(in6->sin6_addr.s6_addr));
    return 0;
#endif
  default:
    return UV_EAFNOSUPPORT;
  }
}

static void uv__udp_from_freertos(const struct freertos_sockaddr* src,
                                  uv_sockaddr_in6_t* dst) {
  uv_sockaddr_in_t* in;

  memset(dst, 0, sizeof(*dst));
#if ipconfigUSE_IPv6 != 0
  if (src->sin_family == FREERTOS_AF_INET6) {
    dst->sin6_family = AF_INET6;
    dst->sin6_port = src->sin_port;
    dst->sin6_flowinfo = src->sin_flowinfo;
    memcpy(dst->sin6_addr.s6_addr,
           src->sin_address.xIP_IPv6.ucBytes,
           sizeof(dst->sin6_addr.s6_addr));
    return;
  }
#endif
  in = (uv_sockaddr_in_t*) dst;
  in->sin_family = AF_INET;
  in->sin_port = src->sin_port;
  in->sin_addr.s_addr = src->sin_address.ulIP_IPv4;
}

static int uv__udp_addr_equal(const uv_sockaddr_in6_t* a,
                              const uv_sockaddr_in6_t* b) {
  const uv_sockaddr_in_t* a4;
  const uv_sockaddr_in_t* b4;

  if (a->sin6_family != b->sin6_family)
    return 0;
  if (a->sin6_family == AF_INET6) {
    return a->sin6_port == b->sin6_port &&
           0 == memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr));
  }
  a4 = (const uv_sockaddr_in_t*) a;
  b4 = (const uv_sockaddr_in_t*) b;
  return a4->sin_port == b4->sin_port &&
         a4->sin_addr.s_addr == b4->sin_addr.s_addr;
}

static void uv__udp_set_socket(uv_udp_t* handle, Socket_t sock, int ipv6) {
  SemaphoreHandle_t sema;

  /* Can only fail when the option isn't compiled in, and we #error on that. */
  sema = handle->loop->wakeup;
  FreeRTOS_setsockopt(sock, 0, FREERTOS_SO_SET_SEMAPHORE, &sema, sizeof(sema));
  handle->socket = sock;
  if (ipv6)
    handle->flags |= UV_HANDLE_IPV6;
  else
    handle->flags &= ~UV_HANDLE_IPV6;
}

static int uv__udp_socket(uv_udp_t* handle, int domain) {
  BaseType_t family;
  Socket_t sock;

  if (handle->socket != NULL)
    return 0;

  if (domain == AF_INET)
    family = FREERTOS_AF_INET;
#if ipconfigUSE_IPv6 != 0
  else if (domain == AF_INET6)
    family = FREERTOS_AF_INET6;
#endif
  else
    return UV_EAFNOSUPPORT;

  sock = FreeRTOS_socket(family, FREERTOS_SOCK_DGRAM, FREERTOS_IPPROTO_UDP);
  if (xSocketValid(sock) != pdTRUE)
    return UV_ENOMEM;  /* Most likely reason. */

  uv__udp_set_socket(handle, sock, domain == AF_INET6);
  return 0;
}

static int uv__udp_bind_socket(uv_udp_t* handle, const uv_sockaddr_t* addr) {
  struct freertos_sockaddr fa;
  BaseType_t rc;
  int err;

  err = uv__udp_to_freertos(addr, &fa);
  if (err)
    return err;

  /* FreeRTOS_bind() blocks until the IP task has processed the request. */
  rc = FreeRTOS_bind(handle->socket, &fa, sizeof(fa));
  if (rc == -pdFREERTOS_ERRNO_EINVAL) {
    /* FreeRTOS_bind() returns EINVAL for every failure the IP task reports.
     * Port in use is the likely one when a port was requested, no ephemeral
     * port available when it wasn't.
     */
    return fa.sin_port != 0 ? UV_EADDRINUSE : UV_EADDRNOTAVAIL;
  }
  if (rc != 0)
    return uv__udp_err(rc);

  handle->flags |= UV_HANDLE_BOUND;
  return 0;
}

static int uv__udp_maybe_bind(uv_udp_t* handle, int domain) {
  uv_sockaddr_in6_t addr;
  int err;

  if (handle->flags & UV_HANDLE_BOUND)
    return 0;

  if (handle->socket != NULL)
    domain = uv__udp_is_ipv6(handle) ? AF_INET6 : AF_INET;

  err = uv__udp_socket(handle, domain);
  if (err)
    return err;

  memset(&addr, 0, sizeof(addr));
  addr.sin6_family = domain;  /* Same offset in uv_sockaddr_in_t. */
  return uv__udp_bind_socket(handle, (const uv_sockaddr_t*) &addr);
}

static int uv__udp_prep_send(uv_udp_t* handle,
                             const uv_buf_t bufs[],
                             unsigned int nbufs,
                             const uv_sockaddr_t* addr) {
  int is_ipv6;
  int err;

  if (handle->type != UV_UDP)
    return UV_EINVAL;
  if (uv__is_closing(handle))
    return UV_EINVAL;
  if (addr != NULL && (handle->flags & UV_HANDLE_UDP_CONNECTED))
    return UV_EISCONN;
  if (addr == NULL && !(handle->flags & UV_HANDLE_UDP_CONNECTED))
    return UV_EDESTADDRREQ;
  if (nbufs < 1)
    return UV_EINVAL;
  if (addr != NULL && uv__udp_addrlen(addr->sa_family) == 0)
    return UV_EINVAL;

  if (addr != NULL) {
    err = uv__udp_maybe_bind(handle, addr->sa_family);
    if (err)
      return err;
    is_ipv6 = (addr->sa_family == AF_INET6);
    if (is_ipv6 != uv__udp_is_ipv6(handle))
      return UV_EINVAL;  /* Wrong family for this socket. */
  }

  return 0;
}

static int uv__udp_sendto(uv_udp_t* handle,
                          const uv_buf_t bufs[],
                          unsigned int nbufs,
                          const uv_sockaddr_t* addr) {
  struct freertos_sockaddr fa;
  unsigned int i;
  size_t maxlen;
  size_t len;
  int32_t n;
  char* base;
  char* p;
  int flags;
  int type;
  int err;

  if (addr == NULL)
    addr = (const uv_sockaddr_t*) &handle->peer;

  err = uv__udp_to_freertos(addr, &fa);
  if (err)
    return err;

  maxlen = UV__UDP_IPV4_MAX_PAYLOAD;
#if ipconfigUSE_IPv6 != 0
  if (uv__udp_is_ipv6(handle))
    maxlen = UV__UDP_IPV6_MAX_PAYLOAD;
#endif

  len = uv__count_bufs(bufs, nbufs);
  if (len > maxlen)
    return UV_EMSGSIZE;  /* No IP fragmentation. */

  if (len == 0) {
    /* Can't use the zero-copy path: a return value of zero is ambiguous
     * and would leave us not knowing who owns the buffer. In copy mode the
     * stack always owns it. Zero also means "dropped" but UDP is unreliable
     * anyway.
     */
    n = FreeRTOS_sendto(handle->socket, "", 0, FREERTOS_MSG_DONTWAIT,
                        &fa, sizeof(fa));
    return n < 0 ? uv__udp_err(n) : 0;
  }

  /* Gather the buffers straight into a network buffer, then hand it to the
   * stack. That's one copy, same as FreeRTOS_sendto() in copy mode, and it
   * works for any number of buffers.
   */
  type = uv__udp_is_ipv6(handle) ? ipTYPE_IPv6 : ipTYPE_IPv4;
  base = FreeRTOS_GetUDPPayloadBuffer_Multi(len, 0, type);
  if (base == NULL)
    return UV_EAGAIN;

  for (p = base, i = 0; i < nbufs; p += bufs[i].len, i++)
    if (bufs[i].len > 0)
      memcpy(p, bufs[i].base, bufs[i].len);

  flags = FREERTOS_ZERO_COPY | FREERTOS_MSG_DONTWAIT;
  n = FreeRTOS_sendto(handle->socket, base, len, flags, &fa, sizeof(fa));
  if (n == (int32_t) len)
    return len;  /* The stack owns the buffer now. */

  /* Not sent, we still own the buffer. Zero means the IP task's event queue
   * is full or the socket couldn't be bound.
   */
  FreeRTOS_ReleaseUDPPayloadBuffer(base);
  if (n < 0)
    return uv__udp_err(n);
  return UV_EAGAIN;
}

static void uv__udp_make_pending(uv_udp_t* handle) {
  if (uv__queue_empty(&handle->pending_queue)) {
    uv__queue_insert_tail(&handle->loop->pending_queue,
                          &handle->pending_queue);
  }
}

static void uv__udp_flush(uv_udp_t* handle) {
  uv_udp_send_t* req;
  struct uv__queue* q;
  int r;

  while (!uv__queue_empty(&handle->write_queue)) {
    q = uv__queue_head(&handle->write_queue);
    req = uv__queue_data(q, uv_udp_send_t, queue);

    r = uv__udp_sendto(handle,
                       req->bufs,
                       req->nbufs,
                       (const uv_sockaddr_t*) &req->addr);
    if (r == UV_EAGAIN)
      break;  /* Retry later, see uv__udp_io_blocked(). */

    req->status = r;
    handle->send_queue_size -= uv__count_bufs(req->bufs, req->nbufs);
    handle->send_queue_count--;
    uv__queue_remove(q);
    uv__queue_insert_tail(&handle->write_completed_queue, q);
    uv__udp_make_pending(handle);
  }
}

static void uv__udp_recv(uv_udp_t* handle) {
  struct freertos_sockaddr from;
  uv_sockaddr_in6_t addr;
  socklen_t fromlen;
  unsigned flags;
  uv_buf_t buf;
  void* payload;
  int32_t n;
  size_t len;
  int count;

  /* Prevent loop starvation. */
  for (count = 32; count > 0; count--) {
    /* The recv_cb can stop reading or close the handle. */
    if (!(handle->flags & UV_HANDLE_READING))
      return;

    /* Zero-copy, so the stack tells us the real size of the datagram. In copy
     * mode it silently truncates and we can't set UV_UDP_PARTIAL.
     */
    payload = NULL;
    fromlen = sizeof(from);
    flags = FREERTOS_ZERO_COPY | FREERTOS_MSG_DONTWAIT;
    n = FreeRTOS_recvfrom(handle->socket, &payload, 0, flags, &from, &fromlen);
    if (n == -pdFREERTOS_ERRNO_EWOULDBLOCK)
      return;

    if (n < 0) {
      buf = uv_buf_init(NULL, 0);
      handle->alloc_cb((uv_handle_t*) handle, 64 * 1024, &buf);
      if (buf.base == NULL || buf.len == 0)
        handle->recv_cb(handle, UV_ENOBUFS, &buf, NULL, 0);
      else
        handle->recv_cb(handle, uv__udp_err(n), &buf, NULL, 0);
      return;
    }

    uv__udp_from_freertos(&from, &addr);

    /* FreeRTOS-Plus-TCP doesn't have connected sockets, emulate them. */
    if (handle->flags & UV_HANDLE_UDP_CONNECTED) {
      if (!uv__udp_addr_equal(&addr, &handle->peer)) {
        FreeRTOS_ReleaseUDPPayloadBuffer(payload);
        continue;
      }
    }

    /* We know the size of the datagram so suggest exactly that. Memory is
     * scarce on MCUs, 64 KiB like on other platforms is a bad idea.
     */
    len = n;
    buf = uv_buf_init(NULL, 0);
    handle->alloc_cb((uv_handle_t*) handle, len > 0 ? len : 1, &buf);
    if (buf.base == NULL || buf.len == 0) {
      FreeRTOS_ReleaseUDPPayloadBuffer(payload);
      handle->recv_cb(handle, UV_ENOBUFS, &buf, NULL, 0);
      return;
    }

    flags = 0;
    if (len > buf.len) {
      len = buf.len;
      flags = UV_UDP_PARTIAL;
    }
    if (len > 0)
      memcpy(buf.base, payload, len);
    FreeRTOS_ReleaseUDPPayloadBuffer(payload);

    handle->recv_cb(handle, len, &buf, (const uv_sockaddr_t*) &addr, flags);
  }

  /* There may be more. Make sure the next poll doesn't block. */
  uv__loop_wakeup(handle->loop);
}

int uv__udp_io_blocked(uv_loop_t* loop) {
  struct uv__queue* q;
  uv_udp_t* handle;

  uv__queue_foreach(q, &loop->udp_handles) {
    handle = uv__queue_data(q, uv_udp_t, queue);
    if (!uv__queue_empty(&handle->write_queue))
      return 1;
  }
  return 0;
}

void uv__udp_io(uv_loop_t* loop) {
  struct uv__queue queue;
  struct uv__queue* q;
  uv_udp_t* handle;

  /* Callbacks can close handles, which removes them from loop->udp_handles.
   * Same trick as uv__run_idle() and friends: move the list, then put each
   * handle back before running its callbacks.
   */
  uv__queue_move(&loop->udp_handles, &queue);
  while (!uv__queue_empty(&queue)) {
    q = uv__queue_head(&queue);
    handle = uv__queue_data(q, uv_udp_t, queue);
    uv__queue_remove(q);
    uv__queue_insert_tail(&loop->udp_handles, q);
    uv__udp_flush(handle);
    uv__udp_recv(handle);
  }
}

static void uv__udp_run_completed(uv_udp_t* handle) {
  struct uv__queue* q;
  uv_udp_send_t* req;

  while (!uv__queue_empty(&handle->write_completed_queue)) {
    q = uv__queue_head(&handle->write_completed_queue);
    uv__queue_remove(q);

    req = uv__queue_data(q, uv_udp_send_t, queue);
    uv__req_unregister(handle->loop);

    if (req->bufs != req->bufsml)
      uv__free(req->bufs);
    req->bufs = NULL;

    if (req->cb != NULL)
      req->cb(req, req->status < 0 ? (int) req->status : 0);
  }

  if (uv__queue_empty(&handle->write_queue))
    if (!(handle->flags & UV_HANDLE_READING))
      uv__handle_stop(handle);
}

void uv__udp_run_pending(uv_udp_t* handle) {
  uv__udp_run_completed(handle);
}

void uv__udp_close(uv_udp_t* handle) {
  SemaphoreHandle_t sema;
  uv_udp_send_t* req;
  struct uv__queue* q;

  handle->flags &= ~UV_HANDLE_READING;

  if (handle->socket != NULL) {
    /* Closing is asynchronous, the IP task can still touch the socket for
     * a while. Detach it from the loop's semaphore first; the loop may be
     * gone by the time the IP task is done.
     */
    sema = NULL;
    FreeRTOS_setsockopt(handle->socket, 0, FREERTOS_SO_SET_SEMAPHORE,
                        &sema, sizeof(sema));
    FreeRTOS_closesocket(handle->socket);
    handle->socket = NULL;
  }

  /* Cancel queued sends. Their callbacks run in uv__udp_finish_close(). */
  while (!uv__queue_empty(&handle->write_queue)) {
    q = uv__queue_head(&handle->write_queue);
    uv__queue_remove(q);
    req = uv__queue_data(q, uv_udp_send_t, queue);
    req->status = UV_ECANCELED;
    handle->send_queue_size -= uv__count_bufs(req->bufs, req->nbufs);
    handle->send_queue_count--;
    uv__queue_insert_tail(&handle->write_completed_queue, q);
  }

  uv__queue_remove(&handle->queue);
  uv__queue_init(&handle->queue);
  uv__queue_remove(&handle->pending_queue);
  uv__queue_init(&handle->pending_queue);
  uv__handle_stop(handle);
}

void uv__udp_finish_close(uv_udp_t* handle) {
  assert(uv__queue_empty(&handle->write_queue));
  assert(handle->send_queue_size == 0);
  assert(handle->send_queue_count == 0);
  /* Run the callbacks of completed and cancelled sends, like on UNIX. */
  uv__udp_run_completed(handle);
}

int uv_udp_init_ex(uv_loop_t* loop, uv_udp_t* handle, unsigned int flags) {
  unsigned int extra_flags;
  int domain;
  int err;

  domain = flags & 0xFF;
  if (domain != AF_INET && domain != AF_INET6 && domain != AF_UNSPEC)
    return UV_EINVAL;
  /* Accept UV_UDP_RECVMMSG for portability, treat it as a no-op. */
  extra_flags = flags & ~0xFF;
  if (extra_flags & ~UV_UDP_RECVMMSG)
    return UV_EINVAL;

  uv__handle_init(loop, (uv_handle_t*) handle, UV_UDP);
  handle->send_queue_size = 0;
  handle->send_queue_count = 0;
  handle->socket = NULL;
  handle->alloc_cb = NULL;
  handle->recv_cb = NULL;
  memset(&handle->peer, 0, sizeof(handle->peer));
  uv__queue_init(&handle->pending_queue);
  uv__queue_init(&handle->write_queue);
  uv__queue_init(&handle->write_completed_queue);
  if (domain != AF_UNSPEC) {
    err = uv__udp_socket(handle, domain);
    if (err) {
      uv__queue_remove(&handle->handle_queue);  /* Undo uv__handle_init(). */
      return err;
    }
  }
  uv__queue_insert_tail(&loop->udp_handles, &handle->queue);

  return 0;
}

int uv_udp_init(uv_loop_t* loop, uv_udp_t* handle) {
  return uv_udp_init_ex(loop, handle, AF_UNSPEC);
}

int uv_udp_open_ex(uv_udp_t* handle, uv_os_sock_t sock, unsigned int flags) {
  struct freertos_sockaddr fa;
  int ipv6;

  if (handle->type != UV_UDP)
    return UV_EINVAL;
  if (handle->socket != NULL)
    return UV_EBUSY;
  if (flags != 0)
    return UV_ENOTSUP;  /* UV_UDP_REUSEADDR and UV_UDP_REUSEPORT. */
  if (xSocketValid(sock) != pdTRUE)
    return UV_EBADF;

  ipv6 = 0;
#if ipconfigUSE_IPv6 != 0
  ipv6 = (FreeRTOS_GetIPType(sock) == ipTYPE_IPv6);
#endif
  uv__udp_set_socket(handle, sock, ipv6);

  memset(&fa, 0, sizeof(fa));
  FreeRTOS_GetLocalAddress(sock, &fa);
  if (fa.sin_port != 0)
    handle->flags |= UV_HANDLE_BOUND;

  return 0;
}

int uv_udp_open(uv_udp_t* handle, uv_os_sock_t sock) {
  return uv_udp_open_ex(handle, sock, 0);
}

int uv_udp_bind(uv_udp_t* handle,
                const uv_sockaddr_t* addr,
                unsigned int flags) {
  int err;

  if (handle->type != UV_UDP)
    return UV_EINVAL;
  if (uv__udp_addrlen(addr->sa_family) == 0)
    return UV_EINVAL;

  /* No SO_REUSEADDR or SO_REUSEPORT equivalent. */
  if (flags & (UV_UDP_REUSEADDR | UV_UDP_REUSEPORT))
    return UV_ENOTSUP;

  /* There's no dual-stack mode, IPv6 sockets are always IPv6-only. */
  if (flags & ~(UV_UDP_IPV6ONLY | UV_UDP_LINUX_RECVERR))
    return UV_EINVAL;
  if ((flags & UV_UDP_IPV6ONLY) && addr->sa_family != AF_INET6)
    return UV_EINVAL;

  if (handle->flags & UV_HANDLE_BOUND)
    return UV_EINVAL;

  err = uv__udp_socket(handle, addr->sa_family);
  if (err)
    return err;

  if ((addr->sa_family == AF_INET6) != uv__udp_is_ipv6(handle))
    return UV_EINVAL;

  return uv__udp_bind_socket(handle, addr);
}

int uv_udp_connect(uv_udp_t* handle, const uv_sockaddr_t* addr) {
  unsigned int addrlen;
  int err;

  if (handle->type != UV_UDP)
    return UV_EINVAL;

  if (addr == NULL) {
    if (!(handle->flags & UV_HANDLE_UDP_CONNECTED))
      return UV_ENOTCONN;
    handle->flags &= ~UV_HANDLE_UDP_CONNECTED;
    memset(&handle->peer, 0, sizeof(handle->peer));
    return 0;
  }

  addrlen = uv__udp_addrlen(addr->sa_family);
  if (addrlen == 0)
    return UV_EINVAL;

  if (handle->flags & UV_HANDLE_UDP_CONNECTED)
    return UV_EISCONN;

  err = uv__udp_maybe_bind(handle, addr->sa_family);
  if (err)
    return err;

  if ((addr->sa_family == AF_INET6) != uv__udp_is_ipv6(handle))
    return UV_EINVAL;

  /* There are no connected sockets in FreeRTOS-Plus-TCP. Libuv remembers the
   * peer, sends to it, and drops datagrams from other addresses.
   */
  memset(&handle->peer, 0, sizeof(handle->peer));
  memcpy(&handle->peer, addr, addrlen);
  handle->flags |= UV_HANDLE_UDP_CONNECTED;
  return 0;
}

int uv_udp_getpeername(const uv_udp_t* handle,
                       uv_sockaddr_t* name,
                       int* namelen) {
  unsigned int addrlen;

  if (handle->type != UV_UDP)
    return UV_EINVAL;
  if (!(handle->flags & UV_HANDLE_UDP_CONNECTED))
    return UV_ENOTCONN;

  addrlen = uv__udp_addrlen(handle->peer.sin6_family);
  if (*namelen < (int) addrlen)
    return UV_EINVAL;

  memcpy(name, &handle->peer, addrlen);
  *namelen = addrlen;
  return 0;
}

int uv_udp_getsockname(const uv_udp_t* handle,
                       uv_sockaddr_t* name,
                       int* namelen) {
  struct freertos_sockaddr fa;
  uv_sockaddr_in6_t addr;
  unsigned int addrlen;

  if (handle->type != UV_UDP)
    return UV_EINVAL;
  if (handle->socket == NULL)
    return UV_EBADF;

  memset(&fa, 0, sizeof(fa));
  FreeRTOS_GetLocalAddress(handle->socket, &fa);
  uv__udp_from_freertos(&fa, &addr);

  addrlen = uv__udp_addrlen(addr.sin6_family);
  if (*namelen < (int) addrlen)
    return UV_EINVAL;

  memcpy(name, &addr, addrlen);
  *namelen = addrlen;
  return 0;
}

int uv_udp_send(uv_udp_send_t* req,
                uv_udp_t* handle,
                const uv_buf_t bufs[],
                unsigned int nbufs,
                const uv_sockaddr_t* addr,
                uv_udp_send_cb send_cb) {
  int empty;
  int err;

  err = uv__udp_prep_send(handle, bufs, nbufs, addr);
  if (err)
    return err;

  if (addr == NULL)
    addr = (const uv_sockaddr_t*) &handle->peer;

  req->bufs = req->bufsml;
  if (nbufs > ARRAY_SIZE(req->bufsml)) {
    req->bufs = uv__malloc(nbufs * sizeof(bufs[0]));
    if (req->bufs == NULL)
      return UV_ENOMEM;
  }

  uv__req_init(handle->loop, req, UV_UDP_SEND);
  memset(&req->addr, 0, sizeof(req->addr));
  memcpy(&req->addr, addr, uv__udp_addrlen(addr->sa_family));
  memcpy(req->bufs, bufs, nbufs * sizeof(bufs[0]));
  req->nbufs = nbufs;
  req->status = 0;
  req->handle = handle;
  req->cb = send_cb;
  handle->send_queue_size += uv__count_bufs(req->bufs, req->nbufs);
  handle->send_queue_count++;

  empty = uv__queue_empty(&handle->write_queue);
  uv__queue_insert_tail(&handle->write_queue, &req->queue);
  uv__handle_start(handle);

  /* Try to send it right away. The callback always runs later, from the
   * event loop, never from inside uv_udp_send().
   */
  if (empty)
    uv__udp_flush(handle);

  return 0;
}

int uv_udp_try_send(uv_udp_t* handle,
                    const uv_buf_t bufs[],
                    unsigned int nbufs,
                    const uv_sockaddr_t* addr) {
  int err;

  err = uv__udp_prep_send(handle, bufs, nbufs, addr);
  if (err)
    return err;

  /* Don't jump the queue. */
  if (handle->send_queue_count > 0)
    return UV_EAGAIN;

  return uv__udp_sendto(handle, bufs, nbufs, addr);
}

int uv_udp_try_send2(uv_udp_t* handle,
                     unsigned int count,
                     uv_buf_t* bufs[/*count*/],
                     unsigned int nbufs[/*count*/],
                     uv_sockaddr_t* addrs[/*count*/],
                     unsigned int flags) {
  unsigned int i;
  int err;

  if (count < 1)
    return UV_EINVAL;
  if (flags != 0)
    return UV_EINVAL;

  for (i = 0; i < count; i++) {
    err = uv__udp_prep_send(handle, bufs[i], nbufs[i], addrs[i]);
    if (err)
      return err;
  }

  if (handle->send_queue_count > 0)
    return UV_EAGAIN;

  /* Returns the number of datagrams sent, or an error if none were. */
  for (i = 0; i < count; i++) {
    err = uv__udp_sendto(handle, bufs[i], nbufs[i], addrs[i]);
    if (err < 0)
      return i > 0 ? (int) i : err;
  }

  return count;
}

int uv_udp_recv_start(uv_udp_t* handle,
                      uv_alloc_cb alloc_cb,
                      uv_udp_recv_cb recv_cb) {
  int err;

  if (handle->type != UV_UDP || alloc_cb == NULL || recv_cb == NULL)
    return UV_EINVAL;
  if (handle->flags & UV_HANDLE_READING)
    return UV_EALREADY;

  err = uv__udp_maybe_bind(handle, AF_INET);
  if (err)
    return err;

  handle->alloc_cb = alloc_cb;
  handle->recv_cb = recv_cb;
  handle->flags |= UV_HANDLE_READING;
  uv__handle_start(handle);

  /* Datagrams may already be waiting and the IP task won't tell us again. */
  uv__loop_wakeup(handle->loop);
  return 0;
}

int uv_udp_recv_stop(uv_udp_t* handle) {
  if (handle->type != UV_UDP)
    return UV_EINVAL;

  handle->flags &= ~UV_HANDLE_READING;
  if (uv__queue_empty(&handle->write_queue))
    uv__handle_stop(handle);

  handle->alloc_cb = NULL;
  handle->recv_cb = NULL;
  return 0;
}

int uv_udp_set_broadcast(uv_udp_t* handle, int on) {
  if (handle->type != UV_UDP)
    return UV_EINVAL;
  /* FreeRTOS-Plus-TCP always allows broadcast and it can't be turned off. */
  return on ? 0 : UV_ENOTSUP;
}

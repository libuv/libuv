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

#ifndef UV_FREERTOS_H
#define UV_FREERTOS_H

#include <FreeRTOS.h>
#include <semphr.h>
#include <timers.h>

#include "uv/threadpool.h"

typedef struct uv_buf_t {
  char* base;
  unsigned int len;
} uv_buf_t;

/* So we don't need FreeRTOS_Sockets.h and FreeRTOSIPConfig.h. */
struct xSOCKET;

typedef int uv_file;
typedef struct xSOCKET* uv_os_sock_t;
typedef int uv_os_fd_t;
typedef int uv_pid_t;
typedef int uv_gid_t;
typedef int uv_uid_t;

#define UV_ONCE_INIT {0}

typedef struct uv_barrier_s uv_barrier_t;
typedef struct uv_cond_s uv_cond_t;
typedef struct uv_key_s uv_key_t;
typedef struct uv_mutex_s uv_mutex_t;
typedef struct uv_once_s uv_once_t;
typedef struct uv_rwlock_s uv_rwlock_t;
typedef struct uv_sem_s uv_sem_t;
typedef struct uv_thread_s uv_thread_t;

typedef struct uv_lib_s {} uv_lib_t;
typedef struct {} uv__dirent_t;

struct uv_once_s {
  volatile uint32_t flag;
};

struct uv_sem_s {
  SemaphoreHandle_t sema;
#if configSUPPORT_STATIC_ALLOCATION == 1
  StaticSemaphore_t sema_buf;
#endif
};

struct uv_mutex_s {
  SemaphoreHandle_t sema;
  int recursive;
#if configSUPPORT_STATIC_ALLOCATION == 1
  StaticSemaphore_t sema_buf;
#endif
};

struct uv_rwlock_s {
  uv_mutex_t mutex;
  uv_sem_t sem;
  uint32_t count;
};

struct uv_cond_s {
  uv_mutex_t mutex;
  struct uv__queue queue;
};

struct uv_barrier_s {
  uv_mutex_t mutex;
  uv_cond_t cond;
  unsigned threshold;
  unsigned out;
  unsigned in;
};

struct uv_thread_s {
  TaskHandle_t task;
  void* ctx;
};

struct uv_key_s {
  uint32_t idx;
};

struct uv_addrinfo_s {
};

/* Same values as FREERTOS_AF_INET and FREERTOS_AF_INET6, and Linux. */
#ifndef AF_UNSPEC
# define AF_UNSPEC 0
#endif
#ifndef AF_INET
# define AF_INET 2
#endif
#ifndef AF_INET6
# define AF_INET6 10
#endif

/* BSD socket address layouts. Ports and addresses are in network byte order,
 * like they are on other platforms. Libuv converts them to and from
 * struct freertos_sockaddr internally.
 */
struct uv_sockaddr_s {
  unsigned short sa_family;
  char sa_data[14];
};

struct uv_sockaddr_in_s {
  unsigned short sin_family;
  unsigned short sin_port;
  struct {
    uint32_t s_addr;
  } sin_addr;
  unsigned char sin_zero[8];
};

struct uv_sockaddr_in6_s {
  unsigned short sin6_family;
  unsigned short sin6_port;
  uint32_t sin6_flowinfo;
  struct {
    unsigned char s6_addr[16];
  } sin6_addr;
  uint32_t sin6_scope_id;
};

#define UV_CONNECT_PRIVATE_FIELDS
#define UV_DIR_PRIVATE_FIELDS
#define UV_FS_EVENT_PRIVATE_FIELDS
#define UV_FS_PRIVATE_FIELDS
#define UV_GETADDRINFO_PRIVATE_FIELDS
#define UV_GETNAMEINFO_PRIVATE_FIELDS
#define UV_PIPE_PRIVATE_FIELDS
#define UV_POLL_PRIVATE_FIELDS
#define UV_PRIVATE_REQ_TYPES
#define UV_PROCESS_PRIVATE_FIELDS
#define UV_REQ_PRIVATE_FIELDS
#define UV_REQ_TYPE_PRIVATE
#define UV_SHUTDOWN_PRIVATE_FIELDS
#define UV_SIGNAL_PRIVATE_FIELDS
#define UV_TCP_PRIVATE_FIELDS
#define UV_TTY_PRIVATE_FIELDS
#define UV_WORK_PRIVATE_FIELDS
#define UV_WRITE_PRIVATE_FIELDS
#define UV_STREAM_PRIVATE_FIELDS

#define UV_ASYNC_PRIVATE_FIELDS                                               \
  uv_async_cb async_cb;                                                       \
  struct uv__queue queue;                                                     \
  int pending;

#define UV_CHECK_PRIVATE_FIELDS                                               \
  uv_check_cb check_cb;                                                       \
  struct uv__queue queue;                                                     \

#define UV_HANDLE_PRIVATE_FIELDS                                              \
  uv_handle_t* next_closing;                                                  \
  int flags;                                                                  \

#define UV_UDP_PRIVATE_FIELDS                                                 \
  uv_os_sock_t socket;                                                        \
  uv_alloc_cb alloc_cb;                                                       \
  uv_udp_recv_cb recv_cb;                                                     \
  struct uv__queue queue;                                                     \
  struct uv__queue pending_queue;                                             \
  struct uv__queue write_queue;                                               \
  struct uv__queue write_completed_queue;                                     \
  struct uv_sockaddr_in6_s peer;                                              \

#define UV_UDP_SEND_PRIVATE_FIELDS                                            \
  struct uv__queue queue;                                                     \
  struct uv_sockaddr_in6_s addr;                                              \
  unsigned int nbufs;                                                         \
  uv_buf_t* bufs;                                                             \
  long status;                                                                \
  uv_buf_t bufsml[4];                                                         \

#define UV_IDLE_PRIVATE_FIELDS                                                \
  uv_idle_cb idle_cb;                                                         \
  struct uv__queue queue;                                                     \

#if configSUPPORT_STATIC_ALLOCATION == 1
# define UV_LOOP_WAKEUP_BUF StaticSemaphore_t wakeup_buf;
#else
# define UV_LOOP_WAKEUP_BUF
#endif

#define UV_LOOP_PRIVATE_FIELDS                                                \
  uv_handle_t* closing_handles;                                               \
  struct uv__queue async_handles;                                             \
  struct uv__queue check_handles;                                             \
  struct uv__queue idle_handles;                                              \
  struct uv__queue pending_queue;                                             \
  struct uv__queue prepare_handles;                                           \
  struct {                                                                    \
    void* min;                                                                \
    unsigned int nelts;                                                       \
  } timer_heap;                                                               \
  uint64_t timer_counter;                                                     \
  uint64_t time;                                                              \
  struct uv__queue udp_handles;                                               \
  SemaphoreHandle_t wakeup;                                                   \
  UV_LOOP_WAKEUP_BUF                                                          \

#define UV_PREPARE_PRIVATE_FIELDS                                             \
  uv_prepare_cb prepare_cb;                                                   \
  struct uv__queue queue;                                                     \


#define UV_TIMER_PRIVATE_FIELDS                                               \
  uv_timer_cb timer_cb;                                                       \
  union {                                                                     \
    void* heap[3];                                                            \
    struct uv__queue queue;                                                   \
  } node;                                                                     \
  uint64_t timeout;                                                           \
  uint64_t repeat;                                                            \
  uint64_t start_id;                                                          \

#endif  /* UV_FREERTOS_H */

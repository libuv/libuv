
.. _freertos:

FreeRTOS notes
==============

FreeRTOS is closer to an operating system toolkit than an operating system
proper, that's why the FreeRTOS port provides only functionality that FreeRTOS
itself provides out of the box, which isn't much.

All the libuv API functions are still there but they return ``UV_ENOTSUP``
when something is unsupported.

Things that work:

- :c:type:`uv_async_t`
- :c:type:`uv_check_t`
- :c:type:`uv_cond_t`
- :c:type:`uv_handle_t`
- :c:type:`uv_idle_t`
- :c:type:`uv_timer_t`

- :c:type:`uv_barrier_t`
- :c:type:`uv_key_t` - needs ``configNUM_THREAD_LOCAL_STORAGE_POINTERS > 0`` and the scheduler running
- :c:type:`uv_mutex_t`
- :c:type:`uv_once_t`
- :c:type:`uv_prepare_t`
- :c:type:`uv_rwlock_t`
- :c:type:`uv_sem_t`
- :c:type:`uv_thread_t`

- :c:func:`uv_replace_allocator` - and you should use it because the default
  allocator probably won't work.

- :c:func:`uv_inet_ntop`, :c:func:`uv_inet_pton`, :c:func:`uv_ip4_addr`,
  :c:func:`uv_ip6_addr`, :c:func:`uv_ip4_name`, :c:func:`uv_ip6_name` and
  :c:func:`uv_ip_name`

- :c:func:`uv_random` - synchronous only, needs a source of random bytes set
  with :c:func:`uv_replace_entropy_source` and returns ``UV_ENOSYS`` without one

- :c:type:`uv_udp_t` - needs FreeRTOS-Plus-TCP, see `UDP`_ below

Things that don't work (this list is not exhaustive):

- :c:type:`uv_cpu_info_t` - no standardized API
- :c:type:`uv_fs_t` - no file system
- :c:type:`uv_getaddrinfo_t` - not implemented
- :c:type:`uv_pipe_t` - no pipes
- :c:type:`uv_process_t` - no processes
- :c:type:`uv_signal_t` - no signals
- :c:type:`uv_tcp_t` - not implemented
- :c:type:`uv_work_t` - no thread pool (probably makes no sense on a MCU anyway)

Libuv functions are not ISR-safe, not even :c:func:`uv_async_send`.

YMMV on 8-bit or 16-bit systems.

Libuv tries its level best to run correctly on systems with unusual tick rates,
like 333 Hz.

Each event loop owns a binary semaphore that :c:func:`uv_async_send` and the
FreeRTOS-Plus-TCP IP task use to wake it up. Libuv does not use task
notifications.

Threads created with :c:func:`uv_thread_create` and :c:func:`uv_thread_create_ex`:

- Inherit the priority of their parent thread; if the scheduler hasn't
  been started yet, priority ``tskIDLE_PRIORITY + 1`` is used instead.

- Get a 128 KiB stack by default; see the ``UV_THREAD_HAS_STACK_SIZE`` option
  of :c:type:`uv_thread_options_t`.

- Should *not* call ``vTaskDelete(NULL)``. See :c:func:`uv_thread_join` and
  :c:func:`uv_thread_detach`.

Build libuv with ``-DUV_FREERTOS_TLS_BASE=<n>`` and ``-DUV_FREERTOS_TLS_SIZE=<n>``
to limit the range of thread-local keys. The default range is
``0..configNUM_THREAD_LOCAL_STORAGE_POINTERS-1`` but that leaves no space for
other parts of your program that depend on thread-local storage.

Libuv requires the following FreeRTOS build options and errors if they are
not set:

- ``INCLUDE_uxTaskPriorityGet``
- ``INCLUDE_vTaskDelay``
- ``INCLUDE_vTaskDelete``
- ``INCLUDE_vTaskSuspend``
- ``INCLUDE_xTaskGetSchedulerState``
- ``configUSE_COUNTING_SEMAPHORES``
- ``configUSE_MUTEXES``

Supported but not required:

- ``configNUM_THREAD_LOCAL_STORAGE_POINTERS`` - makes :c:type:`uv_key_t` work
- ``configUSE_RECURSIVE_MUTEXES`` - makes :c:func:`uv_mutex_init_recursive` work

In your ``CMakeLists.txt``, include FreeRTOS before libuv. Libuv's build scripts
will then auto-detect FreeRTOS and do the right thing. If that's not an option,
set ``LIBUV_BUILD_FOR_FREERTOS=ON`` explicitly. Building with autotools is not
supported.

UDP
---

UDP support requires `FreeRTOS-Plus-TCP <https://www.freertos.org/FreeRTOS-Plus/FreeRTOS_Plus_TCP/>`_.
Include it in your ``CMakeLists.txt`` before libuv, like FreeRTOS itself; libuv
enables UDP support when it sees the ``freertos_plus_tcp`` target. Without
FreeRTOS-Plus-TCP, the :c:type:`uv_udp_t` functions return ``UV_ENOTSUP``.

Libuv requires the following FreeRTOS-Plus-TCP build option and errors if it is
not set:

- ``ipconfigSOCKET_HAS_USER_SEMAPHORE``

FreeRTOS-Plus-TCP must be up and running before you create sockets, i.e., call
``FreeRTOS_IPInit_Multi()`` and wait for ``FreeRTOS_IsNetworkUp()``. Your
application must provide ``xApplicationGetRandomNumber()``; FreeRTOS-Plus-TCP
uses it for, among other things, picking ephemeral ports.

Things that work:

- :c:func:`uv_udp_init`, :c:func:`uv_udp_init_ex`, :c:func:`uv_udp_open`,
  :c:func:`uv_udp_open_ex`, :c:func:`uv_udp_bind`, :c:func:`uv_udp_connect`,
  :c:func:`uv_udp_getpeername`, :c:func:`uv_udp_getsockname`,
  :c:func:`uv_udp_send`, :c:func:`uv_udp_try_send`, :c:func:`uv_udp_try_send2`,
  :c:func:`uv_udp_recv_start` and :c:func:`uv_udp_recv_stop`

- IPv6, when FreeRTOS-Plus-TCP is built with ``ipconfigUSE_IPv6``

Things that work differently:

- :c:type:`uv_os_sock_t` is a FreeRTOS-Plus-TCP ``Socket_t``.

- Ports and addresses in socket addresses are in network byte order, like on
  other platforms. ``AF_INET``, ``AF_INET6`` and ``AF_UNSPEC`` have the same
  values as ``FREERTOS_AF_INET``, ``FREERTOS_AF_INET6`` and Linux.

- The ``suggested_size`` argument of the :c:type:`uv_alloc_cb` is the exact size
  of the datagram, not 64 KiB.

- FreeRTOS-Plus-TCP doesn't have connected UDP sockets. :c:func:`uv_udp_connect`
  makes libuv remember the peer address. Libuv then sends to that address and
  drops datagrams from other addresses.

- Datagrams must fit in a single packet because FreeRTOS-Plus-TCP doesn't do IP
  fragmentation. With the default ``ipconfigNETWORK_MTU`` of 1500, the maximum
  payload is 1472 bytes for IPv4 and 1452 bytes for IPv6. Sending a bigger
  datagram fails with ``UV_EMSGSIZE``.

- FreeRTOS-Plus-TCP reports all bind errors as ``EINVAL``. When the port is
  nonzero, libuv returns ``UV_EADDRINUSE``; when it's zero, ``UV_EADDRNOTAVAIL``.

- IPv6 sockets are always IPv6-only, there is no dual-stack mode.
  ``UV_UDP_IPV6ONLY`` is accepted but has no effect.

- Broadcast is always allowed. :c:func:`uv_udp_set_broadcast` succeeds when
  turning it on and returns ``UV_ENOTSUP`` when turning it off.

- When FreeRTOS-Plus-TCP runs out of network buffers, :c:func:`uv_udp_send`
  queues the datagram and retries every tick until a buffer is available
  because FreeRTOS-Plus-TCP has no way to report that buffers have become
  available. :c:func:`uv_udp_try_send` and :c:func:`uv_udp_try_send2` return
  ``UV_EAGAIN``.

Things that don't work:

- :c:func:`uv_udp_set_membership` and :c:func:`uv_udp_set_source_membership` -
  no IGMP or MLD
- :c:func:`uv_udp_set_multicast_interface`,
  :c:func:`uv_udp_set_multicast_loop`, :c:func:`uv_udp_set_multicast_ttl` and
  :c:func:`uv_udp_set_ttl` - the TTL is a build-time constant,
  ``ipconfigUDP_TIME_TO_LIVE``
- :c:func:`uv_recv_buffer_size` and :c:func:`uv_send_buffer_size` - only
  FreeRTOS-Plus-TCP's TCP sockets have buffer sizes; see
  ``ipconfigUDP_MAX_RX_PACKETS``
- ``UV_UDP_REUSEADDR`` and ``UV_UDP_REUSEPORT`` - :c:func:`uv_udp_bind` returns
  ``UV_ENOTSUP``
- ``UV_UDP_RECVMMSG`` - accepted but has no effect

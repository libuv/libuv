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

#ifndef UV_FREERTOS_INTERNAL_H_
#define UV_FREERTOS_INTERNAL_H_

#include "uv.h"

/* Wake up event loop. Safe to call from any task but not from an ISR. */
void uv__loop_wakeup(uv_loop_t* loop);

#ifdef UV__FREERTOS_PLUS_TCP
/* Called right before uv__io_poll() blocks. Returns nonzero if there are
 * datagrams waiting for a network buffer. The stack doesn't tell us when
 * buffers become available again so the event loop has to poll.
 */
int uv__udp_io_blocked(uv_loop_t* loop);
void uv__udp_io(uv_loop_t* loop);
void uv__udp_run_pending(uv_udp_t* handle);
void uv__udp_close(uv_udp_t* handle);
void uv__udp_finish_close(uv_udp_t* handle);
#endif  /* UV__FREERTOS_PLUS_TCP */

#endif  /* UV_FREERTOS_INTERNAL_H_ */

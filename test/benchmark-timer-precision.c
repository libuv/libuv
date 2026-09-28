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

/* Measures how late chained 1ms timers fire. On Windows without a
 * high-resolution timer (or timeBeginPeriod(1)), expect up to ~15ms. */

#include "task.h"
#include "uv.h"

#include <stdio.h>
#include <stdlib.h>

#define NUM_TIMERS 200

static uv_timer_t timer;
static int fired;
static uint64_t last_fire_time;
static double total_lateness_ms;
static double max_lateness_ms;

static void timer_cb(uv_timer_t* handle) {
  uint64_t now = uv_hrtime();
  double lateness_ms;

  if (last_fire_time != 0) {
    lateness_ms = ((double) (now - last_fire_time) / 1e6) - 1.0;
    if (lateness_ms < 0)
      lateness_ms = 0;
    total_lateness_ms += lateness_ms;
    if (lateness_ms > max_lateness_ms)
      max_lateness_ms = lateness_ms;
  }
  last_fire_time = now;

  fired++;
  if (fired < NUM_TIMERS) {
    ASSERT_OK(uv_timer_start(&timer, timer_cb, 1, 0));
  } else {
    uv_close((uv_handle_t*) &timer, NULL);
  }
}

BENCHMARK_IMPL(timer_precision) {
  uv_loop_t* loop = uv_default_loop();

  ASSERT_OK(uv_timer_init(loop, &timer));
  ASSERT_OK(uv_timer_start(&timer, timer_cb, 1, 0));

  ASSERT_OK(uv_run(loop, UV_RUN_DEFAULT));

  ASSERT_EQ(fired, NUM_TIMERS);

  printf("timer_precision: %d x 1ms one-shot timers, "
        "mean lateness %.3fms, max lateness %.3fms\n",
        NUM_TIMERS,
        total_lateness_ms / (NUM_TIMERS - 1),
        max_lateness_ms);
  fflush(stdout);

  MAKE_VALGRIND_HAPPY(loop);
  return 0;
}

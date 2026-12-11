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
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE.
 */

#include "uv.h"
#include "task.h"

#if defined(__linux__)
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

/* Child exit codes: 0 means the check passed, 1 means it failed, 2 means
 * the environment cannot do the namespace dance (the parent turns it into
 * a skip). */

static int write_file(const char* path, const char* contents) {
  FILE* fp = fopen(path, "w");
  if (fp == NULL)
    return -1;
  if (fputs(contents, fp) == EOF) {
    fclose(fp);
    return -1;
  }
  if (fclose(fp) != 0)
    return -1;
  return 0;
}

static int setup_mount_ns(void) {
  char buf[64];
  uid_t uid = getuid();
  gid_t gid = getgid();

  /* Try a user+mount namespace first (works unprivileged), then a plain
   * mount namespace (works as root). */
  if (unshare(CLONE_NEWUSER | CLONE_NEWNS) == 0) {
    if (write_file("/proc/self/setgroups", "deny") != 0)
      return -1;
    snprintf(buf, sizeof(buf), "0 %d 1", (int) uid);
    if (write_file("/proc/self/uid_map", buf) != 0)
      return -1;
    snprintf(buf, sizeof(buf), "0 %d 1", (int) gid);
    if (write_file("/proc/self/gid_map", buf) != 0)
      return -1;
    return 0;
  }
  if (unshare(CLONE_NEWNS) == 0)
    return 0;
  return -1;
}

/* /proc/stat whose last cpu line ends at EOF without a trailing newline:
 * uv_cpu_info() must return the parsed cpu instead of aborting. */
static int child_check_stat(const char* stat_path) {
  uv_cpu_info_t* cpus;
  int count;
  int r;

  if (mount(stat_path, "/proc/stat", NULL, MS_BIND, NULL) != 0)
    return 2;

  r = uv_cpu_info(&cpus, &count);
  if (r != 0)
    return 1;
  if (count != 1)
    return 1;
  /* Times are reported in multiples of 10 (100 Hz clock tick). */
  if (cpus[0].cpu_times.user != 500 || cpus[0].cpu_times.idle != 5000)
    return 1;
  uv_free_cpu_info(cpus, count);
  return 0;
}

/* cpu0's scaling_max_freq holds unparsable text: uv_cpu_info() must report
 * speed 0 for it instead of aborting. */
static int child_check_freq(const char* cpu_dir) {
  uv_cpu_info_t* cpus;
  int count;
  int r;

  if (mount(cpu_dir, "/sys/devices/system/cpu", NULL, MS_BIND, NULL) != 0)
    return 2;

  r = uv_cpu_info(&cpus, &count);
  if (r != 0)
    return 1;
  if (count < 1)
    return 1;
  if (cpus[0].speed != 0)
    return 1;
  uv_free_cpu_info(cpus, count);
  return 0;
}

/* Returns 0 if the child passed, 2 if the test must be skipped. */
static int run_in_mount_ns(int (*child_fn)(const char*), const char* path) {
  pid_t pid;
  int status;

  pid = fork();
  if (pid == -1)
    return 1;
  if (pid == 0) {
    if (setup_mount_ns() != 0)
      _exit(2);
    _exit(child_fn(path));
  }
  if (waitpid(pid, &status, 0) != pid)
    return 1;
  if (WIFEXITED(status) && WEXITSTATUS(status) == 2)
    return 2;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    return 1;
  return 0;
}

#endif /* defined(__linux__) */


TEST_IMPL(cpu_info_proc_stat_no_trailing_newline) {
#if !defined(__linux__)
  RETURN_SKIP("linux only");
#else
  char dir[] = "/tmp/uv_cpu_info_XXXXXX";
  char stat_path[256];
  int r;

  if (mkdtemp(dir) == NULL)
    RETURN_SKIP("cannot create temp dir");

  snprintf(stat_path, sizeof(stat_path), "%s/stat", dir);
  if (write_file(stat_path,
                 "cpu  100 0 100 1000 0 0\n"
                 "cpu0 50 0 50 500 0 0") != 0) {
    RETURN_SKIP("cannot write fake /proc/stat");
  }

  r = run_in_mount_ns(child_check_stat, stat_path);
  unlink(stat_path);
  rmdir(dir);
  if (r == 2)
    RETURN_SKIP("user/mount namespaces unavailable");
  ASSERT_OK(r);

  return 0;
#endif
}


TEST_IMPL(cpu_info_cpufreq_unparsable) {
#if !defined(__linux__)
  RETURN_SKIP("linux only");
#else
  char dir[] = "/tmp/uv_cpu_info_XXXXXX";
  char cpu0_dir[256];
  char freq_path[256];
  int r;

  if (mkdtemp(dir) == NULL)
    RETURN_SKIP("cannot create temp dir");

  snprintf(cpu0_dir, sizeof(cpu0_dir), "%s/cpu0", dir);
  snprintf(freq_path, sizeof(freq_path), "%s/cpu0/cpufreq", dir);
  if (mkdir(cpu0_dir, 0700) != 0 || mkdir(freq_path, 0700) != 0) {
    RETURN_SKIP("cannot create fake sysfs tree");
  }
  snprintf(freq_path, sizeof(freq_path), "%s/cpu0/cpufreq/scaling_max_freq",
           dir);
  if (write_file(freq_path, "not-a-number\n") != 0) {
    RETURN_SKIP("cannot write fake scaling_max_freq");
  }

  r = run_in_mount_ns(child_check_freq, dir);
  unlink(freq_path);
  snprintf(freq_path, sizeof(freq_path), "%s/cpu0/cpufreq", dir);
  rmdir(freq_path);
  rmdir(cpu0_dir);
  rmdir(dir);
  if (r == 2)
    RETURN_SKIP("user/mount namespaces unavailable");
  ASSERT_OK(r);

  return 0;
#endif
}

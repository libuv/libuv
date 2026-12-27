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

#define _GNU_SOURCE 1

#include "uv.h"
#include "internal.h"

#include <hurd.h>
#include <hurd/fs.h>
#include <mach/message.h>

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The Hurd has no kernel file notification interface usable through poll.
 * Use file_notice_changes() for files and poll metadata for directories,
 * since not all translators implement dir_notice_changes().
 * shortcut: fixed 20 ms polling interval, raise it or add translator events
 * if latency or watcher count becomes a problem. */
#define UV__HURD_FS_EVENT_INTERVAL 20
#define UV__HURD_FILE_CHANGED_ID 20501

typedef struct {
  mach_msg_header_t head;
  mach_msg_type_t ticknoType;
  natural_t tickno;
  mach_msg_type_t changeType;
  file_changed_type_t change;
  mach_msg_type_t startType;
  loff_t start;
  mach_msg_type_t endType;
  loff_t end;
} uv__hurd_file_changed_msg_t;

typedef struct {
  char* name;
  struct stat statbuf;
} uv__hurd_fs_entry_t;

typedef struct {
  int exists;
  uv__hurd_fs_entry_t* entries;
  size_t count;
} uv__hurd_fs_snapshot_t;

typedef struct {
  char* name;
  int events;
} uv__hurd_fs_event_t;

typedef struct {
  uv_fs_event_t* handle;
  uv_timer_t timer;
  int is_dir;
  mach_port_t notify_port;
  uv__hurd_fs_snapshot_t snapshot;
} uv__hurd_fs_watcher_t;


static void uv__hurd_fs_snapshot_free(uv__hurd_fs_snapshot_t* snapshot) {
  size_t i;

  for (i = 0; i < snapshot->count; i++)
    uv__free(snapshot->entries[i].name);
  uv__free(snapshot->entries);
  memset(snapshot, 0, sizeof(*snapshot));
}


static int uv__hurd_fs_snapshot_append(uv__hurd_fs_snapshot_t* snapshot,
                                       const char* name,
                                       const struct stat* statbuf) {
  uv__hurd_fs_entry_t* entries;
  char* copy;

  copy = NULL;
  if (name != NULL) {
    copy = uv__strdup(name);
    if (copy == NULL)
      return UV_ENOMEM;
  }

  entries = uv__realloc(snapshot->entries,
                        (snapshot->count + 1) * sizeof(*entries));
  if (entries == NULL) {
    uv__free(copy);
    return UV_ENOMEM;
  }

  snapshot->entries = entries;
  snapshot->entries[snapshot->count].name = copy;
  snapshot->entries[snapshot->count].statbuf = *statbuf;
  snapshot->count++;

  return 0;
}


static int uv__hurd_fs_entry_cmp(const void* a, const void* b) {
  const uv__hurd_fs_entry_t* left;
  const uv__hurd_fs_entry_t* right;

  left = a;
  right = b;
  return strcmp(left->name, right->name);
}


static int uv__hurd_fs_snapshot_read(const char* path,
                                     int is_dir,
                                     uv__hurd_fs_snapshot_t* snapshot) {
  DIR* dir;
  struct dirent* dent;
  struct stat statbuf;
  char* child;
  size_t len;
  int err;

  memset(snapshot, 0, sizeof(*snapshot));

  if (!is_dir) {
    if (stat(path, &statbuf) != 0) {
      if (errno == ENOENT || errno == ENOTDIR)
        return 0;
      return UV__ERR(errno);
    }
    snapshot->exists = 1;
    return uv__hurd_fs_snapshot_append(snapshot, NULL, &statbuf);
  }

  dir = opendir(path);
  if (dir == NULL) {
    if (errno == ENOENT || errno == ENOTDIR)
      return 0;
    return UV__ERR(errno);
  }

  snapshot->exists = 1;

  while ((dent = readdir(dir)) != NULL) {
    if (strcmp(dent->d_name, ".") == 0 ||
        strcmp(dent->d_name, "..") == 0)
      continue;

    len = strlen(path) + strlen(dent->d_name) + 2;
    child = uv__malloc(len);
    if (child == NULL) {
      err = UV_ENOMEM;
      goto fail;
    }
    snprintf(child, len, "%s/%s", path, dent->d_name);
    err = stat(child, &statbuf);
    uv__free(child);
    if (err != 0)
      continue;

    err = uv__hurd_fs_snapshot_append(snapshot, dent->d_name, &statbuf);
    if (err != 0)
      goto fail;
  }

  closedir(dir);
  if (snapshot->count > 1)
    qsort(snapshot->entries,
          snapshot->count,
          sizeof(*snapshot->entries),
          uv__hurd_fs_entry_cmp);
  return 0;

fail:
  closedir(dir);
  uv__hurd_fs_snapshot_free(snapshot);
  return err;
}


static int uv__hurd_fs_stat_changed(const struct stat* a,
                                    const struct stat* b) {
  return a->st_ino != b->st_ino ||
         a->st_mode != b->st_mode ||
         a->st_size != b->st_size ||
         a->st_mtim.tv_sec != b->st_mtim.tv_sec ||
         a->st_mtim.tv_nsec != b->st_mtim.tv_nsec ||
         a->st_ctim.tv_sec != b->st_ctim.tv_sec ||
         a->st_ctim.tv_nsec != b->st_ctim.tv_nsec;
}


static int uv__hurd_fs_event_append(uv__hurd_fs_event_t** events,
                                    size_t* count,
                                    size_t* capacity,
                                    const char* name,
                                    int event) {
  uv__hurd_fs_event_t* new_events;
  char* copy;
  size_t new_capacity;

  if (*count == *capacity) {
    new_capacity = *capacity == 0 ? 8 : *capacity * 2;
    new_events = uv__realloc(*events, new_capacity * sizeof(**events));
    if (new_events == NULL)
      return UV_ENOMEM;
    *events = new_events;
    *capacity = new_capacity;
  }

  copy = uv__strdup(name);
  if (copy == NULL)
    return UV_ENOMEM;

  (*events)[*count].name = copy;
  (*events)[*count].events = event;
  (*count)++;

  return 0;
}


static void uv__hurd_fs_events_free(uv__hurd_fs_event_t* events,
                                    size_t count) {
  size_t i;

  for (i = 0; i < count; i++)
    uv__free(events[i].name);
  uv__free(events);
}


static void uv__hurd_fs_notify_stop(uv__hurd_fs_watcher_t* watcher) {
  if (watcher->notify_port == MACH_PORT_NULL)
    return;

  mach_port_destroy(mach_task_self(), watcher->notify_port);
  watcher->notify_port = MACH_PORT_NULL;
}


static void uv__hurd_fs_notify_start(uv__hurd_fs_watcher_t* watcher,
                                     const char* path) {
  mach_port_t port;
  mach_port_t dport;
  kern_return_t err;
  int fd;

  fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd == -1)
    return;

  dport = getdport(fd);
  close(fd);
  if (dport == MACH_PORT_NULL)
    return;

  err = mach_port_allocate(mach_task_self(),
                           MACH_PORT_RIGHT_RECEIVE,
                           &port);
  if (err != KERN_SUCCESS) {
    mach_port_deallocate(mach_task_self(), dport);
    return;
  }

  err = mach_port_insert_right(mach_task_self(),
                               port,
                               port,
                               MACH_MSG_TYPE_MAKE_SEND);
  if (err == KERN_SUCCESS)
    err = file_notice_changes(dport, port, MACH_MSG_TYPE_MAKE_SEND);
  mach_port_deallocate(mach_task_self(), dport);

  if (err != KERN_SUCCESS) {
    mach_port_destroy(mach_task_self(), port);
    return;
  }

  watcher->notify_port = port;
}


static int uv__hurd_fs_notify_drain(uv__hurd_fs_watcher_t* watcher) {
  uv__hurd_file_changed_msg_t msg;
  mach_msg_return_t err;
  int changed;

  if (watcher->notify_port == MACH_PORT_NULL)
    return 0;

  changed = 0;
  for (;;) {
    memset(&msg, 0, sizeof(msg));
    err = mach_msg(&msg.head,
                   MACH_RCV_MSG | MACH_RCV_TIMEOUT,
                   0,
                   sizeof(msg),
                   watcher->notify_port,
                   0,
                   MACH_PORT_NULL);
    if (err != MACH_MSG_SUCCESS)
      break;

    if (msg.head.msgh_id != UV__HURD_FILE_CHANGED_ID ||
        msg.head.msgh_size < sizeof(msg) ||
        (msg.head.msgh_bits & MACH_MSGH_BITS_COMPLEX))
      continue;

    if (msg.change != FILE_CHANGED_NULL)
      changed = 1;
  }

  return changed;
}


static void uv__hurd_fs_event_file_poll(uv_fs_event_t* handle,
                                        uv__hurd_fs_watcher_t* watcher) {
  uv__hurd_fs_snapshot_t next;
  int changed;
  int exists_changed;
  int stat_changed;
  int err;

  changed = uv__hurd_fs_notify_drain(watcher);

  err = uv__hurd_fs_snapshot_read(handle->path, 0, &next);
  if (err != 0) {
    if (changed && uv__is_active(handle) && !uv__is_closing(handle))
      handle->cb(handle, NULL, UV_CHANGE, 0);
    return;
  }

  exists_changed = watcher->snapshot.exists != next.exists;
  stat_changed = 0;
  if (!exists_changed && next.exists)
    stat_changed = uv__hurd_fs_stat_changed(
                       &watcher->snapshot.entries[0].statbuf,
                       &next.entries[0].statbuf);

  if (exists_changed) {
    uv__hurd_fs_notify_stop(watcher);
    if (next.exists)
      uv__hurd_fs_notify_start(watcher, handle->path);
  }

  uv__hurd_fs_snapshot_free(&watcher->snapshot);
  watcher->snapshot = next;

  if (!uv__is_active(handle) || uv__is_closing(handle))
    return;

  if (exists_changed) {
    handle->cb(handle, NULL, UV_RENAME, 0);
    return;
  }

  if (changed || stat_changed)
    handle->cb(handle, NULL, UV_CHANGE, 0);
}


static void uv__hurd_fs_event_dir_poll(uv_fs_event_t* handle,
                                       uv__hurd_fs_watcher_t* watcher) {
  uv__hurd_fs_snapshot_t old;
  uv__hurd_fs_snapshot_t next;
  uv__hurd_fs_event_t* events;
  size_t count;
  size_t capacity;
  size_t i;
  size_t j;
  int cmp;
  int err;

  err = uv__hurd_fs_snapshot_read(handle->path, 1, &next);
  if (err != 0)
    return;

  old = watcher->snapshot;

  if (old.exists && !next.exists) {
    watcher->snapshot = next;
    uv__hurd_fs_snapshot_free(&old);
    if (uv__is_active(handle) && !uv__is_closing(handle))
      handle->cb(handle, NULL, UV_RENAME, 0);
    return;
  }

  events = NULL;
  count = 0;
  capacity = 0;
  i = 0;
  j = 0;

  while (i < old.count && j < next.count) {
    cmp = strcmp(old.entries[i].name, next.entries[j].name);
    if (cmp < 0) {
      err = uv__hurd_fs_event_append(&events,
                                     &count,
                                     &capacity,
                                     old.entries[i].name,
                                     UV_RENAME);
      i++;
    } else if (cmp > 0) {
      err = uv__hurd_fs_event_append(&events,
                                     &count,
                                     &capacity,
                                     next.entries[j].name,
                                     UV_RENAME);
      j++;
    } else {
      err = 0;
      if (uv__hurd_fs_stat_changed(&old.entries[i].statbuf,
                                   &next.entries[j].statbuf))
        err = uv__hurd_fs_event_append(&events,
                                       &count,
                                       &capacity,
                                       next.entries[j].name,
                                       UV_CHANGE);
      i++;
      j++;
    }
    if (err != 0)
      goto fail;
  }

  while (i < old.count) {
    err = uv__hurd_fs_event_append(&events,
                                   &count,
                                   &capacity,
                                   old.entries[i].name,
                                   UV_RENAME);
    if (err != 0)
      goto fail;
    i++;
  }

  while (j < next.count) {
    err = uv__hurd_fs_event_append(&events,
                                   &count,
                                   &capacity,
                                   next.entries[j].name,
                                   UV_RENAME);
    if (err != 0)
      goto fail;
    j++;
  }

  watcher->snapshot = next;
  uv__hurd_fs_snapshot_free(&old);

  for (i = 0; i < count; i++) {
    if (!uv__is_active(handle) || uv__is_closing(handle))
      break;
    handle->cb(handle, events[i].name, events[i].events, 0);
  }

  uv__hurd_fs_events_free(events, count);
  return;

fail:
  uv__hurd_fs_snapshot_free(&next);
  uv__hurd_fs_events_free(events, count);
}


static void uv__hurd_fs_event_timer_cb(uv_timer_t* timer) {
  uv__hurd_fs_watcher_t* watcher;
  uv_fs_event_t* handle;

  watcher = container_of(timer, uv__hurd_fs_watcher_t, timer);
  handle = watcher->handle;

  if (!uv__is_active(handle) || uv__is_closing(handle))
    return;

  if (watcher->is_dir)
    uv__hurd_fs_event_dir_poll(handle, watcher);
  else
    uv__hurd_fs_event_file_poll(handle, watcher);
}


static void uv__hurd_fs_event_timer_close(uv_handle_t* handle) {
  uv__hurd_fs_watcher_t* watcher;

  watcher = container_of(handle, uv__hurd_fs_watcher_t, timer);
  uv__free(watcher);
}


int uv_fs_event_init(uv_loop_t* loop, uv_fs_event_t* handle) {
  uv__handle_init(loop, (uv_handle_t*) handle, UV_FS_EVENT);
  handle->path = NULL;
  handle->cb = NULL;
  handle->fs_watcher = NULL;
  return 0;
}


int uv_fs_event_start(uv_fs_event_t* handle,
                      uv_fs_event_cb cb,
                      const char* path,
                      unsigned int flags) {
  uv__hurd_fs_watcher_t* watcher;
  struct stat statbuf;
  int err;
  int is_dir;

  if (uv__is_active(handle) || uv__is_closing(handle))
    return UV_EINVAL;

  if (path == NULL || stat(path, &statbuf) != 0)
    return path == NULL ? UV_EINVAL : UV__ERR(errno);

  is_dir = S_ISDIR(statbuf.st_mode);

  watcher = handle->fs_watcher;
  if (watcher == NULL) {
    watcher = uv__calloc(1, sizeof(*watcher));
    if (watcher == NULL)
      return UV_ENOMEM;

    watcher->handle = handle;
    err = uv_timer_init(handle->loop, &watcher->timer);
    if (err != 0) {
      uv__free(watcher);
      return err;
    }

    watcher->timer.flags |= UV_HANDLE_INTERNAL;
    uv__handle_unref(&watcher->timer);
    handle->fs_watcher = watcher;
  }

  handle->path = uv__strdup(path);
  if (handle->path == NULL)
    return UV_ENOMEM;

  watcher->is_dir = is_dir;
  err = uv__hurd_fs_snapshot_read(handle->path,
                                  is_dir,
                                  &watcher->snapshot);
  if (err != 0) {
    uv__free(handle->path);
    handle->path = NULL;
    return err;
  }

  watcher->notify_port = MACH_PORT_NULL;
  if (!is_dir)
    uv__hurd_fs_notify_start(watcher, handle->path);

  handle->cb = cb;
  uv__handle_start(handle);
  uv_timer_start(&watcher->timer,
                 uv__hurd_fs_event_timer_cb,
                 UV__HURD_FS_EVENT_INTERVAL,
                 UV__HURD_FS_EVENT_INTERVAL);

  return 0;
}


int uv_fs_event_stop(uv_fs_event_t* handle) {
  uv__hurd_fs_watcher_t* watcher;

  if (!uv__is_active(handle))
    return 0;

  watcher = handle->fs_watcher;
  assert(watcher != NULL);

  uv_timer_stop(&watcher->timer);
  uv__hurd_fs_notify_stop(watcher);
  uv__hurd_fs_snapshot_free(&watcher->snapshot);
  uv__free(handle->path);
  handle->path = NULL;
  uv__handle_stop(handle);

  return 0;
}


void uv__fs_event_close(uv_fs_event_t* handle) {
  uv__hurd_fs_watcher_t* watcher;

  uv_fs_event_stop(handle);

  watcher = handle->fs_watcher;
  if (watcher == NULL)
    return;

  handle->fs_watcher = NULL;
  uv_close((uv_handle_t*) &watcher->timer, uv__hurd_fs_event_timer_close);
}

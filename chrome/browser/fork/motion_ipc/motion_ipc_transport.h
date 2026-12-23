// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_TRANSPORT_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_TRANSPORT_H_
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/values.h"

namespace motion_ipc {
// Two inherited pipes, never a listening endpoint. Worker queues are bounded.
class Transport {
 public:
  using Receive = base::RepeatingCallback<void(std::string)>;
  Transport(int input, int output, Receive receive, base::RepeatingClosure closed);
  ~Transport();
  bool Send(base::DictValue message);
  void RequestStop();
 private:
  void ReadLoop();
  void WriteLoop();
  void Disconnected();
  int input_;
  int output_;
  Receive receive_;
  base::RepeatingClosure closed_;
  scoped_refptr<base::SingleThreadTaskRunner> ui_;
  std::atomic<bool> stopped_{false};
  std::shared_ptr<std::atomic<int>> pending_ =
      std::make_shared<std::atomic<int>>(0);
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<std::string> writes_;
  size_t queued_bytes_ = 0;
  std::thread reader_;
  std::thread writer_;
};
inline constexpr size_t kMaxMessage = 16 * 1024 * 1024;
}  // namespace motion_ipc
#endif

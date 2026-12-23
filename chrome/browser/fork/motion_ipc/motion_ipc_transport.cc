// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_transport.h"
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <cerrno>
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/location.h"

namespace motion_ipc {
Transport::Transport(int input, int output, Receive receive,
                     base::RepeatingClosure closed)
    : input_(input), output_(output), receive_(receive), closed_(closed),
      ui_(base::SingleThreadTaskRunner::GetCurrentDefault()) {
  fcntl(input_, F_SETFL, fcntl(input_, F_GETFL) | O_NONBLOCK);
  fcntl(output_, F_SETFL, fcntl(output_, F_GETFL) | O_NONBLOCK);
  reader_ = std::thread([this] { ReadLoop(); });
  writer_ = std::thread([this] { WriteLoop(); });
}
Transport::~Transport() {
  RequestStop();
  reader_.join();
  writer_.join();
  close(input_);
  close(output_);
}
void Transport::RequestStop() {
  stopped_ = true;
  wake_.notify_all();
}
void Transport::Disconnected() {
  if (!stopped_.exchange(true)) {
    wake_.notify_all();
    ui_->PostTask(FROM_HERE, closed_);
  }
}
bool Transport::Send(base::DictValue message) {
  auto json = base::WriteJson(message);
  if (!json || json->size() > kMaxMessage || stopped_) {
    Disconnected();
    return false;
  }
  json->push_back('\n');
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (queued_bytes_ + json->size() > 2 * kMaxMessage || writes_.size() >= 64) {
      Disconnected();
      return false;
    }
    queued_bytes_ += json->size();
    writes_.push_back(std::move(*json));
  }
  wake_.notify_one();
  return true;
}
void Transport::ReadLoop() {
  std::string buffer;
  char bytes[8192];
  while (!stopped_) {
    pollfd descriptor{input_, POLLIN, 0};
    int ready = poll(&descriptor, 1, 100);
    if (ready < 0 && errno == EINTR) continue;
    if (ready < 0 || (ready && (descriptor.revents & (POLLERR | POLLNVAL)))) break;
    if (!ready) continue;
    ssize_t length = read(input_, bytes, sizeof(bytes));
    if (length < 0 && (errno == EAGAIN || errno == EINTR)) continue;
    if (length <= 0) break;
    buffer.append(bytes, static_cast<size_t>(length));
    size_t newline;
    while ((newline = buffer.find('\n')) != std::string::npos) {
      if (newline > kMaxMessage || pending_->fetch_add(1) >= 64) {
        Disconnected();
        return;
      }
      auto line = buffer.substr(0, newline);
      buffer.erase(0, newline + 1);
      // Retain only copied callbacks and shared queue accounting, never `this`.
      ui_->PostTask(FROM_HERE, base::BindOnce(
          [](Receive receive, std::shared_ptr<std::atomic<int>> pending,
             std::string line) {
            pending->fetch_sub(1);
            receive.Run(std::move(line));
          }, receive_, pending_, std::move(line)));
    }
    if (buffer.size() > kMaxMessage) break;
  }
  Disconnected();
}
void Transport::WriteLoop() {
  // Suppress SIGPIPE per-thread on Darwin without altering browser signal policy.
#if defined(__APPLE__)
  fcntl(output_, F_SETNOSIGPIPE, 1);
#endif
  while (!stopped_) {
    std::string message;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopped_ || !writes_.empty(); });
      if (stopped_) return;
      message = std::move(writes_.front());
      writes_.pop_front();
      queued_bytes_ -= message.size();
    }
    size_t offset = 0;
    while (offset < message.size() && !stopped_) {
      pollfd descriptor{output_, POLLOUT, 0};
      int ready = poll(&descriptor, 1, 100);
      if (ready < 0 && errno == EINTR) continue;
      if (!ready) continue;
      if (ready < 0 || (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL))) {
        Disconnected();
        return;
      }
      ssize_t count = write(output_, std::string_view(message).substr(offset).data(),
                            message.size() - offset);
      if (count < 0 && (errno == EAGAIN || errno == EINTR)) continue;
      if (count <= 0) { Disconnected(); return; }
      offset += static_cast<size_t>(count);
    }
  }
}
}  // namespace motion_ipc

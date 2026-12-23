// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
// Standalone fixture/pipe tests. This executable never initializes Chromium,
// opens a profile, or creates a browser process.
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <atomic>
#include <thread>
#include "base/at_exit.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/task/single_thread_task_executor.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_bootstrap_config.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_transport.h"

namespace motion_ipc {
namespace {
void CheckBootstrap(const base::FilePath& fixture) {
  std::string json;
  CHECK(base::ReadFileToString(fixture, &json));
  auto value = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  CHECK(value && value->is_dict());
  const auto* anchor = value->GetDict().FindDict("anchor");
  const auto* login = value->GetDict().FindDict("login");
  CHECK(anchor && login);
  auto a = BootstrapConfig(*anchor), l = BootstrapConfig(*login);
  CHECK(a && l);
  CHECK(a->FindDict("capability"));
  CHECK(l->FindDict("capability"));
  CHECK(!l->contains("bridgeUrl"));
  CHECK(*a->FindDict("capability") == *anchor->FindDict("capability"));
  auto invalid = anchor->Clone();
  invalid.Set("capability", "wrong-string-shape");
  CHECK(!BootstrapConfig(invalid));
  invalid = anchor->Clone();
  invalid.Remove("bridgeUrl");
  CHECK(!BootstrapConfig(invalid));
  invalid = login->Clone();
  invalid.FindDict("capability")->Set("url", "http://example.invalid:43101/muse-socks");
  CHECK(!BootstrapConfig(invalid));
  invalid = login->Clone();
  invalid.FindDict("capability")->Set("url", "http://127.0.0.1:43101/other");
  CHECK(!BootstrapConfig(invalid));
  invalid = login->Clone();
  invalid.FindDict("capability")->Set("token", "short");
  CHECK(!BootstrapConfig(invalid));
  const auto* failures = value->GetDict().FindList("bootstrapFailures");
  CHECK(failures && failures->size() == 5);
  for (const auto& failure : *failures) {
    CHECK(failure.is_dict());
    CHECK(BootstrapFailure(failure.GetDict()));
  }
  auto bad_failure = failures->front().GetDict().Clone();
  bad_failure.Set("error", "PRIVATE arbitrary error");
  CHECK(!BootstrapFailure(bad_failure));
  bad_failure = failures->front().GetDict().Clone();
  bad_failure.Set("extra", "PRIVATE arbitrary field");
  CHECK(!BootstrapFailure(bad_failure));
  bad_failure = failures->front().GetDict().Clone();
  bad_failure.Set("ready", true);
  CHECK(!BootstrapFailure(bad_failure));
}
void CheckRoundTrip() {
  int commands[2], responses[2];
  CHECK_EQ(pipe(commands), 0);
  CHECK_EQ(pipe(responses), 0);
  base::RunLoop loop;
  bool received = false, closed = false;
  std::atomic<bool> replied{false};
  Transport* current = nullptr;
  Transport transport(commands[0], responses[1],
      base::BindLambdaForTesting([&](std::string line) {
        CHECK_EQ(line, "fragmented request");
        received = true;
        CHECK(current->Send(base::DictValue().Set("id", 7)
            .Set("result", base::DictValue().Set("version", 1))));
      }), base::BindLambdaForTesting([&] { closed = true; loop.Quit(); }));
  current = &transport;
  std::thread peer([&] {
    CHECK_EQ(write(commands[1], "fragmented ", 11), 11);
    CHECK_EQ(write(commands[1], "request\n", 8), 8);
    pollfd p{responses[0], POLLIN, 0};
    if (poll(&p, 1, 2000) > 0) {
      char buffer[1024];
      ssize_t n = read(responses[0], buffer, sizeof(buffer));
      if (n > 0) {
        auto v = base::JSONReader::Read(std::string_view(buffer, n), base::JSON_PARSE_RFC);
        replied = v && v->is_dict() && v->GetDict().FindInt("id") == 7;
      }
    }
    close(commands[1]);
    close(responses[0]);
  });
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, loop.QuitClosure(), base::Seconds(3));
  loop.Run();
  peer.join();
  CHECK(received && closed && replied);
}
void CheckOversize() {
  int commands[2], responses[2];
  CHECK_EQ(pipe(commands), 0);
  CHECK_EQ(pipe(responses), 0);
  fcntl(commands[1], F_SETFL, O_NONBLOCK);
  std::atomic<bool> stop{false};
  base::RunLoop loop;
  bool closed = false;
  Transport transport(commands[0], responses[1],
      base::BindRepeating([](std::string) { CHECK(false); }),
      base::BindLambdaForTesting([&] { closed = true; loop.Quit(); }));
  std::thread peer([&] {
    std::string block(8192, 'x');
    size_t sent = 0;
    while (!stop && sent <= kMaxMessage) {
      pollfd p{commands[1], POLLOUT, 0};
      if (poll(&p, 1, 100) <= 0) continue;
      auto n = write(commands[1], block.data(), block.size());
      if (n > 0) sent += n;
    }
  });
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, loop.QuitClosure(), base::Seconds(3));
  loop.Run();
  stop = true;
  peer.join();
  close(commands[1]);
  close(responses[0]);
  CHECK(closed);
}
}  // namespace
void CheckExtensionBundle(const base::FilePath& fixture, const base::FilePath& source);
}  // namespace motion_ipc
int main(int argc, char** argv) {
  base::AtExitManager at_exit;
  base::CommandLine::Init(argc, argv);
  const auto& args = base::CommandLine::ForCurrentProcess()->GetArgs();
  CHECK_EQ(args.size(), 2u);
  base::SingleThreadTaskExecutor ui;
  motion_ipc::CheckBootstrap(base::FilePath(args[0]));
  motion_ipc::CheckExtensionBundle(base::FilePath(args[0]), base::FilePath(args[1]));
  motion_ipc::CheckRoundTrip();
  motion_ipc::CheckOversize();
  return 0;
}

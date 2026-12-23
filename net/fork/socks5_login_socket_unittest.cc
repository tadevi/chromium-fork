// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/fork/socks5_login_socket.h"

#include <stdint.h>

#include <memory>
#include <string>
#include <utility>

#include "base/containers/span.h"
#include "base/strings/utf_string_conversions.h"
#include "net/base/address_list.h"
#include "net/base/host_port_pair.h"
#include "net/base/net_errors.h"
#include "net/base/test_completion_callback.h"
#include "net/fork/socks5_logins.h"
#include "net/log/net_log.h"
#include "net/socket/socket_test_util.h"
#include "net/socket/socks5_client_socket.h"
#include "net/test/gtest_util.h"
#include "net/test/test_with_task_environment.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using net::test::IsError;
using net::test::IsOk;

namespace net::fork {
namespace {

constexpr uint8_t kGreeting[] = {0x05, 0x02, 0x00, 0x02};
constexpr uint8_t kChooseLogin[] = {0x05, 0x02};
constexpr uint8_t kChooseNoAuth[] = {0x05, 0x00};
constexpr uint8_t kRefuseAll[] = {0x05, 0xff};
constexpr uint8_t kLogin[] = {0x01, 0x04, 'u', 's', 'e', 'r',
                              0x04, 'p', 'a', 's', 's'};
constexpr uint8_t kLoginOk[] = {0x01, 0x00};
constexpr uint8_t kLoginRejected[] = {0x01, 0x01};
// CONNECT localhost:80.
constexpr uint8_t kConnect[] = {0x05, 0x01, 0x00, 0x03, 0x09, 'l', 'o', 'c',
                                'a',  'l',  'h',  'o',  's',  't', 0x00, 0x50};

class Socks5LoginSocketTest : public testing::TestWithParam<IoMode>,
                              public WithTaskEnvironment {
 protected:
  // Returns SOCKS5ClientSocket over a Socks5LoginSocket over a mock TCP
  // socket that is already connected.
  std::unique_ptr<StreamSocket> Build(base::span<const MockRead> reads,
                                      base::span<const MockWrite> writes) {
    data_ = std::make_unique<StaticSocketDataProvider>(reads, writes);
    auto tcp = std::make_unique<MockTCPClientSocket>(
        AddressList::CreateFromIPAddress(IPAddress::IPv4Localhost(), 1080),
        NetLog::Get(), data_.get());
    TestCompletionCallback callback;
    EXPECT_THAT(callback.GetResult(tcp->Connect(callback.callback())), IsOk());
    return std::make_unique<SOCKS5ClientSocket>(
        std::make_unique<Socks5LoginSocket>(std::move(tcp), "user", "pass",
                                            TRAFFIC_ANNOTATION_FOR_TESTS),
        HostPortPair("localhost", 80), TRAFFIC_ANNOTATION_FOR_TESTS);
  }

  int Connect(StreamSocket& socket) {
    TestCompletionCallback callback;
    return callback.GetResult(socket.Connect(callback.callback()));
  }

  IoMode mode() const { return GetParam(); }

  std::unique_ptr<StaticSocketDataProvider> data_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         Socks5LoginSocketTest,
                         testing::Values(ASYNC, SYNCHRONOUS));

TEST_P(Socks5LoginSocketTest, LogsIn) {
  const MockWrite writes[] = {MockWrite(mode(), base::span(kGreeting)),
                              MockWrite(mode(), base::span(kLogin)),
                              MockWrite(mode(), base::span(kConnect))};
  const MockRead reads[] = {MockRead(mode(), base::span(kChooseLogin)),
                            MockRead(mode(), base::span(kLoginOk)),
                            MockRead(mode(), kSOCKS5OkResponse)};
  auto socket = Build(reads, writes);
  EXPECT_THAT(Connect(*socket), IsOk());
  EXPECT_TRUE(socket->IsConnected());
  EXPECT_TRUE(data_->AllReadDataConsumed());
  EXPECT_TRUE(data_->AllWriteDataConsumed());
}

TEST_P(Socks5LoginSocketTest, ReadsRepliesInPieces) {
  const MockWrite writes[] = {MockWrite(mode(), base::span(kGreeting)),
                              MockWrite(mode(), base::span(kLogin)),
                              MockWrite(mode(), base::span(kConnect))};
  const MockRead reads[] = {
      MockRead(mode(), base::span(kChooseLogin).first(1u)),
      MockRead(mode(), base::span(kChooseLogin).last(1u)),
      MockRead(mode(), base::span(kLoginOk).first(1u)),
      MockRead(mode(), base::span(kLoginOk).last(1u)),
      MockRead(mode(), kSOCKS5OkResponse)};
  auto socket = Build(reads, writes);
  EXPECT_THAT(Connect(*socket), IsOk());
}

TEST_P(Socks5LoginSocketTest, ProxyNeedsNoLogin) {
  const MockWrite writes[] = {MockWrite(mode(), base::span(kGreeting)),
                              MockWrite(mode(), base::span(kConnect))};
  const MockRead reads[] = {MockRead(mode(), base::span(kChooseNoAuth)),
                            MockRead(mode(), kSOCKS5OkResponse)};
  auto socket = Build(reads, writes);
  EXPECT_THAT(Connect(*socket), IsOk());
}

TEST_P(Socks5LoginSocketTest, RejectedLoginDoesNotFallBack) {
  const MockWrite writes[] = {MockWrite(mode(), base::span(kGreeting)),
                              MockWrite(mode(), base::span(kLogin))};
  const MockRead reads[] = {MockRead(mode(), base::span(kChooseLogin)),
                            MockRead(mode(), base::span(kLoginRejected))};
  auto socket = Build(reads, writes);
  EXPECT_THAT(Connect(*socket), IsError(ERR_INVALID_AUTH_CREDENTIALS));
  EXPECT_FALSE(socket->IsConnected());
}

TEST_P(Socks5LoginSocketTest, ProxyRefusesBothMethods) {
  const MockWrite writes[] = {MockWrite(mode(), base::span(kGreeting))};
  const MockRead reads[] = {MockRead(mode(), base::span(kRefuseAll))};
  auto socket = Build(reads, writes);
  EXPECT_THAT(Connect(*socket), IsError(ERR_SOCKS_CONNECTION_FAILED));
}

TEST_P(Socks5LoginSocketTest, ProxyClosesDuringLogin) {
  const MockWrite writes[] = {MockWrite(mode(), base::span(kGreeting)),
                              MockWrite(mode(), base::span(kLogin))};
  const MockRead reads[] = {MockRead(mode(), base::span(kChooseLogin)),
                            MockRead(mode(), OK)};
  auto socket = Build(reads, writes);
  EXPECT_THAT(Connect(*socket), IsError(ERR_SOCKS_CONNECTION_FAILED));
}

TEST(Socks5LoginsTest, FindsNormalizedProxies) {
  auto logins = base::MakeRefCounted<Socks5Logins>();
  logins->Set({
      {"proxy.example:1080", AuthCredentials(u"a", u"b")},
      {"[::1]:1081", AuthCredentials(u"c", u"d")},
      {"no-port", AuthCredentials(u"e", u"f")},
      {"empty.example:1082", AuthCredentials(u"", u"f")},
      {"long.example:1083",
       AuthCredentials(std::u16string(256, u'x'), u"f")},
  });
  const AuthCredentials* login =
      logins->Find(HostPortPair("proxy.example", 1080));
  ASSERT_TRUE(login);
  EXPECT_EQ(login->username(), u"a");
  ASSERT_TRUE(logins->Find(HostPortPair("::1", 1081)));
  EXPECT_FALSE(logins->Find(HostPortPair("proxy.example", 1081)));
  EXPECT_FALSE(logins->Find(HostPortPair("empty.example", 1082)));
  EXPECT_FALSE(logins->Find(HostPortPair("long.example", 1083)));

  logins->Set({});
  EXPECT_FALSE(logins->Find(HostPortPair("proxy.example", 1080)));
}

}  // namespace
}  // namespace net::fork

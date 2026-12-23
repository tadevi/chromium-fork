// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_FORK_SOCKS5_LOGIN_SOCKET_H_
#define NET_FORK_SOCKS5_LOGIN_SOCKET_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "net/base/completion_once_callback.h"
#include "net/base/completion_repeating_callback.h"
#include "net/base/net_export.h"
#include "net/socket/stream_socket.h"
#include "net/traffic_annotation/network_traffic_annotation.h"

namespace net {

class DrainableIOBuffer;
class GrowableIOBuffer;
class SOCKSSocketParams;
struct CommonConnectJobParams;

namespace fork {

// Returns `transport` wrapped in a Socks5LoginSocket when the SOCKS5 proxy in
// `params` has a login in `common`, or `transport` itself otherwise.
NET_EXPORT_PRIVATE std::unique_ptr<StreamSocket> WithSocks5Login(
    std::unique_ptr<StreamSocket> transport,
    SOCKSSocketParams& params,
    const CommonConnectJobParams& common);

// Sits between SOCKS5ClientSocket and its transport and adds the RFC 1929
// username/password step to the SOCKS5 greeting, so the upstream client needs
// no change:
//
// - SOCKS5ClientSocket writes its greeting, which offers only "no
//   authentication". This socket keeps it and reports it written.
// - When SOCKS5ClientSocket reads the greeting reply, this socket sends a
//   greeting that offers "no authentication" and "username/password". If the
//   proxy picks username/password, it sends the login and reads the status.
//   SOCKS5ClientSocket then reads "no authentication chosen" and goes on with
//   its CONNECT request as usual.
// - A proxy that picks another method gets its reply passed through, so
//   SOCKS5ClientSocket rejects it as before.
// - After that every call goes straight to the transport.
//
// A rejected login fails with ERR_INVALID_AUTH_CREDENTIALS, which does not move
// on to the next proxy, like a rejected HTTP proxy login. A proxy that cannot
// be reached or does not speak SOCKS5 fails as before and does.
class NET_EXPORT_PRIVATE Socks5LoginSocket : public StreamSocket {
 public:
  Socks5LoginSocket(std::unique_ptr<StreamSocket> transport,
                    const std::string& username,
                    const std::string& password,
                    const NetworkTrafficAnnotationTag& traffic_annotation);
  Socks5LoginSocket(const Socks5LoginSocket&) = delete;
  Socks5LoginSocket& operator=(const Socks5LoginSocket&) = delete;
  ~Socks5LoginSocket() override;

  // Socket:
  int Read(IOBuffer* buf,
           int buf_len,
           CompletionOnceCallback callback) override;
  int Write(IOBuffer* buf,
            int buf_len,
            CompletionOnceCallback callback,
            const NetworkTrafficAnnotationTag& traffic_annotation) override;
  int SetReceiveBufferSize(int32_t size) override;
  int SetSendBufferSize(int32_t size) override;

  // StreamSocket:
  int Connect(CompletionOnceCallback callback) override;
  void Disconnect() override;
  bool IsConnected() const override;
  bool IsConnectedAndIdle() const override;
  int GetPeerAddress(IPEndPoint* address) const override;
  int GetLocalAddress(IPEndPoint* address) const override;
  const NetLogWithSource& NetLog() const override;
  bool WasEverUsed() const override;
  NextProto GetNegotiatedProtocol() const override;
  bool GetSSLInfo(SSLInfo* ssl_info) override;
  int64_t GetTotalReceivedBytes() const override;
  void ApplySocketTag(const SocketTag& tag) override;

 private:
  enum class State {
    // Waiting for SOCKS5ClientSocket's greeting.
    kGreeting,
    // Greeting kept; the login runs on the next Read().
    kLogin,
    // Handing `reply_` to SOCKS5ClientSocket.
    kReply,
    // Done, or the greeting was not the expected one.
    kPassThrough,
    // The login failed with `error_`.
    kFailed,
  };

  enum class Step {
    kWriteMethods,
    kWriteMethodsComplete,
    kReadMethod,
    kReadMethodComplete,
    kWriteLogin,
    kWriteLoginComplete,
    kReadStatus,
    kReadStatusComplete,
    kDone,
  };

  int DoLoop(int result);
  int DoWrite();
  int DoWriteComplete(int result);
  int DoRead();
  int DoReadComplete(int result);
  int DoReadMethodComplete();
  int DoReadStatusComplete();
  void OnIOComplete(int result);
  // Ends the login with `result` and, on success, copies the reply.
  int FinishLogin(int result, IOBuffer* buf, int buf_len);
  int CopyReply(IOBuffer* buf, int buf_len);

  std::unique_ptr<StreamSocket> transport_;
  const std::string username_;
  const std::string password_;
  const NetworkTrafficAnnotationTag traffic_annotation_;
  CompletionRepeatingCallback io_callback_;

  State state_ = State::kGreeting;
  Step step_ = Step::kWriteMethods;
  int error_ = OK;
  scoped_refptr<DrainableIOBuffer> write_buf_;
  scoped_refptr<GrowableIOBuffer> read_buf_;
  // The greeting reply SOCKS5ClientSocket reads, and how much it has read.
  std::vector<uint8_t> reply_;
  size_t reply_offset_ = 0;

  // SOCKS5ClientSocket's pending greeting read.
  scoped_refptr<IOBuffer> user_buf_;
  int user_buf_len_ = 0;
  CompletionOnceCallback user_callback_;
};

}  // namespace fork
}  // namespace net

#endif  // NET_FORK_SOCKS5_LOGIN_SOCKET_H_

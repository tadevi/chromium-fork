// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/fork/socks5_login_socket.h"

#include <algorithm>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/overloaded.h"
#include "base/strings/utf_string_conversions.h"
#include "net/base/host_port_pair.h"
#include "net/base/io_buffer.h"
#include "net/base/net_errors.h"
#include "net/fork/socks5_logins.h"
#include "net/socket/connect_job.h"
#include "net/socket/socks_connect_job.h"
#include "net/socket/transport_connect_job.h"
#include "url/scheme_host_port.h"

namespace net::fork {
namespace {

constexpr uint8_t kSocks5Version = 0x05;
constexpr uint8_t kNoAuthMethod = 0x00;
constexpr uint8_t kLoginMethod = 0x02;
constexpr uint8_t kLoginVersion = 0x01;
constexpr uint8_t kLoginSucceeded = 0x00;
// Both replies are two bytes: version and method, or version and status.
constexpr int kReplySize = 2;

// The greeting SOCKS5ClientSocket sends: version 5, one method, no
// authentication.
constexpr uint8_t kNoAuthGreeting[] = {kSocks5Version, 0x01, kNoAuthMethod};

scoped_refptr<DrainableIOBuffer> MakeWriteBuffer(std::vector<uint8_t> bytes) {
  const size_t size = bytes.size();
  return base::MakeRefCounted<DrainableIOBuffer>(
      base::MakeRefCounted<VectorIOBuffer>(std::move(bytes)), size);
}

scoped_refptr<GrowableIOBuffer> MakeReadBuffer() {
  auto buffer = base::MakeRefCounted<GrowableIOBuffer>();
  buffer->SetCapacity(kReplySize);
  return buffer;
}

}  // namespace

std::unique_ptr<StreamSocket> WithSocks5Login(
    std::unique_ptr<StreamSocket> transport,
    SOCKSSocketParams& params,
    const CommonConnectJobParams& common) {
  if (!common.fork_socks5_logins || !params.is_socks_v5()) {
    return transport;
  }
  // The transport goes to the proxy itself.
  const HostPortPair proxy = std::visit(
      base::Overloaded{
          [](const url::SchemeHostPort& endpoint) {
            return HostPortPair::FromSchemeHostPort(endpoint);
          },
          [](const HostPortPair& endpoint) { return endpoint; },
      },
      params.transport_params()->destination());
  const AuthCredentials* login = common.fork_socks5_logins->Find(proxy);
  if (!login) {
    return transport;
  }
  return std::make_unique<Socks5LoginSocket>(
      std::move(transport), base::UTF16ToUTF8(login->username()),
      base::UTF16ToUTF8(login->password()), params.traffic_annotation());
}

Socks5LoginSocket::Socks5LoginSocket(
    std::unique_ptr<StreamSocket> transport,
    const std::string& username,
    const std::string& password,
    const NetworkTrafficAnnotationTag& traffic_annotation)
    : transport_(std::move(transport)),
      username_(username),
      password_(password),
      traffic_annotation_(traffic_annotation),
      io_callback_(base::BindRepeating(&Socks5LoginSocket::OnIOComplete,
                                       base::Unretained(this))) {
  // Socks5Logins only keeps logins that RFC 1929 can send.
  CHECK(!username_.empty() && username_.size() <= 255);
  CHECK(!password_.empty() && password_.size() <= 255);
}

Socks5LoginSocket::~Socks5LoginSocket() = default;

int Socks5LoginSocket::Read(IOBuffer* buf,
                            int buf_len,
                            CompletionOnceCallback callback) {
  switch (state_) {
    case State::kGreeting:
      // Not the SOCKS5ClientSocket handshake; stay out of the way.
      state_ = State::kPassThrough;
      [[fallthrough]];
    case State::kPassThrough:
      return transport_->Read(buf, buf_len, std::move(callback));
    case State::kFailed:
      return error_;
    case State::kReply:
      return CopyReply(buf, buf_len);
    case State::kLogin:
      break;
  }

  CHECK(user_callback_.is_null());
  const int rv = DoLoop(OK);
  if (rv == ERR_IO_PENDING) {
    user_buf_ = buf;
    user_buf_len_ = buf_len;
    user_callback_ = std::move(callback);
    return rv;
  }
  return FinishLogin(rv, buf, buf_len);
}

int Socks5LoginSocket::Write(
    IOBuffer* buf,
    int buf_len,
    CompletionOnceCallback callback,
    const NetworkTrafficAnnotationTag& traffic_annotation) {
  switch (state_) {
    case State::kGreeting:
      if (buf_len == static_cast<int>(std::size(kNoAuthGreeting)) &&
          std::ranges::equal(buf->first(std::size(kNoAuthGreeting)),
                             kNoAuthGreeting)) {
        // Keep it; the login sends a greeting of its own on the next Read().
        state_ = State::kLogin;
        return buf_len;
      }
      state_ = State::kPassThrough;
      break;
    case State::kFailed:
      return error_;
    case State::kLogin:
      // SOCKS5ClientSocket reads the greeting reply before it writes again.
      NOTREACHED();
    case State::kReply:
    case State::kPassThrough:
      break;
  }
  return transport_->Write(buf, buf_len, std::move(callback),
                           traffic_annotation);
}

int Socks5LoginSocket::SetReceiveBufferSize(int32_t size) {
  return transport_->SetReceiveBufferSize(size);
}

int Socks5LoginSocket::SetSendBufferSize(int32_t size) {
  return transport_->SetSendBufferSize(size);
}

int Socks5LoginSocket::Connect(CompletionOnceCallback callback) {
  return transport_->Connect(std::move(callback));
}

void Socks5LoginSocket::Disconnect() {
  transport_->Disconnect();
  if (state_ != State::kPassThrough) {
    state_ = State::kFailed;
    error_ = ERR_SOCKET_NOT_CONNECTED;
  }
  user_buf_.reset();
  user_callback_.Reset();
}

bool Socks5LoginSocket::IsConnected() const {
  return state_ != State::kFailed && transport_->IsConnected();
}

bool Socks5LoginSocket::IsConnectedAndIdle() const {
  return state_ != State::kFailed && transport_->IsConnectedAndIdle();
}

int Socks5LoginSocket::GetPeerAddress(IPEndPoint* address) const {
  return transport_->GetPeerAddress(address);
}

int Socks5LoginSocket::GetLocalAddress(IPEndPoint* address) const {
  return transport_->GetLocalAddress(address);
}

const NetLogWithSource& Socks5LoginSocket::NetLog() const {
  return transport_->NetLog();
}

bool Socks5LoginSocket::WasEverUsed() const {
  return transport_->WasEverUsed();
}

NextProto Socks5LoginSocket::GetNegotiatedProtocol() const {
  return transport_->GetNegotiatedProtocol();
}

bool Socks5LoginSocket::GetSSLInfo(SSLInfo* ssl_info) {
  return transport_->GetSSLInfo(ssl_info);
}

int64_t Socks5LoginSocket::GetTotalReceivedBytes() const {
  return transport_->GetTotalReceivedBytes();
}

void Socks5LoginSocket::ApplySocketTag(const SocketTag& tag) {
  transport_->ApplySocketTag(tag);
}

int Socks5LoginSocket::DoLoop(int result) {
  int rv = result;
  do {
    switch (step_) {
      case Step::kWriteMethods:
        if (!write_buf_) {
          write_buf_ = MakeWriteBuffer(
              {kSocks5Version, 0x02, kNoAuthMethod, kLoginMethod});
        }
        step_ = Step::kWriteMethodsComplete;
        rv = DoWrite();
        break;
      case Step::kWriteMethodsComplete:
        rv = DoWriteComplete(rv);
        if (rv == OK) {
          step_ = write_buf_ ? Step::kWriteMethods : Step::kReadMethod;
        }
        break;
      case Step::kReadMethod:
        step_ = Step::kReadMethodComplete;
        rv = DoRead();
        break;
      case Step::kReadMethodComplete:
        rv = DoReadComplete(rv);
        if (rv == OK) {
          if (read_buf_->RemainingCapacity() > 0) {
            step_ = Step::kReadMethod;
          } else {
            rv = DoReadMethodComplete();
          }
        }
        break;
      case Step::kWriteLogin:
        if (!write_buf_) {
          std::vector<uint8_t> login = {kLoginVersion,
                                        static_cast<uint8_t>(username_.size())};
          const auto username = base::as_byte_span(username_);
          login.insert(login.end(), username.begin(), username.end());
          login.push_back(static_cast<uint8_t>(password_.size()));
          const auto password = base::as_byte_span(password_);
          login.insert(login.end(), password.begin(), password.end());
          write_buf_ = MakeWriteBuffer(std::move(login));
        }
        step_ = Step::kWriteLoginComplete;
        rv = DoWrite();
        break;
      case Step::kWriteLoginComplete:
        rv = DoWriteComplete(rv);
        if (rv == OK) {
          step_ = write_buf_ ? Step::kWriteLogin : Step::kReadStatus;
        }
        break;
      case Step::kReadStatus:
        step_ = Step::kReadStatusComplete;
        rv = DoRead();
        break;
      case Step::kReadStatusComplete:
        rv = DoReadComplete(rv);
        if (rv == OK) {
          if (read_buf_->RemainingCapacity() > 0) {
            step_ = Step::kReadStatus;
          } else {
            rv = DoReadStatusComplete();
          }
        }
        break;
      case Step::kDone:
        NOTREACHED();
    }
  } while (rv >= 0 && step_ != Step::kDone);
  return rv;
}

int Socks5LoginSocket::DoWrite() {
  return transport_->Write(write_buf_.get(), write_buf_->BytesRemaining(),
                           io_callback_, traffic_annotation_);
}

int Socks5LoginSocket::DoWriteComplete(int result) {
  if (result < 0) {
    return result;
  }
  write_buf_->DidConsume(result);
  if (write_buf_->BytesRemaining() == 0) {
    write_buf_.reset();
  }
  return OK;
}

int Socks5LoginSocket::DoRead() {
  if (!read_buf_) {
    read_buf_ = MakeReadBuffer();
  }
  return transport_->Read(read_buf_.get(), read_buf_->RemainingCapacity(),
                          io_callback_);
}

int Socks5LoginSocket::DoReadComplete(int result) {
  if (result < 0) {
    return result;
  }
  if (result == 0) {
    // The proxy closed the connection mid-greeting.
    return ERR_SOCKS_CONNECTION_FAILED;
  }
  read_buf_->set_offset(read_buf_->offset() + result);
  return OK;
}

int Socks5LoginSocket::DoReadMethodComplete() {
  const base::span<const uint8_t> reply = read_buf_->span_before_offset();
  if (reply[0] == kSocks5Version && reply[1] == kLoginMethod) {
    read_buf_.reset();
    step_ = Step::kWriteLogin;
    return OK;
  }
  // "No authentication", or a reply SOCKS5ClientSocket rejects itself.
  reply_.assign(reply.begin(), reply.end());
  read_buf_.reset();
  step_ = Step::kDone;
  return OK;
}

int Socks5LoginSocket::DoReadStatusComplete() {
  // RFC 1929 says the status reply starts with version 1; some proxies send 5,
  // so only the status byte is checked.
  const bool succeeded = read_buf_->span_before_offset()[1] == kLoginSucceeded;
  read_buf_.reset();
  if (!succeeded) {
    return ERR_INVALID_AUTH_CREDENTIALS;
  }
  reply_ = {kSocks5Version, kNoAuthMethod};
  step_ = Step::kDone;
  return OK;
}

void Socks5LoginSocket::OnIOComplete(int result) {
  CHECK(!user_callback_.is_null());
  const int rv = DoLoop(result);
  if (rv == ERR_IO_PENDING) {
    return;
  }
  scoped_refptr<IOBuffer> buf = std::move(user_buf_);
  const int finished = FinishLogin(rv, buf.get(), user_buf_len_);
  std::move(user_callback_).Run(finished);
}

int Socks5LoginSocket::FinishLogin(int result, IOBuffer* buf, int buf_len) {
  CHECK_NE(result, ERR_IO_PENDING);
  if (result < 0) {
    state_ = State::kFailed;
    error_ = result;
    return result;
  }
  state_ = State::kReply;
  return CopyReply(buf, buf_len);
}

int Socks5LoginSocket::CopyReply(IOBuffer* buf, int buf_len) {
  CHECK_GT(buf_len, 0);
  const size_t size =
      std::min(static_cast<size_t>(buf_len), reply_.size() - reply_offset_);
  buf->first(size).copy_from(base::span(reply_).subspan(reply_offset_, size));
  reply_offset_ += size;
  if (reply_offset_ == reply_.size()) {
    reply_.clear();
    reply_offset_ = 0;
    state_ = State::kPassThrough;
  }
  return static_cast<int>(size);
}

}  // namespace net::fork

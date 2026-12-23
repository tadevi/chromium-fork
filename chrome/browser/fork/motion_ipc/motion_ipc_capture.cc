// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_capture.h"
#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_service.h"
#include "content/public/browser/render_widget_host_view.h"
#include "media/base/video_frame.h"
#include "media/capture/mojom/video_capture_buffer.mojom.h"
#include "media/capture/mojom/video_capture_types.mojom.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "ui/gfx/codec/jpeg_codec.h"

namespace motion_ipc {
namespace {
std::optional<std::vector<uint8_t>> Encode(
    media::mojom::VideoBufferHandlePtr data,
    media::mojom::VideoFrameInfoPtr info, gfx::Rect rect, int quality) {
  if (!data->is_read_only_shmem_region() ||
      info->pixel_format != media::PIXEL_FORMAT_ARGB ||
      info->coded_size.width() < 1 || info->coded_size.height() < 1 ||
      info->coded_size.width() > 4096 || info->coded_size.height() > 4096 ||
      info->coded_size.GetArea() > 4096 * 2160 || rect.IsEmpty() ||
      !gfx::Rect(info->coded_size).Contains(rect)) return std::nullopt;
  auto mapping = data->get_read_only_shmem_region().Map();
  size_t stride = media::VideoFrame::RowBytes(0, info->pixel_format,
                                             info->coded_size.width());
  if (!mapping.IsValid() || mapping.size() < stride * info->coded_size.height())
    return std::nullopt;
  base::span<const uint8_t> memory(mapping);
  const auto* pixels = memory.subspan(rect.y() * stride + rect.x() * 4).data();
  SkPixmap pixmap(SkImageInfo::Make(rect.width(), rect.height(),
      kBGRA_8888_SkColorType, kOpaque_SkAlphaType), pixels, stride);
  return gfx::JPEGCodec::Encode(pixmap, quality);
}
}
Capture::Capture(content::WebContents* contents, std::string handle,
    std::string subscription, int fps, int width, int height, int quality,
    base::RepeatingCallback<void(base::DictValue)> send)
    : contents_(contents->GetWeakPtr()), handle_(std::move(handle)),
      subscription_(std::move(subscription)), fps_(fps), width_(width),
      height_(height), quality_(quality), send_(std::move(send)) {}
Capture::~Capture() {
  weak_.InvalidateWeakPtrs();
  if (capturer_) capturer_->StopAndResetConsumer();
}
bool Capture::Start() {
  // What DevTools screencast does: a counted capturer keeps the page rendering
  // and its view shown. An empty size leaves the tab's viewport alone.
  if (contents_ && !keep_painting_) {
    keep_painting_ = contents_->IncrementCapturerCount(gfx::Size(),
        /*stay_hidden=*/false, /*stay_awake=*/true, /*is_activity=*/false);
  }
  auto* view = contents_ ? contents_->GetRenderWidgetHostView() : nullptr;
  if (!view) return false;
  capturer_ = view->CreateVideoCapturer();
  if (!capturer_) return false;
  capturer_->SetFormat(media::PIXEL_FORMAT_ARGB);
  capturer_->SetMinCapturePeriod(base::Seconds(1.0 / fps_));
  capturer_->SetResolutionConstraints(gfx::Size(1, 1), gfx::Size(width_, height_), true);
  capturer_->Start(this, viz::mojom::BufferFormatPreference::kDefault);
  return true;
}
bool Capture::Matches(const std::string& subscription) const {
  return subscription == subscription_;
}
void Capture::Rebind() {
  weak_.InvalidateWeakPtrs();
  if (capturer_) capturer_->StopAndResetConsumer();
  capturer_.reset();
  outstanding_ = encoding_ = false;
  if (!Start()) Fail("capture-rebind-failed");
}
bool Capture::Ack(const std::string& subscription, int sequence) {
  if (subscription != subscription_ || sequence != sequence_ || !outstanding_ || encoding_)
    return false;
  outstanding_ = false;
  if (capturer_) capturer_->RequestRefreshFrame();
  return true;
}
void Capture::OnFrameCaptured(media::mojom::VideoBufferHandlePtr data,
    media::mojom::VideoFrameInfoPtr info, const gfx::Rect& rect,
    mojo::PendingRemote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks> callbacks) {
  if (outstanding_) {
    mojo::Remote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks> release(std::move(callbacks));
    release->Done();
    return;
  }
  outstanding_ = encoding_ = true;
  // Mapping/encoding is off the UI thread; one in flight buffer per subscription.
  base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&Encode, std::move(data), std::move(info), rect, quality_),
      base::BindOnce([](base::WeakPtr<Capture> self, int width, int height,
          mojo::PendingRemote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks> cb,
          std::optional<std::vector<uint8_t>> jpeg) {
        mojo::Remote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks> release(std::move(cb));
        release->Done();
        if (self) self->Encoded(width, height, std::move(jpeg));
      }, weak_.GetWeakPtr(), rect.width(), rect.height(), std::move(callbacks)));
}
void Capture::Encoded(int width, int height, std::optional<std::vector<uint8_t>> jpeg) {
  encoding_ = false;
  if (!jpeg || jpeg->size() > 1536 * 1024 || !contents_) {
    Fail("capture-encode-failed"); return;
  }
  auto* view = contents_->GetRenderWidgetHostView();
  if (!view) { Fail("capture-view-unavailable"); return; }
  auto size = view->GetViewBounds().size();
  ++sequence_;
  send_.Run(base::DictValue().Set("handle", handle_)
      .Set("subscriptionId", subscription_).Set("sequence", sequence_)
      .Set("width", size.width()).Set("height", size.height())
      .Set("encodedWidth", width).Set("encodedHeight", height)
      .Set("mimeType", "image/jpeg").Set("data", base::Base64Encode(*jpeg)));
}
void Capture::OnStopped() { Fail("capture-stopped"); }
void Capture::Fail(std::string error) {
  weak_.InvalidateWeakPtrs();
  if (capturer_) capturer_->StopAndResetConsumer();
  send_.Run(base::DictValue().Set("handle", handle_)
      .Set("subscriptionId", subscription_).Set("error", error));
}
void Service::PreviewCommand(int id, const std::string& method, const base::DictValue& p) {
  auto* tab = FindTab(p);
  const auto* subscription = p.FindString("subscriptionId");
  if (!tab || !subscription || subscription->empty() || subscription->size() > 128) {
    Error(id, "Invalid tab or subscription", "not-found"); return;
  }
  if (method == "preview.subscribe") {
    int fps = p.FindInt("fps").value_or(0);
    int width = p.FindInt("width").value_or(0), height = p.FindInt("height").value_or(0);
    int quality = p.FindInt("quality").value_or(70);
    if (fps < 1 || fps > 30 || width < 1 || height < 1 || width > 4096 ||
        height > 4096 || width * height > 4096 * 2160 || quality < 1 || quality > 95) {
      Error(id, "Invalid preview limits"); return;
    }
    size_t count = 0;
    for (const auto& [handle, other] : tabs_) if (other->capture) ++count;
    if (!tab->capture && count >= 16) { Error(id, "Capture limit reached", "resource-limit"); return; }
    if (subscriptions_.size() >= 65536 || !subscriptions_.insert(*subscription).second) {
      Error(id, "Subscription ID must be unique for this browser lifetime"); return;
    }
    tab->capture.reset();
    tab->capture = std::make_unique<Capture>(tab->web_contents(), tab->handle,
        *subscription, fps, width, height, quality,
        base::BindRepeating([](base::WeakPtr<Service> self, base::DictValue frame) {
          if (!self) return;
          std::string event = frame.contains("error") ? "preview.error" : "preview.frame";
          self->Event(event, std::move(frame));
        }, weak_.GetWeakPtr()));
    if (!tab->capture->Start()) {
      tab->capture.reset(); Error(id, "No capturable render view"); return;
    }
    Reply(id);
  } else if (method == "preview.ack") {
    auto sequence = p.FindInt("sequence");
    if (!tab->capture || !sequence || !tab->capture->Ack(*subscription, *sequence)) {
      Error(id, "Stale preview acknowledgement"); return;
    }
    Reply(id);
  } else if (method == "preview.unsubscribe") {
    if (tab->capture && !tab->capture->Matches(*subscription)) {
      Error(id, "Stale preview subscription"); return;
    }
    tab->capture.reset(); Reply(id);
  } else Error(id, "Unsupported preview method", "unsupported");
}
}  // namespace motion_ipc

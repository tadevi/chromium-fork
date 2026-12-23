// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_CAPTURE_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_CAPTURE_H_
#include <memory>
#include <string>
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "components/viz/host/client_frame_sink_video_capturer.h"
#include "content/public/browser/web_contents.h"
#include "services/viz/privileged/mojom/compositing/frame_sink_video_capture.mojom.h"
namespace motion_ipc {
class Capture : public viz::mojom::FrameSinkVideoConsumer {
 public:
  Capture(content::WebContents* contents, std::string handle,
          std::string subscription, int fps, int width, int height, int quality,
          base::RepeatingCallback<void(base::DictValue)> send);
  ~Capture() override;
  bool Start();
  void Rebind();
  bool Matches(const std::string& subscription) const;

  bool Ack(const std::string& subscription, int sequence);
 private:
  void OnFrameCaptured(media::mojom::VideoBufferHandlePtr data,
      media::mojom::VideoFrameInfoPtr info, const gfx::Rect& content_rect,
      mojo::PendingRemote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks>
          callbacks) override;
  void OnNewCaptureVersion(const media::CaptureVersion&) override {}
  void OnFrameWithEmptyRegionCapture() override {}
  void OnStopped() override;
  void Fail(std::string error);
  void Encoded(int width, int height, std::optional<std::vector<uint8_t>> jpeg);
  void OnLog(const std::string&) override {}
  base::WeakPtr<content::WebContents> contents_;
  std::string handle_;
  std::string subscription_;
  int fps_, width_, height_, quality_;
  int sequence_ = 0;
  bool outstanding_ = false;
  bool encoding_ = false;
  base::RepeatingCallback<void(base::DictValue)> send_;
  std::unique_ptr<viz::ClientFrameSinkVideoCapturer> capturer_;
  // Held while subscribed: without it a window-less tab's view is not painted.
  base::ScopedClosureRunner keep_painting_;
  base::WeakPtrFactory<Capture> weak_{this};
};
}  // namespace motion_ipc
#endif

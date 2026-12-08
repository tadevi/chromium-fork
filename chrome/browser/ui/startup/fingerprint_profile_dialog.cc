// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/startup/fingerprint_profile_dialog.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace profile_workspace_spike {
namespace {

struct NoiseRow {
  const char16_t* label;
  const char* feature;
};

constexpr std::array<NoiseRow, 5> kNoiseRows = {{
    {u"Canvas", "canvas"},
    {u"WebGL image", "webgl-image"},
    {u"AudioContext", "audio"},
    {u"ClientRects", "rects"},
    {u"SpeechVoices", "voices"},
}};
constexpr std::array<int, 6> kCores = {0, 4, 6, 8, 10, 12};
constexpr std::array<int, 5> kMemory = {0, 4, 8, 16, 32};

std::unique_ptr<views::View> Column() {
  auto view = std::make_unique<views::View>();
  view->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(12), 8));
  return view;
}

template <typename T>
T* AddRow(views::View* parent,
          const std::u16string& title,
          std::unique_ptr<T> control) {
  auto* row = parent->AddChildView(std::make_unique<views::View>());
  auto* layout = row->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 12));
  auto* label = row->AddChildView(std::make_unique<views::Label>(title));
  label->SetPreferredSize(
      gfx::Size(130, label->GetPreferredSize().height()));
  label->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
  control->GetViewAccessibility().SetName(title);
  auto* result = row->AddChildView(std::move(control));
  layout->SetFlexForView(result, 1);
  return result;
}

views::Combobox* AddChoice(views::View* parent,
                           const std::u16string& title,
                           const std::vector<std::u16string>& choices,
                           size_t selected) {
  std::vector<ui::SimpleComboboxModel::Item> items;
  for (const auto& choice : choices) {
    items.emplace_back(choice);
  }
  auto box = std::make_unique<views::Combobox>(
      std::make_unique<ui::SimpleComboboxModel>(std::move(items)));
  box->SetSelectedIndex(selected);
  return AddRow(parent, title, std::move(box));
}

views::Textfield* AddText(views::View* parent,
                          const std::u16string& title,
                          const std::u16string& text) {
  auto field = std::make_unique<views::Textfield>();
  field->SetText(text);
  return AddRow(parent, title, std::move(field));
}

views::Combobox* AddNumberChoice(views::View* parent,
                                 const std::u16string& title,
                                 base::span<const int> values,
                                 int current) {
  std::vector<std::u16string> choices;
  size_t selected = 0;
  for (size_t i = 0; i < values.size(); ++i) {
    choices.push_back(values[i] ? base::NumberToString16(values[i]) : u"Auto");
    if (values[i] == current) {
      selected = i;
    }
  }
  return AddChoice(parent, title, choices, selected);
}

class ProfileDialogContents : public views::View {
 public:
  ProfileDialogContents(bool is_new_profile,
                        const std::u16string& name,
                        const base::DictValue& settings) {
    SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    auto* tabs = AddChildView(std::make_unique<views::TabbedPane>());

    auto general = Column();
    name_ = AddText(general.get(), u"Name", name);
    if (is_new_profile) {
      block_permissions_ =
          general->AddChildView(std::make_unique<views::Checkbox>(
              u"Block location, camera and microphone"));
    }
    tabs->AddTab(u"General", std::move(general));

    const std::string* off_value = settings.FindString("off");
    const auto off = base::SplitString(off_value ? *off_value : std::string(),
                                       ",", base::TRIM_WHITESPACE,
                                       base::SPLIT_WANT_NONEMPTY);
    const auto is_off = [&off](std::string_view feature) {
      return std::ranges::find(off, feature) != off.end();
    };
    const auto text = [&settings](const char* key) {
      const std::string* value = settings.FindString(key);
      return value ? base::UTF8ToUTF16(*value) : std::u16string();
    };

    auto page = Column();
    enabled_ = page->AddChildView(
        std::make_unique<views::Checkbox>(u"Fingerprint protection"));
    enabled_->SetChecked(
        settings.FindBool("enabled").value_or(is_new_profile));
    for (size_t i = 0; i < kNoiseRows.size(); ++i) {
      noise_[i] = AddChoice(page.get(), kNoiseRows[i].label,
                            {u"Noise", u"Close"},
                            is_off(kNoiseRows[i].feature) ? 1 : 0);
    }
    const bool custom = !text("vendor").empty() || !text("renderer").empty();
    metadata_ = AddChoice(page.get(), u"WebGL metadata",
                          {u"Noise", u"Custom", u"Close"},
                          is_off("webgl-metadata") ? 2 : (custom ? 1 : 0));
    vendor_ = AddText(page.get(), u"Custom vendor", text("vendor"));
    renderer_ = AddText(page.get(), u"Custom renderer", text("renderer"));
    webgpu_ = AddChoice(
        page.get(), u"WebGPU", {u"Based on WebGL", u"Real", u"Block"},
        settings.FindBool("block_webgpu").value_or(false)
            ? 2
            : (is_off("webgpu") ? 1 : 0));
    cores_ = AddNumberChoice(page.get(), u"CPU cores", kCores,
                             settings.FindInt("cores").value_or(0));
    memory_ = AddNumberChoice(page.get(), u"Memory (GB)", kMemory,
                              settings.FindInt("memory").value_or(0));
    tabs->AddTab(u"Fingerprint", std::move(page));
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(480, 520);
  }

  ProfileDialogResult GetResult() const {
    ProfileDialogResult result;
    result.name = std::u16string(base::TrimWhitespace(
        std::u16string_view(name_->GetText()), base::TRIM_ALL));
    result.block_sensitive_permissions =
        block_permissions_ && block_permissions_->GetChecked();

    std::vector<std::string> off;
    for (size_t i = 0; i < kNoiseRows.size(); ++i) {
      if (noise_[i]->GetSelectedIndex() == 1u) {
        off.emplace_back(kNoiseRows[i].feature);
      }
    }
    if (metadata_->GetSelectedIndex() == 2u) {
      off.emplace_back("webgl-metadata");
    }
    if (webgpu_->GetSelectedIndex() == 1u) {
      off.emplace_back("webgpu");
    }
    const bool custom = metadata_->GetSelectedIndex() == 1u;
    auto& settings = result.fingerprint;
    settings.Set("enabled", enabled_->GetChecked());
    settings.Set("off", base::JoinString(off, ","));
    settings.Set("block_webgpu", webgpu_->GetSelectedIndex() == 2u);
    settings.Set("vendor", custom ? base::UTF16ToUTF8(vendor_->GetText())
                                  : std::string());
    settings.Set("renderer", custom ? base::UTF16ToUTF8(renderer_->GetText())
                                    : std::string());
    settings.Set("cores",
                 base::span(kCores)[cores_->GetSelectedIndex().value_or(0)]);
    settings.Set("memory",
                 base::span(kMemory)[memory_->GetSelectedIndex().value_or(0)]);
    return result;
  }

 private:
  raw_ptr<views::Textfield> name_ = nullptr;
  raw_ptr<views::Checkbox> block_permissions_ = nullptr;
  raw_ptr<views::Checkbox> enabled_ = nullptr;
  std::array<raw_ptr<views::Combobox>, kNoiseRows.size()> noise_ = {};
  raw_ptr<views::Combobox> metadata_ = nullptr;
  raw_ptr<views::Textfield> vendor_ = nullptr;
  raw_ptr<views::Textfield> renderer_ = nullptr;
  raw_ptr<views::Combobox> webgpu_ = nullptr;
  raw_ptr<views::Combobox> cores_ = nullptr;
  raw_ptr<views::Combobox> memory_ = nullptr;
};

}  // namespace

void ShowProfileDialog(gfx::NativeWindow parent,
                       bool is_new_profile,
                       const std::u16string& name,
                       const base::DictValue& fingerprint,
                       base::OnceCallback<void(ProfileDialogResult)> accept) {
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetTitle(is_new_profile ? u"New profile" : u"Edit profile");
  delegate->SetModalType(ui::mojom::ModalType::kWindow);
  delegate->SetButtonLabel(ui::mojom::DialogButton::kOk,
                           is_new_profile ? u"Create" : u"Save");
  auto* contents =
      delegate->SetContentsView(std::make_unique<ProfileDialogContents>(
          is_new_profile, name, fingerprint));
  auto params = views::DialogDelegate::GetDialogWidgetInitParams(
      delegate.get(), gfx::NativeWindow(),
      views::Widget::GetWidgetForNativeWindow(parent)->GetNativeView(),
      gfx::Rect());
  params.delegate = nullptr;  // ScopedWidget attaches and owns the delegate.
  views::ScopedWidget::ShowSelfOwned(
      std::move(params), std::move(delegate),
      base::BindOnce(
          [](ProfileDialogContents* contents,
             base::OnceCallback<void(ProfileDialogResult)> accept,
             views::Widget::ClosedReason reason) {
            if (reason == views::Widget::ClosedReason::kAcceptButtonClicked) {
              std::move(accept).Run(contents->GetResult());
            }
          },
          base::Unretained(contents), std::move(accept)));
}

}  // namespace profile_workspace_spike

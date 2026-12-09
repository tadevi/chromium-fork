// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/startup/fingerprint_profile_dialog.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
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
#include "chrome/browser/browser_process.h"
#include "chrome/browser/net/profile_http_proxy.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/startup/profile_workspace_colors.h"
#include "chrome/common/pref_names.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/prefs/pref_service.h"
#include "third_party/icu/source/common/unicode/strenum.h"
#include "third_party/icu/source/i18n/unicode/timezone.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_controller.h"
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
constexpr int kMaxScreenDimension = 32768;
constexpr int kMaxUserAgentLength = 512;

std::unique_ptr<views::View> Column(gfx::Insets insets = gfx::Insets(12)) {
  auto view = std::make_unique<views::View>();
  view->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, insets, 8));
  return view;
}

std::unique_ptr<views::ScrollView> ScrollPage(
    std::unique_ptr<views::View> contents,
    int max_height) {
  auto scroll = std::make_unique<views::ScrollView>();
  scroll->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  scroll->ClipHeightTo(0, max_height);
  scroll->SetContents(std::move(contents));
  return scroll;
}

std::vector<std::string> Languages() {
  std::vector<std::string> codes;
  l10n_util::GetAcceptLanguages(&codes);
  std::ranges::sort(codes);
  return codes;
}

std::vector<std::string> TimeZones() {
  UErrorCode status = U_ZERO_ERROR;
  std::unique_ptr<icu::StringEnumeration> ids(
      icu::TimeZone::createTimeZoneIDEnumeration(UCAL_ZONE_TYPE_CANONICAL,
                                                 nullptr, nullptr, status));
  std::vector<std::string> zones;
  if (ids) {
    while (const char* id = ids->next(nullptr, status)) {
      zones.emplace_back(id);
    }
  }
  std::ranges::sort(zones);
  return zones;
}

std::string CanonicalTimeZone(const std::string* value) {
  if (!value || value->empty()) {
    return {};
  }
  UErrorCode status = U_ZERO_ERROR;
  icu::UnicodeString canonical;
  UBool system_id = false;
  icu::TimeZone::getCanonicalID(icu::UnicodeString::fromUTF8(*value), canonical,
                                system_id, status);
  std::string result;
  if (U_SUCCESS(status) && system_id) {
    canonical.toUTF8String(result);
  }
  return result;
}

int ReadScreenDimension(const views::Textfield* field) {
  int dimension;
  if (!base::StringToInt(field->GetText(), &dimension) || dimension < 1 ||
      dimension > kMaxScreenDimension) {
    return 0;
  }
  return dimension;
}

template <typename T>
T* AddRow(views::View* parent,
          const std::u16string& title,
          std::unique_ptr<T> control) {
  auto* row = parent->AddChildView(std::make_unique<views::View>());
  auto* layout = row->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 12));
  auto* label = row->AddChildView(std::make_unique<views::Label>(title));
  label->SetPreferredSize(gfx::Size(145, label->GetPreferredSize().height()));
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

views::Combobox* AddList(views::View* parent,
                         const std::u16string& title,
                         const std::u16string& default_label,
                         const std::vector<std::string>& values,
                         const std::string* current) {
  std::vector<std::u16string> choices{default_label};
  size_t selected = 0;
  for (const auto& value : values) {
    if (current && *current == value) {
      selected = choices.size();
    }
    choices.push_back(base::UTF8ToUTF16(value));
  }
  return AddChoice(parent, title, choices, selected);
}

std::string SelectedValue(const views::Combobox* box,
                          const std::vector<std::string>& values) {
  const size_t index = box->GetSelectedIndex().value_or(0);
  return index ? values[index - 1] : std::string();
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

class ProfileDialogContents : public views::View,
                              public views::TextfieldController {
 public:
  ProfileDialogContents(const PrefService* prefs,
                        const std::u16string& name,
                        scoped_refptr<os_crypt_async::Encryptor> encryptor,
                        int max_page_height)
      : encryptor_(std::move(encryptor)), proxy_changed_(!prefs) {
    const bool is_new_profile = !prefs;
    const base::DictValue empty_settings;
    const auto& settings =
        prefs ? prefs->GetDict(prefs::kFingerprintSettings) : empty_settings;
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    auto* tabs = AddChildView(std::make_unique<views::TabbedPane>());
    layout->SetFlexForView(tabs, 1);

    auto general = Column();
    name_ = AddText(general.get(), u"Name", name);
    const std::string color =
        prefs ? prefs->GetString(kWorkspaceColorPref) : std::string();
    std::vector<std::u16string> colors{u"Automatic"};
    size_t selected_color = 0;
    for (const auto& entry : kWorkspaceColors) {
      if (entry.key == color) {
        selected_color = colors.size();
      }
      colors.emplace_back(entry.label);
    }
    color_ = AddChoice(general.get(), u"Color", colors, selected_color);
    std::u16string proxy_text;
    if (prefs && !profile_http_proxy::Read(*prefs, *encryptor_, proxy_text)) {
      proxy_error_ =
          u"General tab: re-enter the proxy password or clear Proxy.";
    }
    proxy_ = AddText(general.get(), u"Proxy", u"");
    proxy_->SetTextInputType(ui::TEXT_INPUT_TYPE_PASSWORD);
    proxy_->SetText(proxy_text);
    proxy_->SetPlaceholderText(
        u"host:port[:username:password] (empty: direct)");
    proxy_->SetController(this);
    if (is_new_profile) {
      block_permissions_ =
          general->AddChildView(std::make_unique<views::Checkbox>(
              u"Block location, camera and microphone"));
    }
    tabs->AddTab(u"General", ScrollPage(std::move(general), max_page_height));

    const std::string* off_value = settings.FindString("off");
    const auto off =
        base::SplitString(off_value ? *off_value : std::string(), ",",
                          base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    const auto is_off = [&off](std::string_view feature) {
      return std::ranges::find(off, feature) != off.end();
    };
    const auto text = [&settings](const char* key) {
      const std::string* value = settings.FindString(key);
      return value ? base::UTF8ToUTF16(*value) : std::u16string();
    };

    auto page = Column();
    enabled_ = page->AddChildView(
        std::make_unique<views::Checkbox>(u"Enable fingerprint protection"));
    enabled_->SetChecked(settings.FindBool("enabled").value_or(is_new_profile));
    auto* restart = page->AddChildView(std::make_unique<views::Label>(
        u"Restart Chromium after saving to apply all changes."));
    restart->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    rows_ = page->AddChildView(Column(gfx::Insets()));

    const auto user_agent = text("user_agent");
    user_agent_mode_ = AddChoice(rows_, u"User Agent", {u"Default", u"Custom"},
                                 user_agent.empty() ? 0 : 1);
    user_agent_mode_->SetTooltipText(
        u"Custom text replaces the User-Agent and omits User-Agent Client "
        u"Hints.");
    user_agent_ = AddText(rows_, u"Custom User Agent", user_agent);
    user_agent_->SetPlaceholderText(u"Printable ASCII, up to 512 characters");
    language_ = AddList(rows_, u"Language", u"Default", languages_,
                        settings.FindString("language"));
    const auto timezone = CanonicalTimeZone(settings.FindString("timezone"));
    timezone_ = AddList(rows_, u"Timezone", u"System", timezones_, &timezone);
    const auto location = text("location");
    location_ = AddChoice(rows_, u"Location", {u"Ask", u"Allow", u"Block"},
                          location == u"allow"   ? 1
                          : location == u"block" ? 2
                                                 : 0);
    const int width = settings.FindInt("screen_width").value_or(0);
    const int height = settings.FindInt("screen_height").value_or(0);
    screen_mode_ =
        AddChoice(rows_, u"Screen resolution", {u"Follow device", u"Custom"},
                  width && height ? 1 : 0);
    screen_width_ = AddText(rows_, u"Screen width",
                            width ? base::NumberToString16(width) : u"");
    screen_height_ = AddText(rows_, u"Screen height",
                             height ? base::NumberToString16(height) : u"");
    screen_width_->SetPlaceholderText(u"1–32768 CSS pixels");
    screen_height_->SetPlaceholderText(u"1–32768 CSS pixels");
    webrtc_ = AddChoice(rows_, u"WebRTC", {u"Real", u"Disable non-proxied UDP"},
                        text("webrtc") == u"disable_non_proxied_udp" ? 1 : 0);
    const auto dnt = settings.FindBool("dnt");
    dnt_ =
        AddChoice(rows_, u"Do Not Track", {u"Default", u"Enable", u"Disable"},
                  dnt ? (*dnt ? 1 : 2) : 0);

    for (size_t i = 0; i < kNoiseRows.size(); ++i) {
      noise_[i] = AddChoice(rows_, kNoiseRows[i].label, {u"Noise", u"Close"},
                            is_off(kNoiseRows[i].feature) ? 1 : 0);
    }
    const bool custom = !text("vendor").empty() || !text("renderer").empty();
    metadata_ =
        AddChoice(rows_, u"WebGL metadata", {u"Noise", u"Custom", u"Close"},
                  is_off("webgl-metadata") ? 2 : (custom ? 1 : 0));
    vendor_ = AddText(rows_, u"Custom vendor", text("vendor"));
    renderer_ = AddText(rows_, u"Custom renderer", text("renderer"));
    webgpu_ =
        AddChoice(rows_, u"WebGPU", {u"Based on WebGL", u"Real", u"Block"},
                  settings.FindBool("block_webgpu").value_or(false)
                      ? 2
                      : (is_off("webgpu") ? 1 : 0));
    cores_ = AddNumberChoice(rows_, u"CPU cores", kCores,
                             settings.FindInt("cores").value_or(0));
    memory_ = AddNumberChoice(rows_, u"Memory (GB)", kMemory,
                              settings.FindInt("memory").value_or(0));
    auto update = base::BindRepeating(&ProfileDialogContents::UpdateControls,
                                      base::Unretained(this));
    enabled_->SetCallback(update);
    for (const auto* choice : {&user_agent_mode_, &screen_mode_, &metadata_}) {
      (*choice)->SetCallback(update);
    }
    for (const auto* field : {&user_agent_, &screen_width_, &screen_height_}) {
      (*field)->SetController(this);
    }
    tabs->AddTab(u"Fingerprint", ScrollPage(std::move(page), max_page_height));
    // Says why Create / Save is disabled. Blank but present when it is not, so
    // the dialog does not change size.
    error_ = AddChildView(std::make_unique<views::Label>(u" "));
    error_->SetEnabledColor(ui::kColorSysError);
    UpdateControls();
  }

  ~ProfileDialogContents() override {
    proxy_->SetController(nullptr);
    user_agent_->SetController(nullptr);
    screen_width_->SetController(nullptr);
    screen_height_->SetController(nullptr);
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    gfx::Size size = views::View::CalculatePreferredSize(available_size);
    size.set_width(540);
    return size;
  }

  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override {
    if (sender == proxy_) {
      proxy_error_.clear();
      proxy_changed_ = true;
    }
    UpdateControls();
  }

  bool PrepareToAccept() {
    if (!can_accept_) {
      return false;
    }
    if (!proxy_changed_ && !proxy_->GetText().empty()) {
      return true;
    }
    proxy_error_ = profile_http_proxy::Parse(proxy_->GetText(), *encryptor_,
                                             &proxy_config_.emplace());
    if (!proxy_error_.empty()) {
      UpdateControls();
      return false;
    }
    return true;
  }

  bool can_accept() const { return can_accept_; }

  ProfileDialogResult GetResult() {
    ProfileDialogResult result;
    result.proxy = std::move(proxy_config_);
    result.name = std::u16string(base::TrimWhitespace(
        std::u16string_view(name_->GetText()), base::TRIM_ALL));
    if (const size_t selected = color_->GetSelectedIndex().value_or(0)) {
      result.workspace_color = kWorkspaceColors[selected - 1].key;
    }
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
    if (user_agent_mode_->GetSelectedIndex() == 1u) {
      settings.Set("user_agent", base::UTF16ToUTF8(base::TrimWhitespace(
                                     user_agent_->GetText(), base::TRIM_ALL)));
    }
    settings.Set("language", SelectedValue(language_, languages_));
    settings.Set("timezone", SelectedValue(timezone_, timezones_));
    static constexpr auto kLocationModes =
        std::to_array({"ask", "allow", "block"});
    settings.Set("location",
                 kLocationModes[location_->GetSelectedIndex().value_or(0)]);
    if (screen_mode_->GetSelectedIndex() == 1u) {
      settings.Set("screen_width", ReadScreenDimension(screen_width_));
      settings.Set("screen_height", ReadScreenDimension(screen_height_));
    }
    if (webrtc_->GetSelectedIndex() == 1u) {
      settings.Set("webrtc", "disable_non_proxied_udp");
    }
    if (dnt_->GetSelectedIndex().value_or(0) != 0) {
      settings.Set("dnt", dnt_->GetSelectedIndex() == 1u);
    }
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
  void UpdateControls() {
    const bool enabled = enabled_->GetChecked();
    for (views::View* row : rows_->children()) {
      for (views::View* child : row->children()) {
        child->SetEnabled(enabled);
      }
    }
    const bool custom_ua = user_agent_mode_->GetSelectedIndex() == 1u;
    const bool custom_screen = screen_mode_->GetSelectedIndex() == 1u;
    const bool custom_webgl = metadata_->GetSelectedIndex() == 1u;
    bool layout_changed = false;
    const auto show_row = [&layout_changed](views::Textfield* field,
                                            bool show) {
      views::View* row = field->parent();
      if (row->GetVisible() != show) {
        row->SetVisible(show);
        layout_changed = true;
      }
    };
    show_row(user_agent_, custom_ua);
    show_row(screen_width_, custom_screen);
    show_row(screen_height_, custom_screen);
    show_row(vendor_, custom_webgl);
    show_row(renderer_, custom_webgl);

    const auto ua = user_agent_->GetText();
    const bool valid_ua =
        !custom_ua || (ua.size() <= kMaxUserAgentLength &&
                       !base::TrimWhitespace(ua, base::TRIM_ALL).empty() &&
                       std::ranges::all_of(ua, [](char16_t c) {
                         return c >= ' ' && c <= '~';
                       }));
    const bool valid_screen =
        !custom_screen || (ReadScreenDimension(screen_width_) &&
                           ReadScreenDimension(screen_height_));
    user_agent_->SetInvalid(enabled && !valid_ua);
    screen_width_->SetInvalid(enabled && custom_screen &&
                              !ReadScreenDimension(screen_width_));
    screen_height_->SetInvalid(enabled && custom_screen &&
                               !ReadScreenDimension(screen_height_));
    const auto proxy_error =
        proxy_error_.empty()
            ? profile_http_proxy::Parse(proxy_->GetText(), *encryptor_)
            : proxy_error_;
    proxy_->SetInvalid(!proxy_error.empty());
    can_accept_ =
        proxy_error.empty() && (!enabled || (valid_ua && valid_screen));
    error_->SetText(
        !proxy_error.empty() ? proxy_error
        : can_accept_        ? u" "
        : !valid_ua
            ? u"Fingerprint tab: enter a User Agent, or choose Default."
            : u"Fingerprint tab: enter screen width and height, or follow "
              u"the device.");
    if (auto* widget = GetWidget(); widget && widget->widget_delegate()) {
      widget->widget_delegate()->AsDialogDelegate()->SetButtonEnabled(
          ui::mojom::DialogButton::kOk, can_accept_);
      if (layout_changed) {
        // Refresh the viewport and scrollbar when a choice adds or removes
        // rows, even if the dialog's outer size did not change.
        rows_->InvalidateLayout();
        widget->LayoutRootViewIfNecessary();
      }
    }
  }

  const scoped_refptr<os_crypt_async::Encryptor> encryptor_;
  bool proxy_changed_;
  std::optional<base::DictValue> proxy_config_;
  std::u16string proxy_error_;
  raw_ptr<views::Textfield> proxy_ = nullptr;
  bool can_accept_ = true;
  raw_ptr<views::Label> error_ = nullptr;
  const std::vector<std::string> languages_ = Languages();
  const std::vector<std::string> timezones_ = TimeZones();
  raw_ptr<views::Textfield> name_ = nullptr;
  raw_ptr<views::Combobox> color_ = nullptr;
  raw_ptr<views::Checkbox> block_permissions_ = nullptr;
  raw_ptr<views::Checkbox> enabled_ = nullptr;
  raw_ptr<views::View> rows_ = nullptr;
  raw_ptr<views::Combobox> user_agent_mode_ = nullptr;
  raw_ptr<views::Textfield> user_agent_ = nullptr;
  raw_ptr<views::Combobox> language_ = nullptr;
  raw_ptr<views::Combobox> timezone_ = nullptr;
  raw_ptr<views::Combobox> location_ = nullptr;
  raw_ptr<views::Combobox> screen_mode_ = nullptr;
  raw_ptr<views::Textfield> screen_width_ = nullptr;
  raw_ptr<views::Textfield> screen_height_ = nullptr;
  raw_ptr<views::Combobox> webrtc_ = nullptr;
  raw_ptr<views::Combobox> dnt_ = nullptr;
  std::array<raw_ptr<views::Combobox>, kNoiseRows.size()> noise_ = {};
  raw_ptr<views::Combobox> metadata_ = nullptr;
  raw_ptr<views::Textfield> vendor_ = nullptr;
  raw_ptr<views::Textfield> renderer_ = nullptr;
  raw_ptr<views::Combobox> webgpu_ = nullptr;
  raw_ptr<views::Combobox> cores_ = nullptr;
  raw_ptr<views::Combobox> memory_ = nullptr;
};

void ShowDialogWithEncryptor(
    base::WeakPtr<views::Widget> parent_widget,
    bool is_new_profile,
    base::WeakPtr<Profile> profile,
    const std::u16string& name,
    base::OnceCallback<void(ProfileDialogResult)> accept,
    scoped_refptr<os_crypt_async::Encryptor> encryptor) {
  if (!parent_widget || (!is_new_profile && !profile)) {
    return;
  }
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetTitle(is_new_profile ? u"New profile" : u"Edit profile");
  delegate->SetModalType(ui::mojom::ModalType::kWindow);
  delegate->SetButtonLabel(ui::mojom::DialogButton::kOk,
                           is_new_profile ? u"Create" : u"Save");
  // Leave room for native window chrome, tabs, and the dialog button row.
  const int max_page_height = std::clamp(
      parent_widget->GetWorkAreaBoundsInScreen().height() - 160, 100, 480);
  auto* contents =
      delegate->SetContentsView(std::make_unique<ProfileDialogContents>(
          profile ? profile->GetPrefs() : nullptr, name, std::move(encryptor),
          max_page_height));
  delegate->SetAcceptCallbackWithClose(base::BindRepeating(
      &ProfileDialogContents::PrepareToAccept, base::Unretained(contents)));
  delegate->SetButtonEnabled(ui::mojom::DialogButton::kOk,
                             contents->can_accept());
  auto params = views::DialogDelegate::GetDialogWidgetInitParams(
      delegate.get(), gfx::NativeWindow(), parent_widget->GetNativeView(),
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

}  // namespace

void ShowProfileDialog(gfx::NativeWindow parent,
                       Profile* profile,
                       const std::u16string& name,
                       base::OnceCallback<void(ProfileDialogResult)> accept) {
  auto* parent_widget = views::Widget::GetWidgetForNativeWindow(parent);
  g_browser_process->os_crypt_async()->GetInstance(base::BindOnce(
      &ShowDialogWithEncryptor, parent_widget->GetWeakPtr(), !profile,
      profile ? profile->GetWeakPtr() : base::WeakPtr<Profile>(), name,
      std::move(accept)));
}

}  // namespace profile_workspace_spike

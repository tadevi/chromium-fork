// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/profile_dialog/fingerprint_profile_dialog.h"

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
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/fork/proxy/profile_http_proxy.h"
#include "chrome/browser/fork/fingerprint/fingerprint_settings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/fork/profile_dialog/profile_dialog_data.h"
#include "chrome/browser/fork/profile_dialog/profile_dialog_proxy_location.h"
#include "chrome/browser/fork/profile_dialog/profile_dialog_user_agents.h"
#include "chrome/common/pref_names.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/embedder_support/user_agent_utils.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "content/public/browser/gpu_data_manager.h"
#include "gpu/config/gpu_info.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/color/color_id.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/editable_combobox/editable_combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane.h"
#include "ui/views/controls/textarea/textarea.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace profile_dialog {
namespace {

struct ProfileDialogResult {
  std::u16string name;
  std::optional<size_t> avatar_index;
  bool block_sensitive_permissions = false;
  // Value for prefs::kFingerprintSettings.
  base::DictValue fingerprint;
  // Value for the per-profile proxy pref. May contain plaintext credentials.
  std::optional<base::DictValue> proxy;
};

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
constexpr int kRowLabelWidth = 145;
constexpr int kRowSpacing = 12;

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

struct Language {
  std::string code;
  std::u16string label;
};

// Accept languages labelled like "English (en-US)", sorted by label.
std::vector<Language> Languages() {
  std::vector<std::string> codes;
  l10n_util::GetAcceptLanguages(&codes);
  std::vector<Language> languages;
  for (const auto& code : codes) {
    const auto name = l10n_util::GetDisplayNameForLocale(
        code.substr(0, code.find('-')), "en", /*is_for_ui=*/false);
    const auto id = base::ASCIIToUTF16(code);
    languages.emplace_back(code, name.empty() ? id : name + u" (" + id + u")");
  }
  std::ranges::sort(languages, {}, &Language::label);
  return languages;
}

std::vector<TimeZoneChoice> PlaceChoices(
    base::span<const TimeZoneChoice> timezones) {
  std::vector<TimeZoneChoice> choices;
  for (const auto& zone : timezones) {
    if (!zone.id.empty() &&
        std::ranges::any_of(ProfileDialogPlaces(), [&zone](const Place& place) {
          return CanonicalTimeZone(place.zone) == zone.id;
        })) {
      auto choice = zone;
      choice.label = zone.name + u"  [" + base::UTF8ToUTF16(zone.id) + u"]";
      choices.push_back(std::move(choice));
    }
  }
  std::ranges::sort(choices, {}, &TimeZoneChoice::name);
  return choices;
}

// EditableCombobox's built-in filter is prefix-only. Its supported callback /
// mutable model mechanism provides substring search by city, country, ID and
// compact offset, without modifying the shared Views control. The native menu
// retains keyboard navigation, mouse selection and commit behavior.
class SearchableProfilePicker : public views::EditableCombobox {
  METADATA_HEADER(SearchableProfilePicker, views::EditableCombobox)

 public:
  explicit SearchableProfilePicker(std::vector<TimeZoneChoice> choices)
      : choices_(std::move(choices)) {
    auto model = std::make_unique<ui::SimpleComboboxModel>(
        std::vector<ui::SimpleComboboxModel::Item>());
    model_ = model.get();
    SetModel(std::move(model));
    views::EditableCombobox::SetCallback(base::BindRepeating(
        &SearchableProfilePicker::Changed, base::Unretained(this)));
    Changed();
  }

  void SetChangedCallback(base::RepeatingClosure callback) {
    changed_ = std::move(callback);
  }

  const TimeZoneChoice* selected() const {
    auto index = FindPickerChoice(choices_, GetText());
    return index ? &choices_[*index] : nullptr;
  }

  void SelectId(std::string_view id) {
    const auto it = std::ranges::find(choices_, id, &TimeZoneChoice::id);
    // Preserve unsupported saved IDs as invalid text rather than silently
    // replacing them with System on the next Save.
    SetText(it != choices_.end() ? it->label : base::UTF8ToUTF16(id));
  }

 private:
  void Changed() {
    std::vector<ui::SimpleComboboxModel::Item> items;
    const bool committed = selected();
    for (const auto& choice : choices_) {
      if (committed || MatchesPickerSearch(choice.label, GetText())) {
        items.emplace_back(choice.label);
      }
    }
    model_->UpdateItemList(std::move(items));
    if (changed_) {
      changed_.Run();
    }
  }

  const std::vector<TimeZoneChoice> choices_;
  raw_ptr<ui::SimpleComboboxModel> model_ = nullptr;
  base::RepeatingClosure changed_;
};

BEGIN_METADATA(SearchableProfilePicker)
END_METADATA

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
          std::unique_ptr<T> control,
          bool tall = false) {
  auto* row = parent->AddChildView(std::make_unique<views::View>());
  auto* layout = row->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), kRowSpacing));
  auto* label = row->AddChildView(std::make_unique<views::Label>(title));
  label->SetPreferredSize(
      gfx::Size(kRowLabelWidth, label->GetPreferredSize().height()));
  label->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
  if (tall) {
    // Level with the control's first line.
    label->SetVerticalAlignment(gfx::ALIGN_TOP);
    label->SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(8, 0, 0, 0)));
  }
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

views::Combobox* AddLanguageChoice(views::View* parent,
                                   const std::vector<Language>& languages,
                                   const std::string* current) {
  std::vector<std::u16string> choices{u"Default"};
  size_t selected = 0;
  for (const auto& language : languages) {
    if (current && *current == language.code) {
      selected = choices.size();
    }
    choices.push_back(language.label);
  }
  return AddChoice(parent, u"Language", choices, selected);
}

views::Textfield* AddText(views::View* parent,
                          const std::u16string& title,
                          const std::u16string& text) {
  auto field = std::make_unique<views::Textfield>();
  field->SetText(text);
  return AddRow(parent, title, std::move(field));
}

views::Textfield* AddLocationField(views::View* parent,
                                   const std::u16string& title,
                                   const std::u16string& placeholder,
                                   std::optional<double> value) {
  auto* field =
      AddText(parent, title, value ? base::NumberToString16(*value) : u"");
  field->SetPlaceholderText(placeholder);
  return field;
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

views::View* AddButtonRow(views::View* parent) {
  auto* row = parent->AddChildView(std::make_unique<views::View>());
  row->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 8));
  return row;
}

class ProxyTextarea : public views::Textarea {
  METADATA_HEADER(ProxyTextarea, views::Textarea)

 public:
  // Return adds a line instead of pressing the dialog's default button.
  bool SkipDefaultKeyEventProcessing(const ui::KeyEvent& event) override {
    return event.key_code() == ui::VKEY_RETURN ||
           views::Textarea::SkipDefaultKeyEventProcessing(event);
  }
};

BEGIN_METADATA(ProxyTextarea)
END_METADATA

class ProfileIconPicker : public views::View {
  METADATA_HEADER(ProfileIconPicker, views::View)

 public:
  explicit ProfileIconPicker(std::optional<size_t> selected_index)
      : selected_index_(selected_index) {
    SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 6));
    GetViewAccessibility().SetRole(ax::mojom::Role::kListBox);
    const size_t placeholder = profiles::GetPlaceholderAvatarIndex();
    std::vector<size_t> indices{placeholder};
    for (size_t index = profiles::GetModernAvatarIconStartIndex();
         index < profiles::GetDefaultAvatarIconCount(); ++index) {
      indices.push_back(index);
    }
    views::View* row = nullptr;
    for (size_t i = 0; i < indices.size(); ++i) {
      if (i % 10 == 0) {
        row = AddChildView(std::make_unique<views::View>());
        row->SetLayoutManager(std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 6));
      }
      const size_t index = indices[i];
      auto* button = row->AddChildView(
          std::make_unique<views::ImageButton>(base::BindRepeating(
              &ProfileIconPicker::Select, base::Unretained(this), index)));
      button->SetImageModel(
          views::Button::STATE_NORMAL,
          ui::ImageModel::FromImage(profiles::GetSizedAvatarIcon(
              ui::ResourceBundle::GetSharedInstance().GetImageNamed(
                  // The placeholder's default resource is not square.
                  index == placeholder
                      ? profiles::GetPlaceholderAvatarIconResourceID()
                      : profiles::GetDefaultAvatarIconResourceIDAtIndex(index)),
              44, 44, profiles::SHAPE_CIRCLE)));
      button->SetTooltipText(l10n_util::GetStringUTF16(
          profiles::GetDefaultAvatarLabelResourceIDAtIndex(index)));
      button->GetViewAccessibility().SetRole(ax::mojom::Role::kListBoxOption);
      buttons_.emplace_back(index, button);
    }
    UpdateSelection();
  }

  std::optional<size_t> selected_index() const { return selected_index_; }
  bool changed() const { return changed_; }

 private:
  void Select(size_t index) {
    selected_index_ = index;
    changed_ = true;
    UpdateSelection();
  }

  void UpdateSelection() {
    for (const auto& [index, button] : buttons_) {
      const bool selected = selected_index_ == index;
      button->SetBorder(
          // A circle around the 44px icon, with a 2px gap.
          selected ? views::CreatePaddedBorder(views::CreateRoundedRectBorder(
                                                   2, 26, ui::kColorSysPrimary),
                                               gfx::Insets(2))
                   : views::CreateEmptyBorder(4));
      button->GetViewAccessibility().SetIsSelected(selected);
    }
  }

  std::optional<size_t> selected_index_;
  bool changed_ = false;
  std::vector<std::pair<size_t, raw_ptr<views::ImageButton>>> buttons_;
};

BEGIN_METADATA(ProfileIconPicker)
END_METADATA

class ProfileDialogContents : public views::View,
                              public views::TextfieldController {
 public:
  ProfileDialogContents(Profile* profile,
                        const std::u16string& name,
                        int max_page_height,
                        const gfx::Size& screen_size)
      : profile_(profile ? profile->GetWeakPtr() : nullptr),
        is_new_profile_(!profile),
        proxy_changed_(!profile) {
    const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
    const base::DictValue empty_settings;
    const auto& settings =
        prefs ? prefs->GetDict(prefs::kFingerprintSettings) : empty_settings;
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    auto* tabs = AddChildView(std::make_unique<views::TabbedPane>());
    layout->SetFlexForView(tabs, 1);

    auto general = Column();
    name_ = AddText(general.get(), u"Name", name);
    auto& storage =
        g_browser_process->profile_manager()->GetProfileAttributesStorage();
    std::optional<size_t> avatar_index;
    if (profile) {
      if (auto* entry =
              storage.GetProfileAttributesWithPath(profile->GetPath());
          entry && !entry->IsUsingGAIAPicture()) {
        avatar_index = entry->GetAvatarIconIndex();
      }
    } else {
      avatar_index = storage.ChooseAvatarIconIndexForNewProfile();
    }
    icon_picker_ = AddRow(general.get(), u"Icon",
                          std::make_unique<ProfileIconPicker>(avatar_index),
                          /*tall=*/true);
    tabs->AddTab(u"General", ScrollPage(std::move(general), max_page_height));

    auto proxy_page = Column();
    proxy_ = AddRow(proxy_page.get(), u"Proxy servers",
                    std::make_unique<ProxyTextarea>(), /*tall=*/true);
    proxy_->SetPreferredSize(gfx::Size(0, 120));
    if (prefs) {
      proxy_->SetText(profile_http_proxy::Read(*prefs));
    }
    proxy_->SetPlaceholderText(
        u"host:port:username:password\nsocks5://host:port:username:password");
    proxy_->SetController(this);
    // Lines up with the fields above.
    auto* details = proxy_page->AddChildView(
        Column(gfx::Insets::TLBR(0, kRowLabelWidth + kRowSpacing, 0, 0)));
    const auto add_help = [details](const std::u16string& text) {
      auto* help = details->AddChildView(std::make_unique<views::Label>(text));
      help->SetMultiLine(true);
      help->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    };
    add_help(
        u"One proxy per line, or empty for none. Chrome uses the first and "
        u"moves down when it cannot connect. Start a line with https:// or "
        u"socks5:// for those types. Any proxy can have a username and "
        u"password.");
    detect_ = AddButtonRow(details)->AddChildView(
        std::make_unique<views::MdTextButton>(
            base::BindRepeating(&ProfileDialogContents::DetectProxyLocation,
                                base::Unretained(this)),
            u"Detect location"));
    add_help(
        u"Detection uses the first saved proxy. Save proxy edits and reopen "
        u"first.");
    detection_panel_ = details->AddChildView(Column(gfx::Insets()));
    detection_text_ =
        detection_panel_->AddChildView(std::make_unique<views::Label>());
    detection_text_->SetMultiLine(true);
    detection_text_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    auto* actions = AddButtonRow(detection_panel_);
    detection_continue_ =
        actions->AddChildView(std::make_unique<views::MdTextButton>(
            base::BindRepeating(&ProfileDialogContents::StartProxyDetection,
                                base::Unretained(this)),
            u"Continue"));
    detection_apply_ =
        actions->AddChildView(std::make_unique<views::MdTextButton>(
            base::BindRepeating(&ProfileDialogContents::ApplyProxyLocation,
                                base::Unretained(this)),
            u"Apply"));
    detection_cancel_ =
        actions->AddChildView(std::make_unique<views::MdTextButton>(
            base::BindRepeating(&ProfileDialogContents::CancelProxyDetection,
                                base::Unretained(this)),
            u"Cancel detection"));
    detection_panel_->SetVisible(false);
    if (is_new_profile_) {
      block_permissions_ =
          details->AddChildView(std::make_unique<views::Checkbox>(
              u"Block location, camera and microphone"));
    }
    tabs->AddTab(u"Proxy", ScrollPage(std::move(proxy_page), max_page_height));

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
    enabled_->SetChecked(
        settings.FindBool("enabled").value_or(is_new_profile_));
    auto* restart = page->AddChildView(std::make_unique<views::Label>(
        u"Restart Chromium after saving to apply all changes."));
    restart->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    rows_ = page->AddChildView(Column(gfx::Insets()));

    // Hidden Custom fields start with the browser's current values, so that
    // choosing Custom shows something valid to edit.
    const auto user_agent = text("user_agent");
    user_agent_mode_ = AddChoice(rows_, u"User Agent", {u"Default", u"Custom"},
                                 user_agent.empty() ? 0 : 1);
    user_agent_mode_->SetTooltipText(
        u"Custom text replaces the User-Agent and omits User-Agent Client "
        u"Hints.");
    user_agent_random_ = user_agent_mode_->parent()->AddChildView(
        std::make_unique<views::MdTextButton>(
            base::BindRepeating(&ProfileDialogContents::RandomUserAgent,
                                base::Unretained(this)),
            u"Random"));
    user_agent_ =
        AddText(rows_, u"Custom User Agent",
                user_agent.empty()
                    ? base::ASCIIToUTF16(embedder_support::GetUserAgent())
                    : user_agent);
    user_agent_->SetPlaceholderText(u"Printable ASCII, up to 512 characters");
    language_ =
        AddLanguageChoice(rows_, languages_, settings.FindString("language"));
    const auto timezones = BuildTimeZoneChoices();
    timezone_ = AddRow(rows_, u"Timezone",
                       std::make_unique<SearchableProfilePicker>(timezones));
    timezone_->SetPlaceholderText(
        u"Search city, country, IANA id or UTC offset");
    timezone_->SetTooltipText(
        u"Standard UTC offsets; daylight saving applies automatically.");
    const auto* saved_timezone = settings.FindString("timezone");
    const auto canonical =
        CanonicalTimeZone(saved_timezone ? *saved_timezone : "");
    timezone_->SelectId(
        !canonical.empty() || !saved_timezone ? canonical : *saved_timezone);
    const auto location = text("location");
    location_ =
        AddChoice(rows_, u"Location", {u"Ask", u"Allow", u"Block", u"Custom"},
                  location == u"allow"    ? 1
                  : location == u"block"  ? 2
                  : location == u"custom" ? 3
                                          : 0);
    location_->SetTooltipText(
        u"Custom replaces the coordinates after normal permission checks.");
    place_ = AddRow(
        rows_, u"Place",
        std::make_unique<SearchableProfilePicker>(PlaceChoices(timezones)));
    place_->SetPlaceholderText(
        u"Search representative city or country (optional)");
    also_timezone_ = AddRow(
        rows_, u"", std::make_unique<views::Checkbox>(u"Also set timezone"));
    also_timezone_->SetChecked(true);
    latitude_ = AddLocationField(rows_, u"Latitude", u"-90 to 90",
                                 settings.FindDouble("location_latitude"));
    longitude_ = AddLocationField(rows_, u"Longitude", u"-180 to 180",
                                  settings.FindDouble("location_longitude"));
    accuracy_ = AddLocationField(rows_, u"Accuracy (meters)", u"0 or greater",
                                 settings.FindDouble("location_accuracy"));
    media_devices_ = AddChoice(
        rows_, u"Media devices", {u"Real", u"One per available kind"},
        settings.FindBool("limit_media_devices").value_or(false) ? 1 : 0);
    media_devices_->SetTooltipText(
        u"Limits the displayed device list, not camera or microphone access.");
    local_ports_ = AddChoice(
        rows_, u"Local port requests", {u"Default", u"Block known local hosts"},
        settings.FindBool("block_local_ports").value_or(false) ? 1 : 0);
    local_ports_->SetTooltipText(
        u"Blocks web requests from non-local origins to localhost, .local "
        u"names, or local IP addresses. Does not resolve other host names.");
    port_exceptions_ =
        AddText(rows_, u"Local port exceptions", text("local_port_exceptions"));
    port_exceptions_->SetPlaceholderText(u"localhost:8080, [::1]:9222, 3000");
    const int width = settings.FindInt("screen_width").value_or(0);
    const int height = settings.FindInt("screen_height").value_or(0);
    screen_mode_ =
        AddChoice(rows_, u"Screen resolution", {u"Follow device", u"Custom"},
                  width && height ? 1 : 0);
    screen_width_ =
        AddText(rows_, u"Screen width",
                base::NumberToString16(width ? width : screen_size.width()));
    screen_height_ =
        AddText(rows_, u"Screen height",
                base::NumberToString16(height ? height : screen_size.height()));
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
    const auto gpu = content::GpuDataManager::GetInstance()->GetGPUInfo();
    vendor_ =
        AddText(rows_, u"Custom vendor",
                custom ? text("vendor") : base::UTF8ToUTF16(gpu.gl_vendor));
    renderer_ =
        AddText(rows_, u"Custom renderer",
                custom ? text("renderer") : base::UTF8ToUTF16(gpu.gl_renderer));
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
    for (const auto* choice :
         {&user_agent_mode_, &screen_mode_, &metadata_, &local_ports_}) {
      (*choice)->SetCallback(update);
    }
    location_->SetCallback(base::BindRepeating(
        &ProfileDialogContents::LocationModeChanged, base::Unretained(this)));
    for (const auto* field :
         {&user_agent_, &screen_width_, &screen_height_, &latitude_,
          &longitude_, &accuracy_, &port_exceptions_}) {
      (*field)->SetController(this);
    }
    tabs->AddTab(u"Fingerprint", ScrollPage(std::move(page), max_page_height));
    // Says why Create / Save is disabled. Blank but present when it is not, so
    // the dialog does not change size.
    error_ = AddChildView(std::make_unique<views::Label>(u" "));
    error_->SetEnabledColor(ui::kColorSysError);
    error_->SetMultiLine(true);
    timezone_->SetChangedCallback(update);
    place_->SetChangedCallback(base::BindRepeating(
        &ProfileDialogContents::PlaceChanged, base::Unretained(this)));
    also_timezone_->GetViewAccessibility().SetName(u"Also set timezone");
    UpdateControls();
  }

  ~ProfileDialogContents() override {
    proxy_->SetController(nullptr);
    user_agent_->SetController(nullptr);
    screen_width_->SetController(nullptr);
    screen_height_->SetController(nullptr);
    latitude_->SetController(nullptr);
    longitude_->SetController(nullptr);
    accuracy_->SetController(nullptr);
    port_exceptions_->SetController(nullptr);
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    gfx::Size size = views::View::CalculatePreferredSize(available_size);
    size.set_width(760);
    return size;
  }

  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override {
    if (sender == proxy_) {
      proxy_changed_ = true;
      CancelProxyDetection();
    }
    if (sender == latitude_ || sender == longitude_) {
      // A manually edited coordinate no longer denotes a selected place.
      place_->SetText(u"");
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
    return profile_http_proxy::Parse(proxy_->GetText(),
                                     &proxy_config_.emplace())
        .empty();
  }

  bool can_accept() const { return can_accept_; }

  ProfileDialogResult GetResult() {
    ProfileDialogResult result;
    if (is_new_profile_ || icon_picker_->changed()) {
      result.avatar_index = icon_picker_->selected_index();
    }
    result.proxy = std::move(proxy_config_);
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
    if (user_agent_mode_->GetSelectedIndex() == 1u) {
      settings.Set("user_agent", base::UTF16ToUTF8(base::TrimWhitespace(
                                     user_agent_->GetText(), base::TRIM_ALL)));
    }
    const size_t language = language_->GetSelectedIndex().value_or(0);
    settings.Set("language",
                 language ? languages_[language - 1].code : std::string());
    settings.Set("timezone", timezone_->selected() ? timezone_->selected()->id
                                                   : std::string());
    static constexpr auto kLocationModes =
        std::to_array({"ask", "allow", "block", "custom"});
    settings.Set("location",
                 kLocationModes[location_->GetSelectedIndex().value_or(0)]);
    if (location_->GetSelectedIndex() == 3u) {
      if (auto location = ReadLocationFields()) {
        settings.Set("location_latitude", location->latitude);
        settings.Set("location_longitude", location->longitude);
        settings.Set("location_accuracy", location->accuracy);
      }
    }
    settings.Set("limit_media_devices",
                 media_devices_->GetSelectedIndex() == 1u);
    settings.Set("block_local_ports", local_ports_->GetSelectedIndex() == 1u);
    settings.Set("local_port_exceptions",
                 base::UTF16ToUTF8(port_exceptions_->GetText()));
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
  void RandomUserAgent() {
    const auto agents = ProfileDialogUserAgents();
    user_agent_mode_->SetSelectedIndex(1);
    user_agent_->SetText(
        base::ASCIIToUTF16(agents[base::RandGenerator(agents.size())]));
    UpdateControls();
  }

  void FillCoordinates(std::string_view zone) {
    for (const auto& place : ProfileDialogPlaces()) {
      if (CanonicalTimeZone(place.zone) == zone) {
        latitude_->SetText(base::NumberToString16(place.latitude));
        longitude_->SetText(base::NumberToString16(place.longitude));
        if (accuracy_->GetText().empty()) {
          accuracy_->SetText(u"1000");
        }
        break;
      }
    }
  }

  void LocationModeChanged() {
    if (location_->GetSelectedIndex() == 3u && latitude_->GetText().empty() &&
        longitude_->GetText().empty()) {
      // Start near the profile's timezone. Reading the device's real position
      // would need its location permission.
      const auto* zone = timezone_->selected();
      FillCoordinates(zone && !zone->id.empty() ? zone->id : SystemTimeZone());
    }
    UpdateControls();
  }

  void PlaceChanged() {
    if (const auto* choice = place_->selected()) {
      FillCoordinates(choice->id);
      if (also_timezone_->GetChecked()) {
        timezone_->SelectId(choice->id);
      }
    }
    UpdateControls();
  }

  bool HasSavedProxy() const {
    return profile_ && profile_http_proxy::IsActive(*profile_->GetPrefs()) &&
           profile_http_proxy::Read(*profile_->GetPrefs()) == proxy_->GetText();
  }

  void ShowDetectionPanel(const std::u16string& text,
                          bool confirmation,
                          bool result) {
    detection_text_->SetText(text);
    detection_continue_->SetVisible(confirmation);
    detection_apply_->SetVisible(result);
    detection_cancel_->SetVisible(true);
    detection_panel_->SetVisible(true);
    if (auto* widget = GetWidget()) {
      InvalidateLayout();
      widget->LayoutRootViewIfNecessary();
    }
  }

  void DetectProxyLocation() {
    if (!HasSavedProxy()) {
      ShowDetectionPanel(
          u"No saved profile proxy configured, or proxy has unsaved edits. "
          u"Save a proxy and reopen this dialog before detecting.",
          false, false);
      return;
    }
    if (!detection_consent_) {
      ShowDetectionPanel(
          u"Send one HTTPS request through this profile's first saved proxy to "
          u"ipinfo.io (third party)? The service learns the proxy exit IP and "
          u"ordinary HTTP/TLS metadata. No cookies, profile name, existing "
          u"coordinates or proxy credentials are sent to that service.",
          true, false);
      return;
    }
    StartProxyDetection();
  }

  void StartProxyDetection() {
    if (!HasSavedProxy() || detection_request_) {
      return;
    }
    detection_consent_ = true;
    detected_location_.reset();
    ShowDetectionPanel(u"Detecting proxy location (10 second limit)…", false,
                       false);
    detection_request_ = std::make_unique<ProxyLocationRequest>(
        base::BindOnce(&ProfileDialogContents::ProxyLocationReceived,
                       weak_factory_.GetWeakPtr()));
    UpdateControls();
    detection_request_->Start(*profile_);
  }

  void ProxyLocationReceived(std::optional<ProxyLocation> result,
                             std::u16string error) {
    detection_request_.reset();
    detected_location_ = std::move(result);
    if (detected_location_) {
      const auto canonical = detected_location_->timezone;
      // The reply's timezone must also be representable by this picker.
      const auto choices = BuildTimeZoneChoices();
      if (std::ranges::find(choices, canonical, &TimeZoneChoice::id) ==
          choices.end()) {
        detected_location_.reset();
        error =
            u"Bad location reply: timezone is not a supported location zone.";
      }
    }
    ShowDetectionPanel(detected_location_
                           ? u"Proxy location found\n" +
                                 DescribeProxyLocation(*detected_location_)
                           : error,
                       false, detected_location_.has_value());
    UpdateControls();
  }

  void ApplyProxyLocation() {
    if (!detected_location_ || !HasSavedProxy()) {
      return;
    }
    enabled_->SetChecked(true);
    location_->SetSelectedIndex(3);
    place_->SetText(u"");
    latitude_->SetText(base::NumberToString16(detected_location_->latitude));
    longitude_->SetText(base::NumberToString16(detected_location_->longitude));
    accuracy_->SetText(u"50000");
    timezone_->SelectId(detected_location_->timezone);
    detected_location_.reset();
    ShowDetectionPanel(u"Applied to Fingerprint fields. Save to keep changes.",
                       false, false);
    UpdateControls();
  }

  void CancelProxyDetection() {
    detection_request_.reset();
    detected_location_.reset();
    detection_panel_->SetVisible(false);
    UpdateControls();
  }

  std::optional<fingerprint_settings::CustomLocation> ReadLocationFields()
      const {
    const auto read = [](const views::Textfield& field, double* value) {
      return base::StringToDouble(base::UTF16ToUTF8(base::TrimWhitespace(
                                      field.GetText(), base::TRIM_ALL)),
                                  value);
    };
    fingerprint_settings::CustomLocation location;
    if (!read(*latitude_, &location.latitude) ||
        !read(*longitude_, &location.longitude) ||
        !read(*accuracy_, &location.accuracy) || !location.IsValid()) {
      return std::nullopt;
    }
    return location;
  }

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
    const auto show_row = [&layout_changed](views::View* field, bool show) {
      views::View* row = field->parent();
      if (row->GetVisible() != show) {
        row->SetVisible(show);
        layout_changed = true;
      }
    };
    show_row(user_agent_, custom_ua);
    const bool custom_location = location_->GetSelectedIndex() == 3u;
    const bool valid_location = !custom_location || ReadLocationFields();
    show_row(place_, custom_location);
    show_row(also_timezone_, custom_location);
    const bool valid_place =
        !custom_location || place_->GetText().empty() || place_->selected();
    place_->SetInvalid(enabled && !valid_place);
    const bool valid_timezone = timezone_->selected();
    timezone_->SetInvalid(!valid_timezone);
    detect_->SetEnabled(!detection_request_);
    for (views::Textfield* field :
         {latitude_.get(), longitude_.get(), accuracy_.get()}) {
      show_row(field, custom_location);
      field->SetInvalid(enabled && !valid_location);
    }
    const bool block_local_ports = local_ports_->GetSelectedIndex() == 1u;
    const bool valid_exceptions =
        !block_local_ports ||
        fingerprint_settings::ParseLocalPortExceptions(
            base::UTF16ToUTF8(port_exceptions_->GetText()));
    show_row(port_exceptions_, block_local_ports);
    port_exceptions_->SetInvalid(enabled && !valid_exceptions);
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
    const auto proxy_error = profile_http_proxy::Parse(proxy_->GetText());
    proxy_->SetInvalid(!proxy_error.empty());
    can_accept_ = proxy_error.empty() && valid_timezone &&
                  (!enabled || (valid_ua && valid_screen && valid_location &&
                                valid_place && valid_exceptions));
    error_->SetText(
        !proxy_error.empty() ? proxy_error
        : can_accept_        ? u" "
        : !valid_timezone    ? u"Fingerprint tab: select a timezone search "
                            u"result, or System (default)."
        : !valid_ua ? u"Fingerprint tab: enter a User Agent, or choose Default."
        : !valid_place ? u"Select a Place search result, or clear Place to "
                         u"enter coordinates manually."
        : !valid_location
            ? u"Enter latitude (±90), longitude (±180), and accuracy (≥0 m)."
        : !valid_exceptions
            ? u"Use comma-separated ports or host:port pairs (1–65535)."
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

  base::WeakPtr<Profile> profile_;
  const bool is_new_profile_;
  bool proxy_changed_;
  bool detection_consent_ = false;
  std::unique_ptr<ProxyLocationRequest> detection_request_;
  std::optional<ProxyLocation> detected_location_;
  raw_ptr<views::MdTextButton> detect_ = nullptr;
  raw_ptr<views::View> detection_panel_ = nullptr;
  raw_ptr<views::Label> detection_text_ = nullptr;
  raw_ptr<views::MdTextButton> detection_continue_ = nullptr;
  raw_ptr<views::MdTextButton> detection_apply_ = nullptr;
  raw_ptr<views::MdTextButton> detection_cancel_ = nullptr;
  std::optional<base::DictValue> proxy_config_;
  raw_ptr<views::Textfield> proxy_ = nullptr;
  bool can_accept_ = true;
  raw_ptr<views::Label> error_ = nullptr;
  const std::vector<Language> languages_ = Languages();
  raw_ptr<views::Textfield> name_ = nullptr;
  raw_ptr<ProfileIconPicker> icon_picker_ = nullptr;
  raw_ptr<views::Checkbox> block_permissions_ = nullptr;
  raw_ptr<views::Checkbox> enabled_ = nullptr;
  raw_ptr<views::View> rows_ = nullptr;
  raw_ptr<views::Combobox> user_agent_mode_ = nullptr;
  raw_ptr<views::Textfield> user_agent_ = nullptr;
  raw_ptr<views::Combobox> language_ = nullptr;
  raw_ptr<SearchableProfilePicker> timezone_ = nullptr;
  raw_ptr<SearchableProfilePicker> place_ = nullptr;
  raw_ptr<views::Checkbox> also_timezone_ = nullptr;
  raw_ptr<views::MdTextButton> user_agent_random_ = nullptr;
  raw_ptr<views::Combobox> location_ = nullptr;
  raw_ptr<views::Textfield> latitude_ = nullptr;
  raw_ptr<views::Textfield> longitude_ = nullptr;
  raw_ptr<views::Textfield> accuracy_ = nullptr;
  raw_ptr<views::Combobox> media_devices_ = nullptr;
  raw_ptr<views::Combobox> local_ports_ = nullptr;
  raw_ptr<views::Textfield> port_exceptions_ = nullptr;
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
  base::WeakPtrFactory<ProfileDialogContents> weak_factory_{this};
};

void SaveProfile(base::WeakPtr<Profile> profile, ProfileDialogResult result) {
  if (!profile) {
    return;
  }
  if (result.proxy) {
    profile_http_proxy::Save(*profile, std::move(*result.proxy));
  }
  if (result.avatar_index) {
    profiles::SetDefaultProfileAvatarIndex(profile.get(), *result.avatar_index);
  }
  profile->GetPrefs()->SetDict(prefs::kFingerprintSettings,
                               std::move(result.fingerprint));
  auto* entry = g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetProfileAttributesWithPath(profile->GetPath());
  if (entry && !result.name.empty()) {
    entry->SetLocalProfileName(result.name, /*is_default_name=*/false);
  }
}

void OnProfileCreated(bool block_sensitive_permissions,
                      size_t avatar_index,
                      Profile* profile) {
  if (!profile) {
    return;
  }
  profiles::SetDefaultProfileAvatarIndex(profile, avatar_index);
  if (block_sensitive_permissions) {
    auto* settings = HostContentSettingsMapFactory::GetForProfile(profile);
    for (const auto type : {ContentSettingsType::MEDIASTREAM_CAMERA,
                            ContentSettingsType::MEDIASTREAM_MIC}) {
      settings->SetDefaultContentSetting(type, CONTENT_SETTING_BLOCK);
    }
    const auto geolocation_type =
        content_settings::GeolocationContentSettingsType();
    if (geolocation_type == ContentSettingsType::GEOLOCATION_WITH_OPTIONS) {
      settings->SetDefaultPermissionSetting(
          geolocation_type, GeolocationSetting{PermissionOption::kDenied,
                                               PermissionOption::kDenied});
    } else {
      settings->SetDefaultContentSetting(geolocation_type,
                                         CONTENT_SETTING_BLOCK);
    }
  }
  profiles::OpenBrowserWindowForProfile(
      /*callback=*/{}, /*always_create=*/false, /*is_new_profile=*/true,
      /*open_command_line_urls=*/false, profile);
  ProfilePicker::Hide();
}

void CreateProfile(ProfileDialogResult result) {
  auto& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  const std::u16string name =
      result.name.empty() ? storage.ChooseNameForNewProfile() : result.name;
  if (result.block_sensitive_permissions) {
    // Don't let the fingerprint location default mask this creation preset.
    result.fingerprint.Set("location", "block");
  }
  ProfileManager::CreateMultiProfileAsync(
      name, result.avatar_index.value(), /*is_hidden=*/false,
      base::BindOnce(&OnProfileCreated, result.block_sensitive_permissions,
                     result.avatar_index.value()),
      /*created_callback=*/{},
      base::BindOnce(
          [](base::DictValue fingerprint, base::DictValue proxy,
             PrefService* prefs) {
            prefs->SetDict(proxy_config::prefs::kProxy, std::move(proxy));
            prefs->SetDict(prefs::kFingerprintSettings, std::move(fingerprint));
          },
          std::move(result.fingerprint), std::move(result.proxy).value()));
}

void ShowProfileDialog(gfx::NativeWindow parent,
                       Profile* profile,
                       const std::u16string& name,
                       base::OnceCallback<void(ProfileDialogResult)> accept) {
  auto* parent_widget =
      parent ? views::Widget::GetWidgetForNativeWindow(parent) : nullptr;
  if (parent && !parent_widget) {
    return;
  }
  const bool is_new_profile = !profile;
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetTitle(is_new_profile ? u"New profile" : u"Edit profile");
  delegate->SetModalType(parent_widget ? ui::mojom::ModalType::kWindow
                                       : ui::mojom::ModalType::kNone);
  delegate->SetButtonLabel(ui::mojom::DialogButton::kOk,
                           is_new_profile ? u"Create" : u"Save");
  // Leave room for native window chrome, tabs, and the dialog button row.
  auto* screen = display::Screen::Get();
  const auto current = parent ? screen->GetDisplayNearestWindow(parent)
                              : screen->GetPrimaryDisplay();
  const int max_page_height =
      std::clamp(current.work_area().height() - 160, 100, 480);
  auto* contents =
      delegate->SetContentsView(std::make_unique<ProfileDialogContents>(
          profile, name, max_page_height, current.size()));
  delegate->SetAcceptCallbackWithClose(base::BindRepeating(
      &ProfileDialogContents::PrepareToAccept, base::Unretained(contents)));
  delegate->SetButtonEnabled(ui::mojom::DialogButton::kOk,
                             contents->can_accept());
  auto params = views::DialogDelegate::GetDialogWidgetInitParams(
      delegate.get(), gfx::NativeWindow(),
      parent_widget ? parent_widget->GetNativeView() : gfx::NativeView(),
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

void ShowEditFingerprintProfileDialog(gfx::NativeWindow parent,
                                      Profile& profile) {
  auto* entry = g_browser_process->profile_manager()
                    ->GetProfileAttributesStorage()
                    .GetProfileAttributesWithPath(profile.GetPath());
  ShowProfileDialog(parent, &profile,
                    entry ? entry->GetLocalProfileName() : std::u16string(),
                    base::BindOnce(&SaveProfile, profile.GetWeakPtr()));
}

void ShowNewFingerprintProfileDialog(gfx::NativeWindow parent) {
  auto& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  ShowProfileDialog(parent, /*profile=*/nullptr,
                    storage.ChooseNameForNewProfile(),
                    base::BindOnce(&CreateProfile));
}

}  // namespace profile_dialog

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/startup/profile_workspace_spike.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/net/profile_http_proxy.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/startup/fingerprint_profile_dialog.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/browser_tab_strip_controller.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace profile_workspace_spike {
namespace {

void AddBlankTab(BrowserWindowInterface* browser, bool foreground) {
  chrome::AddTabAt(browser, GURL(url::kAboutBlankURL), -1, foreground,
                   /*group=*/std::nullopt, /*pinned=*/false,
                   NavigateParams::WindowAction::kNoAction);
}

BrowserWindowInterface* CreateOwner(Profile& profile, int initial_tabs = 1) {
  BrowserWindowCreateParams params(profile, /*from_user_gesture=*/false);
  // Real Browser / tabs (including TabHelpers and extensions), but no stock
  // window is shown. Don't interfere with normal session restore in the spike.
  params.omit_from_session_restore = true;
  params.should_trigger_session_restore = false;
  auto* browser = CreateBrowserWindow(std::move(params));
  if (browser) {
    for (int i = 0; i < initial_tabs; ++i) {
      AddBlankTab(browser, /*foreground=*/i == 0);
    }
  }
  return browser;
}

// The visible strip mirrors its owner's tabs. Drag and menu commands that can
// create or move windows still require a BrowserWidget, so leave them off.
class WorkspaceTabStripController : public BrowserTabStripController {
 public:
  WorkspaceTabStripController(TabStripModel* model, BrowserView* browser_view)
      : BrowserTabStripController(model, browser_view) {}

  int HasAvailableDragActions() const override { return 0; }
  void ShowContextMenuForTab(Tab*,
                             const gfx::Point&,
                             ui::mojom::MenuSourceType) override {}
};

class ProfileGroupView : public views::View {
  METADATA_HEADER(ProfileGroupView, views::View)

 public:
  explicit ProfileGroupView(base::RepeatingClosure activate)
      : activate_(std::move(activate)) {}

  ~ProfileGroupView() override {
    if (tab_strip_) {
      tab_strip_->RemovePreTargetHandler(this);
    }
  }

  void ObserveTabClicks(TabStrip* tab_strip) {
    CHECK(!tab_strip_);
    tab_strip_ = tab_strip;
    tab_strip_->AddPreTargetHandler(this);
  }

  void OnMouseEvent(ui::MouseEvent* event) override {
    if (event->type() == ui::EventType::kMousePressed &&
        event->IsOnlyLeftMouseButton()) {
      activate_.Run();
    }
    views::View::OnMouseEvent(event);
  }

 private:
  base::RepeatingClosure activate_;
  raw_ptr<TabStrip> tab_strip_ = nullptr;
};

BEGIN_METADATA(ProfileGroupView)
END_METADATA

class WorkspaceView : public views::View,
                      public TabStripModelObserver,
                      public ui::SimpleMenuModel::Delegate {
 public:
  WorkspaceView(BrowserWindowInterface* first, BrowserWindowInterface* second)
      : owners_{{first, first->GetTabStripModel(),
                 ProfileLabel(*first->GetProfile())},
                {second, second->GetTabStripModel(),
                 ProfileLabel(*second->GetProfile())}} {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    strip_ = AddChildView(std::make_unique<views::View>());
    strip_->SetBackground(views::CreateSolidBackground(ui::kColorFrameActive));
    strip_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal,
        gfx::Insets::TLBR(6, 10, 0, 10), 12));
    profile_menu_button_ =
        strip_->AddChildView(std::make_unique<views::MdTextButton>(
            base::BindRepeating(&WorkspaceView::ShowProfileMenu,
                                base::Unretained(this)),
            u"Profiles ▾"));
    profile_menu_button_->SetAccessibleName(u"Workspace profiles");

    toolbar_host_ = AddChildView(std::make_unique<views::View>());
    toolbar_host_->SetBackground(views::CreateSolidBackground(kColorToolbar));
    toolbar_host_->SetLayoutManager(std::make_unique<views::FillLayout>());

    page_ = AddChildView(std::make_unique<views::WebView>());
    page_->set_is_primary_web_contents_for_window(true);
    layout->SetFlexForView(page_, 1);
    AddAccelerator(ui::Accelerator(ui::VKEY_W, ui::EF_COMMAND_DOWN));
    AddAccelerator(ui::Accelerator(ui::VKEY_T, ui::EF_COMMAND_DOWN));
    AddAccelerator(ui::Accelerator(ui::VKEY_L, ui::EF_COMMAND_DOWN));
    for (const Owner& owner : owners_) {
      owner.tabs->AddObserver(this);
    }
  }

  ~WorkspaceView() override { StopObservingAll(this); }

  void AddedToWidget() override {
    for (size_t i = 0; i < owners_.size(); ++i) {
      CreateGroup(i);
    }
    QueueUpdate();
    QueueRemainingProfiles();
  }

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override {
    switch (accelerator.key_code()) {
      case ui::VKEY_W:
        CloseActiveTab();
        return true;
      case ui::VKEY_T:
        OpenTab(owner_index_);
        return true;
      case ui::VKEY_L:
        if (toolbar_owner_) {
          toolbar_owner_->SetFocusToLocationBar(/*is_user_initiated=*/true);
        }
        return true;
      default:
        return false;
    }
  }

  void OnTabStripModelChanged(
      TabStripModel* tabs,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    QueueUpdate();
  }

  void OnTabStripModelDestroyed(TabStripModel* tabs) override {
    for (Owner& owner : owners_) {
      if (owner.tabs == tabs) {
        auto* group = owner.group.get();
        owner = {};
        if (group) {
          strip_->RemoveChildViewT(group);
        }
        break;
      }
    }
    QueueUpdate();
  }

  void ExecuteCommand(int command_id, int event_flags) override {
    if (command_id == kCreateProfileCommand) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&WorkspaceView::ShowNewProfileDialog,
                                    weak_factory_.GetWeakPtr()));
      return;
    }
    if (command_id == kEditProfileCommand) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&WorkspaceView::ShowEditProfileDialog,
                                    weak_factory_.GetWeakPtr()));
      return;
    }
    if (command_id == kLanguageSettingsCommand ||
        command_id == kSiteSettingsCommand ||
        command_id == kPrivacySettingsCommand) {
      if (auto* browser = owners_[owner_index_].browser.get()) {
        const auto* subpage = command_id == kLanguageSettingsCommand
                                  ? chrome::kLanguagesSubPage
                              : command_id == kSiteSettingsCommand
                                  ? chrome::kContentSettingsSubPage
                                  : chrome::kPrivacySubPage;
        chrome::ShowSettingsSubPage(browser, subpage);
      }
      return;
    }
    const auto index = static_cast<size_t>(command_id - kFirstProfileCommand);
    if (command_id >= kFirstProfileCommand && index < menu_paths_.size()) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&WorkspaceView::OpenProfile,
                         weak_factory_.GetWeakPtr(), menu_paths_[index]));
    }
  }

  void PrepareToClose() {
    weak_factory_.InvalidateWeakPtrs();
    profile_menu_runner_.reset();
    profile_menu_.reset();
    profile_menu_button_ = nullptr;
    StopObservingAll(this);
    page_->SetWebContents(nullptr);
    if (toolbar_owner_) {
      toolbar_owner_->SetWorkspaceToolbarHost(nullptr);
      toolbar_owner_.reset();
    }
    for (auto& owner : owners_) {
      if (owner.view) {
        owner.view->SetWorkspaceActivationCallback({});
      }
      owner = {};
    }
    strip_->RemoveAllChildViews();
  }

 private:
  struct Owner {
    raw_ptr<BrowserWindowInterface> browser = nullptr;
    raw_ptr<TabStripModel> tabs = nullptr;
    std::u16string label = {};
    raw_ptr<ProfileGroupView> group = nullptr;
    raw_ptr<TabStrip> native_tabs = nullptr;
    raw_ptr<views::MdTextButton> chip = nullptr;
    base::WeakPtr<BrowserView> view = {};
  };

  static std::u16string ProfileLabel(Profile& profile) {
    auto* entry = g_browser_process->profile_manager()
                      ->GetProfileAttributesStorage()
                      .GetProfileAttributesWithPath(profile.GetPath());
    return entry ? entry->GetLocalProfileName() : u"Profile";
  }

  // Every other saved profile is opened too, one at a time.
  void QueueRemainingProfiles() {
    const auto entries = g_browser_process->profile_manager()
                             ->GetProfileAttributesStorage()
                             .GetAllProfilesAttributesSortedForDisplay();
    for (const auto* entry : entries) {
      const bool open =
          std::ranges::any_of(owners_, [entry](const Owner& owner) {
            return owner.browser &&
                   owner.browser->GetProfile()->GetPath() == entry->GetPath();
          });
      if (!entry->IsOmitted() && !open) {
        startup_paths_.push_back(entry->GetPath());
      }
    }
    OpenNextStartupProfile();
  }

  void OpenNextStartupProfile() {
    if (startup_paths_.empty()) {
      ActivateOwnerWindow(0);
      return;
    }
    const base::FilePath path = startup_paths_.back();
    startup_paths_.pop_back();
    profile_loading_ = true;
    if (!g_browser_process->profile_manager()->LoadProfileByPath(
            path, /*incognito=*/false,
            base::BindOnce(&WorkspaceView::AttachStartupProfile,
                           weak_factory_.GetWeakPtr()))) {
      profile_loading_ = false;
      OpenNextStartupProfile();
    }
  }

  void AttachStartupProfile(Profile* profile) {
    AttachProfile(profile);
    OpenNextStartupProfile();
  }

  static constexpr int kCreateProfileCommand = 1;
  static constexpr int kEditProfileCommand = 2;
  static constexpr int kLanguageSettingsCommand = 3;
  static constexpr int kSiteSettingsCommand = 4;
  static constexpr int kPrivacySettingsCommand = 5;
  static constexpr int kFirstProfileCommand = 100;

  void ShowProfileMenu() {
    if (profile_menu_runner_ && profile_menu_runner_->IsRunning()) {
      return;
    }
    profile_menu_runner_.reset();
    profile_menu_ = std::make_unique<ui::SimpleMenuModel>(this);
    profile_menu_->AddItem(kCreateProfileCommand, u"New local profile…");
    profile_menu_->AddItem(kEditProfileCommand, u"Edit active profile…");
    profile_menu_->AddSeparator(ui::NORMAL_SEPARATOR);
    profile_menu_->AddItem(kLanguageSettingsCommand,
                           u"Languages — active profile");
    profile_menu_->AddItem(kSiteSettingsCommand,
                           u"Site permissions — active profile");
    profile_menu_->AddItem(kPrivacySettingsCommand,
                           u"Privacy settings — active profile");
    menu_paths_.clear();
    const auto entries = g_browser_process->profile_manager()
                             ->GetProfileAttributesStorage()
                             .GetAllProfilesAttributesSortedForDisplay();
    for (const auto* entry : entries) {
      if (entry->IsOmitted()) {
        continue;
      }
      if (menu_paths_.empty()) {
        profile_menu_->AddSeparator(ui::NORMAL_SEPARATOR);
      }
      profile_menu_->AddItem(kFirstProfileCommand + menu_paths_.size(),
                             entry->GetLocalProfileName());
      menu_paths_.push_back(entry->GetPath());
    }
    profile_menu_runner_ = std::make_unique<views::MenuRunner>(
        profile_menu_.get(), views::MenuRunner::NO_FLAGS);
    profile_menu_runner_->RunMenuAt(
        GetWidget(), nullptr, profile_menu_button_->GetBoundsInScreen(),
        views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
  }

  void ShowNewProfileDialog() {
    auto& storage =
        g_browser_process->profile_manager()->GetProfileAttributesStorage();
    ShowProfileDialog(GetWidget()->GetNativeWindow(), /*profile=*/nullptr,
                      storage.ChooseNameForNewProfile(),
                      base::BindOnce(&WorkspaceView::CreateProfile,
                                     weak_factory_.GetWeakPtr()));
  }

  void ShowEditProfileDialog() {
    auto* browser = owners_[owner_index_].browser.get();
    if (!browser) {
      return;
    }
    ShowProfileDialog(GetWidget()->GetNativeWindow(), browser->GetProfile(),
                      owners_[owner_index_].label,
                      base::BindOnce(&WorkspaceView::SaveProfile,
                                     weak_factory_.GetWeakPtr(), owner_index_));
  }

  void SaveProfile(size_t owner_index, ProfileDialogResult result) {
    auto& owner = owners_[owner_index];
    if (!owner.browser) {
      return;
    }
    Profile* profile = owner.browser->GetProfile();
    if (result.proxy) {
      profile_http_proxy::Save(*profile, std::move(*result.proxy));
    }
    profile->GetPrefs()->SetDict(prefs::kFingerprintSettings,
                                 std::move(result.fingerprint));
    auto* entry = g_browser_process->profile_manager()
                      ->GetProfileAttributesStorage()
                      .GetProfileAttributesWithPath(profile->GetPath());
    if (entry && !result.name.empty()) {
      entry->SetLocalProfileName(result.name, /*is_default_name=*/false);
      owner.label = result.name;
      SetGroupExpanded(owner_index, true);
    }
  }

  void CreateProfile(ProfileDialogResult result) {
    if (profile_loading_) {
      return;
    }
    profile_loading_ = true;
    auto& storage =
        g_browser_process->profile_manager()->GetProfileAttributesStorage();
    const std::u16string name = result.name.empty()
                                    ? storage.ChooseNameForNewProfile()
                                    : result.name;
    if (result.block_sensitive_permissions) {
      // Don't let the fingerprint location default mask this creation preset.
      result.fingerprint.Set("location", "block");
    }
    ProfileManager::CreateMultiProfileAsync(
        name, profiles::GetPlaceholderAvatarIndex(),
        /*is_hidden=*/false,
        base::BindOnce(&WorkspaceView::OnProfileCreated,
                       weak_factory_.GetWeakPtr(),
                       result.block_sensitive_permissions),
        /*created_callback=*/{},
        base::BindOnce(
            [](base::DictValue fingerprint, base::DictValue proxy,
               PrefService* prefs) {
              prefs->SetDict(proxy_config::prefs::kProxy, std::move(proxy));
              prefs->SetDict(prefs::kFingerprintSettings,
                             std::move(fingerprint));
            },
            std::move(result.fingerprint), std::move(result.proxy).value()));
  }

  void OnProfileCreated(bool block_sensitive_permissions, Profile* profile) {
    if (profile && block_sensitive_permissions) {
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
    AttachProfile(profile);
  }

  void OpenProfile(const base::FilePath& path) {
    if (profile_loading_) {
      return;
    }
    for (size_t i = 0; i < owners_.size(); ++i) {
      if (owners_[i].browser &&
          owners_[i].browser->GetProfile()->GetPath() == path) {
        ActivateOwnerWindow(i);
        return;
      }
    }
    profile_loading_ = true;
    if (!g_browser_process->profile_manager()->LoadProfileByPath(
            path, /*incognito=*/false,
            base::BindOnce(&WorkspaceView::AttachProfile,
                           weak_factory_.GetWeakPtr()))) {
      profile_loading_ = false;
    }
  }

  void AttachProfile(Profile* profile) {
    profile_loading_ = false;
    if (!profile || !profile->IsRegularProfile()) {
      LOG(ERROR) << "Workspace could not open the local profile";
      return;
    }
    auto* browser = CreateOwner(*profile);
    if (!browser) {
      return;
    }
    const auto i = owners_.size();
    auto* tabs = browser->GetTabStripModel();
    owners_.push_back({browser, tabs, ProfileLabel(*profile)});
    tabs->AddObserver(this);
    CreateGroup(i);
    ActivateOwnerWindow(i);
  }

  content::WebContents* ActiveContents() const {
    auto* model = owners_[owner_index_].tabs.get();
    return model ? model->GetActiveWebContents() : nullptr;
  }

  void OpenTab(size_t owner_index) {
    if (auto* browser = owners_[owner_index].browser.get()) {
      owner_index_ = owner_index;
      SetGroupExpanded(owner_index, true);
      AddBlankTab(browser, /*foreground=*/true);
      focus_address_ = true;
      QueueUpdate();
    }
  }

  void CloseActiveTab() {
    auto* model = owners_[owner_index_].tabs.get();
    if (!model || model->active_index() == TabStripModel::kNoTab) {
      return;
    }
    model->CloseWebContentsAt(model->active_index(),
                              TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  }

  void SelectOwner(size_t owner_index) {
    if (owners_[owner_index].tabs && owner_index_ != owner_index) {
      owner_index_ = owner_index;
      QueueUpdate();
    }
  }

  void ActivateOwnerWindow(size_t owner_index) {
    SelectOwner(owner_index);
    SetGroupExpanded(owner_index, true);
    GetWidget()->Activate();
  }

  void ToggleGroup(size_t owner_index) {
    if (const auto* native_tabs = owners_[owner_index].native_tabs.get()) {
      SetGroupExpanded(owner_index, !native_tabs->GetVisible());
    }
  }

  void SetGroupExpanded(size_t owner_index, bool expanded) {
    auto& owner = owners_[owner_index];
    if (!owner.native_tabs) {
      return;
    }
    owner.native_tabs->SetVisible(expanded);
    static_cast<views::BoxLayout*>(strip_->GetLayoutManager())
        ->SetFlexForView(owner.group, expanded ? 1 : 0);
    owner.chip->SetText((expanded ? u"▾ " : u"▸ ") + owner.label);
    if (expanded) {
      owner.chip->GetViewAccessibility().SetIsExpanded();
    } else {
      owner.chip->GetViewAccessibility().SetIsCollapsed();
    }
    strip_->InvalidateLayout();
  }

  void QueueUpdate() {
    if (update_queued_) {
      return;
    }
    update_queued_ = true;
    // Detach and attach the page only after the owner BrowserView has handled
    // its active-tab change.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&WorkspaceView::Update, weak_factory_.GetWeakPtr()));
  }

  void Update() {
    update_queued_ = false;
    if (!ActiveContents()) {
      for (size_t i = 0; i < owners_.size(); ++i) {
        if (owners_[i].tabs && owners_[i].tabs->GetActiveWebContents()) {
          owner_index_ = i;
          break;
        }
      }
    }
    auto* contents = ActiveContents();
    if (!contents) {
      // No owner has a tab left. Close the workspace, whose close callback
      // requests normal shutdown of this isolated Chromium instance.
      GetWidget()->Close();
      return;
    }
    const bool switched = page_->web_contents() != contents;
    if (switched) {
      page_->SetWebContents(nullptr);
      // Workspace is a presentation host, not a tab owner. Detach the
      // contents from its hidden stock view before attaching it here.
      auto* browser = owners_[owner_index_].browser.get();
      CHECK_EQ(contents->GetBrowserContext(), browser->GetProfile());
      if (auto* view = BrowserView::GetBrowserViewForBrowser(browser)) {
        auto* previous_host = view->GetActiveContentsWebView();
        if (previous_host->web_contents() == contents) {
          previous_host->SetWebContents(nullptr);
        }
      }
      page_->SetWebContents(contents);
    }

    const auto& active_view = owners_[owner_index_].view;
    if (toolbar_owner_.get() != active_view.get()) {
      if (toolbar_owner_) {
        toolbar_owner_->SetWorkspaceToolbarHost(nullptr);
      }
      toolbar_owner_ = active_view;
      if (toolbar_owner_) {
        toolbar_owner_->SetWorkspaceToolbarHost(toolbar_host_);
      }
    }
    for (size_t i = 0; i < owners_.size(); ++i) {
      if (auto* chip = owners_[i].chip.get()) {
        chip->SetStyle(i == owner_index_ ? ui::ButtonStyle::kTonal
                                         : ui::ButtonStyle::kDefault);
      }
    }
    if (std::exchange(focus_address_, false) && toolbar_owner_) {
      toolbar_owner_->SetFocusToLocationBar(/*is_user_initiated=*/true);
    }
  }

  void CreateGroup(size_t owner_index) {
    auto& owner = owners_[owner_index];
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(owner.browser);
    CHECK(browser_view);
    owner.view = browser_view->GetAsWeakPtr();
    browser_view->SetWorkspaceActivationCallback(
        base::BindRepeating(&WorkspaceView::ActivateOwnerWindow,
                            weak_factory_.GetWeakPtr(), owner_index));
    auto activate = base::BindRepeating(&WorkspaceView::SelectOwner,
                                        base::Unretained(this), owner_index);
    auto* group =
        strip_->AddChildView(std::make_unique<ProfileGroupView>(activate));
    owner.group = group;
    auto* group_layout =
        group->SetLayoutManager(std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 4));
    group_layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    constexpr std::array kAccents = {kColorTabGroupTabStripFrameActiveBlue,
                                     kColorTabGroupTabStripFrameActivePurple,
                                     kColorTabGroupTabStripFrameActiveGreen,
                                     kColorTabGroupTabStripFrameActiveOrange};
    const auto accent = kAccents[owner_index % kAccents.size()];
    group->SetBorder(
        views::CreateSolidSidedBorder(gfx::Insets::TLBR(0, 0, 2, 0), accent));
    owner.chip = group->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&WorkspaceView::ToggleGroup, base::Unretained(this),
                            owner_index),
        owner.label));
    owner.chip->SetCornerRadius(12);
    owner.chip->SetStrokeColorOverride(accent);

    auto controller =
        std::make_unique<WorkspaceTabStripController>(owner.tabs, browser_view);
    auto* controller_ptr = controller.get();
    auto tab_strip = std::make_unique<TabStrip>(std::move(controller), nullptr);
    tab_strip->Initialize();
    auto* native_tabs = group->AddChildView(std::move(tab_strip));
    owner.native_tabs = native_tabs;
    group->ObserveTabClicks(native_tabs);
    group_layout->SetFlexForView(native_tabs, 1);
    // InitFromModel lays out tabs before the workspace has its first bounds.
    // Provide a provisional width, then use the group's assigned width.
    native_tabs->SetAvailableWidthCallback(base::BindRepeating(
        [](const TabStrip* strip) {
          return strip->width() > 0 ? strip->width() : 380;
        },
        base::Unretained(native_tabs)));
    controller_ptr->InitFromModel(
        native_tabs, BrowserTabStripController::ModelUI::kSecondary);
    group
        ->AddChildView(std::make_unique<views::MdTextButton>(
            base::BindRepeating(&WorkspaceView::OpenTab, base::Unretained(this),
                                owner_index),
            u"+"))
        ->SetAccessibleName(owner.label + u" new tab");
    SetGroupExpanded(owner_index, true);
  }

  std::vector<Owner> owners_;
  size_t owner_index_ = 0;
  raw_ptr<views::View> strip_ = nullptr;
  raw_ptr<views::MdTextButton> profile_menu_button_ = nullptr;
  std::vector<base::FilePath> menu_paths_;
  std::vector<base::FilePath> startup_paths_;
  std::unique_ptr<ui::SimpleMenuModel> profile_menu_;
  std::unique_ptr<views::MenuRunner> profile_menu_runner_;
  bool profile_loading_ = false;
  raw_ptr<views::View> toolbar_host_ = nullptr;
  raw_ptr<views::WebView> page_ = nullptr;
  base::WeakPtr<BrowserView> toolbar_owner_;
  bool update_queued_ = false;
  bool focus_address_ = false;
  base::WeakPtrFactory<WorkspaceView> weak_factory_{this};
};

void ShowWorkspace(std::unique_ptr<ScopedKeepAlive> keep_alive,
                   Profile* first,
                   Profile* second) {
  if (!second || !second->IsRegularProfile() || second == first) {
    LOG(ERROR) << "Could not initialize the second workspace profile";
    return;
  }
  auto* first_owner = CreateOwner(*first);
  auto* second_owner = CreateOwner(*second);
  if (!first_owner || !second_owner) {
    LOG(ERROR) << "Could not initialize both workspace browsers";
    if (first_owner) {
      first_owner->GetWindow()->Close();
    }
    if (second_owner) {
      second_owner->GetWindow()->Close();
    }
    return;
  }
  auto delegate = std::make_unique<views::WidgetDelegate>();
  delegate->SetTitle(u"Profile Workspace Prototype — no real logins");
  delegate->SetCanResize(true);
  delegate->SetCanMaximize(true);
  auto* view = delegate->SetContentsView(
      std::make_unique<WorkspaceView>(first_owner, second_owner));
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(80, 80, 1160, 780);
  views::ScopedWidget::ShowSelfOwned(
      std::move(params), std::move(delegate),
      base::BindOnce(
          [](WorkspaceView* workspace, views::Widget::ClosedReason reason) {
            workspace->PrepareToClose();
            // The spike only runs under an explicit, separate user-data dir.
            // Close the hidden owner windows through normal Chrome shutdown.
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(&chrome::AttemptExit));
          },
          base::Unretained(view)));
}

}  // namespace

bool Start(Profile* first_profile) {
  if (!first_profile || !first_profile->IsRegularProfile()) {
    LOG(ERROR) << "Workspace prototype requires a regular startup profile";
    return false;
  }
  auto* manager = g_browser_process->profile_manager();
  const auto second_path =
      manager->user_data_dir().Append(FILE_PATH_LITERAL("Workspace Profile B"));
  if (first_profile->GetPath() == second_path) {
    LOG(ERROR) << "Choose Default as the startup profile for the workspace";
    return false;
  }
  manager->CreateProfileAsync(
      second_path, base::BindOnce(&ShowWorkspace,
                                  std::make_unique<ScopedKeepAlive>(
                                      KeepAliveOrigin::PROFILE_MANAGER,
                                      KeepAliveRestartOption::DISABLED),
                                  first_profile));
  return true;
}

}  // namespace profile_workspace_spike

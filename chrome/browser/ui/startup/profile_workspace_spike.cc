// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/startup/profile_workspace_spike.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "cc/paint/paint_flags.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/net/profile_http_proxy.h"
#include "chrome/browser/profiles/delete_profile_helper.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/startup/fingerprint_profile_dialog.h"
#include "chrome/browser/ui/startup/profile_workspace_colors.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/browser_tab_strip_controller.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/tab.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "chrome/common/chrome_constants.h"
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
#include "content/public/browser/web_contents_foreground_rendering.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/menu_source_utils.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/paint_recorder.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/paint_info.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace profile_workspace_spike {
namespace {

void AddBlankTab(BrowserWindowInterface* browser, bool foreground) {
  chrome::AddTabAt(browser, GURL(url::kAboutBlankURL), -1, foreground,
                   /*group=*/std::nullopt, /*pinned=*/false,
                   NavigateParams::WindowAction::kNoAction);
}

BrowserWindowInterface* CreateOwner(Profile& profile) {
  BrowserWindowCreateParams params(profile, /*from_user_gesture=*/false);
  // Workspace starts with empty tab strips, without restoring old sessions.
  params.omit_from_session_restore = true;
  params.should_trigger_session_restore = false;
  return CreateBrowserWindow(std::move(params));
}

// Stock drag and menu actions can create windows or detach WebContents. The
// workspace instead handles reorder-only mouse drags in WorkspaceTabStrip.
class WorkspaceTabStripController : public BrowserTabStripController {
 public:
  WorkspaceTabStripController(TabStripModel* model, BrowserView* browser_view)
      : BrowserTabStripController(model, browser_view) {}

  int HasAvailableDragActions() const override { return 0; }
  void ShowContextMenuForTab(Tab*,
                             const gfx::Point&,
                             ui::mojom::MenuSourceType) override {}
};

class WorkspaceTabStrip : public TabStrip {
 public:
  WorkspaceTabStrip(std::unique_ptr<TabStripController> controller,
                    TabStripModel* model,
                    base::RepeatingClosure activate)
      : TabStrip(std::move(controller), nullptr),
        model_(model),
        activate_(std::move(activate)) {}

  void SelectTab(Tab* tab, const ui::Event& event) override {
    // Tab normally selects on mouse down and again on mouse up. Delay plain
    // clicks until mouse up so a refused drag doesn't even switch profiles or
    // change the selected tab.
    if (IsPlainLeftPress(event)) {
      return;
    }
    activate_.Run();
    TabStrip::SelectTab(tab, event);
  }

  void MaybeStartDrag(TabSlotView* source,
                      const ui::LocatedEvent& event,
                      ui::ListSelectionModel original_selection) override {
    if (auto* tab = views::AsViewClass<Tab>(source);
        tab && IsPlainLeftPress(event)) {
      drag_.emplace(tab->tab_handle(), PointInStrip(source, event));
    }
  }

  Liveness ContinueDrag(views::View* view,
                        const ui::LocatedEvent& event) override {
    if (drag_) {
      const gfx::Point point = PointInStrip(view, event);
      drag_->started |= ExceededDragThreshold(point - drag_->origin);
      if (drag_->started) {
        UpdateDropTarget(point);
      }
    }
    return Liveness::kAlive;
  }

  void OnMouseEventInTab(views::View* source,
                         const ui::MouseEvent& event) override {
    TabStrip::OnMouseEventInTab(source, event);
    if (drag_ && drag_->started &&
        event.type() == ui::EventType::kMouseReleased) {
      UpdateDropTarget(PointInStrip(source, event));
    }
  }

  bool EndDrag(EndDragReason reason) override {
    auto drag = std::exchange(drag_, std::nullopt);
    if (!drag || !drag->started) {
      return false;
    }
    SchedulePaint();
    if (reason == EndDragReason::kComplete && drag->target) {
      const int from = model_->GetIndexOfTab(drag->source);
      const int to = model_->GetIndexOfTab(*drag->target);
      if (from != to && model_->ContainsIndex(from) &&
          model_->ContainsIndex(to)) {
        // Move within this one model. No detach/attach, no new Browser, and no
        // way for the target to belong to another BrowserContext.
        model_->MoveWebContentsAt(from, to, /*select_after_move=*/true);
        // As with inserts and removals, settle the secondary strip before the
        // workspace measures it. Its geometry must not depend on an animation
        // frame from the compositor when committing the drop.
        StopAnimating();
        InvalidateLayout();
        activate_.Run();
      }
    }
    return true;  // Don't treat a refused drop as a tab click.
  }

  void PaintChildren(const views::PaintInfo& paint_info) override {
    TabStrip::PaintChildren(paint_info);
    if (!drag_ || !drag_->target) {
      return;
    }
    const int from = model_->GetIndexOfTab(drag_->source);
    const int to = model_->GetIndexOfTab(*drag_->target);
    if (!IsValidModelIndex(from) || !IsValidModelIndex(to)) {
      return;
    }
    const gfx::Rect target =
        ConvertRectToTarget(tab_at(to), this, tab_at(to)->GetLocalBounds());
    const bool right_edge = (to > from) != base::i18n::IsRTL();
    const int x = right_edge ? target.right() - 2 : target.x();
    ui::PaintRecorder recorder(paint_info.context(),
                               paint_info.paint_recording_size(),
                               paint_info.paint_recording_scale_x(),
                               paint_info.paint_recording_scale_y(), nullptr);
    recorder.canvas()->FillRect(
        gfx::Rect(x, target.y() + 4, 2, target.height() - 8),
        GetColorProvider()->GetColor(ui::kColorSysPrimary));
  }

 private:
  struct Drag {
    tabs::TabHandle source;
    gfx::Point origin;
    bool started = false;
    std::optional<tabs::TabHandle> target = std::nullopt;
  };

  static bool IsPlainLeftPress(const ui::Event& event) {
    return event.type() == ui::EventType::kMousePressed &&
           event.AsMouseEvent()->IsOnlyLeftMouseButton() &&
           !(event.flags() &
             (ui::EF_SHIFT_DOWN | ui::EF_COMMAND_DOWN | ui::EF_CONTROL_DOWN |
              ui::EF_ALT_DOWN | ui::EF_FROM_TOUCH));
  }

  gfx::Point PointInStrip(views::View* source, const ui::LocatedEvent& event) {
    gfx::Point point = event.location();
    ConvertPointToTarget(source, this, &point);
    return point;
  }

  void UpdateDropTarget(const gfx::Point& point) {
    std::optional<tabs::TabHandle> target;
    const int from = model_->GetIndexOfTab(drag_->source);
    // Only consider rendered tabs in this strip. Native event hit testing
    // also considers tab overlap and interactive children (like close
    // buttons); a drop should use the visible tab bounds instead.
    if (model_->ContainsIndex(from) && GetLocalBounds().Contains(point) &&
        !model_->GetSplitForTab(from)) {
      int nearest = -1;
      int distance = width();
      for (int i = 0; i < GetTabCount(); ++i) {
        const auto* tab = tab_at(i);
        if (!tab->GetVisible() || tab->closing()) {
          continue;
        }
        const gfx::Rect bounds =
            ConvertRectToTarget(tab, this, tab->GetLocalBounds());
        const int offset = std::abs(bounds.CenterPoint().x() - point.x());
        if (bounds.Contains(point) && offset < distance) {
          nearest = i;
          distance = offset;
        }
      }
      if (nearest != from && model_->ContainsIndex(nearest) &&
          model_->IsTabPinned(from) == model_->IsTabPinned(nearest) &&
          model_->GetTabGroupForTab(from) == model_->GetTabGroupForTab(nearest) &&
          !model_->GetSplitForTab(nearest)) {
        target = tab_at(nearest)->tab_handle();
      }
    }
    if (drag_->target != target) {
      drag_->target = target;
      SchedulePaint();
    }
  }

  const raw_ptr<TabStripModel> model_;
  base::RepeatingClosure activate_;
  std::optional<Drag> drag_;
};

constexpr auto kShrinkToMinimum = views::MinimumFlexSizeRule::kScaleToMinimum;

ui::ColorId GroupAccent(const Profile& profile, size_t index) {
  const auto& key = profile.GetPrefs()->GetString(kWorkspaceColorPref);
  const auto choice =
      std::ranges::find(kWorkspaceColors, key, &WorkspaceColor::key);
  return choice == kWorkspaceColors.end()
             ? kWorkspaceColors[index % kWorkspaceColors.size()].accent
             : choice->accent;
}

std::unique_ptr<views::ImageButton> StripIconButton(
    views::Button::PressedCallback callback,
    const gfx::VectorIcon& icon) {
  auto button = views::CreateVectorImageButton(std::move(callback));
  views::SetImageFromVectorIconWithColor(
      button.get(), icon, 16,
      {kColorTabForegroundInactiveFrameActive, ui::kColorIconDisabled});
  button->SetPreferredSize(gfx::Size(24, 24));
  return button;
}

class ProfileGroupView : public views::View {
  METADATA_HEADER(ProfileGroupView, views::View)

 public:
  ProfileGroupView(const std::u16string& label,
                   ui::ColorId accent,
                   base::RepeatingClosure open_tab)
      : accent_(accent) {
    auto* layout = SetLayoutManager(std::make_unique<views::FlexLayout>());
    layout->SetCrossAxisAlignment(views::LayoutAlignment::kCenter)
        .SetMinimumCrossAxisSize(
            GetLayoutConstant(LayoutConstant::kTabStripHeight));
    SetProperty(views::kFlexBehaviorKey,
                views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                         kShrinkToMinimum));

    chip_ = AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&ProfileGroupView::ToggleExpanded,
                            base::Unretained(this)),
        label));
    chip_->SetStyle(ui::ButtonStyle::kText);
    chip_->SetAppearDisabledInInactiveWidget(false);
    chip_->SetMinSize(gfx::Size());
    chip_->SetCustomPadding(gfx::Insets::VH(2, 7));
    chip_->SetCornerRadius(5);
    plus_ = AddChildView(StripIconButton(std::move(open_tab), kAddIcon));
    SetLabel(label);
  }

  TabStrip* SetTabStrip(std::unique_ptr<TabStrip> tab_strip) {
    CHECK(!tab_strip_);
    tab_strip_ = AddChildViewAt(std::move(tab_strip), 1);
    tab_strip_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                 kShrinkToMinimum));
    chip_->GetViewAccessibility().SetIsExpanded();
    return tab_strip_;
  }

  TabStrip* tab_strip() { return tab_strip_; }

  void SetLabel(const std::u16string& label) {
    chip_->SetText(label);
    const std::u16string tooltip = label + u" new tab";
    plus_->SetTooltipText(tooltip);
    plus_->SetAccessibleName(tooltip);
  }

  void SetAccent(ui::ColorId accent) {
    accent_ = accent;
    UpdateChipColors();
    SchedulePaint();
  }

  void OnTabCountChanged() {
    // An animating TabStrip reports its current width, which in the workspace
    // was assigned for the old tab count. Settle before measuring preferred
    // widths again so the group can grow or shrink with its contents.
    tab_strip_->StopAnimating();
    tab_strip_->InvalidateLayout();
  }

  void SetActive(bool active) {
    if (std::exchange(active_, active) != active) {
      SchedulePaint();
    }
  }

  bool GetActive() const { return active_; }

  void SetExpanded(bool expanded) {
    if (tab_strip_->GetVisible() == expanded) {
      return;
    }
    tab_strip_->SetVisible(expanded);
    plus_->SetVisible(expanded);
    if (expanded) {
      chip_->GetViewAccessibility().SetIsExpanded();
    } else {
      chip_->GetViewAccessibility().SetIsCollapsed();
    }
    PreferredSizeChanged();
    GetWidget()->LayoutRootViewIfNecessary();
    SchedulePaint();
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    UpdateChipColors();
  }

  void PaintChildren(const views::PaintInfo& paint_info) override {
    views::View::PaintChildren(paint_info);
    if (!tab_strip_ || !tab_strip_->GetVisible()) {
      return;
    }

    ui::PaintRecorder recorder(paint_info.context(),
                               paint_info.paint_recording_size(),
                               paint_info.paint_recording_scale_x(),
                               paint_info.paint_recording_scale_y(), nullptr);
    auto* canvas = recorder.canvas();
    const SkColor color = GetColorProvider()->GetColor(accent_);
    constexpr int kLineThickness = 2;
    gfx::Rect span = chip_->GetMirroredBounds();
    span.Union(tab_strip_->GetMirroredBounds());
    canvas->FillRect(gfx::Rect(span.x(), height() - kLineThickness,
                               span.width(), kLineThickness),
                     color);

    const auto active_index = tab_strip_->GetActiveIndex();
    if (!active_ || !active_index) {
      return;
    }
    const auto* tab = tab_strip_->tab_at(*active_index);
    if (!tab->GetVisible()) {
      return;
    }
    // Reuse the native open-bottom border path so the tab and underline meet.
    // Profile groups span different models; they are not native tab groups.
    const gfx::Rect tab_bounds =
        ConvertRectToTarget(tab, this, tab->GetLocalBounds());
    canvas->ClipRect(gfx::Rect(span.x(), 0, span.width(), height()));
    canvas->Translate(tab_bounds.OffsetFromOrigin());
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(color);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(kLineThickness);
    canvas->DrawPath(tab->tab_style_views()->GetPath(
                         TabStyle::PathType::kBorder, canvas->image_scale(),
                         {.render_units = TabStyle::RenderUnits::kDips,
                          .should_paint_extension = false}),
                     flags);
  }

 private:
  void ToggleExpanded() { SetExpanded(!tab_strip_->GetVisible()); }

  void UpdateChipColors() {
    chip_->SetBgColorOverride(accent_);
    chip_->SetEnabledTextColors(color_utils::GetColorWithMaxContrast(
        GetColorProvider()->GetColor(accent_)));
  }

  ui::ColorId accent_;
  bool active_ = false;
  raw_ptr<views::MdTextButton> chip_ = nullptr;
  raw_ptr<TabStrip> tab_strip_ = nullptr;
  raw_ptr<views::ImageButton> plus_ = nullptr;
};

BEGIN_METADATA(ProfileGroupView)
ADD_READONLY_PROPERTY_METADATA(bool, Active)
END_METADATA

class WorkspaceView : public views::View,
                      public TabStripModelObserver,
                      public ui::SimpleMenuModel::Delegate {
 public:
  WorkspaceView(BrowserWindowInterface* first, BrowserWindowInterface* second)
      : owners_{{first, first->GetTabStripModel(),
                 ProfileLabel(*first->GetProfile())}} {
    if (second) {
      owners_.push_back({second, second->GetTabStripModel(),
                         ProfileLabel(*second->GetProfile())});
    }
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    strip_ = AddChildView(std::make_unique<views::View>());
    strip_->SetBackground(views::CreateSolidBackground(ui::kColorFrameActive));
    auto* strip_layout =
        strip_->SetLayoutManager(std::make_unique<views::FlexLayout>());
    strip_layout->SetCrossAxisAlignment(views::LayoutAlignment::kCenter)
        .SetInteriorMargin(gfx::Insets::VH(0, 4))
        .SetCollapseMargins(true)
        .SetDefault(views::kMarginsKey, gfx::Insets::VH(0, 4));
    profile_menu_button_ = strip_->AddChildView(
        StripIconButton(base::BindRepeating(&WorkspaceView::ShowProfileMenu,
                                            base::Unretained(this)),
                        kPeopleGroupOldIcon));
    profile_menu_button_->SetTooltipText(u"Workspace profiles");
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

  // The workspace tab strips are not owned by a BrowserView, so the browser
  // views' loading-animation timers never step them. Drive them here.
  void OnTabChanged(tabs::TabHandle tab, TabChangeType change_type) override {
    UpdateLoadingTimer();
  }

  void UpdateLoadingTimer() {
    const bool need = std::ranges::any_of(owners_, [](const Owner& owner) {
      return owner.tabs && owner.tabs->TabsNeedLoadingUI();
    });
    if (need && !loading_timer_.IsRunning()) {
      loading_start_ = base::TimeTicks::Now();
      loading_timer_.Start(FROM_HERE, base::Milliseconds(30), this,
                           &WorkspaceView::StepLoading);
    } else if (!need) {
      loading_timer_.Stop();
    }
  }

  void StepLoading() {
    const base::TimeDelta elapsed = base::TimeTicks::Now() - loading_start_;
    for (auto& owner : owners_) {
      if (owner.group && owner.group->tab_strip()) {
        owner.group->tab_strip()->UpdateLoadingAnimations(elapsed);
      }
    }
    UpdateLoadingTimer();
  }

  void OnTabStripModelChanged(
      TabStripModel* tabs,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (change.type() == TabStripModelChange::kRemoved) {
      tab_removed_ = true;
      for (const auto& tab : change.GetRemove()->contents) {
        if (tab.remove_reason == TabRemovedReason::kInsertedIntoOtherTabStrip) {
          content::SetWebContentsForegroundRendering(*tab.contents, false);
        }
      }
    } else if (change.type() == TabStripModelChange::kReplaced) {
      content::SetWebContentsForegroundRendering(
          *change.GetReplace()->old_contents, false);
    }
    if (change.type() == TabStripModelChange::kInserted ||
        change.type() == TabStripModelChange::kRemoved) {
      for (auto& owner : owners_) {
        if (owner.tabs == tabs) {
          owner.tab_count_changed = true;
          break;
        }
      }
    }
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

  bool IsCommandIdEnabled(int command_id) const override {
    if (command_id != kDeleteProfileCommand) {
      return true;
    }
    auto* browser = owners_[owner_index_].browser.get();
    return browser && CanDeleteProfile(browser->GetProfile()->GetPath());
  }

  void ExecuteCommand(int command_id, int event_flags) override {
    if (command_id == kDeleteProfileCommand) {
      if (const auto* browser = owners_[owner_index_].browser.get()) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(&WorkspaceView::ConfirmDeleteProfile,
                                      weak_factory_.GetWeakPtr(),
                                      browser->GetProfile()->GetPath()));
      }
      return;
    }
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
      SetOwnerForegroundRendering(owner, false);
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
    base::WeakPtr<BrowserView> view = {};
    bool tab_count_changed = false;
  };

  static void SetOwnerForegroundRendering(const Owner& owner, bool enabled) {
    if (!owner.tabs) {
      return;
    }
    for (int index = 0; index < owner.tabs->count(); ++index) {
      auto* contents = owner.tabs->GetWebContentsAt(index);
      if (!enabled || !contents->WasDiscarded()) {
        content::SetWebContentsForegroundRendering(*contents, enabled);
      }
    }
  }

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
      if (IsSavedProfile(entry) && !open) {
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
    g_browser_process->profile_manager()->LoadProfileByPath(
        path, /*incognito=*/false,
        base::BindOnce(&WorkspaceView::AttachStartupProfile,
                       weak_factory_.GetWeakPtr()));
  }

  void AttachStartupProfile(Profile* profile) {
    AttachProfile(/*add_blank_tab=*/false, profile);
    OpenNextStartupProfile();
  }

  static constexpr int kCreateProfileCommand = 1;
  static constexpr int kEditProfileCommand = 2;
  static constexpr int kLanguageSettingsCommand = 3;
  static constexpr int kSiteSettingsCommand = 4;
  static constexpr int kPrivacySettingsCommand = 5;
  static constexpr int kDeleteProfileCommand = 6;
  static constexpr int kFirstProfileCommand = 100;

  void ShowProfileMenu(const ui::Event& event) {
    if (profile_menu_runner_ && profile_menu_runner_->IsRunning()) {
      return;
    }
    profile_menu_runner_.reset();
    profile_menu_ = std::make_unique<ui::SimpleMenuModel>(this);
    profile_menu_->AddItem(kCreateProfileCommand, u"New local profile…");
    profile_menu_->AddItem(kEditProfileCommand, u"Edit active profile…");
    profile_menu_->AddItem(kDeleteProfileCommand, u"Delete active profile…");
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
      if (!IsSavedProfile(entry)) {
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
        views::MenuAnchorPosition::kTopLeft,
        ui::GetMenuSourceTypeForEvent(event));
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

  static bool IsSavedProfile(const ProfileAttributesEntry* entry) {
    return entry && !entry->IsOmitted() && !entry->IsEphemeral() &&
           !IsProfileDirectoryPendingDeletion(entry->GetPath());
  }

  base::FilePath DeletionFallback(const base::FilePath& path) const {
    auto& storage =
        g_browser_process->profile_manager()->GetProfileAttributesStorage();
    for (const Owner& owner : owners_) {
      if (owner.browser && owner.tabs->GetActiveWebContents()) {
        const auto& candidate = owner.browser->GetProfile()->GetPath();
        if (candidate != path &&
            IsSavedProfile(storage.GetProfileAttributesWithPath(candidate))) {
          return candidate;
        }
      }
    }
    for (auto* entry : storage.GetAllProfilesAttributesSortedForDisplay()) {
      if (entry->GetPath() != path && IsSavedProfile(entry)) {
        return entry->GetPath();
      }
    }
    return {};
  }

  bool CanDeleteProfile(const base::FilePath& path) const {
    auto* manager = g_browser_process->profile_manager();
    return !profile_loading_ && profiles::IsMultipleProfilesEnabled() &&
           manager->IsAllowedProfilePath(path) &&
           IsSavedProfile(manager->GetProfileAttributesStorage()
                              .GetProfileAttributesWithPath(path)) &&
           !DeletionFallback(path).empty();
  }

  void ConfirmDeleteProfile(const base::FilePath& path) {
    if (!CanDeleteProfile(path)) {
      return;
    }
    auto* entry = g_browser_process->profile_manager()
                      ->GetProfileAttributesStorage()
                      .GetProfileAttributesWithPath(path);
    auto delegate = std::make_unique<views::DialogDelegate>();
    delegate->SetTitle(u"Delete profile?");
    delegate->SetModalType(ui::mojom::ModalType::kWindow);
    delegate->SetDefaultButton(
        static_cast<int>(ui::mojom::DialogButton::kCancel));
    delegate->SetButtonLabel(ui::mojom::DialogButton::kOk, u"Delete");
    auto label = std::make_unique<views::Label>(
        u"Close all tabs for “" + entry->GetLocalProfileName() +
        u"” and permanently delete its local profile directory? Finish any "
        u"active downloads before deleting.");
    label->SetMultiLine(true);
    label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    label->SetBorder(views::CreateEmptyBorder(gfx::Insets(16)));
    label->SetMaximumWidth(400);
    delegate->SetContentsView(std::move(label));
    auto params = views::DialogDelegate::GetDialogWidgetInitParams(
        delegate.get(), gfx::NativeWindow(), GetWidget()->GetNativeView(),
        gfx::Rect());
    params.delegate = nullptr;
    views::ScopedWidget::ShowSelfOwned(
        std::move(params), std::move(delegate),
        base::BindOnce(
            [](base::WeakPtr<WorkspaceView> workspace, base::FilePath path,
               views::Widget::ClosedReason reason) {
              if (workspace &&
                  reason == views::Widget::ClosedReason::kAcceptButtonClicked) {
                workspace->ValidateDeletionPath(path);
              }
            },
            weak_factory_.GetWeakPtr(), path));
  }

  void ValidateDeletionPath(const base::FilePath& path) {
    if (!CanDeleteProfile(path)) {
      return;
    }
    profile_loading_ = true;
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(
            [](const base::FilePath& path) {
              base::FilePath directory;
              base::FilePath parent;
              return !base::IsLink(path) &&
                     base::NormalizeFilePath(path, &directory) &&
                     base::NormalizeFilePath(path.DirName(), &parent) &&
                     directory.DirName() == parent;
            },
            path),
        base::BindOnce(&WorkspaceView::EnsureDeletionFallback,
                       weak_factory_.GetWeakPtr(), path));
  }

  void EnsureDeletionFallback(const base::FilePath& path, bool is_safe) {
    profile_loading_ = false;
    if (!is_safe || !CanDeleteProfile(path)) {
      return;
    }
    const auto fallback = DeletionFallback(path);
    for (const Owner& owner : owners_) {
      if (owner.browser && owner.tabs->GetActiveWebContents() &&
          owner.browser->GetProfile()->GetPath() == fallback) {
        DeleteProfile(path);
        return;
      }
    }
    // The other saved profiles may have no open tabs. Reopen one before the
    // normal deletion helper closes the target's owners.
    profile_loading_ = true;
    g_browser_process->profile_manager()->LoadProfileByPath(
        fallback, /*incognito=*/false,
        base::BindOnce(&WorkspaceView::AttachDeletionFallback,
                       weak_factory_.GetWeakPtr(), path));
  }

  void AttachDeletionFallback(const base::FilePath& path, Profile* fallback) {
    AttachProfile(/*add_blank_tab=*/true, fallback);
    if (fallback &&
        std::ranges::any_of(owners_, [fallback](const Owner& owner) {
          return owner.browser && owner.browser->GetProfile() == fallback &&
                 owner.tabs->GetActiveWebContents();
        })) {
      DeleteProfile(path);
    }
  }

  void DeleteProfile(const base::FilePath& path) {
    if (!CanDeleteProfile(path)) {
      return;
    }
    // Chromium handles beforeunload, closes the owning browsers and removes
    // the profile. Group teardown follows model destruction, not acceptance.
    g_browser_process->profile_manager()
        ->GetDeleteProfileHelper()
        .MaybeScheduleProfileForDeletion(
            path, base::DoNothing(),
            ProfileMetrics::DELETE_PROFILE_USER_MANAGER,
            ProfileDeletionScope::kDirectoryOnly);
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
    profile->GetPrefs()->SetString(kWorkspaceColorPref, result.workspace_color);
    owner.group->SetAccent(GroupAccent(*profile, owner_index));
    auto* entry = g_browser_process->profile_manager()
                      ->GetProfileAttributesStorage()
                      .GetProfileAttributesWithPath(profile->GetPath());
    if (entry && !result.name.empty()) {
      entry->SetLocalProfileName(result.name, /*is_default_name=*/false);
      owner.label = result.name;
      owner.group->SetLabel(owner.label);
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
               const std::string& workspace_color, PrefService* prefs) {
              prefs->SetDict(proxy_config::prefs::kProxy, std::move(proxy));
              prefs->SetDict(prefs::kFingerprintSettings,
                             std::move(fingerprint));
              prefs->SetString(kWorkspaceColorPref, workspace_color);
            },
            std::move(result.fingerprint), std::move(result.proxy).value(),
            std::move(result.workspace_color)));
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
    AttachProfile(/*add_blank_tab=*/true, profile);
  }

  void OpenProfile(const base::FilePath& path) {
    auto* manager = g_browser_process->profile_manager();
    if (profile_loading_ ||
        !IsSavedProfile(
            manager->GetProfileAttributesStorage().GetProfileAttributesWithPath(
                path))) {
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
    manager->LoadProfileByPath(path, /*incognito=*/false,
                               base::BindOnce(&WorkspaceView::AttachProfile,
                                              weak_factory_.GetWeakPtr(),
                                              /*add_blank_tab=*/true));
  }

  void AttachProfile(bool add_blank_tab, Profile* profile) {
    profile_loading_ = false;
    if (!profile || !profile->IsRegularProfile()) {
      LOG(ERROR) << "Workspace could not open the local profile";
      return;
    }
    for (size_t i = 0; i < owners_.size(); ++i) {
      if (owners_[i].browser && owners_[i].browser->GetProfile() == profile) {
        if (add_blank_tab && owners_[i].tabs->empty()) {
          AddBlankTab(owners_[i].browser, /*foreground=*/true);
        }
        ActivateOwnerWindow(i);
        return;
      }
    }
    auto* browser = CreateOwner(*profile);
    if (!browser) {
      return;
    }
    if (add_blank_tab) {
      AddBlankTab(browser, /*foreground=*/true);
    }
    const auto i = owners_.size();
    auto* tabs = browser->GetTabStripModel();
    owners_.push_back({browser, tabs, ProfileLabel(*profile)});
    tabs->AddObserver(this);
    CreateGroup(i);
    if (add_blank_tab) {
      ActivateOwnerWindow(i);
    }
  }

  content::WebContents* ActiveContents() const {
    auto* model = owners_[owner_index_].tabs.get();
    return model ? model->GetActiveWebContents() : nullptr;
  }

  void OpenTab(size_t owner_index) {
    if (auto* browser = owners_[owner_index].browser.get()) {
      owner_index_ = owner_index;
      owners_[owner_index].group->SetExpanded(true);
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
    if (auto* group = owners_[owner_index].group.get()) {
      group->SetExpanded(true);
    }
    GetWidget()->Activate();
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
    if (enable_foreground_rendering_) {
      for (const auto& owner : owners_) {
        SetOwnerForegroundRendering(owner, true);
      }
    }
    if (!ActiveContents()) {
      for (size_t i = 0; i < owners_.size(); ++i) {
        if (owners_[i].tabs && owners_[i].tabs->GetActiveWebContents()) {
          owner_index_ = i;
          break;
        }
      }
    }
    auto* contents = ActiveContents();
    if (std::exchange(tab_removed_, false) && !contents) {
      // An empty workspace is valid at startup, but closing the last tab
      // still exits through the workspace close callback.
      GetWidget()->Close();
      return;
    }
    if (page_->web_contents() != contents) {
      page_->SetWebContents(nullptr);
      if (contents) {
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
    }

    const auto active_view = contents ? owners_[owner_index_].view : nullptr;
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
      auto& owner = owners_[i];
      if (owner.group) {
        if (std::exchange(owner.tab_count_changed, false)) {
          owner.group->OnTabCountChanged();
        }
        owner.group->SetActive(i == owner_index_);
      }
    }
    GetWidget()->LayoutRootViewIfNecessary();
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
    auto* group = strip_->AddChildView(std::make_unique<ProfileGroupView>(
        owner.label, GroupAccent(*owner.browser->GetProfile(), owner_index),
        base::BindRepeating(&WorkspaceView::OpenTab, base::Unretained(this),
                            owner_index)));
    owner.group = group;
    // Keep Default directly after the profile menu, even if Chromium loaded
    // another profile first. Owner indices still follow creation order.
    if (owner.browser->GetProfile()->GetPath().BaseName().MaybeAsASCII() ==
        chrome::kInitialProfile) {
      strip_->ReorderChildView(group, 1);
    }

    auto controller =
        std::make_unique<WorkspaceTabStripController>(owner.tabs, browser_view);
    auto* controller_ptr = controller.get();
    auto tab_strip = std::make_unique<WorkspaceTabStrip>(
        std::move(controller), owner.tabs,
        base::BindRepeating(&WorkspaceView::SelectOwner,
                            weak_factory_.GetWeakPtr(), owner_index));
    tab_strip->Initialize();
    auto* native_tabs = group->SetTabStrip(std::move(tab_strip));
    // InitFromModel lays out tabs before the workspace has its first bounds.
    // Provide a provisional width, then use the group's assigned width.
    native_tabs->SetAvailableWidthCallback(base::BindRepeating(
        [](const TabStrip* strip) {
          return strip->width() > 0 ? strip->width() : 380;
        },
        base::Unretained(native_tabs)));
    controller_ptr->InitFromModel(
        native_tabs, BrowserTabStripController::ModelUI::kSecondary);
  }

  base::RepeatingTimer loading_timer_;
  base::TimeTicks loading_start_;
  std::vector<Owner> owners_;
  const bool enable_foreground_rendering_ =
      !base::CommandLine::ForCurrentProcess()->HasSwitch(
          "disable-workspace-foreground-rendering");
  size_t owner_index_ = 0;
  raw_ptr<views::View> strip_ = nullptr;
  raw_ptr<views::ImageButton> profile_menu_button_ = nullptr;
  std::vector<base::FilePath> menu_paths_;
  std::vector<base::FilePath> startup_paths_;
  std::unique_ptr<ui::SimpleMenuModel> profile_menu_;
  std::unique_ptr<views::MenuRunner> profile_menu_runner_;
  bool profile_loading_ = false;
  raw_ptr<views::View> toolbar_host_ = nullptr;
  raw_ptr<views::WebView> page_ = nullptr;
  base::WeakPtr<BrowserView> toolbar_owner_;
  bool update_queued_ = false;
  bool tab_removed_ = false;
  bool focus_address_ = false;
  base::WeakPtrFactory<WorkspaceView> weak_factory_{this};
};

void ShowWorkspace(std::unique_ptr<ScopedKeepAlive> keep_alive,
                   Profile* first,
                   Profile* second) {
  auto* first_owner = CreateOwner(*first);
  if (!first_owner) {
    LOG(ERROR) << "Could not initialize the workspace browser";
    return;
  }
  auto* second_owner = second && second != first && second->IsRegularProfile()
                           ? CreateOwner(*second)
                           : nullptr;
  g_browser_process->local_state()->SetBoolean(kInitializedPref, true);
  auto delegate = std::make_unique<views::WidgetDelegate>();
  delegate->SetTitle(u"Profile Workspace");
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
  auto* manager = g_browser_process->profile_manager();
  if (!first_profile || !first_profile->IsRegularProfile()) {
    // Without --profile-directory Chromium may start in the profile picker
    // (System profile). The workspace is the picker, so use the last profile.
    first_profile =
        manager->GetProfile(manager->GetLastUsedProfileDir());
  }
  if (!first_profile || !first_profile->IsRegularProfile()) {
    LOG(ERROR) << "Workspace prototype requires a regular startup profile";
    return false;
  }
  auto keep_alive = std::make_unique<ScopedKeepAlive>(
      KeepAliveOrigin::PROFILE_MANAGER, KeepAliveRestartOption::DISABLED);
  const auto second_path =
      manager->user_data_dir().Append(FILE_PATH_LITERAL("Workspace Profile B"));
  const auto entries =
      manager->GetProfileAttributesStorage().GetAllProfilesAttributes();
  if (!g_browser_process->local_state()->GetBoolean(kInitializedPref) &&
      first_profile->GetPath() != second_path &&
      std::ranges::none_of(entries, [first_profile](const auto* entry) {
        return !entry->IsOmitted() &&
               entry->GetPath() != first_profile->GetPath();
      })) {
    manager->CreateProfileAsync(
        second_path,
        base::BindOnce(&ShowWorkspace, std::move(keep_alive), first_profile));
  } else {
    ShowWorkspace(std::move(keep_alive), first_profile, /*second=*/nullptr);
  }
  return true;
}

}  // namespace profile_workspace_spike

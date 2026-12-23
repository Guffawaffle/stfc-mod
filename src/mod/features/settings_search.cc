// One search field for the current game category or the Mod Settings root.
// Only the panel's result list changes. The game retains its tree and callbacks.
#include "game/settings_search.h"
#include "features/features.h"
#include "features/search_focus.h"
#include "game/ui.h"
#include "settings/game_settings_search.h"
#include "settings/input_release.h"
#include "settings/maintenance_pages.h"
#include "settings/native_choice_drawer.h"
#include "settings/native_controls.h"
#include "shortcuts.h"
#include <algorithm>
#include <spdlog/spdlog.h>
#include <thread>
#include <unity/application.h>
#include <unity/input.h>

namespace
{
using namespace mod_settings;
using namespace mod_settings::native;
struct PendingSearchInput {
  il2cpp::GcHandle      row;
  PageVisitToken        visit;
  std::uint64_t         revision;
  std::function<void()> open;
};
struct NativeSearchState {
  SettingsSearchSurface  surface;
  Shortcut::CaptureToken capture = 0;
  InputRelease           release;
  PageVisitToken         visit = 0, attempted = 0;
  std::uint64_t          revision = 0;
  std::thread::id        thread;
  std::optional<PendingSearchInput> pending;
  bool                              game = false;
  GameSearchPanel                   game_panel;
  std::string                       game_query;
  il2cpp::GcHandle                  mod_result;
  bool                   active = false, closing = false, opening = false;
};
NativeSearchState& NativeSearch()
{
  static auto* state = new NativeSearchState;
  return *state;
}
bool SearchThread()
{ return NativeSearch().active && NativeSearch().thread == std::this_thread::get_id(); }
bool SearchDelivery()
{
  return std::ranges::any_of(FeatureInstallations(), [](const auto& feature) {
    return feature.name && std::string_view(feature.name) == "NativeSettingsSearch" && feature.frame_ready;
  });
}
bool RootSearchVisit(SettingsPageController*& controller, SettingsContainerContext*& context, PageVisitToken& token)
{
  std::string_view page;
  const auto       pages = NativeSettingsPages();
  if (CurrentSettingsPage(controller, context, page)) {
    if (pages.empty() || page != pages.front().id)
      return false;
    token = CurrentPageVisit();
  } else {
    SettingsContainerContext* mod_root = nullptr;
    token                              = CurrentGameSettingsPage(controller, context, mod_root);
  }
  return token != 0;
}
bool SearchVisitCurrent(PageVisitToken token)
{
  if (!NativeSearch().game)
    return IsPageVisitCurrent(token);
  SettingsPageController*   owner = nullptr;
  SettingsContainerContext *page = nullptr, *mod_root = nullptr;
  return token && CurrentGameSettingsPage(owner, page, mod_root) == token;
}

struct GameSearchHost {
  bool                          mod_match = false;
  std::vector<il2cpp::GcHandle> roots;

  std::optional<std::vector<SettingsOptionContext*>> Children(SettingsOptionContext* row)
  {
    auto* page     = row->As<SettingsContainerContext>();
    auto  children = page ? settings_pages_binding::Children(page) : std::nullopt;
    if (!children)
      return std::nullopt;
    std::vector<SettingsOptionContext*> items;
    for (auto& child : *children) {
      items.push_back(child.Get<SettingsOptionContext>());
      roots.push_back(std::move(child));
    }
    return items;
  }

  std::optional<GameSearchOption> Read(SettingsOptionContext* row, SettingsOptionContext* parent, bool match)
  {
    GameSearchOption option{GameOptionState::Visible, row->Is<SettingsContainerContext>(), {}, {}};
    if (parent) {
      const auto actual = settings_pages_binding::Parent(row);
      const auto state  = row->TryCall<"get_OptionState", GameOptionState>();
      if (!actual || actual.value != parent || !state)
        return std::nullopt;
      option.state = state.value;
    }
    if (!match || option.state == GameOptionState::Hidden)
      return option;
    const auto observed = row->TryCall<"get_LabelContext", LocaleTextContext*>();
    auto       label    = il2cpp::GcHandle::Strong(observed ? observed.value : nullptr);
    if (label) {
      const auto id = label.Get<LocaleTextContext>()->TryCall<"get_Identifier", Il2CppString*>();
      if (id && id.value)
        option.identifier = il2cpp::ToUtf8(id.value);
      if (auto* text = LocaleUtilities::Localize(label.Get<LocaleTextContext>()))
        option.label = il2cpp::ToUtf8(text);
    }
    return option;
  }

  bool ModMatches(std::string_view query)
  {
    mod_match = HasModSettingsMatch(query);
    return mod_match;
  }
};

bool FilterGamePage(PageVisitToken token, std::string query, bool restoring = false)
{
  SettingsPageController*   owner = nullptr;
  SettingsContainerContext *page = nullptr, *mod_root = nullptr;
  if (!token || CurrentGameSettingsPage(owner, page, mod_root) != token)
    return false;
  auto controller = il2cpp::GcHandle::Strong(owner);
  auto scope      = il2cpp::GcHandle::Strong(page);
  auto mod        = il2cpp::GcHandle::Strong(mod_root);
  if (!controller || !scope || !mod)
    return false;
  GameSearchHost host;
  auto           rows    = GameSearchRows<SettingsOptionContext>(host, page, mod_root, query);
  auto&          state   = NativeSearch();
  const auto     current = [&] {
    return (restoring ? !state.surface.object : state.visit == token) && state.game && !state.closing
           && SearchVisitCurrent(token);
  };
  if (!rows || !current())
    return false;
  const auto bind = [&] { return BindPageRows(owner, page, *rows) == PageBindResult::Bound && current(); };
  if (restoring)
    return bind();
  if (!state.game_panel.Bind(token, query, bind))
    return false;
  state.game_query = std::move(query);
  state.mod_result.Reset();
  if (host.mod_match)
    state.mod_result = il2cpp::GcHandle::Weak(mod_root);
  return true;
}
void CleanupSearch()
{
  auto& state = NativeSearch();
  if (!state.surface.Destroy())
    return;
  if (state.capture) {
    Shortcut::ReleaseCapture(state.capture);
    state.capture = 0;
  }
  if (!Shortcut::CaptureBlocksShortcuts() && state.surface.navigation.RestoreInput()) {
    state.closing = false;
    state.visit   = 0;
  }
}
void CloseSearch()
{
  auto& state   = NativeSearch();
  state.pending.reset();
  state.game_query.clear();
  state.mod_result.Reset();
  state.closing = true;
  if (state.opening)
    return;
  try {
    CleanupSearch();
  } catch (...) {
  }
}
void DeliverPendingSearchInput(NativeSearchState& state)
{
  if (!state.pending)
    return;
  const auto visit    = state.pending->visit;
  const auto revision = state.pending->revision;
  auto       row_hold = il2cpp::GcHandle::Strong(state.pending->row.Get());
  auto*      row      = row_hold.Get<SettingsOptionContext>();
  const auto current  = [&] {
    return state.pending && state.pending->visit == visit && state.pending->revision == revision
           && state.pending->row.Get() == row;
  };
  if (TextEntryActive() || !unity::Application::isFocused() || state.surface.Focused()
      || revision != SettingsSearchRevision() || !CanUseSettingsControlRow(row, visit)
      || InlineSettingsSearchLocation(row, visit).empty()) {
    if (current())
      state.pending.reset();
    return;
  }
  if (!current() || state.capture || Shortcut::CaptureBlocksShortcuts() || state.surface.navigation.HasInputHold())
    return;
  auto open = std::move(state.pending->open);
  state.pending.reset();
  open(); // The original callback qualifies its exact widget and token again before opening.
}
void ArmSearchInput()
{
  auto& state = NativeSearch();
  if (state.capture && Shortcut::CaptureOwnedBy(state.capture))
    return;
  if (Shortcut::CaptureBlocksShortcuts())
    return;
  auto owner = il2cpp::GcHandle::Strong(state.surface.controller.Get());
  if (!owner)
    throw std::runtime_error("native search owner unavailable");
  auto* back    = owner.Get<SettingsPageController>()->Field<"_backButtonViewController", SettingsEditorBack*>();
  state.capture = Shortcut::ClaimCapture();
  state.release.Hold();
  state.surface.navigation.HoldInput(back);
}
bool OpenSearch(SettingsPageController* controller, PageVisitToken token)
{
  auto& state = NativeSearch();
  if (!SearchThread() || !SearchDelivery() || state.opening || state.closing || state.surface.object
      || TextEntryActive())
    return false;
  auto owner = il2cpp::GcHandle::Strong(controller);
  state.game = !IsPageVisitCurrent(token);
  if (!owner || !SearchVisitCurrent(token))
    return false;
  state.attempted = token;
  state.visit     = token;
  state.opening   = true;
  try {
    state.surface.Build(controller, state.game ? state.game_query : SettingsSearchQuery());
    state.opening = false;
    if (state.closing || !SearchVisitCurrent(token))
      throw std::runtime_error("native search page changed");
    state.revision = state.game ? 0 : SettingsSearchRevision();
    return true;
  } catch (...) {
    state.opening = false;
    CloseSearch();
    if (state.game)
      return false;
    SetSettingsSearchQuery({});
    SetSettingsSearchError("The native search field could not open. Reopen Settings to try again.");
    return false;
  }
}
void SearchPageVisit(SettingsPageController* controller, SettingsContainerContext* context, std::string_view page,
                     PageVisitToken token, bool entering)
{
  if (!SearchThread())
    return;
  const auto pages = NativeSettingsPages();
  if (pages.empty() || page != pages.front().id)
    return;
  if (!entering) {
    CloseSearch();
    return;
  }
  auto& state = NativeSearch();
  if (state.game && state.surface.object) {
    if (state.mod_result.Get() == context && state.surface.controller.Get() == controller)
      SetSettingsSearchQuery(state.game_query);
    CloseSearch();
  }
  OpenSearch(controller, token);
}
void NativeSearchFrame()
{
  auto& state = NativeSearch();
  if (!SearchThread())
    return;
  try {
    if (state.closing) {
      CleanupSearch();
      return;
    }
    SettingsPageController*   controller = nullptr;
    SettingsContainerContext* context    = nullptr;
    PageVisitToken            token      = 0;
    if (!RootSearchVisit(controller, context, token)) {
      if (state.surface.object || state.capture || state.surface.navigation.HasInputHold())
        CloseSearch();
      return;
    }
    if (state.surface.object && state.visit != token) {
      CloseSearch();
      return;
    }
    if (!state.surface.object && !state.game_panel.Recover(token, [&] {
          if (!FilterGamePage(token, {}, true))
            return false;
          state.attempted = 0;
          return true;
        }))
      return;
    if (!state.surface.object && state.attempted != token)
      OpenSearch(controller, token);
    if (!state.surface.object || !SearchVisitCurrent(state.visit) || TextEntryActive()) {
      state.pending.reset();
      return;
    }
    state.surface.UpdateLayout();
    if (!unity::Application::isFocused()) {
      state.pending.reset();
      state.release.Tick(false, false);
      return; // Keep field/query while unfocused; input ownership waits too.
    }
    unity::Key::Poll();
    if (state.game) {
      const auto query = state.surface.Read();
      if (query != state.game_query && !FilterGamePage(token, query))
        throw std::runtime_error("game settings filter unavailable");
    } else if (state.revision != SettingsSearchRevision()) {
      state.surface.Write(SettingsSearchQuery());
      state.revision = SettingsSearchRevision();
    } else {
      const auto query = state.surface.Read();
      if (query != SettingsSearchQuery()) {
        SetSettingsSearchQuery(query);
        state.revision = SettingsSearchRevision();
      }
    }
    if (state.surface.Focused()) {
      ArmSearchInput();
      state.release.Hold();
      if (state.capture && Shortcut::CaptureOwnedBy(state.capture) && unity::Key::Down(unity::KeyCode::Escape)) {
        unity::Key::ClearInputFocus();
        Shortcut::ReleaseCapture(state.capture);
        state.capture = 0;
      }
    } else if (state.capture && state.release.Tick(true, unity::Input::anyKey())) {
      // Keep the search-only action allowance through pointer-up. Releasing capture on blur can disable the
      // result button between its pointer-down and click callbacks. Gameplay still waits for the shared drain.
      Shortcut::ReleaseCapture(state.capture);
      state.capture = 0;
    }
    if (!state.capture && !Shortcut::CaptureBlocksShortcuts())
      state.surface.navigation.RestoreInput();
    DeliverPendingSearchInput(state);
  } catch (...) {
    CloseSearch();
    if (state.game)
      return;
    SetSettingsSearchQuery({});
    SetSettingsSearchError("Search became unavailable; normal Settings navigation was restored.");
  }
}
bool InstallNativeSearch()
{
  if (!SettingsSearchSurface::Available() || NativeSettingsPages().empty())
    return false;
  auto& state  = NativeSearch();
  state.thread = std::this_thread::get_id();
  state.active = RegisterPageVisitObserver(SearchPageVisit);
  return state.active;
}
} // namespace

bool mod_settings::native::SettingsSearchAvailable()
{ return SearchThread() && SearchDelivery(); }
bool mod_settings::native::FocusSettingsSearch()
{
  if (!SettingsSearchAvailable() || TextEntryActive() || Shortcut::CaptureBlocksShortcuts()
      || !unity::Application::isFocused())
    return false;
  auto&                     state      = NativeSearch();
  SettingsPageController*   controller = nullptr;
  SettingsContainerContext* context    = nullptr;
  PageVisitToken            token      = 0;
  if (!RootSearchVisit(controller, context, token) || state.visit != token
      || state.surface.controller.Get() != controller || state.opening || state.closing || state.pending
      || ChoiceDrawerActive(token))
    return false;
  try {
    const auto current = [&] {
      return search_focus::Settled(SectionID::GameSettings) && !ChoiceDrawerActive(token) && !TextEntryActive()
             && state.visit == token && state.surface.CanFocus() && SearchVisitCurrent(token);
    };
    if (!current() || !state.surface.Focus(current) || !SearchVisitCurrent(token))
      return false;
    ArmSearchInput();
    return true;
  } catch (...) {
    CloseSearch();
    return false;
  }
}
bool mod_settings::native::AllowsSettingsSearchAction(std::string_view id)
{
  if (!SearchThread() || (id != kSettingsSearchResultsId && id != "community_mod.search.focus"))
    return false;
  auto& state = NativeSearch();
  return !state.closing && state.surface.object && state.capture && Shortcut::CaptureOwnedBy(state.capture)
         && IsPageVisitCurrent(state.visit) && !TextEntryActive();
}
bool mod_settings::native::RunAfterSettingsSearchInput(SettingsOptionContext* row, PageVisitToken visit,
                                                       std::function<void()> open)
{
  if (!open || !CanUseSettingsControlRow(row, visit) || PageRefreshInProgress())
    return false;
  auto&      state = NativeSearch();
  const bool owns_input =
      SearchThread() && !state.closing && state.visit == visit && state.surface.object
      && (state.capture ? Shortcut::CaptureOwnedBy(state.capture) : state.surface.navigation.HasInputHold());
  if (!owns_input && !Shortcut::CaptureBlocksShortcuts()) {
    open();
    return true;
  }
  if (!owns_input || TextEntryActive() || state.pending || !unity::Application::isFocused()
      || InlineSettingsSearchLocation(row, visit).empty())
    return false;
  auto handle = il2cpp::GcHandle::Weak(row);
  if (!handle)
    return false;
  state.pending.emplace(PendingSearchInput{std::move(handle), visit, SettingsSearchRevision(), std::move(open)});
  unity::Key::ClearInputFocus();
  return true;
}
const Feature kNativeSettingsSearch{"NativeSettingsSearch", &Config::Patches::nativesettingshooks, InstallNativeSearch,
                                    NativeSearchFrame};

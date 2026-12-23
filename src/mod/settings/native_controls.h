#pragma once

#include "page_catalog.h"
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace il2cpp
{
struct Object;
}
struct SettingsSectionDirector;
struct SettingsContext;
struct SettingsContainerContext;
struct SettingsOptionContext;
struct SettingsPageController;
struct TextLocalizer;
namespace mod_settings
{
struct TextEntryRequest;
}
namespace mod_settings::native
{
// The native AddGeneralSettings hook has one terminal owner; page restoration appends through this seam.
using PageAppender = void (*)(SettingsSectionDirector*, SettingsContext*);
bool RegisterPageAppender(PageAppender appender);
using BooleanResolver = BooleanSetting* (*)(SettingsOptionContext*);
using PageInvalidator = void (*)();
bool RegisterBooleanResolver(BooleanResolver resolver);
bool RegisterPageInvalidator(PageInvalidator invalidator);
bool AppendBooleanRow(SettingsSectionDirector* director, SettingsContext* context, SettingsContainerContext* parent,
                      BooleanSetting& setting);
BooleanSetting* OwnedBooleanSetting(SettingsOptionContext* context);

enum class PageItemKind : std::size_t { Choice, Slider, Action, Count };
struct PageItemIdentity {
  std::string id; // Canonical catalog setting ID, not a native label or a choice's individual row ID.
  std::size_t index   = 0;
  bool        visible = true;
};
using PageItemAppender = bool (*)(SettingsSectionDirector*, SettingsContext*, SettingsContainerContext*,
                                  const PageCatalog::Item&);
using PageItemResolver = std::optional<PageItemIdentity> (*)(SettingsOptionContext*);
// Each control family owns its native callback/widget hooks. Register before NativeSettingsPages installation.
// Appending runs off-screen; false aborts publication of that tree. Resolvers must prove callback ownership.
bool RegisterPageItemAdapter(PageItemKind kind, PageItemAppender append, PageItemResolver resolve,
                             PageInvalidator invalidate = nullptr);
// Change observers request a later refresh; never rebind/release the requesting row within its own setter.
void RequestPageRefresh();
using PageVisitToken = uint64_t;
PageVisitToken                   CurrentPageVisit();
bool                             IsPageVisitCurrent(PageVisitToken token);
std::optional<PageCatalog::Item> SettingItemForRow(SettingsOptionContext* row, PageVisitToken visit);
bool OpenTextEntryOnRow(TextEntryRequest request, il2cpp::Object* widget, TextLocalizer* label, PageVisitToken visit);
std::string InlineSettingsSearchLocation(SettingsOptionContext* row, PageVisitToken visit);
inline void PrefixSettingsSearchLocation(std::string& label, SettingsOptionContext* row, PageVisitToken visit)
{
  if (auto location = InlineSettingsSearchLocation(row, visit); !location.empty())
    label = location + ": " + label;
}
bool        CanUseSettingsControlRow(SettingsOptionContext* row, PageVisitToken visit);
bool        RunAfterSettingsSearchInput(SettingsOptionContext* row, PageVisitToken visit, std::function<void()> open);
inline constexpr float kInlineHelpSize = 1.2f, kInlineHelpGap = .4f; // Multiples of the setting label's font size.
void                   ShowInlineSettingHelp(il2cpp::Object* widget, SettingsOptionContext* row, TextLocalizer* label);
bool                   PageRefreshInProgress();
using PageVisitObserver = void (*)(SettingsPageController*, SettingsContainerContext*, std::string_view, PageVisitToken,
                                   bool entering);
bool                               RegisterPageVisitObserver(PageVisitObserver observer);
std::span<const PageCatalog::Page> NativeSettingsPages();
// A game page can host a search field but never grants access to a mod control.
PageVisitToken CurrentGameSettingsPage(SettingsPageController*& controller, SettingsContainerContext*& context,
                                       SettingsContainerContext*& mod_root);
bool CurrentSettingsPage(SettingsPageController*& controller, SettingsContainerContext*& context,
                         std::string_view& page);
// Deferred until the native row callback has returned; targets remain within the same published tree.
bool QueueSettingsPage(std::string_view page, std::string_view item, bool return_to_current = false);
// Open the native Settings screen and select a published Mod Settings page once its controller is ready.
bool CanOpenSettingsPage(std::string_view page);
bool OpenSettingsPage(std::string_view page);
bool SettingsSearchAvailable();
bool FocusSettingsSearch();
bool AllowsSettingsSearchAction(std::string_view id);
enum class PageBindResult { Bound, Unavailable, Stale };
PageBindResult BindPageRows(SettingsPageController* controller, SettingsContainerContext* expected,
                            std::span<SettingsOptionContext* const> rows);
} // namespace mod_settings::native

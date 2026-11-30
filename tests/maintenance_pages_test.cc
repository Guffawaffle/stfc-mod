#include "settings/maintenance_pages.h"
#include "settings/native_controls.h"
#include "settings/text_entry.h"
#include <cstdlib>
#include <filesystem>
#include <iostream>

namespace
{
bool                                          save_failure = false, editor_available = true, save_enabled = true;
unsigned                                      refreshes = 0, path_reads = 0;
std::string                                   opened_page, opened_item;
std::optional<mod_settings::TextEntryRequest> editor;
void                                          Check(bool value, const char* message)
{
  if (!value) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}
mod_settings::ActionSetting& Action(const std::vector<mod_settings::PageCatalog::Page>& pages, std::string_view id)
{
  for (const auto& page : pages)
    for (auto* action : page.Controls<mod_settings::ActionSetting>())
      if (action->id() == id)
        return *action;
  std::cerr << "Missing action: " << id << '\n';
  std::exit(1);
}
} // namespace
namespace runtime_config
{
bool HasSaveFailures() noexcept
{ return save_failure; }
bool SavingEnabled() noexcept
{ return save_enabled; }
bool CanSaveSetting(const char* section, const char* key) noexcept
{
  return save_enabled
         || (section && key && std::string_view(section) == "control" && std::string_view(key) == "save_settings");
}
} // namespace runtime_config
namespace File
{
const std::string& Config()
{
  static const std::string path = "/fixture/profiles/catalog/settings.toml";
  return path;
}
std::filesystem::path Path(std::string_view name, bool create)
{
  Check(!create, "configuration help never creates or moves a settings location");
  ++path_reads;
  return name;
}
} // namespace File
namespace mod_settings
{
bool OpenTextEntry(TextEntryRequest request)
{
  if (!editor_available)
    return false;
  editor = std::move(request);
  return true;
}
void CloseTextEntry()
{ editor.reset(); }
bool TextEntryActive()
{ return bool(editor); }
namespace native
{
  void RequestPageRefresh()
  { ++refreshes; }
  bool QueueSettingsPage(std::string_view page, std::string_view item, bool returning)
  {
    Check(returning, "search result requests the same-context Back return");
    opened_page = page;
    opened_item = item;
    return true;
  }
} // namespace native
} // namespace mod_settings

int main()
{
  using namespace mod_settings;
  unsigned              reads = 0, writes = 0, saves = 0;
  bool                  live = true;
  float                 zoom = 15.f;
  SaveStatus            boolean_save, number_save;
  ValueDefinition<bool> toggle_definition{"toggle", "Camera toggle",
                                          [&] {
                                            ++reads;
                                            return ReadResult::Known(live, 1);
                                          },
                                          [&](bool value, uint64_t) {
                                            ++writes;
                                            live = value;
                                            return ApplyResult::Applied;
                                          }};
  toggle_definition.metadata      = {"ui", "toggle", "Camera controls"};
  toggle_definition.default_value = false;
  toggle_definition.persist       = [&](bool) {
    ++saves;
    boolean_save.state = SaveState::Pending;
  };
  toggle_definition.save_status = [&](bool) { return boolean_save; };
  BooleanSetting         toggle(std::move(toggle_definition));
  ValueDefinition<float> number_definition{"zoom", "Zoom speed",
                                           [&] {
                                             ++reads;
                                             return ValueReadResult<float>::Known(zoom, 1);
                                           },
                                           [&](float value, uint64_t) {
                                             ++writes;
                                             zoom = value;
                                             return ApplyResult::Applied;
                                           }};
  number_definition.metadata      = {"graphics", "zoom_speed", "Camera zoom rate", "ratio"};
  number_definition.default_value = 2.f;
  number_definition.persist       = [&](float) {
    ++saves;
    number_save.state = SaveState::Pending;
  };
  number_definition.save_status = [&](float) { return number_save; };
  ValueSetting<float>   canonical(number_definition);
  SliderSetting         slider(std::move(number_definition), 0, 10, .1f, [] { return true; });
  unsigned              mode_saves = 0;
  SaveStatus            mode_save{SaveState::Failed};
  ValueDefinition<bool> mode_definition{"save_mode", "Save changes to TOML",
                                        [] { return ReadResult::Known(save_enabled, 1); },
                                        [](bool value, uint64_t) {
                                          save_enabled = value;
                                          return ApplyResult::Applied;
                                        }};
  mode_definition.metadata      = {"control", "save_settings", "Save future setting changes to TOML."};
  mode_definition.default_value = true;
  mode_definition.persist       = [&](bool) {
    ++mode_saves;
    mode_save.state = SaveState::Pending;
  };
  mode_definition.save_status = [&](bool) { return mode_save; };
  BooleanSetting mode(std::move(mode_definition));
  ActionSetting  exact{"zoom.exact", "Zoom speed",
                       [](std::size_t) { return ActionSetting::Presentation{"Zoom speed", "Edit", ""}; },
                       [](std::size_t) {}};
  exact.metadata      = &canonical.metadata();
  exact.prepare_reset = [&] { return PrepareReset(canonical); };
  exact.retry         = [&] { canonical.RetrySave(canonical.Observe()); };
  exact.status        = [&] { return canonical.status_text(); };
  exact.default_label = [] { return "2"; };
  exact.save_status   = [&] { return canonical.save_status(); };
  PageCatalog catalog("community_mod.settings", "Mod Settings");
  catalog.AddPage("camera", "Camera", "community_mod.settings");
  catalog.AddPage("empty", "Empty", "community_mod.settings");
  catalog.AddPage("community_mod.advanced", "Advanced & Configuration", "community_mod.settings");
  catalog.AddBoolean("community_mod.settings", mode);
  catalog.AddBoolean("camera", toggle);
  catalog.AddSlider("camera", slider);
  catalog.AddAction("camera", exact);
  RegisterMaintenanceTools(catalog);
  RegisterMaintenanceTools(catalog);
  Check(reads == 0 && writes == 0 && saves == 0 && path_reads == 0,
        "registration indexes metadata without reading settings, preferences, files or routes");
  auto pages = catalog.Build();
  Check(std::ranges::find(pages, "empty", &PageCatalog::Page::id) == pages.end(),
        "failure notices do not resurrect empty pages");
  AppendMaintenanceNotices(pages);
  auto&      save_notice   = Action(pages, "community_mod.save_notice");
  const auto normal_notice = save_notice.Read(0);
  Check(normal_notice.visible && !normal_notice.actionable()
            && normal_notice.label.find("Saving enabled") != std::string::npos
            && normal_notice.label.find("<color=") != std::string::npos
            && normal_notice.label.find("All changes saved") == std::string::npos,
        "the normal mode notice is explicit, tinted and noninteractive without claiming every value was saved");
  for (const auto& page : pages) {
    const auto* first = page.items.empty() ? nullptr : std::get_if<ActionSetting*>(&page.items.front());
    Check(first && *first == &save_notice && (*first)->Read(0).visible,
          "the same mode notice leads every surviving Mod Settings page");
  }
  const auto defaults = std::ranges::find(pages, "camera.defaults", &PageCatalog::Page::id);
  Check(defaults != pages.end() && defaults->items.size() == 6,
        "maintenance deduplicates slider/exact metadata and adds one real save notice after pruning");
  auto& reset = Action(pages, "camera.defaults.reset");
  reset.invoke(0);
  Check(editor && editor->read_only && writes == 0 && saves == 0,
        "page Reset prepares a confirmation without applying");
  zoom = 8.f;
  Check(!editor->commit("") && writes == 0 && saves == 0,
        "all reset plans are revalidated before any mutation when one captured setting changed");
  CloseTextEntry();
  reset.invoke(0);
  Check(editor && editor->commit("") && !live && zoom == 2 && writes == 2 && saves == 2,
        "available page reset applies the canonical full-range models and their existing save policies");
  CloseTextEntry();
  number_save.state = SaveState::Failed;
  auto& retry       = Action(pages, "camera.defaults.graphics.zoom_speed.retry");
  Check(retry.Read(0).visible, "failed persistence exposes an explicit real retry command");
  retry.invoke(0);
  Check(writes == 2 && saves == 3 && number_save.state == SaveState::Pending,
        "Retry resubmits the current canonical value without an extra feature mutation");
  number_save.state = SaveState::SessionOnly;
  save_enabled      = false;
  reset.invoke(0);
  Check(editor && editor->help.find("Changes follow the current saving mode") != std::string::npos
            && editor->help.find("Each change is saved to TOML") == std::string::npos,
        "session-mode Reset confirmation describes the save policy without promising a disk write");
  CloseTextEntry();
  const auto temporary_retry = retry.Read(0);
  auto&      mode_retry      = Action(pages, "community_mod.settings.defaults.control.save_settings.retry");
  Check(temporary_retry.visible && !temporary_retry.actionable() && mode_retry.Read(0).actionable() && writes == 2
            && saves == 3,
        "session mode disables explicit saves of temporary values while the save switch can retry its own choice");
  retry.invoke(0);
  Check(writes == 2 && saves == 3 && number_save.state == SaveState::SessionOnly,
        "a previously admitted save callback rechecks the current mode before invoking persistence");
  mode_retry.invoke(0);
  Check(mode_saves == 1 && mode_save.state == SaveState::Pending && !save_enabled && writes == 2 && saves == 3,
        "the switch's own retry uses its existing canonical persistence operation while saving is off");
  save_enabled = true;
  Check(retry.Read(0).actionable() && number_save.state == SaveState::SessionOnly && writes == 2 && saves == 3,
        "reenabling saving permits an explicit retry without silently saving or relabeling the temporary value");
  number_save.state = SaveState::Pending;
  editor_available  = false;
  reset.invoke(0);
  Check(!editor && reset.Read(0).value.find("could not open") != std::string::npos && writes == 2,
        "unavailable native dialogs expose failure instead of claiming reset success");

  Check(std::ranges::none_of(pages.front().Controls<ActionSetting>(),
                             [](const auto* action) { return action->id() == "community_mod.search.focus"; }),
        "root navigation has no redundant Search row beside the native header field");
  SetSettingsSearchQuery("graphics.zoom_speed");
  auto& results = Action(pages, "community_mod.search.results");
  Check(results.Count() == 2 && results.Read(1).value == "graphics.zoom_speed",
        "search indexes exact TOML names and deduplicates one setting's two representations");
  Check(!FilterMaintenanceSearch(pages.front(), "camera")
            && FilterMaintenanceSearch(pages.front(), "community_mod.search.results")
            && FilterMaintenanceSearch(pages.front(), "community_mod.save_notice"),
        "active root search preserves the mode notice and result commands beside the native ownership tree");
  results.invoke(1);
  Check(opened_page == "camera" && opened_item == "zoom", "the actual result queues its canonical page/item target");
  results.invoke(0);
  Check(SettingsSearchQuery().empty() && results.Count() == 0 && FilterMaintenanceSearch(pages.front(), "camera"),
        "Clear restores normal navigation without changing settings");
  for (const std::string codepoint :
       {std::string("\xc3\xa9"), std::string("\xe2\x82\xac"), std::string("\xf0\x9f\x98\x80")}) {
    // These fit the native 128-character limit but their UTF-8 bytes exceed it.
    const auto text = std::string(SettingsSearch::QueryLimit - (codepoint.size() == 4 ? 2 : 1), 'a') + codepoint;
    SetSettingsSearchQuery(text);
    Check(SettingsSearchQuery() == text, "Back/reopen retains complete native UTF-8 input, not a byte prefix");
    const auto revision = SettingsSearchRevision();
    SetSettingsSearchQuery(text);
    Check(SettingsSearchRevision() == revision, "unchanged native query does not manufacture a new revision");
  }
  SetSettingsSearchQuery(std::string(SettingsSearch::QueryLimit, 'a'));
  Check(SettingsSearchQuery() == std::string(SettingsSearch::QueryLimit, 'a'), "ASCII query budget is unchanged");
  SetSettingsSearchQuery({});
  SetSettingsSearchError("The native search field could not open. Reopen Settings to try again.");
  Check(results.Count() == 1 && results.Read(0).label == "Search unavailable"
            && results.Read(0).value.find("Reopen Settings") != std::string::npos && results.Read(0).button == "Dismiss"
            && FilterMaintenanceSearch(pages.front(), "camera"),
        "header creation failures remain visible beside normal categories without a permanent Search row");
  const auto refresh_before_dismiss = refreshes;
  results.invoke(0);
  Check(results.Count() == 0 && refreshes > refresh_before_dismiss && SettingsSearchQuery().empty(),
        "Dismiss clears an empty-query search failure and refreshes the page");
  save_failure             = true;
  const auto failed_notice = save_notice.Read(0);
  Check(failed_notice.visible && !failed_notice.actionable()
            && (failed_notice.label + failed_notice.value).find("not saved") != std::string::npos,
        "the normal mode notice preserves actual save failures without offering a fake action");
  save_enabled                       = false;
  const auto temporary_failed_notice = save_notice.Read(0);
  Check(temporary_failed_notice.visible && !temporary_failed_notice.actionable()
            && temporary_failed_notice.label.find("Session only") != std::string::npos
            && (temporary_failed_notice.label + temporary_failed_notice.value).find("not saved") != std::string::npos,
        "session-only mode does not conceal a save failure already recorded by the owner");
  save_failure                = false;
  const auto temporary_notice = save_notice.Read(0);
  Check(temporary_notice.visible && !temporary_notice.actionable()
            && temporary_notice.label.find("Session only") != std::string::npos
            && temporary_notice.label.find("changes won't be saved") != std::string::npos
            && temporary_notice.label.find("<color=") != std::string::npos
            && temporary_notice.label != normal_notice.label,
        "temporary mode has distinct tint and explicit text so its meaning never depends on color alone");
  save_enabled               = true;
  const auto restored_notice = save_notice.Read(0);
  Check(restored_notice.visible && !restored_notice.actionable()
            && restored_notice.label.find("Saving enabled") != std::string::npos
            && restored_notice.label.find("All changes saved") == std::string::npos && writes == 2 && saves == 3,
        "returning to save mode restores the mode cue without silently saving prior experiments");
  const auto location = Action(pages, "community_mod.configuration.location").Read(0);
  Check(location.value.find("/fixture/profiles/catalog/settings.toml") != std::string::npos && path_reads == 1,
        "configuration help reads only the launch's existing scoped path on explicit presentation");
  Check(writes == 2 && saves == 3 && refreshes != 0, "search/help/status presentation never silently writes settings");
  std::cout << "PASS actual maintenance/search catalog, canonical reset/retry, routing and failure presentation\n";
}

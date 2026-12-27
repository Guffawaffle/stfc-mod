#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace sync_settings
{
struct Draft;
}
namespace mod_settings
{
class ShortcutDialog;
struct TrackerAppearance;
// The owning setting captures its observed revision in commit. Validation has
// no side effects; a rejected/stale commit keeps the editor open for correction.
struct TextEntryRequest {
  std::string                                  title, value, help;
  std::function<std::string(std::string_view)> validate;
  std::function<bool(std::string_view)>        commit;
  std::function<void()>                        cancel;
  bool                                         read_only   = false;
  std::string                                  apply_label = "Apply";
  // Owned validation may complete without a text edit. No worker calls the UI.
  std::function<bool()>              validation_changed;
  bool                               native_dialog  = false;
  bool                               apply_on_enter = true;
  std::shared_ptr<ShortcutDialog>    shortcut;
  std::shared_ptr<TrackerAppearance> tracker;
  std::shared_ptr<sync_settings::Draft> sync;
  bool                                  Preview() const
  { return tracker || sync; }
};
#if defined(STFC_SETTINGS_TEXT_ENTRY_FIXTURE) || (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
bool OpenTextEntry(TextEntryRequest request);
void CloseTextEntry();
bool TextEntryActive();
bool NativePreviewAvailable();
#else
inline bool OpenTextEntry(TextEntryRequest)
{ return false; }
inline void CloseTextEntry() {}
inline bool TextEntryActive()
{ return false; }
inline bool NativePreviewAvailable()
{ return false; }
#endif
} // namespace mod_settings

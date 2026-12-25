#pragma once
#include <memory>
#include <string_view>

struct ModDialog;
namespace sync_settings
{
struct Draft;
}

// Button-only editors share the tracker's stock dialog, input capture, blur handling and page lifetime.
struct SettingsPreview {
  virtual ~SettingsPreview()              = default;
  virtual bool Click(std::string_view id) = 0;
  virtual bool ReadControls()             = 0;
  // Return true when a footer click navigated inside the preview instead of closing it.
  virtual bool Navigate(bool)
  { return false; }
  virtual bool DismissPicker()
  { return false; }
  virtual void Status(std::string_view error) = 0;
};
std::shared_ptr<SettingsPreview> ConfigureSyncEditor(ModDialog&, std::shared_ptr<sync_settings::Draft>);

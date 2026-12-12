#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace mod_settings
{
enum class ApplyTiming { Live, ReopenView, Restart };
enum class SaveState { None, Pending, Saved, Conflict, Failed, Unavailable, SessionOnly };
struct SaveStatus {
  SaveState     state                               = SaveState::None;
  std::uint64_t revision                            = 0;
  bool          operator==(const SaveStatus&) const = default;
};
struct SettingMetadata {
  std::string section, key, description, unit;
  ApplyTiming timing = ApplyTiming::Live;
  std::string zero_label = {};
  bool        persisted() const
  { return !section.empty() && !key.empty(); }
  std::string TomlKey() const
  { return persisted() ? section + "." + key : std::string{}; }
};

// Descriptions explain the setting; shared metadata supplies when it applies and the secondary config locator.
inline std::string SettingHelpText(const SettingMetadata& metadata, std::string_view default_label,
                                   std::string_view extra_help = {})
{
  std::string help      = metadata.description;
  const auto  paragraph = [&](std::string_view text) {
    if (text.empty())
      return;
    if (!help.empty())
      help += "\n\n";
    help += text;
  };
  paragraph(extra_help);
  std::string defaults = "Default: ";
  defaults += default_label.empty() ? std::string_view{"(empty)"} : default_label;
  switch (metadata.timing) {
    case ApplyTiming::Restart:
      defaults += "\nTakes effect after restarting the client.";
      break;
    case ApplyTiming::ReopenView:
      defaults += "\nReopen the affected screen after changing this setting.";
      break;
    case ApplyTiming::Live:
      defaults += "\nTakes effect immediately.";
      break;
  }
  paragraph(defaults);
  if (const auto key = metadata.TomlKey(); !key.empty())
    paragraph("Configuration key: " + key);
  return help;
}
// A confirmation captures its comparison state before opening. A page reset
// validates every plan before applying any of them.
struct PreparedSettingAction {
  std::function<bool()> current, apply;
};

enum class SaveStatusTextStyle { Full, Compact };
enum class SaveStatusTint { Status, Inherit };
inline const char* SaveStatusText(SaveStatus status, SaveStatusTextStyle style = SaveStatusTextStyle::Full)
{
  const bool compact = style == SaveStatusTextStyle::Compact;
  switch (status.state) {
    case SaveState::SessionOnly:
      return compact ? "Session only" : "Applied for this session; not saved";
    case SaveState::Pending:
      return "Saving...";
    case SaveState::Saved:
      return "Saved";
    case SaveState::Conflict:
      return compact ? "Not saved: file changed" : "Applied; file changed externally";
    case SaveState::Failed:
      return compact ? "Save failed" : "Applied; saving failed";
    case SaveState::Unavailable:
      return compact ? "Saving unavailable" : "Applied for this session; saving unavailable";
    default:
      return "";
  }
}

// Only model-generated status wording belongs here; values, paths and labels stay outside the markup.
// Text remains the primary cue so persistence state never depends on distinguishing colors.
inline std::string SaveStatusMarkup(std::string_view text, SaveState state)
{
  if (text.empty())
    return {};
  const char* color = nullptr;
  switch (state) {
    case SaveState::Saved:
      color = "#A8DEF0";
      break;
    case SaveState::SessionOnly:
      color = "#F3D28B";
      break;
    case SaveState::Pending:
      color = "#D5DDF2";
      break;
    case SaveState::Conflict:
    case SaveState::Failed:
    case SaveState::Unavailable:
      color = "#F5B8D3";
      break;
    case SaveState::None:
      return std::string(text);
  }
  if (!color)
    return std::string(text);
  return std::string("<color=") + color + ">" + std::string(text) + "</color>";
}

inline std::string SaveStatusSuffix(std::string_view text, SaveState state, std::string_view separator,
                                    SaveStatusTint tint = SaveStatusTint::Status)
{
  return text.empty()
             ? std::string{}
             : std::string(separator) + "<size=75%>"
                   + (tint == SaveStatusTint::Inherit ? std::string(text) : SaveStatusMarkup(text, state)) + "</size>";
}
} // namespace mod_settings

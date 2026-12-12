#pragma once

// Content of one Mod Settings shortcut popup. Its text-entry session owns
// recording, Save and Cancel. This view only edits the session's draft.
#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <array>
#include <cstddef>
#include <string_view>

struct ModDialog;
namespace mod_settings
{
class ShortcutDialog;
}

struct SettingsShortcutEditor {
  void Configure(ModDialog& dialog);
  bool Build(unity::Transform* body, il2cpp::Object* font);
  void Refresh(const mod_settings::ShortcutDialog& draft, std::string_view help);
  void Click(mod_settings::ShortcutDialog& draft, std::string_view id);

private:
  static constexpr std::size_t kSlots = 6;
  struct EditorChord {
    il2cpp::GcHandle box, text, remove;
  };

  bool AddEditorChord(unity::Transform* body, il2cpp::Object* font, std::size_t index);

  std::array<EditorChord, kSlots> chords;
  il2cpp::GcHandle                input, message, conflicts, toolbar;
  il2cpp::GcHandle                add, use_default, undo, stop_recording, type, submit, stop_typing;
  il2cpp::GcHandle                pager, page_label, previous, next;
  std::size_t                     page = 0, count = 0;
  bool                            typing = false;
};

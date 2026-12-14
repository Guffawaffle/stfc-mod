#pragma once

#include "shortcut_draft.h"
#include <string_view>

namespace mod_settings
{
enum class ShortcutCommand { Add, Change, Type, Submit, Stop, Remove, Clear, UseDefault, Undo };
inline constexpr std::string_view kShortcutEditHint = "Select a key to change it. Undo works until you save.";

// One dialog belongs to one visit. The native surface only displays the draft
// and forwards gestures. Save and Cancel use the normal text entry lifecycle.
class ShortcutDialog
{
public:
  virtual ~ShortcutDialog()                                                                             = default;
  virtual void                Click(ShortcutCommand, std::size_t index = 0, std::string_view text = {}) = 0;
  virtual void                Frame()                                                                   = 0;
  virtual const ShortcutList& bindings() const                                                          = 0;
  virtual bool                recording() const                                                         = 0;
  virtual bool                typing() const                                                            = 0;
  virtual bool                replacing() const                                                         = 0;
  virtual bool                can_save() const                                                          = 0;
  virtual bool                can_restore() const                                                       = 0;
  virtual bool                can_undo() const                                                          = 0;
  virtual bool                can_add() const                                                           = 0;
  virtual const std::string&  warning() const                                                           = 0;
};
} // namespace mod_settings

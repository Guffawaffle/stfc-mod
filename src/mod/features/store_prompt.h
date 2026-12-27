#pragma once
#include "features/settings_dialog.h"

namespace store_prompt
{
bool Install();
bool Installed();
// One native message box, with the same footer and close behavior as the mod settings previews.
// The action runs only for an explicit click. Returning text replaces the prompt with a receipt.
bool Open(std::string title, std::string message, std::vector<ModDialogButton> buttons,
          std::function<std::string(std::string_view)> action);
bool Active();
void Frame();
void Reset();
} // namespace store_prompt

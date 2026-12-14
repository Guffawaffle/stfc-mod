#pragma once

#include "native_controls.h"

namespace mod_settings::native
{
enum class ChoiceDrawerAppend { Unavailable, Added, Failed };
ChoiceDrawerAppend              AppendChoiceDrawer(SettingsSectionDirector* director, SettingsContext* settings,
                                                   SettingsContainerContext* parent, ChoiceSetting& choice);
std::optional<PageItemIdentity> ChoiceDrawerIdentity(SettingsOptionContext* row);
bool                            ChoiceDrawerActive(PageVisitToken visit);
} // namespace mod_settings::native

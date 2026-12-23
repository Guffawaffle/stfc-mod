#pragma once

#include "game/officer_presets.h"

#include <string>
#include <vector>

// The preset controller owns the canonical list, save boundary and only set of hooks.
// Search supplies the query and removes nonmatches from an already ordered display map.
namespace preset_search
{
std::string Query(OfficerPresetsViewController* view, bool fresh);
void        Filter(std::vector<std::size_t>& mapping, il2cpp::Array<OfficerPresetItemContext*>* items,
                   const preset_game::Fields& fields, std::string_view query);
} // namespace preset_search

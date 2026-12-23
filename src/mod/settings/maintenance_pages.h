#pragma once

#include "page_catalog.h"
#include "settings_search.h"
#include <cstdint>
#include <span>
#include <string_view>

namespace mod_settings
{
// Register after all owner models and shortcut pages, before the native catalog freezes.
void               RegisterMaintenanceTools(PageCatalog& catalog);
void               AppendMaintenanceNotices(std::vector<PageCatalog::Page>& pages);
bool                                 HasModSettingsMatch(std::string_view query);
const std::string& SettingsSearchQuery();
std::uint64_t      SettingsSearchRevision();
std::span<const SettingsSearchEntry> CurrentSettingsSearchMatches();
inline constexpr std::string_view    kSettingsSearchResultsId = "community_mod.search.results";
void               SetSettingsSearchQuery(std::string text);
void               SetSettingsSearchError(std::string text);
bool               FilterMaintenanceSearch(const PageCatalog::Page& page, std::string_view item);
} // namespace mod_settings

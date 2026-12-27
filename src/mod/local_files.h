#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

// Shared with local exports. Neither routine sends data or requires web sync.
namespace data_sync
{
std::string DestinationFingerprint(std::string_view url, std::string_view token = {});
bool        ReplaceFileContents(const std::filesystem::path& file, std::string_view text, std::string& problem,
                                const std::function<bool()>& still_current = {});
} // namespace data_sync

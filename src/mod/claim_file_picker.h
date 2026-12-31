#pragma once
#include <future>
#include <string>

enum class ClaimPicker { ImportList, ExportFolder };
// Returns a UTF-8 path, or an empty string when the player cancels.
std::future<std::string> OpenClaimPicker(ClaimPicker mode);

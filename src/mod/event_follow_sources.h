#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

namespace event_follow
{
// Only bulk choices need a source entry. Legacy follows and explicit checks are manual.
enum class Source : uint8_t { Manual, Sms, Ams, All };
using Sources = std::unordered_map<std::string, Source>;
} // namespace event_follow

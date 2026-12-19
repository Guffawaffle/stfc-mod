#pragma once
#include <cstdint>

struct AppReloadArgs;
namespace arena_login
{
// Startup options are independent. No detours when both are disabled.
void Install(bool logging, bool retry, bool quit_guard);
void BeginReload(std::uint64_t generation, const AppReloadArgs* args) noexcept;
void Poll(std::uint64_t generation, bool ready) noexcept;
void Ready() noexcept;
} // namespace arena_login

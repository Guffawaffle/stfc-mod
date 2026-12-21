#pragma once

#if _WIN32
#include <Windows.h>
#endif

namespace wine_compat
{
// Safe during process attach. Inspect the already loaded runtime once, without loading another DLL.
inline bool Detected() noexcept
{
#if _WIN32
  static const bool wine = [] {
    const auto module = GetModuleHandleW(L"ntdll.dll");
    return module && GetProcAddress(module, "wine_get_version") != nullptr;
  }();
  return wine;
#else
  return false;
#endif
}
} // namespace wine_compat

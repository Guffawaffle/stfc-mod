#pragma once

#include <windows.h>

#include <tlhelp32.h>
#include <winternl.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace spud::detail {

// Resolve once, outside loader attach. Never reuse an inventory between
// transactions. Wine and hosts without the native query retain Toolhelp.
struct snapshot_api {
  decltype(&NtQuerySystemInformation) query{};

  static snapshot_api resolve() noexcept {
    auto ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll || GetProcAddress(ntdll, "wine_get_version"))
      return {};
    return {reinterpret_cast<decltype(query)>(
        GetProcAddress(ntdll, "NtQuerySystemInformation"))};
  }
};

// SystemProcessInformation places each process's thread records directly
// after its header. A process snapshot via PssCaptureSnapshot can silently
// omit a live thread whose security descriptor denies access.
inline bool snapshot_threads(const snapshot_api &api, std::vector<DWORD> &ids) {
  ids.clear();
  if (!api.query)
    return false;

  constexpr ULONG max_bytes = 64 * 1024 * 1024;
  constexpr NTSTATUS length_mismatch = static_cast<NTSTATUS>(0xC0000004);
  ULONG capacity = 2 * 1024 * 1024;
  for (int attempt = 0; attempt < 3; ++attempt) {
    std::unique_ptr<unsigned char[]> data(
        new (std::nothrow) unsigned char[capacity]);
    if (!data)
      return false;
    ULONG used = 0;
    const auto status =
        api.query(SystemProcessInformation, data.get(), capacity, &used);
    if (status == length_mismatch && used > capacity && used <= max_bytes) {
      capacity = (std::min)(max_bytes, used + used / 4);
      continue;
    }
    if (status != 0 || used > capacity)
      return false;

    using process = SYSTEM_PROCESS_INFORMATION;
    using thread = SYSTEM_THREAD_INFORMATION;
    for (size_t offset = 0; used - offset >= sizeof(process);) {
      process entry;
      std::memcpy(&entry, data.get() + offset, sizeof(entry));
      const size_t remaining = used - offset;
      const size_t size =
          entry.NextEntryOffset ? entry.NextEntryOffset : remaining;
      if (size < sizeof(entry) || size > remaining ||
          entry.NumberOfThreads > (size - sizeof(entry)) / sizeof(thread))
        return false;
      if (reinterpret_cast<uintptr_t>(entry.UniqueProcessId) ==
          GetCurrentProcessId()) {
        std::vector<DWORD> found;
        found.reserve(entry.NumberOfThreads);
        const auto *first = data.get() + offset + sizeof(entry);
        for (size_t i = 0; i < entry.NumberOfThreads; ++i) {
          thread item;
          std::memcpy(&item, first + i * sizeof(item), sizeof(item));
          const auto tid =
              reinterpret_cast<uintptr_t>(item.ClientId.UniqueThread);
          if (item.ClientId.UniqueProcess != entry.UniqueProcessId || !tid ||
              tid > MAXDWORD)
            return false;
          found.push_back(static_cast<DWORD>(tid));
        }
        std::sort(found.begin(), found.end());
        if (!std::binary_search(found.begin(), found.end(),
                                GetCurrentThreadId()) ||
            std::adjacent_find(found.begin(), found.end()) != found.end())
          return false;
        ids.swap(found);
        return true;
      }
      offset += size;
    }
    return false;
  }
  return false;
}

template <typename Visit> bool walk_toolhelp(Visit visit) {
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot == INVALID_HANDLE_VALUE)
    return false;
  struct snapshot_guard {
    HANDLE handle;
    ~snapshot_guard() {
      const DWORD saved = GetLastError();
      CloseHandle(handle);
      SetLastError(saved);
    }
  } guard{snapshot};
  THREADENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  const DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId();
  bool saw_self = false;
  if (Thread32First(snapshot, &entry)) {
    do {
      if (entry.th32OwnerProcessID == pid) {
        saw_self |= entry.th32ThreadID == self;
        visit(entry.th32ThreadID);
      }
      entry.dwSize = sizeof(entry);
    } while (Thread32Next(snapshot, &entry));
  }
  const DWORD error = GetLastError();
  if (error != ERROR_NO_MORE_FILES)
    return false;
  if (!saw_self) {
    SetLastError(ERROR_INVALID_DATA);
    return false;
  }
  return true;
}

inline bool current_threads(const snapshot_api *api, std::vector<DWORD> &ids) {
  if (api && snapshot_threads(*api, ids))
    return true;
  ids.clear();
  return walk_toolhelp([&](DWORD tid) { ids.push_back(tid); });
}

// Access denied is not evidence of exit. Confirm absence independently,
// without allocating another vector while holding thread handles.
inline bool thread_departed(DWORD tid) {
  bool present = false;
  return walk_toolhelp([&](DWORD id) { present |= id == tid; }) && !present;
}

} // namespace spud::detail

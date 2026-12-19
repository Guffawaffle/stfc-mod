// Exercise a real patch session with a sibling that refuses thread control.
#include "../third_party/spud/src/memory/safe_patch.h"
#include "../third_party/spud/src/memory/windows_threads.h"
#include <spud/memory.h>

#include <cstdio>
#include <latch>
#include <thread>

namespace
{
using namespace spud::detail;

enum class Fault { Truncated, BadOffset, MissingCaller, Duplicate, Foreign, Resize, Oversized };
Fault fault;
int   queries;
DWORD worker_id;

bool Fail(const char* stage, DWORD error = 0)
{
  std::fprintf(stderr, "Windows thread snapshot failure at %s (error %lu)\n", stage, error);
  return false;
}

NTSTATUS NTAPI Query(SYSTEM_INFORMATION_CLASS kind, PVOID buffer, ULONG capacity, PULONG used)
{
  struct Record {
    SYSTEM_PROCESS_INFORMATION process;
    SYSTEM_THREAD_INFORMATION  threads[2];
  } record{};
  if (kind != SystemProcessInformation || capacity < sizeof(record))
    return -1;
  ++queries;
  if (fault == Fault::Oversized || (fault == Fault::Resize && queries == 1)) {
    *used = fault == Fault::Oversized ? MAXDWORD : capacity + 1;
    return static_cast<NTSTATUS>(0xC0000004);
  }

  auto& process           = record.process;
  process.UniqueProcessId = ULongToHandle(GetCurrentProcessId());
  process.NumberOfThreads = 2;
  if (fault == Fault::BadOffset)
    process.NextEntryOffset = sizeof(record) + 1;
  auto& first         = record.threads[0].ClientId;
  auto& second        = record.threads[1].ClientId;
  first.UniqueProcess = second.UniqueProcess = process.UniqueProcessId;
  first.UniqueThread                         = ULongToHandle(GetCurrentThreadId());
  second.UniqueThread                        = ULongToHandle(worker_id);
  if (fault == Fault::MissingCaller)
    first.UniqueThread = ULongToHandle(GetCurrentThreadId() + 1);
  if (fault == Fault::Duplicate)
    second.UniqueThread = first.UniqueThread;
  if (fault == Fault::Foreign)
    second.UniqueProcess = nullptr;
  *used = sizeof(record) - (fault == Fault::Truncated ? 1 : 0);
  std::memcpy(buffer, &record, *used);
  return 0;
}

bool CheckInventory()
{
  std::vector<DWORD> ids;
  auto               valid = [&] {
    return std::count(ids.begin(), ids.end(), GetCurrentThreadId()) == 1
           && std::count(ids.begin(), ids.end(), worker_id) == 1;
  };
  const snapshot_api missing{}, simulated{Query};
  if (!current_threads(&missing, ids) || !valid())
    return Fail("Toolhelp inventory");
  for (auto mode : {Fault::Truncated, Fault::BadOffset, Fault::MissingCaller, Fault::Duplicate, Fault::Foreign,
                    Fault::Oversized, Fault::Resize}) {
    fault   = mode;
    queries = 0;
    ids.assign(1, 0);
    const bool success = snapshot_threads(simulated, ids);
    if (mode == Fault::Resize) {
      if (!success || !valid() || queries != 2)
        return Fail("resize and requery");
    } else if (success || !ids.empty() || queries != 1 || !current_threads(&simulated, ids) || !valid()) {
      std::fprintf(stderr, "Invalid snapshot fallback failed for case %d\n", static_cast<int>(mode));
      return false;
    }
  }
  return !thread_departed(worker_id) || Fail("live worker marked departed");
}

bool CanSuspend()
{
  safe_patch_session session;
  return session.suspend(); // The destructor resumes the other threads.
}

// An elevated runner can inherit SeDebugPrivilege. While enabled it lets
// OpenThread ignore the worker's empty DACL. Drop it in this test process.
bool DisableDebugPrivilege()
{
  TOKEN_PRIVILEGES change{}, previous{};
  change.PrivilegeCount = 1;
  if (!LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &change.Privileges[0].Luid))
    return Fail("LookupPrivilegeValue", GetLastError());
  HANDLE token{};
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
    return Fail("OpenProcessToken", GetLastError());
  DWORD       size{};
  const BOOL  ok    = AdjustTokenPrivileges(token, FALSE, &change, sizeof(previous), &previous, &size);
  const DWORD error = GetLastError();
  CloseHandle(token);
  if (!ok || (error != ERROR_SUCCESS && error != ERROR_NOT_ALL_ASSIGNED))
    return Fail("disable debug privilege", error);
  if (previous.PrivilegeCount)
    std::puts("Disabled inherited SeDebugPrivilege for the denied-worker test");
  return true;
}

bool CheckDeniedWorker(HANDLE worker)
{
  if (!DisableDebugPrivilege())
    return false;
  ACL                 acl{};
  SECURITY_DESCRIPTOR descriptor{};
  if (!InitializeAcl(&acl, sizeof(acl), ACL_REVISION)
      || !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION)
      || !SetSecurityDescriptorDacl(&descriptor, TRUE, &acl, FALSE)
      || !SetKernelObjectSecurity(worker, DACL_SECURITY_INFORMATION, &descriptor))
    return Fail("set worker DACL", GetLastError());

  // The original handle still lets the test join the worker. New control
  // handles must fail, and the native inventory must still see the worker.
  if (HANDLE handle = OpenThread(THREAD_SUSPEND_RESUME, FALSE, worker_id)) {
    CloseHandle(handle);
    return Fail("worker unexpectedly allowed control");
  }
  const DWORD error = GetLastError();
  if (error != ERROR_ACCESS_DENIED)
    return Fail("expected access denied", error);
  if (CanSuspend())
    return Fail("Toolhelp session missed denied worker");
  const auto         api = snapshot_api::resolve();
  std::vector<DWORD> ids;
  if (api.query && (!snapshot_threads(api, ids) || std::count(ids.begin(), ids.end(), worker_id) != 1))
    return Fail("native inventory missed denied worker");
  spud::process_snapshot_scope scope;
  return !CanSuspend() || Fail("scoped session missed denied worker");
}
} // namespace

int main()
{
  std::latch   ready(1), release(1);
  std::jthread worker([&] {
    worker_id = GetCurrentThreadId();
    ready.count_down();
    release.wait();
  });
  ready.wait();
  const bool wine   = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
  bool       passed = CheckInventory() && (wine || CheckDeniedWorker(worker.native_handle()));
  release.count_down();
  worker.join();
  if (passed && !thread_departed(worker_id))
    passed = Fail("worker still listed after join");
  if (passed && !CanSuspend())
    passed = Fail("Toolhelp session after join");
  {
    spud::process_snapshot_scope scope;
    if (passed && !CanSuspend())
      passed = Fail("scoped session after join");
  }
  std::puts(passed ? "Windows thread snapshot tests passed" : "Windows thread snapshot tests failed");
  return passed ? 0 : 1;
}

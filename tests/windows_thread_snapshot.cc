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
    return false;
  for (auto mode : {Fault::Truncated, Fault::BadOffset, Fault::MissingCaller, Fault::Duplicate, Fault::Foreign,
                    Fault::Oversized, Fault::Resize}) {
    fault   = mode;
    queries = 0;
    ids.assign(1, 0);
    const bool success = snapshot_threads(simulated, ids);
    if (mode == Fault::Resize) {
      if (!success || !valid() || queries != 2)
        return false;
    } else if (success || !ids.empty() || queries != 1 || !current_threads(&simulated, ids) || !valid()) {
      return false;
    }
  }
  return !thread_departed(worker_id);
}

bool CanSuspend()
{
  safe_patch_session session;
  return session.suspend(); // The destructor resumes the other threads.
}

bool CheckDeniedWorker(HANDLE worker)
{
  ACL                 acl{};
  SECURITY_DESCRIPTOR descriptor{};
  if (!InitializeAcl(&acl, sizeof(acl), ACL_REVISION)
      || !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION)
      || !SetSecurityDescriptorDacl(&descriptor, TRUE, &acl, FALSE)
      || !SetKernelObjectSecurity(worker, DACL_SECURITY_INFORMATION, &descriptor))
    return false;

  // The original handle still lets the test join the worker. New control
  // handles must fail, and the native inventory must still see the worker.
  if (HANDLE handle = OpenThread(THREAD_SUSPEND_RESUME, FALSE, worker_id)) {
    CloseHandle(handle);
    return false;
  }
  if (GetLastError() != ERROR_ACCESS_DENIED || CanSuspend())
    return false;
  const auto         api = snapshot_api::resolve();
  std::vector<DWORD> ids;
  if (api.query && (!snapshot_threads(api, ids) || std::count(ids.begin(), ids.end(), worker_id) != 1))
    return false;
  spud::process_snapshot_scope scope;
  return !CanSuspend();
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
  passed = passed && thread_departed(worker_id) && CanSuspend();
  {
    spud::process_snapshot_scope scope;
    passed = passed && CanSuspend();
  }
  std::puts(passed ? "Windows thread snapshot tests passed" : "Windows thread snapshot tests failed");
  return passed ? 0 : 1;
}

// Standalone Windows fixture. It never stages into an installation or launches
// a game. Its helper-liveness check runs only this executable's bounded exit probe.
#include "../src/mod/build_identity.h"
#include <string>
#include <vector>
namespace build_identity
{
std::string_view CompiledProvenance()
{ return "fixture-local"; }
std::string_view CompiledChannel()
{ return "local"; }
} // namespace build_identity
#define STFC_PROFILES_HOST 0
#ifndef STFC_PROFILES_SOURCE_REVISION
#define STFC_PROFILES_SOURCE_REVISION "c0250915f5aad6f27a0aaaeca0633e2d1a1024f9"
#endif
const std::vector<std::string>& ProcessArguments()
{
  static const std::vector<std::string> arguments;
  return arguments;
}
#include "../src/mod/mod_update_windows.cc"
namespace mod_updates
{
std::string FetchReleaseBody(std::string, size_t, bool)
{ throw std::runtime_error("The isolated Windows fixture has no network."); }
} // namespace mod_updates
#include <cassert>
#include <future>
#include <iostream>
#undef assert
#define assert(condition) mod_updates::windows::Require(bool(condition), "Fixture failed: " #condition)

// Exercise the real worker/completion route without showing a window or accepting a restore confirmation.
struct HiddenRecoveryWindow {
  mod_updates::windows::OfflineWindow state;
  HWND                                window = nullptr;
  ~HiddenRecoveryWindow()
  {
    if (state.worker.joinable())
      state.worker.join();
    if (window)
      DestroyWindow(window);
    MSG message{};
    while (PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
  }
  void Create(const std::filesystem::path& directory)
  {
    using namespace mod_updates::windows;
    auto& installation     = state.entry.installation;
    installation.directory = directory;
    installation.dll       = directory / L"version.dll";
    installation.ancestry  = RetainDirectoryChain(directory);
    installation.identity  = Identity(installation.ancestry.back().Get());
    WNDCLASSW type{};
    type.lpfnWndProc   = &RecoveryWindowProc;
    type.hInstance     = GetModuleHandleW(nullptr);
    type.lpszClassName = L"STFCModHiddenRecoveryFixture";
    assert(RegisterClassW(&type));
    window = CreateWindowExW(0, type.lpszClassName, L"", WS_OVERLAPPED, 0, 0, 636, 350, nullptr, nullptr,
                             type.hInstance, &state);
    assert(window && !IsWindowVisible(window));
  }
  void CheckAgain()
  {
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(1, BN_CLICKED), 0);
    const auto deadline = GetTickCount64() + 10000;
    while (state.busy && GetTickCount64() < deadline) {
      MSG message{};
      while (PeekMessageW(&message, window, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
      }
      if (state.busy)
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    assert(!state.busy && !state.completed && IsWindowEnabled(state.restore));
    assert(SendMessageW(state.label, EM_GETLINECOUNT, 0, 0) >= 3);
  }
};

int Cases(int argc, char** argv)
{
  if (argc == 2 && std::string_view(argv[1]) == "--handoff-completion-probe")
    return 0;
  if (argc == 2 && std::string_view(argv[1]) == "--preview-visibility-probe") {
    WNDCLASSW type{};
    type.lpfnWndProc   = DefWindowProcW;
    type.hInstance     = GetModuleHandleW(nullptr);
    type.lpszClassName = L"STFCModPreviewVisibilityFixture";
    assert(RegisterClassW(&type));
    const auto window = CreateWindowExW(0, type.lpszClassName, L"Session preview visibility fixture", WS_OVERLAPPED, 0,
                                        0, 160, 80, nullptr, nullptr, type.hInstance, nullptr);
    assert(window);
    ShowWindow(window, SW_SHOWNORMAL);
    const bool visible = IsWindowVisible(window);
    DestroyWindow(window);
    return visible ? 0 : 0x53464844;
  }
  using namespace mod_updates::windows;
  assert(DamagedSignatureStatus(TRUST_E_NOSIGNATURE));
  assert(DamagedSignatureStatus(TRUST_E_BAD_DIGEST));
  assert(DamagedSignatureStatus(TRUST_E_SUBJECT_FORM_UNKNOWN));
  for (const auto status :
       {ERROR_SUCCESS, CERT_E_UNTRUSTEDROOT, CERT_E_EXPIRED, CRYPT_E_REVOCATION_OFFLINE, TRUST_E_PROVIDER_UNKNOWN})
    assert(!DamagedSignatureStatus(status));
  const Package released{"v2.5.0", "2.5.0", "dfc6fdd3b31311c0f1484b6015c2707df932fabc",
                         "507f6002e508a97f6882e914b293e959bcd94eaf16568c8107bef9f23d4d7553",
                         STFC_PROFILES_SOURCE_REVISION};
  const auto    rejects = [](auto&& action) {
    bool rejected = false;
    try {
      action();
    } catch (const std::exception&) {
      rejected = true;
    }
    assert(rejected);
  };
  assert(!HandoffRunning());
  auto& handoff                  = State();
  handoff.staged                 = std::make_unique<StagedUpdate>();
  handoff.staged->helper_process = Handle(OpenProcess(SYNCHRONIZE, FALSE, GetCurrentProcessId()));
  assert(HandoffRunning());
  const auto          self       = ProcessPath(GetCurrentProcess());
  auto                exit_probe = QuoteArgument(self.native()) + L" --handoff-completion-probe";
  STARTUPINFOW        probe_start{sizeof(probe_start)};
  PROCESS_INFORMATION probe{};
  assert(CreateProcessW(self.c_str(), exit_probe.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &probe_start, &probe));
  handoff.staged->helper_process = Handle(probe.hProcess);
  Handle probe_thread(probe.hThread);
  assert(WaitForSingleObject(handoff.staged->helper_process.Get(), 10000) == WAIT_OBJECT_0);
  assert(!HandoffRunning());
  handoff.staged.reset();
  ValidatePackage(released);
  auto changed_profiles              = released;
  changed_profiles.profiles_revision = std::string(40, update_profiles_revision == std::string(40, 'a') ? 'b' : 'a');
  assert(changed_profiles.profiles_revision != update_profiles_revision);
  ValidatePackage(changed_profiles);
  auto prerelease    = released;
  prerelease.tag     = "v2.5.0-rc.2";
  prerelease.version = "2.5.0-rc.2";
  ValidatePackage(prerelease);
  assert(PackageVersion(prerelease).stage == mod_version::Stage::Rc);
  assert(PackageVersion(prerelease).sequence == 2);
  auto changed_pre_profiles              = prerelease;
  changed_pre_profiles.profiles_revision = changed_profiles.profiles_revision;
  for (const auto& package : {released, prerelease, changed_profiles, changed_pre_profiles}) {
    const auto serialized = PackageJson(package);
    assert(!serialized.contains("channel")); // Existing receipts infer their channel from the canonical tag.
    const auto restored = PackageFromJson(serialized);
    assert(restored.tag == package.tag && restored.version == package.version
           && restored.source_commit == package.source_commit && restored.sha256 == package.sha256
           && restored.profiles_revision == package.profiles_revision);
  }
  for (const auto* version : {"2.5.0-rc.0", "2.5.0-rc.01", "2.5.0-rc.4294967296", "2.5.0-dev.1", "2.5.0-ci.1.1",
                              "2.5.0-rc.2-extra", "2.65536.0-rc.1", "1.1.9.5-guffa.13"}) {
    auto invalid    = prerelease;
    invalid.version = version;
    invalid.tag     = "v" + invalid.version;
    rejects([&] { ValidatePackage(invalid); });
  }
  for (int mutation = 0; mutation < 4; ++mutation) {
    auto package = released;
    if (mutation == 0)
      package.tag = "v2.5.0/../../version.dll";
    if (mutation == 1)
      package.version = "2.5.0-rc.1";
    if (mutation == 2)
      package.source_commit = std::string(40, 'G');
    if (mutation == 3)
      package.sha256 = "https://untrusted.invalid/payload";
    rejects([&] { ValidatePackage(package); });
  }
  for (const auto& revision :
       {std::string{}, std::string(39, 'a'), std::string(41, 'a'), std::string(40, 'A'), std::string("../profiles")}) {
    auto package              = released;
    package.profiles_revision = revision;
    rejects([&] { ValidatePackage(package); });
    rejects([&] { PackageFromJson(PackageJson(package)); });
  }
  Sha256 hash;
  hash.Add("abc");
  assert(hash.Finish() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  const std::string identity =
      "stfc-identity-v1;distribution=netniv.stfc-community-mod;source=git:" + released.source_commit
      + ";base=" + released.source_commit + ";build=github:46568755389:1:windows;mode=release;channel=ci";
  VerifyComments(Wide(identity), released);
  VerifyComments(Wide(identity), prerelease);
  VerifyComments(Wide(identity), changed_profiles);
  assert(ReleaseVersionFromSignedDescription("STFC Community Mod | 2.8.0-rc.1 · Pre") == "2.8.0-rc.1");
  assert(ReleaseVersionFromSignedDescription("STFC Community Mod | 2.8.0 · Release") == "2.8.0");
  assert(*mod_version::Parse("2.8.0")
         > *mod_version::Parse(ReleaseVersionFromSignedDescription("STFC Community Mod | 2.8.0-rc.1 · Pre")));
  rejects([] { ReleaseVersionFromSignedDescription("Another product | 2.8.0 · Release"); });
  rejects([] { ReleaseVersionFromSignedDescription("STFC Community Mod | 2.8.0-rc.1 · Release"); });
  auto wrong_profiles_source          = changed_profiles;
  wrong_profiles_source.source_commit = std::string(40, '0');
  rejects([&] { VerifyComments(Wide(identity), wrong_profiles_source); });
  rejects([&] { VerifyComments(Wide(identity.substr(0, identity.find(";channel=")) + ";channel=pre"), prerelease); });
  rejects([&] { VerifyComments(Wide(identity + ";source=other"), released); });
  rejects([&] { VerifyComments(L"stfc-identity-v1;build=github:", released); });
  const std::wstring nonce(32, L'a');
  const std::string  consent_nonce(32, 'a'), candidate_hash(64, 'b');
  assert(HelperReviewReply("WAIT " + consent_nonce, consent_nonce, candidate_hash, true) == ReviewOutcome::Waiting);
  assert(HelperReviewReply("REVIEW " + consent_nonce, consent_nonce, candidate_hash, true) == ReviewOutcome::Presented);
  assert(HelperReviewReply("READY " + consent_nonce + " " + candidate_hash, consent_nonce, candidate_hash, true)
         == ReviewOutcome::Accepted);
  assert(HelperReviewReply("CANCEL " + consent_nonce, consent_nonce, candidate_hash, true)
         == ReviewOutcome::Unconfirmed);
  assert(HelperReviewReply("EXISTING " + consent_nonce, consent_nonce, candidate_hash, true)
         == ReviewOutcome::Existing);
  assert(HelperReviewReply("DECLINED " + consent_nonce, consent_nonce, candidate_hash, true)
         == ReviewOutcome::Cancelled);
  assert(HelperReviewReply("FAILED " + consent_nonce, consent_nonce, candidate_hash, true) == ReviewOutcome::Failed);
  rejects([&] { (void)HelperReviewReply("EXISTING " + consent_nonce, consent_nonce, candidate_hash, false); });
  for (const auto& reply : {"EXISTING " + std::string(32, 'c'), "DECLINED " + consent_nonce + " extra",
                            "WAIT " + std::string(32, 'c'), "READY " + consent_nonce + " " + std::string(64, 'c'),
                            "READY " + consent_nonce + " " + candidate_hash + " extra", std::string("READY")})
    rejects([&] { (void)HelperReviewReply(reply, consent_nonce, candidate_hash, true); });
  assert(ParseHostRequest(nonce + L" 123 456").parent == 123);
  for (const auto* input : {L"", L"../stage 123 456", L"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa 01 456",
                            L"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa 123 456 extra"})
    rejects([&] { ParseHostRequest(input); });
  assert(QuoteArgument(L"C:\\path\\") == L"\"C:\\path\\\\\"");
  rejects([] { ParseDescriptor(R"({"schema":1,"schema":2})"); });
  rejects([] { ValidateRelaunchArguments({"--password", "secret"}); });
  rejects([] { ValidateRelaunchArguments({"-stfc-profile", "display-name"}); });
  ValidateRelaunchArguments({"-stfc-profile", std::string(32, 'a'), "-ccm", "test settings.toml"});
  const std::vector<std::string> profile_arguments{"-stfc-profile", std::string(32, 'a'), "-logFile",
                                                   "C:\\Profiles\\Test name\\logs\\Player.log"};
  auto                           launch = std::vector<std::string>{"C:\\game\\prime.exe"};
  launch.insert(launch.end(), profile_arguments.begin(), profile_arguments.end());
  assert(RelaunchArguments(launch) == profile_arguments);
  assert(RelaunchArguments({"prime.exe", "-ccm", "relative settings.toml", "-logFile", "relative Player.log"})
         == (std::vector<std::string>{"-ccm", "relative settings.toml", "-logFile", "relative Player.log"}));
  rejects([] { RelaunchArguments({"prime.exe", "-logFile"}); });
  rejects([] { ValidateRelaunchArguments({"-logFile", "first.log", "-logFile", "second.log"}); });
  rejects([] { ValidateRelaunchArguments({"-logFile", "bad\npath"}); });
  assert(!Staged() && ApplyStaged().outcome == ReviewOutcome::Failed);
  assert(!VerifyAndStage({}, released).empty() && !Staged());
  assert(InspectRecovery().version.empty());
  assert(!StageRecovery("not-a-confirmation-identity").empty());

  FileIdentity protection_installation{17};
  protection_installation.file[0] = 3;
  const nlohmann::json protected_record{{"schema", "stfc-mod-verified-recovery/v1"},
                                        {"installationIdentity", IdentityJson(protection_installation)},
                                        {"transaction", std::string(32, 'a')},
                                        {"current", nlohmann::json::object()},
                                        {"previous", nullptr}};
  const auto           protected_bytes = ProtectRecovery(protected_record, protection_installation);
  assert(UnprotectRecovery(protected_bytes, protection_installation) == protected_record);
  auto corrupted_record = protected_bytes;
  corrupted_record[corrupted_record.size() / 2] ^= 1;
  rejects([&] { UnprotectRecovery(corrupted_record, protection_installation); });
  auto other_installation = protection_installation;
  other_installation.file[0] ^= 1;
  rejects([&] { UnprotectRecovery(protected_bytes, other_installation); });
  auto invalid_record           = protected_record;
  invalid_record["transaction"] = "../outside";
  rejects(
      [&] { UnprotectRecovery(ProtectRecovery(invalid_record, protection_installation), protection_installation); });

  // A raw PE fixture exercises the DATA export without executing an image or bypassing production trust.
  std::string pe(0x800, '\0');
  const auto  put = [&]<typename T>(size_t offset, const T& value) {
    std::memcpy(pe.data() + offset, &value, sizeof(value));
  };
  IMAGE_DOS_HEADER dos{};
  dos.e_magic  = IMAGE_DOS_SIGNATURE;
  dos.e_lfanew = 0x80;
  put(0, dos);
  IMAGE_NT_HEADERS64 nt{};
  nt.Signature                                                  = IMAGE_NT_SIGNATURE;
  nt.FileHeader.Machine                                         = IMAGE_FILE_MACHINE_AMD64;
  nt.FileHeader.Characteristics                                 = IMAGE_FILE_DLL;
  nt.FileHeader.SizeOfOptionalHeader                            = sizeof(IMAGE_OPTIONAL_HEADER64);
  nt.FileHeader.NumberOfSections                                = 1;
  nt.OptionalHeader.Magic                                       = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
  nt.OptionalHeader.SizeOfHeaders                               = 0x200;
  nt.OptionalHeader.NumberOfRvaAndSizes                         = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
  nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT] = {0x1000, 0x100};
  put(0x80, nt);
  IMAGE_SECTION_HEADER section{};
  section.VirtualAddress   = 0x1000;
  section.PointerToRawData = 0x200;
  section.SizeOfRawData    = 0x600;
  section.Characteristics  = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ;
  put(0x80 + sizeof(nt), section);
  IMAGE_EXPORT_DIRECTORY exports{};
  exports.NumberOfFunctions = exports.NumberOfNames = 1;
  exports.AddressOfNames                            = 0x1040;
  exports.AddressOfNameOrdinals                     = 0x1044;
  exports.AddressOfFunctions                        = 0x1048;
  put(0x200, exports);
  put(0x240, DWORD{0x1050});
  put(0x244, WORD{0});
  put(0x248, DWORD{0x1180});
  constexpr char marker[] = "STFCProfilesExplicitLaunchContractV1";
  std::memcpy(pe.data() + 0x250, marker, sizeof(marker));
  put(0x380, DWORD{1});
  assert(ProfilesMarkerOffset(pe) == 0x380);
  const auto valid_pe = pe;
  assert(!SupportsSessionReopen(valid_pe)); // A valid legacy launch contract does not require the optional UI host.
  // Optional reopen requires both concrete code exports, without changing package eligibility.
  section.Characteristics |= IMAGE_SCN_MEM_EXECUTE;
  put(0x80 + sizeof(nt), section);
  exports.NumberOfFunctions = exports.NumberOfNames = 2;
  exports.AddressOfNameOrdinals                     = 0x1048;
  exports.AddressOfFunctions                        = 0x1050;
  put(0x200, exports);
  put(0x240, DWORD{0x1080});
  put(0x244, DWORD{0x10a0});
  put(0x248, WORD{0});
  put(0x24a, WORD{1});
  put(0x250, DWORD{0x1180});
  put(0x254, DWORD{0x1188});
  constexpr char shortcuts[] = "STFCModShortcutsV1W", restart[] = "STFCModRestartHostV1W";
  std::memcpy(pe.data() + 0x280, shortcuts, sizeof(shortcuts));
  std::memcpy(pe.data() + 0x2a0, restart, sizeof(restart));
  assert(SupportsSessionReopen(pe));
  put(0x254, DWORD{0x1050}); // Forwarders do not offer a retained continuation implementation.
  assert(!SupportsSessionReopen(pe));
  for (int mutation = 0; mutation < 6; ++mutation) {
    pe = valid_pe;
    if (mutation == 0)
      pe[0x250] = 'X'; // absent marker
    if (mutation == 1)
      put(0x380, DWORD{0});
    if (mutation == 2)
      put(0x248, DWORD{0x1050}); // forwarded marker
    if (mutation == 3)
      put(0x244, WORD{1}); // out-of-range ordinal
    if (mutation == 4)
      pe.resize(0x300);
    if (mutation == 5) {
      section.Characteristics |= IMAGE_SCN_MEM_EXECUTE;
      put(0x80 + sizeof(nt), section);
    }
    rejects([&] { ProfilesMarkerOffset(pe); });
  }

  const auto folder = std::filesystem::temp_directory_path() / ("stfc-mod-update-test-" + NewTransactionId());
  assert(std::filesystem::create_directory(folder));
  const auto path = folder / L"candidate.dll";
  auto       file = CreateRegular(path);
  WriteBytes(file.Get(), valid_pe);
  file = RetainReadOnly(file, path);
  Handle refused(CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, 0, nullptr));
  assert(!refused && GetLastError() == ERROR_SHARING_VIOLATION);
  assert(!DeleteFileW(path.c_str()));
  const auto fixture_hash     = HashFile(file.Get());
  auto       unsigned_package = changed_profiles;
  unsigned_package.sha256     = fixture_hash;
  VerifyPe(file.Get());
  rejects([&] { VerifySignature(path, file.Get(), "STFC Community Mod | 2.5.0 · Release"); });
  rejects([&] { VerifyCandidate(path, file.Get(), unsigned_package); });
  auto       architecture_bytes = valid_pe;
  const WORD x86_machine        = IMAGE_FILE_MACHINE_I386;
  std::memcpy(architecture_bytes.data() + dos.e_lfanew + offsetof(IMAGE_NT_HEADERS64, FileHeader)
                  + offsetof(IMAGE_FILE_HEADER, Machine),
              &x86_machine, sizeof(x86_machine));
  const auto architecture_path   = folder / L"wrong-architecture.dll";
  auto       architecture_writer = CreateRegular(architecture_path);
  WriteBytes(architecture_writer.Get(), architecture_bytes);
  auto architecture_reader  = RetainReadOnly(architecture_writer, architecture_path);
  auto wrong_architecture   = changed_profiles;
  wrong_architecture.sha256 = HashFile(architecture_reader.Get());
  rejects([&] { VerifyPe(architecture_reader.Get()); });
  rejects([&] { VerifyCandidate(architecture_path, architecture_reader.Get(), wrong_architecture); });
  const auto file_identity = Identity(file.Get());
  file                     = Handle{};
  file                     = MutationFile(path);
  const auto target_folder = folder / L"installation";
  assert(std::filesystem::create_directory(target_folder));
  const auto target_path  = target_folder / L"version.dll";
  auto       prior_writer = CreateRegular(target_path);
  WriteBytes(prior_writer.Get(), "synthetic prior proxy bytes");
  prior_writer            = Handle{};
  auto       prior        = ReplacementBaseline(target_path);
  const auto prior_hash   = HashFile(prior.Get());
  auto       anchor       = OpenDirectory(target_folder);
  auto       destination  = MutationDirectory(target_folder, Identity(anchor.Get()));
  const auto link_staging = folder / L"profiles-link-writing";
  auto       link_writer  = CreateRegular(link_staging);
  WriteBytes(link_writer.Get(), "synthetic Profiles link publication");
  auto link_file = RetainForMutation(link_writer, link_staging);
  rejects([&] { AtomicReplaceFile(link_file.Get(), destination.Get(), L"unowned.lnk", false); });
  AtomicReplaceFile(link_file.Get(), destination.Get(), profiles_shortcut, false);
  assert(std::filesystem::exists(target_folder / profiles_shortcut));
  // A create-only collision must identify the shortcut without implying a DLL was replaced.
  const auto duplicate_path = folder / L"duplicate-profiles-link";
  auto       duplicate      = CreateRegular(duplicate_path);
  WriteBytes(duplicate.Get(), "second link");
  auto attempt = RetainForMutation(duplicate, duplicate_path);
  try {
    AtomicReplaceFile(attempt.Get(), destination.Get(), profiles_shortcut, false);
    assert(false);
  } catch (const std::runtime_error& error) {
    assert(std::string_view(error.what()).starts_with("Windows could not create the shortcut (Windows error "));
  }
  assert(Identity(ReplacementBaseline(target_folder / profiles_shortcut).Get()) == Identity(link_file.Get()));
  assert(ReadBytes(link_file.Get(), 1024) == "synthetic Profiles link publication");
  const auto restore_path   = folder / L"rollback-copy.dll";
  auto       restore_writer = CreateRegular(restore_path);
  CopyFileBytes(prior.Get(), restore_writer.Get());
  restore_writer = Handle{};
  MaintenanceReinstall reinstall;
  reinstall.rollback = MutationFile(restore_path);
  AtomicReplaceDll(file.Get(), destination.Get());
  assert(std::filesystem::exists(target_path) && !std::filesystem::exists(path));
  assert(Identity(file.Get()) == file_identity && HashFile(file.Get()) == fixture_hash);
  assert(HashFile(prior.Get()) == prior_hash);
  auto observed = ReplacementBaseline(target_path);
  assert(Identity(observed.Get()) == file_identity && HashFile(observed.Get()) == fixture_hash);
  reinstall.baseline.hash = fixture_hash;
  rejects([&] { reinstall.RestorePreviousDll(destination.Get()); });
  assert(reinstall.rollback && Identity(ReplacementBaseline(target_path).Get()) == file_identity);
  reinstall.baseline.hash = prior_hash;
  reinstall.RestorePreviousDll(destination.Get());
  assert(std::filesystem::exists(target_path) && HashFile(file.Get()) == fixture_hash);
  // Session Control can reopen the restored DLL while the failed reinstall operation is still alive.
  auto restored = OpenRegular(target_path, "installed mod");
  assert(HashFile(restored.Get()) == prior_hash && HashFile(prior.Get()) == prior_hash);
  const auto linked_path   = folder / L"ordinary.dll";
  auto       linked_writer = CreateRegular(linked_path);
  WriteBytes(linked_writer.Get(), "hardlink fixture");
  linked_writer = Handle{};
  assert(CreateHardLinkW((folder / L"linked.dll").c_str(), linked_path.c_str(), nullptr));
  rejects([&] { OpenRegular(linked_path); });

  const auto working_parent = folder / L"working-route-parent";
  const auto working_folder = working_parent / L"non-install-working-directory";
  assert(std::filesystem::create_directories(working_folder));
  const auto old_working = std::filesystem::current_path();
  std::filesystem::current_path(working_folder);
  auto captured_working = CapturedWorkingDirectory();
  std::filesystem::current_path(old_working);
  const nlohmann::json working_descriptor{{"path", Utf8Path(captured_working.path)},
                                          {"identity", IdentityJson(captured_working.ancestry.back().Get())}};
  auto                 retained_working = RetainWorkingDirectory(working_descriptor);
  assert(retained_working.path == std::filesystem::canonical(working_folder));
  assert(!MoveFileExW(working_folder.c_str(), (working_parent / L"moved-leaf").c_str(), MOVEFILE_WRITE_THROUGH));
  assert(!MoveFileExW(working_parent.c_str(), (folder / L"moved-parent").c_str(), MOVEFILE_WRITE_THROUGH));
  assert(std::filesystem::is_directory(working_folder));
  auto changed_working                  = working_descriptor;
  changed_working["identity"]["volume"] = 0;
  rejects([&] { RetainWorkingDirectory(changed_working); });
  if (argc >= 2) {
    const auto fixture     = FromUtf8Path(argv[1]);
    auto       signed_file = OpenRegular(fixture);
    VerifyCandidate(fixture, signed_file.Get(), released);
    VerifyCandidate(fixture, signed_file.Get(), changed_profiles);
    assert(!SupportsSessionReopen(ReadBytes(signed_file.Get(), mod_updates::max_windows_update_bytes)));
    SignatureTrust publisher_trust(fixture, signed_file.Get());
    auto*          publisher_data = WTHelperProvDataFromStateData(publisher_trust.state.hWVTStateData);
    auto*          publisher      = WTHelperGetProvSignerFromChain(publisher_data, 0, FALSE, 0);
    assert(build_identity::windows::IsUpdatePublisher(publisher));
    assert(!build_identity::windows::IsUpdatePublisher(nullptr));
    auto wrong_publisher    = *publisher;
    wrong_publisher.dwError = TRUST_E_FAIL;
    assert(!build_identity::windows::IsUpdatePublisher(&wrong_publisher));
    wrong_publisher             = *publisher;
    wrong_publisher.csCertChain = 1;
    assert(!build_identity::windows::IsUpdatePublisher(&wrong_publisher));
    auto wrong_chain =
        std::vector<CRYPT_PROVIDER_CERT>(publisher->pasCertChain, publisher->pasCertChain + publisher->csCertChain);
    wrong_chain.back().pCert     = publisher->pasCertChain[0].pCert;
    wrong_publisher              = *publisher;
    wrong_publisher.pasCertChain = wrong_chain.data();
    assert(!build_identity::windows::IsUpdatePublisher(&wrong_publisher));
    assert(!build_identity::windows::HasCertificateUsage(publisher->pasCertChain[0].pCert, "1.2.3.4"));
    assert(!build_identity::windows::HasCertificateUsage(publisher->pasCertChain[publisher->csCertChain - 1].pCert,
                                                         build_identity::windows::update_profile_eku));
    // The Pre signing contract retains the CI DLL's core ProductVersion and zero fourth numeric component.
    // Its numeric resource may match a Pre, but its authenticated label must not.
    VerifyVersion(fixture, prerelease);
    rejects([&] { VerifyCandidate(fixture, signed_file.Get(), prerelease); });
    auto wrong_pre    = prerelease;
    wrong_pre.tag     = "v2.6.0-rc.2";
    wrong_pre.version = "2.6.0-rc.2";
    rejects([&] { VerifyVersion(fixture, wrong_pre); });
    wrong_pre.source_commit = std::string(40, '0');
    rejects([&] { VerifyComments(Wide(identity), wrong_pre); });
    rejects([&] { VerifyRecoveryExports(signed_file.Get()); }); // A valid restore DLL need not be a recovery host.
    const auto commit_fixture = folder / L"signed-candidate.dll";
    auto       writer         = CreateRegular(commit_fixture);
    CopyFileBytes(signed_file.Get(), writer.Get());
    writer             = Handle{};
    auto commit_handle = MutationFile(commit_fixture);
    VerifyCandidate(commit_fixture, commit_handle.Get(), released);
    const auto                 signed_bytes = ReadBytes(signed_file.Get(), mod_updates::max_windows_update_bytes);
    std::optional<std::string> other_signed_bytes;
    const auto                 recovery_directory = folder / L"recovery-installation";
    assert(std::filesystem::create_directory(recovery_directory));
    Installation recovery_installation;
    recovery_installation.directory = recovery_directory;
    recovery_installation.dll       = recovery_directory / L"version.dll";
    recovery_installation.ancestry  = RetainDirectoryChain(recovery_directory);
    recovery_installation.identity  = Identity(recovery_installation.ancestry.back().Get());
    const auto recovery_root        = recovery_directory / update_folder;
    assert(std::filesystem::create_directory(recovery_root));
    const std::string recovery_nonce(32, 'b');
    const auto        retained_directory = recovery_root / Wide(recovery_nonce);
    assert(std::filesystem::create_directory(retained_directory));
    const auto prior_path    = retained_directory / L"previous.dll";
    const auto write_fixture = [](const std::filesystem::path& target, std::string_view bytes) {
      Handle handle(CreateFileW(target.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, nullptr));
      assert(bool(handle));
      RegularFile(handle.Get());
      WriteBytes(handle.Get(), bytes);
    };
    write_fixture(recovery_installation.dll, signed_bytes);
    write_fixture(prior_path, signed_bytes);
    auto make_record = [&](const Package& previous_package) {
      auto current  = OpenRegular(recovery_installation.dll);
      auto previous = OpenRegular(prior_path);
      return nlohmann::json{
          {"schema", "stfc-mod-verified-recovery/v1"},
          {"installationIdentity", IdentityJson(recovery_installation.identity)},
          {"transaction", recovery_nonce},
          {"current", {{"package", PackageJson(released)}, {"identity", IdentityJson(current.Get())}}},
          {"previous", {{"package", PackageJson(previous_package)}, {"identity", IdentityJson(previous.Get())}}}};
    };
    const auto other_user_receipt = recovery_root / L"recovery-other-user.dat";
    assert(other_user_receipt.filename() != RecoveryFilename());
    write_fixture(other_user_receipt, "foreign user record must remain untouched");
    auto recovery_record = make_record(released);
    PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
    rejects([&] { ReadRecovery(recovery_installation); }); // Same payload is not a meaningful restore.
    auto no_previous        = recovery_record;
    no_previous["previous"] = nullptr;
    PublishRecovery(recovery_directory, recovery_installation.identity, no_previous);
    rejects([&] { ReadRecovery(recovery_installation); });
    {
      auto foreign = OpenRegular(other_user_receipt);
      assert(ReadBytes(foreign.Get(), 1024) == "foreign user record must remain untouched");
    }
    if (argc == 4) {
      const auto prior_fixture = FromUtf8Path(argv[2]);
      auto       prior_source  = OpenRegular(prior_fixture);
      auto       manifest_file = OpenRegular(FromUtf8Path(argv[3]));
      const auto asset =
          mod_updates::SelectReleaseAsset(ReadBytes(manifest_file.Get(), mod_updates::max_package_manifest_bytes),
                                          "v2.4.0", mod_updates::Channel::Release, "version.dll");
      assert(asset);
      const Package prior_package{asset->tag, asset->version, asset->source_commit, asset->sha256,
                                  asset->profiles_revision};
      VerifyCandidate(prior_fixture, prior_source.Get(), prior_package);
      SignatureTrust other_signer(prior_fixture, prior_source.Get());
      assert(other_signer.status == ERROR_SUCCESS);
      other_signed_bytes = ReadBytes(prior_source.Get(), mod_updates::max_windows_update_bytes);
      std::cout << "The older certificate release retains its verified publisher profile.\n";
    }
    // Optional rotated fixture plus explicit tag, version, source and SHA256. These
    // are supplied by the caller's retained receipt, never inferred from the DLL.
    if (argc == 7) {
      const auto    rotated_path = FromUtf8Path(argv[2]);
      auto          rotated_file = OpenRegular(rotated_path);
      const Package rotated{argv[3], argv[4], argv[5], argv[6], STFC_PROFILES_SOURCE_REVISION};
      VerifyCandidate(rotated_path, rotated_file.Get(), rotated);
      SignatureTrust rotated_trust(rotated_path, rotated_file.Get());
      auto*          rotated_data   = WTHelperProvDataFromStateData(rotated_trust.state.hWVTStateData);
      auto*          rotated_signer = WTHelperGetProvSignerFromChain(rotated_data, 0, FALSE, 0);
      assert(build_identity::windows::IsUpdatePublisher(rotated_signer));
      const auto fingerprint = [](PCCERT_CONTEXT certificate) {
        std::array<BYTE, 32> value{};
        DWORD                length = static_cast<DWORD>(value.size());
        assert(CryptHashCertificate2(L"SHA256", 0, nullptr, certificate->pbCertEncoded, certificate->cbCertEncoded,
                                     value.data(), &length)
               && length == value.size());
        return value;
      };
      assert(fingerprint(publisher->pasCertChain[0].pCert) != fingerprint(rotated_signer->pasCertChain[0].pCert));
      const auto rotated_bytes = ReadBytes(rotated_file.Get(), mod_updates::max_windows_update_bytes);
      write_fixture(recovery_installation.dll, rotated_bytes);
      auto rotated_record                  = make_record(released);
      rotated_record["current"]["package"] = PackageJson(rotated);
      PublishRecovery(recovery_directory, recovery_installation.identity, rotated_record);
      {
        auto ready = ReadRecovery(recovery_installation);
        assert(ready.current_package.sha256 == rotated.sha256 && ready.previous_package.sha256 == released.sha256);
      }
      write_fixture(recovery_installation.dll, signed_bytes);
      other_signed_bytes = rotated_bytes;
      std::cout << "Rotated signer admission and current/previous recovery across certificate renewals passed.\n";
    }
    // PE CheckSum is outside Authenticode's image digest. This disposable same-version variant exercises
    // distinct byte identities while still requiring real WinTrust/source/version/Profiles verification.
    // It is not a second released version and is never executed or installed into a game.
    auto             prior_bytes = signed_bytes;
    IMAGE_DOS_HEADER signed_dos{};
    std::memcpy(&signed_dos, prior_bytes.data(), sizeof(signed_dos));
    const auto checksum_offset = static_cast<size_t>(signed_dos.e_lfanew) + offsetof(IMAGE_NT_HEADERS64, OptionalHeader)
                                 + offsetof(IMAGE_OPTIONAL_HEADER64, CheckSum);
    assert(checksum_offset + sizeof(DWORD) <= prior_bytes.size());
    prior_bytes[checksum_offset] ^= 1;
    auto   prior_package = changed_profiles;
    Sha256 prior_digest;
    prior_digest.Add(prior_bytes);
    prior_package.sha256 = prior_digest.Finish();
    assert(prior_package.sha256 != released.sha256);
    write_fixture(prior_path, prior_bytes);
    {
      auto prior_reader = OpenRegular(prior_path);
      VerifyCandidate(prior_path, prior_reader.Get(), prior_package);
    }
    recovery_record                     = make_record(prior_package);
    auto cross_channel                  = recovery_record;
    cross_channel["current"]["package"] = PackageJson(prerelease);
    PublishRecovery(recovery_directory, recovery_installation.identity, cross_channel);
    // Cross-channel metadata is allowed, but each retained payload must authenticate its exact label.
    rejects([&] { ReadRecovery(recovery_installation); });
    auto prior_pre    = prior_package;
    prior_pre.tag     = prerelease.tag;
    prior_pre.version = prerelease.version;
    cross_channel     = make_record(prior_pre);
    PublishRecovery(recovery_directory, recovery_installation.identity, cross_channel);
    rejects([&] { ReadRecovery(recovery_installation); });
    PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
    std::string confirmed_identity;
    {
      auto ready = ReadRecovery(recovery_installation);
      assert(ready.previous_package.tag == "v2.5.0" && ready.current_package.tag == "v2.5.0");
      assert(ready.previous_package.profiles_revision == changed_profiles.profiles_revision
             && ready.current_package.profiles_revision == released.profiles_revision);
      assert(ready.previous_package.sha256 != ready.current_package.sha256);
      confirmed_identity = ready.identity;
      assert(mod_updates::LowerHex(confirmed_identity, 64));
    }
    PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
    {
      auto changed = ReadRecovery(recovery_installation);
      assert(changed.identity != confirmed_identity);
    }
    write_fixture(prior_path, "unsigned replacement");
    rejects([&] { ReadRecovery(recovery_installation); });
    write_fixture(prior_path, prior_bytes);
    recovery_record = make_record(prior_package);
    PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
    const auto saved_current = recovery_directory / L"manual-install-saved.dll";
    assert(MoveFileW(recovery_installation.dll.c_str(), saved_current.c_str()));
    write_fixture(recovery_installation.dll, signed_bytes);
    rejects([&] { ReadRecovery(recovery_installation); }); // Same bytes with a new identity invalidate stale history.

    // Offline admission is intentionally separate: damaged or missing current bytes can be repaired,
    // while the retained previous DLL still receives the complete production verification above.
    recovery_record = make_record(prior_package);
    PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
    const auto offline_selection = [&] {
      auto history = ReadRecoveryHistory(recovery_installation);
      auto target  = ReadOfflineTarget(recovery_installation, history);
      return OfflineSelectionIdentity(history, target);
    };
    const auto publish_repair = [&](const nlohmann::json& record) {
      PublishRecovery(recovery_directory, recovery_installation.identity, record);
    };
    if (other_signed_bytes) {
      write_fixture(recovery_installation.dll, *other_signed_bytes);
      rejects([&] { offline_selection(); });
      auto unchanged = OpenRegular(recovery_installation.dll);
      assert(ReadBytes(unchanged.Get(), mod_updates::max_windows_update_bytes) == *other_signed_bytes);
    }
    write_fixture(recovery_installation.dll, signed_bytes);
    const auto fail_publication = [](const nlohmann::json&) { throw std::runtime_error("fixture receipt failure"); };
    const auto read_target      = [&] {
      auto target = OpenRegular(recovery_installation.dll);
      return ReadBytes(target.Get(), mod_updates::max_windows_update_bytes);
    };
    auto selected = offline_selection();
    {
      const auto           original_selection = selected;
      HiddenRecoveryWindow recovery;
      recovery.state.text = L"Installation:\nC:\\fixture\\game\n\nInstalled: 2.5.0";
      recovery.Create(recovery_directory);
      assert(SendMessageW(recovery.state.label, EM_GETLINECOUNT, 0, 0) == 4);
      SetRecoveryText(recovery.state.label, L"Already\r\nWindows\nlines");
      assert(SendMessageW(recovery.state.label, EM_GETLINECOUNT, 0, 0) == 3);
      write_fixture(prior_path, "damaged disposable backup");
      recovery.CheckAgain();
      assert(recovery.state.selection.empty() && recovery.state.result.starts_with("Recovery stopped:"));
      wchar_t label[64]{};
      GetWindowTextW(recovery.state.restore, label, 64);
      assert(std::wstring_view(label) == L"Check again");

      write_fixture(prior_path, prior_bytes);
      write_fixture(recovery_installation.dll, "changed damaged target, retained exactly");
      recovery_record = make_record(prior_package);
      PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
      recovery.CheckAgain();
      const auto fresh = InspectOfflineSelection(recovery_installation);
      assert(recovery.state.selection == fresh.identity && fresh.identity != original_selection
             && recovery.state.previous_version == fresh.version);
      GetWindowTextW(recovery.state.restore, label, 64);
      assert(std::wstring_view(label) == L"Restore previous version");
      rejects([&] { CommitOfflineRepair(recovery_installation, original_selection, publish_repair); });
      assert(read_target() == "changed damaged target, retained exactly");
      auto previous = OpenRegular(prior_path);
      assert(ReadBytes(previous.Get(), mod_updates::max_windows_update_bytes) == prior_bytes);
      assert(GetDlgItem(recovery.window, IDCANCEL) && GetDlgItem(recovery.window, 4));
      SendMessageW(recovery.window, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
      assert(!IsWindow(recovery.window));
      recovery.window = nullptr;
      std::cout << "Hidden recovery window: failed inspection, enabled retry and fresh selection passed.\n";
    }
    write_fixture(recovery_installation.dll, signed_bytes);
    recovery_record = make_record(prior_package);
    PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
    selected = offline_selection();
    rejects([&] { CommitOfflineRepair(recovery_installation, selected, fail_publication); });
    assert(read_target() == signed_bytes);
    {
      auto history = ReadRecovery(recovery_installation);
      assert(history.current_package.sha256 == released.sha256);
    }

    write_fixture(recovery_installation.dll, "damaged original bytes, retained exactly");
    rejects([&] { ReadRecovery(recovery_installation); });
    selected = offline_selection();
    write_fixture(recovery_installation.dll, "different damaged bytes after selection");
    rejects([&] { CommitOfflineRepair(recovery_installation, selected, publish_repair); });
    assert(read_target() == "different damaged bytes after selection");
    selected = offline_selection();
    rejects([&] { CommitOfflineRepair(recovery_installation, selected, fail_publication); });
    assert(read_target() == "different damaged bytes after selection");
    CommitOfflineRepair(recovery_installation, offline_selection(), publish_repair);
    assert(read_target() == prior_bytes);
    {
      auto receipt = OpenRegular(recovery_root / RecoveryFilename());
      auto record  = UnprotectRecovery(ReadBytes(receipt.Get(), 128 * 1024), recovery_installation.identity);
      assert(record.at("previous").is_null());
      auto damaged = OpenRegular(recovery_root / Wide(record.at("transaction").get<std::string>()) / L"damaged.dll");
      assert(ReadBytes(damaged.Get(), 1024) == "different damaged bytes after selection");
    }

    write_fixture(recovery_installation.dll, signed_bytes);
    recovery_record = make_record(prior_package);
    PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
    assert(DeleteFileW(recovery_installation.dll.c_str()));
    selected = offline_selection();
    write_fixture(recovery_installation.dll, "a file appeared after selecting an absent target");
    rejects([&] { CommitOfflineRepair(recovery_installation, selected, publish_repair); });
    assert(read_target() == "a file appeared after selecting an absent target");
    assert(DeleteFileW(recovery_installation.dll.c_str()));
    rejects([&] { CommitOfflineRepair(recovery_installation, offline_selection(), fail_publication); });
    assert(!std::filesystem::exists(recovery_installation.dll));
    CommitOfflineRepair(recovery_installation, offline_selection(), publish_repair);
    assert(read_target() == prior_bytes);

    write_fixture(recovery_installation.dll, signed_bytes);
    recovery_record = make_record(prior_package);
    PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record);
    const auto alias = recovery_directory / L"linked-active.dll";
    assert(CreateHardLinkW(alias.c_str(), recovery_installation.dll.c_str(), nullptr));
    rejects([&] { offline_selection(); });
    assert(DeleteFileW(alias.c_str()));
    // A distinct valid signed byte image is a stale manual installation, not damaged-current admission.
    write_fixture(recovery_installation.dll, prior_bytes);
    rejects([&] { offline_selection(); });
    write_fixture(recovery_installation.dll, signed_bytes);
    std::cout << "Offline damaged/missing repair, injected atomic rollback, stale target, hardlink and signed "
                 "replacement refusal passed.\n";

    const auto entry_record = nlohmann::json{{"schema", recovery_entry_schema}, {"workerSha256", released.sha256}};
    const auto entry_protected =
        ProtectLocalRecord(entry_record, recovery_installation.identity, recovery_entry_schema);
    assert(UnprotectLocalRecord(entry_protected, recovery_installation.identity, recovery_entry_schema)
           == entry_record);
    rejects([&] { UnprotectRecovery(entry_protected, recovery_installation.identity); });
    rejects([&] { ReadRecoveryEntry(fixture, false); });
    std::cout << "Synthetic same-version recovery history, receipt refresh, tampered backup and stale active identity "
                 "fixtures passed.\n";
    const auto recovery_path = recovery_root / RecoveryFilename();
    write_fixture(recovery_path, corrupted_record);
    rejects([&] { ReadRecovery(recovery_installation); });
    rejects([&] { PublishRecovery(recovery_directory, recovery_installation.identity, recovery_record); });
    const auto marker_offset = ProfilesMarkerOffset(signed_bytes);
    for (const auto missing : {false, true}) {
      auto damaged = signed_bytes;
      if (missing) {
        const auto name = damaged.find(marker);
        assert(name != std::string::npos);
        damaged[name] = 'X';
      } else
        std::memset(damaged.data() + marker_offset, 0, sizeof(DWORD));
      const auto damaged_path   = folder / (missing ? L"missing-contract.dll" : L"zero-contract.dll");
      auto       damaged_writer = CreateRegular(damaged_path);
      WriteBytes(damaged_writer.Get(), damaged);
      auto damaged_reader = RetainReadOnly(damaged_writer, damaged_path);
      rejects([&] { VerifyProfilesMarker(damaged_reader.Get()); });
    }
    for (const auto wrong_source : {false, true}) {
      auto mismatch = released;
      if (wrong_source)
        mismatch.source_commit = std::string(40, '0');
      else {
        mismatch.tag     = "v2.4.0";
        mismatch.version = "2.4.0";
      }
      rejects([&] { VerifyCandidate(fixture, signed_file.Get(), mismatch); });
    }
    std::cout
        << "Signed release hash, publisher, timestamp, PE version/source and Profiles DATA contract fixture passed.\n";
  }
  std::cout
      << "Windows update validation, sharing, atomic replacement/rollback and captured-cwd fixtures passed. Retained: "
      << folder.string() << '\n';
  return 0;
}

void RestartOpenCases()
{
  using namespace mod_updates::windows;
  // A normal-length DLL path with a per-user restart record beyond legacy MAX_PATH.
  auto folder = std::filesystem::temp_directory_path() / Wide(NewTransactionId());
  while (folder.native().size() < 80)
    folder += L"x";
  const auto directory = folder / update_folder / recovery_hosts / std::wstring(64, L'a');
  const auto host      = directory / L"recovery.dll";
  assert(host.native().size() < MAX_PATH && (directory / RecoveryEntryFilename()).native().size() >= MAX_PATH);
  const auto expect_failure = [&](bool committed, auto action, std::string_view role, DWORD code) {
    try {
      WithReopenStatus(committed, action);
      assert(false);
    } catch (const std::runtime_error& error) {
      const std::string_view message(error.what());
      assert(message.starts_with(committed ? "Update installed." : "Update not confirmed."));
      assert(message.find("Could not open the " + std::string(role) + " (Windows error " + std::to_string(code) + ")")
             != std::string_view::npos);
      assert(message.find(committed ? "stopped sessions" : "check the installed mod") != std::string_view::npos);
      assert(message.find(Utf8Path(folder.filename())) == std::string_view::npos);
    }
  };
  const auto read_entry = [&] { ReadRecoveryEntry(host, false); };
  expect_failure(true, read_entry, "restart cache directory", ERROR_FILE_NOT_FOUND);
  assert(std::filesystem::create_directories(directory));
  expect_failure(
      false, [&] { OpenRegular(folder / L"version.dll", "installed mod"); }, "installed mod", ERROR_FILE_NOT_FOUND);
  expect_failure(true, read_entry, "cached restart helper", ERROR_FILE_NOT_FOUND);
  WriteBytes(CreateRegular(host).Get(), "inert helper fixture");
  expect_failure(true, read_entry, "restart record", ERROR_FILE_NOT_FOUND);

  auto       anchor      = OpenDirectory(directory);
  auto       destination = MutationDirectory(directory, Identity(anchor.Get()));
  const auto files       = RetainedDirectoryPath(anchor.Get());
  const auto incoming    = files / L"entry.writing";
  auto       writer      = CreateRegular(incoming);
  WriteBytes(writer.Get(), "synthetic record");
  auto mutation = RetainForMutation(writer, incoming);
  AtomicReplaceFile(mutation.Get(), destination.Get(), RecoveryEntryFilename(), false);
  expect_failure(true, read_entry, "restart record", ERROR_SHARING_VIOLATION);
  mutation    = Handle{};
  auto record = OpenRegular(files / RecoveryEntryFilename());
  assert(ReadBytes(record.Get(), 1024) == "synthetic record");
}

void RestartFramingCapacity()
{
  using namespace mod_updates::windows;
  nlohmann::json rows = nlohmann::json::array();
  std::string    operand;
  for (int i = 0; i != 2047; ++i)
    operand += "a\\";
  operand += "ab";
  for (int i = 0; i != 64; ++i)
    rows.push_back({{"processId", 100 + i},
                    {"started", 1000 + i},
                    {"executable", "C:/fixture/prime.exe"},
                    {"workingDirectory", "C:/fixture"},
                    {"profileId", ""},
                    {"label", "Ordinary login"},
                    {"arguments", {"-ccm", operand, "-logFile", operand}},
                    {"phase", "running"},
                    {"message", ""},
                    {"reopen", true},
                    {"restartedProcessId", 0},
                    {"restartedStarted", 0}});
  const auto plan = nlohmann::json{{"schema", "stfc-profiles-maintenance/v1"},
                                   {"gameDirectory", "C:/fixture"},
                                   {"physicalIdentity", "fixture"},
                                   {"sessions", rows},
                                   {"phase", "stopped"},
                                   {"message", ""}}
                        .dump();
  assert(plan.size() < 1024 * 1024);
  const auto bytes = RestartMessageBytes({{"schema", "stfc-mod-restart/v1"}, {"plan", plan}});
  assert(bytes.size() > 1024 * 1024);
  assert(nlohmann::json::parse(bytes).at("plan").get<std::string>() == plan);
  // Exercise the actual message transport with a small kernel pipe buffer;
  // serialization capacity must not depend on reserving huge pipe buffers.
  const auto pipe_name = L"\\\\.\\pipe\\stfc-restart-fixture-" + std::to_wstring(GetCurrentProcessId()) + L"-"
                         + std::to_wstring(GetTickCount64());
  Handle server(CreateNamedPipeW(pipe_name.c_str(),
                                 PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                 64 * 1024, 64 * 1024, 1000, nullptr));
  assert(bool(server));
  Handle client(CreateFileW(pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED, nullptr));
  assert(bool(client));
  DWORD mode = PIPE_READMODE_MESSAGE;
  assert(SetNamedPipeHandleState(client.Get(), &mode, nullptr, nullptr));
  Handle     event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
  OVERLAPPED connection{};
  connection.hEvent           = event.Get();
  const bool connected        = ConnectNamedPipe(server.Get(), &connection);
  const auto connection_error = GetLastError();
  DWORD      transferred      = 0;
  if (!connected && connection_error != ERROR_PIPE_CONNECTED)
    CompleteIo(server.Get(), connection, false, connection_error, transferred);
  auto       writer   = std::async(std::launch::async, [&] {
    WriteRestartMessage(server.Get(), {{"schema", "stfc-mod-restart/v1"}, {"plan", plan}});
  });
  const auto received = ReadRestartMessage(client.Get(), 15000);
  writer.get();
  assert(received.at("plan").get<std::string>() == plan);
  const auto maximum = RestartMessageBytes({{"data", std::string(restart_message_limit - 11, 'x')}});
  assert(maximum.size() == restart_message_limit);
  bool refused = false;
  try {
    (void)RestartMessageBytes({{"data", std::string(restart_message_limit - 10, 'x')}});
  } catch (const std::exception&) {
    refused = true;
  }
  assert(refused);
}

void PreviewVisibility()
{
  using namespace mod_updates::windows;
  const auto executable = ProcessPath(GetCurrentProcess());
  for (const bool hidden_control : {false, true}) {
    auto startup = InteractiveHostStartup();
    if (hidden_control)
      startup.wShowWindow = SW_HIDE;
    auto                command = QuoteArgument(executable.native()) + L" --preview-visibility-probe";
    PROCESS_INFORMATION process{};
    assert(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                          nullptr, &startup, &process));
    Handle     child(process.hProcess), thread(process.hThread);
    const auto completed = WaitForSingleObject(child.Get(), 10000);
    if (completed != WAIT_OBJECT_0) {
      TerminateProcess(child.Get(), 192);
      WaitForSingleObject(child.Get(), 5000);
    }
    assert(completed == WAIT_OBJECT_0);
    DWORD exit_code = 0;
    assert(GetExitCodeProcess(child.Get(), &exit_code));
    assert(exit_code == (hidden_control ? 0x53464844 : 0));
  }
}

void ExitedMaintenanceParent()
{
  using namespace mod_updates::windows;
  const auto executable = SystemHost();
  auto       command  = QuoteArgument(executable.native()); // No DLL or entry point is loaded by this disposable host.
  auto       startup  = InteractiveHostStartup();
  startup.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION process{};
  assert(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                        &process));
  Handle     child(process.hProcess), thread(process.hThread);
  const auto created   = ProcessCreation(child.Get());
  const auto completed = WaitForSingleObject(child.Get(), 5000);
  if (completed != WAIT_OBJECT_0) {
    TerminateProcess(child.Get(), 193); // Only this exact disposable process, never a game or another host.
    WaitForSingleObject(child.Get(), 5000);
  }
  assert(completed == WAIT_OBJECT_0);
  // Retain the process object so OpenProcess can succeed after image-path
  // inspection has stopped working, exactly as the live CLI handoff observed.
  AwaitMaintenanceHostExit(process.dwProcessId, created);
  bool refused = false;
  try {
    AwaitMaintenanceHostExit(process.dwProcessId, created + 1);
  } catch (const std::exception&) {
    refused = true;
  }
  assert(refused);
}

void SignedShortcutCases(const std::filesystem::path& current_input, const std::filesystem::path& previous_input)
{
  using namespace mod_updates::windows;
  ComApartment apartment;
  // Leave room for the cached helper path passed to Windows Shell.
  const auto folder = std::filesystem::temp_directory_path() / (L"stfc-ln-" + Wide(NewTransactionId().substr(0, 16)));
  assert(std::filesystem::create_directory(folder));
  {
    auto executable = CreateRegular(folder / L"prime.exe");
    WriteBytes(executable.Get(), "Non-executable installation fixture; never launched.");
  }
  const auto retain = [&](const std::filesystem::path& input) {
    auto       source    = OpenRegular(input);
    const auto directory = folder / update_folder / recovery_hosts / Wide(HashFile(source.Get()));
    std::filesystem::create_directories(directory);
    const auto path   = directory / L"recovery.dll";
    auto       writer = CreateRegular(path);
    CopyFileBytes(source.Get(), writer.Get());
    return path;
  };
  const auto old_path = retain(previous_input), new_path = retain(current_input);
  const auto rejects = [](auto&& action) {
    bool refused = false;
    try {
      action();
    } catch (const std::exception&) {
      refused = true;
    }
    assert(refused);
  };
  auto next = ReadMaintenanceEntry(new_path, MaintenanceEntryUse::ShortcutOwnership);
  assert(next.signed_host && !next.record);
  // Ownership of an older signed helper is separate from admission of the currently loaded worker.
  rejects([&] { (void)ReadMaintenanceEntry(old_path); });
  for (const bool corrupt_record : {false, true}) {
    if (corrupt_record) {
      auto directory = OpenDirectory(old_path.parent_path());
      auto record    = CreateRegular(RetainedDirectoryPath(directory.Get()) / RecoveryEntryFilename());
      WriteBytes(record.Get(), "corrupt shortcut-owner record fixture");
    }
    auto prior = ReadMaintenanceEntry(old_path, MaintenanceEntryUse::ShortcutOwnership);
    assert(prior.signed_host && !prior.record);
    for (const auto& [filename, entry] :
         {std::pair{profiles_shortcut, L"STFCModProfilesV1"}, std::pair{recovery_shortcut, L"STFCModRecoveryV1"}}) {
      PublishHostedShortcut(prior, filename, entry, L"Disposable old signed worker");
      CheckHostedShortcut(folder / filename, old_path, entry);
      PublishHostedShortcut(next, filename, entry, L"Disposable refreshed signed worker");
      CheckHostedShortcut(folder / filename, new_path, entry);
    }
    rejects([&] { (void)ReadMaintenanceEntry(old_path); });
  }
  // The old cached worker can disappear while a newer signed worker survives.
  // Normal refresh preserves the orphaned link; explicit repair retains the
  // exact old .lnk before replacing its generated target.
  {
    auto prior = ReadMaintenanceEntry(old_path, MaintenanceEntryUse::ShortcutOwnership);
    PublishHostedShortcut(prior, maintenance_shortcut, L"STFCModMaintenanceV1", L"Disposable stale link");
  }
  assert(DeleteFileW(old_path.c_str()));
  std::string old_link_hash;
  {
    auto old      = OpenRegular(folder / maintenance_shortcut);
    old_link_hash = HashFile(old.Get());
  }
  rejects([&] { PublishHostedShortcut(next, maintenance_shortcut, L"STFCModMaintenanceV1", L"Automatic refresh"); });
  PublishHostedShortcut(next, maintenance_shortcut, L"STFCModMaintenanceV1", L"Explicit repair", true);
  CheckHostedShortcut(folder / maintenance_shortcut, new_path, L"STFCModMaintenanceV1");
  bool preserved_old_link = false;
  for (const auto& item : std::filesystem::directory_iterator(folder / update_folder)) {
    if (!item.path().filename().native().starts_with(L"preserved-shortcut-"))
      continue;
    auto saved = OpenRegular(item.path());
    preserved_old_link |= HashFile(saved.Get()) == old_link_hash;
  }
  assert(preserved_old_link);
  {
    auto source = OpenRegular(current_input);
    auto writer = CreateRegular(folder / L"version.dll");
    CopyFileBytes(source.Get(), writer.Get());
  }
  next.host = Handle{};
  assert(DeleteFileW(new_path.c_str()));
  next = RetainSignedMaintenanceEntry(next.installation);
  assert(next.signed_host && HashFile(next.host.Get()) == Utf8Path(new_path.parent_path().filename()));
  next.host = Handle{};
  assert(DeleteFileW(new_path.c_str()));
  {
    auto writer = CreateRegular(new_path);
    WriteBytes(writer.Get(), "damaged derived worker cache; installed signed DLL remains intact");
  }
  next = RetainSignedMaintenanceEntry(next.installation);
  assert(next.signed_host && HashFile(next.host.Get()) == Utf8Path(new_path.parent_path().filename()));
  bool preserved_bad_worker = false;
  for (const auto& item : std::filesystem::directory_iterator(new_path.parent_path()))
    preserved_bad_worker |= item.path().filename().native().starts_with(L"superseded-worker-");
  assert(preserved_bad_worker);
  const auto shortcut = folder / profiles_shortcut;
  {
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    assert(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))));
    Microsoft::WRL::ComPtr<IPersistFile> persisted;
    assert(SUCCEEDED(link.As(&persisted)) && SUCCEEDED(persisted->Load(shortcut.c_str(), STGM_READWRITE)));
    assert(
        SUCCEEDED(link->SetArguments((HostedShortcutArguments(new_path, L"STFCModProfilesV1") + L" extra").c_str())));
    assert(SUCCEEDED(persisted->Save(shortcut.c_str(), TRUE)));
  }
  std::string unrelated_hash;
  {
    auto original  = OpenRegular(shortcut);
    unrelated_hash = HashFile(original.Get());
  }
  rejects([&] { PublishHostedShortcut(next, profiles_shortcut, L"STFCModProfilesV1", L"Must not replace"); });
  rejects([&] { PublishHostedShortcut(next, profiles_shortcut, L"STFCModProfilesV1", L"Must not repair", true); });
  const auto repair = RepairHostedShortcuts(next);
  assert(repair.find("Some shortcuts were kept:") != std::string::npos);
  assert(repair.find(Utf8Path(profiles_shortcut)) != std::string::npos);
  auto preserved = OpenRegular(shortcut);
  assert(HashFile(preserved.Get()) == unrelated_hash);
  const auto wrong_directory = folder / L"another-installation";
  assert(std::filesystem::create_directory(wrong_directory));
  std::filesystem::copy_file(folder / recovery_shortcut, wrong_directory / recovery_shortcut);
  rejects([&] { CheckHostedShortcut(wrong_directory / recovery_shortcut); });
  {
    auto source = OpenRegular(previous_input);
    auto bytes  = ReadBytes(source.Get(), mod_updates::max_windows_update_bytes);
    assert(bytes.size() > 4096);
    bytes[4096] ^= 1;
    Sha256 digest;
    digest.Add(bytes);
    const auto directory = folder / update_folder / recovery_hosts / Wide(digest.Finish());
    std::filesystem::create_directories(directory);
    const auto path   = directory / L"recovery.dll";
    auto       writer = CreateRegular(path);
    WriteBytes(writer.Get(), bytes);
    auto tampered = RetainReadOnly(writer, path);
    rejects([&] { (void)ReadMaintenanceEntry(path, MaintenanceEntryUse::ShortcutOwnership); });
  }
  std::cout << "Signed shortcut refresh passed: absent/corrupt old records, cross-version ownership, strict loaded "
               "worker, unrelated shortcut preservation, cross-installation and tampered-worker refusal. Retained: "
            << Utf8Path(folder) << '\n';
}

int SignedBackupCases(const std::filesystem::path& current_input, const std::filesystem::path& previous_input)
{
  using namespace mod_updates::windows;
  const Package current{"v2.7.0", "2.7.0", "60e35766a27d8a5ae5731d258b9cc871aca4840e",
                        "513a04f47fafee70d824a1ad823372cba4fcadbb8b87d6b8c7e6c209f245b6c3",
                        "2d524d5b3a0c80372686793b0394e65561865cc4"};
  const Package previous{"v2.6.2", "2.6.2", "70ac43424b8e8f83f8fc57f35a45fc1248ff433b",
                         "6a5e8500bec72bebf8f772b035921ed6f6edcd539f6e4c08c80b85a6ce54d519",
                         "c0250915f5aad6f27a0aaaeca0633e2d1a1024f9"};
  auto          current_source  = OpenRegular(current_input);
  auto          previous_source = OpenRegular(previous_input);
  VerifyCandidate(current_input, current_source.Get(), current);
  VerifyCandidate(previous_input, previous_source.Get(), previous);
  const auto folder =
      std::filesystem::temp_directory_path() / (L"stfc-signed-backup-fixture-" + Wide(NewTransactionId()));
  assert(std::filesystem::create_directory(folder));
  Installation installation;
  installation.directory  = std::filesystem::canonical(folder);
  installation.dll        = installation.directory / L"version.dll";
  installation.executable = installation.directory / L"prime.exe";
  installation.ancestry   = RetainDirectoryChain(installation.directory);
  installation.identity   = Identity(installation.ancestry.back().Get());
  const auto root         = installation.directory / update_folder;
  const auto transaction  = NewTransactionId();
  const auto directory    = root / Wide(transaction);
  std::filesystem::create_directories(directory);
  const auto copy = [](HANDLE source, const std::filesystem::path& path) {
    auto writer = CreateRegular(path);
    CopyFileBytes(source, writer.Get());
    return IdentityJson(writer.Get());
  };
  const auto current_identity  = copy(current_source.Get(), installation.dll);
  const auto previous_identity = copy(previous_source.Get(), directory / L"previous.dll");
  const auto cached_current    = root / recovery_hosts / Wide(current.sha256);
  assert(std::filesystem::create_directories(cached_current));
  copy(current_source.Get(), cached_current / L"recovery.dll");
  const auto record =
      nlohmann::json{{"schema", "stfc-mod-verified-recovery/v1"},
                     {"installationIdentity", IdentityJson(installation.identity)},
                     {"transaction", transaction},
                     {"current", {{"package", PackageJson(current)}, {"identity", current_identity}}},
                     {"previous", {{"package", PackageJson(previous)}, {"identity", previous_identity}}}};
  const auto record_path = root / RecoveryFilename();
  {
    auto writer = CreateRegular(record_path);
    WriteBytes(writer.Get(), ProtectRecovery(record, installation.identity));
  }
  const auto rejects = [](auto&& action) {
    bool refused = false;
    try {
      action();
    } catch (const std::exception&) {
      refused = true;
    }
    assert(refused);
  };
  const auto intact = InspectOfflineSelection(installation);
  assert(intact.version == previous.version && !intact.identity.empty());
  {
    auto backup = ReadMaintenanceBackup(installation, intact.identity);
    assert(PackageJson(backup.package) == PackageJson(previous)
           && backup.bytes == ReadBytes(previous_source.Get(), mod_updates::max_windows_update_bytes));
    RequireMaintenanceBackupUnchanged(installation, backup.selection, backup.package);
    rejects([&] { RequireMaintenanceBackupUnchanged(installation, backup.selection, current); });
  }
  assert(DeleteFileW(installation.dll.c_str()));
  const auto missing = InspectOfflineSelection(installation);
  assert(missing.version == previous.version && missing.identity != intact.identity);
  rejects([&] { (void)ReadMaintenanceBackup(installation, intact.identity); });
  RequireMaintenanceBackupUnchanged(installation, missing.identity, previous);
  {
    auto writer = CreateRegular(installation.dll);
    WriteBytes(writer.Get(), "damaged DLL fixture; never executable");
  }
  const auto damaged = InspectOfflineSelection(installation);
  assert(damaged.version == previous.version && damaged.identity != missing.identity);
  {
    auto backup = ReadMaintenanceBackup(installation, damaged.identity);
    RequireMaintenanceBackupUnchanged(installation, backup.selection, backup.package);
  }
  assert(DeleteFileW(installation.dll.c_str()));
  copy(previous_source.Get(), installation.dll);
  rejects([&] { (void)InspectOfflineSelection(installation); });
  rejects([&] { RequireMaintenanceBackupUnchanged(installation, damaged.identity, previous); });
  assert(DeleteFileW(installation.dll.c_str()));
  assert(InspectOfflineSelection(installation).version == previous.version);
  assert(DeleteFileW(record_path.c_str()));
  rejects([&] { (void)InspectOfflineSelection(installation); });
  {
    auto writer = CreateRegular(record_path);
    WriteBytes(writer.Get(), "corrupt local history fixture");
  }
  rejects([&] { (void)InspectOfflineSelection(installation); });
  // A same-payload reinstall keeps the last distinct signed rollback package,
  // and the superseded authenticated record remains independently discoverable.
  assert(DeleteFileW(record_path.c_str()));
  copy(current_source.Get(), installation.dll);
  {
    auto file                        = OpenRegular(installation.dll);
    auto refreshed                   = record;
    refreshed["current"]["identity"] = IdentityJson(file.Get());
    PublishRecovery(installation.directory, installation.identity, refreshed);
  }
  const auto repaired_directory = root / Wide(NewTransactionId());
  assert(std::filesystem::create_directory(repaired_directory));
  {
    MaintenanceReinstall operation;
    operation.installation.directory = installation.directory;
    operation.installation.identity  = installation.identity;
    operation.package                = current;
    operation.previous_package       = current;
    operation.baseline.hash          = current.sha256;
    operation.directory              = repaired_directory;
    operation.candidate              = OpenRegular(installation.dll);
    PublishObservedRecovery(operation);
  }
  {
    auto restored = ReadRecovery(installation);
    assert(PackageJson(restored.previous_package) == PackageJson(previous));
    assert(restored.record.at("transaction") == transaction);
  }
  assert(DeleteFileW(record_path.c_str()));
  const auto missing_record_candidates = [&] {
    auto target = ObserveMaintenanceTarget(installation);
    return ReadLocalBackups(installation, target);
  }();
  assert(!missing_record_candidates.empty());
  assert(std::ranges::any_of(missing_record_candidates, [&](const auto& item) {
    return item.package.sha256 == current.sha256 && item.path == cached_current / L"recovery.dll";
  }));
  const auto selected_local = std::ranges::find_if(missing_record_candidates, [&](const auto& item) {
                                return item.package.sha256 == previous.sha256;
                              })->selection;
  {
    auto backup = ReadMaintenanceBackup(installation, selected_local);
    assert(PackageJson(backup.package) == PackageJson(previous));
    RequireMaintenanceBackupUnchanged(installation, selected_local, previous);
  }
  {
    auto writer = CreateRegular(record_path);
    WriteBytes(writer.Get(), "interrupted active record publication");
  }
  RequireMaintenanceBackupUnchanged(installation, selected_local, previous);
  assert(DeleteFileW(installation.dll.c_str()));
  copy(current_source.Get(), installation.dll);
  rejects([&] { RequireMaintenanceBackupUnchanged(installation, selected_local, previous); });
  // A protected pre-commit intent independently retains the previous package
  // if active history publication never happened at all.
  const auto interrupted = root / Wide(NewTransactionId());
  assert(std::filesystem::create_directory(interrupted));
  copy(previous_source.Get(), interrupted / L"previous.dll");
  const auto intent = nlohmann::json{{"schema", "stfc-mod-observed-reinstall/v1"},
                                     {"installationIdentity", IdentityJson(installation.identity)},
                                     {"transaction", Utf8Path(interrupted.filename())},
                                     {"previousPackage", PackageJson(previous)}};
  {
    auto writer = CreateRegular(interrupted / L"maintenance.dat");
    WriteBytes(writer.Get(), ProtectLocalRecord(intent, installation.identity, "stfc-mod-observed-reinstall/v1"));
  }
  {
    auto       target     = ObserveMaintenanceTarget(installation);
    const auto candidates = ReadLocalBackups(installation, target);
    assert(
        std::ranges::any_of(candidates, [&](const auto& item) { return item.path == interrupted / L"previous.dll"; }));
  }
  assert(DeleteFileW((interrupted / L"previous.dll").c_str()));
  {
    auto writer = CreateRegular(interrupted / L"previous.dll");
    WriteBytes(writer.Get(), "damaged retained package; never loadable");
  }
  {
    auto       target     = ObserveMaintenanceTarget(installation);
    const auto candidates = ReadLocalBackups(installation, target);
    assert(
        std::ranges::none_of(candidates, [&](const auto& item) { return item.path == interrupted / L"previous.dll"; }));
  }
  std::cout << "Signed offline backup eligibility passed: intact, missing, damaged, replaced, absent/corrupt history. "
               "Retained: "
            << Utf8Path(folder) << '\n';
  SignedShortcutCases(current_input, previous_input);
  return 0;
}

int main(int argc, char** argv)
{
  try {
    if (argc == 4 && std::string_view(argv[1]) == "--signed-backup-fixture")
      return SignedBackupCases(mod_updates::windows::FromUtf8Path(argv[2]),
                               mod_updates::windows::FromUtf8Path(argv[3]));
    if (argc == 1) {
      PreviewVisibility();
      RestartOpenCases();
      RestartFramingCapacity();
      ExitedMaintenanceParent();
    }
    return Cases(argc, argv);
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}

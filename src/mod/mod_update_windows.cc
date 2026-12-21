#include "mod_update_windows.h"

#if _WIN32
#include "../platform/windows/resources.h"
#include "arguments.h"
#include "build_identity.h"
#include "profile_bootstrap.h"
#include "release_package.h"
#include "version.h"
#include "windows_signed_description.h"
#include "windows_signed_publisher.h"
#include "wine_compat.h"

#if STFC_PROFILES_HOST
#include <stfc_profiles/catalog.h>
#include <stfc_profiles/installation.h>
#include <stfc_profiles/maintenance.h>
#include <stfc_profiles/windows_launcher.h>
#include <stfc_profiles/windows_maintenance.h>
#include <stfc_profiles/windows_maintenance_panel.h>
#endif

#include <Windows.h>
#include <bcrypt.h>
#include <propkey.h>
#include <propsys.h>
#include <sddl.h>
#include <shlobj.h>
#include <softpub.h>
#include <tlhelp32.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <winver.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace mod_updates::windows
{
namespace
{
#if defined(STFC_PROFILES_SOURCE_REVISION)
  constexpr std::string_view update_profiles_revision = STFC_PROFILES_SOURCE_REVISION;
#else
  constexpr std::string_view update_profiles_revision{};
#endif
  constexpr wchar_t update_folder[]        = L".stfc-mod-update-science";
  constexpr wchar_t recovery_shortcut[]    = L"Recover STFC Mod.lnk";
  constexpr wchar_t profiles_shortcut[]    = L"STFC Profiles.lnk";
  constexpr wchar_t maintenance_shortcut[] = L"Update STFC Mod.lnk";
  constexpr wchar_t recovery_hosts[]       = L"recovery-hosts";

  [[noreturn]] void Refuse(const char* reason)
  { throw std::runtime_error(reason); }

  void Require(bool condition, const char* reason)
  {
    if (!condition)
      Refuse(reason);
  }

  class Handle
  {
  public:
    explicit Handle(HANDLE value = INVALID_HANDLE_VALUE)
        : value_(value)
    {
    }
    ~Handle()
    {
      if (*this)
        CloseHandle(value_);
    }
    Handle(const Handle&)            = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept
        : value_(std::exchange(other.value_, INVALID_HANDLE_VALUE))
    {
    }
    Handle& operator=(Handle&& other) noexcept
    {
      if (this != &other) {
        if (*this)
          CloseHandle(value_);
        value_ = std::exchange(other.value_, INVALID_HANDLE_VALUE);
      }
      return *this;
    }
    explicit operator bool() const
    { return value_ != INVALID_HANDLE_VALUE && value_ != nullptr; }
    HANDLE Get() const
    { return value_; }

  private:
    HANDLE value_;
  };

  std::string Hex(const void* bytes, size_t size)
  {
    constexpr char digits[] = "0123456789abcdef";
    const auto*    data     = static_cast<const unsigned char*>(bytes);
    std::string    result(size * 2, '0');
    for (size_t i = 0; i < size; ++i) {
      result[i * 2]     = digits[data[i] >> 4];
      result[i * 2 + 1] = digits[data[i] & 15];
    }
    return result;
  }

  struct FileIdentity {
    uint64_t                      volume = 0;
    std::array<unsigned char, 16> file{};
    bool                          operator==(const FileIdentity&) const = default;
  };

  FileIdentity Identity(HANDLE handle)
  {
    FILE_ID_INFO value{};
    Require(GetFileInformationByHandleEx(handle, FileIdInfo, &value, sizeof(value)),
            "Could not identify the physical update resource.");
    FileIdentity result{value.VolumeSerialNumber};
    std::memcpy(result.file.data(), value.FileId.Identifier, result.file.size());
    return result;
  }

  nlohmann::json IdentityJson(const FileIdentity& value)
  { return {{"volume", value.volume}, {"fileId", Hex(value.file.data(), value.file.size())}}; }
  nlohmann::json IdentityJson(HANDLE handle)
  { return IdentityJson(Identity(handle)); }

  void RegularFile(HANDLE file)
  {
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    FILE_STANDARD_INFO      standard{};
    Require(GetFileInformationByHandleEx(file, FileAttributeTagInfo, &attributes, sizeof(attributes))
                && GetFileInformationByHandleEx(file, FileStandardInfo, &standard, sizeof(standard))
                && !(attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
                && standard.NumberOfLinks == 1 && !standard.DeletePending,
            "Update files must be ordinary files without links or pending deletion.");
  }

  // Session Control displays these errors directly. Identify the operation without exposing paths or user IDs.
  struct UpdateOpenError : std::runtime_error {
    UpdateOpenError(std::string_view role, DWORD code)
        : std::runtime_error("Could not open the " + std::string(role) + " (Windows error " + std::to_string(code)
                             + ").")
    {
    }
  };

  Handle OpenRegular(const std::filesystem::path& path, std::string_view role = "update file")
  {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file) {
      const auto code = GetLastError();
      throw UpdateOpenError(role, code);
    }
    RegularFile(file.Get());
    return file;
  }

  Handle CreateRegular(const std::filesystem::path& path)
  {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, nullptr));
    Require(bool(file), "Could not create a new protected update file; existing files are not overwritten.");
    RegularFile(file.Get());
    return file;
  }

  Handle OpenDirectory(const std::filesystem::path& path, std::string_view role = "update directory")
  {
    Handle                  directory(CreateFileW(path.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                                  FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!directory) {
      const auto code = GetLastError();
      throw UpdateOpenError(role, code);
    }
    FILE_ATTRIBUTE_TAG_INFO info{};
    Require(GetFileInformationByHandleEx(directory.Get(), FileAttributeTagInfo, &info, sizeof(info))
                && (info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                && !(info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT),
            "The update directory or its ancestry is unavailable, redirected, or not a directory.");
    return directory;
  }

  std::vector<Handle> RetainDirectoryChain(const std::filesystem::path& path,
                                           std::string_view             role = "update directory")
  {
    Require(path.is_absolute(), "The physical installation path must be absolute.");
    std::vector<Handle> result;
    auto                current = path.root_path();
    result.push_back(OpenDirectory(current, role));
    for (const auto& component : path.relative_path()) {
      Require(component != L"." && component != L"..", "Installation path contains traversal components.");
      current /= component;
      result.push_back(OpenDirectory(current, role));
    }
    return result;
  }

  std::filesystem::path ModulePath(HMODULE module)
  {
    std::wstring path(32768, L'\0');
    const auto   size = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    Require(size && size < path.size(), "Could not observe the current process/module path.");
    path.resize(size);
    return path;
  }

  void UpdateModuleAnchor() {}

  struct Installation {
    std::filesystem::path dll, directory, executable;
    std::vector<Handle>   ancestry;
    FileIdentity          identity;
  };

  Installation ResolveInstallation()
  {
    HMODULE module = nullptr;
    Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
            "Could not identify the updater's loaded module.");
    const auto dll        = std::filesystem::canonical(ModulePath(module));
    const auto executable = std::filesystem::canonical(ModulePath(nullptr));
    Require(CompareStringOrdinal(dll.filename().c_str(), -1, L"version.dll", -1, TRUE) == CSTR_EQUAL
                && profile_bootstrap::IsPrimeExecutable(executable.native()),
            "Updates require version.dll loaded by the intended prime.exe game process.");
    Installation result;
    result.dll             = dll;
    result.directory       = dll.parent_path();
    result.executable      = executable;
    result.ancestry        = RetainDirectoryChain(result.directory);
    result.identity        = Identity(result.ancestry.back().Get());
    auto executable_parent = OpenDirectory(executable.parent_path());
    Require(result.identity == Identity(executable_parent.Get()),
            "The loaded DLL and game executable do not belong to the same physical installation.");
    return result;
  }

  void SeekStart(HANDLE file)
  { Require(SetFilePointerEx(file, {}, nullptr, FILE_BEGIN), "Could not rewind a protected update file."); }

  void WriteBytes(HANDLE file, std::string_view bytes)
  {
    while (!bytes.empty()) {
      const auto count   = static_cast<DWORD>(std::min<size_t>(bytes.size(), 1024 * 1024));
      DWORD      written = 0;
      Require(WriteFile(file, bytes.data(), count, &written, nullptr) && written == count,
              "Could not write the complete staged update; the installed mod is unchanged.");
      bytes.remove_prefix(written);
    }
    Require(FlushFileBuffers(file), "Could not durably flush the staged update.");
  }

  class Sha256
  {
  public:
    Sha256()
    {
      try {
        Require(BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0,
                "Windows SHA-256 provider is unavailable.");
        DWORD size = 0, received = 0;
        Require(BCryptGetProperty(algorithm_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&size), sizeof(size),
                                  &received, 0)
                    >= 0,
                "Could not size Windows SHA-256 state.");
        state_.resize(size);
        Require(BCryptCreateHash(algorithm_, &hash_, state_.data(), size, nullptr, 0, 0) >= 0,
                "Could not create Windows SHA-256 state.");
      } catch (...) {
        if (hash_)
          BCryptDestroyHash(hash_);
        if (algorithm_)
          BCryptCloseAlgorithmProvider(algorithm_, 0);
        throw;
      }
    }
    ~Sha256()
    {
      if (hash_)
        BCryptDestroyHash(hash_);
      if (algorithm_)
        BCryptCloseAlgorithmProvider(algorithm_, 0);
    }
    Sha256(const Sha256&) = delete;
    void Add(std::string_view bytes)
    {
      while (!bytes.empty()) {
        const auto size = static_cast<ULONG>(std::min<size_t>(bytes.size(), 1024 * 1024));
        Require(BCryptHashData(hash_, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())), size, 0) >= 0,
                "Could not hash the update bytes.");
        bytes.remove_prefix(size);
      }
    }
    std::string Finish()
    {
      std::array<unsigned char, 32> bytes{};
      Require(BCryptFinishHash(hash_, bytes.data(), static_cast<ULONG>(bytes.size()), 0) >= 0,
              "Could not finish update SHA-256.");
      return Hex(bytes.data(), bytes.size());
    }

  private:
    BCRYPT_ALG_HANDLE          algorithm_ = nullptr;
    BCRYPT_HASH_HANDLE         hash_      = nullptr;
    std::vector<unsigned char> state_;
  };

  std::string HashFile(HANDLE file)
  {
    SeekStart(file);
    Sha256                      hash;
    std::array<char, 64 * 1024> buffer{};
    for (;;) {
      DWORD read = 0;
      Require(ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr),
              "Could not read the retained update bytes.");
      if (!read)
        break;
      hash.Add({buffer.data(), read});
    }
    return hash.Finish();
  }

  uint64_t FileSize(HANDLE file)
  {
    LARGE_INTEGER size{};
    Require(GetFileSizeEx(file, &size) && size.QuadPart >= 0, "Could not observe update file size.");
    return static_cast<uint64_t>(size.QuadPart);
  }

  ReleaseVersion PackageVersion(const Package& package)
  {
    auto version = ParseReleaseTag(package.tag, Channel::Release);
    if (!version)
      version = ParseReleaseTag(package.tag, Channel::Pre);
    Require(version && version->family == mod_version::Family::Independent && package.tag == "v" + package.version,
            "Windows updates require a canonical independent signed Release or Pre package.");
    return *version;
  }

  void ValidatePackage(const Package& package)
  {
    const auto version = PackageVersion(package);
    Require(std::ranges::all_of(version.base, [](uint64_t value) { return value <= 65535; }),
            "The update version exceeds the Windows version-resource range.");
    Require(LowerHex(package.source_commit, 40) && LowerHex(package.sha256, 64),
            "The update source or SHA-256 is not an exact lowercase hexadecimal identity.");
    Require(LowerHex(package.profiles_revision, 40),
            "The update Profiles source is not an exact lowercase hexadecimal identity.");
  }

  nlohmann::json PackageJson(const Package& package)
  {
    return {{"tag", package.tag},
            {"version", package.version},
            {"sourceCommit", package.source_commit},
            {"sha256", package.sha256},
            {"profilesRevision", package.profiles_revision}};
  }

  Package PackageFromJson(const nlohmann::json& value)
  {
    Package package{value.at("tag").get<std::string>(), value.at("version").get<std::string>(),
                    value.at("sourceCommit").get<std::string>(), value.at("sha256").get<std::string>(),
                    value.at("profilesRevision").get<std::string>()};
    ValidatePackage(package);
    return package;
  }

  bool PositiveNumber(std::string_view text)
  { return mod_version::Number(text, mod_version::max_build_number).has_value(); }

  void VerifyComments(std::wstring_view comments, const Package& package)
  {
    const std::string  expected_prefix = "stfc-identity-v1;distribution=" STFC_DISTRIBUTION_ID ";source=git:"
                                         + package.source_commit + ";base=" + package.source_commit + ";build=github:";
    const std::wstring prefix(expected_prefix.begin(), expected_prefix.end());
    // Named Release and Pre signing both consume this exact CI-produced DLL without restamping its resource.
    constexpr std::wstring_view suffix = L":windows;mode=release;channel=ci";
    Require(comments.size() >= prefix.size() + suffix.size() && comments.starts_with(prefix)
                && comments.ends_with(suffix),
            "The signed DLL's compiled source, distribution, mode or channel differs from the selected package.");
    const auto build = comments.substr(prefix.size(), comments.size() - prefix.size() - suffix.size());
    const auto colon = build.find(L':');
    Require(colon != std::wstring_view::npos && build.find(L':', colon + 1) == std::wstring_view::npos,
            "The signed DLL's build identity is malformed.");
    std::string run, attempt;
    for (const wchar_t character : build.substr(0, colon)) {
      Require(character >= L'0' && character <= L'9', "The signed DLL's producer identity is malformed.");
      run += static_cast<char>(character);
    }
    for (const wchar_t character : build.substr(colon + 1)) {
      Require(character >= L'0' && character <= L'9', "The signed DLL's attempt identity is malformed.");
      attempt += static_cast<char>(character);
    }
    Require(PositiveNumber(run) && PositiveNumber(attempt), "The signed DLL's producer run/attempt is invalid.");
  }

  void VerifyPe(HANDLE file)
  {
    const auto size = FileSize(file);
    Require(size >= sizeof(IMAGE_DOS_HEADER) && size <= max_windows_update_bytes, "Update DLL size is invalid.");
    SeekStart(file);
    IMAGE_DOS_HEADER dos{};
    DWORD            read = 0;
    Require(ReadFile(file, &dos, sizeof(dos), &read, nullptr) && read == sizeof(dos)
                && dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= static_cast<LONG>(sizeof(dos))
                && static_cast<uint64_t>(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS64) <= size,
            "The update is not a bounded Windows PE image.");
    LARGE_INTEGER offset{};
    offset.QuadPart = dos.e_lfanew;
    IMAGE_NT_HEADERS64 header{};
    Require(SetFilePointerEx(file, offset, nullptr, FILE_BEGIN)
                && ReadFile(file, &header, sizeof(header), &read, nullptr) && read == sizeof(header)
                && header.Signature == IMAGE_NT_SIGNATURE && header.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64
                && (header.FileHeader.Characteristics & IMAGE_FILE_DLL)
                && header.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC,
            "The update must be a Windows x64 DLL.");
  }

  struct SignatureTrust {
    WINTRUST_FILE_INFO input{sizeof(input)};
    GUID               policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA      state{sizeof(state)};
    LONG               status = TRUST_E_FAIL;
    SignatureTrust(const std::filesystem::path& path, HANDLE file)
    {
      input.pcwszFilePath       = path.c_str();
      input.hFile               = file;
      state.dwUIChoice          = WTD_UI_NONE;
      state.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
      state.dwUnionChoice       = WTD_CHOICE_FILE;
      state.pFile               = &input;
      state.dwStateAction       = WTD_STATEACTION_VERIFY;
      state.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT | WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_DISABLE_MD2_MD4;
      status            = WinVerifyTrust(nullptr, &policy, &state);
    }
    ~SignatureTrust()
    {
      state.dwStateAction = WTD_STATEACTION_CLOSE;
      WinVerifyTrust(nullptr, &policy, &state);
    }
    SignatureTrust(const SignatureTrust&) = delete;
  };

  bool DamagedSignatureStatus(LONG status)
  {
    // A different valid signer or unavailable certificate/revocation evidence is not proof of damage.
    return status == TRUST_E_NOSIGNATURE || status == TRUST_E_BAD_DIGEST || status == TRUST_E_SUBJECT_FORM_UNKNOWN;
  }

  void VerifySignature(const std::filesystem::path& path, HANDLE file, std::string_view expected_description = {})
  {
    SignatureTrust trust(path, file);
    Require(trust.status == ERROR_SUCCESS,
            "Windows could not verify the update's Authenticode chain using cached revocation evidence.");
    auto* data   = WTHelperProvDataFromStateData(trust.state.hWVTStateData);
    auto* signer = data ? WTHelperGetProvSignerFromChain(data, 0, FALSE, 0) : nullptr;
    Require(signer && !signer->dwError && signer->csCertChain && signer->pasCertChain && signer->pasCertChain[0].pCert,
            "Windows returned no verified publisher certificate.");
    Require(build_identity::windows::IsUpdatePublisher(signer),
            "The signed DLL does not match the reviewed Microsoft signing profile and publisher.");
    Require(signer->csCounterSigners && signer->pasCounterSigners,
            "The update has no Windows-verified signing timestamp.");
    bool timestamp = false;
    for (DWORD i = 0; i < signer->csCounterSigners; ++i) {
      const auto& counter = signer->pasCounterSigners[i];
      timestamp |= counter.dwError == ERROR_SUCCESS && (counter.dwSignerType & SGNR_TYPE_TIMESTAMP)
                   && counter.csCertChain && counter.pasCertChain && counter.pasCertChain[0].pCert
                   && (counter.sftVerifyAsOf.dwLowDateTime || counter.sftVerifyAsOf.dwHighDateTime);
    }
    Require(timestamp, "Windows did not retain a valid timestamp certificate chain.");
    if (!expected_description.empty()) {
      Require(signer->psSigner
                  && build_identity::windows::SignatureDescription(signer->psSigner->AuthAttrs, data->dwEncoding)
                         == expected_description,
              "The authenticated DLL version/channel differs from the selected package.");
    }
  }

  class VersionResource
  {
  public:
    struct Translation {
      WORD language, codepage;
    };

    VersionResource(const std::filesystem::path& path, DWORD maximum)
    {
      const auto size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
      Require(size && size <= maximum, "The DLL has no bounded Windows version resource.");
      bytes_.resize(size);
      Require(GetFileVersionInfoW(path.c_str(), 0, size, bytes_.data()),
              "Could not read the DLL's Windows version resource.");
    }

    const VS_FIXEDFILEINFO& Fixed() const
    {
      VS_FIXEDFILEINFO* fixed = nullptr;
      UINT              size  = 0;
      Require(VerQueryValueW(bytes_.data(), L"\\", reinterpret_cast<void**>(&fixed), &size) && fixed
                  && size >= sizeof(*fixed) && fixed->dwSignature == 0xFEEF04BD,
              "The DLL's fixed Windows version is missing.");
      return *fixed;
    }

    std::span<const Translation> Translations() const
    {
      Translation* tables = nullptr;
      UINT         size   = 0;
      Require(VerQueryValueW(bytes_.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tables), &size)
                  && tables && size && size % sizeof(Translation) == 0,
              "The DLL's version language tables are missing.");
      return {tables, size / sizeof(Translation)};
    }

    std::wstring_view String(const Translation& translation, const wchar_t* field) const
    {
      wchar_t query[256]{};
      swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\%ls", translation.language, translation.codepage, field);
      wchar_t* value = nullptr;
      UINT     count = 0;
      Require(VerQueryValueW(bytes_.data(), query, reinterpret_cast<void**>(&value), &count) && value && count
                  && value[count - 1] == L'\0'
                  && std::wstring_view(value, count - 1).find(L'\0') == std::wstring_view::npos,
              "A required Windows version string is missing or malformed.");
      return {value, count - 1};
    }

  private:
    std::vector<unsigned char> bytes_;
  };

  void VerifyVersion(const std::filesystem::path& path, const Package& package)
  {
    const VersionResource resource(path, 16 * 1024 * 1024);
    const auto&           fixed    = resource.Fixed();
    const auto            expected = PackageVersion(package);
    Require(HIWORD(fixed.dwFileVersionMS) == expected.base[0] && LOWORD(fixed.dwFileVersionMS) == expected.base[1]
                && HIWORD(fixed.dwFileVersionLS) == expected.base[2] && LOWORD(fixed.dwFileVersionLS) == 0
                && fixed.dwProductVersionMS == fixed.dwFileVersionMS
                && fixed.dwProductVersionLS == fixed.dwFileVersionLS,
            "The signed DLL's numeric file/product version differs from its selected package tag.");
    // The signed Windows resource contains the three-part core version; rc.N belongs to release metadata.
    const auto product_version = package.version.substr(0, package.version.find('-'));
    for (const auto& table : resource.Translations()) {
      Require(resource.String(table, L"ProductVersion") == std::wstring(product_version.begin(), product_version.end())
                  && resource.String(table, L"OriginalFilename") == L"version.dll"
                  && resource.String(table, L"InternalName") == L"version.dll",
              "The signed DLL's product version or original filename differs from the selected mod.");
      VerifyComments(resource.String(table, L"Comments"), package);
    }
  }

  void VerifyProfilesMarker(HANDLE file);

  void VerifyCandidate(const std::filesystem::path& path, HANDLE file, const Package& package)
  {
    ValidatePackage(package);
    RegularFile(file);
    VerifyPe(file);
    Require(HashFile(file) == package.sha256, "The staged DLL SHA-256 differs from the selected release manifest.");
    const auto expected_description = "STFC Community Mod | " + package.version
                                      + (PublishedChannel(package.tag) == Channel::Pre ? " · Pre" : " · Release");
    VerifySignature(path, file, expected_description);
    VerifyProfilesMarker(file);
    VerifyVersion(path, package);
  }

  std::string NewTransactionId()
  {
    std::array<unsigned char, 16> bytes{};
    Require(BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG)
                >= 0,
            "Windows could not create an unpredictable staging identity.");
    return Hex(bytes.data(), bytes.size());
  }

  std::string Utf8Path(const std::filesystem::path& path)
  {
    const auto text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
  }

  std::filesystem::path FromUtf8Path(std::string_view value)
  { return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(value.data()), value.size())); }

  struct WorkingDirectory {
    std::filesystem::path path;
    std::vector<Handle>   ancestry;
  };

  WorkingDirectory CapturedWorkingDirectory()
  {
    WorkingDirectory result;
    result.path     = std::filesystem::canonical(std::filesystem::current_path());
    result.ancestry = RetainDirectoryChain(result.path);
    return result;
  }

  WorkingDirectory RetainWorkingDirectory(const nlohmann::json& descriptor)
  {
    WorkingDirectory result;
    result.path     = FromUtf8Path(descriptor.at("path").get<std::string>());
    result.ancestry = RetainDirectoryChain(result.path);
    Require(
        IdentityJson(result.ancestry.back().Get()) == descriptor.at("identity"),
        "The parent's captured working directory changed; its configuration route was preserved by refusing relaunch.");
    return result;
  }

  uint64_t ProcessCreation(HANDLE process)
  {
    FILETIME created{}, exited{}, kernel{}, user{};
    Require(GetProcessTimes(process, &created, &exited, &kernel, &user),
            "Could not retain exact process creation identity.");
    return (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
  }

  std::filesystem::path ProcessPath(HANDLE process)
  {
    std::wstring path(32768, L'\0');
    DWORD        size = static_cast<DWORD>(path.size());
    Require(QueryFullProcessImageNameW(process, 0, path.data(), &size),
            "Could not inspect the captured process executable.");
    path.resize(size);
    return std::filesystem::canonical(path);
  }

  void ValidateRelaunchArguments(const std::vector<std::string>& arguments)
  {
    Require(arguments.size() <= 6 && arguments.size() % 2 == 0, "Unexpected helper relaunch arguments.");
    bool profile = false, ccm = false, log = false;
    for (size_t i = 0; i < arguments.size(); i += 2) {
      const auto& value = arguments[i + 1];
      if (arguments[i] == "-stfc-profile") {
        Require(!profile && profile_bootstrap::IsProfileId(value), "Invalid helper profile request.");
        profile = true;
      } else {
        const bool config_flag = arguments[i] == "-ccm";
        const bool log_flag    = arguments[i] == "-logFile";
        Require(((config_flag && !ccm) || (log_flag && !log)) && !value.empty() && value.size() <= 4096
                    && value.find_first_of("\0\r\n", 0, 3) == std::string::npos,
                "The helper refuses invalid or non-allowlisted relaunch flags.");
        if (config_flag)
          ccm = true;
        else
          log = true;
      }
    }
  }

  std::vector<std::string> RelaunchArguments(const std::vector<std::string>& arguments)
  {
    std::vector<std::string> result;
    for (size_t i = 0; i < arguments.size(); ++i) {
      if (arguments[i] != "-stfc-profile" && arguments[i] != "-ccm" && arguments[i] != "-logFile")
        continue;
      const auto flag = arguments[i];
      Require(i + 1 < arguments.size(), "A relaunch profile/configuration/log argument has no operand.");
      const auto& value = arguments[++i];
      result.push_back(flag);
      result.push_back(value);
    }
    ValidateRelaunchArguments(result);
    return result;
  }

  std::vector<std::string> RelaunchArguments()
  { return RelaunchArguments(ProcessArguments()); }

  std::wstring QuoteArgument(std::wstring_view value)
  {
    Require(value.find_first_of(L"\0\r\n", 0, 3) == std::wstring_view::npos, "Invalid native argument characters.");
    std::wstring result  = L"\"";
    size_t       slashes = 0;
    for (const auto character : value) {
      if (character == L'\\') {
        ++slashes;
        continue;
      }
      result.append(slashes * (character == L'\"' ? 2 : 1), L'\\');
      slashes = 0;
      if (character == L'\"')
        result += L'\\';
      result += character;
    }
    result.append(slashes * 2, L'\\');
    return result + L'\"';
  }

  std::wstring Wide(std::string_view value)
  {
    Require(value.size() <= 32768, "Native argument exceeds the supported bound.");
    const int size =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    Require(size > 0 || value.empty(), "Native argument is not valid UTF-8.");
    std::wstring result(static_cast<size_t>(size), L'\0');
    Require(value.empty()
                || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                                       result.data(), size)
                       == size,
            "Could not retain native argument text.");
    return result;
  }

  void CopyFileBytes(HANDLE source, HANDLE target)
  {
    SeekStart(source);
    std::array<char, 64 * 1024> buffer{};
    for (;;) {
      DWORD read = 0, written = 0;
      Require(ReadFile(source, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr),
              "Could not read retained update input.");
      if (!read)
        break;
      Require(WriteFile(target, buffer.data(), read, &written, nullptr) && written == read,
              "Could not retain complete update bytes.");
    }
    Require(FlushFileBuffers(target), "Could not flush retained update bytes.");
  }

  template <typename Open> Handle RetainWrittenFile(Handle& writer, const std::filesystem::path& path, Open open)
  {
    const auto identity = Identity(writer.Get());
    writer              = Handle{};
    auto reader         = open(path);
    Require(Identity(reader.Get()) == identity, "A newly written update file was replaced before retention.");
    return reader;
  }

  Handle RetainReadOnly(Handle& writer, const std::filesystem::path& path)
  {
    return RetainWrittenFile(writer, path, [](const auto& file) { return OpenRegular(file); });
  }

  std::string ReadBytes(HANDLE file, uint64_t maximum)
  {
    const auto size = FileSize(file);
    Require(size <= maximum, "Retained update metadata exceeds its bound.");
    SeekStart(file);
    std::string result(static_cast<size_t>(size), '\0');
    size_t      position = 0;
    while (position < result.size()) {
      DWORD read = 0;
      Require(ReadFile(file, result.data() + position, static_cast<DWORD>(result.size() - position), &read, nullptr)
                  && read,
              "Could not read retained update metadata.");
      position += read;
    }
    return result;
  }

  // Inspect named local exports without loading or executing an input image.
  size_t PeExportOffset(std::string_view image, std::string_view export_name, bool data_contract)
  {
    const auto span = [&](uint64_t offset, uint64_t count) {
      Require(offset <= image.size() && count <= image.size() - offset, "The Profiles PE contract is out of bounds.");
      return image.substr(static_cast<size_t>(offset), static_cast<size_t>(count));
    };
    const auto read = [&]<typename T>(uint64_t offset) {
      T          result{};
      const auto bytes = span(offset, sizeof(T));
      std::memcpy(&result, bytes.data(), sizeof(T));
      return result;
    };
    const auto dos = read.template operator()<IMAGE_DOS_HEADER>(0);
    Require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= static_cast<LONG>(sizeof(dos)),
            "The Profiles PE contract has no valid DOS header.");
    const auto nt_offset = static_cast<uint64_t>(dos.e_lfanew);
    const auto nt        = read.template operator()<IMAGE_NT_HEADERS64>(nt_offset);
    Require(nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64
                && (nt.FileHeader.Characteristics & IMAGE_FILE_DLL)
                && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC
                && nt.FileHeader.SizeOfOptionalHeader == sizeof(IMAGE_OPTIONAL_HEADER64)
                && nt.FileHeader.NumberOfSections && nt.FileHeader.NumberOfSections <= 96
                && nt.OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_EXPORT,
            "The Profiles PE export layout is invalid.");
    std::vector<IMAGE_SECTION_HEADER> sections;
    const auto                        section_offset =
        nt_offset + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) + nt.FileHeader.SizeOfOptionalHeader;
    for (uint64_t i = 0; i < nt.FileHeader.NumberOfSections; ++i)
      sections.push_back(
          read.template operator()<IMAGE_SECTION_HEADER>(section_offset + i * sizeof(IMAGE_SECTION_HEADER)));
    struct RawSpan {
      size_t offset, available;
      DWORD  characteristics;
    };
    const auto raw = [&](uint64_t rva, uint64_t count) {
      RawSpan  result{};
      unsigned matches = 0;
      Require(count && rva <= UINT32_MAX && count <= UINT32_MAX - rva + uint64_t{1}, "The Profiles PE RVA is invalid.");
      if (rva < nt.OptionalHeader.SizeOfHeaders && count <= uint64_t{nt.OptionalHeader.SizeOfHeaders} - rva) {
        span(rva, count);
        result = {static_cast<size_t>(rva),
                  static_cast<size_t>(std::min<uint64_t>(nt.OptionalHeader.SizeOfHeaders, image.size()) - rva), 0};
        ++matches;
      }
      for (const auto& section : sections) {
        if (rva < section.VirtualAddress || rva - section.VirtualAddress >= section.SizeOfRawData
            || count > uint64_t{section.SizeOfRawData} - (rva - section.VirtualAddress))
          continue;
        const uint64_t offset    = uint64_t{section.PointerToRawData} + rva - section.VirtualAddress;
        const uint64_t available = section.SizeOfRawData - (rva - section.VirtualAddress);
        span(offset, available);
        result = {static_cast<size_t>(offset), static_cast<size_t>(available), section.Characteristics};
        ++matches;
      }
      Require(matches == 1, "The Profiles PE RVA is missing or ambiguously mapped.");
      return result;
    };
    const auto exports = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    Require(exports.VirtualAddress && exports.Size >= sizeof(IMAGE_EXPORT_DIRECTORY),
            "The update lacks Profiles exports.");
    const auto table     = raw(exports.VirtualAddress, exports.Size);
    const auto directory = read.template operator()<IMAGE_EXPORT_DIRECTORY>(table.offset);
    Require(directory.NumberOfFunctions && directory.NumberOfFunctions <= 65536 && directory.NumberOfNames
                && directory.NumberOfNames <= directory.NumberOfFunctions,
            "The Profiles PE export count is invalid.");
    const auto names         = raw(directory.AddressOfNames, uint64_t{directory.NumberOfNames} * sizeof(DWORD));
    const auto ordinals      = raw(directory.AddressOfNameOrdinals, uint64_t{directory.NumberOfNames} * sizeof(WORD));
    const auto functions     = raw(directory.AddressOfFunctions, uint64_t{directory.NumberOfFunctions} * sizeof(DWORD));
    size_t     marker_offset = 0;
    bool       found         = false;
    for (uint64_t i = 0; i < directory.NumberOfNames; ++i) {
      const auto name_rva                      = read.template operator()<DWORD>(names.offset + i * sizeof(DWORD));
      const auto                          name = raw(name_rva, 1);
      const auto                          text = span(name.offset, std::min<size_t>(name.available, 256));
      const auto                          end  = text.find('\0');
      Require(end != std::string_view::npos, "The Profiles PE export name is unterminated or oversized.");
      if (text.substr(0, end) != export_name)
        continue;
      Require(!found, "The Profiles launch contract is exported more than once.");
      const auto ordinal = read.template operator()<WORD>(ordinals.offset + i * sizeof(WORD));
      Require(ordinal < directory.NumberOfFunctions, "The Profiles launch contract ordinal is invalid.");
      const auto value_rva = read.template operator()<DWORD>(functions.offset + uint64_t{ordinal} * sizeof(DWORD));
      Require(value_rva < exports.VirtualAddress
                  || uint64_t{value_rva} >= uint64_t{exports.VirtualAddress} + exports.Size,
              "The Profiles launch contract must be local DATA, not a forwarded export.");
      const auto value = raw(value_rva, data_contract ? sizeof(DWORD) : 1);
      if (data_contract)
        Require((value.characteristics & IMAGE_SCN_CNT_INITIALIZED_DATA)
                    && !(value.characteristics & IMAGE_SCN_MEM_EXECUTE)
                    && read.template operator()<DWORD>(value.offset) == 1,
                "The update must declare the supported Profiles launch DATA contract value 1.");
      else
        Require(value.characteristics & IMAGE_SCN_MEM_EXECUTE, "The recovery entry is not a local executable export.");
      marker_offset = value.offset;
      found         = true;
    }
    Require(found, "The DLL lacks a required local exported contract or recovery entry.");
    return marker_offset;
  }

  size_t ProfilesMarkerOffset(std::string_view image)
  { return PeExportOffset(image, "STFCProfilesExplicitLaunchContractV1", true); }

  void VerifyProfilesMarker(HANDLE file)
  { (void)ProfilesMarkerOffset(ReadBytes(file, max_windows_update_bytes)); }

  nlohmann::json ParseDescriptor(std::string_view text)
  {
    std::vector<std::set<std::string>> keys;
    return nlohmann::json::parse(text, [&](int, nlohmann::json::parse_event_t event, nlohmann::json& value) {
      if (event == nlohmann::json::parse_event_t::object_start)
        keys.emplace_back();
      else if (event == nlohmann::json::parse_event_t::object_end)
        keys.pop_back();
      else if (event == nlohmann::json::parse_event_t::key)
        Require(!keys.empty() && keys.back().insert(value.get<std::string>()).second,
                "Duplicate update descriptor property.");
      return true;
    });
  }

  std::wstring CurrentUserSid()
  {
    HANDLE raw = nullptr;
    Require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw), "Could not identify the updater's Windows user.");
    Handle token(raw);
    DWORD  size = 0;
    GetTokenInformation(token.Get(), TokenUser, nullptr, 0, &size);
    std::vector<unsigned char> bytes(size);
    Require(size && GetTokenInformation(token.Get(), TokenUser, bytes.data(), size, &size),
            "Could not read the updater's Windows user.");
    LPWSTR sid = nullptr;
    Require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid, &sid),
            "Could not bind updater state to its Windows user.");
    struct SidOwner {
      LPWSTR value;
      ~SidOwner()
      { LocalFree(value); }
    } owner{sid};
    return std::wstring(owner.value);
  }

  const std::wstring& RecoveryFilename()
  {
    static const auto name = [] {
      const auto sid = CurrentUserSid();
      Sha256     digest;
      digest.Add(std::string(sid.begin(), sid.end()));
      return L"recovery-" + Wide(digest.Finish()) + L".dat";
    }();
    return name;
  }

  std::wstring RecoveryEntryFilename()
  { return L"entry-" + RecoveryFilename(); }

  struct LocalBlob {
    DATA_BLOB value{};
    ~LocalBlob()
    {
      if (value.pbData)
        LocalFree(value.pbData);
    }
    LocalBlob()                 = default;
    LocalBlob(const LocalBlob&) = delete;
  };

  DATA_BLOB Blob(std::string_view bytes)
  {
    Require(bytes.size() <= MAXDWORD, "The recovery record is too large for Windows protection.");
    return {static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE*>(const_cast<char*>(bytes.data()))};
  }

  std::string ProtectLocalRecord(const nlohmann::json& record, const FileIdentity& installation,
                                 std::string_view purpose)
  {
    const auto clear = record.dump();
    Require(clear.size() <= 64 * 1024, "The recovery record exceeds its supported bound.");
    const auto entropy_text = std::string(purpose) + ":" + IdentityJson(installation).dump();
    auto       input = Blob(clear), entropy = Blob(entropy_text);
    LocalBlob  output;
    Require(CryptProtectData(&input, L"STFC verified mod recovery", &entropy, nullptr, nullptr,
                             CRYPTPROTECT_UI_FORBIDDEN, &output.value),
            "Windows could not protect the installation recovery record.");
    Require(output.value.cbData && output.value.cbData <= 128 * 1024, "Windows returned an oversized recovery record.");
    return {reinterpret_cast<const char*>(output.value.pbData), output.value.cbData};
  }

  nlohmann::json UnprotectLocalRecord(std::string_view bytes, const FileIdentity& installation,
                                      std::string_view purpose)
  {
    Require(!bytes.empty() && bytes.size() <= 128 * 1024, "The protected recovery record is missing or oversized.");
    const auto entropy_text = std::string(purpose) + ":" + IdentityJson(installation).dump();
    auto       input = Blob(bytes), entropy = Blob(entropy_text);
    LocalBlob  output;
    Require(CryptUnprotectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output.value),
            "Windows could not authenticate the recovery record for this user and installation.");
    Require(output.value.cbData && output.value.cbData <= 64 * 1024,
            "The authenticated recovery record exceeds its supported bound.");
    return ParseDescriptor({reinterpret_cast<const char*>(output.value.pbData), output.value.cbData});
  }

  std::string ProtectRecovery(const nlohmann::json& record, const FileIdentity& installation)
  { return ProtectLocalRecord(record, installation, "stfc-mod-verified-recovery/v1"); }

  nlohmann::json UnprotectRecovery(std::string_view bytes, const FileIdentity& installation)
  {
    auto record = UnprotectLocalRecord(bytes, installation, "stfc-mod-verified-recovery/v1");
    Require(record.at("schema") == "stfc-mod-verified-recovery/v1"
                && record.at("installationIdentity") == IdentityJson(installation)
                && LowerHex(record.at("transaction").get<std::string>(), 32) && record.at("current").is_object()
                && (record.at("previous").is_null() || record.at("previous").is_object()),
            "The authenticated recovery record does not belong to this installation or protocol.");
    return record;
  }

  struct RecoverySnapshot {
    std::vector<Handle>   ancestry;
    Handle                receipt, current, previous;
    Package               current_package, previous_package;
    std::filesystem::path previous_path;
    std::string           identity;
    nlohmann::json        record;
  };

  RecoverySnapshot ReadRecoveryHistoryAt(const Installation& installation, const std::filesystem::path& receipt_path)
  {
    RecoverySnapshot result;
    const auto       root    = installation.directory / update_folder;
    const auto       missing = [](const std::filesystem::path& path) {
      if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        return false;
      const auto error = GetLastError();
      return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    };
    Require(!missing(root), "No verified previous version recorded yet.");
    result.ancestry.push_back(OpenDirectory(root));
    Require(!missing(receipt_path), "No verified previous version recorded yet.");
    result.receipt    = OpenRegular(receipt_path);
    const auto record = UnprotectRecovery(ReadBytes(result.receipt.Get(), 128 * 1024), installation.identity);
    Require(
        record.at("previous").is_object(),
        record.value("previousUnavailableReason", "No signed previous version was recorded for this update.").c_str());
    result.current_package  = PackageFromJson(record.at("current").at("package"));
    result.previous_package = PackageFromJson(record.at("previous").at("package"));
    Require(result.previous_package.sha256 != result.current_package.sha256,
            "The previous version uses the same payload as the installed version.");
    const auto directory = root / Wide(record.at("transaction").get<std::string>());
    result.ancestry.push_back(OpenDirectory(directory));
    result.previous_path = directory / L"previous.dll";
    result.previous      = OpenRegular(result.previous_path);
    Require(IdentityJson(result.previous.Get()) == record.at("previous").at("identity"),
            "The retained previous DLL was replaced after the update.");
    VerifyCandidate(result.previous_path, result.previous.Get(), result.previous_package);
    result.identity = HashFile(result.receipt.Get());
    result.record   = record;
    return result;
  }

  RecoverySnapshot ReadRecoveryHistory(const Installation& installation)
  { return ReadRecoveryHistoryAt(installation, installation.directory / update_folder / RecoveryFilename()); }

  RecoverySnapshot ReadRecovery(const Installation& installation)
  {
    auto result    = ReadRecoveryHistory(installation);
    result.current = OpenRegular(installation.dll, "installed mod");
    Require(IdentityJson(result.current.Get()) == result.record.at("current").at("identity"),
            "The installed DLL changed after the recovery record was written. Check for updates again.");
    VerifyCandidate(installation.dll, result.current.Get(), result.current_package);
    return result;
  }

  void CarryDistinctRecovery(const Installation& installation, const Package& package, std::string_view baseline_hash,
                             nlohmann::json& record)
  {
    if (baseline_hash != package.sha256 || record.at("previous").is_object())
      return;
    try {
      auto prior = ReadRecoveryHistory(installation);
      Require(prior.current_package.sha256 == package.sha256,
              "The prior rollback history does not match the repaired package.");
      record["transaction"]               = prior.record.at("transaction");
      record["previous"]                  = prior.record.at("previous");
      record["previousUnavailableReason"] = "";
    } catch (const std::exception&) {
      // An invalid active record cannot veto a separately verified reinstall.
    }
  }

  struct PrivateSecurity {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    SECURITY_ATTRIBUTES  attributes{sizeof(attributes), nullptr, FALSE};
    PrivateSecurity()
    {
      const std::wstring sddl = std::wstring(L"D:P(A;;GA;;;SY)(A;;GA;;;") + CurrentUserSid() + L")";
      Require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr),
              "Could not create private helper IPC security.");
      attributes.lpSecurityDescriptor = descriptor;
    }
    ~PrivateSecurity()
    {
      if (descriptor)
        LocalFree(descriptor);
    }
    PrivateSecurity(const PrivateSecurity&) = delete;
  };

  std::wstring PipeName(DWORD parent, std::string_view nonce)
  { return L"\\\\.\\pipe\\stfc-mod-update-" + std::to_wstring(parent) + L"-" + Wide(nonce); }

  void CompleteIo(HANDLE file, OVERLAPPED& operation, bool immediate, DWORD initial_error, DWORD& transferred,
                  DWORD timeout = 15000)
  {
    if (immediate)
      return;
    Require(initial_error == ERROR_IO_PENDING, "The helper handshake could not start.");
    if (WaitForSingleObject(operation.hEvent, timeout) != WAIT_OBJECT_0) {
      CancelIoEx(file, &operation);
      GetOverlappedResult(file, &operation, &transferred, TRUE);
      Refuse("The local helper communication timed out. Check session status before retrying.");
    }
    Require(GetOverlappedResult(file, &operation, &transferred, FALSE),
            "The helper handshake ended before completion.");
  }

  void WritePipe(HANDLE pipe, std::string_view message)
  {
    Require(message.size() <= 512, "Helper protocol message is oversized.");
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Require(bool(event), "Could not create a bounded helper handshake event.");
    OVERLAPPED operation{};
    operation.hEvent       = event.Get();
    DWORD      transferred = 0;
    const bool immediate =
        WriteFile(pipe, message.data(), static_cast<DWORD>(message.size()), &transferred, &operation);
    const auto error = GetLastError();
    CompleteIo(pipe, operation, immediate, error, transferred);
    Require(transferred == message.size(), "The helper protocol message was truncated.");
  }

  std::string ReadPipe(HANDLE pipe)
  {
    std::array<char, 512> bytes{};
    Handle                event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Require(bool(event), "Could not create a bounded helper handshake event.");
    OVERLAPPED operation{};
    operation.hEvent       = event.Get();
    DWORD      transferred = 0;
    const bool immediate   = ReadFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &transferred, &operation);
    const auto error       = GetLastError();
    CompleteIo(pipe, operation, immediate, error, transferred);
    Require(transferred
                && std::all_of(bytes.begin(), bytes.begin() + transferred,
                               [](unsigned char value) { return value >= 32 && value <= 126; }),
            "Invalid helper protocol bytes.");
    return {bytes.data(), transferred};
  }

  struct StagedUpdate {
    Package               package;
    Installation          installation;
    WorkingDirectory      working_directory;
    std::filesystem::path directory, journal;
    Handle                candidate, previous, descriptor, host, helper_process;
    std::string           nonce, descriptor_hash;
  };
  struct UpdateState {
    std::mutex                    mutex;
    bool                          staging = false;
    std::unique_ptr<StagedUpdate> staged;
  };
  UpdateState& State()
  {
    static UpdateState state;
    return state;
  }

  std::atomic_bool      review_pending = false;
  std::atomic<DWORD>    review_process = 0;
  std::atomic<uint64_t> review_created = 0;

  std::optional<Package> PreviousPackage(const nlohmann::json& descriptor);
  std::optional<Handle>  ExistingRecoveryReceipt(const std::filesystem::path& installation,
                                                 const FileIdentity&          identity);

  std::filesystem::path SystemHost()
  {
    std::wstring path(32768, L'\0');
    const auto   size = GetSystemDirectoryW(path.data(), static_cast<UINT>(path.size()));
    Require(size && size < path.size(), "Could not locate the trusted Windows system host.");
    path.resize(size);
    return std::filesystem::canonical(std::filesystem::path(path) / L"rundll32.exe");
  }

  bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
  { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL; }

  STARTUPINFOW InteractiveHostStartup()
  {
    STARTUPINFOW startup{sizeof(startup)};
    // Windows uses this value for the host's first ShowWindow call, including
    // the Profiles view created on the update callback's worker thread.
    startup.dwFlags     = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWNORMAL;
    return startup;
  }

  ReviewOutcome HelperReviewReply(std::string_view reply, std::string_view nonce, std::string_view candidate_hash,
                                  bool detailed)
  {
    Require(LowerHex(nonce, 32) && LowerHex(candidate_hash, 64), "Invalid local helper handshake binding.");
    const auto suffix = " " + std::string(nonce);
    if (reply == "WAIT" + suffix)
      return ReviewOutcome::Waiting;
    if (reply == "REVIEW" + suffix)
      return ReviewOutcome::Presented;
    if (reply == "CANCEL" + suffix)
      return ReviewOutcome::Unconfirmed;
    if (detailed) {
      if (reply == "EXISTING" + suffix)
        return ReviewOutcome::Existing;
      if (reply == "DECLINED" + suffix)
        return ReviewOutcome::Cancelled;
      if (reply == "FAILED" + suffix)
        return ReviewOutcome::Failed;
    }
    Require(reply == "READY" + suffix + " " + std::string(candidate_hash),
            "The staged host did not verify the exact candidate and parent before READY.");
    return ReviewOutcome::Accepted;
  }

  ReviewOutcome StartHelper(StagedUpdate& update)
  {
#if !STFC_PROFILES_HOST
    (void)update;
    Refuse("Applying an update requires the linked Profiles host and its installation exclusion API.");
#else
    if (update.helper_process && WaitForSingleObject(update.helper_process.Get(), 0) == WAIT_TIMEOUT)
      Refuse("The exact staged helper is already waiting for this game to close.");
    Require(HashFile(update.descriptor.Get()) == update.descriptor_hash, "The protected update descriptor changed.");
    const auto descriptor = ParseDescriptor(ReadBytes(update.descriptor.Get(), 64 * 1024));
    const bool detailed_review = descriptor.value("detailedReview", false);
    const auto host_hash  = descriptor.at("host").at("sha256").get<std::string>();
    Require(HashFile(update.host.Get()) == host_hash, "The retained local helper copy changed.");
    VerifyCandidate(update.directory / L"candidate.dll", update.candidate.Get(), update.package);
    if (const auto previous = PreviousPackage(descriptor))
      VerifyCandidate(update.directory / L"previous.dll", update.previous.Get(), *previous);
    auto recovery_receipt = ExistingRecoveryReceipt(update.installation.directory, update.installation.identity);
    PrivateSecurity security;
    Handle pipe(CreateNamedPipeW(PipeName(GetCurrentProcessId(), update.nonce).c_str(),
                                 PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                 1024, 1024, 1000, &security.attributes));
    Require(bool(pipe), "A private update handshake already exists or could not be created.");
    const auto          system_host = SystemHost();
    std::wstring        command = QuoteArgument(system_host.native()) + L" "
                                  + QuoteArgument((update.directory / L"host.dll").native()) + L",STFCModUpdateHostV1 "
                                  + Wide(update.nonce) + L" " + std::to_wstring(GetCurrentProcessId()) + L" "
                                  + std::to_wstring(ProcessCreation(GetCurrentProcess()));
    auto                startup = InteractiveHostStartup();
    PROCESS_INFORMATION process{};
    Require(CreateProcessW(system_host.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                           update.installation.directory.c_str(), &startup, &process),
            "The staged same-DLL Windows host could not start; the game remains running.");
    Handle child(process.hProcess), thread(process.hThread);
    try {
      Require(SamePath(ProcessPath(child.Get()), system_host), "The update child is not the trusted system host.");
      review_created = ProcessCreation(child.Get());
      review_process = process.dwProcessId;
      struct ClearReview {
        ~ClearReview()
        {
          review_pending = false;
          review_process = 0;
          review_created = 0;
        }
      } clear_review;
      Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
      Require(bool(event), "Could not create helper connection custody.");
      OVERLAPPED operation{};
      operation.hEvent         = event.Get();
      const bool immediate     = ConnectNamedPipe(pipe.Get(), &operation);
      const auto connect_error = GetLastError();
      DWORD      transferred   = 0;
      if (!immediate && connect_error != ERROR_PIPE_CONNECTED)
        CompleteIo(pipe.Get(), operation, false, connect_error, transferred);
      ULONG client = 0;
      Require(GetNamedPipeClientProcessId(pipe.Get(), &client) && client == process.dwProcessId,
              "The helper handshake came from a different process.");
      WritePipe(pipe.Get(), "INIT " + update.descriptor_hash + " " + host_hash);
      // An interactive session preview may stay open while the game keeps running.
      // Each bounded WAIT also proves the authenticated helper is still responsive.
      const auto visibility_deadline = GetTickCount64() + 30000;
      for (;;) {
        const auto reply =
            HelperReviewReply(ReadPipe(pipe.Get()), update.nonce, update.package.sha256, detailed_review);
        if (reply == ReviewOutcome::Presented)
          review_pending = true;
        else if (reply == ReviewOutcome::Accepted)
          break;
        else if (reply != ReviewOutcome::Waiting) {
          // Only this new child is ours. An existing review keeps its own owner and consent.
          if (WaitForSingleObject(child.Get(), 1000) == WAIT_TIMEOUT) {
            TerminateProcess(child.Get(), 192);
            WaitForSingleObject(child.Get(), 5000);
          }
          return reply;
        }
        Require(review_pending.load() || GetTickCount64() < visibility_deadline,
                "The update window did not become visible. Games were kept running; open Update & repair to retry.");
      }
      Require(WaitForSingleObject(child.Get(), 0) == WAIT_TIMEOUT, "The staged host exited before shutdown handoff.");
      update.helper_process = std::move(child);
      return ReviewOutcome::Accepted;
    } catch (...) {
      // Parent is still alive and holds its Profiles shared lease: this admitted child cannot have started a swap.
      TerminateProcess(child.Get(), 192);
      WaitForSingleObject(child.Get(), 5000);
      throw;
    }
#endif
  }

  struct HostRequest {
    std::string nonce;
    DWORD       parent  = 0;
    uint64_t    created = 0;
  };

  HostRequest ParseHostRequest(std::wstring_view command)
  {
    Require(command.size() <= 128 && std::ranges::all_of(command, [](wchar_t c) { return c >= 32 && c <= 126; }),
            "Invalid helper entry syntax.");
    const std::string  ascii(command.begin(), command.end());
    std::istringstream input(ascii);
    std::string        nonce, pid, created, extra;
    Require(bool(input >> nonce >> pid >> created) && !(input >> extra) && LowerHex(nonce, 32),
            "Invalid helper entry syntax.");
    const auto process  = mod_version::Number(pid, MAXDWORD);
    const auto creation = mod_version::Number(created, UINT64_MAX);
    Require(process && creation, "Invalid helper parent identity.");
    return {nonce, static_cast<DWORD>(*process), *creation};
  }

  Package DescriptorPackage(const nlohmann::json& descriptor)
  { return PackageFromJson(descriptor.at("package")); }

  std::optional<Package> PreviousPackage(const nlohmann::json& descriptor)
  {
    const auto& previous = descriptor.at("previous");
    const auto  found    = previous.find("package");
    return found == previous.end() || found->is_null() ? std::nullopt : std::optional{PackageFromJson(*found)};
  }

  void RequireNoOtherGames(const std::filesystem::path& installation, const FileIdentity& identity)
  {
    (void)installation;
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    Require(bool(snapshot), "Could not prove the installation has no other game sessions.");
    PROCESSENTRY32W entry{sizeof(entry)};
    Require(Process32FirstW(snapshot.Get(), &entry), "Could not enumerate game sessions before update.");
    do {
      if (!profile_bootstrap::IsPrimeExecutable(entry.szExeFile))
        continue;
      Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, entry.th32ProcessID));
      Require(bool(process), "A game process cannot be inspected; the staged update has been preserved.");
      if (WaitForSingleObject(process.Get(), 0) == WAIT_OBJECT_0)
        continue;
      auto directory = OpenDirectory(ProcessPath(process.Get()).parent_path());
      Require(Identity(directory.Get()) != identity, "Another game instance still uses this physical installation.");
    } while (Process32NextW(snapshot.Get(), &entry));
    Require(GetLastError() == ERROR_NO_MORE_FILES, "Game-session enumeration did not complete.");
  }

  Handle MutationFile(const std::filesystem::path& path)
  {
    // Mutation begins only after the exclusive Profiles lease. Delete sharing lets a verified restore
    // atomically replace this handle's installed candidate while both byte identities remain retained.
    Handle file(CreateFileW(path.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, nullptr));
    Require(bool(file), "The exact update file is busy or cannot be retained for a safe rename.");
    RegularFile(file.Get());
    return file;
  }

  Handle RetainForMutation(Handle& writer, const std::filesystem::path& path)
  { return RetainWrittenFile(writer, path, MutationFile); }

  // The per-user record can exceed MAX_PATH even when recovery.dll fits. Resolve the extended path
  // from the retained physical directory for both publication and strict readback.
  std::filesystem::path RetainedDirectoryPath(HANDLE handle)
  {
    std::wstring directory(32768, L'\0');
    const auto   length = GetFinalPathNameByHandleW(handle, directory.data(), static_cast<DWORD>(directory.size()),
                                                    FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    Require(length && length < directory.size(), "Could not resolve the retained update directory.");
    directory.resize(length);
    return std::filesystem::path(std::move(directory));
  }

  void AtomicReplaceFile(HANDLE file, HANDLE destination_directory, std::wstring_view filename, bool replace = true)
  {
    // Direct replacement keeps the proxy name occupied across helper termination. No two-move fallback.
    Require(filename == L"version.dll" || filename == RecoveryFilename() || filename == RecoveryEntryFilename()
                || filename == recovery_shortcut || filename == profiles_shortcut || filename == maintenance_shortcut
                || filename == L"recovery.dll",
            "The atomic update filename is not allowed.");
    const auto destination = (RetainedDirectoryPath(destination_directory) / filename).native();
    const auto size =
        static_cast<DWORD>(offsetof(FILE_RENAME_INFO, FileName) + (destination.size() + 1) * sizeof(wchar_t));
    std::vector<unsigned char> bytes(size);
    auto*                      info = reinterpret_cast<FILE_RENAME_INFO*>(bytes.data());
    // FILE_RENAME_REPLACE_IF_EXISTS | FILE_RENAME_POSIX_SEMANTICS, documented for FileRenameInfoEx.
    info->Flags          = replace ? 0x00000001 | 0x00000002 : 0;
    info->RootDirectory  = nullptr;
    info->FileNameLength = static_cast<DWORD>(destination.size() * sizeof(wchar_t));
    std::memcpy(info->FileName, destination.data(), info->FileNameLength);
    if (!SetFileInformationByHandle(file, FileRenameInfoEx, info, size)) {
      const auto error  = GetLastError();
      const auto action = replace ? "replace" : "create";
      const auto target = filename.ends_with(L".lnk")   ? "the shortcut"
                          : filename == L"version.dll"  ? "the installed mod DLL"
                          : filename == L"recovery.dll" ? "the recovery DLL"
                                                        : "the recovery record";
      throw std::runtime_error(std::string("Windows could not ") + action + " " + target + " (Windows error "
                               + std::to_string(error) + ").");
    }
  }

  void AtomicReplaceDll(HANDLE file, HANDLE destination_directory)
  { AtomicReplaceFile(file, destination_directory, L"version.dll"); }

  Handle ReplacementBaseline(const std::filesystem::path& path)
  {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    Require(bool(file), "Could not retain the exact replacement baseline.");
    RegularFile(file.Get());
    return file;
  }

  Handle MutationDirectory(const std::filesystem::path& path, const FileIdentity& expected)
  {
    Handle directory(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | FILE_ADD_FILE | FILE_TRAVERSE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    Require(bool(directory) && Identity(directory.Get()) == expected, "The captured update directory changed.");
    return directory;
  }

  std::optional<Handle> ExistingRecoveryReceipt(const std::filesystem::path& installation, const FileIdentity& identity)
  {
    const auto path       = installation / update_folder / RecoveryFilename();
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
      const auto error = GetLastError();
      Require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND,
              "The existing recovery record could not be inspected safely.");
      return {};
    }
    auto existing = ReplacementBaseline(path);
    (void)UnprotectRecovery(ReadBytes(existing.Get(), 128 * 1024), identity);
    return existing;
  }

  void PublishRecovery(const std::filesystem::path& installation, const FileIdentity& identity,
                       const nlohmann::json& record)
  {
    const auto root        = installation / update_folder;
    auto       anchor      = OpenDirectory(root);
    auto       destination = MutationDirectory(root, Identity(anchor.Get()));
    // A foreign, redirected or unauthenticated occupant is never overwritten as our state.
    auto       existing = ExistingRecoveryReceipt(installation, identity);
    const auto path     = root / (L"recovery-" + Wide(NewTransactionId()) + L".writing");
    auto       writer   = CreateRegular(path);
    WriteBytes(writer.Get(), ProtectRecovery(record, identity));
    const auto written_identity = Identity(writer.Get());
    const auto written_hash     = HashFile(writer.Get());
    auto       mutation         = RetainForMutation(writer, path);
    Require(HashFile(mutation.Get()) == written_hash, "The protected recovery record changed before publication.");
    AtomicReplaceFile(mutation.Get(), destination.Get(), RecoveryFilename());
    auto published = ReplacementBaseline(root / RecoveryFilename());
    Require(Identity(published.Get()) == written_identity && HashFile(published.Get()) == written_hash,
            "The protected recovery record could not be confirmed after publication.");
  }

  struct OfflineTarget {
    Handle       file;
    std::string  hash;
    FileIdentity identity;
    bool         verified_current = false;
  };

  OfflineTarget ReadOfflineTarget(const Installation& installation, const RecoverySnapshot& history)
  {
    OfflineTarget result;
    const auto    attributes = GetFileAttributesW(installation.dll.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
      Require(GetLastError() == ERROR_FILE_NOT_FOUND, "The installed DLL cannot be inspected safely.");
      return result;
    }
    result.file = ReplacementBaseline(installation.dll);
    Require(FileSize(result.file.Get()) <= max_windows_update_bytes, "The damaged DLL exceeds the repair size bound.");
    result.hash     = HashFile(result.file.Get());
    result.identity = Identity(result.file.Get());
    if (result.hash == history.current_package.sha256) {
      Require(IdentityJson(result.identity) == history.record.at("current").at("identity"),
              "The installed DLL was replaced since this recovery history was recorded. Use the official downloads.");
      VerifyCandidate(installation.dll, result.file.Get(), history.current_package);
      result.verified_current = true;
    } else {
      SignatureTrust signature(installation.dll, result.file.Get());
      Require(DamagedSignatureStatus(signature.status),
              "A different signed DLL is installed, or Windows cannot establish damage. This older recovery record "
              "cannot replace it; use the official downloads.");
    }
    return result;
  }

  std::string OfflineSelectionIdentity(const RecoverySnapshot& history, const OfflineTarget& target)
  {
    Sha256 digest;
    digest.Add(nlohmann::json{{"receipt", history.identity},
                              {"present", bool(target.file)},
                              {"identity", target.file ? IdentityJson(target.identity) : nlohmann::json(nullptr)},
                              {"sha256", target.hash}}
                   .dump());
    return digest.Finish();
  }

  struct MaintenanceBackup {
    Package       package;
    std::string   bytes, selection;
    OfflineTarget target;
  };

  struct LocalBackup {
    Package               package;
    std::filesystem::path path;
    std::string           selection;
  };

  OfflineTarget ObserveMaintenanceTarget(const Installation& installation);

  // Retained records describe data, never permission to close a game or resume
  // an old operation. Every selectable DLL is independently verified afresh.
  std::vector<LocalBackup> ReadLocalBackups(const Installation& installation, const OfflineTarget& target)
  {
    std::vector<LocalBackup> result;
    const auto               root = installation.directory / update_folder;
    if (GetFileAttributesW(root.c_str()) == INVALID_FILE_ATTRIBUTES) {
      Require(GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND,
              "The retained package directory cannot be inspected.");
      return result;
    }
    auto       root_pin = OpenDirectory(root);
    const auto admit    = [&](const std::filesystem::path& receipt_path, HANDLE receipt, const nlohmann::json& record,
                              const std::filesystem::path& directory, const wchar_t* filename,
                              const nlohmann::json& package_value, const nlohmann::json* expected_identity) {
      Require(record.at("installationIdentity") == IdentityJson(installation.identity),
              "Retained package metadata belongs to another installation.");
      const auto package       = PackageFromJson(package_value);
      auto       directory_pin = OpenDirectory(directory);
      const auto path          = directory / filename;
      auto       file          = OpenRegular(path);
      if (expected_identity)
        Require(IdentityJson(file.Get()) == *expected_identity, "The retained package file identity changed.");
      VerifyCandidate(path, file.Get(), package);
      Sha256 digest;
      digest.Add(
          nlohmann::json{{"purpose", "stfc-mod-local-package-selection/v1"},
                         {"installation", IdentityJson(installation.identity)},
                         {"receipt", Utf8Path(receipt_path.lexically_relative(root))},
                         {"receiptIdentity", IdentityJson(receipt)},
                         {"receiptSha256", HashFile(receipt)},
                         {"package", PackageJson(package)},
                         {"fileIdentity", IdentityJson(file.Get())},
                         {"file", Utf8Path(path.lexically_relative(root))},
                         {"targetPresent", bool(target.file)},
                         {"targetIdentity", target.file ? IdentityJson(target.identity) : nlohmann::json(nullptr)},
                         {"targetSha256", target.hash}}
              .dump());
      result.push_back({package, path, digest.Finish()});
    };
    const auto history = [&](const std::filesystem::path& path) {
      try {
        auto       receipt = OpenRegular(path);
        const auto record  = UnprotectRecovery(ReadBytes(receipt.Get(), 128 * 1024), installation.identity);
        try {
          const auto current = PackageFromJson(record.at("current").at("package"));
          admit(path, receipt.Get(), record, root / recovery_hosts / Wide(current.sha256), L"recovery.dll",
                record.at("current").at("package"), nullptr);
        } catch (const std::exception&) {
        }
        if (!record.at("previous").is_object())
          return;
        const auto directory = root / Wide(record.at("transaction").get<std::string>());
        admit(path, receipt.Get(), record, directory, L"previous.dll", record.at("previous").at("package"),
              &record.at("previous").at("identity"));
      } catch (const std::exception&) {
        // One damaged history entry cannot hide another independently verified backup.
      }
    };
    history(root / RecoveryFilename());
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
      const auto nonce = Utf8Path(entry.path().filename());
      if (!LowerHex(nonce, 32))
        continue;
      try {
        auto directory_pin = OpenDirectory(entry.path());
        history(entry.path() / L"previous-recovery-record.dat");
        // This protected intent is written before replacement. It remains useful
        // even if the process dies before publishing the active recovery record.
        const auto path = entry.path() / L"maintenance.dat";
        try {
          auto       receipt = OpenRegular(path);
          const auto record  = UnprotectLocalRecord(ReadBytes(receipt.Get(), 128 * 1024), installation.identity,
                                                    "stfc-mod-observed-reinstall/v1");
          Require(record.at("schema") == "stfc-mod-observed-reinstall/v1" && record.at("transaction") == nonce,
                  "The retained reinstall intent is out of scope.");
          if (record.at("previousPackage").is_object())
            admit(path, receipt.Get(), record, entry.path(), L"previous.dll", record.at("previousPackage"), nullptr);
        } catch (const std::exception&) {
        }
        // Older in-game stages used plain descriptors. Their contents only
        // nominate a fixed local file: full publisher, source, version, hash and
        // physical installation/file checks remain mandatory.
        const auto stage_path = entry.path() / L"journal.json";
        try {
          auto       receipt = OpenRegular(stage_path);
          const auto record  = ParseDescriptor(ReadBytes(receipt.Get(), 64 * 1024));
          Require(record.at("schema") == "stfc-mod-windows-update-stage/v1" && record.at("transaction") == nonce
                      && record.at("target") == "version.dll",
                  "The retained update descriptor is out of scope.");
          if (record.at("previous").at("package").is_object())
            admit(stage_path, receipt.Get(), record, entry.path(), L"previous.dll", record.at("previous").at("package"),
                  &record.at("previous").at("identity"));
        } catch (const std::exception&) {
        }
      } catch (const std::exception&) {
      }
    }
    std::ranges::sort(result, [](const auto& left, const auto& right) {
      if (PackageVersion(left.package) != PackageVersion(right.package))
        return PackageVersion(left.package) > PackageVersion(right.package);
      return left.selection < right.selection;
    });
    return result;
  }

  std::optional<MaintenanceBackup> FindLocalBackup(const Installation& installation,
                                                   std::string_view    expected_selection)
  {
    auto target = ObserveMaintenanceTarget(installation);
    for (const auto& candidate : ReadLocalBackups(installation, target)) {
      if (candidate.selection != expected_selection)
        continue;
      auto file = OpenRegular(candidate.path);
      VerifyCandidate(candidate.path, file.Get(), candidate.package);
      return MaintenanceBackup{candidate.package, ReadBytes(file.Get(), max_windows_update_bytes), candidate.selection,
                               std::move(target)};
    }
    return {};
  }

  MaintenanceBackup ReadMaintenanceBackup(const Installation& installation, std::string_view expected_selection)
  {
    if (auto local = FindLocalBackup(installation, expected_selection))
      return std::move(*local);
    auto history = ReadRecoveryHistory(installation);
    auto target  = ReadOfflineTarget(installation, history);
    Require(!expected_selection.empty() && OfflineSelectionIdentity(history, target) == expected_selection,
            "The verified backup or current installation changed. Refresh before restoring.");
    return {history.previous_package, ReadBytes(history.previous.Get(), max_windows_update_bytes),
            std::string(expected_selection), std::move(target)};
  }

  void RequireMaintenanceBackupUnchanged(const Installation& installation, std::string_view expected_selection,
                                         const Package& package)
  {
    if (auto local = FindLocalBackup(installation, expected_selection)) {
      Require(PackageJson(local->package) == PackageJson(package), "The selected local package changed.");
      return;
    }
    auto history = ReadRecoveryHistory(installation);
    auto target  = ReadOfflineTarget(installation, history);
    Require(!expected_selection.empty() && OfflineSelectionIdentity(history, target) == expected_selection
                && PackageJson(history.previous_package) == PackageJson(package),
            "The verified backup or current installation changed. Refresh before restoring.");
  }

  void RequireOfflineTargetUnchanged(const Installation& installation, const OfflineTarget& target)
  {
    if (!target.file) {
      const auto attributes = GetFileAttributesW(installation.dll.c_str());
      Require(attributes == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND,
              "A DLL appeared after recovery was selected. Close and reopen recovery before trying again.");
      return;
    }
    auto observed = ReplacementBaseline(installation.dll);
    Require(Identity(observed.Get()) == target.identity && HashFile(observed.Get()) == target.hash,
            "The installed DLL changed after recovery was selected. No repair was applied.");
  }

  void RemoveExactRepair(const Installation& installation, HANDLE candidate)
  {
    auto observed = ReplacementBaseline(installation.dll);
    Require(Identity(observed.Get()) == Identity(candidate) && HashFile(observed.Get()) == HashFile(candidate),
            "The repair target changed; removing another file was refused.");
    FILE_DISPOSITION_INFO_EX disposition{};
    disposition.Flags = 0x00000001 | 0x00000002; // DELETE | POSIX_SEMANTICS, on this retained file only.
    Require(SetFileInformationByHandle(candidate, FileDispositionInfoEx, &disposition, sizeof(disposition)),
            "The failed repair could not restore the original absent DLL state.");
  }

  // The caller owns the exclusive Profiles installation lease. This core also runs against disposable
  // fixture directories; every payload still passes the production publisher/source/version checks.
  template <typename Publish>
  void CommitOfflineRepair(const Installation& installation, std::string_view expected_selection, Publish&& publish)
  {
    auto history = ReadRecoveryHistory(installation);
    auto target  = ReadOfflineTarget(installation, history);
    Require(OfflineSelectionIdentity(history, target) == expected_selection,
            "Recovery availability or the installed DLL changed. Close and reopen recovery before trying again.");
    const auto root      = installation.directory / update_folder;
    const auto nonce     = NewTransactionId();
    const auto directory = root / Wide(nonce);
    Require(CreateDirectoryW(directory.c_str(), nullptr), "Could not create an exclusive offline repair transaction.");
    auto       directory_pin  = OpenDirectory(directory);
    auto       destination    = MutationDirectory(installation.directory, installation.identity);
    const auto candidate_path = directory / L"candidate.dll";
    auto       writer         = CreateRegular(candidate_path);
    CopyFileBytes(history.previous.Get(), writer.Get());
    auto       candidate          = RetainForMutation(writer, candidate_path);
    const auto candidate_identity = Identity(candidate.Get());
    VerifyCandidate(candidate_path, candidate.Get(), history.previous_package);
    Handle damaged, restore;
    if (target.file) {
      const auto damaged_path = directory / (target.verified_current ? L"previous.dll" : L"damaged.dll");
      writer                  = CreateRegular(damaged_path);
      CopyFileBytes(target.file.Get(), writer.Get());
      damaged = RetainReadOnly(writer, damaged_path);
      Require(HashFile(damaged.Get()) == target.hash, "Could not retain the exact damaged DLL before repair.");
      if (target.verified_current)
        VerifyCandidate(damaged_path, damaged.Get(), history.current_package);
      const auto restore_path = directory / L"rollback.dll";
      writer                  = CreateRegular(restore_path);
      CopyFileBytes(damaged.Get(), writer.Get());
      restore = RetainForMutation(writer, restore_path);
      Require(HashFile(restore.Get()) == target.hash,
              "The offline rollback copy does not match the exact damaged baseline.");
    }
    auto       original_record = history.record;
    const auto record          = nlohmann::json{
        {"schema", "stfc-mod-verified-recovery/v1"},
        {"installationIdentity", IdentityJson(installation.identity)},
        {"transaction", nonce},
        {"current", {{"package", PackageJson(history.previous_package)}, {"identity", IdentityJson(candidate.Get())}}},
        {"previous", target.verified_current ? nlohmann::json{{"package", PackageJson(history.current_package)},
                                                              {"identity", IdentityJson(damaged.Get())}}
                                             : nlohmann::json(nullptr)},
        {"previousUnavailableReason",
         "Offline repair retained the damaged file as evidence; it is not a verified restore package."}};
    auto       ledger = CreateRegular(directory / L"offline-repair.jsonl");
    const auto phase  = [&](const char* value) {
      WriteBytes(ledger.Get(), nlohmann::json{{"schema", "stfc-mod-offline-repair/v1"},
                                              {"phase", value},
                                              {"originalPresent", bool(target.file)},
                                              {"originalSha256", target.hash},
                                              {"candidateSha256", history.previous_package.sha256}}
                                       .dump()
                                   + "\n");
    };
    // Read-only history custody is released only after its exact binding has been captured. The exclusive
    // installation lease remains held; publication itself reauthenticates the destination receipt.
    history.receipt = Handle{};
    RequireOfflineTargetUnchanged(installation, target);
    phase("prepared-under-profiles-exclusive-lease");
    bool installed = false, receipt_attempted = false;
    try {
      AtomicReplaceFile(candidate.Get(), destination.Get(), L"version.dll", bool(target.file));
      installed     = true;
      auto observed = ReplacementBaseline(installation.dll);
      Require(Identity(observed.Get()) == candidate_identity
                  && HashFile(observed.Get()) == history.previous_package.sha256,
              "The exact verified repair could not be confirmed after replacement.");
      receipt_attempted = true;
      publish(record);
      phase("committed-no-game-relaunch");
    } catch (...) {
      try {
        if (installed) {
          auto observed = ReplacementBaseline(installation.dll);
          Require(Identity(observed.Get()) == candidate_identity
                      && HashFile(observed.Get()) == history.previous_package.sha256,
                  "The installed repair changed; automatic rollback refused to overwrite another file.");
          if (target.file) {
            Require(HashFile(restore.Get()) == target.hash, "The retained damaged baseline changed.");
            AtomicReplaceDll(restore.Get(), destination.Get());
            original_record["current"]["identity"] = IdentityJson(restore.Get());
          } else {
            RemoveExactRepair(installation, candidate.Get());
            candidate = Handle{};
          }
        }
        if (receipt_attempted)
          PublishRecovery(installation.directory, installation.identity, original_record);
        phase("rolled-back-to-exact-original-bytes-or-absence");
      } catch (...) {
        phase("recovery-required-original-evidence-retained");
        throw;
      }
      throw;
    }
  }

  void RestoreOffline(const Installation& installation, std::string_view expected_selection)
  {
#if !STFC_PROFILES_HOST
    (void)installation;
    (void)expected_selection;
    Refuse("Offline repair requires the canonical Profiles installation owner.");
#else
    stfc::profiles::InstallationLease lease(stfc::profiles::DefaultCatalogRoot(), installation.directory, true);
    Require(lease.Owns(), "Close every game using this installation before restoring the mod.");
    stfc::profiles::CheckInstallationReady(lease.Root(), lease.Directory());
    RequireNoOtherGames(installation.directory, installation.identity);
    auto executable = OpenRegular(installation.directory / L"prime.exe");
    auto assembly   = OpenRegular(installation.directory / L"GameAssembly.dll");
    CommitOfflineRepair(installation, expected_selection, [&](const nlohmann::json& record) {
      PublishRecovery(installation.directory, installation.identity, record);
    });
#endif
  }

  struct RecoveryEntry {
    Installation        installation;
    std::vector<Handle> ancestry;
    Handle              host, record;
    bool                signed_host = false;
  };

  constexpr std::string_view recovery_entry_schema = "stfc-mod-recovery-entry/v1";

  bool LocalRecoveryChannel(std::string_view channel)
  { return channel == "local" || channel == "study"; }

  void VerifyRecoveryExports(HANDLE host)
  { (void)PeExportOffset(ReadBytes(host, max_windows_update_bytes), "STFCModRecoveryV1W", false); }

  void VerifyProfilesLauncherExport(HANDLE host)
  { (void)PeExportOffset(ReadBytes(host, max_windows_update_bytes), "STFCModProfilesV1W", false); }

  void VerifyWorkerIdentity(const std::filesystem::path& path)
  {
    const VersionResource resource(path, 1024 * 1024);
    for (const auto& table : resource.Translations()) {
      Require(resource.String(table, L"Comments") == Wide(build_identity::CompiledProvenance()),
              "The DLL on disk differs from this loaded recovery worker's compiled source identity.");
    }
  }

  RecoveryEntry ReadRecoveryEntry(const std::filesystem::path& host_path, bool loaded_worker)
  {
    const auto directory = host_path.parent_path();
    const auto hash_name = Utf8Path(directory.filename());
    Require(host_path.is_absolute() && host_path.filename() == L"recovery.dll" && LowerHex(hash_name, 64)
                && directory.parent_path().filename() == recovery_hosts
                && directory.parent_path().parent_path().filename() == update_folder,
            "The recovery host is outside its fixed installation cache layout.");
    RecoveryEntry result;
    result.ancestry                = RetainDirectoryChain(directory, "restart cache directory");
    result.installation.directory  = directory.parent_path().parent_path().parent_path();
    result.installation.dll        = result.installation.directory / L"version.dll";
    result.installation.executable = result.installation.directory / L"prime.exe";
    result.installation.ancestry   = RetainDirectoryChain(result.installation.directory);
    result.installation.identity   = Identity(result.installation.ancestry.back().Get());
    result.host                    = OpenRegular(host_path, "cached restart helper");
    result.record =
        OpenRegular(RetainedDirectoryPath(result.ancestry.back().Get()) / RecoveryEntryFilename(), "restart record");
    const auto record = UnprotectLocalRecord(ReadBytes(result.record.Get(), 128 * 1024), result.installation.identity,
                                             recovery_entry_schema);
    Require(record.at("schema").get<std::string>() == recovery_entry_schema
                && record.at("installationIdentity") == IdentityJson(result.installation.identity)
                && record.at("workerIdentity") == IdentityJson(result.host.Get())
                && record.at("workerSha256") == hash_name && HashFile(result.host.Get()) == hash_name
                && LowerHex(record.at("profilesRevision").get<std::string>(), 40)
                && (!loaded_worker || record.at("profilesRevision").get<std::string>() == update_profiles_revision),
            "The recovery cache changed or belongs to a different installation or Profiles revision.");
    VerifyPe(result.host.Get());
    VerifyProfilesMarker(result.host.Get());
    VerifyRecoveryExports(result.host.Get());
    result.signed_host = record.at("signedPublisher").get<bool>();
    if (result.signed_host)
      VerifySignature(host_path, result.host.Get());
    else
      Require(record.at("sourceIdentity").get<std::string>().ends_with(";channel=local")
                  || record.at("sourceIdentity").get<std::string>().ends_with(";channel=study"),
              "An unsigned recovery host is allowed only for an explicitly local science build.");
    if (loaded_worker) {
      Require(record.at("sourceIdentity").get<std::string>() == build_identity::CompiledProvenance()
                  && (result.signed_host || LocalRecoveryChannel(build_identity::CompiledChannel())),
              "The loaded recovery worker does not match its recorded signed or local-science identity.");
      VerifyWorkerIdentity(host_path);
    }
    return result;
  }

  enum class MaintenanceEntryUse { LoadedWorker, ShortcutOwnership };

  // An official retained worker authenticates itself without relying on a local
  // receipt. Receipts remain mandatory for unsigned science hosts and legacy
  // restore history; a missing receipt is not proof that a signed host is broken.
  // Shortcut refresh may inspect an older signed worker. Only executing this
  // loaded worker requires its compiled source and Profiles revision to match.
  RecoveryEntry ReadMaintenanceEntry(const std::filesystem::path& host_path,
                                     MaintenanceEntryUse          use = MaintenanceEntryUse::LoadedWorker)
  {
    const bool loaded_worker = use == MaintenanceEntryUse::LoadedWorker;
    try {
      return ReadRecoveryEntry(host_path, loaded_worker);
    } catch (const std::exception&) {
      const auto directory = host_path.parent_path();
      const auto digest    = Utf8Path(directory.filename());
      Require(host_path.is_absolute() && host_path.filename() == L"recovery.dll" && LowerHex(digest, 64)
                  && directory.parent_path().filename() == recovery_hosts
                  && directory.parent_path().parent_path().filename() == update_folder,
              "The maintenance worker is outside the fixed installation cache.");
      RecoveryEntry result;
      result.ancestry                = RetainDirectoryChain(directory);
      result.installation.directory  = directory.parent_path().parent_path().parent_path();
      result.installation.dll        = result.installation.directory / L"version.dll";
      result.installation.executable = result.installation.directory / L"prime.exe";
      result.installation.ancestry   = RetainDirectoryChain(result.installation.directory);
      result.installation.identity   = Identity(result.installation.ancestry.back().Get());
      auto executable                = OpenRegular(result.installation.executable);
      result.host                    = OpenRegular(host_path, "cached restart helper");
      Require(HashFile(result.host.Get()) == digest, "The retained maintenance worker's hash changed.");
      VerifyPe(result.host.Get());
      VerifyProfilesMarker(result.host.Get());
      VerifyRecoveryExports(result.host.Get());
      VerifySignature(host_path, result.host.Get());
      if (loaded_worker)
        VerifyWorkerIdentity(host_path);
      result.signed_host = true;
      return result;
    }
  }

  struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ComApartment()
    { Require(SUCCEEDED(result), "Windows shortcut services could not start on the recovery setup worker."); }
    ~ComApartment()
    { CoUninitialize(); }
  };

  std::wstring HostedShortcutArguments(const std::filesystem::path& host,
                                       std::wstring_view            entry = L"STFCModRecoveryV1")
  { return QuoteArgument(host.native()) + L"," + std::wstring(entry); }

  const wchar_t* HostedShortcutAppId(std::wstring_view entry_name)
  {
#if STFC_PROFILES_HOST
    (void)entry_name;
    return STFC_PROFILES_APP_ID;
#else
    return entry_name == L"STFCModProfilesV1" ? STFC_PROFILES_APP_ID : STFC_RECOVERY_APP_ID;
#endif
  }

  void CheckHostedShortcut(const std::filesystem::path&                path,
                           const std::optional<std::filesystem::path>& exact_host = {},
                           std::wstring_view entry_name = L"STFCModRecoveryV1", bool repair_stale = false)
  {
    auto                                custody = ReplacementBaseline(path);
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Require(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))),
            "Windows could not inspect the recovery shortcut.");
    Microsoft::WRL::ComPtr<IPersistFile> persisted;
    Require(SUCCEEDED(link.As(&persisted)) && SUCCEEDED(persisted->Load(path.c_str(), STGM_READ)),
            "The existing recovery shortcut is not a readable owned shortcut; it was preserved.");
    std::array<wchar_t, 32768> target{}, arguments{}, working{};
    Require(SUCCEEDED(link->GetPath(target.data(), static_cast<int>(target.size()), nullptr, SLGP_RAWPATH))
                && SUCCEEDED(link->GetArguments(arguments.data(), static_cast<int>(arguments.size())))
                && SUCCEEDED(link->GetWorkingDirectory(working.data(), static_cast<int>(working.size())))
                && SamePath(target.data(), SystemHost()),
            "The existing recovery shortcut is not our fixed Windows-host shortcut; it was preserved.");
    const std::wstring      suffix = L"," + std::wstring(entry_name);
    const std::wstring_view text(arguments.data());
    Require(text.ends_with(suffix), "The existing recovery shortcut has different arguments; it was preserved.");
    const auto quoted_path = std::wstring(text.substr(0, text.size() - suffix.size()));
    int        count       = 0;
    auto       argv        = CommandLineToArgvW(quoted_path.c_str(), &count);
    Require(argv && count == 1, "The existing recovery shortcut target is ambiguous; it was preserved.");
    const std::filesystem::path host(argv[0]);
    LocalFree(argv);
    Require(HostedShortcutArguments(host, entry_name) == text && (!exact_host || host == *exact_host),
            "The existing recovery shortcut does not select the exact owned cache; it was preserved.");
    try {
      auto entry = ReadMaintenanceEntry(host, MaintenanceEntryUse::ShortcutOwnership);
      Require(SamePath(entry.installation.directory, working.data())
                  && SamePath(entry.installation.directory, path.parent_path()),
              "The recovery shortcut belongs to another installation; it was preserved.");
    } catch (const std::exception&) {
      Require(repair_stale,
              "The old shortcut worker cannot be verified. Use Repair shortcuts to preserve and rebuild it.");
      // Explicit repair accepts the generated link's complete shape rather
      // than requiring vanished old worker bytes. Arbitrary links remain owned
      // by their creator and are never silently converted into mod links.
      const auto directory = host.parent_path();
      Require(host.is_absolute() && host.filename() == L"recovery.dll" && LowerHex(Utf8Path(directory.filename()), 64)
                  && directory.parent_path().filename() == recovery_hosts
                  && directory.parent_path().parent_path().filename() == update_folder
                  && SamePath(directory.parent_path().parent_path().parent_path(), path.parent_path())
                  && SamePath(path.parent_path(), working.data()),
              "The existing link is not a generated shortcut for this installation; it was preserved.");
      std::array<wchar_t, 32768> icon{};
      int                        icon_index = -1;
      Require(SUCCEEDED(link->GetIconLocation(icon.data(), static_cast<int>(icon.size()), &icon_index))
                  && std::filesystem::path(icon.data()) == host && icon_index == 0,
              "The existing shortcut has a custom icon or target; it was preserved.");
      Microsoft::WRL::ComPtr<IPropertyStore> properties;
      PROPVARIANT                            app_id{};
      Require(SUCCEEDED(link.As(&properties)) && SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID, &app_id)),
              "The generated shortcut identity is unavailable; it was preserved.");
      const bool owned =
          app_id.vt == VT_LPWSTR && app_id.pwszVal
          && (std::wstring_view(app_id.pwszVal) == HostedShortcutAppId(entry_name)
              || (entry_name != L"STFCModProfilesV1" && std::wstring_view(app_id.pwszVal) == STFC_RECOVERY_APP_ID));
      PropVariantClear(&app_id);
      Require(owned, "The existing shortcut has a custom application identity; it was preserved.");
    }
  }

  void PublishHostedShortcut(const RecoveryEntry& entry, const wchar_t* filename, std::wstring_view entry_name,
                             const wchar_t* description, bool repair_stale = false)
  {
    const auto& installation = entry.installation;
    const auto  host_path =
        installation.directory / update_folder / recovery_hosts / Wide(HashFile(entry.host.Get())) / L"recovery.dll";
    const auto            shortcut = installation.directory / filename;
    std::optional<Handle> old_shortcut;
    const auto            attributes = GetFileAttributesW(shortcut.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
      old_shortcut.emplace(ReplacementBaseline(shortcut));
      CheckHostedShortcut(shortcut, {}, entry_name, repair_stale);
      if (repair_stale) {
        const auto root      = installation.directory / update_folder;
        auto       root_pin  = OpenDirectory(root);
        const auto preserved = root / (L"preserved-shortcut-" + Wide(NewTransactionId()) + L"-" + filename);
        auto       writer    = CreateRegular(preserved);
        CopyFileBytes(old_shortcut->Get(), writer.Get());
        Require(HashFile(writer.Get()) == HashFile(old_shortcut->Get()),
                "The existing shortcut could not be preserved exactly; it was left unchanged.");
      }
    } else
      Require(GetLastError() == ERROR_FILE_NOT_FOUND, "Could not inspect the existing mod shortcut safely.");
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Require(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))),
            "Windows could not create the mod shortcut.");
    Require(SUCCEEDED(link->SetPath(SystemHost().c_str()))
                && SUCCEEDED(link->SetArguments(HostedShortcutArguments(host_path, entry_name).c_str()))
                && SUCCEEDED(link->SetWorkingDirectory(installation.directory.c_str()))
                && SUCCEEDED(link->SetIconLocation(host_path.c_str(), 0))
                && SUCCEEDED(link->SetDescription(description)),
            "Windows could not configure the fixed mod shortcut.");
    Microsoft::WRL::ComPtr<IPropertyStore> properties;
    Require(SUCCEEDED(link.As(&properties)), "Windows could not set the mod shortcut's taskbar identity.");
    PROPVARIANT app_id{};
    app_id.vt = VT_LPWSTR;
    // SetValue copies this borrowed producer-owned literal; it is not an allocated PROPVARIANT.
    app_id.pwszVal = const_cast<PWSTR>(HostedShortcutAppId(entry_name));
    Require(SUCCEEDED(properties->SetValue(PKEY_AppUserModel_ID, app_id)) && SUCCEEDED(properties->Commit()),
            "Windows could not save the mod shortcut's taskbar identity.");
    Microsoft::WRL::ComPtr<IPersistFile> persisted;
    Require(SUCCEEDED(link.As(&persisted)), "Windows could not save the mod shortcut.");
    const auto incoming          = installation.directory / (L".stfc-shortcut-" + Wide(NewTransactionId()) + L".lnk");
    auto       reserve           = CreateRegular(incoming);
    const auto shortcut_identity = Identity(reserve.Get());
    reserve                      = Handle{};
    Require(SUCCEEDED(persisted->Save(incoming.c_str(), TRUE)), "Windows could not write the mod shortcut.");
    CheckHostedShortcut(incoming, host_path, entry_name);
    auto file = MutationFile(incoming);
    Require(Identity(file.Get()) == shortcut_identity, "The mod shortcut changed while Windows saved it.");
    auto destination = MutationDirectory(installation.directory, installation.identity);
    if (old_shortcut) {
      auto current = ReplacementBaseline(shortcut);
      Require(Identity(current.Get()) == Identity(old_shortcut->Get())
                  && HashFile(current.Get()) == HashFile(old_shortcut->Get()),
              "The shortcut changed during repair; its replacement was refused.");
    } else
      Require(GetFileAttributesW(shortcut.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND,
              "A shortcut appeared during setup; it was preserved.");
    AtomicReplaceFile(file.Get(), destination.Get(), filename, bool(old_shortcut));
  }

  RecoveryEntry RetainSignedMaintenanceEntry(const Installation& installation)
  {
    auto source = OpenRegular(installation.dll, "installed mod");
    VerifySignature(installation.dll, source.Get());
    VerifyPe(source.Get());
    VerifyProfilesMarker(source.Get());
    VerifyRecoveryExports(source.Get());
    const auto hash = HashFile(source.Get());
    const auto root = installation.directory / update_folder;
    Require(CreateDirectoryW(root.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
            "Could not create the repair cache root.");
    auto       root_pin = OpenDirectory(root);
    const auto hosts    = root / recovery_hosts;
    Require(CreateDirectoryW(hosts.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
            "Could not create the repair worker cache.");
    auto       hosts_pin = OpenDirectory(hosts);
    const auto directory = hosts / Wide(hash);
    Require(CreateDirectoryW(directory.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
            "Could not create the current signed worker directory.");
    auto                  directory_pin = OpenDirectory(directory);
    const auto            cache_files   = RetainedDirectoryPath(directory_pin.Get());
    const auto            path          = directory / L"recovery.dll";
    std::optional<Handle> old;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
      old.emplace(ReplacementBaseline(path));
      if (HashFile(old->Get()) == hash)
        return ReadMaintenanceEntry(path, MaintenanceEntryUse::ShortcutOwnership);
      Require(FileSize(old->Get()) <= max_windows_update_bytes, "The old worker exceeds the evidence retention bound.");
      auto evidence = CreateRegular(cache_files / (L"superseded-worker-" + Wide(NewTransactionId()) + L".dll"));
      CopyFileBytes(old->Get(), evidence.Get());
      Require(HashFile(evidence.Get()) == HashFile(old->Get()), "The old worker could not be preserved exactly.");
    } else
      Require(GetLastError() == ERROR_FILE_NOT_FOUND, "Could not inspect the current worker cache safely.");
    const auto incoming = cache_files / (Wide(NewTransactionId()) + L".writing");
    auto       writer   = CreateRegular(incoming);
    CopyFileBytes(source.Get(), writer.Get());
    auto file = RetainForMutation(writer, incoming);
    Require(HashFile(file.Get()) == hash, "The new worker copy changed before publication.");
    auto destination = MutationDirectory(directory, Identity(directory_pin.Get()));
    if (old) {
      auto current = ReplacementBaseline(path);
      Require(Identity(current.Get()) == Identity(old->Get()) && HashFile(current.Get()) == HashFile(old->Get()),
              "The worker cache changed during repair; it was preserved.");
    }
    AtomicReplaceFile(file.Get(), destination.Get(), L"recovery.dll", bool(old));
    file = Handle{};
    return ReadMaintenanceEntry(path, MaintenanceEntryUse::ShortcutOwnership);
  }

  std::string RepairHostedShortcuts(const RecoveryEntry& entry)
  {
    size_t      repaired = 0;
    std::string notes;
    const auto  repair = [&](const wchar_t* filename, std::wstring_view export_name, const char* concrete_export,
                             const wchar_t* description) {
      try {
        (void)PeExportOffset(ReadBytes(entry.host.Get(), max_windows_update_bytes), concrete_export, false);
        PublishHostedShortcut(entry, filename, export_name, description, true);
        ++repaired;
      } catch (const std::exception& error) {
        notes += "\n" + Utf8Path(filename) + ": " + error.what();
      }
    };
    repair(recovery_shortcut, L"STFCModRecoveryV1", "STFCModRecoveryV1W", L"Open the Mod tab to repair STFC Mod");
    repair(maintenance_shortcut, L"STFCModMaintenanceV1", "STFCModMaintenanceV1W",
           L"Update or reinstall a signed STFC Mod release");
    repair(profiles_shortcut, L"STFCModProfilesV1", "STFCModProfilesV1W", L"Choose an STFC profile and play");
    Require(repaired != 0, ("No generated shortcuts were replaced. Existing links were preserved." + notes).c_str());
    return "Repaired " + std::to_string(repaired) + (repaired == 1 ? " shortcut." : " shortcuts.")
           + " Your previous shortcuts were saved."
           + (notes.empty() ? std::string{} : "\r\n\r\nDetails for support\r\nSome shortcuts were kept:" + notes);
  }

  Installation ResolveShortcutInstallation()
  {
    Require(SamePath(ProcessPath(GetCurrentProcess()), SystemHost()),
            "Shortcut setup requires the fixed Windows system DLL host.");
    HMODULE module = nullptr;
    Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
            "Could not identify the installed shortcut setup module.");
    Installation result;
    result.dll = std::filesystem::canonical(ModulePath(module));
    Require(CompareStringOrdinal(result.dll.filename().c_str(), -1, L"version.dll", -1, TRUE) == CSTR_EQUAL,
            "Shortcut setup must use the installed version.dll.");
    result.directory  = result.dll.parent_path();
    result.executable = result.directory / L"prime.exe";
    result.ancestry   = RetainDirectoryChain(result.directory);
    result.identity   = Identity(result.ancestry.back().Get());
    auto executable   = OpenRegular(result.executable);
    return result;
  }

  RecoveryEntryInfo CreateRecoveryEntry(bool outside_game = false)
  {
#if !STFC_PROFILES_HOST
    Refuse("Recovery shortcut setup requires the canonical Profiles host build.");
#else
    auto installation = outside_game ? ResolveShortcutInstallation() : ResolveInstallation();
    stfc::profiles::InstallationLease lease(stfc::profiles::DefaultCatalogRoot(), installation.directory, false, false,
                                            outside_game ? stfc::profiles::MaintenanceAuthorizationFromEnvironment()
                                                         : std::string{});
    stfc::profiles::CheckInstallationReady(lease.Root(), lease.Directory());
    auto source = OpenRegular(installation.dll, "installed mod");
    VerifyPe(source.Get());
    VerifyProfilesMarker(source.Get());
    VerifyRecoveryExports(source.Get());
    VerifyWorkerIdentity(installation.dll);
    bool signed_host = false;
    try {
      VerifySignature(installation.dll, source.Get());
      signed_host = true;
    } catch (const std::exception&) {
      Require(LocalRecoveryChannel(build_identity::CompiledChannel()),
              "A published recovery host must have the trusted publisher signature. Use the official downloads.");
    }
    const auto hash = HashFile(source.Get());
    const auto root = installation.directory / update_folder;
    Require(CreateDirectoryW(root.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
            "Could not create the installation recovery cache.");
    auto       root_pin = OpenDirectory(root);
    const auto hosts    = root / recovery_hosts;
    Require(CreateDirectoryW(hosts.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
            "Could not create the recovery-host cache.");
    auto       hosts_pin = OpenDirectory(hosts);
    const auto directory = hosts / Wide(hash);
    Require(CreateDirectoryW(directory.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
            "Could not retain this version of the recovery host.");
    auto       directory_pin      = OpenDirectory(directory);
    auto       mutation_directory = MutationDirectory(directory, Identity(directory_pin.Get()));
    const auto cache_files        = RetainedDirectoryPath(directory_pin.Get());
    const auto host_path          = directory / L"recovery.dll";
    if (GetFileAttributesW(host_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
      Require(GetLastError() == ERROR_FILE_NOT_FOUND, "Could not inspect the recovery cache safely.");
      const auto incoming = cache_files / (Wide(NewTransactionId()) + L".writing");
      auto       writer   = CreateRegular(incoming);
      CopyFileBytes(source.Get(), writer.Get());
      auto file = RetainForMutation(writer, incoming);
      Require(HashFile(file.Get()) == hash, "The retained recovery host copy changed before publication.");
      AtomicReplaceFile(file.Get(), mutation_directory.Get(), L"recovery.dll", false);
    }
    auto cached = OpenRegular(host_path, "cached restart helper");
    Require(HashFile(cached.Get()) == hash, "The existing recovery cache is damaged; it was preserved for inspection.");
    const auto record      = nlohmann::json{{"schema", recovery_entry_schema},
                                            {"installationIdentity", IdentityJson(installation.identity)},
                                            {"workerIdentity", IdentityJson(cached.Get())},
                                            {"workerSha256", hash},
                                            {"profilesRevision", update_profiles_revision},
                                            {"sourceIdentity", build_identity::CompiledProvenance()},
                                            {"signedPublisher", signed_host}};
    const auto record_path = cache_files / RecoveryEntryFilename();
    if (GetFileAttributesW(record_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
      Require(GetLastError() == ERROR_FILE_NOT_FOUND, "Could not inspect the recovery entry record safely.");
      const auto incoming = cache_files / (Wide(NewTransactionId()) + L".writing");
      auto       writer   = CreateRegular(incoming);
      WriteBytes(writer.Get(), ProtectLocalRecord(record, installation.identity, recovery_entry_schema));
      const auto digest = HashFile(writer.Get());
      auto       file   = RetainForMutation(writer, incoming);
      Require(HashFile(file.Get()) == digest, "The recovery entry record changed before publication.");
      AtomicReplaceFile(file.Get(), mutation_directory.Get(), RecoveryEntryFilename(), false);
    }
    RecoveryEntry entry;
    try {
      entry = ReadRecoveryEntry(host_path, true);
    } catch (const std::exception&) {
      Require(signed_host, "An unsigned cached worker still requires its authenticated local entry record.");
      // Rebuild derived cache metadata only from this independently verified
      // signed worker, retaining the old bytes rather than trusting their claims.
      (void)ReadMaintenanceEntry(host_path);
      auto old = ReplacementBaseline(record_path);
      Require(FileSize(old.Get()) <= 128 * 1024, "The old worker entry exceeds the metadata preservation bound.");
      const auto old_identity = Identity(old.Get());
      const auto old_hash     = HashFile(old.Get());
      const auto nonce        = Wide(NewTransactionId());
      auto       evidence     = CreateRegular(cache_files / (L"superseded-entry-" + nonce + L".dat"));
      CopyFileBytes(old.Get(), evidence.Get());
      Require(HashFile(evidence.Get()) == old_hash, "The old worker entry could not be retained exactly.");
      const auto incoming = cache_files / (nonce + L".writing");
      auto       writer   = CreateRegular(incoming);
      WriteBytes(writer.Get(), ProtectLocalRecord(record, installation.identity, recovery_entry_schema));
      auto file     = RetainForMutation(writer, incoming);
      auto baseline = ReplacementBaseline(record_path);
      Require(Identity(baseline.Get()) == old_identity && HashFile(baseline.Get()) == old_hash,
              "The worker entry changed during metadata repair; refresh to inspect it again.");
      AtomicReplaceFile(file.Get(), mutation_directory.Get(), RecoveryEntryFilename(), true);
      file  = Handle{}; // Strict readback denies sharing with a live DELETE-capable mutation handle.
      entry = ReadRecoveryEntry(host_path, true);
    }
    ComApartment      apartment;
    RecoveryEntryInfo result;
    try {
      PublishHostedShortcut(entry, recovery_shortcut, L"STFCModRecoveryV1", L"Open the Mod tab to repair STFC Mod");
      result.shortcut = Utf8Path(installation.directory / recovery_shortcut);
      result.details  = "Recover shortcut ready beside the game.";
    } catch (const std::exception& error) {
      result.details = std::string("Recovery shortcut unavailable: ") + error.what();
    }
    try {
      (void)PeExportOffset(ReadBytes(entry.host.Get(), max_windows_update_bytes), "STFCModMaintenanceV1W", false);
      PublishHostedShortcut(entry, maintenance_shortcut, L"STFCModMaintenanceV1",
                            L"Update or reinstall a signed STFC Mod release");
      result.details += " Update shortcut ready beside the game.";
    } catch (const std::exception& error) {
      result.details += std::string(" Update shortcut unavailable: ") + error.what();
    }
    try {
      // Both links are generated by update/startup setup. The picker has a separate, argument-free export.
      VerifyProfilesLauncherExport(entry.host.Get());
      PublishHostedShortcut(entry, profiles_shortcut, L"STFCModProfilesV1", L"Choose an STFC profile and play");
      result.profiles_shortcut = Utf8Path(installation.directory / profiles_shortcut);
      result.details += " Profiles shortcut ready beside the game.";
    } catch (const std::exception& error) {
      result.details += std::string(" Profiles shortcut unavailable: ") + error.what();
    }
    return result;
#endif
  }

  void OpenRecoveryDownloads()
  {
    ShellExecuteW(nullptr, L"open", L"https://github.com/Guffawaffle/stfc-mod/releases/latest", nullptr, nullptr,
                  SW_SHOWNORMAL);
  }

  std::wstring InstalledVersionLabel(const std::filesystem::path& path)
  {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
      return GetLastError() == ERROR_FILE_NOT_FOUND ? L"Missing" : L"Unavailable";
    try {
      const VersionResource resource(path, 1024 * 1024);
      const auto&           fixed = resource.Fixed();
      return std::to_wstring(HIWORD(fixed.dwFileVersionMS)) + L"." + std::to_wstring(LOWORD(fixed.dwFileVersionMS))
             + L"." + std::to_wstring(HIWORD(fixed.dwFileVersionLS)) + L" (version information only)";
    } catch (const std::exception&) {
      return L"Unreadable / damaged";
    }
  }

  struct OfflineWindow {
    RecoveryEntry entry;
    std::string   selection, previous_version, result;
    std::wstring  text;
    HWND          label = nullptr, restore = nullptr;
    std::thread   worker;
    bool          busy = false, completed = false;
  };

  RecoveryInfo InspectOfflineSelection(const Installation& installation)
  {
    auto history = ReadRecoveryHistory(installation);
    auto target  = ReadOfflineTarget(installation, history);
    return {history.previous_package.version, {}, OfflineSelectionIdentity(history, target)};
  }

  void SetRecoveryText(HWND control, std::wstring_view text)
  {
    std::wstring display;
    for (const auto character : text) {
      if (character == L'\n' && (display.empty() || display.back() != L'\r'))
        display += L'\r';
      display += character;
    }
    SetWindowTextW(control, display.c_str());
  }

  LRESULT CALLBACK RecoveryWindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
  {
    auto* state = reinterpret_cast<OfflineWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
      state = static_cast<OfflineWindow*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
      SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (!state)
      return DefWindowProcW(window, message, wparam, lparam);
    if (message == WM_CREATE) {
      const auto control = [&](const wchar_t* kind, const wchar_t* text, DWORD style, int x, int y, int width,
                               int height, int id) {
        const auto child =
            CreateWindowExW(0, kind, text, WS_CHILD | WS_VISIBLE | style, x, y, width, height, window,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        return child;
      };
      state->label = control(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 18,
                             16, 584, 232, 0);
      SetRecoveryText(state->label, state->text);
      state->restore = control(L"BUTTON", state->selection.empty() ? L"Check again" : L"Restore previous version",
                               BS_PUSHBUTTON | WS_TABSTOP, 18, 264, 198, 34, 1);
      control(L"BUTTON", L"Open official downloads", BS_PUSHBUTTON | WS_TABSTOP, 232, 264, 198, 34, 4);
      control(L"BUTTON", L"Close", BS_PUSHBUTTON | WS_TABSTOP, 446, 264, 152, 34, IDCANCEL);
      return 0;
    }
    if (message == WM_COMMAND && HIWORD(wparam) == BN_CLICKED) {
      if (LOWORD(wparam) == 4) {
        OpenRecoveryDownloads();
        return 0;
      }
      if (LOWORD(wparam) == IDCANCEL)
        SendMessageW(window, WM_CLOSE, 0, 0);
      if (LOWORD(wparam) == 1 && !state->busy && !state->completed) {
        const bool inspect = state->selection.empty();
        const auto prompt =
            L"Restore verified version " + Wide(state->previous_version)
            + L"?\n\nClose all games using this installation first. Your settings and profiles are kept."
              L"\n\nThe game will not launch automatically.";
        if (!inspect
            && MessageBoxW(window, prompt.c_str(), L"Restore STFC Mod", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2)
                   != IDYES)
          return 0;
        state->busy = true;
        EnableWindow(state->restore, FALSE);
        SetRecoveryText(
            state->label,
            inspect ? L"Checking the retained backup and current installation..."
                    : L"Verifying and restoring the previous signed mod version...\nPlease keep this window open.");
        try {
          state->worker = std::thread([state, window, inspect] {
            try {
              if (inspect) {
                const auto fresh        = InspectOfflineSelection(state->entry.installation);
                state->selection        = fresh.identity;
                state->previous_version = fresh.version;
                state->result = "Verified previous version " + fresh.version
                                + ".\n\nClose all games using this installation, then choose Restore previous version.";
              } else {
                RestoreOffline(state->entry.installation, state->selection);
                state->completed = true;
                state->selection.clear();
                state->result =
                    "Restored verified version " + state->previous_version
                    + ".\n\nStart the game normally when you are ready. Your profiles and settings were not changed.";
              }
            } catch (const std::exception& error) {
              state->selection.clear();
              state->result = std::string("Recovery stopped: ") + error.what()
                              + "\n\nFix the issue, then choose Check again. Local evidence was retained. Use the "
                                "official downloads if needed.";
            } catch (...) {
              state->selection.clear();
              state->result = "Recovery stopped. Choose Check again to revalidate, or use the official downloads.";
            }
            PostMessageW(window, WM_APP + 1, 0, 0);
          });
        } catch (...) {
          state->busy = false;
          state->selection.clear();
          SetWindowTextW(state->restore, L"Check again");
          EnableWindow(state->restore, TRUE);
          SetRecoveryText(state->label,
                          L"The recovery worker could not start. Choose Check again, or use the official downloads.");
        }
      }
      return 0;
    }
    if (message == WM_APP + 1) {
      if (state->worker.joinable())
        state->worker.join();
      state->busy = false;
      SetWindowTextW(state->restore, state->selection.empty() ? L"Check again" : L"Restore previous version");
      EnableWindow(state->restore, !state->completed);
      SetRecoveryText(state->label, Wide(state->result));
      return 0;
    }
    if (message == WM_CLOSE) {
      if (!state->busy)
        DestroyWindow(window);
      return 0;
    }
    if (message == WM_DESTROY) {
      PostQuitMessage(0);
      return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
  }

  void ApplyWindowBadge(HWND window, HINSTANCE module)
  {
    for (const auto small_icon : {false, true}) {
      const auto icon =
          static_cast<HICON>(LoadImageW(module, MAKEINTRESOURCEW(STFC_MOD_BADGE_ICON), IMAGE_ICON,
                                        GetSystemMetrics(small_icon ? SM_CXSMICON : SM_CXICON),
                                        GetSystemMetrics(small_icon ? SM_CYSMICON : SM_CYICON), LR_SHARED));
      if (icon)
        SendMessageW(window, WM_SETICON, small_icon ? ICON_SMALL : ICON_BIG, reinterpret_cast<LPARAM>(icon));
    }
  }

  void RunRecoveryWindow()
  {
    Require(SamePath(ProcessPath(GetCurrentProcess()), SystemHost()),
            "Recovery must run through the fixed Windows system DLL host.");
    HMODULE module = nullptr;
    Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
            "Could not identify the loaded recovery worker.");
    OfflineWindow state;
    state.entry = ReadRecoveryEntry(ModulePath(module), true);
    (void)SetCurrentProcessExplicitAppUserModelID(STFC_RECOVERY_APP_ID);
    state.text = L"Installation:\n" + state.entry.installation.directory.native() + L"\n\nInstalled: "
                 + InstalledVersionLabel(state.entry.installation.dll);
    try {
      const auto fresh       = InspectOfflineSelection(state.entry.installation);
      state.selection        = fresh.identity;
      state.previous_version = fresh.version;
      state.text += L"\nVerified previous version: " + Wide(state.previous_version)
                    + L"\n\nClose every game using this installation before restoring. No automatic relaunch.";
    } catch (const std::exception& error) {
      state.text +=
          L"\n\nRestore unavailable: " + Wide(error.what()) + L"\n\nUse the official downloads to reinstall the mod.";
    }
    if (!state.entry.signed_host)
      state.text += L"\n\nUnsigned local science recovery host; restore still requires a signed, verified package.";
    WNDCLASSW type{};
    type.lpfnWndProc   = &RecoveryWindowProc;
    type.hInstance     = GetModuleHandleW(nullptr);
    type.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    type.lpszClassName = L"STFCModRecoveryV1";
    Require(RegisterClassW(&type), "Windows could not create the recovery window class.");
    auto window = CreateWindowExW(WS_EX_APPWINDOW, type.lpszClassName, L"Recover STFC Mod",
                                  WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT,
                                  CW_USEDEFAULT, 636, 350, nullptr, nullptr, type.hInstance, &state);
    Require(window, "Windows could not create the recovery window.");
    ApplyWindowBadge(window, module);
    ShowWindow(window, SW_SHOWNORMAL);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
      if (!IsDialogMessageW(window, &message)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
      }
    }
    if (state.worker.joinable())
      state.worker.join();
  }

#if STFC_PROFILES_HOST
  void RunProfilesWindow(stfc::profiles::WindowsLauncherPage page = stfc::profiles::WindowsLauncherPage::Play)
  {
    Require(SamePath(ProcessPath(GetCurrentProcess()), SystemHost()),
            "Profiles must run through the fixed Windows system DLL host.");
    HMODULE module = nullptr;
    Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
            "Could not identify the loaded Profiles host.");
    auto entry = ReadMaintenanceEntry(ModulePath(module));
    if (stfc::profiles::ShowExistingWindowsMaintenance(entry.installation.directory))
      return;
    struct Admission final : stfc::profiles::LauncherAdmission {
      stfc::profiles::InstallationLease lease;
      Handle                            runtime, executable, assembly;
      explicit Admission(const RecoveryEntry& entry)
          : lease(stfc::profiles::DefaultCatalogRoot(), entry.installation.directory, false)
      {
        Require(lease.Owns(), "The selected installation is busy.");
        stfc::profiles::CheckInstallationReady(lease.Root(), lease.Directory());
        auto directory = OpenDirectory(lease.Directory());
        Require(Identity(directory.Get()) == entry.installation.identity, "The physical game installation changed.");
        runtime = OpenRegular(entry.installation.dll, "installed mod");
        VerifyProfilesMarker(runtime.Get());
        Require(HashFile(runtime.Get()) == HashFile(entry.host.Get()),
                "The installed mod has changed. Close this window and open STFC Profiles again. "
                "If the shortcut still shows this message, start the game normally once to refresh it.");
        executable = OpenRegular(entry.installation.executable);
        assembly   = OpenRegular(entry.installation.directory / L"GameAssembly.dll");
      }
    };
    const auto maintenance = MakeMaintenancePanelOptions(entry.installation.directory);
    stfc::profiles::ShowWindowsLauncher(
        entry.installation.directory,
        [&entry]() -> std::unique_ptr<stfc::profiles::LauncherAdmission> { return std::make_unique<Admission>(entry); },
        {module, STFC_MOD_BADGE_ICON, STFC_PROFILES_APP_ID}, &maintenance, page);
  }
#endif

  bool SupportsSessionReopen(std::string_view bytes)
  {
    try {
      (void)PeExportOffset(bytes, "STFCModShortcutsV1W", false);
      (void)PeExportOffset(bytes, "STFCModRestartHostV1W", false);
      return true;
    } catch (const std::exception&) {
      return false;
    }
  }

  void RefreshInstalledShortcuts(const std::filesystem::path& installation, std::string_view authorization = {})
  {
    // A prior release being restored may not offer this optional setup entry.
    // Only the newly installed DLL can author a cache record for its own compiled identity.
    const auto path      = installation / L"version.dll";
    auto       installed = OpenRegular(path, "installed mod");
    try {
      (void)PeExportOffset(ReadBytes(installed.Get(), max_windows_update_bytes), "STFCModShortcutsV1W", false);
    } catch (const std::exception&) {
      return;
    }
    const auto   host    = SystemHost();
    std::wstring command = QuoteArgument(host.native()) + L" " + QuoteArgument(path.native()) + L",STFCModShortcutsV1";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
#if STFC_PROFILES_HOST
    auto  environment       = stfc::profiles::MaintenanceChildEnvironment(authorization);
    auto* child_environment = environment.data();
#else
    void* child_environment = nullptr;
#endif
    Require(CreateProcessW(host.c_str(), command.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, child_environment, installation.c_str(),
                           &startup, &process),
            "The installed shortcut setup could not start.");
    Handle child(process.hProcess), thread(process.hThread);
    Require(WaitForSingleObject(child.Get(), 30000) == WAIT_OBJECT_0,
            "Shortcut setup is still running; startup will retry it.");
    DWORD code = 1;
    Require(GetExitCodeProcess(child.Get(), &code) && code == 0,
            "Shortcut setup did not finish; startup will retry it.");
  }

#if STFC_PROFILES_HOST
  void ApplyStoppedInstallation(const std::filesystem::path& directory, const nlohmann::json& descriptor,
                                Handle& candidate, const Package& package,
                                const stfc::profiles::InstallationLease& lease)
  {
    const auto installation = directory.parent_path().parent_path();
    auto       ancestry     = RetainDirectoryChain(installation);
    const auto identity     = Identity(ancestry.back().Get());
    Require(IdentityJson(identity) == descriptor.at("installationIdentity"),
            "The physical installation changed before apply.");
    auto       stage_anchor      = OpenDirectory(directory);
    auto       target_directory  = MutationDirectory(installation, identity);
    auto       working_directory = RetainWorkingDirectory(descriptor.at("workingDirectory"));
    const auto executable_path   = installation / L"prime.exe";
    auto       executable        = OpenRegular(executable_path);
    Require(IdentityJson(executable.Get()) == descriptor.at("parent").at("executableIdentity")
                && HashFile(executable.Get()) == descriptor.at("parent").at("executableSha256").get<std::string>(),
            "The exact game executable changed; relaunch/apply was refused.");
    auto arguments = descriptor.at("parent").at("arguments").get<std::vector<std::string>>();
    ValidateRelaunchArguments(arguments);
    Require(lease.Owns() && SamePath(lease.Directory(), installation),
            "The shared coordinator does not own the intended stopped installation.");
    stfc::profiles::CheckInstallationReady(lease.Root(), lease.Directory());
    RequireNoOtherGames(installation, identity);
    auto       backup     = OpenRegular(directory / L"previous.dll");
    const auto prior_hash = descriptor.at("previous").at("sha256").get<std::string>();
    Require(HashFile(backup.Get()) == prior_hash
                && IdentityJson(backup.Get()) == descriptor.at("previous").at("identity"),
            "The protected rollback backup changed.");
    const auto prior_package = PreviousPackage(descriptor);
    if (prior_package)
      VerifyCandidate(directory / L"previous.dll", backup.Get(), *prior_package);
    auto original = ReplacementBaseline(installation / L"version.dll");
    Require(IdentityJson(original.Get()) == descriptor.at("previous").at("originalIdentity")
                && HashFile(original.Get()) == prior_hash,
            "The installed DLL differs from the exact staged baseline; no update was applied.");
    candidate = RetainForMutation(candidate, directory / L"candidate.dll");
    VerifyCandidate(directory / L"candidate.dll", candidate.Get(), package);
    // Retain an independently verified restore file before touching the target. The durable previous.dll remains.
    const auto restore_path   = directory / (L"rollback-" + Wide(NewTransactionId()) + L".dll");
    auto       restore_writer = CreateRegular(restore_path);
    CopyFileBytes(backup.Get(), restore_writer.Get());
    auto restore = RetainForMutation(restore_writer, restore_path);
    Require(HashFile(restore.Get()) == prior_hash, "The atomic rollback copy does not match retained prior bytes.");
    auto ledger = CreateRegular(
        directory / (L"apply-" + std::to_wstring(GetCurrentProcessId()) + L"-" + Wide(NewTransactionId()) + L".jsonl"));
    const auto phase = [&](const char* value) {
      WriteBytes(ledger.Get(), nlohmann::json{{"schema", "stfc-mod-windows-update-apply/v1"},
                                              {"phase", value},
                                              {"candidateSha256", package.sha256},
                                              {"previousSha256", prior_hash},
                                              {"restoreFile", Utf8Path(restore_path.filename())}}
                                       .dump()
                                   + "\n");
    };
    std::optional<nlohmann::json> original_recovery;
    if (auto receipt = ExistingRecoveryReceipt(installation, identity))
      original_recovery = UnprotectRecovery(ReadBytes(receipt->Get(), 128 * 1024), identity);
    auto recovery_record =
        nlohmann::json{{"schema", "stfc-mod-verified-recovery/v1"},
                       {"installationIdentity", IdentityJson(identity)},
                       {"transaction", descriptor.at("transaction")},
                       {"previousUnavailableReason", descriptor.at("previous").value("unavailable", std::string{})},
                       {"current", {{"package", PackageJson(package)}, {"identity", IdentityJson(candidate.Get())}}},
                       {"previous", prior_package ? nlohmann::json{{"package", PackageJson(*prior_package)},
                                                                   {"identity", IdentityJson(backup.Get())}}
                                                  : nlohmann::json(nullptr)}};
    Installation recovery_installation;
    recovery_installation.directory = installation;
    recovery_installation.identity  = identity;
    CarryDistinctRecovery(recovery_installation, package, prior_hash, recovery_record);
    phase("prepared-under-profiles-exclusive-lease");
    bool candidate_installed = false;
    bool recovery_attempted  = false;
    try {
      AtomicReplaceDll(candidate.Get(), target_directory.Get());
      candidate_installed = true;
      Require(HashFile(candidate.Get()) == package.sha256, "Installed candidate bytes changed during commit.");
      recovery_attempted = true;
      PublishRecovery(installation, identity, recovery_record);
      phase("committed");
    } catch (...) {
      try {
        Require(HashFile(original.Get()) == prior_hash && HashFile(restore.Get()) == prior_hash,
                "Rollback refused because retained prior bytes changed.");
        if (candidate_installed) {
          Require(HashFile(candidate.Get()) == package.sha256, "Rollback refused because installed bytes changed.");
          AtomicReplaceDll(restore.Get(), target_directory.Get());
          Require(HashFile(restore.Get()) == prior_hash, "Atomic rollback bytes differ from the retained baseline.");
        }
        if (recovery_attempted) {
          // Restoring the prior receipt is part of recovery. If there was no history, publish an
          // authenticated disabled record rather than leave a new record pointing at restored old bytes.
          auto restored_record = original_recovery.value_or(
              nlohmann::json{{"schema", "stfc-mod-verified-recovery/v1"},
                             {"installationIdentity", IdentityJson(identity)},
                             {"transaction", descriptor.at("transaction")},
                             {"current", {{"package", nullptr}, {"identity", IdentityJson(restore.Get())}}},
                             {"previous", nullptr}});
          restored_record["current"]["identity"] = IdentityJson(candidate_installed ? restore.Get() : original.Get());
          PublishRecovery(installation, identity, restored_record);
        }
        phase("rolled-back");
      } catch (...) {
        phase("recovery-required");
        throw;
      }
      throw;
    }
    candidate = Handle{};
    original  = Handle{};
  }
#endif

  // Session Control can repeat after_apply before it retries restart. Only decorate local open
  // failures. In particular, preserve Profiles' continuation-lost signal after a worker starts.
  template <typename Action> void WithReopenStatus(bool committed, Action action)
  {
    try {
      action();
    } catch (const UpdateOpenError& error) {
      const auto status = committed ? "Update installed. " : "Update not confirmed. ";
      const auto next   = committed ? " Close this window. Start any stopped sessions normally."
                                    : " Close this window and check the installed mod before retrying.";
      throw std::runtime_error(std::string(status) + error.what() + next);
    }
  }

  // A result can contain an 8 MiB bounded Profiles snapshot encoded as a JSON
  // string. Account for worst-case JSON escaping and the authenticated envelope.
  constexpr DWORD restart_message_limit = 48 * 1024 * 1024 + 64 * 1024;

  std::string RestartMessageBytes(const nlohmann::json& message)
  {
    auto bytes = message.dump();
    Require(!bytes.empty() && bytes.size() <= restart_message_limit, "The restart handoff exceeds its size limit.");
    return bytes;
  }

#if STFC_PROFILES_HOST
  static_assert(restart_message_limit >= 6 * stfc::profiles::MaintenanceSnapshotByteLimit + 64 * 1024);
#endif

  std::wstring RestartPipeName(DWORD controller, std::string_view nonce)
  { return L"\\\\.\\pipe\\stfc-mod-restart-" + std::to_wstring(controller) + L"-" + Wide(nonce); }

  void WriteRestartMessage(HANDLE pipe, const nlohmann::json& message)
  {
    const auto bytes = RestartMessageBytes(message);
    Handle     event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Require(bool(event), "Could not create restart transport custody.");
    OVERLAPPED io{};
    io.hEvent              = event.Get();
    DWORD      transferred = 0;
    const bool immediate   = WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &transferred, &io);
    const auto error       = GetLastError();
    CompleteIo(pipe, io, immediate, error, transferred);
    Require(transferred == bytes.size(), "The restart handoff was truncated.");
  }

  nlohmann::json ReadRestartMessage(HANDLE pipe, DWORD timeout = 180000)
  {
    std::vector<char> bytes(restart_message_limit);
    Handle            event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Require(bool(event), "Could not create restart response custody.");
    OVERLAPPED io{};
    io.hEvent              = event.Get();
    DWORD      transferred = 0;
    const bool immediate   = ReadFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &transferred, &io);
    const auto error       = GetLastError();
    CompleteIo(pipe, io, immediate, error, transferred, timeout);
    Require(transferred != 0, "The restart host returned an empty response.");
    return nlohmann::json::parse(bytes.begin(), bytes.begin() + transferred);
  }

#if STFC_PROFILES_HOST
  stfc::profiles::WindowsLauncherAppearance MaintenanceAppearance()
  {
    HMODULE module = nullptr;
    Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
            "Could not identify the session controller module.");
    return {module, STFC_MOD_BADGE_ICON, L"Guffawaffle.STFCMod.Maintenance"};
  }

  RecoveryEntry LoadedMaintenanceEntry()
  {
    Require(SamePath(ProcessPath(GetCurrentProcess()), SystemHost()),
            "Session maintenance requires the fixed Windows system host.");
    auto entry     = ReadRecoveryEntry(ModulePath(MaintenanceAppearance().icon_module), true);
    auto installed = OpenRegular(entry.installation.dll, "installed mod");
    Require(HashFile(installed.Get()) == HashFile(entry.host.Get()),
            "This session window belongs to another mod version. Reopen it from the current game.");
    return entry;
  }

  void PrepareInstalledSessionHost(stfc::profiles::MaintenanceCoordinator&    coordinator,
                                   const stfc::profiles::MaintenanceProgress& progress, std::string_view expected_hash)
  {
    std::string warning;
    try {
      RefreshInstalledShortcuts(coordinator.Plan().game_directory, coordinator.Authorization());
    } catch (const UpdateOpenError&) {
      // Opening version.dll failed before setup could run. Report that failure even if the cache is missing too.
      throw;
    } catch (const std::exception&) {
      warning = "Some shortcuts could not be refreshed. Startup will retry.";
    }
    const auto cache =
        coordinator.Plan().game_directory / update_folder / recovery_hosts / Wide(expected_hash) / L"recovery.dll";
    auto entry = ReadRecoveryEntry(cache, false);
    Require(HashFile(entry.host.Get()) == expected_hash,
            "The installed session host is unavailable; start the game normally to repair it.");
    if (!warning.empty()) {
      auto plan       = nlohmann::json::parse(coordinator.ExportPlan());
      plan["message"] = std::move(warning);
      coordinator.ImportPlan(plan.dump());
      if (progress)
        progress(coordinator.Plan());
    }
  }

  // The old controller retains its reservation while this exact new host owns
  // relaunch. No C++ object or arbitrary executable path crosses the boundary.
  void RestartThroughInstalledHost(stfc::profiles::MaintenanceCoordinator&    coordinator,
                                   const stfc::profiles::MaintenanceProgress& progress, bool retry_failed_only,
                                   std::string_view expected_hash)
  {
    const auto installation = coordinator.Plan().game_directory;
    auto       installed    = OpenRegular(installation / L"version.dll", "installed mod");
    Require(HashFile(installed.Get()) == expected_hash, "The installed runtime changed before session restart.");
    const auto cache_path = installation / update_folder / recovery_hosts / Wide(expected_hash) / L"recovery.dll";
    auto       cached     = OpenRegular(cache_path, "cached restart helper");
    Require(HashFile(cached.Get()) == expected_hash, "The new session host does not match the installed runtime.");
    (void)PeExportOffset(ReadBytes(cached.Get(), max_windows_update_bytes), "STFCModRestartHostV1W", false);
    const auto      nonce = NewTransactionId();
    PrivateSecurity security;
    Handle pipe(CreateNamedPipeW(RestartPipeName(GetCurrentProcessId(), nonce).c_str(),
                                 PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                 64 * 1024, 64 * 1024, 1000, &security.attributes));
    Require(bool(pipe), "Could not create the private restart handoff.");
    const auto   system_host = SystemHost();
    std::wstring command     = QuoteArgument(system_host.native()) + L" " + QuoteArgument(cache_path.native())
                               + L",STFCModRestartHostV1 " + Wide(nonce) + L" " + std::to_wstring(GetCurrentProcessId())
                               + L" " + std::to_wstring(ProcessCreation(GetCurrentProcess()));
    auto         environment = stfc::profiles::MaintenanceChildEnvironment(coordinator.Authorization());
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    Require(CreateProcessW(system_host.c_str(), command.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, environment.data(), installation.c_str(),
                           &startup, &process),
            "The new session restart host could not start.");
    Handle child(process.hProcess), thread(process.hThread);
    bool   complete_result = false;
    try {
      Require(SamePath(ProcessPath(child.Get()), system_host), "The restart child is not the fixed Windows host.");
      Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
      Require(bool(event), "Could not retain restart connection custody.");
      OVERLAPPED io{};
      io.hEvent              = event.Get();
      const bool immediate   = ConnectNamedPipe(pipe.Get(), &io);
      const auto error       = GetLastError();
      DWORD      transferred = 0;
      if (!immediate && error != ERROR_PIPE_CONNECTED)
        CompleteIo(pipe.Get(), io, false, error, transferred);
      ULONG client = 0;
      Require(GetNamedPipeClientProcessId(pipe.Get(), &client) && client == process.dwProcessId,
              "The restart response came from a different process.");
      WriteRestartMessage(pipe.Get(), {{"schema", "stfc-mod-restart/v1"},
                                       {"nonce", nonce},
                                       {"controllerCreated", ProcessCreation(GetCurrentProcess())},
                                       {"childCreated", ProcessCreation(child.Get())},
                                       {"installedSha256", expected_hash},
                                       {"authorization", coordinator.Authorization()},
                                       {"retryFailedOnly", retry_failed_only},
                                       {"plan", coordinator.ExportPlan()}});
      for (;;) {
        const auto reply = ReadRestartMessage(pipe.Get());
        Require(reply.at("schema") == "stfc-mod-restart/v1" && reply.at("nonce") == nonce,
                "The restart response has a different transaction identity.");
        const auto kind = reply.at("kind").get<std::string>();
        if (reply.contains("plan")) {
          coordinator.ImportContinuationResult(reply.at("plan").get<std::string>());
          if (progress)
            progress(coordinator.Plan());
        }
        if (kind == "error") {
          complete_result = true;
          throw std::runtime_error(reply.at("message").get<std::string>());
        }
        Require(kind == "progress" || kind == "done", "Unexpected restart response.");
        if (kind == "done")
          break;
      }
      Require(WaitForSingleObject(child.Get(), 10000) == WAIT_OBJECT_0, "The restart host is still completing.");
    } catch (...) {
      // Stop only the exact continuation process created above. A job containing
      // its game children would destroy sessions that already restarted.
      if (WaitForSingleObject(child.Get(), 0) != WAIT_OBJECT_0) {
        if (!TerminateProcess(child.Get(), 192) && WaitForSingleObject(child.Get(), 0) != WAIT_OBJECT_0)
          throw stfc::profiles::CatalogError(
              "maintenance_continuation_lost",
              "The restart worker could not be stopped. Inspect running sessions before another restart.");
        if (WaitForSingleObject(child.Get(), 10000) != WAIT_OBJECT_0)
          throw stfc::profiles::CatalogError(
              "maintenance_continuation_lost",
              "The restart worker has not exited. Inspect running sessions before another restart.");
      }
      if (complete_result)
        throw;
      throw stfc::profiles::CatalogError("maintenance_continuation_lost",
                                         "Restart results were interrupted. Some sessions may already be running. "
                                         "Close this window and inspect sessions before retrying.");
    }
  }

  void RunRestartContinuation(const HostRequest& request)
  {
    auto   entry = LoadedMaintenanceEntry();
    Handle controller(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, request.parent));
    Require(bool(controller) && ProcessCreation(controller.Get()) == request.created
                && WaitForSingleObject(controller.Get(), 0) == WAIT_TIMEOUT
                && SamePath(ProcessPath(controller.Get()), SystemHost()),
            "The captured session controller is no longer available.");
    const auto pipe_name = RestartPipeName(request.parent, request.nonce);
    Require(WaitNamedPipeW(pipe_name.c_str(), 15000), "The captured restart handoff is unavailable.");
    Handle pipe(CreateFileW(pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED, nullptr));
    Require(bool(pipe), "Could not open the private restart handoff.");
    ULONG server = 0;
    Require(GetNamedPipeServerProcessId(pipe.Get(), &server) && server == request.parent,
            "The restart handoff belongs to another process.");
    DWORD mode = PIPE_READMODE_MESSAGE;
    Require(SetNamedPipeHandleState(pipe.Get(), &mode, nullptr, nullptr), "Could not establish restart message mode.");
    const auto initialization = ReadRestartMessage(pipe.Get(), 15000);
    Require(initialization.at("schema") == "stfc-mod-restart/v1" && initialization.at("nonce") == request.nonce
                && initialization.at("controllerCreated") == request.created
                && initialization.at("childCreated") == ProcessCreation(GetCurrentProcess())
                && initialization.at("installedSha256") == HashFile(entry.host.Get()),
            "The captured restart plan does not match this installed host.");
    stfc::profiles::MaintenanceCoordinator coordinator(stfc::profiles::DefaultCatalogRoot(),
                                                       entry.installation.directory);
    coordinator.AdoptContinuation(initialization.at("authorization").get<std::string>());
    coordinator.ImportPlan(initialization.at("plan").get<std::string>());
    const auto send = [&](const char* kind, std::string message = {}) {
      WriteRestartMessage(pipe.Get(), {{"schema", "stfc-mod-restart/v1"},
                                       {"nonce", request.nonce},
                                       {"kind", kind},
                                       {"message", message},
                                       {"plan", coordinator.ExportPlan()}});
    };
    try {
      coordinator.Restart([&](const auto&) { send("progress"); }, initialization.at("retryFailedOnly").get<bool>());
      send("done");
    } catch (const std::exception& error) {
      send("error", error.what());
    }
  }

  void RunRestartWindow()
  {
    auto                                      entry = LoadedMaintenanceEntry();
    stfc::profiles::WindowsMaintenanceOptions options;
    options.appearance = MaintenanceAppearance();
    options.restart    = [&](auto& coordinator, const auto& progress, bool retry_failed_only) {
      RestartThroughInstalledHost(coordinator, progress, retry_failed_only, HashFile(entry.host.Get()));
    };
    stfc::profiles::ShowWindowsMaintenance(stfc::profiles::DefaultCatalogRoot(), entry.installation.directory, options);
  }
#endif

  Package PublishedMaintenancePackage(std::string_view tag)
  {
    ValidatePackage({std::string(tag), std::string(tag.substr(1)), std::string(40, '0'), std::string(64, '0'),
                     std::string(40, '0')});
    const auto channel = PublishedChannel(tag);
    Require(channel && *channel != Channel::Dev, "Select a published signed Release or Pre package.");
    const auto manifest =
        FetchReleaseBody(std::string(package_release_root) + std::string(tag) + "/release-manifest.json",
                         max_package_manifest_bytes, true);
    const auto asset = SelectReleaseAsset(manifest, tag, *channel, "version.dll");
    Require(bool(asset), "The selected official release has no compatible signed Windows package metadata.");
    return {asset->tag, asset->version, asset->source_commit, asset->sha256, asset->profiles_revision};
  }

  std::string ReleaseVersionFromSignedDescription(std::string_view description)
  {
    constexpr std::string_view prefix = "STFC Community Mod | ";
    Require(description.starts_with(prefix), "The installed signed release label is unrecognized.");
    const auto display   = description.substr(prefix.size());
    const auto installed = IdentifyRelease(display);
    Require(installed && installed->channel != Channel::Dev, "The signed release track is unrecognized.");
    return std::string(display.substr(0, display.rfind(" · ")));
  }

  std::string InstalledSignedVersion(const std::filesystem::path& path, HANDLE file)
  {
    VerifySignature(path, file);
    SignatureTrust trust(path, file);
    Require(trust.status == ERROR_SUCCESS, "The installed publisher could not be rechecked.");
    auto* data   = WTHelperProvDataFromStateData(trust.state.hWVTStateData);
    auto* signer = data ? WTHelperGetProvSignerFromChain(data, 0, FALSE, 0) : nullptr;
    Require(signer && signer->psSigner, "The installed signature description is unavailable.");
    return ReleaseVersionFromSignedDescription(
        build_identity::windows::SignatureDescription(signer->psSigner->AuthAttrs, data->dwEncoding));
  }

  std::optional<Package> RecognizeInstalledPackage(const std::filesystem::path& path, HANDLE file)
  {
    try {
      const auto version = InstalledSignedVersion(path, file);
      auto       package = PublishedMaintenancePackage("v" + version);
      VerifyCandidate(path, file, package);
      return package;
    } catch (const std::exception&) {
      // Lack of network/manifest evidence does not block reinstall. Preserve the
      // baseline as unknown bytes, never offer it as a verified restore release.
      return {};
    }
  }

  Installation MaintenanceTarget(const std::filesystem::path& directory)
  {
    Require(directory.is_absolute() && SamePath(directory, MaintenanceInstallation()),
            "Maintenance can only target this worker's bound game installation.");
    Installation result;
    result.directory  = directory;
    result.dll        = directory / L"version.dll";
    result.executable = directory / L"prime.exe";
    result.ancestry   = RetainDirectoryChain(directory);
    result.identity   = Identity(result.ancestry.back().Get());
    auto executable   = OpenRegular(result.executable);
    return result;
  }

  OfflineTarget ObserveMaintenanceTarget(const Installation& installation)
  {
    OfflineTarget result;
    const auto    attributes = GetFileAttributesW(installation.dll.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
      Require(GetLastError() == ERROR_FILE_NOT_FOUND, "The installed DLL cannot be inspected safely.");
      return result;
    }
    result.file = ReplacementBaseline(installation.dll);
    Require(FileSize(result.file.Get()) <= max_windows_update_bytes,
            "The installed DLL exceeds the repair size bound.");
    result.identity = Identity(result.file.Get());
    result.hash     = HashFile(result.file.Get());
    return result;
  }

  struct MaintenanceReinstall {
    Installation           installation;
    OfflineTarget          baseline;
    std::optional<Package> previous_package;
    std::filesystem::path  directory;
    Package                package;
    Handle                 candidate, previous, rollback, journal, ledger, executable;
    FileIdentity           executable_identity;
    std::string            executable_hash;
    std::string            backup_selection;
    bool                   applied = false;
    std::string            warning;

    void RestorePreviousDll(HANDLE destination)
    {
      Require(HashFile(rollback.Get()) == baseline.hash, "The exact prior rollback bytes changed.");
      AtomicReplaceDll(rollback.Get(), destination);
      // This operation outlives the apply callback. A DELETE handle would block strict reopen of version.dll.
      rollback = Handle{};
    }

    void Phase(const char* phase)
    {
      Require(FileSize(ledger.Get()) < 62 * 1024, "The maintenance phase journal reached its preservation bound.");
      WriteBytes(ledger.Get(), nlohmann::json{{"schema", "stfc-mod-maintenance-apply/v1"},
                                              {"phase", phase},
                                              {"candidateSha256", package.sha256},
                                              {"previousSha256", baseline.hash},
                                              {"previousPresent", bool(baseline.file)}}
                                       .dump()
                                   + "\n");
    }
  };

  // This publication is for an explicit observed-state reinstall, not an old
  // history-based rollback. Preserve any old receipt without trusting its claims.
  void PublishObservedRecovery(MaintenanceReinstall& operation)
  {
    const auto&           installation = operation.installation;
    const auto            root         = installation.directory / update_folder;
    auto                  anchor       = OpenDirectory(root);
    auto                  destination  = MutationDirectory(root, Identity(anchor.Get()));
    const auto            path         = root / RecoveryFilename();
    std::optional<Handle> old;
    std::string           old_hash;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
      old.emplace(ReplacementBaseline(path));
      Require(FileSize(old->Get()) <= 128 * 1024, "The previous recovery record exceeds the preservation bound.");
      old_hash       = HashFile(old->Get());
      auto preserved = CreateRegular(operation.directory / L"previous-recovery-record.dat");
      CopyFileBytes(old->Get(), preserved.Get());
      Require(HashFile(preserved.Get()) == old_hash, "The previous recovery record could not be preserved exactly.");
    } else {
      Require(GetLastError() == ERROR_FILE_NOT_FOUND, "The previous recovery record cannot be inspected safely.");
    }
    const bool meaningful_previous =
        operation.previous_package && operation.previous_package->sha256 != operation.package.sha256;
    auto record = nlohmann::json{
        {"schema", "stfc-mod-verified-recovery/v1"},
        {"installationIdentity", IdentityJson(installation.identity)},
        {"transaction", Utf8Path(operation.directory.filename())},
        {"current",
         {{"package", PackageJson(operation.package)}, {"identity", IdentityJson(operation.candidate.Get())}}},
        {"previous", meaningful_previous ? nlohmann::json{{"package", PackageJson(*operation.previous_package)},
                                                          {"identity", IdentityJson(operation.previous.Get())}}
                                         : nlohmann::json(nullptr)},
        {"previousUnavailableReason",
         "Prior bytes were missing, identical, or not recognized as a published signed release."}};
    // B over B is a repair, not a new rollback generation.
    CarryDistinctRecovery(installation, operation.package, operation.baseline.hash, record);
    const auto incoming = root / (L"recovery-" + Wide(NewTransactionId()) + L".writing");
    auto       writer   = CreateRegular(incoming);
    WriteBytes(writer.Get(), ProtectRecovery(record, installation.identity));
    auto file = RetainForMutation(writer, incoming);
    if (old) {
      auto current = ReplacementBaseline(path);
      Require(Identity(current.Get()) == Identity(old->Get()) && HashFile(current.Get()) == old_hash,
              "The recovery record changed during reinstall; its replacement was refused.");
    } else {
      Require(GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND,
              "A recovery record appeared during reinstall; it was preserved.");
    }
    AtomicReplaceFile(file.Get(), destination.Get(), RecoveryFilename(), bool(old));
  }

#if STFC_PROFILES_HOST
  void CommitObservedReinstall(MaintenanceReinstall& operation, const stfc::profiles::InstallationLease& lease)
  {
    auto& installation = operation.installation;
    Require(lease.Owns() && SamePath(lease.Directory(), installation.directory),
            "Reinstall does not own the intended installation lease.");
    stfc::profiles::CheckInstallationReady(lease.Root(), lease.Directory());
    auto directory = OpenDirectory(installation.directory);
    Require(Identity(directory.Get()) == installation.identity, "The physical installation changed before reinstall.");
    RequireNoOtherGames(installation.directory, installation.identity);
    auto executable = OpenRegular(installation.executable);
    Require(Identity(executable.Get()) == operation.executable_identity
                && HashFile(executable.Get()) == operation.executable_hash,
            "The game executable changed after this reinstall was prepared.");
    RequireOfflineTargetUnchanged(installation, operation.baseline);
    if (!operation.backup_selection.empty())
      RequireMaintenanceBackupUnchanged(installation, operation.backup_selection, operation.package);
    operation.candidate = RetainForMutation(operation.candidate, operation.directory / L"candidate.dll");
    VerifyCandidate(operation.directory / L"candidate.dll", operation.candidate.Get(), operation.package);
    auto destination = MutationDirectory(installation.directory, installation.identity);
    operation.Phase("prepared-under-profiles-exclusive-lease");
    bool replaced = false;
    try {
      AtomicReplaceFile(operation.candidate.Get(), destination.Get(), L"version.dll", bool(operation.baseline.file));
      replaced       = true;
      auto installed = ReplacementBaseline(installation.dll);
      Require(Identity(installed.Get()) == Identity(operation.candidate.Get())
                  && HashFile(installed.Get()) == operation.package.sha256,
              "The installed candidate changed during reinstall.");
      VerifyCandidate(installation.dll, installed.Get(), operation.package);
      operation.Phase("committed-observed-and-verified");
      operation.applied = true;
    } catch (...) {
      try {
        if (replaced) {
          auto installed = ReplacementBaseline(installation.dll);
          Require(Identity(installed.Get()) == Identity(operation.candidate.Get())
                      && HashFile(installed.Get()) == operation.package.sha256,
                  "The repair target changed; automatic rollback refused to overwrite another file.");
          if (operation.baseline.file) {
            operation.RestorePreviousDll(destination.Get());
          } else {
            RemoveExactRepair(installation, operation.candidate.Get());
          }
        }
        operation.Phase("rolled-back-to-exact-original-bytes-or-absence");
      } catch (...) {
        operation.Phase("recovery-required-original-evidence-retained");
        throw;
      }
      throw;
    }
    // Installation truth is established by signed bytes observed above. A bad
    // old receipt cannot invalidate a successful explicit reinstall.
    try {
      PublishObservedRecovery(operation);
      operation.Phase("recovery-history-published");
    } catch (const std::exception& error) {
      operation.warning =
          std::string("The signed release is installed; recovery history could not be refreshed: ") + error.what();
      try {
        operation.Phase("installed-history-refresh-unavailable");
      } catch (const std::exception&) {
        // Disk truth was verified after commit. A full/unavailable journal
        // cannot turn a successful signed install into a stale-history failure.
      }
    }
    operation.candidate     = Handle{};
    operation.baseline.file = Handle{};
  }
#endif

  std::string ObserveMaintenanceHistory(const Installation& installation, const OfflineTarget& target)
  {
    // History supplies intent, never authority to write. A bounded inspection
    // reconciles each authenticated intent with the bytes actually present now;
    // stale or corrupt history cannot prevent a new explicit reinstall.
    const auto root       = installation.directory / update_folder;
    const auto attributes = GetFileAttributesW(root.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
      Require(GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND,
              "Maintenance history cannot be inspected safely.");
      return {};
    }
    auto            anchor    = OpenDirectory(root);
    size_t          inspected = 0, matching_candidate = 0, matching_prior = 0, other = 0, unavailable = 0;
    std::error_code enumeration_error;
    std::filesystem::directory_iterator entries(root, enumeration_error);
    if (enumeration_error)
      return " Local maintenance history is unavailable; reinstall remains available.";
    for (const auto& entry : entries) {
      if (++inspected > 128)
        return " Older maintenance history was left untouched; current files were inspected directly.";
      const auto nonce = Utf8Path(entry.path().filename());
      if (!LowerHex(nonce, 32))
        continue;
      try {
        auto       ancestry = RetainDirectoryChain(entry.path());
        const auto path     = entry.path() / L"maintenance.dat";
        const auto present  = GetFileAttributesW(path.c_str());
        if (present == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND)
          continue;
        auto       receipt = OpenRegular(path);
        const auto intent  = UnprotectLocalRecord(ReadBytes(receipt.Get(), 128 * 1024), installation.identity,
                                                  "stfc-mod-observed-reinstall/v1");
        Require(intent.at("schema") == "stfc-mod-observed-reinstall/v1"
                    && intent.at("installationIdentity") == IdentityJson(installation.identity)
                    && intent.at("transaction") == nonce,
                "A maintenance intent belongs to another transaction.");
        const auto package = PackageFromJson(intent.at("package"));
        if (target.file && target.hash == package.sha256) {
          VerifyCandidate(installation.dll, target.file.Get(), package);
          ++matching_candidate;
        } else if ((target.file && intent.at("previousPresent") == true
                    && target.hash == intent.at("previousSha256").get<std::string>())
                   || (!target.file && intent.at("previousPresent") == false)) {
          ++matching_prior;
        } else {
          ++other;
        }
      } catch (const std::exception&) {
        ++unavailable;
      }
    }
    if (matching_candidate)
      return "\r\n\r\nThe installed mod matches a previously verified update.";
    if (matching_prior)
      return "\r\n\r\nThe installed files match the state saved before an earlier update. You can reinstall a release.";
    if (other || unavailable)
      return "\r\n\r\nSome saved update details are out of date or couldn't be read. They've been kept. "
             "Repair will check the files you have now.";
    return {};
  }

  void RunHost(const HostRequest& request)
  {
    Require(SamePath(ProcessPath(GetCurrentProcess()), SystemHost()),
            "The update export requires the trusted Windows system host.");
    Handle parent(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, request.parent));
    Require(bool(parent) && ProcessCreation(parent.Get()) == request.created
                && WaitForSingleObject(parent.Get(), 0) == WAIT_TIMEOUT,
            "The captured parent game is no longer the requested process.");
    HMODULE module = nullptr;
    Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
            "Could not bind the local host module.");
    const auto host_path = std::filesystem::canonical(ModulePath(module));
    const auto directory = host_path.parent_path();
    Require(host_path.filename() == L"host.dll" && directory.filename() == Wide(request.nonce)
                && directory.parent_path().filename() == update_folder,
            "The host is not in its captured nonce staging directory.");
    auto       ancestry     = RetainDirectoryChain(directory);
    const auto installation = directory.parent_path().parent_path();
    const auto parent_path  = ProcessPath(parent.Get());
    Require(profile_bootstrap::IsPrimeExecutable(parent_path.native()), "The helper parent is not prime.exe.");
    auto parent_directory       = OpenDirectory(parent_path.parent_path());
    auto installation_directory = OpenDirectory(installation);
    Require(Identity(parent_directory.Get()) == Identity(installation_directory.Get()),
            "The helper parent targets another installation.");
    const auto pipe_name = PipeName(request.parent, request.nonce);
    Require(WaitNamedPipeW(pipe_name.c_str(), 15000), "The captured parent handshake is unavailable.");
    Handle pipe(CreateFileW(pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED, nullptr));
    Require(bool(pipe), "Could not connect to the captured parent handshake.");
    ULONG server = 0;
    Require(GetNamedPipeServerProcessId(pipe.Get(), &server) && server == request.parent,
            "The helper handshake belongs to another process.");
    DWORD mode = PIPE_READMODE_MESSAGE;
    Require(SetNamedPipeHandleState(pipe.Get(), &mode, nullptr, nullptr),
            "Could not establish message-bound helper IPC.");
    const auto         initialization = ReadPipe(pipe.Get());
    std::istringstream input(initialization);
    std::string        verb, descriptor_hash, host_hash, extra;
    Require(bool(input >> verb >> descriptor_hash >> host_hash) && !(input >> extra) && verb == "INIT"
                && LowerHex(descriptor_hash, 64) && LowerHex(host_hash, 64),
            "Invalid helper initialization.");
    auto host            = OpenRegular(host_path);
    auto descriptor_file = OpenRegular(directory / L"journal.json");
    Require(HashFile(host.Get()) == host_hash && HashFile(descriptor_file.Get()) == descriptor_hash,
            "The same-DLL host or exact descriptor differs from its parent binding.");
    const auto descriptor = ParseDescriptor(ReadBytes(descriptor_file.Get(), 64 * 1024));
    Require(descriptor.at("schema") == "stfc-mod-windows-update-stage/v1" && descriptor.at("phase") == "verified-staged"
                && descriptor.at("transaction") == request.nonce && descriptor.at("parent").at("pid") == request.parent
                && descriptor.at("parent").at("created") == request.created && descriptor.at("target") == "version.dll"
                && descriptor.at("host").at("sha256") == host_hash
                && FromUtf8Path(descriptor.at("installation").get<std::string>()) == installation
                && descriptor.at("installationIdentity") == IdentityJson(installation_directory.Get()),
            "The captured helper descriptor is out of scope.");
    const auto package   = DescriptorPackage(descriptor);
    auto       candidate = OpenRegular(directory / L"candidate.dll");
    Require(IdentityJson(candidate.Get()) == descriptor.at("candidate").at("identity"),
            "The helper candidate identity changed.");
    VerifyCandidate(directory / L"candidate.dll", candidate.Get(), package);
    ValidateRelaunchArguments(descriptor.at("parent").at("arguments").get<std::vector<std::string>>());
    if (const auto previous = PreviousPackage(descriptor)) {
      auto backup = OpenRegular(directory / L"previous.dll");
      Require(IdentityJson(backup.Get()) == descriptor.at("previous").at("identity"),
              "The helper's verified previous payload identity changed.");
      VerifyCandidate(directory / L"previous.dll", backup.Get(), *previous);
    }
    auto   recovery_receipt  = ExistingRecoveryReceipt(installation, Identity(installation_directory.Get()));
    auto   working_directory = RetainWorkingDirectory(descriptor.at("workingDirectory"));
    Handle transaction(CreateFileW((directory / L"host.lock").c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                   OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    Require(bool(transaction), "Another helper owns the staged transaction.");
    RegularFile(transaction.Get());
#if STFC_PROFILES_HOST
    std::mutex                                consent_mutex;
    std::atomic_bool                          stop_consent = false, consent_failed = false, review_presented = false;
    bool                                      ready_sent = false, committed = false;
    std::jthread                              heartbeat([&](std::stop_token stop) {
      while (!stop.stop_requested() && !stop_consent.load()) {
        try {
          std::lock_guard lock(consent_mutex);
          if (stop_consent.load())
            break;
          Require(WaitForSingleObject(parent.Get(), 0) == WAIT_TIMEOUT,
                  "The initiating game exited before confirmation.");
          WritePipe(pipe.Get(), std::string(review_presented.load() ? "REVIEW " : "WAIT ") + request.nonce);
        } catch (...) {
          consent_failed = true;
          break;
        }
        for (int tick = 0; tick != 20 && !stop.stop_requested() && !stop_consent.load(); ++tick)
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
    });
    stfc::profiles::WindowsMaintenanceOptions options;
    options.appearance       = MaintenanceAppearance();
    options.update           = true;
    options.target_label     = package.tag;
    options.presented        = [&] { review_presented = true; };
    const bool can_reopen    = SupportsSessionReopen(ReadBytes(candidate.Get(), max_windows_update_bytes));
    options.reopen_available = can_reopen;
    if (can_reopen)
      options.confirmed_ordinary_update =
          stfc::profiles::WindowsMaintenanceInitiatingSession{request.parent, request.created};
    options.accepted = [&](const auto& plan, bool reopen) {
      Require(!reopen || can_reopen, "This version must be started normally after updating.");
      const auto initiating = std::find_if(plan.sessions.begin(), plan.sessions.end(), [&](const auto& session) {
        return session.process_id == request.parent && session.started == request.created;
      });
      Require(initiating != plan.sessions.end(), "The initiating session is missing from the confirmed plan.");
      {
        std::lock_guard lock(consent_mutex);
        Require(!consent_failed.load() && WaitForSingleObject(parent.Get(), 0) == WAIT_TIMEOUT,
                "The initiating game is no longer available; no other sessions were closed.");
        stop_consent = true;
        WritePipe(pipe.Get(), "READY " + request.nonce + " " + package.sha256);
        ready_sent = true;
      }
      // READY acknowledges custody. The shared coordinator requests normal
      // shutdown of this captured parent together with the other sessions.
    };
    options.apply = [&](const auto& lease) {
      ApplyStoppedInstallation(directory, descriptor, candidate, package, lease);
      committed = true;
    };
    options.after_apply = [&](auto& coordinator, const auto& progress) {
      if (can_reopen) {
        WithReopenStatus(committed, [&] { PrepareInstalledSessionHost(coordinator, progress, package.sha256); });
      } else {
        try {
          RefreshInstalledShortcuts(coordinator.Plan().game_directory, coordinator.Authorization());
        } catch (const std::exception&) {
          // Optional setup is retried by the installed runtime on normal startup.
        }
        auto plan       = nlohmann::json::parse(coordinator.ExportPlan());
        plan["message"] = "The update is installed. Start the game normally to reopen sessions.";
        coordinator.ImportPlan(plan.dump());
        if (progress)
          progress(coordinator.Plan());
      }
    };
    options.restart = [&](auto& coordinator, const auto& progress, bool retry_failed_only) {
      // Also supports reopening stopped sessions after a refused/rolled-back apply.
      // Each attempt rebinds to whichever exact verified runtime is now installed.
      const auto expected = committed ? package.sha256 : host_hash;
      Require(!committed || can_reopen, "The update is installed. Start the game normally to reopen sessions.");
      WithReopenStatus(committed, [&] {
        auto installed = OpenRegular(installation / L"version.dll", "installed mod");
        Require(HashFile(installed.Get()) == expected,
                "The installed runtime cannot safely reopen the captured sessions.");
        PrepareInstalledSessionHost(coordinator, progress, expected);
        RestartThroughInstalledHost(coordinator, progress, retry_failed_only, expected);
      });
    };
    stfc::profiles::WindowsMaintenanceResult result;
    try {
      result = stfc::profiles::ShowWindowsMaintenance(stfc::profiles::DefaultCatalogRoot(), installation, options);
    } catch (...) {
      stop_consent = true;
      throw;
    }
    {
      std::lock_guard lock(consent_mutex);
      stop_consent = true;
      if (!ready_sent && !consent_failed.load()) {
        const auto reply = !descriptor.value("detailedReview", false) ? "CANCEL "
                           : result.existing                          ? "EXISTING "
                           : !result.error.empty()                    ? "FAILED "
                                                                      : "DECLINED ";
        WritePipe(pipe.Get(), reply + request.nonce);
      }
    }
#else
    Refuse("The helper requires the linked canonical Profiles session coordinator.");
#endif
  }
} // namespace

#if STFC_PROFILES_HOST
void RunCachedProfilesMaintenanceWindow()
{ RunProfilesWindow(stfc::profiles::WindowsLauncherPage::Mod); }
#endif

std::filesystem::path MaintenanceInstallation()
{
  HMODULE module = nullptr;
  Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
          "Could not identify the loaded maintenance worker.");
  const auto path = ModulePath(module);
  if (path.filename() == L"recovery.dll") {
    Require(SamePath(ProcessPath(GetCurrentProcess()), SystemHost()),
            "A retained maintenance worker must run in the fixed Windows system host.");
    return ReadMaintenanceEntry(path).installation.directory;
  }
  auto installation = profile_bootstrap::IsPrimeExecutable(ProcessPath(GetCurrentProcess()).native())
                          ? ResolveInstallation()
                          : ResolveShortcutInstallation();
  VerifyWorkerIdentity(installation.dll);
  return installation.directory;
}

InstallationObservation ObserveInstallation(const std::filesystem::path& game_directory)
{
  InstallationObservation result;
  try {
    auto       installation   = MaintenanceTarget(game_directory);
    auto       target         = ObserveMaintenanceTarget(installation);
    const auto inspect_backup = [&] {
      try {
        const auto backup        = InspectOfflineSelection(installation);
        result.restore_available = !backup.version.empty() && !backup.identity.empty();
        result.restore_identity  = backup.identity;
        result.restore_version   = backup.version;
      } catch (const std::exception&) {
        const auto retained = ReadLocalBackups(installation, target);
        const auto found =
            std::ranges::find_if(retained, [&](const auto& item) { return item.package.sha256 != target.hash; });
        if (found != retained.end()) {
          result.restore_available = true;
          result.restore_identity  = found->selection;
          result.restore_version   = found->package.version;
          result.details += "\r\n\r\nA verified local backup is available. You can restore it without a download.";
        } else
          result.details += "\r\n\r\nNo verified local backup was found. You can still download and reinstall a signed release.";
      }
    };
    if (!target.file) {
      result.state   = "missing";
      result.details = "The mod DLL (version.dll) is missing. Choose a signed release to install it again.";
      result.details += ObserveMaintenanceHistory(installation, target);
      inspect_backup();
      return result;
    }
    result.sha256 = target.hash;
    try {
      const VersionResource resource(installation.dll, 1024 * 1024);
      const auto&           version = resource.Fixed();
      result.version                = std::to_string(HIWORD(version.dwFileVersionMS)) + "."
                                      + std::to_string(LOWORD(version.dwFileVersionMS)) + "."
                                      + std::to_string(HIWORD(version.dwFileVersionLS));
    } catch (const std::exception&) {
    }
    try {
      result.version          = InstalledSignedVersion(installation.dll, target.file.Get());
      result.signed_publisher = true;
      result.state            = "signed";
      result.details = "Your installed mod has a verified publisher signature. The selected release will be "
                       "checked again before installation.";
    } catch (const std::exception&) {
      result.state   = "unrecognized";
      result.details = "This copy of the mod couldn't be verified as a signed release. You can reinstall a signed "
                       "version; your current DLL will be saved first.";
    }
    try {
      auto recovery = ReadRecovery(installation);
      // History can supply previously verified release metadata, but cannot
      // supersede the current hash, signed payload or physical file identity.
      result.state            = "published";
      result.version          = recovery.current_package.version;
      result.signed_publisher = true;
      result.details = "Your installed mod matches a verified release.";
    } catch (const std::exception&) {
    }
    if (!result.signed_publisher && LocalRecoveryChannel(build_identity::CompiledChannel())) {
      try {
        VerifyWorkerIdentity(installation.dll);
        result.local_test_build = true;
      } catch (const std::exception&) {
      }
    }
    inspect_backup();
    result.details += ObserveMaintenanceHistory(installation, target);
  } catch (const std::exception& error) {
    result.state   = "unavailable";
    result.details = error.what();
  }
  return result;
}

static MaintenanceResult RunMaintenanceReinstall(const std::filesystem::path& game_directory, std::string_view bytes,
                                                 const Package& package, bool newer_only, MaintenanceBackup* backup)
{
#if STFC_PROFILES_HOST
  try {
    Require(SamePath(ProcessPath(GetCurrentProcess()), SystemHost()),
            "Reinstall must run outside the game in the verified Windows DLL host.");
    ValidatePackage(package);
    MaintenanceReinstall operation;
    operation.installation = MaintenanceTarget(game_directory);
    operation.package      = package;
    if (backup) {
      RequireMaintenanceBackupUnchanged(operation.installation, backup->selection, package);
      operation.baseline         = std::move(backup->target);
      operation.backup_selection = backup->selection;
      RequireOfflineTargetUnchanged(operation.installation, operation.baseline);
    } else {
      Require(PackageJson(PublishedMaintenancePackage(package.tag)) == PackageJson(package),
              "The selected package no longer matches its official release manifest.");
      operation.baseline = ObserveMaintenanceTarget(operation.installation);
    }
    if (newer_only) {
      Require(bool(operation.baseline.file), "Use explicit reinstall to repair a missing DLL.");
      const auto installed =
          mod_version::Parse(InstalledSignedVersion(operation.installation.dll, operation.baseline.file.Get()));
      Require(installed && PackageVersion(package) > *installed,
              "The selected release is no longer newer than the actual signed installed DLL; no game was closed.");
    }
    if (operation.baseline.file) {
      try {
        if (operation.baseline.hash == package.sha256) {
          VerifyCandidate(operation.installation.dll, operation.baseline.file.Get(), package);
          operation.previous_package = package;
        } else {
          operation.previous_package = ReadRecovery(operation.installation).current_package;
        }
      } catch (const std::exception&) {
        operation.previous_package =
            RecognizeInstalledPackage(operation.installation.dll, operation.baseline.file.Get());
      }
    }
    operation.executable          = OpenRegular(operation.installation.executable);
    operation.executable_identity = Identity(operation.executable.Get());
    operation.executable_hash     = HashFile(operation.executable.Get());
    const auto root               = game_directory / update_folder;
    Require(CreateDirectoryW(root.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
            "Could not create the maintenance staging directory.");
    auto       root_pin = OpenDirectory(root);
    const auto nonce    = NewTransactionId();
    operation.directory = root / Wide(nonce);
    Require(CreateDirectoryW(operation.directory.c_str(), nullptr),
            "Could not create an isolated reinstall transaction.");
    auto       stage_pin      = OpenDirectory(operation.directory);
    const auto candidate_path = operation.directory / L"candidate.dll";
    auto       writer         = CreateRegular(candidate_path);
    WriteBytes(writer.Get(), bytes);
    operation.candidate = RetainReadOnly(writer, candidate_path);
    VerifyCandidate(candidate_path, operation.candidate.Get(), package);
    if (operation.baseline.file) {
      writer = CreateRegular(operation.directory / L"previous.dll");
      CopyFileBytes(operation.baseline.file.Get(), writer.Get());
      operation.previous = RetainReadOnly(writer, operation.directory / L"previous.dll");
      Require(HashFile(operation.previous.Get()) == operation.baseline.hash,
              "The prior DLL could not be retained exactly.");
      writer = CreateRegular(operation.directory / L"rollback.dll");
      CopyFileBytes(operation.previous.Get(), writer.Get());
      operation.rollback = RetainForMutation(writer, operation.directory / L"rollback.dll");
      Require(HashFile(operation.rollback.Get()) == operation.baseline.hash,
              "The rollback bytes changed during retention.");
    }
    const auto intent =
        nlohmann::json{{"schema", "stfc-mod-observed-reinstall/v1"},
                       {"transaction", nonce},
                       {"installationIdentity", IdentityJson(operation.installation.identity)},
                       {"package", PackageJson(package)},
                       {"candidateIdentity", IdentityJson(operation.candidate.Get())},
                       {"previousPresent", bool(operation.baseline.file)},
                       {"previousSha256", operation.baseline.hash},
                       {"previousIdentity",
                        operation.baseline.file ? IdentityJson(operation.baseline.identity) : nlohmann::json(nullptr)},
                       {"previousPackage", operation.previous_package ? PackageJson(*operation.previous_package)
                                                                      : nlohmann::json(nullptr)},
                       {"executableSha256", operation.executable_hash},
                       {"executableIdentity", IdentityJson(operation.executable_identity)}};
    writer = CreateRegular(operation.directory / L"maintenance.dat");
    WriteBytes(writer.Get(),
               ProtectLocalRecord(intent, operation.installation.identity, "stfc-mod-observed-reinstall/v1"));
    operation.journal = RetainReadOnly(writer, operation.directory / L"maintenance.dat");
    operation.ledger  = CreateRegular(operation.directory / L"maintenance.jsonl");
    operation.Phase("verified-staged-no-game-closed");
    const bool                                can_reopen = SupportsSessionReopen(bytes);
    stfc::profiles::WindowsMaintenanceOptions options;
    options.appearance       = MaintenanceAppearance();
    options.update           = true;
    options.target_label     = package.tag;
    options.reopen_available = can_reopen;
    options.apply            = [&](const auto& lease) { CommitObservedReinstall(operation, lease); };
    options.accepted         = [&](const auto&, bool) {
      RequireOfflineTargetUnchanged(operation.installation, operation.baseline);
      if (!operation.backup_selection.empty())
        RequireMaintenanceBackupUnchanged(operation.installation, operation.backup_selection, package);
      VerifyCandidate(operation.directory / L"candidate.dll", operation.candidate.Get(), package);
    };
    if (operation.baseline.file && !operation.previous_package)
      options.target_label += " · Your current mod file will be saved first";
    options.after_apply = [&](auto& coordinator, const auto& progress) {
      WithReopenStatus(operation.applied, [&] {
        if (operation.applied && can_reopen)
          PrepareInstalledSessionHost(coordinator, progress, package.sha256);
        else if (operation.applied)
          RefreshInstalledShortcuts(game_directory, coordinator.Authorization());
      });
    };
    options.restart = [&](auto& coordinator, const auto& progress, bool retry_failed_only) {
      Require(!operation.applied || can_reopen, "This release must be started normally after installation.");
      Require(
          operation.applied || operation.previous_package,
          "The prior DLL is not a verified official runtime. Start the game manually only after a signed reinstall.");
      WithReopenStatus(operation.applied, [&] {
        const auto& expected = operation.applied ? package.sha256 : operation.previous_package->sha256;
        RestartThroughInstalledHost(coordinator, progress, retry_failed_only, expected);
      });
    };
    const auto result =
        stfc::profiles::ShowWindowsMaintenance(stfc::profiles::DefaultCatalogRoot(), game_directory, options);
    const auto version = package.tag.starts_with('v') ? package.tag.substr(1) : package.tag;
    if (result.existing)
      return {"Another window for these games is open. Look for it on the taskbar."};
    if (operation.applied && (!result.completed || !result.error.empty())) {
      const auto next = can_reopen
                            ? " Open STFC Profiles. Use Reopen games if it appears, or start any closed games normally."
                            : " Start the game normally when you’re ready.";
      return {.message = version + " is installed. The update window couldn’t finish." + next
                         + (result.error.empty() ? "" : "\r\n\r\nDetails for support\r\n" + result.error),
              .changed = true,
              .ok      = false};
    }
    if (!result.error.empty()) {
      throw std::runtime_error("The update stopped. Refresh to check which version is installed before trying again."
                               "\r\n\r\nDetails for support\r\n"
                               + result.error);
    }
    if (!operation.applied)
      return {"Update cancelled.", false, true};
    return {version + " is installed."
                + (operation.warning.empty() ? (can_reopen ? " Reopen STFC Profiles before launching another game."
                                                           : " Start the game normally when you’re ready.")
                                             : "\r\n\r\nDetails for support\r\n" + operation.warning),
            true};
  } catch (const std::exception& error) {
    throw std::runtime_error(std::string(error.what()));
  }
#else
  (void)game_directory;
  (void)bytes;
  (void)package;
  (void)newer_only;
  (void)backup;
  throw std::runtime_error("This package has no shared Profiles installation coordinator.");
#endif
}

MaintenanceResult ReinstallRelease(const std::filesystem::path& game_directory, std::string_view bytes,
                                   const Package& package, bool newer_only)
{ return RunMaintenanceReinstall(game_directory, bytes, package, newer_only, nullptr); }

bool ShowMaintenance()
{
#if STFC_PROFILES_HOST
  try {
    return stfc::profiles::ShowExistingWindowsMaintenance(MaintenanceInstallation());
  } catch (const std::exception&) {
    return false;
  }
#else
  return false;
#endif
}

MaintenanceResult RestoreMaintenanceBackup(const std::filesystem::path& game_directory,
                                           std::string_view             expected_identity)
{
  auto backup = ReadMaintenanceBackup(MaintenanceTarget(game_directory), expected_identity);
  // The same verified apply path owns consent, normal session closure, physical
  // baseline checks and rollback. There is no nested legacy window/message loop.
  return RunMaintenanceReinstall(game_directory, backup.bytes, backup.package, false, &backup);
}

std::vector<RecoveryInfo> LocalMaintenanceBackups(const std::filesystem::path& game_directory)
{
  auto                      installation = MaintenanceTarget(game_directory);
  auto                      target       = ObserveMaintenanceTarget(installation);
  std::vector<RecoveryInfo> result;
  std::set<std::string>     seen;
  for (const auto& backup : ReadLocalBackups(installation, target)) {
    if (!seen.insert(backup.package.sha256).second)
      continue;
    result.push_back(
        {backup.package.version, "Verified signed backup. No download is needed.", backup.selection});
  }
  return result;
}

std::string RepairMaintenanceShortcuts(const std::filesystem::path& game_directory)
{
#if STFC_PROFILES_HOST
  auto                              installation = MaintenanceTarget(game_directory);
  stfc::profiles::InstallationLease lease(stfc::profiles::DefaultCatalogRoot(), installation.directory, false, false,
                                          stfc::profiles::MaintenanceAuthorizationFromEnvironment());
  auto                              entry = RetainSignedMaintenanceEntry(installation);
  ComApartment                      apartment;
  return RepairHostedShortcuts(entry);
#else
  (void)game_directory;
  throw std::runtime_error("Shortcut repair requires the shared Profiles installation owner.");
#endif
}

bool MaintenanceRequiresHandoff()
{
  HMODULE module = nullptr;
  Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
          "Could not identify the running maintenance module.");
  return ModulePath(module).filename() != L"recovery.dll" && SamePath(ProcessPath(GetCurrentProcess()), SystemHost());
}

void AwaitMaintenanceHostExit(uint32_t process_id, uint64_t created)
{
  Require(!MaintenanceRequiresHandoff(), "Only the retained worker can accept an installed-host handoff.");
  Handle parent(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, process_id));
  if (!parent) {
    Require(GetLastError() == ERROR_INVALID_PARAMETER, "The original maintenance host cannot be inspected.");
    return;
  }
  Require(ProcessCreation(parent.Get()) == created, "The original maintenance host process identity changed.");
  if (WaitForSingleObject(parent.Get(), 0) == WAIT_OBJECT_0)
    return;
  try {
    Require(SamePath(ProcessPath(parent.Get()), SystemHost()), "The original maintenance host executable changed.");
  } catch (const std::exception&) {
    // An exited process can still have a valid PID/creation-time handle while
    // QueryFullProcessImageName no longer supplies its path. No wait remains.
    if (WaitForSingleObject(parent.Get(), 0) == WAIT_OBJECT_0)
      return;
    throw;
  }
  Require(WaitForSingleObject(parent.Get(), 15000) == WAIT_OBJECT_0,
          "The original DLL host is still open. No game was closed; retry from Update STFC Mod.lnk.");
}

std::string OpenMaintenance(std::wstring_view arguments)
{
  try {
    Require(arguments.size() <= 4096 && arguments.find(L'\0') == std::wstring_view::npos,
            "The maintenance command is invalid or too long.");
    if (ShowMaintenance())
      return {};
    const auto installation = MaintenanceInstallation();
#if STFC_PROFILES_HOST
    if (arguments.empty() && stfc::profiles::ShowExistingWindowsMaintenanceView(installation, "repair"))
      return {};
#endif
    HMODULE    module       = nullptr;
    Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&UpdateModuleAnchor), &module),
            "Could not identify the maintenance source.");
    auto cache_path = ModulePath(module);
    if (cache_path.filename() != L"recovery.dll") {
      try {
        (void)CreateRecoveryEntry(!profile_bootstrap::IsPrimeExecutable(ProcessPath(GetCurrentProcess()).native()));
      } catch (const std::exception&) {
        // A legacy cache-entry receipt is not authority over an independently
        // signed worker. The strict signed fallback below must still succeed.
      }
      auto installed = OpenRegular(installation / L"version.dll", "installed mod");
      cache_path = installation / update_folder / recovery_hosts / Wide(HashFile(installed.Get())) / L"recovery.dll";
    }
    auto entry = ReadMaintenanceEntry(cache_path);
    (void)PeExportOffset(ReadBytes(entry.host.Get(), max_windows_update_bytes), "STFCModMaintenanceV1W", false);
    const auto   host = SystemHost();
    std::wstring command =
        QuoteArgument(host.native()) + L" " + QuoteArgument(cache_path.native()) + L",STFCModMaintenanceV1";
    if (!arguments.empty())
      command += L" " + std::wstring(arguments);
    if (MaintenanceRequiresHandoff())
      command += L" --wait-for-host " + std::to_wstring(GetCurrentProcessId()) + L" "
                 + std::to_wstring(ProcessCreation(GetCurrentProcess()));
    auto                startup = InteractiveHostStartup();
    PROCESS_INFORMATION process{};
    Require(CreateProcessW(host.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, installation.c_str(),
                           &startup, &process),
            "The update and recovery window could not start.");
    Handle child(process.hProcess), thread(process.hThread);
    Require(SamePath(ProcessPath(child.Get()), host), "The maintenance view did not start in the fixed Windows host.");
    return {};
  } catch (const std::exception& error) {
    return std::string("Maintenance unavailable: ") + error.what();
  }
}

std::filesystem::path InstalledDll()
{
  try {
    return ResolveInstallation().dll;
  } catch (...) {
    return {};
  }
}

RecoveryEntryInfo PrepareRecoveryEntry()
{
  try {
    return CreateRecoveryEntry();
  } catch (const std::exception& error) {
    return {{}, std::string("Recovery shortcut unavailable: ") + error.what()};
  } catch (...) {
    return {{}, "Recovery shortcut unavailable. Use the official downloads if the game cannot start."};
  }
}

RecoveryInfo InspectRecovery()
{
  try {
    auto installation = ResolveInstallation();
    try {
      auto recovery = ReadRecovery(installation);
      return {recovery.previous_package.version,
              "A signed previous version is verified and retained for this exact installation.", recovery.identity};
    } catch (const std::exception&) {
      auto target = ObserveMaintenanceTarget(installation);
      for (const auto& backup : ReadLocalBackups(installation, target))
        if (backup.package.sha256 != target.hash)
          return {backup.package.version, "A retained signed package is verified independently of active history.",
                  backup.selection};
      throw;
    }
  } catch (const std::exception& error) {
    return {{}, std::string("Restore is unavailable: ") + error.what(), {}};
  } catch (...) {
    return {{}, "Restore is unavailable: the previous version could not be verified.", {}};
  }
}

std::string StageRecovery(std::string_view expected_identity)
{
  try {
    Require(LowerHex(expected_identity, 64), "The confirmed restore identity is missing or malformed.");
    auto installation = ResolveInstallation();
    if (auto local = FindLocalBackup(installation, expected_identity))
      return VerifyAndStage(local->bytes, local->package, {});
    auto recovery = ReadRecovery(installation);
    Require(recovery.identity == expected_identity,
            "The previous-version selection changed. Inspect it again before restoring.");
    const auto bytes = ReadBytes(recovery.previous.Get(), max_windows_update_bytes);
    return VerifyAndStage(bytes, recovery.previous_package, recovery.current_package);
  } catch (const std::exception& error) {
    return std::string("The previous version was not prepared: ") + error.what();
  } catch (...) {
    return "The previous version was not prepared: native verification failed. The installed mod is unchanged.";
  }
}

std::string VerifyAndStage(std::string_view downloaded_bytes, const Package& package,
                           std::optional<Package> previous_package)
{
  auto& state = State();
  {
    std::lock_guard lock(state.mutex);
    if (state.staging || state.staged)
      return "An update is already staging or staged; its protected files have been preserved.";
    state.staging = true;
  }
  struct Finish {
    UpdateState& state;
    ~Finish()
    {
      std::lock_guard lock(state.mutex);
      state.staging = false;
    }
  } finish{state};
  try {
    ValidatePackage(package);
    Require(!downloaded_bytes.empty() && downloaded_bytes.size() <= max_windows_update_bytes,
            "The downloaded DLL is empty or exceeds the 128 MiB update limit.");
    Sha256 download_hash;
    download_hash.Add(downloaded_bytes);
    Require(download_hash.Finish() == package.sha256, "The downloaded DLL SHA-256 differs from the selected release.");
    auto update               = std::make_unique<StagedUpdate>();
    update->package           = package;
    update->installation      = ResolveInstallation();
    update->working_directory = CapturedWorkingDirectory();
    const auto root           = update->installation.directory / update_folder;
    Require(CreateDirectoryW(root.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS,
            "Could not create the installation's isolated science staging folder.");
    update->installation.ancestry.push_back(OpenDirectory(root));
    const auto id     = NewTransactionId();
    update->nonce     = id;
    update->directory = root / id;
    Require(CreateDirectoryW(update->directory.c_str(), nullptr),
            "Could not create a new isolated update transaction.");
    update->installation.ancestry.push_back(OpenDirectory(update->directory));
    const auto candidate_path = update->directory / L"candidate.dll";
    update->candidate         = CreateRegular(candidate_path);
    WriteBytes(update->candidate.Get(), downloaded_bytes);
    update->candidate = RetainReadOnly(update->candidate, candidate_path);
    VerifyCandidate(candidate_path, update->candidate.Get(), package);

    // Backup current disk bytes only. This does not qualify the already mapped in-memory module.
    auto        installed            = OpenRegular(update->installation.dll, "installed mod");
    const auto  previous_hash        = HashFile(installed.Get());
    std::string previous_unavailable = "The previous installation has no verified signed release metadata.";
    if (previous_package && previous_package->sha256 == package.sha256) {
      previous_unavailable = "The previous installation uses the same payload as the installed version.";
      previous_package.reset();
    }
    if (previous_package) {
      try {
        VerifyCandidate(update->installation.dll, installed.Get(), *previous_package);
        previous_unavailable.clear();
      } catch (const std::exception&) {
        // An unsigned/development or otherwise mismatched baseline remains an emergency byte backup,
        // never an advertised previous release. It does not weaken candidate verification.
        previous_package.reset();
        previous_unavailable = "The previous installation could not be verified as a compatible signed release.";
      }
    }
    update->previous = CreateRegular(update->directory / L"previous.dll");
    CopyFileBytes(installed.Get(), update->previous.Get());
    update->previous = RetainReadOnly(update->previous, update->directory / L"previous.dll");
    Require(HashFile(update->previous.Get()) == previous_hash,
            "The durable rollback backup does not match the retained current disk bytes.");
    update->host = CreateRegular(update->directory / L"host.dll");
    CopyFileBytes(installed.Get(), update->host.Get());
    update->host = RetainReadOnly(update->host, update->directory / L"host.dll");
    Require(HashFile(update->host.Get()) == previous_hash,
            "The local same-DLL helper copy differs from the current module's disk bytes.");
    auto       executable      = OpenRegular(update->installation.executable);
    const auto executable_hash = HashFile(executable.Get());
    const auto descriptor =
        nlohmann::json{{"schema", "stfc-mod-windows-update-stage/v1"},
                       {"phase", "verified-staged"},
                       {"detailedReview", true},
                       {"transaction", id},
                       {"processId", GetCurrentProcessId()},
                       {"installation", Utf8Path(update->installation.directory)},
                       {"installationIdentity", IdentityJson(update->installation.identity)},
                       {"target", "version.dll"},
                       {"package", PackageJson(package)},
                       {"workingDirectory",
                        {{"path", Utf8Path(update->working_directory.path)},
                         {"identity", IdentityJson(update->working_directory.ancestry.back().Get())}}},
                       {"parent",
                        {{"pid", GetCurrentProcessId()},
                         {"created", ProcessCreation(GetCurrentProcess())},
                         {"executableSha256", executable_hash},
                         {"executableIdentity", IdentityJson(executable.Get())},
                         {"arguments", RelaunchArguments()}}},
                       {"host",
                        {{"file", "host.dll"},
                         {"sha256", previous_hash},
                         {"identity", IdentityJson(update->host.Get())},
                         {"trust", "local-current-module-copy-not-downloaded-payload"}}},
                       {"candidate",
                        {{"file", "candidate.dll"},
                         {"sha256", package.sha256},
                         {"bytes", FileSize(update->candidate.Get())},
                         {"identity", IdentityJson(update->candidate.Get())}}},
                       {"previous",
                        {{"file", "previous.dll"},
                         {"package", previous_package ? PackageJson(*previous_package) : nlohmann::json(nullptr)},
                         {"unavailable", previous_unavailable},
                         {"sha256", previous_hash},
                         {"bytes", FileSize(update->previous.Get())},
                         {"identity", IdentityJson(update->previous.Get())},
                         {"originalIdentity", IdentityJson(installed.Get())}}},
                       {"apply", "same-dll-host-after-exact-parent-exit-and-profiles-exclusive-lease"},
                       {"activeFilesChanged", false},
                       {"mappedImageQualified", false}};
    update->journal    = update->directory / L"journal.json";
    update->descriptor = CreateRegular(update->journal);
    WriteBytes(update->descriptor.Get(), descriptor.dump(2) + "\n");
    update->descriptor      = RetainReadOnly(update->descriptor, update->journal);
    update->descriptor_hash = HashFile(update->descriptor.Get());
    std::lock_guard lock(state.mutex);
    state.staged = std::move(update);
    return {};
  } catch (const std::exception& error) {
    return std::string("Windows update was not staged: ") + error.what();
  } catch (...) {
    return "Windows update was not staged: native verification failed. The installed mod is unchanged.";
  }
}

ApplyResult ApplyStaged()
{
  auto&         state  = State();
  StagedUpdate* update = nullptr;
  {
    std::lock_guard lock(state.mutex);
    if (state.staging || !state.staged)
      return {ReviewOutcome::Failed,
              state.staging ? "The update is still being prepared." : "No verified Windows update is ready."};
    state.staging = true;
    update        = state.staged.get();
  }
  struct Finish {
    UpdateState& state;
    ~Finish()
    {
      std::lock_guard lock(state.mutex);
      state.staging = false;
    }
  } finish{state};
  try {
    return {StartHelper(*update), {}};
  } catch (const std::exception& error) {
    return {ReviewOutcome::Failed, error.what()};
  } catch (...) {
    return {ReviewOutcome::Failed, "The update window could not be opened."};
  }
}

bool HandoffRunning()
{
  auto&           state = State();
  std::lock_guard lock(state.mutex);
  return state.staged && state.staged->helper_process
         && WaitForSingleObject(state.staged->helper_process.Get(), 0) != WAIT_OBJECT_0;
}

bool ReviewPending()
{ return review_pending.load(); }

std::string ShowUpdateReview(bool existing)
{
#if STFC_PROFILES_HOST
  try {
    if (existing) {
      Require(stfc::profiles::ShowExistingWindowsMaintenance(ResolveInstallation().directory),
              "Look for the open window on the taskbar. If it has closed, choose Install update again.");
      return {};
    }
    const auto process = review_process.load();
    const auto created = review_created.load();
    Require(process && created && review_pending.load(), "There is no pending update review for this game.");
    Require(stfc::profiles::ShowExistingWindowsMaintenance(ResolveInstallation().directory, process, created),
            "Look for the update window on the taskbar. You can also open STFC Profiles from the game folder.");
    return {};
  } catch (const std::exception& error) {
    return error.what();
  }
#else
  return "This package has no Profiles session view.";
#endif
}

bool Staged()
{
  auto&           state = State();
  std::lock_guard lock(state.mutex);
  return bool(state.staged);
}

std::string StagedTag()
{
  auto&           state = State();
  std::lock_guard lock(state.mutex);
  return state.staged ? state.staged->package.tag : std::string{};
}

std::filesystem::path StagedJournal()
{
  auto&           state = State();
  std::lock_guard lock(state.mutex);
  return state.staged ? state.staged->journal : std::filesystem::path{};
}

std::string OpenSessionRestart()
{
#if STFC_PROFILES_HOST
  try {
    (void)CreateRecoveryEntry();
    auto       installation = ResolveInstallation();
    auto       installed    = OpenRegular(installation.dll, "installed mod");
    const auto cache_path =
        installation.directory / update_folder / recovery_hosts / Wide(HashFile(installed.Get())) / L"recovery.dll";
    auto entry = ReadRecoveryEntry(cache_path, true);
    Require(HashFile(entry.host.Get()) == HashFile(installed.Get()), "The session host changed before opening.");
    (void)PeExportOffset(ReadBytes(entry.host.Get(), max_windows_update_bytes), "STFCModRestartV1W", false);
    const auto   host = SystemHost();
    std::wstring command =
        QuoteArgument(host.native()) + L" " + QuoteArgument(cache_path.native()) + L",STFCModRestartV1";
    auto                startup = InteractiveHostStartup();
    PROCESS_INFORMATION process{};
    Require(CreateProcessW(host.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           installation.directory.c_str(), &startup, &process),
            "The session preview could not start.");
    Handle child(process.hProcess), thread(process.hThread);
    Require(SamePath(ProcessPath(child.Get()), host), "The session preview did not start in the fixed Windows host.");
    return {};
  } catch (const std::exception& error) {
    return std::string("Session preview unavailable: ") + error.what();
  }
#else
  return "This package has no Profiles session coordinator.";
#endif
}
} // namespace mod_updates::windows

namespace
{
bool ManualInstallOnly()
{
  if (!wine_compat::Detected())
    return false;
  MessageBoxW(nullptr,
              L"STFC Profiles is disabled under Wine. Start the game normally and install mod updates manually.",
              L"STFC Community Mod", MB_OK | MB_ICONINFORMATION);
  return true;
}
} // namespace

extern "C" __declspec(dllexport) void CALLBACK STFCModRecoveryV1W(HWND, HINSTANCE, LPWSTR command, int)
{
  // No installation selector, arbitrary arguments, launch context, or network URL is accepted.
  if ((command && *command) || ManualInstallOnly())
    return;
  try {
#if STFC_PROFILES_HOST
    mod_updates::windows::RunMaintenanceWindow();
#else
    mod_updates::windows::RunRecoveryWindow();
#endif
  } catch (const std::exception& error) {
    const auto text =
        mod_updates::windows::Wide(std::string("Recovery could not start: ") + error.what()
                                   + "\n\nOpen the official mod downloads? The local cache and game files were kept.");
    if (MessageBoxW(nullptr, text.c_str(), L"Recover STFC Mod", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
      mod_updates::windows::OpenRecoveryDownloads();
  } catch (...) {
    MessageBoxW(nullptr, L"Recovery could not start. Reinstall the mod from its official GitHub downloads.",
                L"Recover STFC Mod", MB_OK | MB_ICONWARNING);
  }
}

#if STFC_PROFILES_HOST
extern "C" __declspec(dllexport) void CALLBACK STFCModShortcutsV1W(HWND, HINSTANCE, LPWSTR command, int)
{
  if (command && *command)
    return;
  if (wine_compat::Detected())
    ExitProcess(1);
  try {
    const auto result = mod_updates::windows::CreateRecoveryEntry(true);
    OutputDebugStringA(result.details.c_str());
    ExitProcess(!result.shortcut.empty() && !result.profiles_shortcut.empty() ? 0 : 1);
  } catch (const std::exception& error) {
    OutputDebugStringA(error.what());
    ExitProcess(1);
  } catch (...) {
    ExitProcess(1);
  }
}

extern "C" __declspec(dllexport) void CALLBACK STFCModProfilesV1W(HWND, HINSTANCE, LPWSTR command, int)
{
  if ((command && *command) || ManualInstallOnly())
    return;
  try {
    mod_updates::windows::RunProfilesWindow();
  } catch (const std::exception& error) {
    MessageBoxW(nullptr, mod_updates::windows::Wide(error.what()).c_str(), L"STFC Profiles", MB_OK | MB_ICONWARNING);
  } catch (...) {
    MessageBoxW(nullptr, L"Profiles could not start. Reinstall the complete mod package.", L"STFC Profiles",
                MB_OK | MB_ICONWARNING);
  }
}
#endif

// The interactive entry accepts no command line. The continuation entry has a
// separate exact-parent/private-pipe protocol and cannot select a game path.
#if STFC_PROFILES_HOST
extern "C" __declspec(dllexport) void CALLBACK STFCModRestartV1W(HWND, HINSTANCE, LPWSTR command, int)
{
  if ((command && *command) || ManualInstallOnly())
    return;
  try {
    mod_updates::windows::RunRestartWindow();
  } catch (const std::exception& error) {
    MessageBoxW(nullptr, mod_updates::windows::Wide(error.what()).c_str(), L"STFC sessions", MB_OK | MB_ICONWARNING);
  } catch (...) {
    MessageBoxW(nullptr, L"The session preview could not start. Your games were kept running.", L"STFC sessions",
                MB_OK | MB_ICONWARNING);
  }
}

extern "C" __declspec(dllexport) void CALLBACK STFCModRestartHostV1W(HWND, HINSTANCE, LPWSTR command, int)
{
  if (wine_compat::Detected())
    return;
  try {
    if (!command)
      return;
    const auto request = mod_updates::windows::ParseHostRequest(command);
    mod_updates::windows::RunRestartContinuation(request);
  } catch (const std::exception& error) {
    OutputDebugStringA(error.what());
  } catch (...) {
    OutputDebugStringA("The session restart continuation stopped.");
  }
}
#endif

extern "C" __declspec(dllexport) void CALLBACK STFCModUpdateHostV1W(HWND, HINSTANCE, LPWSTR command, int)
{
  if (wine_compat::Detected())
    return;
  if (command && std::wstring_view(command) == L"--science-probe") {
    try {
      // Exact, read-only callback-load probe. It cannot target another process or installation.
      if (mod_updates::windows::SamePath(mod_updates::windows::ProcessPath(GetCurrentProcess()),
                                         mod_updates::windows::SystemHost())) {
        HMODULE module = nullptr;
        mod_updates::windows::Require(
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&mod_updates::windows::UpdateModuleAnchor), &module),
            "Could not identify the science probe's loaded worker.");
        mod_updates::windows::VerifyWorkerIdentity(mod_updates::windows::ModulePath(module));
        ExitProcess(mod_updates::windows::kScienceProbeExitCode);
      }
    } catch (...) {
    }
    return;
  }
  // Rundll32 callbacks must pump their host window while a worker waits for the game.
  // Invalid entry syntax exits without touching the installation or staging directory.
  mod_updates::windows::HostRequest request;
  try {
    if (!command)
      return;
    request = mod_updates::windows::ParseHostRequest(command);
  } catch (...) {
    return;
  }
  HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!done)
    return;
  try {
    std::thread worker([request, done] {
      try {
        mod_updates::windows::RunHost(request);
      } catch (const std::exception& error) {
        // No argv, account tokens or arbitrary commands are logged. Errors remain local to the updater UI.
        const auto message = mod_updates::windows::Wide(error.what());
        MessageBoxW(nullptr, message.c_str(), L"Community Mod update paused", MB_OK | MB_ICONERROR);
      } catch (...) {
        MessageBoxW(nullptr, L"The update was stopped. The staged files and recovery backups were retained.",
                    L"Community Mod update paused", MB_OK | MB_ICONERROR);
      }
      SetEvent(done);
    });
    for (;;) {
      const auto result = MsgWaitForMultipleObjects(1, &done, FALSE, INFINITE, QS_ALLINPUT);
      if (result == WAIT_OBJECT_0)
        break;
      if (result == WAIT_FAILED)
        break;
      MSG message{};
      while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
      }
    }
    worker.join();
  } catch (...) {
  }
  CloseHandle(done);
}
#endif

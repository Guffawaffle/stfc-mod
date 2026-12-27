#if defined(_WIN32)
#include "config_save.h"
#include "sync/account_store.h"
#include <Windows.h>
#include <dpapi.h>
#include <memory>
#include <wincrypt.h>

namespace sync_settings
{
namespace
{
  void RequireStore(bool ok)
  {
    if (!ok)
      throw std::runtime_error("Protected storage unavailable");
  }
  std::string Protect(const std::string& input, bool writing)
  {
    DATA_BLOB source{static_cast<DWORD>(input.size()), reinterpret_cast<BYTE*>(const_cast<char*>(input.data()))}, out{};
    RequireStore(
        writing
            ? CryptProtectData(&source, L"STFC Mod Sync", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
            : CryptUnprotectData(&source, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out));
    std::unique_ptr<void, decltype(&LocalFree)> holder(out.pbData, LocalFree);
    return {reinterpret_cast<char*>(out.pbData), out.cbData};
  }
  Routes ReadStore(const Scope& scope, const std::string& text)
  {
    RequireStore(!text.empty() && text.size() <= 512 * 1024);
    auto        value = toml::parse(text)["protected"].value<std::string>().value();
    DWORD       size  = static_cast<DWORD>(value.size());
    std::string raw(size, '\0');
    RequireStore(CryptStringToBinaryA(value.data(), size, CRYPT_STRING_BASE64, reinterpret_cast<BYTE*>(raw.data()),
                                      &size, nullptr, nullptr));
    raw.resize(size);
    return Decode(scope, Protect(raw, false));
  }
} // namespace
Routes Load(const Scope& scope)
{
  if (!std::filesystem::exists(scope.path))
    return {};
  RequireStore(std::filesystem::file_size(scope.path) <= 512 * 1024);
  return ReadStore(scope, ReadConfigText(scope.path));
}
void Save(const Scope& scope, const Routes& expected, const Routes& desired)
{
  auto gate = scope.path;
  gate += L".lock";
  auto handle = CreateFileW(gate.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  RequireStore(handle != INVALID_HANDLE_VALUE);
  std::unique_ptr<void, decltype(&CloseHandle)> lock(handle, CloseHandle);
  RequireStore(Load(scope) == expected);
  const auto      sealed = Protect(Encode(scope, desired), true);
  const auto*     data   = reinterpret_cast<const BYTE*>(sealed.data());
  const auto      n      = static_cast<DWORD>(sealed.size());
  constexpr DWORD flags  = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
  DWORD           size   = 0;
  RequireStore(CryptBinaryToStringA(data, n, flags, nullptr, &size));
  std::string encoded(size, '\0');
  RequireStore(CryptBinaryToStringA(data, n, flags, encoded.data(), &size));
  RequireStore(ReplaceConfigText(scope.path, std::string("protected = '") + encoded.c_str() + "'\n"));
}
std::string Paste()
{
  if (!OpenClipboard(nullptr))
    return {};
  struct ClipboardCloser {
    ~ClipboardCloser()
    { CloseClipboard(); }
  } close;
  auto data = GetClipboardData(CF_UNICODETEXT);
  if (!data)
    return {};
  const auto size = GlobalSize(data) / sizeof(wchar_t);
  auto*      raw  = static_cast<const wchar_t*>(GlobalLock(data));
  if (!raw)
    return {};
  struct Unlocker {
    HANDLE data;
    ~Unlocker()
    { GlobalUnlock(data); }
  } unlock{data};
  std::string result;
  for (size_t i = 0; i < size && i <= 4096; ++i) {
    if (!raw[i])
      return result;
    if (raw[i] > 127)
      return {};
    result.push_back(static_cast<char>(raw[i]));
  }
  return {};
}
} // namespace sync_settings
#endif

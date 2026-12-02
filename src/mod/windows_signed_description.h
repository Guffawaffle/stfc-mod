#pragma once
#if _WIN32
#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <wincrypt.h>
#include <wintrust.h>

// Bounded metadata decoding only. Trust-sensitive callers must authenticate the
// signer before using its description as a package identity.
namespace build_identity::windows
{
inline std::string ProgramDescription(const CRYPT_ATTR_BLOB& value, DWORD encoding)
{
  DWORD size = 0;
  if (!value.pbData || !value.cbData
      || !CryptDecodeObjectEx(encoding, SPC_SP_OPUS_INFO_OBJID, value.pbData, value.cbData, 0, nullptr, nullptr, &size)
      || size < sizeof(SPC_SP_OPUS_INFO) || size > 1024 * 1024)
    return {};
  std::vector<BYTE> decoded(size);
  if (!CryptDecodeObjectEx(encoding, SPC_SP_OPUS_INFO_OBJID, value.pbData, value.cbData, 0, nullptr, decoded.data(),
                           &size)
      || size < sizeof(SPC_SP_OPUS_INFO) || size > decoded.size())
    return {};
  const auto* info = reinterpret_cast<const SPC_SP_OPUS_INFO*>(decoded.data());
  if (!info->pwszProgramName)
    return {};
  // With copying decode flags, pointed-to strings occupy the returned buffer.
  // Keep a malformed/nonterminated description from becoming an unbounded read.
  const auto begin = reinterpret_cast<uintptr_t>(decoded.data());
  const auto name  = reinterpret_cast<uintptr_t>(info->pwszProgramName);
  if (name < begin || name >= begin + size || name % alignof(wchar_t))
    return {};
  const auto available = (begin + size - name) / sizeof(wchar_t);
  int        length    = 0;
  while (length <= 180 && static_cast<std::size_t>(length) < available && info->pwszProgramName[length])
    ++length;
  if (!length || length > 180 || static_cast<std::size_t>(length) == available)
    return {};
  const auto bytes =
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, info->pwszProgramName, length, nullptr, 0, nullptr, nullptr);
  if (!bytes || bytes > 200)
    return {};
  std::string result(static_cast<std::size_t>(bytes), '\0');
  return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, info->pwszProgramName, length, result.data(), bytes,
                             nullptr, nullptr)
                 == bytes
             ? result
             : std::string{};
}

inline std::string SignatureDescription(const CRYPT_ATTRIBUTES& attributes, DWORD encoding)
{
  if (attributes.cAttr > 64 || (attributes.cAttr && !attributes.rgAttr))
    return {};
  bool        found = false;
  std::string result;
  for (DWORD index = 0; index < attributes.cAttr; ++index) {
    const auto& attribute = attributes.rgAttr[index];
    if (!attribute.pszObjId || std::strcmp(attribute.pszObjId, SPC_SP_OPUS_INFO_OBJID) != 0)
      continue;
    if (found || attribute.cValue != 1 || !attribute.rgValue)
      return {};
    found  = true;
    result = ProgramDescription(attribute.rgValue[0], encoding);
  }
  return result;
}
} // namespace build_identity::windows
#endif

#pragma once
#include "features/bulk_copy.h"
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace bulk_copy::transfer
{
namespace fs = std::filesystem;

inline std::optional<std::string> ReadBytes(const fs::path& path, size_t limit)
{
  std::error_code ec;
  if (!fs::is_regular_file(path, ec))
    return {};
  const auto length = fs::file_size(path, ec);
  if (ec || length > limit)
    return {};
  std::ifstream stream(path, std::ios::binary);
  std::string   bytes(length, '\0');
  if (!stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) || stream.peek() != EOF)
    return {};
  return bytes;
}

// Use the ordinary install's stable owner key for exports even when a named profile moves directories.
// Keep the account and active profile bound to the same observation. No extra account read on ordinary launches.
inline Scope ExportScope(Scope local, std::string_view config, std::string_view ordinary, auto user, auto fingerprint)
{
  if (config != ordinary) {
    auto account = user();
    if (account.empty() || fingerprint(config, account) != local.owner)
      return {};
    local.owner = fingerprint(ordinary, account);
  }
  return local;
}

inline std::optional<Snapshot> ReadList(const Scope& scope, const fs::path& path, int64_t now, auto checksum,
                                        std::string_view export_owner = {})
{
  auto bytes = ReadBytes(path, MaxBytes);
  auto list  = bytes ? Decode(scope, *bytes, checksum) : std::nullopt;
  // Only the explicit file picker accepts portable exports alongside this profile's own undo files.
  if (bytes && !list && !export_owner.empty() && export_owner != scope.owner)
    list = Decode(Scope{std::string(export_owner), scope.client, scope.key}, *bytes, checksum);
  if (!list || list->saved > now)
    return {};
  return list;
}

// Never replace the player's files when exporting, even if another instance chose the same folder.
inline bool WriteNew(const fs::path& path, std::string_view bytes)
{
  if (bytes.empty() || bytes.size() > MaxBytes)
    return false;
#if _WIN32
  std::FILE* file{};
  _wfopen_s(&file, path.c_str(), L"wbx");
#else
  auto* file = std::fopen(path.c_str(), "wbx");
#endif
  if (!file)
    return false;
  const bool wrote = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
  return std::fclose(file) == 0 && wrote && ReadBytes(path, MaxBytes) == bytes;
}

// Import changes only the comparison copy. Protect the previous copy before replacing it.
inline bool Stage(const fs::path& path, const Scope& scope, const Snapshot& source, int64_t now, auto checksum,
                  auto replace)
{
  auto bytes = Encode(scope, source, checksum);
  if (source.saved > now || bytes.empty() || bytes.size() > MaxBytes)
    return false;
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (ec)
    return false;
  const bool exists = fs::exists(path, ec);
  if (ec)
    return false;
  auto before = ReadBytes(path, MaxBytes);
  if (exists) {
    if (!before)
      return false;
    if (*before == bytes)
      return true;
    if (!before->empty()) {
      auto folder = path.parent_path().parent_path() / "previous-import" / std::to_string(now);
      fs::create_directories(folder, ec);
      if (ec || !WriteNew(folder / path.filename(), *before))
        return false;
    }
  }
  auto unchanged = [&] {
    std::error_code error;
    return exists ? ReadBytes(path, MaxBytes) == before : !fs::exists(path, error) && !error;
  };
  return replace(path, bytes, unchanged) && ReadList(scope, path, now, checksum) == source;
}
} // namespace bulk_copy::transfer

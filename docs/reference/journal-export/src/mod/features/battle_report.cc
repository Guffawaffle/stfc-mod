// Battle reports: [battlereport] csv_enhancements, which corrects the total damage of a report's attacks and adds the
// mitigated critical damage columns to its CSV export; [battlereport] csv_battle_json, which puts the report's whole
// journal into that CSV; and the folder [battlereport] auto_journal_export saves journals to (sync/battlelogs.cc
// writes them): on Windows, wherever the game last saved a CSV.

#include "config.h"
#include "features/features.h"
#include "file.h"
#include "sync/sync.h"
#include "text.h"
#include "version.h"

#include "game/battle.h"
#include "game/fleet.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>

#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#if _WIN32
#include <Windows.h>
#endif

namespace
{
// --- CSV export ---

// The rows of the exported CSV are tab separated. The summary block comes first; the battle log follows its own
// header row, with the action type in the third column.
constexpr size_t           kCsvTypeColumn    = 2;
constexpr std::string_view kCsvSummaryHeader = "Player Name\t";
constexpr std::string_view kCsvLogHeader     = "Round\t";
constexpr std::string_view kCsvAttack        = "Attack";
// A round title's action type has no translation, so the game writes its key: "battle_action_type_6" once, and
// "battle_action_type_{0}" since the client stopped filling the number in.
constexpr std::string_view kCsvRoundTitle = "battle_action_type_";

struct MitigatedCritical {
  int64_t standard;
  int64_t isolytic;
};

// The attacks of the export in progress, in the order the game writes their rows. Game thread only.
std::deque<MitigatedCritical> csv_attacks;
bool                          csv_capturing = false;

// The row's column `index`, or nullopt when the row has fewer columns.
std::optional<std::string_view> CsvColumn(std::string_view row, size_t index)
{
  for (; index > 0; --index) {
    const auto tab = row.find('\t');
    if (tab == std::string_view::npos)
      return std::nullopt;
    row.remove_prefix(tab + 1);
  }
  return row.substr(0, row.find('\t'));
}

// The game's CSV with the mod version on the summary header, the untranslated round title rows removed, and the
// mitigated critical damage of each attack in two more battle log columns. Other battle log rows get "--" there.
// A `battle_json` goes last, after everything the game wrote: a section of its own, with a "Battle JSON" header row
// and the text on the row below it.
std::string EnhanceBattleCsv(std::string_view csv, std::string_view battle_json)
{
  const std::string_view newline = csv.contains("\r\n") ? "\r\n" : "\n";
  std::string            enhanced;
  enhanced.reserve(csv.size() + csv.size() / 8);

  bool in_log = false;
  while (!csv.empty()) {
    const auto end = csv.find('\n');
    auto       row = csv.substr(0, end);
    csv.remove_prefix(end == std::string_view::npos ? csv.size() : end + 1);
    if (row.ends_with('\r'))
      row.remove_suffix(1);

    std::string added;
    if (!in_log && row.starts_with(kCsvSummaryHeader)) {
      added = " [" VER_FILE_VERSION_STR "]";
    } else if (!in_log && row.starts_with(kCsvLogHeader)) {
      in_log = true;
      added  = "\tMitigated Critical Damage\tMitigated Isolytic Critical Damage";
    } else if (const auto type = in_log ? CsvColumn(row, kCsvTypeColumn) : std::nullopt) {
      if (type->starts_with(kCsvRoundTitle))
        continue;
      if (*type == kCsvAttack && !csv_attacks.empty()) {
        const auto attack = csv_attacks.front();
        csv_attacks.pop_front();
        added = "\t" + std::to_string(attack.standard) + "\t" + std::to_string(attack.isolytic);
      } else {
        added = "\t--\t--";
      }
    }
    enhanced.append(row).append(added).append(newline);
  }
  if (!battle_json.empty()) {
    // Sections are separated by an empty row, which the game usually ends the file with.
    if (!enhanced.ends_with(std::string(newline) + std::string(newline)))
      enhanced.append(newline);
    enhanced.append("Battle JSON").append(newline).append(battle_json).append(newline);
  }
  return enhanced;
}

// The game counts the mitigated isolytic critical damage into an attack's total damage. Taking it out again corrects
// the report on screen and its CSV export alike.
int64_t BattleActionAttackData_get_StandardDamageDealt_Hook(auto original, BattleActionAttackData* _this)
{
  const auto damage = original(_this);
  return Config::Get().battlereport.csv_enhancements ? damage - _this->mitigated_isolytic_critical_damage : damage;
}

// Writes one attack row. `action` is a BattleAction, a value type passed by address like `attack`.
void BattleReportCSVUtility_BattleLogProcessAttackAction_Hook(auto original, il2cpp::Object* _this, void* action,
                                                              BattleActionAttackData* attack)
{
  if (csv_capturing && attack)
    csv_attacks.push_back({attack->mitigated_critical_damage, attack->mitigated_isolytic_critical_damage});
  original(_this, action, attack);
}

// The report's journal as base64 of the document auto_journal_export saves, read from the message the client keeps
// for the report, so it needs no request and covers reports of battles the mod never fetched. Empty when the client
// does not hold the report that way.
std::string BattleJson(BattleTargetData* target)
{
  auto* const battle  = target ? target->battleResultData() : nullptr;
  auto* const report  = battle ? battle->BattleResult() : nullptr;
  auto* const message = report ? report->As<JournalResponse>() : nullptr;
  auto* const bytes   = message ? message->ToByteArray() : nullptr;

  std::string problem = "the client holds no journal for the report";
  if (bytes) {
    const auto text = il2cpp::Items(bytes);
    problem.clear();
    if (const auto document =
            data_sync::JournalExport({reinterpret_cast<const char*>(text.data()), text.size()}, &problem))
      return Base64(document->dump(-1, ' ', false, data_sync::json::error_handler_t::replace));
  }
  static bool reported = false;
  if (!std::exchange(reported, true))
    spdlog::warn("[BattleReportCsv] a report's CSV was exported without its Battle JSON: {}", problem);
  return {};
}

Il2CppString* BattleReportCSVUtility_ExportToCSV_Hook(auto original, il2cpp::Object* _this,
                                                      BattleTargetData* battle_target_data)
{
  const auto& settings = Config::Get().battlereport;
  if (!settings.csv_enhancements)
    return original(_this, battle_target_data);
  const bool with_json = settings.csv_battle_json;

  // Capturing ends however the game's export does, a managed exception included.
  struct Capture {
    Capture()
    {
      csv_attacks.clear();
      csv_capturing = true;
    }
    ~Capture()
    { csv_capturing = false; }
  };
  Il2CppString* csv = nullptr;
  {
    Capture capture;
    csv = original(_this, battle_target_data);
  }
  if (!csv)
    return nullptr;

  // The game's own CSV is still a good answer: nothing the mod adds may fail the export.
  Il2CppString* enhanced = nullptr;
  try {
    const auto battle_json = with_json ? BattleJson(battle_target_data) : std::string();
    enhanced               = il2cpp::NewString(EnhanceBattleCsv(il2cpp::ToUtf8(csv), battle_json));
  } catch (const std::exception& error) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[BattleReportCsv] exported the game's CSV unchanged: {}", error.what());
  }
  csv_attacks.clear();
  return enhanced ? enhanced : csv;
}

bool InstallBattleReportCsv()
{
  il2cpp::HookSet hooks("BattleReportCsv");
  IL2CPP_STAGE(hooks, BattleActionAttackData::Class::Method("get_StandardDamageDealt", 0),
               BattleActionAttackData_get_StandardDamageDealt_Hook);
  IL2CPP_STAGE(hooks, BattleReportCSVUtility::Method("ExportToCSV", 1), BattleReportCSVUtility_ExportToCSV_Hook);
  IL2CPP_STAGE(hooks, BattleReportCSVUtility::Method("BattleLogProcessAttackAction", 2),
               BattleReportCSVUtility_BattleLogProcessAttackAction_Hook);
  return hooks.Commit();
}

// --- Export folder ---

// Read by sync's battle-log thread and, on Windows, written by whichever thread saves a CSV. Leaked so neither sees
// it destroyed at exit.
struct ExportFolder {
  std::mutex            mutex;
  std::filesystem::path path;
};
auto& export_folder = *new ExportFolder;

#if _WIN32
// The game saves a report's CSV through CreateFileW, to the folder the player last picked. Journals follow it there.
// This runs for every file the process opens, on any thread, so it only looks at the name. Only a CSV opened for
// writing counts: reading one, by the game or anything else in the process, says nothing about where reports go.
// Nothing may throw out of here, since the caller is Windows and then the game.
HANDLE Kernel_CreateFileW_Hook(auto original, LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                               DWORD disposition, DWORD flags, HANDLE file_template)
{
  const HANDLE file = original(name, access, share, security, disposition, flags, file_template);
  constexpr DWORD kWriteAccess = GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA;
  if (file == INVALID_HANDLE_VALUE || !name || !(access & kWriteAccess))
    return file;
  const std::wstring_view text = name;
  if (text.size() < 4 || _wcsicmp(text.data() + text.size() - 4, L".csv") != 0)
    return file;

  try {
    auto             folder = std::filesystem::path(text).parent_path();
    std::scoped_lock lock(export_folder.mutex);
    if (folder != export_folder.path) {
      spdlog::info("[BattleExportFolder] battle journals are now saved to {}", File::ToUtf8(folder));
      export_folder.path = std::move(folder);
    }
  } catch (...) {
  }
  return file;
}

bool InstallBattleExportFolder()
{
  // kernel32's CreateFileW only jumps to kernelbase's, which is the one with room for a detour.
  auto* module = GetModuleHandleW(L"kernelbase.dll");
  if (!module)
    module = GetModuleHandleW(L"kernel32.dll");
  il2cpp::HookSet hooks("BattleExportFolder");
  IL2CPP_STAGE_AT(hooks, module ? GetProcAddress(module, "CreateFileW") : nullptr, Kernel_CreateFileW_Hook);
  return hooks.Commit();
}
#endif
} // namespace

std::filesystem::path BattleExportFolder()
{
  std::scoped_lock lock(export_folder.mutex);
  if (!export_folder.path.empty())
    return export_folder.path;

  // Until the game saves a CSV: its own default folder on Windows, a folder beside the mod's settings elsewhere.
#if _WIN32
  std::filesystem::path fallback;
  wchar_t               game[MAX_PATH];
  if (const auto length = GetModuleFileNameW(nullptr, game, MAX_PATH); length > 0 && length < MAX_PATH)
    fallback = std::filesystem::path(game).parent_path() / "prime_Data";
#else
  auto fallback = File::Path("battle_journals");
#endif
  std::error_code error;
  std::filesystem::create_directories(fallback, error);
  // Not remembered when it cannot be created, so a later call tries again.
  if (fallback.empty() || error)
    return {};
  export_folder.path = std::move(fallback);
  return export_folder.path;
}

const Feature kBattleReportCsv{"BattleReportCsv", &Config::Patches::battlereportpatches, InstallBattleReportCsv};
#if _WIN32
const Feature kBattleExportFolder{"BattleExportFolder", &Config::Patches::battlereportpatches,
                                  InstallBattleExportFolder};
#endif

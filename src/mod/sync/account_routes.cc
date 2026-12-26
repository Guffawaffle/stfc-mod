// Game-thread controller. The OS store owns persistence. Only stable game sessions receive saved changes.
#include "background_task.h"
#include "config_save.h"
#include "file.h"
#include "runtime_config.h"
#include "settings/native_controls.h"
#include "sync/account_store.h"
#include "sync/file_destination.h"
#include "sync/local_export.h"
#include "sync/sync.h"

namespace sync_settings
{
namespace
{
  struct Controller {
    Scope                               scope;
    Routes                              saved;
    uint64_t                            generation = 0, revision = 0, job_generation = 0;
    bool                                ready = false, saving = false, failed = false, saving_file = false;
    std::shared_ptr<Config::Sync>       saved_file;
    std::shared_ptr<const Config::Sync> file_before;
    std::future<Routes>                 work;
    std::shared_ptr<const Config::Sync> published;
  };
  Controller& GetController()
  {
    static Controller c;
    return c;
  }
  template <typename Write> bool StartSave(Controller& c, Write write)
  {
    auto token = runtime_config::BeginSyncSave();
    if (!token)
      return false;
    c.work   = mod_tasks::RunBackground([token = std::move(token), write = std::move(write)]() mutable {
      // The future can retain its callable during reload suspension. Release at worker
      // completion (also on exceptions), independently of the next game-thread Follow.
      auto pending = std::move(token);
      return write();
    });
    c.saving = true;
    return true;
  }
  uint64_t Verified()
  {
    const auto& state = data_sync::State();
    auto        g     = state.confirmed_account.load();
    return g && data_sync::OrdinarySessionOpen(g) ? g : 0;
  }
  // Match the game settings reader. On POSIX a symlink followed by ".." can
  // address a different directory if the path is simplified before opening it.
  std::filesystem::path SettingsPath()
  { return std::filesystem::absolute(File::Path(File::Config())); }

  Scope Identity(uint64_t generation)
  {
    auto&       state = data_sync::State();
    std::string owner;
    {
      std::scoped_lock lock(state.mutex);
      if (!generation || generation != Verified())
        return {};
      owner = data_sync::LocalAccount::Owner(state.records);
    }
    if (owner.empty())
      return {};
    const auto file = SettingsPath();
    const auto path = file.u8string();
    // A file stem or a display name alone cannot establish account identity.
    const auto binding = Binding(File::HasAdmittedProfile(), File::HasCustomNames(), File::Profile(),
                                 std::string_view(reinterpret_cast<const char*>(path.data()), path.size()), owner);
    const auto key = data_sync::DestinationFingerprint("sync-config-v1", binding);
    return {file.parent_path() / (".stfc-sync-" + key + ".toml"), key, binding};
  }
  void Publish(Controller& c)
  {
    std::map<std::string, SyncTargetConfig> targets;
    if (c.ready && c.generation && Verified() == c.generation)
      for (const auto& item : c.saved)
        if (item.enabled) {
          auto copy               = item.target;
          copy.account_generation = c.generation;
          targets.emplace("@account/" + c.scope.key + "/" + std::to_string(item.id), std::move(copy));
        }
    Config::PublishAccountTargets(targets);
    c.published = Config::Sync::Get();
  }
} // namespace
bool Follow()
{
  auto&      c          = GetController();
  const auto generation = Verified();
  bool       refresh    = c.generation != generation;
  if (refresh) {
    c.generation = generation;
    c.ready = c.failed = false;
    c.saved.clear();
    c.scope = {};
    ++c.revision;
    c.published.reset();
  }
  if (c.work.valid() && c.work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    try {
      auto loaded = c.work.get();
      if (c.saving_file && !ActivateFileEdit(*c.file_before, std::move(*c.saved_file)))
        throw std::runtime_error("Sync settings changed again");
      if (c.job_generation == generation) {
        c.saved  = std::move(loaded);
        c.ready  = true;
        c.failed = false;
        ++c.revision;
        c.published.reset();
      }
    } catch (...) {
      if (c.job_generation == generation) {
        c.failed = true;
        if (c.saving_file)
          spdlog::warn("[Sync] The settings file could not be updated safely. Reload and try again.");
        else
          spdlog::warn("[Sync] Protected destinations unavailable. Check storage permissions and restart.");
      }
    }
    c.saved_file.reset();
    c.file_before.reset();
    c.saving = c.saving_file = false;
    refresh  = true;
  }
  if (generation && !c.work.valid() && !c.ready && !c.failed) {
    try {
      c.scope = Identity(generation);
      if (!c.scope.key.empty()) {
        c.job_generation = generation;
        c.work           = mod_tasks::RunBackground([scope = c.scope] { return Load(scope); });
      }
    } catch (...) {
      c.failed = true;
    }
  }
  if (c.published != Config::Sync::Get()) {
    if (c.published) {
      ++c.revision;
      refresh         = true;
    }
    Publish(c);
  }
  if (refresh)
    mod_settings::native::RequestPageRefresh();
  return c.ready || c.failed;
}
Status Current()
{
  const auto& c = GetController();
  if (!Verified() || Verified() != c.generation)
    return {"Waiting for account"};
  if (c.work.valid())
    return {c.saving ? "Saving destinations…" : "Loading destinations…"};
  if (!c.ready)
    return {c.failed ? "Storage unavailable · restart" : "Waiting for account"};
  if (!runtime_config::ActiveQuitVote())
    return {"Saving unavailable"};
  if (c.failed)
    return {"Save failed · check settings and retry", true};
  return {DestinationSummary(*Config::Sync::Get(), c.saved), true};
}
std::shared_ptr<Draft> Open()
{
  if (!Current().can_edit)
    return {};
  const auto& c     = GetController();
  auto        draft = std::make_shared<Draft>();
  draft->generation = c.generation;
  draft->revision   = c.revision;
  draft->rows = draft->original = c.saved;
  draft->named_profile          = File::HasAdmittedProfile();
  draft->files                  = FileRows(*Config::Sync::Get());
  return draft;
}
bool IsCurrent(const Draft& draft)
{
  auto& c = GetController();
  return c.ready && c.published == Config::Sync::Get() && !c.work.valid() && draft.generation
         && draft.generation == Verified() && c.generation == draft.generation && draft.revision == c.revision;
}
bool Apply(const Draft& draft)
{
  if (!draft.reviewed || !IsCurrent(draft) || !draft.Changed() || !Invalid(draft.rows).empty()
      || !runtime_config::SavingEnabled())
    return false;
  auto& c = GetController();
  if (c.saved != draft.original)
    return false;
  c.job_generation = c.generation;
  if (draft.file_change) {
    if (draft.original != draft.rows || draft.files != FileRows(*c.published))
      return false;
    auto path           = SettingsPath();
    auto result         = std::make_shared<Config::Sync>();
    auto write = [path, result, snapshot = c.published, change = *draft.file_change, rows = c.saved, g = c.generation] {
      auto original = ReadConfigText(path);
      auto desired  = PrepareFileEdit(original, *snapshot, change, result.get());
      if (Verified() != g || Config::Sync::Get() != snapshot || !ReplaceConfigText(path, desired, original))
        throw std::runtime_error("Sync destination changed");
      return rows;
    };
    if (!StartSave(c, std::move(write)))
      return false;
    c.file_before = c.published;
    c.saved_file  = std::move(result);
    c.saving_file = true;
    return true;
  }
  if (std::ranges::any_of(draft.rows, [&](const Route& row) {
        return row.enabled && MatchesFile(*c.published, row)
               && std::ranges::find(draft.original, row) == draft.original.end();
      }))
    return false;
  return StartSave(c, [scope = c.scope, rows = draft.rows, expected = c.saved, g = c.generation] {
    if (Verified() != g)
      throw std::runtime_error("Session changed");
    Save(scope, expected, rows);
    return rows;
  });
}
} // namespace sync_settings

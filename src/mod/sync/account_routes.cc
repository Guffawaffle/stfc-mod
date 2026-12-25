// Game-thread controller. The OS store owns persistence. Only stable game sessions receive saved changes.
#include "background_task.h"
#include "file.h"
#include "runtime_config.h"
#include "settings/native_controls.h"
#include "sync/account_store.h"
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
    bool                                ready = false, saving = false, failed = false;
    std::future<Routes>                 work;
    std::shared_ptr<const Config::Sync> published;
  };
  Controller& GetController()
  {
    static Controller c;
    return c;
  }
  uint64_t Verified()
  {
    const auto& state = data_sync::State();
    auto        g     = state.confirmed_account.load();
    return g && data_sync::OrdinarySessionOpen(g) ? g : 0;
  }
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
    const auto file = std::filesystem::absolute(File::Path(File::Config())).lexically_normal();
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
        spdlog::warn("[Sync] Protected destinations unavailable. Check storage permissions and restart.");
      }
    }
    c.saving = false;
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
  if (c.published != Config::Sync::Get())
    Publish(c);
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
  if (c.failed)
    return {"Save failed · previous settings active", true};
  return {std::to_string(c.saved.size()) + " for this account", true};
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
  for (auto& [key, target] : Config::Sync::Get()->targets)
    if (!target.account_generation)
      ++draft->legacy;
  return draft;
}
bool IsCurrent(const Draft& draft)
{
  auto& c = GetController();
  return c.ready && !c.work.valid() && draft.generation && draft.generation == Verified()
         && c.generation == draft.generation && draft.revision == c.revision;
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
  c.work   = mod_tasks::RunBackground([scope = c.scope, rows = draft.rows, expected = c.saved, g = c.generation] {
    if (Verified() != g)
      throw std::runtime_error("Session changed");
    Save(scope, expected, rows);
    return rows;
  });
  c.saving = true;
  return true;
}
} // namespace sync_settings

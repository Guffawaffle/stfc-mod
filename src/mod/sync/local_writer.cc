// [local_export] session binding, main-thread observations and coalesced account file writes.
#include "sync/local_export.h"

#include "file.h"
#include "game/account_export.h"

#include <thread>

namespace data_sync
{
namespace
{
  // Keep the last successful observation on transient failures. Never invoke game methods under the state lock.
  void ReadDetails(AccountDetails& details, const std::vector<int64_t>& missing)
  {
    const auto tiers = account_export::CurrentTiers();
    if (tiers.syndicate)
      details.syndicate = tiers.syndicate;
    if (tiers.emerald)
      details.emerald = tiers.emerald;
    if (missing.empty())
      return;
    auto specs = il2cpp::GcHandle::Strong(spec_service::ExistingSpecService());
    if (!specs)
      return;
    for (const auto id : missing)
      if (const auto officer = account_export::SkillOwner(specs.Get<SpecService>(), id))
        details.skill_owners.emplace(id, *officer);
  }

  void Flush(const std::shared_ptr<LocalFeed>& local)
  {
    const auto current = [&] { return CurrentFeed(local); };
    if (!current())
      return;
    auto&                          state = State();
    std::optional<LocalAccount>    account;
    std::map<int64_t, std::string> chests;
    {
      std::scoped_lock lock(state.mutex);
      if (local != state.local || !OrdinarySessionOpen(local->generation))
        return;
      if (local->options.account)
        account = LocalAccount::Capture(state.records, local->details, local->written, local->previous);
      chests.swap(state.pending_chests);
      state.pending_chest_bytes = 0;
    }
    if (local->options.battlelogs) {
      try {
        local->UpdateBattles(chests, current);
      } catch (...) {
        // Reconsider pending observations on the next flush, within the same admission budget.
        if (current()) {
          for (auto& [ref, message] : chests)
            ObserveChest(local->generation, ref, std::move(message));
          spdlog::warn("[Local export] Could not update battle files. Retrying.");
        }
      }
    }
    if (account) {
      const auto observed = ExportTimestamp();
      const auto document = account->Document(observed, ExportTimestamp());
      if (local->Write(local->root / "account.json", document, current)) {
        local->written  = account->versions;
        local->previous = std::move(account->details);
      } else if (current()) {
        throw std::runtime_error("account export failed");
      }
    }
  }

  void RunWriter() noexcept
  {
    auto& state   = State();
    bool  failing = false;
    for (;;) {
      try {
        std::unique_lock lock(state.mutex);
        state.ready.wait(lock, [&] { return state.local != nullptr; });
        auto local = state.local;
        lock.unlock();
        Flush(local);
        failing = false;
      } catch (...) {
        if (!std::exchange(failing, true))
          spdlog::warn("[Local export] Account write failed. Retrying.");
      }
      std::this_thread::sleep_for(std::chrono::seconds(failing ? 10 : 2));
    }
  }
} // namespace

void ObserveChest(uint64_t generation, int64_t ref, std::string bytes)
{
  auto&            state = State();
  std::scoped_lock lock(state.mutex);
  const auto       config  = Config::Sync::Get();
  const auto&      options = config->local;
  if (!OrdinarySessionOpen(generation) || !options.battlelogs || !options.chests || state.pending_chests.size() >= 4096
      || state.pending_chest_bytes + bytes.size() > (8u << 20))
    return;
  const auto size = bytes.size();
  if (state.pending_chests.try_emplace(ref, std::move(bytes)).second)
    state.pending_chest_bytes += size;
}

void FollowLocalExport(const Config::Sync::Local& options)
{
  static Config::Sync::Local applied;
  static Clock::time_point   next;
  const bool                 enabled = options.account || options.battlelogs;
  if (options == applied && (!enabled || Clock::now() < next))
    return;
  next                              = Clock::now() + std::chrono::seconds(2);
  auto&                      state  = State();
  bool                       replay = false;
  std::shared_ptr<LocalFeed> local;
  std::shared_ptr<LocalFeed> prior;
  AccountDetails             details;
  std::vector<int64_t>       missing;
  try {
    {
      std::scoped_lock lock(state.mutex);
      if (applied != options) {
        prior = std::move(state.local);
        if (!options.battlelogs || !options.chests) {
          state.pending_chests.clear();
          state.pending_chest_bytes = 0;
        }
        applied = options;
      }
      const auto generation = state.generation.load();
      if (!enabled || !generation || !OrdinarySessionOpen(generation))
        return;
      // ProcessOwnProfile publishes only an exact match with the game's local user for this generation.
      const auto owner = LocalAccount::Owner(state.records);
      if (owner.empty()) {
        state.local.reset();
        return;
      }
      if (!state.local) {
        const auto base = options.Directory(File::Path(File::Config()).parent_path());
        const auto root = base / DestinationFingerprint(File::Config(), owner);
        state.local     = std::make_shared<LocalFeed>(generation, options, root, prior.get());
        replay          = options.battlelogs;
      }
      local = state.local;
      if (options.account) {
        LocalAccount::RefreshSkills(state.records, local->details, local->skills);
        missing = local->skills.pending;
      }
    }
    if (options.account) {
      ReadDetails(details, missing);
      std::scoped_lock lock(state.mutex);
      if (state.local == local) {
        // Apply just this observation. Keep the last known tier on a transient read failure.
        if (details.syndicate)
          local->details.syndicate = details.syndicate;
        if (details.emerald)
          local->details.emerald = details.emerald;
        local->details.skill_owners.merge(details.skill_owners);
      }
    }
    static const bool started = [] {
      std::thread(RunWriter).detach();
      return true;
    }();
    (void)started;
    state.ready.notify_all();
    if (replay)
      RequeueLastBattles(local->generation);
  } catch (...) {
    spdlog::warn("[Local export] Could not initialize this profile");
  }
}
} // namespace data_sync

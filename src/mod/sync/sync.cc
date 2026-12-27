// [sync]: watches the game's server responses and realtime updates, turns them into records on one processing
// thread (records.cc), and keeps the shared state: records, the game session and the targets. Each target uploads
// on its own thread (upload.cc); battle journals are fetched on another (battlelogs.cc).
//
// TODO: sync has no shutdown. Its threads are detached and run until the process exits, which can interrupt an
// HTTP request mid-flight. The shared state is leaked so they never see it destroyed.

#include "sync/sync.h"
#include "sync/account_store.h"
#include "sync/input_queue.h"
#include "sync/local_export.h"

#include "features/features.h"
#include "file.h"

#include "game/app.h"
#include "game/server.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>

#include <algorithm>
#include <set>
#include <thread>
#include <utility>

namespace data_sync
{
namespace
{
  // --- Processing thread ---

  struct Job {
    Processor process;
    bool      own_profile;
    Input     input;
  };

  // Budget includes the handler's in-flight lease. Rejection never copies the
  // managed payload, and an earlier slow copy retains its FIFO position.
  auto& pending_jobs = *new sync_queue::BoundedQueue<Job>{{kInputQueueCount, kInputQueueBytes, kInputItemBytes}};

  template <typename Factory>
  void Submit(uint64_t generation, size_t bytes, size_t user_units, bool required, Factory&& factory) noexcept
  {
    if (!OrdinarySessionOpen(generation))
      return;
    const auto charge = InputCharge(bytes, user_units, sizeof(Job) + 2);
    if (!charge
        || pending_jobs.TryEmplace(*charge, std::forward<Factory>(factory)) != sync_queue::Admission::accepted) {
      if (required)
        SealOrdinarySession(generation);
    }
  }

  void RunJobs() noexcept
  {
    auto& state = State();
    ContainWorkerExit(state.health, [&] {
      while (auto lease = pending_jobs.WaitPop()) {
        const auto& job = lease->value;
        ProcessOwnedInput(job.process, job.own_profile, job.input);
      }
    });
    state.ready.notify_all();
  }

  // Until the protected store answers, keep only a bounded copy of optional startup responses.
  // The processing worker still owns parsing, and only the selected categories are ever replayed.
  struct InitialInputs {
    struct Entry {
      EntityGroup::Kind kind;
      std::string       bytes;
      Processor         deferred;
      bool              live_bundles;
      bool              consumed = false;
    };
    static constexpr size_t limit      = 16 * 1024 * 1024;
    uint64_t                generation = 0;
    size_t                  size       = 0;
    std::vector<Entry>      held;
    bool                    complete = true;
    bool                    price_gap = false;
    bool                    live_prices = false;
    void                    MissedPrices()
    {
      price_gap = true;
      if (std::exchange(live_prices, false))
        Submit(generation, 0, 0, true, [&] { return Job{InvalidateStorePrices, false, {generation}}; });
    }
    bool                    Add(uint64_t g, EntityGroup::Kind kind, std::string_view data, Processor deferred = nullptr,
                                bool live_bundles = false)
    {
      if (!g || generation != g || !complete)
        return false;
      // Retain a prefix only. A later purchase cannot safely skip a missing price update.
      complete = false;
      if (held.size() >= 128 || data.size() > limit - size)
        return false;
      held.push_back({kind, std::string(data), deferred, live_bundles});
      size += data.size();
      complete = true;
      return true;
    }
  };

  void      ProcessStoreOffersAndBundles(const Input&);
  Processor PlatformProcessor(PlatformEntityGroup::Kind kind, const SyncConfig& options)
  {
    using K = PlatformEntityGroup::Kind;
    if (kind == K::StoreOffers) {
      const bool bundles = options.store_bundles || options.store_orders;
      if (options.store_offers)
        return bundles ? ProcessStoreOffersAndBundles : ProcessStoreOffers;
      if (bundles)
        return ProcessStoreBundles;
    } else if (options.store_orders) {
      if (kind == K::OrderVirtualGood)
        return ProcessStoreOrder;
      if (kind == K::OrdersVirtualGood)
        return ProcessStoreOrders;
    }
    return nullptr;
  }
  Processor Resolve(const InitialInputs::Entry& item, const SyncConfig& options, bool replay_prices,
                    uint64_t generation)
  {
    if (!item.deferred)
      return ProcessorFor(item.kind, generation);
    if (item.live_bundles && !replay_prices)
      return item.deferred == ProcessStoreOffersAndBundles && options.store_offers ? ProcessStoreOffers : nullptr;
    if (item.deferred == ProcessStoreOffersAndBundles)
      return PlatformProcessor(PlatformEntityGroup::Kind::StoreOffers, options);
    if (item.deferred == ProcessStoreBundles)
      return options.store_bundles || options.store_orders ? item.deferred : nullptr;
    return options.store_orders ? item.deferred : nullptr;
  }
  std::mutex    startup_lock;
  InitialInputs startup;
  bool          DeferredKind(EntityGroup::Kind kind)
  {
    using K = EntityGroup::Kind;
    switch (kind) {
      case K::TerritoryStaticData:
      case K::TerritoryAllianceSlots:
      case K::TerritoryAllTakeovers:
      case K::TerritoryTakeover:
      case K::MissionSpecs:
      case K::NodeMissions:
      case K::AllianceDetails:
        return true;
      default:
        return false;
    }
  }
  // A reload can enable a file category before protected storage answers. Queue its
  // older observations before allowing newer live input. Keep unselected categories
  // and price history for the remaining account replay. Caller holds startup_lock.
  void ReplayPending(uint64_t generation, const SyncConfig& options, bool final)
  {
    if (generation != startup.generation || startup.held.empty())
      return;
    const bool complete = startup.complete && !startup.price_gap;
    auto&      batch    = startup.held;
    // Preserve arrival order. A later offer snapshot can replace the price used to decode an earlier purchase.
    std::shared_ptr<Snapshot> prices;
    const bool                delayed_bundles = std::ranges::any_of(batch, [](const auto& item) {
      return !item.live_bundles
             && (item.deferred == ProcessStoreBundles || item.deferred == ProcessStoreOffersAndBundles);
    });
    const bool                delayed_orders = options.store_orders && std::ranges::any_of(batch, [](const auto& item) {
                                  return item.deferred == ProcessStoreOrder || item.deferred == ProcessStoreOrders;
                                               });
    // A prefix can still resolve purchases made before a gap, but cannot supply live prices afterward.
    if ((delayed_orders || (delayed_bundles && (options.store_bundles || options.store_orders)))
        && (!complete || std::ranges::any_of(batch, &InitialInputs::Entry::live_bundles)))
      prices = std::make_shared<Snapshot>();
    for (auto& item : batch)
      if (auto process = Resolve(item, options, prices != nullptr, generation)) {
        const bool bundles    = process == ProcessStoreBundles || process == ProcessStoreOffersAndBundles;
        const bool offers     = process == ProcessStoreOffers || process == ProcessStoreOffersAndBundles;
        const bool historical = bundles || process == ProcessStoreOrder || process == ProcessStoreOrders;
        // An offer group can also contain prices for a future store order.
        if (offers)
          item.deferred = ProcessStoreBundles;
        if (bundles) {
          item.live_bundles = true;
          startup.live_prices |= complete;
        }
        item.consumed = !offers && !bundles;
        if (item.consumed)
          startup.size -= item.bytes.size();
        Submit(generation, item.bytes.size(), 0, true, [&] {
          return Job{process,
                     false,
                     {generation,
                      final || item.consumed ? std::move(item.bytes) : item.bytes,
                      {},
                      0,
                      historical ? prices : nullptr}};
        });
      }
    if (!final)
      std::erase_if(batch, [](const auto& item) { return item.consumed; });
    if (complete && prices && delayed_bundles)
      Submit(generation, 0, 0, true, [&] { return Job{FinishStoreReplay, false, {generation, {}, {}, 0, prices}}; });
  }
  void ReplayInitial(uint64_t generation)
  {
    std::scoped_lock lock(startup_lock);
    if (generation != loading_account.load())
      return;
    ReplayPending(generation, Config::Sync::Get()->OptionsFor(generation), true);
    startup = {};
    loading_account.store(0);
  }

  void HandleEntityGroup(EntityGroup* entity_group) noexcept
  {
    const auto generation = SessionGeneration();
    bool       required   = true;
    if (!OrdinarySessionOpen(generation))
      return;
    try {
      if (!entity_group)
        return;
      const auto observed_type = entity_group->TryType();
      if (!observed_type) {
        SealOrdinarySession(generation);
        return;
      }
      const auto type        = observed_type.value;
      auto       process     = ProcessorFor(type, generation);
      if (process && loading_account.load() == generation && DeferredKind(type)) {
        std::scoped_lock lock(startup_lock);
        ReplayPending(generation, Config::Sync::Get()->OptionsFor(generation), false);
      }
      if (!process && loading_account.load() == generation && DeferredKind(type)) {
        // Disabled inputs are optional. A failed observation cannot seal an unrelated session.
        required         = false;
        const auto group = entity_group->TryGroup();
        if (!group || !group.value)
          return;
        auto observed = group.value->TryPayload();
        if (!observed)
          return;
        const auto       bytes = observed.value.bytes;
        std::scoped_lock lock(startup_lock);
        if (loading_account.load() == generation) {
          startup.Add(generation, type, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
          return;
        }
        process = ProcessorFor(type, generation);
      }
      const bool own_profile = type == EntityGroup::Kind::UserProfiles;
      if (!process && !own_profile)
        return;
      required              = !BestEffort(process) || own_profile;
      Il2CppString* user_id = nullptr;
      int32_t       level   = 0;
      if (type == EntityGroup::Kind::PlanetaryMapResponse || own_profile) {
        const auto manager = UserProfileManager::TryInstance();
        if (!manager) {
          SealOrdinarySession(generation);
          return;
        }
        const auto profile =
            manager.value ? manager.value->TryLocalUserProfile() : il2cpp::CallResult<UserProfile*>{true, nullptr};
        if (!profile) {
          SealOrdinarySession(generation);
          return;
        }
        if (profile.value) {
          const auto id = profile.value->TryUserId();
          if (!id) {
            SealOrdinarySession(generation);
            return;
          }
          user_id = id.value;
          if (own_profile && user_id && user_id->length > 0) {
            const auto observed_level = profile.value->TryLevel();
            if (!observed_level) {
              SealOrdinarySession(generation);
              return;
            }
            level = observed_level.value;
          }
        }
      }
      if (user_id && user_id->length < 0) {
        SealOrdinarySession(generation);
        return;
      }
      const auto user_units = user_id ? static_cast<size_t>(user_id->length) : 0;
      required              = !BestEffort(process) || (own_profile && user_units);
      // A missing local identity deliberately supplies no owner-qualified map.
      if (type == EntityGroup::Kind::PlanetaryMapResponse && !user_units)
        return;
      if (!process && !(own_profile && user_units))
        return;
      const auto group = entity_group->TryGroup();
      if (!group) {
        if (required)
          SealOrdinarySession(generation);
        return;
      }
      if (!group.value)
        return;
      auto payload = group.value->TryPayload();
      if (!payload) {
        if (required)
          SealOrdinarySession(generation);
        return;
      }
      const auto bytes = payload.value.bytes;
      Submit(generation, bytes.size(), user_units, required, [&] {
        return Job{process, own_profile, {generation, {bytes.begin(), bytes.end()}, il2cpp::ToUtf8(user_id), level}};
      });
    } catch (...) {
      if (required)
        SealOrdinarySession(generation);
    }
  }

  // Count and each item are observations, not defaults. Successful null/empty collections retain no-content policy.
  template <typename Group, typename Response, typename Visit> bool VisitEntityGroups(Response* response, Visit&& visit)
  {
    const auto observed = response->TryEntityGroups();
    if (!observed)
      return false;
    if (!observed.value)
      return true;
    auto owner = il2cpp::GcHandle::Strong(observed.value);
    if (!owner)
      return false;
    auto*      list  = owner.template Get<il2cpp::List<Group*>>();
    const auto count = list->template TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return false;
    for (int32_t index = 0; index < count.value; ++index) {
      const auto item = list->template TryCall<"get_Item", Group*(int32_t)>(index);
      if (!item || (item.value && !item.value->template Is<Group>()))
        return false;
      if (item.value) {
        auto group = il2cpp::GcHandle::Strong(item.value);
        if (!group)
          return false;
        visit(group.template Get<Group>());
      }
    }
    return true;
  }

  void ProcessStoreOffersAndBundles(const Input& input)
  {
    ProcessStoreOffers(input);
    if (OrdinarySessionOpen(input.generation))
      ProcessStoreBundles(input);
  }

  void HandlePlatformResponse(PlatformServiceResponse* response, const SyncConfig& options,
                              uint64_t generation) noexcept
  {
    if (!OrdinarySessionOpen(generation))
      return;
    const bool required = options.store_offers || options.store_bundles || options.store_orders;
    auto       missed   = [&](bool active) {
      if (active)
        SealOrdinarySession(generation);
      else if (loading_account.load() == generation) {
        std::scoped_lock lock(startup_lock);
        if (startup.generation == generation)
          startup.MissedPrices();
      }
    };
    try {
      if (!VisitEntityGroups<PlatformEntityGroup>(response, [&](PlatformEntityGroup* entity_group) {
            const auto type = entity_group->TryType();
            if (!type) {
              missed(required);
              return;
            }
            using Kind          = PlatformEntityGroup::Kind;
            auto       process  = PlatformProcessor(type.value, options);
            const bool pending  = loading_account.load() == generation;
            const bool live_bundles =
                pending && type.value == Kind::StoreOffers && (options.store_bundles || options.store_orders);
            Processor  deferred = nullptr;
            if (pending) {
              if (type.value == Kind::StoreOffers) {
                deferred = options.store_offers ? ProcessStoreBundles : ProcessStoreOffersAndBundles;
              } else if (!process) {
                if (type.value == Kind::OrderVirtualGood)
                  deferred = ProcessStoreOrder;
                if (type.value == Kind::OrdersVirtualGood)
                  deferred = ProcessStoreOrders;
              }
            }
            if (!process && !deferred)
              return;
            const auto group = entity_group->TryGroup();
            if (!group) {
              if (process || type.value == Kind::StoreOffers)
                missed(process != nullptr);
              return;
            }
            if (!group.value)
              return;
            auto payload = group.value->TryPayload();
            if (!payload) {
              if (process || type.value == Kind::StoreOffers)
                missed(process != nullptr);
              return;
            }
            const auto bytes = payload.value.bytes;
            if (pending && process) {
              std::scoped_lock lock(startup_lock);
              ReplayPending(generation, options, false);
            }
            if (deferred) {
              try {
                std::scoped_lock lock(startup_lock);
                if (loading_account.load() == generation) {
                  startup.live_prices |= live_bundles;
                  if (type.value == Kind::StoreOffers || !startup.price_gap) {
                    const bool retained =
                        startup.Add(generation, {}, {reinterpret_cast<const char*>(bytes.data()), bytes.size()},
                                    deferred, live_bundles);
                    if (!retained && type.value == Kind::StoreOffers && !live_bundles)
                      startup.MissedPrices();
                  }
                } else
                  process = PlatformProcessor(type.value, Config::Sync::Get()->OptionsFor(generation));
              } catch (...) {
                if (type.value == Kind::StoreOffers && !live_bundles)
                  missed(false);
              }
            }
            if (process)
              Submit(generation, bytes.size(), 0, true,
                     [&] { return Job{process, false, {generation, {bytes.begin(), bytes.end()}}}; });
          }))
        missed(required);
    } catch (...) {
      missed(required);
    }
  }

  // --- Hooks ---

  // The parser and game server classes below are only bound as hook targets, so their receivers stay untyped.

  void* RtcParser_ParseFinalPayload_Hook(auto original, void* _this, CentrifugoInfo centrifugo_info,
                                         RealtimeDataPayload* payload, void* final_payload)
  {
    // DataType arrives as a number in a string; JSON is "0". This runs inside the game's parser, so it only copies
    // the payload out.
    const auto generation = SessionGeneration();
    try {
      if (OrdinarySessionOpen(generation) && payload) {
        const auto type = payload->TryDataType();
        if (!type)
          SealOrdinarySession(generation);
        else if (il2cpp::Equals(type.value, "0")) {
          const auto target = payload->TryTarget();
          if (!target)
            SealOrdinarySession(generation);
          else if (target.value) {
            const auto data = payload->TryData();
            if (!data || (data.value && data.value->length < 0))
              SealOrdinarySession(generation);
            else if (data.value)
              Submit(generation, 0, static_cast<size_t>(data.value->length), true,
                     [&] { return Job{ProcessRealtimeSlot, false, {generation, il2cpp::ToUtf8(data.value)}}; });
          }
        }
      }
    } catch (...) {
      SealOrdinarySession(generation);
    }
    return original(_this, centrifugo_info, payload, final_payload);
  }

  void GameServerModelRegistry_ProcessResultInternal_Hook(auto original, void* _this, void* parsing_context,
                                                          ServiceResponse* service_response, MethodInfo* method)
  {
    // The hooked method is shared generic code; PlatformModelRegistry passes its own response type.
    const auto generation = SessionGeneration();
    try {
      if (OrdinarySessionOpen(generation) && service_response && service_response->Is<ServiceResponse>()) {
        if (!VisitEntityGroups<EntityGroup>(service_response, HandleEntityGroup))
          SealOrdinarySession(generation);
      } else if (OrdinarySessionOpen(generation) && service_response) {
        const auto config = Config::Sync::Get();
        const auto& options = config->OptionsFor(generation);
        if (options.store_offers || options.store_bundles || options.store_orders
            || loading_account.load() == generation)
          if (auto* platform = service_response->As<PlatformServiceResponse>())
            HandlePlatformResponse(platform, options, generation);
      }
    } catch (...) {
      SealOrdinarySession(generation);
    }
    return original(_this, parsing_context, service_response, method);
  }

  void PrimeApp_InitPrimeServer_Hook(auto original, PrimeApp* _this, Il2CppString* game_server_url,
                                     Il2CppString* gateway_server_url, Il2CppString* session_id,
                                     Il2CppString* server_region)
  {
    // A new session drops every record; targets start over from the next responses. The generation changes
    // before original can deliver responses from the new session.
    auto& state = State();
    if (!TrySessionUpdate(state.health, [&] {
          auto url = il2cpp::ToUtf8(game_server_url);
          auto id  = il2cpp::ToUtf8(session_id);
          {
            std::scoped_lock lock(state.mutex);
            state.confirmed_account.store(0);
            state.records.Reset();
            state.local.reset();
            state.pending_chests.clear();
            state.pending_chest_bytes = 0;
            state.session.generation = state.records.Generation();
            state.session.server_url = std::move(url);
            state.session.session_id = std::move(id);
            state.generation         = state.records.Generation();
          }
          {
            std::scoped_lock lock(startup_lock);
            startup = {state.generation.load()};
            loading_account.store(startup.generation);
          }
          ForgetOldBattleRequests(state.generation.load());
        }))
      state.diagnostics_ready.store(false, std::memory_order_release);
    state.ready.notify_all();
    original(_this, game_server_url, gateway_server_url, session_id, server_region);
  }

  void GameServer_Initialise_Hook(auto original, void* _this, Il2CppString* session_id, Il2CppString* game_version,
                                  bool encrypt_requests, Il2CppString* server_region)
  {
    original(_this, session_id, game_version, encrypt_requests, server_region);
    auto& state = State();
    if (!TrySessionUpdate(state.health, [&] {
          auto             version = il2cpp::ToUtf8(game_version);
          std::scoped_lock lock(state.mutex);
          state.session.version = std::move(version);
        })) {
      state.diagnostics_ready.store(false, std::memory_order_release);
      state.ready.notify_all();
    }
  }

  void GameServer_SetInstanceIdHeader_Hook(auto original, void* _this, int32_t instance_id)
  {
    original(_this, instance_id);
    auto& state = State();
    if (!TrySessionUpdate(state.health, [&] {
          std::scoped_lock lock(state.mutex);
          state.session.instance_id = instance_id;
        })) {
      state.diagnostics_ready.store(false, std::memory_order_release);
      state.ready.notify_all();
    }
  }

  bool InstallSync()
  {
    // Complete lazy shared-state allocation before callbacks can call noexcept gates.
    (void)State();
    il2cpp::HookSet hooks("Sync");
    IL2CPP_STAGE(hooks, GameServerModelRegistry::Method("ProcessResultInternal"),
                 GameServerModelRegistry_ProcessResultInternal_Hook);
    IL2CPP_STAGE(hooks, PrimeApp::Class::Method("InitPrimeServer"), PrimeApp_InitPrimeServer_Hook);

    // Only captures the game version for the X-PRIME-VERSION header, which has a fallback (GameSession). Users
    // whose other mods detour the same method turn it off: a native and a managed detour on one prologue corrupt
    // each other and crash at login. Unlike every other [patches] key, game_version is a switch inside this
    // feature's installer, so it means nothing without syncpatches.
    if (Config::Get().patches.game_version)
      IL2CPP_STAGE(hooks, GameServer::Method("Initialise"), GameServer_Initialise_Hook);
    else
      spdlog::debug("[Sync] not capturing the game version ([patches] game_version = false)");

    IL2CPP_STAGE(hooks, GameServer::Method("SetInstanceIdHeader"), GameServer_SetInstanceIdHeader_Hook);

    // Each parser overrides ParseFinalPayload, so these are two distinct native methods.
    IL2CPP_STAGE(hooks, SlotAssignRtcParser::Method("ParseFinalPayload"), RtcParser_ParseFinalPayload_Hook);
    IL2CPP_STAGE(hooks, SlotClearRtcParser::Method("ParseFinalPayload"), RtcParser_ParseFinalPayload_Hook);
    // Without its hooks sync receives nothing, so its workers would only idle.
    if (!hooks.Commit())
      return false;

    try {
      std::thread(RunJobs).detach();
      std::thread(RunBattleLogs).detach();
      FollowSettings();
      State().diagnostics_ready.store(true, std::memory_order_release);
      return true;
    } catch (...) {
      // Installed hooks cannot imply that an unavailable consumer is ready.
      State().health.Stop();
      State().diagnostics_ready.store(false, std::memory_order_release);
      State().ready.notify_all();
      return false;
    }
  }

  // --- Acknowledged battle journals ---

  // The file the acknowledged journals persist in. `io` serializes reading and writing it and is taken before the
  // state mutex, never after. The game thread records removals under the state mutex. Upload threads adopt saved
  // acknowledgements, and a single background writer persists the file even after the last uploader retires.
  //
  // Known limits, all of which only ever cost a replay: two game processes in one folder overwrite each other's
  // record, the file is renamed into place without a flush to disk, and acknowledgements from the last second or two
  // before the game exits are not written.
  struct BattleAckFile : InactiveAcks {
    std::mutex            io;
    bool                  loaded  = false;
    bool                  failing = false;
    bool                  retry   = false;
    bool                  read_only = false;
    AckedByTarget         stored;
    Clock::time_point     saved_at{};
    std::chrono::seconds  wait{1};
  };
  BattleAckFile& AckFile()
  {
    static auto& file = *new BattleAckFile; // Leaked, like the threads that use it.
    return file;
  }

  // Reads the file once. Missing, unreadable or malformed means empty: every journal is replayed, as without the
  // file. A file from a newer version is left alone for the whole session. Never throws. Holds `io`.
  void LoadBattleAcks(BattleAckFile& file)
  {
    if (std::exchange(file.loaded, true))
      return;
    std::string problem;
    bool        newer = false;
    try {
      file.stored = LoadAcked(File::Path(File::BattleAcks()), problem, newer);
    } catch (...) {
      file.stored = {};
      problem     = "the file could not be read";
    }
    file.read_only = newer;
    if (!problem.empty())
      logging::Error("load", "battle acknowledgements", "{}; every battle journal will be sent again", problem);
  }

  // A save that failed is tried again after a wait that doubles up to a minute; the first failure is logged.
  void NoteBattleAckFailure(BattleAckFile& file, const char* problem)
  {
    file.retry = true;
    file.wait  = file.failing ? std::min(file.wait * 2, std::chrono::seconds(60)) : std::chrono::seconds(2);
    if (!std::exchange(file.failing, true))
      logging::Error("save", "battle acknowledgements", "{}; trying again", problem);
  }

} // namespace

// --- Shared state ---

SharedState& State()
{
  static auto& state = *new SharedState;
  return state;
}

bool OrdinarySessionOpen(uint64_t generation) noexcept
{
  const auto& state = State();
  return generation == state.generation.load() && state.health.Allows(generation);
}

void SealOrdinarySession(uint64_t generation) noexcept
{
  auto& state = State();
  if (state.health.Seal(generation))
    state.ready.notify_all();
}

void Publish(Stream stream, RecordSet records, uint64_t generation, Update mode)
{
  auto& state = State();
  {
    std::scoped_lock lock(state.mutex);
    if (!OrdinarySessionOpen(generation))
      return;
    if (stream == Stream::kProfile && state.confirmed_account.load() == generation) {
      // Never transfer the current record store to a different owner, even before the next frame.
      if (records.size() != 1 || records.begin()->first != LocalAccount::Owner(state.records)) {
        state.confirmed_account.store(0);
        state.local.reset();
        SealOrdinarySession(generation);
        return;
      }
    }
    if (!state.records.Apply(stream, std::move(records), mode))
      return;
    if (stream == Stream::kProfile && !LocalAccount::Owner(state.records).empty())
      state.confirmed_account.store(generation);
    if (stream == Stream::kProfile || (state.local && state.local->options.account && LocalAccount::Tracks(stream)))
      state.local_pending.store(true);
  }
  // Wakes the upload threads only when a stream actually changed.
  state.ready.notify_all();
}

std::shared_ptr<const json> LoadRecord(Stream stream, const json& key, uint64_t generation)
{
  auto&            state = State();
  std::scoped_lock lock(state.mutex);
  return OrdinarySessionOpen(generation) ? state.records.Find(stream, key) : nullptr;
}

bool BattleNeeded(uint64_t id, uint64_t generation)
{
  auto&            state = State();
  std::scoped_lock lock(state.mutex);
  if (!OrdinarySessionOpen(generation) || state.records.Contains(Stream::kBattles, id))
    return false;
  // If no target has read its acknowledgement file yet, keep the header and decide again after adoption.
  for (const auto& [name, destination] : state.targets) {
    const auto& delivery = destination->delivery;
    if (!destination->unavailable && AccountCurrent(delivery.Config(), state) && delivery.Config().battlelogs
        && delivery.AckedAdopted() && !delivery.Acked().Contains(id))
      return true;
  }
  return false;
}

void AdoptBattleAcks(const std::string& name, Delivery& delivery)
{
  bool replay = false;
  {
    auto&            file = AckFile();
    std::scoped_lock io(file.io);
    LoadBattleAcks(file);
    std::scoped_lock   lock(State().mutex);
    if (auto parked = file.parked.find(name); parked != file.parked.end()) {
      file.stored.insert_or_assign(name, parked->second);
      file.parked.erase(parked);
      file.retry = true;
    }
    const auto         stored = file.stored.find(name);
    const AckedBattles empty;
    delivery.AdoptAcked(stored != file.stored.end() && !file.removed.contains(name) ? stored->second : empty);
    replay = delivery.TakeBattleReplay();
  }
  if (replay)
    RequeueLastBattles(SessionGeneration());
}

// At most one write a second, however many journals were acknowledged in between: a login acknowledges hundreds.
// Never throws: a failure is retried later.
static void FlushBattleAcks()
{
  auto&            file = AckFile();
  std::unique_lock io(file.io, std::try_to_lock);
  if (!io.owns_lock())
    return;
  const auto now = Clock::now();
  if (now - file.saved_at < file.wait)
    return;
  try {
    LoadBattleAcks(file);
    if (file.read_only)
      return;
    AckedByTarget snapshot;
    bool          dirty = file.retry;
    {
      auto&            state = State();
      std::scoped_lock lock(state.mutex);
      dirty |= !file.removed.empty() || !file.parked.empty();
      for (auto& [name, acks] : file.parked)
        file.stored.insert_or_assign(name, acks);
      file.parked.clear();
      for (const auto& [name, acks] : file.stored)
        if (file.Retain(name) && !state.targets.contains(name))
          snapshot.emplace(name, acks);
      for (const auto& [name, target] : state.targets) {
        auto& delivery = target->delivery;
        dirty |= delivery.TakeAckedDirty();
        const auto before = file.stored.find(name);
        if (!delivery.AckedAdopted() && before != file.stored.end() && !file.removed.contains(name))
          snapshot.emplace(name, before->second);
        else if (!delivery.Acked().Ids().empty())
          snapshot.emplace(name, delivery.Acked());
      }
      // An I/O failure must not re-introduce a retired target on a later adoption.
      for (const auto& name : file.removed)
        file.stored.erase(name);
      file.removed.clear();
    }
    if (!dirty)
      return;
    std::string problem;
    file.saved_at = now;
    if (!SaveAcked(File::Path(File::BattleAcks(), true), snapshot, problem))
      return NoteBattleAckFailure(file, problem.c_str());
    // Removed file targets start fresh. Protected routes can be dormant for another
    // login. Reusing an account route ID still requires a matching recipient fingerprint.
    file.stored  = std::move(snapshot);
    file.retry   = false;
    file.failing = false;
    file.wait    = std::chrono::seconds(1);
  } catch (...) {
    file.saved_at = now;
    NoteBattleAckFailure(file, "the file could not be written");
  }
}

static void StartBattleAckWriter()
{
  static const bool started = [] {
    std::thread([] {
      auto& state = State();
      for (;;) {
        FlushBattleAcks();
        std::unique_lock lock(state.mutex);
        state.ready.wait_for(lock, std::chrono::seconds(1));
      }
    }).detach();
    return true;
  }();
  (void)started;
}

// Starts, reconfigures and retires target threads to match [sync] after a settings reload. Runs every frame, so
// it returns at once while the settings object is unchanged. Game thread only.
void FollowSettings()
{
  // Once-only reporting here keeps logging/allocation off native response callbacks.
  static uint64_t reported      = 0;
  static bool     reported_stop = false;
  auto&           health        = State().health;
  const auto      sealed        = health.SealedThrough();
  try {
    if (sealed > reported) {
      reported = sealed;
      spdlog::error("[Sync] ordinary input was lost in generation {}; publication, uploads and acknowledgements "
                    "for that generation are sealed. A new native login must establish a fresh baseline.",
                    sealed);
    }
    if (health.Stopped() && !reported_stop) {
      reported_stop = true;
      spdlog::error("[Sync] ordinary processing cannot safely continue; restart the game to establish a fresh sync.");
    }
  } catch (...) {
    // Reporting must not escape the feature's frame callback.
  }
  const auto awaiting = loading_account.load();
  if (sync_settings::Follow() && awaiting && awaiting == SessionGeneration())
    ReplayInitial(awaiting);
  static std::shared_ptr<const Config::Sync> applied;
  const auto                                 config = Config::Sync::Get();
  FollowLocalExport(config->local);
  if (applied == config)
    return;
  if (!config->targets.empty() || !config->paused.empty())
    StartBattleAckWriter();
  auto& state   = State();
  bool  requeue = false;
  {
    std::scoped_lock lock(state.mutex);
    AckFile().Follow(*config);
    // Dropping the registry's reference ends the target's thread after its current request (see UploadTarget).
    std::erase_if(state.targets, [&](const auto& entry) {
      if (config->targets.contains(entry.first))
        return false;
      AckFile().Retire(entry.first, entry.second->delivery);
      return true;
    });
    for (const auto& [name, options] : config->targets) {
      if (const auto found = state.targets.find(name); found != state.targets.end()) {
        if (!found->second->unavailable) {
          auto& delivery = found->second->delivery;
          delivery.Configure(options);
          requeue |= delivery.AckedAdopted() && delivery.TakeBattleReplay();
        }
        continue;
      }
      auto target = std::make_shared<Destination>();
      target->delivery.Configure(options);
      std::thread(UploadTarget, std::weak_ptr(target), name).detach();
      state.targets.emplace(name, std::move(target));
    }
  }
  applied = config;
  if (requeue)
    RequeueLastBattles(SessionGeneration());
  state.ready.notify_all();
}

uint64_t SessionGeneration()
{ return State().generation.load(); }

GameSession Session()
{
  auto&            state = State();
  std::scoped_lock lock(state.mutex);
  return state.session;
}
} // namespace data_sync

const Feature kSync{"Sync", &Config::Patches::syncpatches, data_sync::InstallSync, data_sync::FollowSettings};

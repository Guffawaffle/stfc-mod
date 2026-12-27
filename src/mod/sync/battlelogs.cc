// Battle logs: the game only sends battle headers, so each new battle's journal is fetched from the game server
// once for local export and web sync. Only web targets request player and alliance names.

#include "sync/journal.h"
#include "sync/local_export.h"
#include "sync/sync.h"
#include "version.h"

#include <Digit.PrimeServer.Models.pb.h>
#include <cpr/cpr.h>
#include <curl/curl.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#if _WIN32
#include <rpc.h>
#else
#include <uuid/uuid.h>
#endif

namespace data_sync
{
std::string NewUuid()
{
#if _WIN32
  UUID       uuid;
  const auto status = UuidCreate(&uuid);
  if (status != RPC_S_OK && status != RPC_S_UUID_LOCAL_ONLY)
    throw std::runtime_error("UUID creation failed");
  unsigned char* text = nullptr;
  struct FreeText {
    unsigned char*& text;
    ~FreeText()
    {
      if (text)
        RpcStringFreeA(&text);
    }
  } free_text{text};
  if (UuidToStringA(&uuid, &text) != RPC_S_OK || !text)
    throw std::runtime_error("UUID formatting failed");
  return std::string(reinterpret_cast<char*>(text));
#else
  uuid_t uuid;
  uuid_generate_random(uuid);
  char text[37];
  uuid_unparse(uuid, text);
  return text;
#endif
}

namespace
{
  struct Player {
    std::string name;
    int64_t     alliance = -1;
  };

  struct Alliance {
    std::string name;
    std::string tag;
  };

  // Shared with the processing thread. Leaked so the detached battle-log thread never sees them destroyed at exit.
  auto& players   = *new NameCache<std::string, Player>;
  auto& alliances = *new NameCache<int64_t, Alliance>;

  // A journal the game server would not hand over is tried this many times, waiting 1 s and doubling up to a minute:
  // about four minutes in all, enough to ride out a server hiccup without retrying a lost journal all session.
  constexpr int kJournalAttempts   = 10;
  constexpr int kJournalMaxBackoff = 60;

  // A battle to fetch, with the session that reported it: its journal is fetched with that session's credentials
  // or not at all.
  struct Battle {
    uint64_t          id;
    GameSession       session;
    int               attempts = 0;
    Clock::time_point retry_at{};
  };
  // Only the recent journals are kept for targets, so a longer backlog would be fetched for nothing.
  auto& battles = *new BoundedQueue<Battle>{"battle log", kRecentBattles};
  // Guards `pending` and keeps it in step with `battles`. Taken before the state mutex (HasBattle), never after.
  auto& battle_mutex = *new std::mutex;
  // {generation, id} of battles queued or being fetched, so each journal is fetched once. Entries leave when the
  // run loop finishes with a battle or the queue drops it. Delivery to targets is tracked by the record store.
  auto& pending = *new std::set<std::pair<uint64_t, uint64_t>>;
  auto& last_headers = *new HeaderList; // Guarded by battle_mutex.
  // Partial header reports can arrive out of order. Local retention follows ID, independent of web replay order.
  auto& local_headers = *new std::vector<uint64_t>;

  // The game client's UnityWebRequest identity, which the game server expects. Update with each client Unity bump.
  const std::string kUnityVersion = "6000.0.59f2-deadlock-fix-test";
  const std::string kClientCurl   = "libcurl/8.10.1-DEV";

  // A local journal never needs the player or alliance resolver requests.
  bool BattleRequestsAllowed(uint64_t generation, std::string_view path = "/journals/get")
  {
    const auto config = Config::Sync::Get();
    return OrdinarySessionOpen(generation)
           && (config->OptionsFor(generation).battlelogs || (path == "/journals/get" && config->local.battlelogs));
  }

  std::shared_ptr<LocalFeed> LocalDestination(uint64_t id, uint64_t generation)
  {
    const auto  config  = Config::Sync::Get();
    const auto& options = config->local;
    if (!options.battlelogs)
      return {};
    auto&            state = State();
    std::scoped_lock lock(state.mutex);
    const auto&      local = state.local;
    if (!local || local->generation != generation || !OrdinarySessionOpen(generation) || local->options != options
        || local->saved.Contains(id))
      return {};
    return local;
  }

  // Caller holds battle_mutex. Avoid fetching a full login history for a small local window.
  bool Wanted(uint64_t id, uint64_t generation)
  {
    if (BattleNeeded(id, generation))
      return true;
    const auto local = LocalDestination(id, generation);
    if (!local)
      return false;
    const auto limit = static_cast<size_t>(local->options.battle_limit);
    return limit > 0 && (local_headers.size() < limit || id >= local_headers[limit - 1]);
  }

  void MarkSaved(const std::shared_ptr<LocalFeed>& local, uint64_t id)
  {
    std::scoped_lock lock(State().mutex);
    local->saved.Add(id);
  }

  // `base` with its path replaced, through libcurl's URL parser so ports and IDN hosts survive.
  std::string WithPath(const std::string& base, const std::string& path)
  {
    std::string result = base;
    if (auto* handle = curl_url()) {
      char* url = nullptr;
      if (curl_url_set(handle, CURLUPART_URL, base.c_str(), 0) == CURLUE_OK
          && curl_url_set(handle, CURLUPART_PATH, path.c_str(), 0) == CURLUE_OK
          && curl_url_get(handle, CURLUPART_URL, &url, CURLU_PUNYCODE) == CURLUE_OK) {
        result = url;
      }
      curl_free(url);
      curl_url_cleanup(handle);
    }
    return result;
  }

  // The battle-log thread's HTTP session with the game server, set up as the game client sets up its own. It is
  // recreated when a settings reload changes the [sync] proxy or TLS check. Battle-log thread only.
  cpr::Session& GameServerHttp()
  {
    struct Cached {
      std::unique_ptr<cpr::Session> http;
      std::string                   proxy;
      bool                          verify_ssl = true;
    };
    static auto& cached  = *new Cached; // Leaked, like the thread that uses it.
    const auto   config  = Config::Sync::Get();
    const auto&  options = config->options;
    if (cached.http && options.proxy == cached.proxy && options.verify_ssl == cached.verify_ssl)
      return *cached.http;

    cached.proxy      = options.proxy;
    cached.verify_ssl = options.verify_ssl;
    cached.http       = std::make_unique<cpr::Session>();
    auto& http        = *cached.http;
    http.SetConnectTimeout(cpr::ConnectTimeout{3'000});
    http.SetTimeout(cpr::Timeout{10'000});
    http.SetAcceptEncoding(cpr::AcceptEncoding{});
    http.SetHttpVersion(cpr::HttpVersion{cpr::HttpVersionCode::VERSION_1_1});
    logging::Debug("download", "game server", "new session, proxy '{}', verify_ssl {}", options.proxy,
                   options.verify_ssl);
    if (!options.proxy.empty())
      http.SetProxies({{"https", options.proxy}});
    if (!options.verify_ssl)
      http.SetSslOptions(cpr::Ssl(cpr::ssl::VerifyHost{false}, cpr::ssl::VerifyPeer{false}, cpr::ssl::NoRevoke{true}));
    http.SetUserAgent("UnityPlayer/" + kUnityVersion + " (UnityWebRequest/1.0, " + kClientCurl + ")");
    http.SetHeader({
        {"Accept", "application/json"},
        {"Content-Type", "application/json"},
        {"X-PRIME-SYNC", "0"},
        {"X-Unity-Version", kUnityVersion},
        {"X-Powered-By", "stfc community mod/" VER_FILE_VERSION_STR},
    });
    return http;
  }

  // POSTs to the game server as the game client would, for data the client did not request itself. Empty on
  // error, or when `session` has ended before or during the request. Battle-log thread only.
  std::string RequestGameData(const GameSession& session, const std::string& path, const std::string& body)
  {
    // The URL and credentials are the captured session's; the version and instance headers are the latest, since
    // the game reports them after login.
    const auto current = Session();
    if (session.generation != current.generation || !BattleRequestsAllowed(session.generation, path))
      return {};
    auto& http    = GameServerHttp();
    auto& headers = http.GetHeader();
    http.SetUrl(WithPath(session.server_url, path));
    headers.insert_or_assign("X-AUTH-SESSION-ID", session.session_id);
    headers.insert_or_assign("X-PRIME-VERSION", current.version);
    headers.insert_or_assign("X-Instance-ID", fmt::format("{:03}", current.instance_id));
    headers.insert_or_assign("X-TRANSACTION-ID", NewUuid());
    struct ClearBody {
      cpr::Session& session;
      ~ClearBody()
      {
        try {
          session.SetBody(cpr::Body{});
        } catch (...) {
        }
      }
    } clear_body{http};
    http.SetBody(body);
    if (!BattleRequestsAllowed(session.generation, path))
      return {};
    const auto response = http.Post();
    if (!OrdinarySessionOpen(session.generation))
      return {};
    if (response.status_code == 0) {
      logging::Error("download", path, "the request was not sent: {}", response.error.message);
      return {};
    }
    if (response.status_code < 200 || response.status_code >= 300) {
      logging::Error("download", path, "the server answered {}", response.status_line);
      return {};
    }
    const auto type = response.header.find("Content-Type");
    logging::Debug("download", path, "{} ({}) in {:.0f} ms", response.status_line,
                   type == response.header.end() ? "unknown" : type->second, response.elapsed * 1'000);
    return response.text;
  }

  // The players in a battle. Fleet battles list them in deployed_fleets, an object keyed by fleet id (fleet data
  // with ref_ids is an NPC's); cracked stations have no fleet, so a base raid's defender only shows up in the
  // journal's own ids.
  std::unordered_set<std::string> Participants(const json& journal)
  {
    std::unordered_set<std::string> ids;
    for (const char* side : {"target_fleet_data", "initiator_fleet_data"}) {
      // operator[] on a const json is undefined for a missing key, so lookups go through find() and value(). A
      // side can be null (a cracked station).
      const auto fleet = journal.find(side);
      if (fleet == journal.end() || !fleet->is_object() || !fleet->value("ref_ids", json()).is_null())
        continue;
      const auto deployed_fleets = fleet->find("deployed_fleets");
      if (deployed_fleets == fleet->end() || !deployed_fleets->is_structured())
        continue;
      for (const auto& deployed : *deployed_fleets) {
        if (!deployed.is_object())
          continue;
        if (const auto uid = deployed.find("uid"); uid != deployed.end() && uid->is_string())
          if (const auto& text = uid->get_ref<const std::string&>(); !text.empty())
            ids.insert(text);
      }
    }
    // NPC ids contain '_' (mar_61, npc_<id>_1); there is nothing to resolve for them.
    for (const char* key : {"initiator_id", "target_id"})
      if (const auto id = journal.value(key, json()); id.is_string())
        if (const auto& text = id.get_ref<const std::string&>(); !text.empty() && !text.contains('_'))
          ids.insert(text);
    return ids;
  }

  // Fetches profiles the cache does not have. A malformed profile is skipped, not the whole reply. The results are
  // returned as well as cached, since a zero TTL expires them at once.
  std::unordered_map<std::string, Player> FetchPlayers(const GameSession& session, const std::vector<std::string>& ids)
  {
    std::unordered_map<std::string, Player> fetched;
    if (ids.empty())
      return fetched;
    logging::Trace("download", "battle log", "fetching {} player profiles", ids.size());
    const auto reply =
        json::parse(RequestGameData(session, "/user_profile/profiles", json{{"user_ids", ids}}.dump()), nullptr, false);
    const auto profiles = reply.is_object() ? reply.value("user_profiles", json::object()) : json::object();
    for (const auto& [id, profile] : profiles.items()) {
      try {
        Player player{.name     = profile.at("name").get<std::string>(),
                      .alliance = profile.at("alliance_id").get<int64_t>()};
        if (!sync_resolver::BoundedField(id) || !sync_resolver::BoundedField(player.name))
          continue;
        players.Store(id, player, session.generation);
        fetched.emplace(id, std::move(player));
      } catch (const json::exception& e) {
        logging::Error("process", "player profile", "skipping {}: {}", id, e.what());
      }
    }
    return fetched;
  }

  std::unordered_map<int64_t, Alliance> FetchAlliances(const GameSession& session, const std::vector<int64_t>& ids)
  {
    std::unordered_map<int64_t, Alliance> fetched;
    if (ids.empty())
      return fetched;
    logging::Trace("download", "battle log", "fetching {} alliance profiles", ids.size());
    const json request{{"user_current_rank", 0}, {"alliance_id", 0}, {"alliance_ids", ids}};
    const auto reply =
        json::parse(RequestGameData(session, "/alliance/get_alliances_public_info", request.dump()), nullptr, false);
    const auto infos = reply.is_object() ? reply.value("alliances_info", json::object()) : json::object();
    for (const auto& [key, info] : infos.items()) {
      try {
        const auto id = info.at("id").get<int64_t>();
        Alliance   alliance{.name = info.at("name").get<std::string>(), .tag = info.at("tag").get<std::string>()};
        if (!sync_resolver::BoundedField(alliance.name) || !sync_resolver::BoundedField(alliance.tag))
          continue;
        alliances.Store(id, alliance, session.generation);
        fetched.emplace(id, std::move(alliance));
      } catch (const json::exception& e) {
        logging::Error("process", "alliance profile", "skipping one: {}", e.what());
      }
    }
    return fetched;
  }

  // {player id: {name, alliance_name, alliance_tag}} for everyone in the battle, fetching what the caches lack.
  // A player whose alliance could not be resolved keeps alliance_id instead of a name and tag. Players without an
  // alliance (id 0 or below) are not looked up.
  json ResolveNames(const GameSession& session, const json& journal)
  {
    std::unordered_map<std::string, Player> known;
    std::vector<std::string>                missing_players;
    for (const auto& id : Participants(journal)) {
      if (auto player = players.Find(id, session.generation))
        known.emplace(id, std::move(*player));
      else
        missing_players.push_back(id);
    }
    known.merge(FetchPlayers(session, missing_players));

    std::unordered_map<int64_t, Alliance> known_alliances;
    std::unordered_set<int64_t>           missing_alliances;
    for (const auto& player : known | std::views::values) {
      if (player.alliance <= 0 || known_alliances.contains(player.alliance))
        continue;
      if (auto alliance = alliances.Find(player.alliance, session.generation))
        known_alliances.emplace(player.alliance, std::move(*alliance));
      else
        missing_alliances.insert(player.alliance);
    }
    known_alliances.merge(FetchAlliances(session, {missing_alliances.begin(), missing_alliances.end()}));

    auto names = json::object();
    for (const auto& [id, player] : known) {
      json entry{{"name", player.name}, {"alliance_name", nullptr}, {"alliance_tag", nullptr}};
      if (const auto alliance = known_alliances.find(player.alliance); alliance != known_alliances.end()) {
        entry["alliance_name"] = alliance->second.name;
        entry["alliance_tag"]  = alliance->second.tag;
      } else {
        entry["alliance_id"] = player.alliance;
      }
      names[id] = std::move(entry);
    }
    return names;
  }

  // Fetch once for both destinations. Distinguish failed writes from retryable downloads.
  bool FetchBattle(const Battle& battle, std::shared_ptr<LocalFeed>& failed_writer)
  {
    const auto& session = battle.session;
    // Disk checks run only on this worker. HTTP acknowledgements and local files have independent cursors.
    auto local = LocalDestination(battle.id, session.generation);
    if (local) {
      try {
        if (!local->NeedsBattle(battle.id, [&] { return CurrentFeed(local); })) {
          MarkSaved(local, battle.id);
          local.reset();
        }
      } catch (...) {
        spdlog::warn("[Local export] Could not check the battle folder.");
        failed_writer = std::move(local);
      }
    }
    const bool remote = BattleNeeded(battle.id, session.generation);
    if (!local && !remote)
      return !failed_writer;
    const auto local_error = std::move(failed_writer);
    logging::Trace("download", "battle log", "fetching the journal of battle {}", battle.id);
    const auto text = RequestGameData(session, "/journals/get", json{{"journal_id", battle.id}}.dump());
    if (text.empty())
      return false;
    auto reply = json::parse(text, nullptr, false);
    std::optional<std::string> message;
    json                       journal;
    if (reply.is_discarded()) {
      std::string error;
      message = JournalMessage(text, &error);
      if (!message) {
        logging::Error("process", "battle log", "battle {} has no valid journal: {}", battle.id, error);
        return false;
      }
    } else if (reply.is_object() && reply.contains("journal") && reply["journal"].is_object()) {
      journal = std::move(reply["journal"]);
    } else {
      logging::Error("process", "battle log", "the journal of battle {} does not parse", battle.id);
      return false;
    }

    // The file and web projections share one response. A local reader needs the unmodified battleLog strings.
    bool saved = !local_error;
    failed_writer = local_error;
    if (local && CurrentFeed(local)) {
      saved = false;
      try {
        const std::string_view bytes = message ? std::string_view(*message) : std::string_view{};
        if (auto document = JournalDocument(battle.id, bytes, journal)) {
          failed_writer = local;
          saved      = local->SaveBattle(battle.id, *document, [&] { return CurrentFeed(local); });
          if (saved) {
            failed_writer.reset();
            MarkSaved(local, battle.id);
          }
        }
      } catch (...) {
        // Keep delivery to web targets independent of conversion and disk failures.
      }
      if (!saved && battle.attempts == 0 && CurrentFeed(local))
        spdlog::warn("[Local export] Could not save battle {}", battle.id);
    }
    if (remote || BattleNeeded(battle.id, session.generation)) {
      if (message) {
        std::string error;
        auto        converted = JournalFromMessage(*message, &error);
        if (!converted || static_cast<uint64_t>(converted->at("id").get<int64_t>()) != battle.id) {
          logging::Error("process", "battle log", "invalid or mismatched protobuf journal for {}: {}", battle.id,
                         error);
          failed_writer.reset(); // Retry the HTTP target independently.
          return false;
        }
        journal = std::move(*converted);
      }
      auto names = ResolveNames(session, journal);
      Publish(Stream::kBattles, {{battle.id, {{"names", std::move(names)}, {"journal", std::move(journal)}}}},
              session.generation);
    }
    return saved;
  }
  // Process one queue item; a requeued job retains ownership of its pending key.
  void ProcessBattle(Battle battle)
  {
    const auto generation = battle.session.generation;
    // A retry went to the back of the queue. Only jobs arriving after it wait for its backoff.
    if (battle.retry_at > Clock::now() && BattleRequestsAllowed(generation)) {
      auto&            state = State();
      std::unique_lock lock(state.mutex);
      state.ready.wait_until(lock, battle.retry_at, [&] { return !BattleRequestsAllowed(generation); });
    }
    {
      // Hold the same lock as header replay so a new destination cannot skip a key we are about to drop.
      std::scoped_lock lock(battle_mutex);
      if (!BattleRequestsAllowed(generation) || !Wanted(battle.id, generation)) {
        pending.erase({generation, battle.id});
        return;
      }
    }
    bool fetched = false;
    std::shared_ptr<LocalFeed> failed_writer;
    try {
      fetched = FetchBattle(battle, failed_writer);
    } catch (const std::exception& e) {
      logging::Error("process", "battle log", "battle {} failed: {}", battle.id, e.what());
    }
    if (!fetched && ++battle.attempts >= kJournalAttempts)
      logging::Error("download", "battle log", "giving up on battle {} after {} attempts", battle.id, kJournalAttempts);

    std::scoped_lock lock(battle_mutex);
    // Retrying a completed download cannot repair a filesystem error. A future header can try again.
    if (!fetched && !failed_writer && battle.attempts < kJournalAttempts && BattleRequestsAllowed(generation)
        && Wanted(battle.id, generation)) {
      battle.retry_at = Clock::now() + std::chrono::seconds(std::min(1 << (battle.attempts - 1), kJournalMaxBackoff));
      if (auto dropped = battles.Push(battle))
        pending.erase({dropped->session.generation, dropped->id});
      return;
    }
    pending.erase({generation, battle.id});
    // A new destination may have been enabled after the fetch started, while the pending key blocked replay.
    if ((fetched || (failed_writer && !CurrentFeed(failed_writer))) && Wanted(battle.id, generation)
        && pending.emplace(generation, battle.id).second) {
      if (auto dropped = battles.Push({battle.id, battle.session}))
        pending.erase({dropped->session.generation, dropped->id});
    }
  }
} // namespace

void RunBattleLogs() noexcept
{
  auto& state = State();
  ContainWorkerExit(state.health, [&] {
    for (;;)
      ProcessBattle(battles.Pop());
  });
  state.ready.notify_all();
  try {
    spdlog::error("[Sync] battle journal worker stopped; restart the game to establish a fresh sync.");
  } catch (...) {
  }
}

void ForgetOldBattleRequests(uint64_t generation)
{
  std::scoped_lock lock(battle_mutex);
  std::erase_if(pending, [&](const auto& entry) { return entry.first != generation; });
  if (last_headers.generation != generation) {
    last_headers = {generation, {}};
    local_headers.clear();
  }
}

// Caller holds battle_mutex. Replays enqueue known IDs without making old headers newer than the game reports.
static void EnqueueBattleHeaders(const std::vector<uint64_t>& ids, const GameSession& session)
{
  const auto generation = session.generation;
  // Older sessions' entries can never match again; the run loop drops their battles without fetching.
  std::erase_if(pending, [&](const auto& entry) { return entry.first != generation; });
  for (auto id : ids | std::views::reverse) {
    if (!Wanted(id, generation) || !pending.emplace(generation, id).second)
      continue;
    if (auto dropped = battles.Push({id, session}))
      pending.erase({dropped->session.generation, dropped->id});
  }
}

void QueueNewBattles(const std::vector<uint64_t>& ids, uint64_t generation)
{
  const auto session = Session();
  if (session.generation != generation)
    return;
  std::scoped_lock lock(battle_mutex);
  if (!OrdinarySessionOpen(generation))
    return;
  if (last_headers.generation != generation)
    local_headers.clear();
  MergeHeaderList(last_headers, generation, ids);
  local_headers.insert(local_headers.end(), ids.begin(), ids.end());
  std::ranges::sort(local_headers, std::greater{});
  local_headers.erase(std::unique(local_headers.begin(), local_headers.end()), local_headers.end());
  if (local_headers.size() > kRecentBattles)
    local_headers.resize(kRecentBattles);
  EnqueueBattleHeaders(ids, session);
}

void RequeueLastBattles(uint64_t generation)
{
  const auto session = Session();
  if (session.generation != generation)
    return;
  std::scoped_lock lock(battle_mutex);
  if (last_headers.generation == generation && OrdinarySessionOpen(generation)) {
    EnqueueBattleHeaders(last_headers.ids, session);
    if (Config::Sync::Get()->local.battlelogs && local_headers != last_headers.ids)
      EnqueueBattleHeaders(local_headers, session);
  }
}

void CachePlayerNames(const Input& input)
{
  const auto response = Parse<Digit::PrimeServer::Models::UserProfilesResponse>(input, "player profiles", false);
  if (!response)
    return;
  for (const auto& profile : response->userprofiles())
    if (sync_resolver::BoundedField(profile.userid()) && sync_resolver::BoundedField(profile.name()))
      players.Store(profile.userid(), {profile.name(), profile.allianceid()}, input.generation);
}

void CacheAllianceNames(const Input& input)
{
  const auto response =
      Parse<Digit::PrimeServer::Models::GetAllianceProfilesResponse>(input, "alliance profiles", false);
  if (!response)
    return;
  for (const auto& alliance : response->allianceprofiles())
    if (alliance.id() > 0 && sync_resolver::BoundedField(alliance.name())
        && sync_resolver::BoundedField(alliance.tag()))
      alliances.Store(alliance.id(), {alliance.name(), alliance.tag()}, input.generation);
}
} // namespace data_sync

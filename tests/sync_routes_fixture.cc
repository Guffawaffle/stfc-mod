// Use the production controller and the catalog fixture's private TOML directory.
// Substitute game identity, the protected OS store and the normal-quit admission token.
#include "../src/mod/sync/account_routes.cc"

namespace
{
std::weak_ptr<void> pending;
std::promise<void>  entered, release;
bool                admit = true, fail_save = false;
void                Require(bool ok)
{
  if (!ok)
    throw std::runtime_error("Sync controller fixture failed");
}
} // namespace

namespace File
{
bool HasCustomNames()
{ return false; }
bool HasAdmittedProfile()
{ return false; }
const std::string& Profile()
{
  static const std::string empty;
  return empty;
}
} // namespace File
namespace runtime_config
{
std::shared_ptr<void> BeginSyncSave()
{
  if (!admit || !pending.expired())
    return {};
  auto token = std::make_shared<bool>(true);
  pending    = token;
  return token;
}
} // namespace runtime_config
namespace data_sync
{
SharedState& State()
{
  static SharedState state;
  return state;
}
bool OrdinarySessionOpen(uint64_t g) noexcept
{ return g == State().generation.load(); }
std::string LocalAccount::Owner(const RecordStore&)
{ return std::to_string(State().generation.load()); }
std::string DestinationFingerprint(std::string_view, std::string_view owner)
{ return std::to_string(std::hash<std::string_view>{}(owner)); }
} // namespace data_sync

namespace sync_settings
{
Routes Load(const Scope&)
{ return {}; }
void Save(const Scope&, const Routes&, const Routes&)
{
  if (fail_save)
    throw std::runtime_error("fixture storage failure");
  entered.set_value();
  release.get_future().wait();
}
void AwaitWorker()
{
  using namespace std::chrono_literals;
  auto& job = GetController().work;
  Require(job.valid() && job.wait_for(10s) == std::future_status::ready && pending.expired());
}
void TestLogin()
{
  auto& state             = data_sync::State();
  state.confirmed_account = ++state.generation;
  Require(!Follow() && !Open());
  AwaitWorker();
  Require(Follow() && Current().can_edit);
}
void TestSwitchDuringSave(const Draft& draft)
{
  using namespace std::chrono_literals;
  Require(entered.get_future().wait_for(10s) == std::future_status::ready);
  Require(!pending.expired() && !Open() && !Apply(draft));
  auto& state             = data_sync::State();
  state.confirmed_account = ++state.generation;
  Require(!Follow() && !IsCurrent(draft));
  release.set_value();
  AwaitWorker();
  Require(!Follow());
  AwaitWorker();
  Require(Follow() && Open() && Open()->rows.empty() && !Apply(draft) && Config::Sync::Get()->targets.empty());
  auto retry      = Open();
  retry->rows     = draft.rows;
  retry->reviewed = true;
  fail_save       = true;
  Require(Apply(*retry));
  AwaitWorker();
  Require(Follow() && Open() && Open()->rows.empty() && Config::Sync::Get()->targets.empty());
  fail_save = false;
}
void TestFilePause()
{
  const auto scope = Identity(Verified());
  Require(std::filesystem::equivalent(scope.path.parent_path(),
                                      std::filesystem::absolute(File::Path(File::Config())).parent_path()));
  Require(Follow());
  auto draft = Open();
  Require(draft && draft->files.size() == 1);
  draft->file_change             = FileChange{0, draft->files.front(), false};
  draft->file_change->row.paused = true;
  draft->reviewed                = true;
  admit                          = false;
  Require(!Apply(*draft) && IsCurrent(*draft));
  admit = true;
  Require(Apply(*draft) && !Open());
  AwaitWorker();
  Require(Follow() && Config::Sync::Get()->targets.empty() && Config::Sync::Get()->paused.size() == 1);
  Require(!Apply(*draft));
}
} // namespace sync_settings

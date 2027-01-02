#include "config.h"
#include "features/fleet_notification_settings.h"
#include "features/notifications.h"
#include "frame.h"
#include "runtime_config.h"
#include "settings/audio_alerts.h"
#include "settings/audio_file_picker.h"
#include "settings/native_view_state.h"
#include <atomic>
#include <condition_variable>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

namespace
{
using namespace mod_settings;
bool                      toast_ready = true, incoming_ready = true, fleet_ready = true, delivery_ready = true;
bool                      private_message_ready = true;
bool                      defer_picker = false, throw_picker = false;
std::promise<std::string> deferred_picker;
int                       config_reads = 0, registrations = 0, opens = 0, previews = 0;
const auto                owner_thread = std::this_thread::get_id();
std::atomic_int           loads{0};
std::mutex                load_mutex;
std::condition_variable   load_wake;
bool                      block_load = false, load_entered = false, release_load = false;
std::set<std::string>     registered;
std::map<std::string, config_edit::Value> saved;
ScreenManagerUpdateCallback               tick;
std::string                               nextPath;
AudioCoalescing                           coalescing = AudioCoalescing::Same;
void                                      Check(bool value, const char* message)
{
  if (!value)
    throw std::runtime_error(message);
}
void Drain(const std::function<bool()>& done)
{
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!done() && std::chrono::steady_clock::now() < deadline) {
    tick();
    std::this_thread::yield();
  }
  Check(done(), "asynchronous file completion timed out");
}
} // namespace
Config& Config::Get()
{
  ++config_reads;
  static Config config;
  return config;
}
NotificationAudioCue LoadNotificationAudio(std::string_view path, const std::filesystem::path&)
{
  Check(std::this_thread::get_id() != owner_thread, "decoding ran on the UI owner");
  ++loads;
  {
    std::unique_lock lock(load_mutex);
    if (block_load) {
      load_entered = true;
      load_wake.notify_all();
      Check(load_wake.wait_for(lock, std::chrono::seconds(3), [] { return release_load; }),
            "bounded load release expired");
    }
  }
  if (path == "throw.wav")
    throw std::runtime_error("synthetic decode failure");
  NotificationAudioCue cue;
  cue.source = path;
  if (path == "bad.wav")
    return cue;
  cue.data = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{1});
  return cue;
}
void PlayNotificationSound(const NotificationAudioCue&, std::optional<AudioCoalescing> policy)
{
  Check(std::this_thread::get_id() == owner_thread, "preview owner");
  Check(policy == AudioCoalescing::None, "explicit audition was coalesced with alerts");
  ++previews;
}
AudioCoalescing NotificationAudioCoalescing()
{ return coalescing; }
void SetNotificationAudioCoalescing(AudioCoalescing value)
{ coalescing = value; }
static bool wave_ready = true;
bool        WaveStartAvailable()
{ return wave_ready; }

bool IncomingPlayerAttackAvailable()
{ return incoming_ready; }
bool PrivateMessageAudioAvailable()
{ return private_message_ready; }
#if __APPLE__
// Notification authorization belongs to the native host, outside this audio fixture.
void InitializeDesktopNotifications() {}
#endif
bool ToastAudioAvailable()
{ return toast_ready; }
bool FleetNotificationAudioAvailable(FleetNotificationKind)
{ return fleet_ready; }
void RefreshFleetNotificationAudio() {}
bool FrameDeliveryAvailable() noexcept
{ return delivery_ready; }
bool RegisterFrameCallback(ScreenManagerUpdateCallback callback, const char*) noexcept
{
  ++registrations;
  tick = callback;
  return true;
}
std::future<std::string> OpenAudioFilePicker()
{
  ++opens;
  if (std::exchange(throw_picker, false))
    throw std::runtime_error("synthetic dialog failure");
  if (defer_picker) {
    deferred_picker = {};
    return deferred_picker.get_future();
  }
  std::promise<std::string> promise;
  promise.set_value(nextPath);
  return promise.get_future();
}
namespace mod_settings::native
{
void RequestPageRefresh() {}
} // namespace mod_settings::native
namespace runtime_config
{
bool RegisterSetting(const char* section, const char* key) noexcept
{
  registered.insert(std::string(section) + "." + key);
  return true;
}
void SaveSetting(const char* section, const char* key, config_edit::Value value, std::chrono::milliseconds) noexcept
{
  const auto full = std::string(section) + "." + key;
  Check(registered.contains(full), "unregistered save");
  saved[full] = std::move(value);
}
mod_settings::SaveStatus GetSaveStatus(const char* section, const char* key, const config_edit::Value& value) noexcept
{
  const auto found = saved.find(std::string(section) + "." + key);
  return {found == saved.end()     ? mod_settings::SaveState::None
          : found->second == value ? mod_settings::SaveState::Saved
                                   : mod_settings::SaveState::SessionOnly};
}
} // namespace runtime_config
int main()
{
  PageCatalog catalog("community_mod.settings", "Settings");
  RegisterAudioAlertPages(catalog);
  Check(config_reads == 0 && registrations == 0 && opens == 0, "registration acquired config/native/file services");
  auto pages = catalog.Build();
  Check(registered.size() == 21, "audio keys/defaults not registered");
  Check(saved.empty(), "browsing saved audio");
  const auto dm_page = std::find_if(pages.begin(), pages.end(),
                                    [](const auto& p) { return p.id == "community_mod.audio.alert_private_message"; });
  Check(dm_page != pages.end(), "private message audio page missing");
  ChoiceSetting* dm_choice = nullptr;
  std::map<std::string, BooleanSetting*> dm_options;
  for (auto& item : dm_page->items) {
    if (auto model = std::get_if<ChoiceSetting*>(&item))
      dm_choice = *model;
    if (auto toggle = std::get_if<BooleanSetting*>(&item))
      dm_options.emplace((*toggle)->metadata().key, *toggle);
  }
  auto& desktop = *dm_options.at("notify_private_message");
  auto& sender  = *dm_options.at("private_message_hide_sender");
  auto& message = *dm_options.at("private_message_hide_message");
  Check(desktop.Observe().state.value == false && sender.Observe().state.value == true
            && message.Observe().state.value == true,
        "desktop starts off with private details hidden");
  Check(dm_choice && dm_choice->state().Observe().state.value == static_cast<int>(NotificationSound::kNone),
        "private message audio must default to Off");
  private_message_ready = false;
  Check(!dm_choice->state().Observe().state.known() && !desktop.Observe().state.known()
            && !sender.Observe().state.known() && !message.Observe().state.known(),
        "private message controls require their chat hook");
  private_message_ready = true;
  toast_ready           = false;
  Check(desktop.SetFromUser(true, desktop.Observe()).outcome == Outcome::AppliedVerified
            && std::get<bool>(saved.at("ui.notify_private_message")) && dm_page->summary() == "Desktop"
            && !Config::Get().audio.alert_private_message.enabled(),
        "desktop-only works independently of sound and toast hooks");
  Check(sender.SetFromUser(false, sender.Observe()).outcome == Outcome::AppliedVerified
            && !std::get<bool>(saved.at("ui.private_message_hide_sender")) && message.Observe().state.value == true,
        "revealing the sender leaves the message hidden");
  sender.Reset(sender.Observe());
  Check(message.SetFromUser(false, message.Observe()).outcome == Outcome::AppliedVerified
            && !std::get<bool>(saved.at("ui.private_message_hide_message")) && sender.Observe().state.value == true,
        "revealing the message leaves the sender hidden");
  message.Reset(message.Observe());
  toast_ready = true;
  Check(dm_choice->labels().size() == static_cast<size_t>(NotificationSound::kCount) + 1
            && dm_choice->labels().back() == "Custom...",
        "custom audio must follow every built-in choice");
  for (const auto& [sound, label] : {
           std::pair{NotificationSound::kSoftGlass, "Soft glass"},
           std::pair{NotificationSound::kBrightDing, "Bright ding"},
           std::pair{NotificationSound::kWarmBell, "Warm bell"},
           std::pair{NotificationSound::kTinyDing, "Tiny ding"},
       }) {
    Check(dm_choice->labels().at(static_cast<size_t>(sound)) == label
              && dm_choice->state().SetFromUser(static_cast<int>(sound), dm_choice->state().Observe()).outcome
                     == Outcome::AppliedVerified
              && Config::Get().audio.alert_private_message.sound == sound
              && std::get<std::string>(saved.at("audio.alert_private_message")) == NotificationSoundName(sound),
          "bell/ding choices must select and persist their matching built-in sources");
  }
  Check(Config::Get().ui.notify_private_message && Config::Get().audio.alert_private_message.enabled(),
        "desktop and sound can both be enabled");
  desktop.Reset(desktop.Observe());
  Check(!Config::Get().ui.notify_private_message && Config::Get().audio.alert_private_message.enabled(),
        "turning off desktop alerts leaves sound enabled");
  dm_choice->state().Reset(dm_choice->state().Observe());
  for (auto& page : pages)
    for (auto& item : page.items) {
      if (auto model = std::get_if<ChoiceSetting*>(&item)) {
        auto& state = (*model)->state();
        Check(state.metadata().persisted() && state.default_value().has_value(), "missing audio metadata/default");
        auto before = state.Observe();
        Check(state.SetFromUser((*before.state.value + 1) % 3, before).outcome == Outcome::AppliedVerified,
              "built-in choice rejected");
        Check(state.save_status().state == SaveState::Saved, "choice save status absent");
        Check(state.Reset(state.Observe()).outcome == Outcome::AppliedVerified || *state.Observe().state.value == 1,
              "default reset failed");
      }
    }
  const auto     page   = std::find_if(pages.begin(), pages.end(),
                                       [](const auto& p) { return p.id == "community_mod.audio.alert_victory"; });
  ChoiceSetting* choice = nullptr;
  ActionSetting* custom = nullptr;
  for (auto& item : page->items) {
    if (auto p = std::get_if<ChoiceSetting*>(&item))
      choice = *p;
    if (auto p = std::get_if<ActionSetting*>(&item); p && (*p)->identity.ends_with(".custom"))
      custom = *p;
  }
  Check(previews == 0, "registration, observation or model resets auditioned sounds");
  NativeViewState warning(*choice, static_cast<int>(NotificationSound::kWarning));
  warning.Bind();
  Check(warning.Request(true) == Outcome::AppliedVerified && previews == 1,
        "selecting a different built-in sound did not audition it once");
  warning.Bind();
  Check(warning.Request(true) == Outcome::Unchanged && previews == 1,
        "a same-value refresh replayed the selected sound");
  NativeViewState off(*choice, static_cast<int>(NotificationSound::kNone));
  off.Bind();
  Check(off.Request(true) == Outcome::AppliedVerified && previews == 1, "selecting Off played a sound");
  choice->state().Reset(choice->state().Observe());
  Check(previews == 1, "model reset replayed sound");
  const auto before_custom = previews;
  nextPath = "first.wav";
  custom->invoke(0);
  Drain([] { return Config::Get().audio.alert_victory.source == "first.wav"; });
  Check(previews == before_custom + 1, "completed custom selection did not audition once");
  auto reset = PrepareReset(choice->state());
  Check(reset.current(), "prepared reset unavailable");
  nextPath = "second.wav";
  custom->invoke(0);
  Drain([] { return Config::Get().audio.alert_victory.source == "second.wav"; });
  Check(!reset.current(), "same-index file replacement failed to invalidate stale reset");
  Check(std::get<std::string>(saved.at("audio.alert_victory")) == "second.wav", "completed custom source not saved");
  Check(choice->state().save_status().state == SaveState::Saved, "custom source save status stale");
  choice->state().Reset(choice->state().Observe());
  Check(Config::Get().audio.alert_victory.source == "none", "custom reset failed");
  auto            incoming_page   = std::find_if(pages.begin(), pages.end(), [](const auto& p) {
    return p.id == "community_mod.audio.alert_incoming_player_attack";
  });
  ChoiceSetting*  incoming_choice = nullptr;
  BooleanSetting* incoming_toggle = nullptr;
  for (auto& item : incoming_page->items) {
    if (auto p = std::get_if<ChoiceSetting*>(&item))
      incoming_choice = *p;
    if (auto p = std::get_if<BooleanSetting*>(&item))
      incoming_toggle = *p;
  }
  toast_ready = false;
  Check(incoming_ready && incoming_choice && incoming_toggle && !incoming_choice->state().Observe().state.known()
            && !incoming_toggle->Observe().state.known(),
        "incoming controls lost their actual Toasts owner gate");
  toast_ready                     = true;
  const auto before_preview_loads = loads.load();
  choice->state().SetFromUser(int(NotificationSound::kCount), choice->state().Observe());
  ActionSetting* preview = nullptr;
  for (auto& item : page->items)
    if (auto p = std::get_if<ActionSetting*>(&item); p && (*p)->identity.ends_with(".preview"))
      preview = *p;
  Check(preview && preview->Read(0).actionable(), "prepared cue preview unavailable");
  const auto before_manual_preview = previews;
  preview->invoke(0);
  Check(previews == before_manual_preview + 1 && loads.load() == before_preview_loads,
        "preview did not replay the prepared clip or decoded/reopened a file");
  choice->state().Reset(choice->state().Observe());
  const auto before_cancel = saved;
  const auto before_canceled_previews = previews;
  defer_picker             = true;
  custom->invoke(0);
  const auto once = opens;
  custom->invoke(0);
  Check(opens == once && !custom->Read(0).actionable(), "pending admission was not bounded");
  deferred_picker.set_value("");
  Drain([&] { return custom->Read(0).actionable(); });
  Check(saved == before_cancel && Config::Get().audio.alert_victory.source == "none",
        "cancel changed the cue or saved a preference");
  custom->invoke(0);
  Config::Get().audio.alert_victory = NotificationAudioCue(NotificationSound::kSuccess);
  choice->state().Observe();
  Config::Get().audio.alert_victory = NotificationAudioCue(NotificationSound::kNone);
  choice->state().Observe();
  deferred_picker.set_value("stale.wav");
  Drain([&] { return custom->Read(0).actionable(); });
  Check(Config::Get().audio.alert_victory.source == "none" && saved == before_cancel,
        "observed ABA generation admitted stale publication");
  custom->invoke(0);
  const auto reset_default = choice->state().Reset(choice->state().Observe());
  Check(reset_default.outcome == Outcome::Unchanged, "unchanged default reset fixture not prepared");
  const auto after_unchanged_reset = saved;
  deferred_picker.set_value("discard-after-reset.wav");
  Drain([&] { return custom->Read(0).actionable(); });
  Check(Config::Get().audio.alert_victory.source == "none" && saved == after_unchanged_reset,
        "unchanged reset did not revoke pending publication");
  {
    std::lock_guard lock(load_mutex);
    block_load   = true;
    load_entered = release_load = false;
  }
  custom->invoke(0);
  deferred_picker.set_value("slow.wav");
  tick();
  {
    std::unique_lock lock(load_mutex);
    Check(load_wake.wait_for(lock, std::chrono::seconds(2), [] { return load_entered; }), "load never entered");
  }
  const auto before_pending_selection = previews;
  NativeViewState alarm(*choice, static_cast<int>(NotificationSound::kAlarm));
  alarm.Bind();
  Check(alarm.Request(true) == Outcome::AppliedVerified && previews == before_pending_selection + 1,
        "a newly selected built-in did not audition while obsolete custom decoding drained");
  choice->state().Reset(choice->state().Observe());
  const auto after_load_reset = saved;
  {
    std::lock_guard lock(load_mutex);
    release_load = true;
    block_load   = false;
  }
  load_wake.notify_all();
  Drain([&] { return custom->Read(0).actionable(); });
  Check(Config::Get().audio.alert_victory.source == "none" && saved == after_load_reset,
        "in-flight decoding overwrote reset");
  defer_picker = false;
  for (const auto path : {"bad.wav", "throw.wav"}) {
    nextPath       = path;
    const auto old = saved;
    custom->invoke(0);
    Drain([&] { return custom->Read(0).actionable(); });
    Check(Config::Get().audio.alert_victory.source == "none" && saved == old, "failed decode changed active cue");
  }
  throw_picker = true;
  custom->invoke(0);
  Check(custom->Read(0).actionable() && Config::Get().audio.alert_victory.source == "none",
        "dialog failure stranded the action");
  delivery_ready               = false;
  const auto no_delivery_opens = opens;
  custom->invoke(0);
  Check(opens == no_delivery_opens && !custom->Read(0).actionable(), "unavailable host admitted a file dialog");
  delivery_ready = true;
  Check(registrations == 1, "each file choice re-registered the shared frame callback");
  Check(previews == before_canceled_previews + 1,
        "a canceled, stale or failed custom selection auditioned sound beyond the explicit built-in selection");
  const auto wave_page = std::find_if(pages.begin(), pages.end(), [](const auto& page) {
    return page.id == "community_mod.audio.alert_wave_defense_start";
  });
  Check(wave_page != pages.end(), "Wave Defense alert page missing");
  ChoiceSetting*  wave_sound   = nullptr;
  BooleanSetting* wave_desktop = nullptr;
  for (auto& item : wave_page->items) {
    if (auto p = std::get_if<ChoiceSetting*>(&item))
      wave_sound = *p;
    if (auto p = std::get_if<BooleanSetting*>(&item))
      wave_desktop = *p;
  }
  Check(wave_sound && wave_desktop && wave_sound->state().Observe().state.value == int(NotificationSound::kNone)
            && wave_desktop->Observe().state.value == false,
        "Wave Defense alerts must start off");
  wave_ready = false;
  Check(!wave_sound->state().Observe().state.known() && !wave_desktop->Observe().state.known(),
        "Wave Defense controls gated on an unavailable start hook");
  wave_ready = true;
  Check(wave_desktop->SetFromUser(true, wave_desktop->Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().ui.notify_wave_defense_start && !Config::Get().audio.alert_wave_defense_start.enabled(),
        "desktop-only Wave Defense alert");
  auto& sound = wave_sound->state();
  Check(sound.SetFromUser(int(NotificationSound::kSoftGlass), sound.Observe()).outcome == Outcome::AppliedVerified
            && Config::Get().audio.alert_wave_defense_start.sound == NotificationSound::kSoftGlass
            && Config::Get().ui.notify_wave_defense_start,
        "combined Wave Defense alerts");
  Check(wave_desktop->SetFromUser(false, wave_desktop->Observe()).outcome == Outcome::AppliedVerified
            && !Config::Get().ui.notify_wave_defense_start && Config::Get().audio.alert_wave_defense_start.enabled(),
        "sound-only Wave Defense alert");
  std::cout << "Audio settings passed: built-ins, defaults, save status, asynchronous files and stale reset guards\n";
}

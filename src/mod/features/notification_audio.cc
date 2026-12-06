// Notification cues: their tone patterns, the WAV data generated from them, and Windows playback.

#include "features/notification_audio.h"
#include "features/notification_audio_platform.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <numbers>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#if _WIN32
#include <Windows.h>
#include <mmsystem.h>
#endif

namespace
{
struct ToneSegment {
  double frequency_hz;
  int    duration_ms;
};
// Original cues retain their tone patterns. Single-strike dings follow them in NotificationSound.
constexpr std::array<ToneSegment, 5> kPatterns[] = {
    {},
    {{{740, 70}, {0, 22}, {880, 85}, {0, 18}}},
    {{{659, 80}, {0, 24}, {880, 110}}},
    {{{587, 70}, {0, 18}, {740, 70}, {0, 18}, {988, 120}}},
    {{{622, 90}, {0, 36}, {466, 110}, {0, 28}, {466, 90}}},
    {{{880, 90}, {0, 42}, {880, 90}, {0, 42}, {698, 160}}},
    {{{523, 65}, {0, 18}, {659, 70}, {0, 18}, {1046, 125}}},
    {{{523, 90}, {0, 26}, {659, 110}}},
    {{{1046, 95}}},
    {{{440, 70}, {0, 18}, {554, 70}, {0, 18}, {740, 140}}},
};
static_assert(std::size(kPatterns) == std::to_underlying(NotificationSound::kSoftGlass));

struct DingPartial {
  double frequency_hz, amplitude, decay_seconds;
};
struct DingPattern {
  int                        duration_ms;
  std::array<DingPartial, 3> partials;
  double                     attack_seconds, release_seconds;
  bool                       exponential_attack;
};
// All partials strike together. These match the four auditioned clips; no recordings or extra files are needed.
constexpr DingPattern kDings[] = {
    {460, {{{1174.659, 1, .140}, {3242.060, .16, .073}, {4792.608, .035, .042}}}, .0014, .025, true},
    {290, {{{1567.982, 1, .082}, {3135.964, .12, .050}, {4703.946, .025, .028}}}, .0014, .025, true},
    {540, {{{1046.502, 1, .16}, {1046.502 * 2.756, .20, .095}, {1046.502 * 4.10, .055, .055}}}, .003, .045, false},
    {260, {{{987.767, 1, .070}, {987.767 * 2, .115, .043}, {987.767 * 3.02, .030, .025}}}, .003, .032, false},
};
static_assert(std::size(kPatterns) + std::size(kDings) == std::to_underlying(NotificationSound::kCount));

constexpr int    kSampleRate = 44100;
constexpr double kTwoPi      = 2 * std::numbers::pi;
// Peak level, about -12 dBFS.
constexpr double kAmplitude = 0.26;

int SegmentSamples(const ToneSegment& segment)
{ return static_cast<int>((static_cast<int64_t>(segment.duration_ms) * kSampleRate) / 1000); }

// RIFF stores integers little-endian.
void AppendU16(std::vector<uint8_t>& buffer, uint16_t value)
{ buffer.insert(buffer.end(), {static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8)}); }

void AppendU32(std::vector<uint8_t>& buffer, uint32_t value)
{
  AppendU16(buffer, static_cast<uint16_t>(value));
  AppendU16(buffer, static_cast<uint16_t>(value >> 16));
}

void AppendAscii(std::vector<uint8_t>& buffer, std::string_view value)
{ buffer.insert(buffer.end(), value.begin(), value.end()); }

// A canonical 44-byte RIFF header (one PCM fmt chunk, then data), with capacity for the samples.
std::vector<uint8_t> WavHeader(uint32_t sample_count)
{
  constexpr uint16_t channels        = 1;
  constexpr uint16_t bits_per_sample = 16;
  const uint32_t     data_bytes      = sample_count * channels * (bits_per_sample / 8);

  std::vector<uint8_t> buffer;
  buffer.reserve(44 + data_bytes);
  AppendAscii(buffer, "RIFF");
  AppendU32(buffer, 36 + data_bytes); // everything after this field
  AppendAscii(buffer, "WAVE");
  AppendAscii(buffer, "fmt ");
  AppendU32(buffer, 16); // fmt chunk size
  AppendU16(buffer, 1);  // PCM
  AppendU16(buffer, channels);
  AppendU32(buffer, kSampleRate);
  AppendU32(buffer, kSampleRate * channels * (bits_per_sample / 8)); // bytes per second
  AppendU16(buffer, channels * (bits_per_sample / 8));               // bytes per frame
  AppendU16(buffer, bits_per_sample);
  AppendAscii(buffer, "data");
  AppendU32(buffer, data_bytes);
  return buffer;
}

std::vector<uint8_t> BuildWav(std::span<const ToneSegment> pattern)
{
  uint32_t sample_count = 0;
  for (const auto& segment : pattern)
    sample_count += static_cast<uint32_t>(SegmentSamples(segment));
  auto buffer = WavHeader(sample_count);

  // A frequency of 0 is a rest. Each tone fades in over 80 samples and out over 120 (2-3 ms), which removes the
  // click a hard edge would make.
  double phase = 0.0;
  for (const auto& segment : pattern) {
    const auto segment_samples = SegmentSamples(segment);
    const bool rest            = segment.frequency_hz <= 0.0;
    const auto step            = rest ? 0.0 : kTwoPi * segment.frequency_hz / kSampleRate;
    for (int index = 0; index < segment_samples; ++index) {
      const auto fade_in  = std::min(1.0, index / 80.0);
      const auto fade_out = std::min(1.0, (segment_samples - index) / 120.0);
      const auto sample   = rest ? 0.0 : std::sin(phase) * kAmplitude * fade_in * fade_out;
      AppendU16(buffer, static_cast<uint16_t>(static_cast<int16_t>(sample * 32767.0)));
      phase += step;
      if (phase > kTwoPi)
        phase -= kTwoPi;
    }
  }
  return buffer;
}

std::vector<uint8_t> BuildDingWav(const DingPattern& pattern)
{
  const auto          count = static_cast<uint32_t>((int64_t{pattern.duration_ms} * kSampleRate) / 1000);
  std::vector<double> samples(count);
  double              peak = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const double t            = static_cast<double>(i) / kSampleRate;
    const auto   attack_phase = std::sin(std::min(1.0, t / pattern.attack_seconds) * std::numbers::pi / 2);
    const auto   attack =
        pattern.exponential_attack ? 1 - std::exp(-t / pattern.attack_seconds) : attack_phase * attack_phase;
    const auto tail    = std::min(1.0, (count - 1 - i) / (pattern.release_seconds * kSampleRate));
    const auto release = std::sin(tail * std::numbers::pi / 2);
    double     sample  = 0;
    for (const auto& partial : pattern.partials)
      sample += partial.amplitude * std::exp(-t / partial.decay_seconds) * std::sin(kTwoPi * partial.frequency_hz * t);
    samples[i] = sample * attack * release * release;
    peak       = std::max(peak, std::abs(samples[i]));
  }
  const auto gain   = kAmplitude / peak;
  auto       buffer = WavHeader(count);
  for (const auto sample : samples)
    AppendU16(buffer, static_cast<uint16_t>(static_cast<int16_t>(std::lround(sample * gain * 32767.0))));
  return buffer;
}
} // namespace

std::span<const uint8_t> NotificationSoundBytes(NotificationSound sound)
{
  const size_t index = std::to_underlying(sound);
  if (index == 0 || index >= std::to_underlying(NotificationSound::kCount))
    return {};
  static std::array<std::once_flag, std::to_underlying(NotificationSound::kCount)>       ready;
  static std::array<std::vector<uint8_t>, std::to_underlying(NotificationSound::kCount)> buffers;
  // Only the cues in use are generated.
  std::call_once(ready[index], [index] {
    buffers[index] =
        index < std::size(kPatterns) ? BuildWav(kPatterns[index]) : BuildDingWav(kDings[index - std::size(kPatterns)]);
  });
  return buffers[index];
}

namespace
{
std::atomic<AudioCoalescing> audio_coalescing{AudioCoalescing::Same};
}

AudioCoalescing NotificationAudioCoalescing()
{ return audio_coalescing.load(std::memory_order_relaxed); }

void SetNotificationAudioCoalescing(AudioCoalescing mode)
{ audio_coalescing.store(mode, std::memory_order_relaxed); }

void PlayNotificationSound(NotificationSound sound)
{ PlayNotificationSound(NotificationAudioCue(sound)); }

void PlayNotificationSound(const NotificationAudioCue& cue, std::optional<AudioCoalescing> coalescing)
{
  // The native asynchronous player can borrow these bytes beyond this call and a settings reload.
  static std::mutex                                  playback_mutex;
  static std::shared_ptr<const std::vector<uint8_t>> current_clip;
  static NotificationSound                           current_sound = NotificationSound::kNone;
  static AudioCoalescingWindow                       window;
  std::scoped_lock                                   lock(playback_mutex);
  const auto                                         mode = coalescing.value_or(NotificationAudioCoalescing());
  const auto                                         now  = AudioCoalescingWindow::Clock::now();
  if (window.Suppress(mode, false, now))
    return;
  if (cue.data && !cue.data->empty()) {
    if (window.Suppress(mode, current_clip == cue.data, now))
      return;
    const auto result = PlayNotificationAudioBytes(cue.data->data(), cue.data->size());
    if (result == AudioPlaybackResult::Started) {
      current_clip  = cue.data;
      current_sound = NotificationSound::kNone;
      window.Started(AudioCoalescingWindow::Clock::now(), cue.duration_seconds);
    } else if (result == AudioPlaybackResult::Stopped) {
      window.Stopped();
    }
    return;
  }
  const auto buffer = NotificationSoundBytes(cue.sound);
  if (buffer.empty() || window.Suppress(mode, !current_clip && current_sound == cue.sound, now))
    return;
  const auto result = PlayNotificationAudioBytes(buffer.data(), buffer.size());
  if (result == AudioPlaybackResult::Started) {
    current_clip.reset();
    current_sound = cue.sound;
    window.Started(AudioCoalescingWindow::Clock::now(), static_cast<double>(buffer.size() - 44) / (kSampleRate * 2));
  } else {
    if (result == AudioPlaybackResult::Stopped)
      window.Stopped();
    spdlog::warn("[NotifyAudio] could not play the {} cue", NotificationSoundName(cue.sound));
  }
}

#if _WIN32 && !defined(NOTIFICATION_AUDIO_TEST)
AudioPlaybackResult PlayNotificationAudioBytes(const uint8_t* data, size_t)
{
  return PlaySoundW(reinterpret_cast<LPCWSTR>(data), nullptr, SND_ASYNC | SND_MEMORY | SND_NODEFAULT)
             ? AudioPlaybackResult::Started
             : AudioPlaybackResult::Stopped;
}
#elif !defined(_WIN32) && !defined(__APPLE__) && !defined(NOTIFICATION_AUDIO_TEST)
AudioPlaybackResult PlayNotificationAudioBytes(const uint8_t*, size_t)
{ return AudioPlaybackResult::Unchanged; }

std::vector<uint8_t> PrepareNotificationAudioBytes(std::span<const uint8_t>, double& duration_seconds)
{
  duration_seconds = 0;
  return {};
}
#endif

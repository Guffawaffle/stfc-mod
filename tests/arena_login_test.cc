// Standalone C++23 test. Only src/mod is needed on the include path.
#include "arena_login_policy.h"

#include <cstdlib>
#include <iostream>

namespace
{
using namespace arena_login;
using namespace std::chrono_literals;
constexpr std::uint64_t id = 1ULL << 32;
constexpr Time          start{100s};
constexpr Failure       duplicate{0, 1, 1, -1, 429, true, true};
int                     checks = 0;

void Check(bool condition, const char* message)
{
  ++checks;
  if (!condition) {
    std::cerr << "Arena login check failed: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

Guard Returning()
{
  Guard g;
  g.Begin(id, start, true);
  return g;
}

Guard Pending(bool enabled = true)
{
  auto g    = Returning();
  g.enabled = enabled;
  Check(g.Open(id, start, duplicate, true), "matching HelpRetry dialog should arm");
  return g;
}

void Routes()
{
  for (auto* url : {"/sync", "https://home.example/sync", "https://Home-2.example/sync"})
    Check(IsSync(url), "exact sync path");
  for (auto* url : {"",
                    "sync",
                    "/Sync",
                    "/sync/",
                    "/sync?x",
                    "/sync#frag",
                    "/sync/extra",
                    "/path/sync",
                    "//sync",
                    " /sync",
                    "/sync ",
                    "http://host/sync",
                    "https:///sync",
                    "https://host",
                    "https://host//sync",
                    "https://host/../sync",
                    "https://host/api/sync",
                    "https://host/sync/",
                    "https://host/sync?token",
                    "https://host/sync#fragment",
                    "https://user@host/sync",
                    "https://host?redirect=/sync",
                    "https://host#fragment/sync",
                    "https://host\\other/sync",
                    "https://host:443/sync",
                    "https://[::1]/sync",
                    "https://home .example/sync",
                    "https://home\texample/sync",
                    "https://host/%73ync",
                    "https://host/other?path=/sync",
                    "https://.example/sync",
                    "https://a..b/sync",
                    "https://a./sync",
                    "https://a.-b/sync",
                    "https://a-.b/sync"})
    Check(!IsSync(url), "ambiguous path or invalid host");
  Check(!IsSync(std::string_view{"/sync\0more", 10}), "embedded NUL must not truncate input");
}

void Signatures()
{
  Check(!Failure{}.Qualifies(), "unknown signature");
  Check(duplicate.Qualifies(), "expected duplicate signature");
  auto reject = [](auto member, auto value) {
    auto f    = duplicate;
    f.*member = value;
    auto g    = Returning();
    Check(!f.Qualifies() && !g.Open(id, start, f, true), "rejected field must prevent arming");
    Check(!g.Open(id, start, duplicate, true), "a mismatch consumes the return");
  };
  reject(&Failure::mode, 1); // Retry-only layout
  reject(&Failure::mode, -1);
  reject(&Failure::state, 7); // TrafficThrottlingError
  reject(&Failure::state, 0);
  reject(&Failure::type, 0);
  reject(&Failure::http, 429);
  reject(&Failure::http, 503);
  reject(&Failure::http, 0);
  reject(&Failure::code, 428);
  reject(&Failure::sync, false);
  reject(&Failure::duplicate, false);
}

void Reloads()
{
  Guard g;
  Check(!g.enabled, "automatic Retry defaults off");
  Check(!g.Open(0, start, duplicate, true), "ordinary startup");
  g.Begin(id, start, false);
  Check(!g.Open(id, start, duplicate, true), "F9, outbound or unverified reload");
  g.Begin(id, start, true);
  Check(!g.Open(id, start, duplicate, true), "second teardown cannot upgrade the same reload");

  Check(!Returning().Open(id, start - 1ms, duplicate, true), "popup predates transfer");
  Check(Returning().Open(id, start + 30s, duplicate, true), "last eligible instant");
  Check(!Returning().Open(id, start + 30s + 1ms, duplicate, true), "stale popup");
  Check(!Returning().Open(0, start, duplicate, true), "full generation must match");
  g = Returning();
  Check(!g.Open(id, start, duplicate, false), "unverified owner or primary callback");
  Check(!g.Open(id, start, duplicate, true), "another dialog cannot reuse the return");
  g = Pending();
  Check(!g.Open(id, start + 1ms, duplicate, true), "repeated popup cancels the attempt");
  Check(g.Tick(id, start + 1ms, true, false) == Decision::Idle, "replacement cannot keep an old countdown");
  g = Pending();
  g.Begin(id + 1, start + 1ms, false);
  Check(g.Tick(id + 1, start + 1ms, true, false) == Decision::Idle, "reload cancels countdown");
  Check(!g.Open(id + 1, start + 1ms, duplicate, true), "return evidence does not carry over");
  g = Pending();
  g.Ready();
  Check(g.Tick(id, start + 1ms, true, false) == Decision::Idle, "login success cancels countdown");
}

void NestedPopup()
{
  auto g = Returning();
  g.EnterPopup();
  g.EnterPopup();
  Check(!g.Open(id, start, duplicate, true), "nested popup cannot take the outer opportunity");
  Check(!g.Open(id, start, duplicate, true), "replaced outer popup cannot arm afterwards");
  g.Begin(id + 1, start, true);
  g.EnterPopup();
  Check(g.Open(id + 1, start, duplicate, true), "a later return gets its own opportunity");
  g.EnterPopup();
  Check(!g.pending, "replacement disarms before the native call");
}

void Countdown()
{
  for (bool enabled : {false, true}) {
    auto g = Pending(enabled);
    for (int i = 1; i <= 4; ++i)
      Check(g.Tick(id, start + i * 1s, true, false) == Decision::Waiting, "1 second gap is allowed");
    Check(g.Tick(id, start + 4999ms, true, false) == Decision::Waiting, "wait the full five seconds");
    Check(g.Tick(id, start + 5s, true, false) == (enabled ? Decision::Retry : Decision::WouldRetry),
          "only opt-in permits an actual Retry");
    Check(!g.pending && !g.returning, "consume before native dispatch");
    Check(!g.Open(id, start + 5s, duplicate, true), "synchronous reentry cannot rearm");
    Check(g.Tick(id, start + 5s, true, false) == Decision::Idle, "no repeated decision");
    g.Begin(id, start + 6s, true);
    Check(!g.Open(id, start + 6s, duplicate, true), "duplicate reload cannot rearm");
    g.Begin(id + 1, start + 10s, true);
    Check(g.Open(id + 1, start + 15s, duplicate, true), "new independent return gets a fresh attempt");
  }
}

void Cancellation()
{
  auto cancel = [](Guard g, std::uint64_t generation, Time now, bool same, bool busy, const char* reason) {
    Check(g.Tick(generation, now, same, busy) == Decision::Cancel, reason);
    Check(g.Tick(id, now, true, false) == Decision::Idle, "cancelled countdown cannot resume");
    Check(!g.Open(id, now, duplicate, true), "cancelled attempt cannot rearm");
  };
  cancel(Pending(), id + 1, start, true, false, "generation changed");
  cancel(Pending(), id, start - 1ms, true, false, "clock moved backwards");
  cancel(Pending(), id, start + 1001ms, true, false, "missed frames");
  cancel(Pending(), id, start + 5s, true, false, "single jump to deadline");
  cancel(Pending(), id, start, false, false, "dismissed or changed dialog");
  cancel(Pending(), id, start, true, true, "manual interaction");
  auto g = Pending();
  for (int i = 1; i <= 4; ++i)
    Check(g.Tick(id, start + i * 1s, true, false) == Decision::Waiting, "waiting before manual action");
  cancel(g, id, start + 5s, true, true, "input or loss of focus at deadline");
  cancel(g, id, start + 5s, false, false, "dialog change at deadline");
  g.Cancel();
  Check(g.Tick(id, start + 5s, true, false) == Decision::Idle, "explicit cancellation");
}
} // namespace

int main()
{
  Routes();
  Signatures();
  Reloads();
  NestedPopup();
  Countdown();
  Cancellation();
  std::cout << "Arena login policy passed " << checks << " checks\n";
}

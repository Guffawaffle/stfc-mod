#include "release_index.h"

#include <cassert>

int main()
{
  using namespace mod_updates;
  static_assert(EffectiveUpdateSubscription(Channel::Release) == Channel::Release);
  static_assert(EffectiveUpdateSubscription(Channel::Dev) == Channel::Dev);
  static_assert(EffectiveUpdateSubscription(Channel::Pre)
                == (kChannelSelectionEnabled ? Channel::Pre : Channel::Release));
  constexpr auto index   = R"({"schema":1,"channels":{
    "release":"v1.1.9.5-guffa.10",
    "pre":"v1.1.9.5-guffa.8",
    "dev":"v1.1.9.5-guffa.7-dev.12"
  }})";
  const auto     release = IdentifyRelease("1.1.9.5-guffa.9 · Release");
  const auto     pre     = IdentifyRelease("1.1.9.5-guffa.8 · Pre");
  const auto     dev     = IdentifyRelease("1.1.9.5-guffa.7-dev.9 · DEV");
  assert(release && pre && dev);
  assert(CheckIndex(index, *release).tag == "v1.1.9.5-guffa.10");
  assert(CheckIndex(index, *pre).status == CheckStatus::Current);
  assert(CheckIndex(index, *dev).tag == "v1.1.9.5-guffa.7-dev.12");
  assert(IsIgnoredUpdate(CheckIndex(index, *dev), "v1.1.9.5-guffa.7-dev.12"));
  assert(!IsIgnoredUpdate(CheckIndex(index, *dev), "v1.1.9.5-guffa.7-dev.11"));
  assert(!IsIgnoredUpdate(CheckIndex(index, *release), "v1.1.9.5-guffa.7-dev.12"));
  assert(!IsIgnoredUpdate(CheckIndex(index, *pre), ""));
  assert(RestoreCheck("v1.1.9.5-guffa.7-dev.12", *dev).tag == "v1.1.9.5-guffa.7-dev.12");
  assert(RestoreCheck("v1.1.9.5-guffa.7-dev.9", *dev).status == CheckStatus::Current);
  assert(RestoreCheck("v1.1.9.5-guffa.7-dev.8", *dev).status == CheckStatus::Current);
  assert(RestoreCheck("", *dev).status == CheckStatus::Idle);
  assert(RestoreCheck("v1.1.9.5-guffa.10", *dev).status == CheckStatus::Idle);

  const auto newer = IdentifyRelease("1.1.10.0-guffa.1 · Release");
  assert(newer && CheckIndex(index, *newer).status == CheckStatus::Current);
  assert(RestoreCheck(CheckIndex(index, *newer).tag, *release).status == CheckStatus::Available);
  assert(!IdentifyRelease("1.1.9.5-guffa.9"));
  assert(!IdentifyRelease("1.1.9.5 · Pre b123.1"));
  assert(!IdentifyRelease("1.1.9.5 · DEV local"));
  assert(!IdentifyRelease("1.1.9.5-guffa.7-dev.9 · Pre"));

  for (const auto bad : {"v1.1.9.5-guffa.010", "v1.1.9.5-guffa.4294967296", "v1.1.9.5-guffa.0",
                         "v1.1.9.5-guffa.10/other", "v1.1.9.5-guffa.10-dev.1"})
    assert(!ParseReleaseTag(bad, Channel::Release));

  constexpr auto independent_index  = R"({"schema":1,"channels":{
    "release":"v2.2.0", "pre":"v2.2.0-rc.2", "dev":"v2.2.0-dev.10"
  }})";
  const auto     transition_release = IdentifyRelease("1.1.9.5-guffa.12 · Release");
  const auto     transition_pre     = IdentifyRelease("1.1.9.5-guffa.12 · Pre");
  const auto     transition_dev     = IdentifyRelease("1.1.9.5-guffa.12-dev.99 · DEV");
  assert(transition_release && transition_pre && transition_dev);
  for (const auto installed : {*transition_release, *transition_pre, *transition_dev})
    assert(CheckIndex(independent_index, installed).status == CheckStatus::Available);
  assert(RestoreCheck("v2.2.0-rc.2", *transition_pre).status == CheckStatus::Available);
  assert(IsIgnoredUpdate(CheckIndex(independent_index, *transition_pre), "v2.2.0-rc.2"));

  const auto independent_release = IdentifyRelease("2.2.0 · Release");
  const auto independent_pre     = IdentifyRelease("2.2.0-rc.2 · Pre");
  const auto independent_dev     = IdentifyRelease("2.2.0-dev.10 · DEV");
  assert(independent_release && independent_pre && independent_dev);
  for (const auto installed : {*independent_release, *independent_pre, *independent_dev}) {
    assert(CheckIndex(independent_index, installed).status == CheckStatus::Current);
    assert(CheckIndex(index, installed).status == CheckStatus::Current);
  }
  assert(RestoreCheck("v2.2.0-rc.10", *independent_pre).status == CheckStatus::Available);
  assert(RestoreCheck("v2.2.0-rc.1", *independent_pre).status == CheckStatus::Current);
  assert(RestoreCheck("v2.10.0", *independent_release).status == CheckStatus::Available);
  assert(RestoreCheck("v2.1.99", *independent_release).status == CheckStatus::Current);
  assert(RestoreCheck("v2.2.1-dev.1", *independent_dev).status == CheckStatus::Available);
  assert(*ParseReleaseTag("v2.2.0-dev.99", Channel::Dev) < *ParseReleaseTag("v2.2.0-rc.1", Channel::Pre));
  assert(*ParseReleaseTag("v2.2.0-rc.99", Channel::Pre) < *ParseReleaseTag("v2.2.0", Channel::Release));
  assert(*ParseReleaseTag("v2.2.0", Channel::Release) < *ParseReleaseTag("v2.2.1-dev.1", Channel::Dev));
  assert(*ParseReleaseTag("v1.99.99.99-guffa.4294967295", Channel::Release) < independent_release->version);
  assert(*ParseReleaseTag("v1.1.9.5-guffa.10-dev.1", Channel::Dev)
         > *ParseReleaseTag("v1.1.9.5-guffa.9-dev.99", Channel::Dev));
  assert(ParseReleaseTag("v2.4294967295.0", Channel::Release));
  assert(ParseReleaseTag("v2.2.0-rc.4294967295", Channel::Pre));

  assert(PublishedChannel("v2.5.0") == Channel::Release);
  assert(PublishedChannel("v2.6.0-rc.10") == Channel::Pre);
  for (const auto tag : {"v1.1.9.5-guffa.12", "v2.5.0-dev.1", "v2.5.0-ci.123.1", "v2.5.0-rc.0", "v02.5.0", ""})
    assert(!PublishedChannel(tag));

  const auto stable = IdentifyRelease("2.5.0 · Release");
  const auto rc     = IdentifyRelease("2.6.0-rc.2 · Pre");
  const auto final  = IdentifyRelease("2.6.0 · Release");
  assert(stable && rc && final);
  const auto feed = [](std::string_view release_tag, std::string_view pre_tag) {
    return nlohmann::json{{"schema", 1}, {"channels", {{"release", release_tag}, {"pre", pre_tag}}}};
  };
  const auto stale_pre = feed("v2.5.0", "v2.4.0-rc.99");
  // An opted-in player still receives a newer stable release when the RC feed lags behind.
  const auto stale_selection = CheckIndex(stale_pre.dump(), *independent_pre, Channel::Pre);
  assert(stale_selection.status == CheckStatus::Available && stale_selection.tag == "v2.5.0");
  assert(PublishedChannel(stale_selection.tag) == Channel::Release);
  const auto next_pre          = feed("v2.5.0", "v2.6.0-rc.10");
  const auto preview_selection = CheckIndex(next_pre.dump(), *stable, Channel::Pre);
  assert(preview_selection.status == CheckStatus::Available && preview_selection.tag == "v2.6.0-rc.10");
  assert(PublishedChannel(preview_selection.tag) == Channel::Pre);
  assert(CheckIndex(next_pre.dump(), *rc, Channel::Pre).status == CheckStatus::Available);
  assert(CheckIndex(next_pre.dump(), *stable, Channel::Release).status == CheckStatus::Current);
  assert(CheckIndex(next_pre.dump(), *stable, Channel::Release).tag == "v2.5.0");
  // Final releases beat every RC of the same version; either subscription can leave an installed RC.
  const auto rc_final = feed("v2.6.0", "v2.6.0-rc.99");
  for (const auto subscription : {Channel::Release, Channel::Pre}) {
    const auto selected = CheckIndex(rc_final.dump(), *rc, subscription);
    assert(selected.status == CheckStatus::Available && selected.tag == "v2.6.0");
    assert(CheckIndex(rc_final.dump(), *final, subscription).status == CheckStatus::Current);
  }
  // Track changes compare versions rather than treating the other track as an automatic upgrade.
  assert(CheckIndex(next_pre.dump(), *rc, Channel::Release).status == CheckStatus::Current);
  assert(CheckIndex(next_pre.dump(), *final, Channel::Pre).status == CheckStatus::Current);
  assert(RestoreCheck("v2.6.0", *rc, Channel::Pre).status == CheckStatus::Available);
  assert(RestoreCheck("v2.6.0", *rc, Channel::Release).status == CheckStatus::Available);
  assert(RestoreCheck("v2.6.0-rc.10", *stable, Channel::Pre).status == CheckStatus::Available);
  assert(RestoreCheck("v2.6.0-rc.1", *rc, Channel::Pre).status == CheckStatus::Current);
  assert(RestoreCheck("v2.5.0", *rc, Channel::Release).status == CheckStatus::Current);
  assert(RestoreCheck("v2.6.0-rc.10", *stable, Channel::Release).status == CheckStatus::Idle);

  auto optional_pre = feed("v2.6.0", "");
  assert(CheckIndex(optional_pre.dump(), *stable, Channel::Pre).tag == "v2.6.0");
  optional_pre["channels"].erase("pre");
  assert(CheckIndex(optional_pre.dump(), *stable, Channel::Pre).tag == "v2.6.0");
  for (const auto invalid_pre :
       {nlohmann::json("v2.6.0"), nlohmann::json("not a release"), nlohmann::json(7), nlohmann::json(nullptr)}) {
    auto invalid               = feed("v2.6.0", "v2.7.0-rc.1");
    invalid["channels"]["pre"] = invalid_pre;
    assert(CheckIndex(invalid.dump(), *stable, Channel::Pre).status == CheckStatus::Failed);
    assert(CheckIndex(invalid.dump(), *stable, Channel::Release).tag == "v2.6.0");
  }
  for (const auto invalid_release : {nlohmann::json(""), nlohmann::json("v2.7.0-rc.1"), nlohmann::json(7)}) {
    auto invalid                   = feed("v2.6.0", "v2.7.0-rc.1");
    invalid["channels"]["release"] = invalid_release;
    for (const auto subscription : {Channel::Release, Channel::Pre})
      assert(CheckIndex(invalid.dump(), *stable, subscription).status == CheckStatus::Failed);
  }
  auto missing_release = feed("v2.6.0", "v2.7.0-rc.1");
  missing_release["channels"].erase("release");
  for (const auto subscription : {Channel::Release, Channel::Pre})
    assert(CheckIndex(missing_release.dump(), *stable, subscription).status == CheckStatus::Failed);
  assert(CheckIndex(independent_index, *transition_pre, Channel::Pre).tag == "v2.2.0");
  assert(CheckIndex(independent_index, *independent_dev, Channel::Dev).status == CheckStatus::Current);
  assert(RestoreCheck("v2.2.1-dev.1", *independent_dev, Channel::Dev).status == CheckStatus::Available);
  assert(CheckIndex("not JSON", *stable, Channel::Pre).status == CheckStatus::Failed);
  assert(CheckIndex(std::string(max_index_bytes + 1, ' '), *stable, Channel::Pre).status == CheckStatus::Failed);

  // The same feed offers an updater bridge to shipped readers and the newest
  // release to bridge-capable readers. Existing tracks keep their own entries.
  const auto shipped = IdentifyRelease("2.6.1 · Release");
  const auto bridge  = IdentifyRelease("2.6.2 · Release");
  const auto latest  = IdentifyRelease("2.7.0 · Release");
  assert(shipped && bridge && latest);
  const auto bridge_feed =
      nlohmann::json{{"schema", 1},
                     {"channels", {{"release", "v2.6.2"}, {"pre", "v2.6.0-rc.2"}, {"dev", "v2.6.0-dev.1"}}},
                     {"currentChannels", {{"release", "v2.7.0"}, {"pre", "v2.8.0-rc.1"}, {"dev", "v2.8.0-dev.1"}}}};
  // An old reader ignores the extra key and still resolves the bridge.
  auto old_reader_feed = bridge_feed;
  old_reader_feed.erase("currentChannels");
  assert(old_reader_feed["channels"]["release"] == "v2.6.2");
  assert(CheckIndex(old_reader_feed.dump(), *shipped, Channel::Release).tag == "v2.6.2");
  assert(CheckIndex(old_reader_feed.dump(), *bridge, Channel::Release).status == CheckStatus::Current);
  assert(CheckIndex(old_reader_feed.dump(), *latest, Channel::Release).status == CheckStatus::Current);
  for (const auto installed : {*shipped, *bridge}) {
    const auto selected = CheckIndex(bridge_feed.dump(), installed, Channel::Release);
    assert(selected.status == CheckStatus::Available && selected.tag == "v2.7.0");
    assert(IsIgnoredUpdate(selected, "v2.7.0"));
    assert(!IsIgnoredUpdate(selected, "v2.6.2"));
    assert(CheckIndex(bridge_feed.dump(), installed).tag == "v2.7.0");
  }
  assert(CheckIndex(bridge_feed.dump(), *latest, Channel::Release).status == CheckStatus::Current);
  assert(CheckIndex(bridge_feed.dump(), *bridge, Channel::Pre).tag == "v2.8.0-rc.1");
  assert(CheckIndex(bridge_feed.dump(), *independent_dev, Channel::Dev).tag == "v2.8.0-dev.1");
  auto stale_current_pre                      = bridge_feed;
  stale_current_pre["currentChannels"]["pre"] = "v2.6.0-rc.99";
  assert(CheckIndex(stale_current_pre.dump(), *bridge, Channel::Pre).tag == "v2.7.0");
  for (const auto malformed : {nlohmann::json(nullptr), nlohmann::json::array(), nlohmann::json(true),
                               nlohmann::json("channels"), nlohmann::json(1), nlohmann::json::object()}) {
    auto invalid               = bridge_feed;
    invalid["currentChannels"] = malformed;
    for (const auto subscription : {Channel::Release, Channel::Pre, Channel::Dev})
      assert(CheckIndex(invalid.dump(), *bridge, subscription).status == CheckStatus::Failed);
  }
  auto invalid_current_release                          = bridge_feed;
  invalid_current_release["currentChannels"]["release"] = "v2.7.0-rc.1";
  assert(CheckIndex(invalid_current_release.dump(), *bridge, Channel::Release).status == CheckStatus::Failed);
  auto invalid_current_pre                      = bridge_feed;
  invalid_current_pre["currentChannels"]["pre"] = "invalid";
  assert(CheckIndex(invalid_current_pre.dump(), *bridge, Channel::Release).tag == "v2.7.0");
  assert(CheckIndex(invalid_current_pre.dump(), *bridge, Channel::Pre).status == CheckStatus::Failed);

  for (const auto bad : {"2.2.0 · Pre", "2.2.0-rc.2 · Release", "2.2.0-dev.1 · Pre", "2.2.0-rc.1 · DEV",
                         "2.2.0-ci.45005222362.1 · CI", "2.2.0 · CI b45005222362.1", "2.2.0 · DEV local"})
    assert(!IdentifyRelease(bad));
  for (const auto channel : {Channel::Release, Channel::Pre, Channel::Dev})
    for (const auto bad :
         {"v1.1.9", "v2.2.0.0", "v2.2.0-beta.1", "v2.2.0-ci.45005222362.1", "2.2.0", "V2.2.0", "v02.2.0", "v2.02.0",
          "v2.2.00", "v2.2.4294967296", "v2.2.0+build.1", "v2.2.0/other", "v2.2.0\n"})
      assert(!ParseReleaseTag(bad, channel));
  for (const auto bad : {"v2.2.0-rc.0", "v2.2.0-rc.01", "v2.2.0-rc.4294967296", "v2.2.0-rc.1.1", "v2.2.0-rc.1/other",
                         "v2.2.0-dev.1", "v2.2.0"})
    assert(!ParseReleaseTag(bad, Channel::Pre));
  for (const auto bad : {"v2.2.0-dev.0", "v2.2.0-dev.01", "v2.2.0-dev.4294967296", "v2.2.0-dev.1.1",
                         "v2.2.0-dev.1/other", "v2.2.0-rc.1", "v2.2.0"})
    assert(!ParseReleaseTag(bad, Channel::Dev));
  assert(!ParseReleaseTag("v2.2.0-rc.1", Channel::Release));
  assert(!ParseReleaseTag("v2.2.0-dev.1", Channel::Release));
  assert(CheckIndex(R"({"schema":1,"channels":{"pre":"v2.2.0"}})", *transition_pre).status == CheckStatus::Failed);
  assert(RestoreCheck("v2.2.0", *transition_pre).status == CheckStatus::Idle);
  assert(CheckIndex(R"({"schema":1,"channels":{"release":"v1.1.9.5-guffa.10"}})", *pre).status == CheckStatus::Failed);
  assert(CheckIndex(R"({"schema":2,"channels":{}})", *release).status == CheckStatus::Failed);
  assert(CheckIndex("not JSON", *dev).status == CheckStatus::Failed);
  assert(CheckIndex(std::string(max_index_bytes + 1, ' '), *dev).status == CheckStatus::Failed);
}

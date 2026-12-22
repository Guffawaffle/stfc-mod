#include "release_publication.h"

#include <cassert>
#include <map>
#include <vector>

int main()
{
  using namespace mod_updates;
  static_assert(EffectiveUpdateSubscription(Channel::Release) == Channel::Release);
  static_assert(EffectiveUpdateSubscription(Channel::Dev) == Channel::Dev);
  static_assert(EffectiveUpdateSubscription(Channel::Pre)
                == (kChannelSelectionEnabled ? Channel::Pre : Channel::Release));
  static_assert(AutomaticCheckInterval(Channel::Release) == std::chrono::hours{24});
  static_assert(AutomaticCheckInterval(Channel::Pre) == std::chrono::hours{1});
  static_assert(AutomaticCheckInterval(Channel::Dev) == std::chrono::hours{24});
  using namespace std::chrono_literals;
  static_assert(AutomaticCheckDelay(Channel::Pre, 0, 1'800'000'000) == 0s);
  static_assert(AutomaticCheckDelay(Channel::Pre, 1'800'000'000, 1'800'000'030) == 59min + 30s);
  static_assert(AutomaticCheckDelay(Channel::Pre, 1'800'000'000, 1'800'003'600) == 0s);
  static_assert(AutomaticCheckDelay(Channel::Release, 1'800'000'000, 1'800'003'600) == 23h);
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
  {
    // Local CI 2.13.1 must reach Pre while stable still points to 2.13.0.
    constexpr auto display = "2.13.1 · CI local";
    constexpr auto preview = LocalDownloadChannel(display, Channel::Pre);
    constexpr auto stable  = LocalDownloadChannel(display, Channel::Release);
    static_assert(preview == Channel::Pre && stable == Channel::Release);
    static_assert(LocalDownloadChannel("2.13.1 · DEV local", Channel::Pre) == Channel::Release);
    static_assert(LocalDownloadChannel("2.13.1 · CI b42.1", Channel::Pre) == Channel::Release);
    static_assert(LocalDownloadChannel(display, Channel::Dev) == Channel::Release);
    assert(!IdentifyRelease(display));
    auto feed = nlohmann::json::parse(R"({"schema":1,"channels":{"release":"v2.6.2","pre":"v2.2.0-rc.1"},
                                         "currentChannels":{"release":"v2.13.0","pre":"v2.13.1-rc.2"}})");
    const auto selected = CheckLocalIndex(feed.dump(), "2.13.1", preview);
    assert(selected.status == CheckStatus::Available && selected.tag == "v2.13.1-rc.2");
    assert(PublishedChannel(selected.tag) == Channel::Pre);
    assert(CheckLocalIndex(feed.dump(), "2.13.1", stable).status == CheckStatus::Current);
    assert(CheckLocalIndex(feed.dump(), "2.13.2", preview).status == CheckStatus::Current);
    assert(CheckLocalIndex(feed.dump(), "2.13.1", Channel::Dev).status == CheckStatus::Failed);
    assert(CheckLocalIndex(feed.dump(), "2.13.1-rc.1", preview).status == CheckStatus::Failed);
    auto& channels = feed["currentChannels"];
    channels["release"] = "v2.13.1";
    for (auto subscription : {stable, preview}) {
      const auto final = CheckLocalIndex(feed.dump(), "2.13.1", subscription);
      assert(final.status == CheckStatus::Available && final.tag == "v2.13.1");
    }
    channels["pre"] = "v2.14.0-rc.1";
    assert(CheckLocalIndex(feed.dump(), "2.13.1", preview).tag == "v2.14.0-rc.1");
    channels["pre"] = "v2.14.0-dev.1";
    assert(CheckLocalIndex(feed.dump(), "2.13.1", preview).status == CheckStatus::Failed);
    assert(CheckLocalIndex(feed.dump(), "2.13.1", stable).tag == "v2.13.1");
    channels.erase("pre");
    assert(CheckLocalIndex(feed.dump(), "2.13.1", preview).tag == "v2.13.1");
  }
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

  // The ordinary updater checks the exact installed and candidate publication dates.
  assert(stable->tag == "v2.5.0" && rc->tag == "v2.6.0-rc.2");
  const auto dated_feed = feed("v2.6.0", "v2.7.0-rc.1").dump();
  std::map<std::string_view, std::string> dates{{"v2.5.0", "2026-12-14T10:00:00Z"},
                                              {"v2.6.0", "2026-12-14T10:00:00Z"},
                                              {"v2.7.0-rc.1", "2026-12-13T23:59:59Z"}};
  std::vector<std::pair<std::string, Channel>> lookups;
  const auto publication = [&](std::string_view tag, Channel track) -> std::optional<std::string> {
    lookups.emplace_back(tag, track);
    const auto date = dates.find(tag);
    if (date == dates.end())
      return {};
    const nlohmann::json release{{"tag_name", tag}, {"draft", false}, {"prerelease", track == Channel::Pre},
                                 {"published_at", date->second}};
    return ReadReleasePublication(release.dump(), tag, track);
  };
  const auto dated_stable = CheckPublishedIndex(dated_feed, *stable, Channel::Pre, publication);
  assert(dated_stable.status == CheckStatus::Available && dated_stable.tag == "v2.6.0" && dated_stable.publication);
  assert((lookups == std::vector<std::pair<std::string, Channel>>{
                         {"v2.5.0", Channel::Release}, {"v2.7.0-rc.1", Channel::Pre}, {"v2.6.0", Channel::Release}}));
  dates["v2.7.0-rc.1"] = "2026-12-14T11:00:00Z";
  lookups.clear();
  const auto dated_preview = CheckPublishedIndex(dated_feed, *stable, Channel::Pre, publication);
  assert(dated_preview.status == CheckStatus::Available && dated_preview.tag == "v2.7.0-rc.1" && lookups.size() == 2);
  lookups.clear();
  assert(VerifyPublishedOffer(dated_preview.tag, *stable, Channel::Pre, publication) == Channel::Pre);
  assert(lookups.size() == 2 && lookups.back().first == dated_preview.tag);
  lookups.clear();
  assert(!VerifyPublishedOffer(dated_preview.tag, *stable, Channel::Release, publication));
  assert(lookups.empty());
  lookups.clear();
  assert(CheckPublishedIndex(dated_feed, *stable, Channel::Release, publication).tag == "v2.6.0");
  assert(lookups.size() == 2 && lookups.back().first == "v2.6.0");
  const auto higher_installed = IdentifyRelease("2.7.0 · Release");
  assert(higher_installed);
  lookups.clear();
  assert(CheckPublishedIndex(dated_feed, *higher_installed, Channel::Pre, publication).status == CheckStatus::Current);
  assert(lookups.empty());
  dates["v2.6.0-rc.2"] = "2026-12-14T10:00:00Z";
  assert(CheckPublishedIndex(rc_final.dump(), *rc, Channel::Release, publication).tag == "v2.6.0");
  dates["v2.6.0"] = "2026-12-13T23:00:00Z";
  assert(CheckPublishedIndex(dated_feed, *stable, Channel::Release, publication).status == CheckStatus::Current);
  dates["v2.6.0"] = "2026-12-14T12:00:00Z";
  dates.erase("v2.7.0-rc.1");
  assert(CheckPublishedIndex(dated_feed, *stable, Channel::Pre, publication).tag == "v2.6.0");
  lookups.clear();
  assert(!VerifyPublishedOffer(dated_preview.tag, *stable, Channel::Pre, publication));
  assert(lookups.size() == 2 && lookups.back().first == dated_preview.tag);
  assert(VerifyPublishedOffer("v2.6.0", *stable, Channel::Pre, publication) == Channel::Release);
  dates["v2.6.0"] = "2026-02-30T00:00:00Z";
  assert(CheckPublishedIndex(dated_feed, *stable, Channel::Pre, publication).status == CheckStatus::Failed);
  dates.erase("v2.5.0");
  lookups.clear();
  assert(CheckPublishedIndex(dated_feed, *stable, Channel::Pre, publication).status == CheckStatus::Failed);
  assert(lookups.size() == 1 && lookups.front().first == stable->tag);

  // A duplicate legacy tag is checked once, using the stable track.
  const auto duplicate_track = feed("v1.1.9.5-guffa.10", "v1.1.9.5-guffa.10");
  dates[release->tag] = "2026-12-14T10:00:00Z";
  lookups.clear();
  assert(CheckPublishedIndex(duplicate_track.dump(), *release, Channel::Pre, publication).status == CheckStatus::Failed);
  assert((lookups == std::vector<std::pair<std::string, Channel>>{
                         {release->tag, Channel::Release}, {"v1.1.9.5-guffa.10", Channel::Release}}));

  const nlohmann::json published_release{{"tag_name", "v2.7.0-rc.1"}, {"draft", false}, {"prerelease", true},
                                         {"published_at", "2028-02-29T00:00:00Z"}};
  assert(ReadReleasePublication(published_release.dump(), "v2.7.0-rc.1", Channel::Pre) == "2028-02-29T00:00:00Z");
  assert(!ReadReleasePublication(published_release.dump(), "v2.7.0-rc.2", Channel::Pre));
  assert(!ReadReleasePublication(published_release.dump(), "v2.7.0-rc.1", Channel::Release));
  auto unavailable_release = published_release;
  unavailable_release["draft"] = true;
  assert(!ReadReleasePublication(unavailable_release.dump(), "v2.7.0-rc.1", Channel::Pre));
  unavailable_release = published_release;
  unavailable_release["published_at"] = nullptr;
  unavailable_release["created_at"] = published_release["published_at"];
  assert(!ReadReleasePublication(unavailable_release.dump(), "v2.7.0-rc.1", Channel::Pre));
  assert(!ReadReleasePublication(std::string(max_release_publication_bytes + 1, ' '), "v2.7.0-rc.1", Channel::Pre));

  const auto saved_preview = SavePublishedCheck(dated_preview, *stable);
  assert(RestorePublishedCheck(saved_preview, *stable, Channel::Pre).tag == dated_preview.tag);
  assert(RestorePublishedCheck(saved_preview, *stable, Channel::Release).status == CheckStatus::Idle);
  assert(RestorePublishedCheck(saved_preview, *rc, Channel::Pre).status == CheckStatus::Idle);
  assert(RestorePublishedCheck(dated_preview.tag, *stable, Channel::Pre).status == CheckStatus::Idle);
  auto altered_receipt = saved_preview;
  altered_receipt["available_published_at"] = "2026-12-14T09:59:59Z";
  assert(RestorePublishedCheck(altered_receipt, *stable, Channel::Pre).status == CheckStatus::Idle);
  altered_receipt = saved_preview;
  altered_receipt.erase("installed_published_at");
  assert(RestorePublishedCheck(altered_receipt, *stable, Channel::Pre).status == CheckStatus::Idle);
  assert(RestorePublishedCheck(SavePublishedCheck({CheckStatus::Current, {}}, *stable), *stable, Channel::Pre).status
         == CheckStatus::Current);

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

#include "maintenance_releases.h"

#include <cassert>
#include <functional>
#include <iostream>

namespace
{
using nlohmann::json;
json Feed(std::string_view recommended = "v2.6.2")
{
  return {{"schema", 1},
          {"channels", {{"release", "v2.6.2"}, {"pre", "v2.2.0-rc.1"}, {"dev", "v2.8.1-dev.1"}}},
          {"currentChannels", {{"release", recommended}, {"pre", "v2.2.0-rc.1"}, {"dev", "v2.8.1-dev.1"}}}};
}
json Release(std::string tag, std::string date)
{ return {{"tag_name", tag}, {"published_at", date}, {"draft", false}, {"prerelease", false}}; }
void Refused(const std::function<void()>& action)
{
  bool refused = false;
  try {
    action();
  } catch (const std::runtime_error&) {
    refused = true;
  }
  assert(refused);
}
} // namespace

int main()
{
  using namespace mod_updates;
  auto list    = json::array({Release("v2.6.2", "2026-12-03T16:28:13Z"), Release("v2.7.1", "2026-12-05T08:00:00Z"),
                              Release("v2.8.0", "2026-12-06T08:00:00Z"), Release("v2.7.0", "2026-12-04T04:58:20Z"),
                              Release("v2.6.1", "2026-12-02T12:00:00Z"), Release("v2.6.0", "2026-12-01T12:00:00Z")});
  auto choices = SelectMaintenanceReleases(list.dump(), Feed().dump());
  assert(choices.size() == 5);
  assert(choices[0].tag == "v2.8.0" && !choices[0].recommended);
  assert(choices[1].tag == "v2.7.1" && choices[2].tag == "v2.7.0");
  assert(choices[3].tag == "v2.6.2" && !choices[3].recommended && choices[3].version == "2.6.2");
  assert(choices[4].tag == "v2.6.1");

  auto with_notes = list;
  with_notes[2]["body"] = "New officer controls\r\n- Preview officers from more angles.";
  with_notes[0]["body"] = nullptr;
  with_notes[1]["body"] = json::object();
  auto notes_choices = SelectMaintenanceReleases(with_notes.dump(), Feed().dump());
  assert(notes_choices[0].tag == "v2.8.0"
         && notes_choices[0].release_notes == "New officer controls\n- Preview officers from more angles.");
  assert(notes_choices[1].release_notes.empty() && notes_choices[3].release_notes.empty());
  with_notes[2]["body"] = std::string("Hello\0there\rnext\x1b", 17);
  assert(SelectMaintenanceReleases(with_notes.dump(), Feed().dump())[0].release_notes == "Hello there\nnext ");
  with_notes[2]["body"] = std::string(16383, 'x') + "\u00e9";
  assert(SelectMaintenanceReleases(with_notes.dump(), Feed().dump())[0].release_notes
         == std::string(16383, 'x') + "\n\n[Notes shortened for this view.]");

  choices = SelectMaintenanceReleases(list.dump(), Feed().dump(), 2);
  assert(choices.size() == 3 && choices[2].tag == "v2.6.2" && !choices[2].recommended);
  assert(choices[2].published_at == "2026-12-03T16:28:13Z");
  choices = SelectMaintenanceReleases(list.dump(), Feed("v2.5.0").dump());
  assert(choices.size() == 6 && choices.back().tag == "v2.5.0");
  assert(choices.back().published_at.empty() && !choices.back().recommended);
  choices = SelectMaintenanceReleases("[]", Feed().dump());
  assert(choices.size() == 1 && choices[0].tag == "v2.6.2" && !choices[0].recommended);
  choices = SelectMaintenanceReleases("[]", Feed("v2.9.0").dump());
  assert(choices.size() == 1 && choices[0].tag == "v2.9.0" && choices[0].recommended);
  assert(!SupportsUnifiedLauncher("v2.8.99") && SupportsUnifiedLauncher("v2.9.0-rc.1"));
  choices = SelectMaintenanceReleases(list.dump(), "");
  assert(choices.size() == 5 && choices[0].tag == "v2.8.0");
  assert(std::none_of(choices.begin(), choices.end(), [](const auto& release) { return release.recommended; }));

  auto explicit_pre     = list;
  auto preview          = Release("v2.9.0-rc.1", "2026-12-08T08:00:00Z");
  preview["prerelease"] = true;
  explicit_pre.push_back(preview);
  auto draft_pre        = preview;
  draft_pre["tag_name"] = "v2.9.0-rc.2";
  draft_pre["draft"]    = true;
  explicit_pre.push_back(draft_pre);
  auto mismatched        = preview;
  mismatched["tag_name"] = "v2.10.0";
  explicit_pre.push_back(mismatched);
  explicit_pre.push_back(Release("v2.9.0-rc.3", "2026-12-08T08:00:00Z"));
  auto development        = preview;
  development["tag_name"] = "v2.9.0-dev.1";
  explicit_pre.push_back(development);
  choices = SelectMaintenanceReleases(explicit_pre.dump(), Feed().dump(), 5, false, true);
  assert(choices.size() == 5 && choices[0].tag == "v2.9.0-rc.1" && choices[0].channel == Channel::Pre);
  assert(!choices[0].recommended && choices[4].tag == "v2.6.2" && !choices[4].recommended
         && choices[4].channel == Channel::Release);
  assert(SelectMaintenanceReleases(explicit_pre.dump(), Feed().dump())[0].tag == "v2.8.0");
  auto false_recommendation             = explicit_pre;
  false_recommendation[0]["prerelease"] = true;
  Refused([&] { SelectMaintenanceReleases(false_recommendation.dump(), Feed().dump(), 5, false, true); });
  Refused([&] { SelectMaintenanceReleases("[]", ""); });
  Refused([&] { SelectMaintenanceReleases("", ""); });

  auto noisy = list;
  for (const auto* tag : {"v2.9.0-rc.1", "v2.9.0-dev.1", "v2.9.0-ci.100.1", "v1.1.9.5-guffa.13", "v2.9.0/evil",
                          "v2.9.0?x=y", "v2.9.0\n", "v02.9.0", "2.9.0"})
    noisy.push_back(Release(tag, "2026-12-07T08:00:00Z"));
  noisy.push_back(Release("v2.9.0", "2026-12-07T08:00:00Z"));
  noisy.back()["draft"] = true;
  noisy.push_back(Release("v2.10.0", "2026-12-07T08:00:00Z"));
  noisy.back()["prerelease"] = true;
  noisy.push_back(Release("v2.11.0", "2026-12-07T08:00:00Z"));
  noisy.back()["published_at"] = nullptr;
  choices                      = SelectMaintenanceReleases(noisy.dump(), Feed().dump());
  assert(choices.size() == 5 && choices[0].tag == "v2.8.0");

  for (const auto* flag : {"draft", "prerelease"}) {
    auto unpublished     = list;
    unpublished[0][flag] = true;
    Refused([&] { SelectMaintenanceReleases(unpublished.dump(), Feed().dump()); });
  }
  auto unpublished               = list;
  unpublished[0]["published_at"] = nullptr;
  Refused([&] { SelectMaintenanceReleases(unpublished.dump(), Feed().dump()); });

  auto duplicate = list;
  duplicate.push_back(list[0]);
  assert(SelectMaintenanceReleases(duplicate.dump(), Feed().dump()).size() == 5);
  duplicate.back()["published_at"] = "2026-12-07T08:00:00Z";
  Refused([&] { SelectMaintenanceReleases(duplicate.dump(), Feed().dump()); });

  auto ties = json::array({Release("v2.9.0", "2026-12-06T08:00:00Z"), Release("v2.10.0", "2026-12-06T08:00:00Z")});
  choices   = SelectMaintenanceReleases(ties.dump(), Feed("v2.10.0").dump());
  assert(choices.size() == 2 && choices[0].tag == "v2.10.0" && choices[0].recommended);
  auto version_date =
      json::array({Release("v2.8.0", "2026-12-05T08:00:00Z"), Release("v2.7.1", "2026-12-06T08:00:00Z")});
  assert(SelectMaintenanceReleases(version_date.dump(), Feed().dump())[0].tag == "v2.7.1");

  for (const auto* invalid : {"", "{}", "null", "[", "[{\"draft\":0,\"prerelease\":false}]"})
    Refused([&] { SelectMaintenanceReleases(invalid, Feed().dump()); });
  for (const auto* invalid : {"{}", "null", "{", R"({"schema":1,"channels":{},"currentChannels":null})"})
    Refused([&] { SelectMaintenanceReleases(list.dump(), invalid); });
  for (const auto* tag : {"v2.9.0-rc.1", "v2.9.0-dev.1", "v1.1.9.5-guffa.13", "v2.9.0/evil", ""})
    Refused([&] { SelectMaintenanceReleases(list.dump(), Feed(tag).dump()); });
  Refused([&] { SelectMaintenanceReleases(list.dump(), Feed().dump(), 0); });
  Refused([&] { SelectMaintenanceReleases(list.dump(), Feed().dump(), 21); });
  Refused([&] { SelectMaintenanceReleases(std::string(max_maintenance_releases_bytes + 1, ' '), Feed().dump()); });
  Refused([&] { SelectMaintenanceReleases(list.dump(), std::string(max_index_bytes + 1, ' ')); });
  auto too_many = json::array();
  for (int i = 0; i != 1001; ++i)
    too_many.push_back(list[0]);
  Refused([&] { SelectMaintenanceReleases(too_many.dump(), Feed().dump()); });
  auto   pages    = json::array();
  size_t received = 0;
  auto   previews = json::array();
  for (int i = 0; i != 100; ++i) {
    auto preview          = Release("v2.9.0-rc." + std::to_string(i + 1), "2026-12-07T08:00:00Z");
    preview["prerelease"] = true;
    previews.push_back(std::move(preview));
  }
  assert(!maintenance_detail::AppendPage(pages, received, previews.dump()));
  assert(SelectMaintenanceReleases(pages.dump(), {}, 5, true).empty());
  Refused([&] { SelectMaintenanceReleases(pages.dump(), {}); });
  assert(maintenance_detail::AppendPage(pages, received, list.dump()));
  assert(SelectMaintenanceReleases(pages.dump(), Feed().dump()).size() == 5);
  auto oversized_page = previews;
  oversized_page.push_back(previews[0]);
  Refused([&] { maintenance_detail::AppendPage(pages, received, oversized_page.dump()); });
  received = max_maintenance_releases_bytes;
  Refused([&] { maintenance_detail::AppendPage(pages, received, "[]"); });
  const auto deep = std::string(40, '[') + "0" + std::string(40, ']');
  Refused([&] { SelectMaintenanceReleases(deep, Feed().dump()); });

  for (const auto* date : {"2026-12-06", "2026-12-06T08:00:00+00:00", "2026-13-06T08:00:00Z", "2026-02-29T08:00:00Z",
                           "2026-04-31T08:00:00Z", "2026-12-06T24:00:00Z", "2026-12-06T08:60:00Z",
                           "2026-12-06T08:00:60Z", "2026-12-00T08:00:00Z", "202x-12-06T08:00:00Z"})
    Refused([&] { SelectMaintenanceReleases(json::array({Release("v2.8.0", date)}).dump(), Feed().dump()); });
  assert(maintenance_detail::PublishedTimestamp("2024-02-29T08:00:00Z"));
  assert(maintenance_detail::PublishedTimestamp("2000-02-29T08:00:00Z"));
  assert(!maintenance_detail::PublishedTimestamp("2100-02-29T08:00:00Z"));
  auto old_feed = Feed();
  old_feed.erase("currentChannels");
  assert(!SelectMaintenanceReleases(list.dump(), old_feed.dump())[3].recommended);
  std::cout << "Maintenance release discovery tests passed.\n";
}

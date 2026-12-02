#include "release_package.h"

#include <cassert>
#include <iostream>

int main()
{
  using namespace mod_updates;
  nlohmann::json manifest{
      {"repository", "Guffawaffle/stfc-mod"},
      {"tag", "v2.5.0"},
      {"prerelease", false},
      {"sourceBranch", "main"},
      {"featureSelection", {{"profiles", true}, {"aai", false}, {"uiLab", false}}},
      {"sourceCommit", std::string(40, 'a')},
      {"profilesRevision", std::string(40, 'b')},
      {"payloadSha256",
       {{"version.dll", std::string(64, 'c')}, {"stfc-community-mod-installer.dmg", std::string(64, 'd')}}}};
  const auto read = [&](const nlohmann::json& data, std::string_view tag = "v2.5.0",
                        Channel channel = Channel::Release) {
    return SelectReleaseAsset(data.dump(), tag, channel, "version.dll");
  };
  const auto valid = read(manifest);
  assert(valid && valid->version == "2.5.0" && valid->sha256 == std::string(64, 'c'));
  assert(valid->Url() == "https://github.com/Guffawaffle/stfc-mod/releases/download/v2.5.0/version.dll");
  assert(SelectReleaseAsset(manifest.dump(), "v2.5.0", Channel::Release, "stfc-community-mod-installer.dmg"));
  for (const auto key : {"repository", "tag", "sourceBranch", "featureSelection", "sourceCommit", "profilesRevision",
                         "prerelease", "payloadSha256"}) {
    auto bad = manifest;
    bad.erase(key);
    assert(!read(bad));
    bad      = manifest;
    bad[key] = 13;
    assert(!read(bad));
  }
  auto bad          = manifest;
  bad["repository"] = "attacker/mod";
  assert(!read(bad));
  bad        = manifest;
  bad["tag"] = "v2.4.0";
  assert(!read(bad));
  bad                 = manifest;
  bad["sourceCommit"] = std::string(40, 'A');
  assert(!read(bad));
  bad                     = manifest;
  bad["profilesRevision"] = "../profiles";
  assert(!read(bad));
  bad               = manifest;
  bad["prerelease"] = true;
  assert(!read(bad));
  bad                            = manifest;
  bad["featureSelection"]["aai"] = true;
  assert(!read(bad));
  bad                 = manifest;
  bad["sourceBranch"] = "play-dev";
  assert(!read(bad));
  bad                                 = manifest;
  bad["payloadSha256"]["version.dll"] = std::string(63, 'a');
  assert(!read(bad));
  assert(!SelectReleaseAsset(manifest.dump(), "v2.5.0", Channel::Release, "../version.dll"));
  assert(!SelectReleaseAsset("[]", "v2.5.0", Channel::Release, "version.dll"));
  assert(
      !SelectReleaseAsset(std::string(max_package_manifest_bytes + 1, ' '), "v2.5.0", Channel::Release, "version.dll"));
  assert(!read(manifest, "v2.5.0-dev.1", Channel::Dev));
  bad                 = manifest;
  bad["tag"]          = "v2.6.0-rc.1";
  bad["prerelease"]   = true;
  bad["sourceBranch"] = "play";
  assert(read(bad, "v2.6.0-rc.1", Channel::Pre));
  assert(!read(bad, "v2.6.0-rc.1", Channel::Release));
  assert(UpdateDownloadUrl(valid->Url()));
  assert(UpdateDownloadUrl("https://release-assets.githubusercontent.com/assets/x?token=y"));
  assert(!UpdateDownloadUrl("http://github.com/a"));
  assert(!UpdateDownloadUrl("https://github.com.attacker/a"));
  assert(!UpdateDownloadUrl("https://github.com@attacker/a"));
  assert(!UpdateDownloadUrl("https://github.com/evil\r\nheader"));
  std::cout << "PASS: release package selection, channel binding, malformed metadata and redirect policy\n";
}

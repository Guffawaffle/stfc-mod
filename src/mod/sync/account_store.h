#pragma once
#include "settings/sync_destinations.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace sync_settings
{
inline std::string Binding(bool admitted, bool custom, std::string_view id, std::string_view path,
                           std::string_view owner)
{
  return nlohmann::json::array({admitted ? "launcher"
                                : custom ? "custom"
                                         : "ordinary",
                                admitted ? id : std::string_view{}, path, owner})
      .dump();
}
struct Scope {
  std::filesystem::path path;
  std::string           key;
  std::string           binding;
};

// The protected document includes the full binding. A filename collision or copied document must never
// select a recipient for another account. Any failure rejects the complete document.
inline std::string Encode(const Scope& scope, const Routes& routes)
{
  using json = nlohmann::json;
  if (!Invalid(routes).empty())
    throw std::runtime_error("Invalid destinations");
  json list = json::array();
  for (const auto& r : routes) {
    json enabled = json::array();
    for (auto& opt : SyncOptions)
      if (r.target.*opt.option)
        enabled.push_back(opt.key);
    list.push_back(
        {{"id", r.id}, {"on", r.enabled}, {"url", r.target.url}, {"token", r.target.token}, {"data", enabled}});
  }
  return json{{"version", 1}, {"binding", scope.binding}, {"routes", list}}.dump();
}
inline Routes Decode(const Scope& scope, const std::string& bytes)
{
  if (bytes.size() > 256 * 1024)
    throw std::runtime_error("Destination file too large");
  auto doc = nlohmann::json::parse(bytes);
  if (doc.at("version") != 1 || doc.at("binding") != scope.binding || !doc.at("routes").is_array()
      || doc.at("routes").size() > max_routes)
    throw std::runtime_error("Incorrect destination scope");
  Routes routes;
  for (const auto& item : doc.at("routes")) {
    auto& route = routes.emplace_back();
    if (!item.at("id").is_number_unsigned() || !item.at("data").is_array())
      throw std::runtime_error("Invalid route");
    item.at("id").get_to(route.id);
    item.at("on").get_to(route.enabled);
    item.at("url").get_to(route.target.url);
    item.at("token").get_to(route.target.token);
    for (auto& field : item.at("data")) {
      auto it = std::ranges::find(SyncOptions, field.get<std::string>(), &SyncConfig::Option::key);
      if (it == SyncOptions.end())
        throw std::runtime_error("Unknown category");
      route.target.*it->option = true;
    }
  }
  if (!Invalid(routes).empty())
    throw std::runtime_error("Invalid destinations");
  return routes;
}
// Called only by the account worker. A missing document is the only empty default.
Routes Load(const Scope&);
void   Save(const Scope&, const Routes& expected, const Routes& desired);
bool   Follow();
} // namespace sync_settings

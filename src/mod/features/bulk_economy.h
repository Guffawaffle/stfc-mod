#pragma once

#include <cmath>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace bulk_copy::economy
{
using Json = nlohmann::json;

// Compare at the exact same pull count. Never multiply a one-pull quote,
// value a random drop, or pretend unlike currencies have an exchange rate.
struct Quote {
  std::string currency, reward;
  int64_t     cost{}, amount{};
  uint32_t    quantity{};
  auto        operator<=>(const Quote&) const = default;
};
inline std::optional<Quote> ReadQuote(const Json& details, uint32_t quantity)
{
  if (!quantity || !details.is_object() || !details.contains("prices") || !details.contains("rewards"))
    return {};
  try {
    const auto& rewards = details.at("rewards");
    if (!rewards.is_object())
      return {};
    for (auto key : {"dynamic", "gifts", "multiplied", "choices", "inviter", "showcase"}) {
      const auto& items = rewards.at(key);
      if (!items.is_array() || !items.empty())
        return {};
    }
    auto& items = rewards.at("static");
    if (!items.is_array() || items.size() != 1)
      return {};
    auto& item     = items.front();
    auto  identity = [](const Json& value) -> std::string {
      const auto type = value.at("type").get<std::string>();
      const auto id   = value.at("id").get<std::string>();
      return type.empty() || id.empty() ? "" : type + "/" + id;
    };
    Quote q;
    q.quantity = quantity;
    q.reward   = identity(item);
    q.amount   = item.at("quantity").get<int64_t>();
    if (q.reward.empty() || q.amount <= 0 || item.at("level") != 0 || !details.at("prices").is_array())
      return {};
    for (auto& price : details.at("prices")) {
      if (!price.is_object() || !price.at("quantity").is_number_integer())
        return {};
      if (price.at("quantity") != quantity)
        continue;
      auto& costs = price.at("cost");
      if (q.cost || !costs.is_array() || costs.size() != 1)
        return {};
      auto& cost = costs.front();
      q.currency = identity(cost);
      q.cost     = cost.at("amount64").get<int64_t>();
      if (q.cost <= 0 || q.currency.empty())
        return {};
    }
    if (q.cost > 0)
      return q;
  } catch (const Json::exception&) {
  }
  return {};
}

inline std::optional<double> Efficiency(const Quote& old, const Quote& now)
{
  if (old.quantity != now.quantity || !old.quantity || old.currency != now.currency || old.reward != now.reward
      || old.cost <= 0 || now.cost <= 0 || old.amount <= 0 || now.amount <= 0)
    return {};
  return 100.0 * ((double(now.amount) / double(old.amount)) * (double(old.cost) / double(now.cost)) - 1.);
}

// Availability, current selection, time and progress are observations, not new offer versions.
inline Json Terms(const Json& row)
{
  Json terms = Json::object();
  for (auto key : {"category", "name", "type", "standing", "bulk_eligible", "details"})
    if (row.contains(key))
      terms[key] = row.at(key);
  auto& details = terms["details"];
  if (details.is_object() && details.contains("conditions") && details["conditions"].is_array())
    for (auto& requirement : details["conditions"])
      if (requirement.is_object())
        requirement.erase("met");
  return terms;
}

inline std::string Family(std::string title)
{
  // Recognize an explicit leading Ops range only. Never strip arbitrary
  // tiers, grades, research steps, or amounts from a reward title.
  for (auto& c : title)
    if (c >= 'A' && c <= 'Z')
      c += 'a' - 'A';
  if (title.starts_with("level ")) {
    auto first = title.find_first_not_of("0123456789", 6);
    if (first != std::string::npos && first > 6 && title[first] == '-') {
      auto second = title.find_first_not_of("0123456789", first + 1);
      if (second != std::string::npos && second > first + 1 && title.compare(second, 3, " - ") == 0)
        return title.substr(second + 3);
    }
  }
  return title;
}
} // namespace bulk_copy::economy

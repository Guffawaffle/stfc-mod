#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string_view>

#include <nlohmann/json.hpp>

// All times below are Unix milliseconds. Only the two server stamps are
// subtracted. Client times bound receipt freshness and describe delivery lag.
namespace pull_cooldowns
{
using Json = nlohmann::json;

inline std::optional<int64_t> Millis(int64_t seconds, int32_t nanos)
{
  if (seconds <= 0 || seconds > 253402300799LL || nanos < 0 || nanos >= 1000000000)
    return {};
  return seconds * 1000 + nanos / 1000000;
}

struct Window {
  bool    configured{}, active{};
  int32_t count{};
  int64_t opens{};

  bool Ready(int64_t now) const
  { return configured && !active && count == 1 && opens >= 0 && opens <= now; }
};

// Only an explicitly UTC System.DateTime is comparable to a server order.
// Local, ambiguous and unspecified values must not depend on the PC's zone.
inline std::optional<int64_t> UtcMillis(uint64_t data)
{
  constexpr uint64_t epoch = 621355968000000000ULL;
  const auto ticks = data & 0x3fffffffffffffffULL;
  if ((data >> 62) != 1 || ticks < epoch + 10000 || ticks > 3155378975999999999ULL)
    return {};
  return static_cast<int64_t>((ticks - epoch) / 10000);
}

// No persistent object references, player identifiers, order IDs or reward contents.
struct Offer {
  uint32_t quantity{};
  Json     price;
  int64_t  previous{};
};

using Candidates = std::map<int64_t, Offer>;
struct Award {
  int64_t  created{};
  uint32_t version{};
};
using Awards = std::map<int64_t, Award>;

// ShopClaimRequestState.Succeeded and ShopClaimRewardAcquisitionState.Granted.
// Presentation state is independent (for example, Quick Claim skips it).
inline bool Settled(const Json& request, const Json& acquisition)
{ return request == 2 && acquisition == 4; }

// Never pair by array position. A partial or ambiguous order list cannot
// explain a bulk request. A submitted request alone proves no purchase.
inline std::string_view Match(const Json& requested, const Json& orders, int64_t started, int64_t finished,
                              Awards& matched)
{
  matched.clear();
  if (started <= 0 || finished < started || finished - started > 600000)
    return "request_time";
  if (!requested.is_array() || !orders.is_array() || requested.empty() || orders.size() != requested.size())
    return "partial";
  std::map<int64_t, uint32_t> quantities;
  for (const auto& item : requested) {
    if (!item.is_object() || !item.contains("bundle") || !item.at("bundle").is_number_integer()
        || !item.contains("quantity") || !item.at("quantity").is_number_integer())
      return "request_item";
    const auto id  = item.at("bundle").get<int64_t>();
    const auto qty = item.at("quantity").get<int64_t>();
    if (id <= 0 || qty <= 0 || qty > UINT32_MAX)
      return "request_item";
    if (!quantities.emplace(id, static_cast<uint32_t>(qty)).second)
      return "duplicate_request";
  }
  Awards unique;
  for (const auto& order : orders) {
    if (!order.is_object() || !order.contains("items") || !order.at("items").is_array() || order.at("items").empty()
        || !order.contains("created_ms") || !order.at("created_ms").is_number_integer())
      return "order";
    const auto created = order.at("created_ms").get<int64_t>();
    if (created <= 0 || created < started - 30000 || created - finished > 30000)
      return "order_time";
    // A two-pull purchase is one order with two copies of the same
    // bundle/version. Separate orders for that bundle are still ambiguous.
    int64_t id = 0, version = 0;
    for (const auto& item : order.at("items")) {
      if (!item.is_object() || !item.contains("bundle") || !item.at("bundle").is_number_integer()
          || !item.contains("version") || !item.at("version").is_number_integer())
        return "order_item";
      const auto bundle   = item.at("bundle").get<int64_t>();
      const auto revision = item.at("version").get<int64_t>();
      if (bundle <= 0 || revision < 0 || revision > UINT32_MAX)
        return "order_item";
      if (id && (id != bundle || version != revision))
        return "mixed_items";
      id      = bundle;
      version = revision;
    }
    const auto expected = quantities.find(id);
    if (expected == quantities.end())
      return "wrong_offer";
    if (order.at("items").size() != expected->second)
      return "quantity";
    if (!unique.emplace(id, Award{created, static_cast<uint32_t>(version)}).second)
      return "duplicate_award";
  }
  matched = std::move(unique);
  return {};
}

struct Purchase {
  int64_t id{};
  Offer   offer;
  Award   award;
  int64_t started{}, finished{};
};

// Exclude stock refreshes, yesterday's timer, future scheduled offers and
// purchases which did not consume the last available use.
inline std::optional<int64_t> Interval(const Purchase& p, const Window& next, const Json& price)
{
  if (!next.configured || !next.active || next.count || next.opens <= p.award.created || next.opens <= p.offer.previous
      || next.opens < p.finished - 30000 || !price.is_array() || price != p.offer.price)
    return {};
  return next.opens - p.award.created;
}
} // namespace pull_cooldowns

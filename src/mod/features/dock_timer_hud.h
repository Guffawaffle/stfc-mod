#pragma once

#include "features/dock_timer_art.h"
#include "features/dock_timer_views.h"
#include "features/ship_cooldowns.h"
#include "game/fleet.h"

#include <spdlog/spdlog.h>

namespace dock_timer
{
// Keep the existing symbols for missing art and while a native image loads.
enum class Symbol { Shield, Target, Boost };
inline unity::Sprite* FallbackIcon(const Row& row)
{
  if (row.kind == Kind::Cooldown)
    return hyperthermic_decay_hud::CooldownArt::Get(true);
  Symbol symbol = Symbol::Boost;
  if (row.kind == Kind::Effect) {
    const auto type = static_cast<StatusEffectType>(row.timer.type);
    if (type == StatusEffectType::WarShieldActivated)
      symbol = Symbol::Shield;
    if (type == StatusEffectType::AutoHuntingActivated || type == StatusEffectType::TempAutoHuntingActivated)
      symbol = Symbol::Target;
  }
  struct Art {
    il2cpp::GcHandle texture, sprite;
  };
  static auto*  art  = new Art[3];
  auto&         mask = art[static_cast<int>(symbol)];
  constexpr int side = 48;
  if (!unity::Alive(mask.texture.Get())) {
    mask.sprite.Reset();
    std::vector<uint8_t> pixels(side * side * 4, 255);
    for (int y = 0; y < side; ++y) {
      for (int x = 0; x < side; ++x) {
        const float dx = std::abs(x - 23.5f), dy = y - 23.5f;
        bool        ink{};
        if (symbol == Symbol::Shield) {
          const float edge = std::max({dx - 18, dy + .34f * dx - 21, dx * .84f - dy - 22});
          ink              = edge <= 0 && edge >= -4.5f;
        } else if (symbol == Symbol::Target) {
          const float r = dx * dx + dy * dy;
          ink           = (r <= 19 * 19 && r >= 14 * 14) || r <= 4 * 4
                          || (std::min(dx, std::abs(dy)) <= 2 && std::max(dx, std::abs(dy)) > 8);
        } else {
          ink = dx <= 18 && (std::abs(dy + .68f * dx - 15) < 4 || std::abs(dy + .68f * dx + 2) < 4);
        }
        pixels[(y * side + x) * 4 + 3] = ink ? 255 : 0;
      }
    }
    for (size_t p = 0; p < pixels.size(); p += 4) {
      pixels[p + 1] = 202;
      pixels[p + 2] = 82;
    }
    mask.texture = il2cpp::GcHandle::Strong(unity::Texture2D::FromRgba32(side, side, pixels));
  }
  if (unity::Alive(mask.texture.Get()) && !unity::Alive(mask.sprite.Get()))
    mask.sprite = il2cpp::GcHandle::Strong(
        unity::Sprite::Create(mask.texture.Get<unity::Texture2D>(), {0, 0, side, side}, {.5f, .5f}));
  return mask.sprite.Get<unity::Sprite>();
}

struct Line {
  Row                                  row;
  il2cpp::GcHandle                     root, rect, label;
  il2cpp::GcHandle                     pending_image, placeholder;
  art::Request                         art_request;
  bool                                 reported{};
  hyperthermic_decay_hud::TimerCaption caption;
  float                                offset{-1};
  int64_t                              next{};

  static unity::TMP_Text* Text(unity::Transform* mount, il2cpp::Object* font, std::string_view name,
                               unity::Vector2 size, unity::Vector2 position, float font_size = 16.f)
  {
    auto* part = AddDialogPart(mount, name, size, position);
    auto* text = part ? part->AddComponent<unity::TextMeshProUGUI>() : nullptr;
    if (!text || !text->TryCall<"set_raycastTarget", void(bool)>(false))
      return nullptr;
    if (font)
      text->SetFont(font);
    text->SetAlignment(unity::TMP_Text::Alignment::Center);
    text->SetFontSize(font_size);
    text->SetRichText(false);
    hyperthermic_decay_hud::TimerCaption::Configure(*text, font_size);
    return text;
  }

  void Destroy()
  {
    if (auto* object = root.Get<unity::GameObject>(); unity::Alive(object)) {
      object->SetActive(false);
      unity::Destroy(object);
    }
  }

  static unity::Sprite* CurrentSprite(unity::Image* image)
  {
    if (!unity::Alive(image))
      return nullptr;
    auto* sprite = image->overrideSprite();
    return unity::Alive(sprite) ? sprite : image->sprite();
  }

  // Each image belongs to exactly one row. The game's ImageSelector owns
  // asynchronous delivery and releases the asset with its GameObject.
  bool AddIcon(unity::Transform* mount, il2cpp::Object* font)
  {
    const bool cold = row.kind == Kind::Cooldown;
    art_request     = art::Resolve(row);
    if (row.kind == Kind::Automatic && art_request.key.empty()) {
      if (const auto mantis = system_buffs::MantisSlot(row.timer.type)) {
        auto* symbol = Text(mount, font, "Effect", {30, 26}, {-38, 0});
        if (!symbol)
          return false;
        symbol->SetColor({1, .79f, .32f, 1});
        symbol->SetText(system_buffs::kMantisEffects[*mantis - system_buffs::kAmplifiers].fallback);
        return true;
      }
    }
    auto* object = AddDialogPart(mount, "Icon", {24, 24}, {-39, 0});
    auto* image  = AddDialogImage(object, {1, 1, 1, 1});
    if (!image || !image->TryCall<"set_raycastTarget", void(bool)>(false))
      return false;
    image->SetPreserveAspect(true);
    if (!art_request.key.empty()) {
      auto* selector = object->AddComponent<ImageSelector>();
      auto* key      = il2cpp::NewString(art_request.key);
      if (selector && key && selector->TryCall<"set_Identifier", void(Il2CppString*)>(key)
          && selector->Target() == image) {
        pending_image = il2cpp::GcHandle::Strong(image);
      } else {
        if (selector)
          unity::Destroy(selector);
        art_request.key.clear();
      }
    }
    if (art_request.key.empty() || !unity::Alive(CurrentSprite(image))) {
      auto* fallback =
          cold && !art_request.key.empty() ? hyperthermic_decay_hud::CooldownArt::Get(false) : FallbackIcon(row);
      if (!unity::Alive(fallback) || !image->TryCall<"set_sprite", void(unity::Sprite*)>(fallback))
        return false;
      if (pending_image)
        placeholder = il2cpp::GcHandle::Weak(fallback);
    }
    if (cold && !art_request.key.empty()) {
      auto* badge = AddDialogImage(AddDialogPart(mount, "CooldownClock", {14, 14}, {-30, -7}), {1, 1, 1, 1});
      auto* clock = hyperthermic_decay_hud::CooldownArt::Get(true);
      if (!badge || !unity::Alive(clock) || !badge->TryCall<"set_raycastTarget", void(bool)>(false)
          || !badge->TryCall<"set_sprite", void(unity::Sprite*)>(clock))
        return false;
      badge->SetPreserveAspect(true);
    }
    return true;
  }

  // Observe actual sprite arrival on binding events only. Never touch an
  // image in Paint(), including when diagnostics are enabled.
  void ReportIcon(int32_t slot)
  {
    if (!pending_image && reported)
      return;
    auto*      sprite = CurrentSprite(pending_image.Get<unity::Image>());
    const bool cold   = row.kind == Kind::Cooldown;
    const bool ready  = unity::Alive(sprite) && sprite != placeholder.Get();
    if (!reported || ready) {
      const auto name = ready ? unity::TryName(sprite) : il2cpp::CallResult<Il2CppString*>{};
      spdlog::info("[DockTimers] icon dock={} source={} type={} key={} state={} sprite={} badge={}", char('A' + slot),
                   art_request.source, row.timer.type, art_request.key,
                   ready                     ? "loaded"
                   : art_request.key.empty() ? "fallback"
                                             : "pending",
                   name && name.value ? il2cpp::ToUtf8(name.value) : "-", cold && !art_request.key.empty());
      reported = true;
    }
    if (ready) {
      pending_image.Reset();
      placeholder.Reset();
    }
  }

  bool Create(unity::Transform* body, il2cpp::Object* font)
  {
    const bool cold  = row.kind == Kind::Cooldown;
    auto*      mount = unity::CreateUiObject("CommunityMod_DockTimer", body, root);
    if (!mount || !root) {
      if (!root && mount)
        unity::Destroy(mount->gameObject());
      return false;
    }
    rect         = il2cpp::GcHandle::Strong(mount);
    auto* object = root.Get<unity::GameObject>();
    if (auto* layout = object->AddComponent<unity::LayoutElement>())
      (void)layout->ExcludeFromLayout();
    auto* bg =
        AddDialogImage(object, cold ? unity::Color{.04f, .14f, .21f, .94f} : unity::Color{.13f, .12f, .11f, .94f});
    if (!rect || !bg || !bg->TryCall<"set_raycastTarget", void(bool)>(false))
      return false;
    if (!AddIcon(mount, font))
      return false;
    auto* text = Text(mount, font, "Time", {72, 26}, {15, 0}, kFleetTimerFontSize);
    if (!text)
      return false;
    text->SetColor(kFleetTimerColor);
    label = il2cpp::GcHandle::Strong(text);
    object->SetActive(true);
    return bool(label);
  }

  bool Paint(int64_t now, float y)
  {
    const auto left = row.timer.due - now;
    if (left <= 0)
      return false;
    if (offset != y) {
      auto* transform = rect.Get<unity::RectTransform>();
      if (!unity::Alive(transform))
        return false;
      if (PlaceFleetLabel(transform, {.5f, 1}, {.5f, 0}, {108, 28}, {0, y}))
        offset = y;
    }
    if (now >= next) {
      auto* text = label.Get<unity::TMP_Text>();
      if (!unity::Alive(text))
        return false;
      const auto seconds = system_buffs::AbilitySeconds(left);
      caption.Write(*text, seconds, " ");
      next = now + NextChange(left, caption.seconds == seconds && offset == y);
    }
    if (offset != y)
      next = std::min(next, now + NextChange(left, false));
    return true;
  }
};

struct Stack {
  Identity          owner;
  il2cpp::GcHandle  body;
  std::vector<Line> lines;
  float             bottom{};
  bool              bound{};

  void Clear()
  {
    for (auto& line : lines)
      line.Destroy();
    lines.clear();
  }

  bool Bind(const std::vector<Row>& rows, float y, bool logging)
  {
    const auto matches = [](const Row& row, const Line& line) {
      return row.SameIcon(line.row) && unity::Alive(line.label.Get());
    };
    const bool same = std::ranges::equal(rows, lines, matches);
    if (!same) {
      // Effect and cooldown notifications can arrive separately. Keep the
      // other row and any in-flight native asset request when that happens.
      std::vector<Line> previous;
      previous.swap(lines);
      lines.reserve(rows.size());
      auto* parent = body.Get<unity::Transform>();
      auto* object = parent->gameObject();
      auto* donor  = object ? object->GetComponentInChildren<unity::TextMeshProUGUI>() : nullptr;
      auto  font   = il2cpp::GcHandle::Strong(donor ? donor->font() : nullptr);
      for (const auto& row : rows) {
        auto prior = std::ranges::find_if(previous, [&](const Line& line) { return matches(row, line); });
        if (prior != previous.end()) {
          lines.push_back(std::move(*prior));
          lines.back().row = row;
          continue;
        }
        auto& line = lines.emplace_back();
        line.row   = row;
        if (!line.Create(parent, font.Get<il2cpp::Object>())) {
          line.Destroy();
          lines.pop_back();
        }
      }
      for (auto& old : previous)
        old.Destroy();
    }
    for (size_t i = 0; i < lines.size(); ++i) {
      if (same)
        lines[i].row = rows[i];
      lines[i].next = 0;
      if (logging)
        lines[i].ReportIcon(owner.slot);
    }
    if (logging && (!same || bottom != y))
      spdlog::info("[DockTimers] dock={} rows={} bottom={} rebuilt={}", char('A' + owner.slot), lines.size(), y, !same);
    bottom = y;
    bound  = !lines.empty();
    return lines.size() == rows.size();
  }
};

class Hud
{
  using Clock = std::chrono::steady_clock;
  using Ticks = std::chrono::duration<int64_t, std::ratio<1, 10'000'000>>;
  std::vector<Stack> stacks;
  Clock::time_point  epoch{}, wake{Clock::time_point::max()};
  int64_t            server{};

public:
  void Clear()
  {
    for (auto& stack : stacks)
      stack.Clear();
    stacks.clear();
    wake = Clock::time_point::max();
  }

  // Reconcile only on a model or fleet bar change. Each live view must
  // still own exactly the slot, fleet and ship that supplied the deadline.
  bool Sync(const std::vector<Dock>& docks, Options options, int64_t now, auto identify)
  {
    if (!options.Visible() || !now) {
      Clear();
      return true;
    }
    epoch  = Clock::now();
    server = now;
    for (auto& stack : stacks)
      stack.bound = false;
    bool   complete = true;
    size_t wanted   = 0;
    for (const auto& dock : docks)
      VisitRows(dock, options, now, [&](Kind, const Entry&) { ++wanted; });
    if (wanted) {
      auto   tiles    = FleetTiles(complete);
      size_t rendered = 0;
      for (auto& tile : tiles) {
        auto* body = tile.body.Get<unity::Transform>();
        if (!unity::Alive(body))
          continue;
        auto*      fleet = tile.fleet.Get<FleetPlayerData>();
        const auto owner = identify(fleet);
        if (!owner) {
          // An empty slot is normal. A live ship whose ID couldn't be
          // verified needs another layout attempt, never a guessed binding.
          const auto occupied = fleet->TryCall<"get_HasShip", bool()>();
          if (!occupied || occupied.value)
            complete = false;
          continue;
        }
        const auto dock = std::ranges::find(docks, *owner, &Dock::owner);
        if (dock == docks.end())
          continue;
        const auto rows = Rows(*dock, options, now);
        if (rows.empty())
          continue;
        auto it = std::ranges::find_if(
            stacks, [&](const Stack& stack) { return stack.body.Get() == body && stack.owner == *owner; });
        if (it == stacks.end()) {
          auto& added = stacks.emplace_back();
          added.body  = std::move(tile.body);
          added.owner = *owner;
          it          = stacks.end() - 1;
        }
        auto clearance = Clearance::Timer;
        if (options.opc && tile.opc) {
          clearance = Clearance::Opc;
        } else {
          // Only a confirmed idle ship can give up its travel timer space.
          const auto state = fleet->TryCall<"get_CurrentState", FleetState>();
          if (!state)
            complete = false;
          else if (state.value == FleetState::IdleInSpace)
            clearance = Clearance::Idle;
        }
        complete &= it->Bind(rows, Bottom(tile.selected, clearance), options.diagnostics);
        rendered += it->lines.size();
      }
      if (options.diagnostics && rendered != wanted)
        spdlog::info("[DockTimers] tiles={} expected_rows={} mounted={}", tiles.size(), wanted, rendered);
    }
    std::erase_if(stacks, [](Stack& s) {
      if (!s.bound)
        s.Clear();
      return !s.bound;
    });
    wake = epoch;
    return complete;
  }

  // This path only knows about visible labels and copied deadlines. Expiry
  // closes gaps locally even if the service sends its notification later.
  void Advance()
  {
    if (stacks.empty() || Clock::now() < wake)
      return;
    const auto now = server + std::chrono::duration_cast<Ticks>(Clock::now() - epoch).count();
    wake           = Clock::time_point::max();
    for (auto& s : stacks) {
      auto y = s.bottom;
      std::erase_if(s.lines, [&](Line& line) {
        if (!line.Paint(now, y)) {
          line.Destroy();
          return true;
        }
        y += 30.f;
        wake = std::min(wake, epoch + std::chrono::ceil<Clock::duration>(Ticks(line.next - server)));
        return false;
      });
    }
    std::erase_if(stacks, [](const Stack& stack) { return stack.lines.empty(); });
  }
};
} // namespace dock_timer

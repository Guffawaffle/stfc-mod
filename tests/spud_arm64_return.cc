// Test emission without mapping or executing any ARM64 code. The addresses
// passed to the emitter put the return inside or outside the direct B range.
#include "detour/chain.h"
#include "detour/detour_impl.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <span>

namespace
{
bool returns_through(std::span<const uint8_t> bytes, uintptr_t continuation, unsigned reg)
{
  for (size_t offset = 0; offset + 8 <= bytes.size(); offset += 4) {
    uint32_t load = 0, branch = 0;
    std::memcpy(&load, bytes.data() + offset, 4);
    std::memcpy(&branch, bytes.data() + offset + 4, 4);
    if ((load & 0xFF00001Fu) != (0x58000000u | reg) || branch != (0xD61F0000u | (reg << 5)))
      continue;
    const auto literal = offset + 4 * ((load >> 5) & 0x7FFFFu);
    if (literal + 8 > bytes.size())
      return false;
    uint64_t destination = 0;
    std::memcpy(&destination, bytes.data() + literal, 8);
    return destination == continuation;
  }
  return false;
}

bool check_return(const auto& body, unsigned reg, size_t load_word, std::initializer_list<uint32_t> unsafe_first,
                  std::initializer_list<uint32_t> unsafe_load = {})
{
  using namespace spud::detail::arm64;
  auto       code    = body;
  const auto address = reinterpret_cast<uintptr_t>(code.data());
  for (const size_t patch : {4, 16}) {
    const auto [source, extent] = collect_relocations(address, patch, {}, sizeof(code));
    if (extent != patch)
      return false;
    const auto                     continuation = address + extent;
    const std::span<const uint8_t> prologue{reinterpret_cast<const uint8_t*>(address), extent};
    const auto                     emit_at = [&](uintptr_t position, const auto& snapshot, bool sizing = false) {
      return create_trampoline(position, continuation, prologue, snapshot, sizing, false);
    };
    const auto nearby  = emit_at(address + (64u << 10), source);
    const auto distant = address + (256u << 20);
    const auto emitted = emit_at(distant, source);
    // These nearby copies have no expansion. Their final B goes back exactly 64 KiB.
    if (nearby.data.size() != extent + 4 || nearby.continuation_bytes != 0)
      return false;
    uint32_t branch = 0;
    std::memcpy(&branch, nearby.data.data() + extent, sizeof(branch));
    const size_t proof_size = reg == 8 ? (load_word + 1) * sizeof(uint32_t) - extent : 0;
    if (branch != 0x17FFC000u || !returns_through(emitted.data, continuation, reg)
        || emitted.continuation_bytes != proof_size || emitted.data.size() > emit_at(0, source, true).data.size())
      return false;

    // Recheck the entire proof on relink, but never restore more than the landing.
    spud::detail::hook_anchor anchor;
    anchor.target   = address;
    anchor.required = extent;
    anchor.landing.resize(patch);
    if (!anchor.save_source(source, emitted.continuation_bytes) || anchor.saved_landing().size() != patch
        || anchor.saved_bytes.size() != patch + proof_size
        || std::memcmp(anchor.saved_bytes.data(), code.data(), anchor.saved_bytes.size()) != 0)
      return false;

    // Neither a truncated snapshot nor an unsafe one can borrow a valid overwrite from live memory.
    auto truncated = source;
    truncated.source_bytes.resize(load_word * sizeof(uint32_t));
    if (!emit_at(distant, truncated).data.empty())
      return false;
    if (reg == 8 && anchor.save_source(truncated, emitted.continuation_bytes))
      return false;
    const auto refused = [&](size_t word, uint32_t replacement) {
      code[word]                         = replacement;
      const auto [unsafe, unsafe_extent] = collect_relocations(address, patch, {}, sizeof(code));
      const bool rejected                = unsafe_extent == patch && emit_at(distant, unsafe).data.empty();
      code                               = body;
      return rejected && emit_at(distant, unsafe).data.empty();
    };
    for (const auto first : unsafe_first)
      if (!refused(extent / sizeof(uint32_t), first))
        return false;
    for (const auto load : unsafe_load)
      if (!refused(load_word, load))
        return false;
  }
  return true;
}
} // namespace

int main()
{
  // Frame setup, pointer load, indirect dispatch. Reject a read of X0, an X0-based load and a branch.
  constexpr std::array<uint32_t, 8> pointer{
      0xA9BE4FF4u, 0xA9017BFDu, 0x910043FDu, 0xB0000013u, 0xF9401260u, 0xA9417BFDu, 0xA8C24FF4u, 0xD61F0000u,
  };
  if (!check_return(pointer, 0, 4, {0xAA0003E1u, 0xF9400000u, 0x14000001u}))
    return 1;

  // A short frame leaves just ADRP X20 and LDRB W8,[X20,#7] after the wide patch. BR X3
  // prevents either IP register from being proved dead.
  constexpr std::array<uint32_t, 9> small{
      0xA9BE4FF4u, 0xA9017BFDu, 0x910043FDu, 0xAA0003F3u, 0xB0000014u,
      0x39401E88u, 0xA9417BFDu, 0xA8C24FF4u, 0xD61F0060u,
  };
  if (!check_return(small, 8, 5, {}))
    return 2;

  // Nine words from the short continuation through LDRB W8,[X21,#3]. The argument moves
  // and frame saves leave X8 alone. Both widths resume at a stack pair store.
  constexpr std::array<uint32_t, 16> large{
      0xA9BB67FAu, 0xA9015FF8u, 0xA90257F6u, 0xA9034FF4u, 0xA9047BFDu, 0x910103FDu, 0xAA0103F4u, 0xAA0003F3u,
      0xB0000015u, 0x39400EA8u, 0xA9447BFDu, 0xA9434FF4u, 0xA94257F6u, 0xA9415FF8u, 0xA8C567FAu, 0xD61F0040u,
  };
  // Save X8 in either slot, read W8 or branch before the load. Reject loads using X8 or
  // the wrong page register, a different destination, and a byte store instead of a load.
  if (!check_return(large, 8, 9, {0xA9014FE8u, 0xA90123F4u, 0x2A0803E0u, 0x14000001u},
                    {0x39400108u, 0x39400288u, 0x394002A9u, 0x390002A8u}))
    return 3;
  std::puts("ARM64 trampoline return: near and far emission, continuation target and live-register refusals passed");
}

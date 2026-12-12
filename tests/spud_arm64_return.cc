// Test emission without mapping or executing any ARM64 code. The addresses
// passed to the emitter put the return inside or outside the direct B range.
#include "detour/detour_impl.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>

namespace
{
bool returns_through_x0(std::span<const uint8_t> bytes, uintptr_t continuation)
{
  for (size_t offset = 0; offset + 8 <= bytes.size(); offset += 4) {
    uint32_t load = 0, branch = 0;
    std::memcpy(&load, bytes.data() + offset, 4);
    std::memcpy(&branch, bytes.data() + offset + 4, 4);
    if ((load & 0xFF00001Fu) != 0x58000000u || branch != 0xD61F0000u) continue;
    const auto literal = offset + 4 * ((load >> 5) & 0x7FFFFu);
    if (literal + 8 > bytes.size()) return false;
    uint64_t destination = 0;
    std::memcpy(&destination, bytes.data() + literal, 8);
    return destination == continuation;
  }
  return false;
}
} // namespace

int main()
{
  using namespace spud::detail::arm64;
  // Standard frame setup followed by a pointer load and an indirect dispatch.
  // The page-relative address points beyond the copied instructions.
  constexpr std::array<uint32_t, 8> body{
      0xA9BE4FF4u, 0xA9017BFDu, 0x910043FDu, 0xB0000013u,
      0xF9401260u, 0xA9417BFDu, 0xA8C24FF4u, 0xD61F0000u,
  };
  auto code = body;
  const auto address = reinterpret_cast<uintptr_t>(code.data());
  for (const size_t patch : {4, 16}) {
    const auto [source, extent] = collect_relocations(address, patch, {}, sizeof(code));
    if (extent != patch) return 1;
    const auto continuation = address + extent;
    const std::span<const uint8_t> prologue{reinterpret_cast<const uint8_t*>(address), extent};
    const auto emit_at = [&](uintptr_t position, const auto& snapshot, bool sizing = false) {
      return create_trampoline(position, continuation, prologue, snapshot, sizing, false).data;
    };
    const auto nearby = emit_at(address + (64u << 10), source);
    const auto distant = address + (256u << 20);
    const auto emitted = emit_at(distant, source);
    if (nearby.empty() || !returns_through_x0(emitted, continuation)
        || emitted.size() > emit_at(0, source, true).size()) return 2;

    // Reject reading X0, using X0 as the load's base, and branching before
    // the overwrite. These words are beyond the bytes the trampoline copies.
    for (const uint32_t first : {0xAA0003E1u, 0xF9400000u, 0x14000001u}) {
      code = body;
      code[extent / sizeof(uint32_t)] = first;
      const auto [unsafe, unsafe_extent] = collect_relocations(address, patch, {}, sizeof(code));
      if (unsafe_extent != patch || !emit_at(distant, unsafe).empty()) return 3;
      // A live overwrite is not proof if it is absent from the captured bytes.
      code = body;
      if (!emit_at(distant, unsafe).empty()) return 4;
    }
  }
  std::puts("ARM64 trampoline return: near and far emission, continuation target and live-register refusals passed");
}

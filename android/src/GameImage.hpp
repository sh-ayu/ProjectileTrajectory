#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace pearl::android::abi {
// Bedrock 1.26.71.1 Google Play arm64-v8a, from split_config.arm64_v8a.apk.
// RVAs are valid only for this GNU build ID, and every entry must also have
// these original instructions and be in a readable/executable PT_LOAD.
inline constexpr std::array<std::uint8_t, 20> buildId{
    0xfe, 0x42, 0xaf, 0x05, 0x77, 0x97, 0x17, 0x40, 0xc9, 0x2f,
    0xf1, 0x8c, 0xd3, 0x29, 0x78, 0xef, 0x42, 0x87, 0xd8, 0x24
};
enum Id : std::size_t {
    Tick, RenderLevel, Fov, Perspective, Finish, Fill, FullClip, CarriedItem, DescriptionId,
    Chunk, Solid, Count
};
struct Entry { Id id; std::uintptr_t rva; std::uint64_t first; };
inline constexpr std::array<Entry, Count> entries{{
    {Tick,          0x0a4f8d0c, 0xa9017bfdfc190fe8},
    {RenderLevel,   0x0ad69980, 0xfd00abeed10783ff},
    {Fov,           0x0ad937a4, 0x6d00a3e9fc1c0fea},
    {Perspective,   0x07d6570c, 0x910003fda9bf7bfd},
    {Finish,        0x0acf1d14, 0xa90167faa9bb7bfd},
    {Fill,          0x0acf1a04, 0xfd0013e8d10183ff},
    {FullClip,      0x0acf2558, 0xa9027bfdd10103ff},
    {CarriedItem,   0x0fc375f4, 0x17fb2c5cf942d400},
    {DescriptionId, 0x0ffec8f8, 0xd65f03c091024000},
    {Chunk,         0x0fcc4eb8, 0xa9027bfdd10143ff},
    {Solid,         0x0fcc7ea0, 0xb9400823f9400009},
}};
static_assert(sizeof(std::uintptr_t) == 8);
} // namespace pearl::android::abi

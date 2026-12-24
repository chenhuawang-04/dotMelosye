#pragma once

#include "MelosyneFormat/Core/Types.hpp"

#include <type_traits>

namespace Melosyne::Format::Motion {

using Format::StringRef;
using Format::TagEntry;

struct Vec2 {
    F32 x{0.0f};
    F32 y{0.0f};

    [[nodiscard]] constexpr bool operator==(const Vec2& other_) const noexcept = default;
};
static_assert(sizeof(Vec2) == 8u && std::is_trivially_copyable_v<Vec2>);

struct RectU32 {
    U32 x{0u};
    U32 y{0u};
    U32 width{0u};
    U32 height{0u};

    [[nodiscard]] constexpr bool operator==(const RectU32& other_) const noexcept = default;
};
static_assert(sizeof(RectU32) == 16u && std::is_trivially_copyable_v<RectU32>);

struct Aabb2 {
    F32 min_x{0.0f};
    F32 min_y{0.0f};
    F32 max_x{0.0f};
    F32 max_y{0.0f};

    [[nodiscard]] constexpr bool operator==(const Aabb2& other_) const noexcept = default;
};
static_assert(sizeof(Aabb2) == 16u && std::is_trivially_copyable_v<Aabb2>);

struct ColorRgba8 {
    U8 r{255u};
    U8 g{255u};
    U8 b{255u};
    U8 a{255u};

    [[nodiscard]] constexpr bool operator==(const ColorRgba8& other_) const noexcept = default;
};
static_assert(sizeof(ColorRgba8) == 4u && std::is_trivially_copyable_v<ColorRgba8>);

enum class CoordinateOrigin2D : U8 {
    TopLeftYDown  = 0,
    BottomLeftYUp = 1,
};

enum class BlendMode2D : U8 {
    Normal   = 0,
    Additive = 1,
    Multiply = 2,
    Screen   = 3,
    Overlay  = 4,
    Darken   = 5,
    Lighten  = 6,
    Erase    = 7,
};

enum class FlipFlags : U8 {
    None        = 0u,
    FlipX       = 1u << 0u,
    FlipY       = 1u << 1u,
    Rotate90Cw  = 1u << 2u,
    Rotate180   = 1u << 3u,
    Rotate270Cw = 1u << 4u,
};

enum class LoopMode : U8 {
    Once            = 0,
    Forward         = 1,
    Reverse         = 2,
    PingPong        = 3,
    PingPongReverse = 4,
};

enum class BoxShape2D : U8 {
    Rect         = 0,
    OrientedRect = 1,
    Circle       = 2,
    Capsule      = 3,
    Point        = 4,
};

enum class BoxCategory2D : U8 {
    Generic = 0,
    Hitbox  = 1,
    Hurtbox = 2,
    Pushbox = 3,
    Grabbox = 4,
    Trigger = 5,
    Socket  = 6,
};

enum class SourceSpriteAnimCodec : U16 {
    Unknown         = 0,
    Aseprite        = 1,
    SpriteSheetGrid = 2,
    TexturePacker   = 3,
    Gif             = 4,
    Apng            = 5,
    WebpAnim        = 6,
    Psd             = 7,
    Tiled           = 8,
    ImageSequence   = 9,
    Custom          = 10,
};

} // namespace Melosyne::Format::Motion

namespace Melosyne::Format {

template <>
struct EnableBitmaskOperators<Motion::FlipFlags> : std::true_type {};

} // namespace Melosyne::Format

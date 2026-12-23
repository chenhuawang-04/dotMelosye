#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace Melosyne::Format {

using I8    = std::int8_t;
using I16   = std::int16_t;
using I32   = std::int32_t;
using I64   = std::int64_t;
using U8    = std::uint8_t;
using U16   = std::uint16_t;
using U32   = std::uint32_t;
using U64   = std::uint64_t;
using F32   = float;
using F64   = double;
using USize = std::size_t;
using Byte  = std::byte;

using Hash256 = std::array<U8, 32>;
using FourCc  = U32;

struct StringRef {
    U32 offset{0u};
    U32 length{0u};
};
static_assert(sizeof(StringRef) == 8u && std::is_trivially_copyable_v<StringRef>);

struct TagEntry {
    StringRef key{};
    StringRef value{};
};
static_assert(sizeof(TagEntry) == 16u && std::is_trivially_copyable_v<TagEntry>);

template <typename EnumT>
struct EnableBitmaskOperators : std::false_type {};

template <typename EnumT>
inline constexpr bool kEnableBitmaskOperators = EnableBitmaskOperators<EnumT>::value;

template <typename EnumT>
concept BitmaskEnum = std::is_enum_v<EnumT> && kEnableBitmaskOperators<EnumT>;

template <BitmaskEnum EnumT>
[[nodiscard]] constexpr EnumT operator|(EnumT lhs_, EnumT rhs_) noexcept {
    return static_cast<EnumT>(std::to_underlying(lhs_) | std::to_underlying(rhs_));
}

template <BitmaskEnum EnumT>
[[nodiscard]] constexpr EnumT operator&(EnumT lhs_, EnumT rhs_) noexcept {
    return static_cast<EnumT>(std::to_underlying(lhs_) & std::to_underlying(rhs_));
}

template <BitmaskEnum EnumT>
[[nodiscard]] constexpr EnumT operator^(EnumT lhs_, EnumT rhs_) noexcept {
    return static_cast<EnumT>(std::to_underlying(lhs_) ^ std::to_underlying(rhs_));
}

template <BitmaskEnum EnumT>
[[nodiscard]] constexpr EnumT operator~(EnumT value_) noexcept {
    return static_cast<EnumT>(~std::to_underlying(value_));
}

template <BitmaskEnum EnumT>
constexpr EnumT& operator|=(EnumT& lhs_, EnumT rhs_) noexcept {
    lhs_ = lhs_ | rhs_;
    return lhs_;
}

template <BitmaskEnum EnumT>
constexpr EnumT& operator&=(EnumT& lhs_, EnumT rhs_) noexcept {
    lhs_ = lhs_ & rhs_;
    return lhs_;
}

template <BitmaskEnum EnumT>
constexpr EnumT& operator^=(EnumT& lhs_, EnumT rhs_) noexcept {
    lhs_ = lhs_ ^ rhs_;
    return lhs_;
}

template <BitmaskEnum EnumT>
[[nodiscard]] constexpr bool hasFlag(EnumT value_, EnumT flag_) noexcept {
    const auto mask = std::to_underlying(flag_);
    return (std::to_underlying(value_) & mask) == mask && mask != 0;
}

template <BitmaskEnum EnumT>
[[nodiscard]] constexpr bool hasAnyFlag(EnumT value_, EnumT flags_) noexcept {
    return (std::to_underlying(value_) & std::to_underlying(flags_)) != 0;
}

} // namespace Melosyne::Format

#pragma once

#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Core/Types.hpp"

#include <array>
#include <bit>
#include <concepts>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>

namespace Melosyne::Format {

[[nodiscard]] constexpr FourCc makeFourCc(char a_, char b_, char c_, char d_) noexcept {
    return static_cast<FourCc>(static_cast<U8>(a_)) |
           (static_cast<FourCc>(static_cast<U8>(b_)) << 8u) |
           (static_cast<FourCc>(static_cast<U8>(c_)) << 16u) |
           (static_cast<FourCc>(static_cast<U8>(d_)) << 24u);
}

[[nodiscard]] constexpr bool isPowerOfTwo(U64 value_) noexcept {
    return std::has_single_bit(value_);
}

[[nodiscard]] constexpr bool isAligned(U64 value_, U64 alignment_) noexcept {
    return isPowerOfTwo(alignment_) && ((value_ & (alignment_ - 1u)) == 0u);
}

[[nodiscard]] constexpr std::optional<U64> checkedAdd(U64 lhs_, U64 rhs_) noexcept {
    if (lhs_ > std::numeric_limits<U64>::max() - rhs_) {
        return std::nullopt;
    }
    return lhs_ + rhs_;
}

[[nodiscard]] constexpr std::optional<U64> checkedMul(U64 lhs_, U64 rhs_) noexcept {
    if (lhs_ != 0u && rhs_ > std::numeric_limits<U64>::max() / lhs_) {
        return std::nullopt;
    }
    return lhs_ * rhs_;
}

[[nodiscard]] constexpr std::optional<U64> alignUp(U64 value_, U64 alignment_) noexcept {
    if (!isPowerOfTwo(alignment_)) {
        return std::nullopt;
    }
    const auto mask = alignment_ - 1u;
    const auto added = checkedAdd(value_, mask);
    if (!added.has_value()) {
        return std::nullopt;
    }
    return *added & ~mask;
}

template <std::integral ValueT>
[[nodiscard]] constexpr ValueT fromLittleEndian(ValueT value_) noexcept {
    if constexpr (std::endian::native == std::endian::little || sizeof(ValueT) == 1) {
        return value_;
    } else {
        return std::byteswap(value_);
    }
}

template <std::integral ValueT>
[[nodiscard]] constexpr ValueT toLittleEndian(ValueT value_) noexcept {
    return fromLittleEndian(value_);
}

template <typename PodT>
    requires std::is_trivially_copyable_v<PodT>
[[nodiscard]] inline Result<PodT> readPod(std::span<const Byte> bytes_, U64 offset_) {
    const auto end = checkedAdd(offset_, sizeof(PodT));
    if (!end.has_value() || *end > bytes_.size()) {
        return makeError(FormatErrorCode::BufferTooSmall, "Out-of-bounds POD read");
    }
    PodT value{};
    std::memcpy(&value, bytes_.data() + static_cast<USize>(offset_), sizeof(PodT));
    return value;
}

template <typename PodT>
    requires std::is_trivially_copyable_v<PodT>
[[nodiscard]] inline Result<void> writePod(
    std::span<Byte> bytes_,
    U64 offset_,
    const PodT& value_
) {
    const auto end = checkedAdd(offset_, sizeof(PodT));
    if (!end.has_value() || *end > bytes_.size()) {
        return makeError(FormatErrorCode::BufferTooSmall, "Out-of-bounds POD write");
    }
    std::memcpy(bytes_.data() + static_cast<USize>(offset_), &value_, sizeof(PodT));
    return {};
}

[[nodiscard]] inline Result<std::span<const Byte>> sliceBytes(
    std::span<const Byte> bytes_,
    U64 offset_,
    U64 size_
) {
    const auto end = checkedAdd(offset_, size_);
    if (!end.has_value() || *end > bytes_.size()) {
        return makeError(FormatErrorCode::OutOfRange, "Byte slice exceeds buffer bounds");
    }
    return bytes_.subspan(static_cast<USize>(offset_), static_cast<USize>(size_));
}

[[nodiscard]] U32 computeCrc32c(std::span<const Byte> bytes_, U32 seed_ = 0u) noexcept;

} // namespace Melosyne::Format

#include "MelosyneFormat/Core/Binary.hpp"

#include <array>

namespace Melosyne::Format {
namespace detail {

inline constexpr U32 kCrc32cPolynomial = 0x82F63B78u;

[[nodiscard]] constexpr std::array<U32, 256> buildCrc32cTable() noexcept {
    std::array<U32, 256> table{};
    for (U32 index = 0; index < 256u; ++index) {
        U32 crc = index;
        for (U32 bit = 0; bit < 8u; ++bit) {
            if ((crc & 1u) != 0u) {
                crc = (crc >> 1u) ^ kCrc32cPolynomial;
            } else {
                crc >>= 1u;
            }
        }
        table[index] = crc;
    }
    return table;
}

inline constexpr auto kCrc32cTable = buildCrc32cTable();

} // namespace detail

U32 computeCrc32c(std::span<const Byte> bytes_, U32 seed_) noexcept {
    U32 crc = ~seed_;
    for (const Byte byte_value : bytes_) {
        const auto value = static_cast<U8>(byte_value);
        crc = detail::kCrc32cTable[(crc ^ value) & 0xFFu] ^ (crc >> 8u);
    }
    return ~crc;
}

} // namespace Melosyne::Format

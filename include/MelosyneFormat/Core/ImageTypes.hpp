#pragma once

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/Types.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>

#if defined(__has_include)
#if __has_include(<mdspan>)
#include <mdspan>
#endif
#endif

namespace Melosyne::Format::Image {

using Format::StringRef;
using Format::TagEntry;

enum class ChannelDataType : U8 {
    Unknown = 0,
    Unorm8  = 1,
    Snorm8  = 2,
    Uint8   = 3,
    Unorm16 = 4,
    Snorm16 = 5,
    Uint16  = 6,
    Float16 = 7,
    Float32 = 8,
    Uint32  = 9,
};

enum class PixelFormat : U16 {
    Unknown     = 0,
    R8Unorm     = 1,
    Rg8Unorm    = 2,
    Rgb8Unorm   = 3,
    Rgba8Unorm  = 4,
    R8Snorm     = 5,
    Rg8Snorm    = 6,
    Rgba8Snorm  = 7,
    R8Uint      = 8,
    Rg8Uint     = 9,
    Rgba8Uint   = 10,
    R16Unorm    = 11,
    Rg16Unorm   = 12,
    Rgb16Unorm  = 13,
    Rgba16Unorm = 14,
    R16Snorm    = 15,
    Rg16Snorm   = 16,
    Rgba16Snorm = 17,
    R16Uint     = 18,
    Rg16Uint    = 19,
    Rgba16Uint  = 20,
    R16Float    = 21,
    Rg16Float   = 22,
    Rgb16Float  = 23,
    Rgba16Float = 24,
    R32Float    = 25,
    Rg32Float   = 26,
    Rgb32Float  = 27,
    Rgba32Float = 28,
    R32Uint     = 29,
    Rg32Uint    = 30,
    Rgba32Uint  = 31,
};

[[nodiscard]] constexpr ChannelDataType channelDataType(PixelFormat format_) noexcept {
    switch (format_) {
        case PixelFormat::R8Unorm:
        case PixelFormat::Rg8Unorm:
        case PixelFormat::Rgb8Unorm:
        case PixelFormat::Rgba8Unorm:  return ChannelDataType::Unorm8;
        case PixelFormat::R8Snorm:
        case PixelFormat::Rg8Snorm:
        case PixelFormat::Rgba8Snorm:  return ChannelDataType::Snorm8;
        case PixelFormat::R8Uint:
        case PixelFormat::Rg8Uint:
        case PixelFormat::Rgba8Uint:   return ChannelDataType::Uint8;
        case PixelFormat::R16Unorm:
        case PixelFormat::Rg16Unorm:
        case PixelFormat::Rgb16Unorm:
        case PixelFormat::Rgba16Unorm: return ChannelDataType::Unorm16;
        case PixelFormat::R16Snorm:
        case PixelFormat::Rg16Snorm:
        case PixelFormat::Rgba16Snorm: return ChannelDataType::Snorm16;
        case PixelFormat::R16Uint:
        case PixelFormat::Rg16Uint:
        case PixelFormat::Rgba16Uint:  return ChannelDataType::Uint16;
        case PixelFormat::R16Float:
        case PixelFormat::Rg16Float:
        case PixelFormat::Rgb16Float:
        case PixelFormat::Rgba16Float: return ChannelDataType::Float16;
        case PixelFormat::R32Float:
        case PixelFormat::Rg32Float:
        case PixelFormat::Rgb32Float:
        case PixelFormat::Rgba32Float: return ChannelDataType::Float32;
        case PixelFormat::R32Uint:
        case PixelFormat::Rg32Uint:
        case PixelFormat::Rgba32Uint:  return ChannelDataType::Uint32;
        case PixelFormat::Unknown:
        default:                       return ChannelDataType::Unknown;
    }
}

[[nodiscard]] constexpr U8 channelCount(PixelFormat format_) noexcept {
    switch (format_) {
        case PixelFormat::R8Unorm:
        case PixelFormat::R8Snorm:
        case PixelFormat::R8Uint:
        case PixelFormat::R16Unorm:
        case PixelFormat::R16Snorm:
        case PixelFormat::R16Uint:
        case PixelFormat::R16Float:
        case PixelFormat::R32Float:
        case PixelFormat::R32Uint:     return 1u;
        case PixelFormat::Rg8Unorm:
        case PixelFormat::Rg8Snorm:
        case PixelFormat::Rg8Uint:
        case PixelFormat::Rg16Unorm:
        case PixelFormat::Rg16Snorm:
        case PixelFormat::Rg16Uint:
        case PixelFormat::Rg16Float:
        case PixelFormat::Rg32Float:
        case PixelFormat::Rg32Uint:    return 2u;
        case PixelFormat::Rgb8Unorm:
        case PixelFormat::Rgb16Unorm:
        case PixelFormat::Rgb16Float:
        case PixelFormat::Rgb32Float:  return 3u;
        case PixelFormat::Rgba8Unorm:
        case PixelFormat::Rgba8Snorm:
        case PixelFormat::Rgba8Uint:
        case PixelFormat::Rgba16Unorm:
        case PixelFormat::Rgba16Snorm:
        case PixelFormat::Rgba16Uint:
        case PixelFormat::Rgba16Float:
        case PixelFormat::Rgba32Float:
        case PixelFormat::Rgba32Uint:  return 4u;
        case PixelFormat::Unknown:
        default:                       return 0u;
    }
}

[[nodiscard]] constexpr U8 bytesPerChannel(ChannelDataType data_type_) noexcept {
    switch (data_type_) {
        case ChannelDataType::Unorm8:
        case ChannelDataType::Snorm8:
        case ChannelDataType::Uint8:   return 1u;
        case ChannelDataType::Unorm16:
        case ChannelDataType::Snorm16:
        case ChannelDataType::Uint16:
        case ChannelDataType::Float16: return 2u;
        case ChannelDataType::Float32:
        case ChannelDataType::Uint32:  return 4u;
        case ChannelDataType::Unknown:
        default:                       return 0u;
    }
}

[[nodiscard]] constexpr U32 bytesPerPixel(PixelFormat format_) noexcept {
    return static_cast<U32>(channelCount(format_)) *
           static_cast<U32>(bytesPerChannel(channelDataType(format_)));
}

[[nodiscard]] constexpr bool isFloatingPoint(PixelFormat format_) noexcept {
    const auto data_type = channelDataType(format_);
    return data_type == ChannelDataType::Float16 || data_type == ChannelDataType::Float32;
}

[[nodiscard]] constexpr bool isSignedNormalized(PixelFormat format_) noexcept {
    const auto data_type = channelDataType(format_);
    return data_type == ChannelDataType::Snorm8 || data_type == ChannelDataType::Snorm16;
}

[[nodiscard]] constexpr bool isUnsignedNormalized(PixelFormat format_) noexcept {
    const auto data_type = channelDataType(format_);
    return data_type == ChannelDataType::Unorm8 || data_type == ChannelDataType::Unorm16;
}

[[nodiscard]] constexpr bool isIntegerFormat(PixelFormat format_) noexcept {
    const auto data_type = channelDataType(format_);
    return data_type == ChannelDataType::Uint8 ||
           data_type == ChannelDataType::Uint16 ||
           data_type == ChannelDataType::Uint32;
}

enum class ChannelSemantic : U8 {
    Unused           = 0,
    Red              = 1,
    Green            = 2,
    Blue             = 3,
    Alpha            = 4,
    Luminance        = 5,
    NormalX          = 6,
    NormalY          = 7,
    NormalZ          = 8,
    Height           = 9,
    Roughness        = 10,
    Metallic         = 11,
    AmbientOcclusion = 12,
    Mask             = 13,
    Custom           = 14,
};

enum class ImageDimension : U8 {
    Unknown    = 0,
    Dim1D      = 1,
    Dim2D      = 2,
    Dim3D      = 3,
    Cube       = 4,
    Dim2DArray = 5,
    CubeArray  = 6,
};

enum class ColorPrimaries : U8 {
    Unknown           = 0,
    UnspecifiedLinear = 1,
    Bt709             = 2,
    DisplayP3         = 3,
    Bt2020            = 4,
    AcesCg            = 5,
    Aces2065          = 6,
    AdobeRgb          = 7,
    Custom            = 8,
};

enum class TransferFunction : U8 {
    Unknown     = 0,
    Linear      = 1,
    Srgb        = 2,
    Gamma22     = 3,
    PqSt2084    = 4,
    Hlg         = 5,
    CustomGamma = 6,
};

enum class AlphaMode : U8 {
    Opaque        = 0,
    Straight      = 1,
    Premultiplied = 2,
    ChannelData   = 3,
};

enum class PixelSemantic : U8 {
    GenericColor        = 0,
    Albedo              = 1,
    NormalMapTangent    = 2,
    NormalMapObject     = 3,
    PbrOrm              = 4,
    HeightDisplacement  = 5,
    EmissiveHdr         = 6,
    EnvironmentMap      = 7,
    UiSprite            = 8,
    SignedDistanceField = 9,
    LookupTable         = 10,
    DataMask            = 11,
};

enum class NormalConvention : U8 {
    Unspecified   = 0,
    OpenGlPlusY   = 1,
    DirectXMinusY = 2,
};

enum class SourceImageCodec : U16 {
    Unknown     = 0,
    Png         = 1,
    Jpeg        = 2,
    Tga         = 3,
    Bmp         = 4,
    Tiff        = 5,
    Exr         = 6,
    HdrRadiance = 7,
    Webp        = 8,
    Psd         = 9,
    Dds         = 10,
    Ktx2        = 11,
    Svg         = 12,
    Aseprite    = 13,
    PpmPfm      = 14,
    Raw         = 15,
};

enum class StorageLayout : U8 {
    Linear = 0,
    Tiled  = 1,
};

enum class PixelCompression : U8 {
    None = 0,
    Lz4  = 1,
    Zstd = 2,
};

enum class PixelFilter : U8 {
    None             = 0,
    Sub              = 1,
    Up               = 2,
    Average          = 3,
    Paeth            = 4,
    ByteShuffle      = 5,
    DeltaByteShuffle = 6,
};

struct MipExtent {
    U32 width{1u};
    U32 height{1u};
    U32 depth{1u};

    [[nodiscard]] constexpr bool operator==(const MipExtent& other_) const noexcept = default;
};

[[nodiscard]] constexpr MipExtent computeMipExtent(
    U32 width_,
    U32 height_,
    U32 depth_,
    U32 mip_level_
) noexcept {
    const auto shrink = [mip_level_](U32 dim_) noexcept -> U32 {
        if (dim_ == 0u) {
            return 0u;
        }
        if (mip_level_ >= 32u) {
            return 1u;
        }
        return std::max(1u, dim_ >> mip_level_);
    };
    return MipExtent{
        .width  = shrink(width_),
        .height = shrink(height_),
        .depth  = shrink(depth_),
    };
}

[[nodiscard]] constexpr U32 computeMaxMipLevels(
    U32 width_,
    U32 height_,
    U32 depth_ = 1u
) noexcept {
    const U32 max_dim = std::max({width_, height_, depth_});
    if (max_dim == 0u) {
        return 0u;
    }
    return static_cast<U32>(std::bit_width(max_dim));
}

[[nodiscard]] constexpr U32 subresourceIndex(
    U32 array_layer_,
    U32 face_index_,
    U32 mip_level_,
    U16 face_count_,
    U16 mip_levels_
) noexcept {
    return (array_layer_ * static_cast<U32>(face_count_) + face_index_) *
               static_cast<U32>(mip_levels_) +
           mip_level_;
}

[[nodiscard]] constexpr F32 float16ToFloat32(U16 bits_) noexcept {
    const U32 sign = static_cast<U32>(bits_ & 0x8000u) << 16u;
    const U32 exp  = static_cast<U32>((bits_ >> 10u) & 0x1Fu);
    const U32 mant = static_cast<U32>(bits_ & 0x03FFu);

    U32 out_bits = 0u;
    if (exp == 0u) {
        if (mant == 0u) {
            out_bits = sign;
        } else {
            U32 shifted_mant = mant;
            U32 exp_f32      = 113u;
            while ((shifted_mant & 0x0400u) == 0u) {
                shifted_mant <<= 1u;
                --exp_f32;
            }
            shifted_mant &= 0x03FFu;
            out_bits = sign | (exp_f32 << 23u) | (shifted_mant << 13u);
        }
    } else if (exp == 31u) {
        if (mant == 0u) {
            out_bits = sign | 0x7F800000u;
        } else {
            out_bits = sign | 0x7FC00000u | (mant << 13u);
        }
    } else {
        out_bits = sign | ((exp + 112u) << 23u) | (mant << 13u);
    }

    return std::bit_cast<F32>(out_bits);
}

[[nodiscard]] constexpr U16 float32ToFloat16(F32 value_) noexcept {
    const U32 bits = std::bit_cast<U32>(value_);
    const U16 sign = static_cast<U16>((bits >> 16u) & 0x8000u);
    const I32 exp  = static_cast<I32>((bits >> 23u) & 0xFFu) - 127;
    const U32 mant = bits & 0x007FFFFFu;

    if (exp == 128) {
        if (mant == 0u) {
            return static_cast<U16>(sign | 0x7C00u);
        }
        return static_cast<U16>(sign | 0x7E00u | static_cast<U16>(mant >> 13u));
    }

    if (exp > 15) {
        return static_cast<U16>(sign | 0x7C00u);
    }

    if (exp >= -14) {
        U32 half_exp     = static_cast<U32>(exp + 15);
        U32 rounded_mant = mant >> 13u;
        const bool round_up =
            ((mant & 0x1000u) != 0u) &&
            (((mant & 0x0FFFu) != 0u) || ((rounded_mant & 1u) != 0u));
        if (round_up) {
            ++rounded_mant;
            if (rounded_mant == 0x0400u) {
                rounded_mant = 0u;
                ++half_exp;
                if (half_exp >= 31u) {
                    return static_cast<U16>(sign | 0x7C00u);
                }
            }
        }
        return static_cast<U16>(sign | (half_exp << 10u) | rounded_mant);
    }

    if (exp >= -24) {
        const U32 full_mant = 0x00800000u | mant;
        const U32 shift     = static_cast<U32>(-14 - exp) + 13u;
        U32 half_mant       = full_mant >> shift;
        const U32 rem_mask  = (1u << shift) - 1u;
        const U32 rem       = full_mant & rem_mask;
        const U32 halfway   = 1u << (shift - 1u);
        if (rem > halfway || (rem == halfway && (half_mant & 1u) != 0u)) {
            ++half_mant;
        }
        return static_cast<U16>(sign | static_cast<U16>(half_mant));
    }

    if (exp == -25 && mant != 0u) {
        return static_cast<U16>(sign | 0x0001u);
    }

    return sign;
}

template <typename ChannelT>
concept DirectMappableChannel =
    std::same_as<ChannelT, U8> ||
    std::same_as<ChannelT, I8> ||
    std::same_as<ChannelT, U16> ||
    std::same_as<ChannelT, I16> ||
    std::same_as<ChannelT, U32> ||
    std::same_as<ChannelT, F32>;

template <DirectMappableChannel ChannelT>
[[nodiscard]] constexpr bool matchesChannelType(PixelFormat format_) noexcept {
    const auto data_type = channelDataType(format_);
    if constexpr (std::same_as<ChannelT, U8>) {
        return data_type == ChannelDataType::Unorm8 || data_type == ChannelDataType::Uint8;
    } else if constexpr (std::same_as<ChannelT, I8>) {
        return data_type == ChannelDataType::Snorm8;
    } else if constexpr (std::same_as<ChannelT, U16>) {
        return data_type == ChannelDataType::Unorm16 ||
               data_type == ChannelDataType::Uint16 ||
               data_type == ChannelDataType::Float16;
    } else if constexpr (std::same_as<ChannelT, I16>) {
        return data_type == ChannelDataType::Snorm16;
    } else if constexpr (std::same_as<ChannelT, U32>) {
        return data_type == ChannelDataType::Uint32;
    } else {
        return data_type == ChannelDataType::Float32;
    }
}

template <DirectMappableChannel ChannelT>
class StridedImageView {
public:
    StridedImageView(
        std::span<const Byte> slice_bytes_,
        USize width_,
        USize height_,
        USize channel_count_,
        USize row_pitch_
    ) noexcept
        : slice_bytes(slice_bytes_)
        , width(width_)
        , height(height_)
        , channel_count(channel_count_)
        , row_pitch(row_pitch_) {}

    [[nodiscard]] USize imageWidth() const noexcept { return width; }
    [[nodiscard]] USize imageHeight() const noexcept { return height; }
    [[nodiscard]] USize channelCount() const noexcept { return channel_count; }
    [[nodiscard]] USize rowPitch() const noexcept { return row_pitch; }
    [[nodiscard]] bool isTightlyPacked() const noexcept {
        return row_pitch == width * channel_count * sizeof(ChannelT);
    }

    [[nodiscard]] std::span<const Byte> rowBytes(USize y_) const noexcept {
        return slice_bytes.subspan(y_ * row_pitch, width * channel_count * sizeof(ChannelT));
    }

    [[nodiscard]] std::span<const ChannelT> row(USize y_) const noexcept {
        const auto bytes = rowBytes(y_);
        const auto count = width * channel_count;
#if defined(__cpp_lib_start_lifetime_as) && __cpp_lib_start_lifetime_as >= 202207L
        const auto* ptr = std::start_lifetime_as_array<const ChannelT>(bytes.data(), count);
#else
        const auto* ptr = reinterpret_cast<const ChannelT*>(bytes.data());
#endif
        return std::span<const ChannelT>(ptr, count);
    }

    [[nodiscard]] std::span<const ChannelT> pixel(USize y_, USize x_) const noexcept {
        return row(y_).subspan(x_ * channel_count, channel_count);
    }

    [[nodiscard]] const ChannelT& operator[](USize y_, USize x_, USize channel_) const noexcept {
        return row(y_)[x_ * channel_count + channel_];
    }

#if defined(__cpp_lib_mdspan) && __cpp_lib_mdspan >= 202207L
    [[nodiscard]] std::mdspan<const ChannelT, std::dextents<USize, 3>> asTightMdspan() const noexcept {
#if defined(__cpp_lib_start_lifetime_as) && __cpp_lib_start_lifetime_as >= 202207L
        const auto total_elements = height * width * channel_count;
        const auto* ptr = std::start_lifetime_as_array<const ChannelT>(slice_bytes.data(), total_elements);
#else
        const auto* ptr = reinterpret_cast<const ChannelT*>(slice_bytes.data());
#endif
        return std::mdspan<const ChannelT, std::dextents<USize, 3>>(
            ptr,
            height,
            width,
            channel_count
        );
    }
#endif

private:
    std::span<const Byte> slice_bytes{};
    USize                 width{0u};
    USize                 height{0u};
    USize                 channel_count{0u};
    USize                 row_pitch{0u};
};

} // namespace Melosyne::Format::Image

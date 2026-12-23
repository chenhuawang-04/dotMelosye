#pragma once

#include "MelosyneFormat/Core/Types.hpp"

#include <concepts>
#include <span>
#include <type_traits>

#if defined(__has_include)
#if __has_include(<mdspan>)
#include <mdspan>
#endif
#endif

namespace Melosyne::Format::Audio {

enum class SampleFormat : U8 {
    Unknown     = 0,
    Int16       = 1,
    Int24Packed = 2,
    Int32       = 3,
    Float32     = 4,
    Float64     = 5,
};

[[nodiscard]] constexpr U32 bytesPerSample(SampleFormat format_) noexcept {
    switch (format_) {
        case SampleFormat::Int16:       return 2u;
        case SampleFormat::Int24Packed: return 3u;
        case SampleFormat::Int32:       return 4u;
        case SampleFormat::Float32:     return 4u;
        case SampleFormat::Float64:     return 8u;
        case SampleFormat::Unknown:
        default:                        return 0u;
    }
}

enum class ChannelLayoutKind : U8 {
    Unspecified       = 0,
    StandardMask      = 1,
    AmbisonicsAcnSn3d = 2,
    Discrete          = 3,
};

enum class ChannelMask : U64 {
    None                = 0ull,
    FrontLeft           = 1ull << 0u,
    FrontRight          = 1ull << 1u,
    FrontCenter         = 1ull << 2u,
    LowFrequency        = 1ull << 3u,
    BackLeft            = 1ull << 4u,
    BackRight           = 1ull << 5u,
    FrontLeftOfCenter   = 1ull << 6u,
    FrontRightOfCenter  = 1ull << 7u,
    BackCenter          = 1ull << 8u,
    SideLeft            = 1ull << 9u,
    SideRight           = 1ull << 10u,
    TopCenter           = 1ull << 11u,
    TopFrontLeft        = 1ull << 12u,
    TopFrontCenter      = 1ull << 13u,
    TopFrontRight       = 1ull << 14u,
    TopBackLeft         = 1ull << 15u,
    TopBackCenter       = 1ull << 16u,
    TopBackRight        = 1ull << 17u,
    Stereo              = FrontLeft | FrontRight,
    Surround5Point1     = FrontLeft | FrontRight | FrontCenter | LowFrequency | BackLeft | BackRight,
    Surround5Point1Side = FrontLeft | FrontRight | FrontCenter | LowFrequency | SideLeft | SideRight,
    Surround7Point1     = FrontLeft | FrontRight | FrontCenter | LowFrequency | BackLeft | BackRight | SideLeft | SideRight,
};

enum class ChannelRole : U16 {
    Unknown            = 0,
    FrontLeft          = 1,
    FrontRight         = 2,
    FrontCenter        = 3,
    LowFrequency       = 4,
    BackLeft           = 5,
    BackRight          = 6,
    FrontLeftOfCenter  = 7,
    FrontRightOfCenter = 8,
    BackCenter         = 9,
    SideLeft           = 10,
    SideRight          = 11,
    TopCenter          = 12,
    TopFrontLeft       = 13,
    TopFrontCenter     = 14,
    TopFrontRight      = 15,
    TopBackLeft        = 16,
    TopBackCenter      = 17,
    TopBackRight       = 18,
    AmbisonicsAcnBase  = 0x1000u,
    DiscreteBase       = 0x2000u,
};

enum class SourceCodec : U16 {
    Unknown   = 0,
    Wav       = 1,
    Flac      = 2,
    Aiff      = 3,
    Mp3       = 4,
    OggVorbis = 5,
    Opus      = 6,
    Aac       = 7,
};

enum class LoopType : U8 {
    Forward  = 0,
    PingPong = 1,
    Backward = 2,
};

using Format::StringRef;
using Format::TagEntry;

struct WaveformBucketMinMax {
    F32 min_val{0.0f};
    F32 max_val{0.0f};
};
static_assert(sizeof(WaveformBucketMinMax) == 8u && std::is_trivially_copyable_v<WaveformBucketMinMax>);

template <typename SampleT>
concept DirectMappableSample =
    std::same_as<SampleT, I16> ||
    std::same_as<SampleT, I32> ||
    std::same_as<SampleT, F32> ||
    std::same_as<SampleT, F64>;

template <DirectMappableSample SampleT>
[[nodiscard]] constexpr SampleFormat sampleFormatOf() noexcept {
    if constexpr (std::same_as<SampleT, I16>) {
        return SampleFormat::Int16;
    } else if constexpr (std::same_as<SampleT, I32>) {
        return SampleFormat::Int32;
    } else if constexpr (std::same_as<SampleT, F32>) {
        return SampleFormat::Float32;
    } else {
        return SampleFormat::Float64;
    }
}

[[nodiscard]] constexpr I32 unpackInt24LittleEndian(std::span<const Byte, 3> bytes_) noexcept {
    const U32 b0 = static_cast<U8>(bytes_[0]);
    const U32 b1 = static_cast<U8>(bytes_[1]);
    const U32 b2 = static_cast<U8>(bytes_[2]);
    const U32 unsigned_value = b0 | (b1 << 8u) | (b2 << 16u);
    const U32 sign_extended = (unsigned_value & 0x00800000u) != 0u
        ? (unsigned_value | 0xFF000000u)
        : unsigned_value;
    return static_cast<I32>(sign_extended);
}

constexpr void packInt24LittleEndian(I32 value_, std::span<Byte, 3> out_bytes_) noexcept {
    const auto bits = static_cast<U32>(value_);
    out_bytes_[0] = static_cast<Byte>(bits & 0xFFu);
    out_bytes_[1] = static_cast<Byte>((bits >> 8u) & 0xFFu);
    out_bytes_[2] = static_cast<Byte>((bits >> 16u) & 0xFFu);
}

template <DirectMappableSample SampleT>
class InterleavedSampleView {
public:
    InterleavedSampleView(
        std::span<const SampleT> flat_samples_,
        USize frame_count_,
        USize channel_count_
    ) noexcept
        : flat_samples(flat_samples_)
        , frame_count(frame_count_)
        , channel_count(channel_count_) {}

    [[nodiscard]] const SampleT& operator[](USize frame_, USize channel_) const noexcept {
        return flat_samples[frame_ * channel_count + channel_];
    }

    [[nodiscard]] USize frameCount() const noexcept { return frame_count; }
    [[nodiscard]] USize channelCount() const noexcept { return channel_count; }
    [[nodiscard]] std::span<const SampleT> flatSpan() const noexcept { return flat_samples; }

#if defined(__cpp_lib_mdspan) && __cpp_lib_mdspan >= 202207L
    [[nodiscard]] std::mdspan<const SampleT, std::dextents<USize, 2>> asMdspan() const noexcept {
        return std::mdspan<const SampleT, std::dextents<USize, 2>>(
            flat_samples.data(),
            frame_count,
            channel_count
        );
    }
#endif

private:
    std::span<const SampleT> flat_samples{};
    USize                    frame_count{0u};
    USize                    channel_count{0u};
};

} // namespace Melosyne::Format::Audio

namespace Melosyne::Format {

template <>
struct EnableBitmaskOperators<Audio::ChannelMask> : std::true_type {};

} // namespace Melosyne::Format

#pragma once

#include "MelosyneFormat/Core/AudioTypes.hpp"
#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/Types.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <type_traits>

namespace Melosyne::Format::Msir {

using Audio::bytesPerSample;
using Audio::ChannelLayoutKind;
using Audio::ChannelMask;
using Audio::ChannelRole;
using Audio::LoopType;
using Audio::SampleFormat;
using Audio::SourceCodec;
using Audio::StringRef;
using Audio::TagEntry;
using Audio::WaveformBucketMinMax;

inline constexpr std::array<char, 8> kMagic = {'M', 'E', 'L', 'S', 'I', 'R', '\0', '\0'};
inline constexpr U16                 kFormatMajor               = 1u;
inline constexpr U16                 kFormatMinor               = 0u;
inline constexpr U32                 kTableAlignment            = 8u;
inline constexpr U32                 kPreviewAlignment          = 16u;
inline constexpr U8                  kMinSampleAlignmentLog2    = 3u;  // 8 bytes
inline constexpr U8                  kDefaultSampleAlignmentLog2 = 6u; // 64 bytes
inline constexpr U8                  kMaxSampleAlignmentLog2    = 12u; // 4096 bytes

enum class PayloadCompression : U8 {
    None = 0,
    Lz4  = 1,
    Zstd = 2,
};

enum class PreviewMode : U8 {
    None                 = 0,
    MonoMixedMinMaxF32   = 1,
    PerChannelMinMaxF32  = 2,
};

enum class HeaderFlag : U32 {
    None              = 0u,
    Complete          = 1u << 0u,
    CompressedPayload = 1u << 1u,
    HasLoop           = 1u << 2u,
    HasTruePeak       = 1u << 3u,
    HasDcOffset       = 1u << 4u,
    HasAttackInfo     = 1u << 5u,
    HasSilenceInfo    = 1u << 6u,
    HasPreview        = 1u << 7u,
};

// ============================================================================
// Binary On-Disk POD Layouts (Little-Endian, Compact Front-Loaded, Zero Padding)
// ============================================================================

struct alignas(8) SfxTrackDesc {
    U64                channel_mask{0u};
    U32                sample_rate{0u};
    U32                total_frames{0u};
    U16                channel_count{0u};
    SampleFormat       sample_format{SampleFormat::Unknown};
    PayloadCompression compression{PayloadCompression::None};
    ChannelLayoutKind  layout_kind{ChannelLayoutKind::Unspecified};
    LoopType           loop_type{LoopType::Forward};
    U16                reserved{0u};

    [[nodiscard]] constexpr U32 bytesPerFrame() const noexcept {
        return static_cast<U32>(channel_count) * bytesPerSample(sample_format);
    }

    [[nodiscard]] constexpr std::optional<U64> logicalSampleBytes() const noexcept {
        return checkedMul(total_frames, bytesPerFrame());
    }
};
static_assert(sizeof(SfxTrackDesc) == 24u && alignof(SfxTrackDesc) == 8u);
static_assert(std::is_trivially_copyable_v<SfxTrackDesc>);

struct SfxLoopRange {
    U32 start_frame{0u};
    U32 end_frame{0u};
};
static_assert(sizeof(SfxLoopRange) == 8u && std::is_trivially_copyable_v<SfxLoopRange>);

struct SfxAnalysis {
    F32 sample_peak{0.0f};
    F32 true_peak_dbtp{-144.0f};
    F32 rms{0.0f};
    F32 active_rms{0.0f};
    F32 dc_offset{0.0f};
    F32 silence_threshold_db{-60.0f};
    U32 clipped_samples{0u};
    U32 peak_frame{0u};
    U32 attack_frame{0u};
    U32 leading_silence_frames{0u};
    U32 trailing_silence_frames{0u};
    U32 reserved{0u};
};
static_assert(sizeof(SfxAnalysis) == 48u && std::is_trivially_copyable_v<SfxAnalysis>);

struct alignas(8) FileHeader {
    std::array<char, 8> magic{kMagic};
    U16                 format_major{kFormatMajor};
    U16                 format_minor{kFormatMinor};
    HeaderFlag          flags{HeaderFlag::None};
    U32                 importer_version{0u};
    U32                 analysis_version{0u};
    U64                 source_file_size{0u};
    Hash256             source_content_hash{};
    Hash256             cache_key{};
    SourceCodec         source_codec{SourceCodec::Unknown};
    U16                 source_bit_depth{0u};
    U32                 trimmed_leading_frames{0u};
    U32                 trimmed_trailing_frames{0u};
    U32                 header_crc32c{0u};
    SfxTrackDesc        track{};
    SfxLoopRange        loop{};
    SfxAnalysis         analysis{};
    U32                 file_size{0u};
    U32                 source_path_offset{0u};
    U32                 source_path_length{0u};
    U32                 tags_offset{0u};
    U32                 tag_count{0u};
    U32                 tag_string_pool_offset{0u};
    U32                 tag_string_pool_size{0u};
    U32                 preview_offset{0u};
    U16                 preview_bucket_count{0u};
    PreviewMode         preview_mode{PreviewMode::None};
    U8                  sample_alignment_log2{kDefaultSampleAlignmentLog2};
    U32                 samples_offset{0u};
    U32                 samples_stored_size{0u};
    U32                 samples_logical_size{0u};
    U32                 samples_crc32c{0u};
    U32                 metadata_crc32c{0u};
    U32                 channel_roles_offset{0u};
    U32                 reserved{0u};
};
static_assert(sizeof(FileHeader) == 256u && alignof(FileHeader) == 8u);
static_assert(offsetof(FileHeader, track) == 0x70u);
static_assert(offsetof(FileHeader, loop) == 0x88u);
static_assert(offsetof(FileHeader, analysis) == 0x90u);
static_assert(offsetof(FileHeader, file_size) == 0xC0u);
static_assert(offsetof(FileHeader, samples_offset) == 0xE4u);
static_assert(std::is_trivially_copyable_v<FileHeader>);

[[nodiscard]] constexpr U32 sampleAlignmentBytes(U8 alignment_log2_) noexcept {
    if (alignment_log2_ < kMinSampleAlignmentLog2 || alignment_log2_ > kMaxSampleAlignmentLog2) {
        return 0u;
    }
    return 1u << alignment_log2_;
}

[[nodiscard]] constexpr std::optional<U64> computePreviewByteSize(
    PreviewMode mode_,
    U16 bucket_count_,
    U16 channel_count_
) noexcept {
    switch (mode_) {
        case PreviewMode::None:
            return 0u;
        case PreviewMode::MonoMixedMinMaxF32:
            return checkedMul(bucket_count_, sizeof(WaveformBucketMinMax));
        case PreviewMode::PerChannelMinMaxF32: {
            const auto per_channel = checkedMul(bucket_count_, sizeof(WaveformBucketMinMax));
            if (!per_channel.has_value()) {
                return std::nullopt;
            }
            return checkedMul(*per_channel, channel_count_);
        }
        default:
            return std::nullopt;
    }
}

[[nodiscard]] inline U32 computeHeaderCrc32c(FileHeader header_) noexcept {
    header_.header_crc32c = 0u;
    return computeCrc32c(std::as_bytes(std::span<const FileHeader, 1>(&header_, 1u)));
}

} // namespace Melosyne::Format::Msir

namespace Melosyne::Format {

template <>
struct EnableBitmaskOperators<Msir::HeaderFlag> : std::true_type {};

} // namespace Melosyne::Format

#pragma once

#include "MelosyneFormat/Core/AudioTypes.hpp"
#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/Types.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <type_traits>

namespace Melosyne::Format::Mair {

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

inline constexpr std::array<char, 8> kMagic = {'M', 'E', 'L', 'A', 'I', 'R', '\0', '\0'};
inline constexpr U16                 kFormatMajor            = 1u;
inline constexpr U16                 kFormatMinor            = 0u;
inline constexpr U32                 kPageAlignment          = 4096u;
inline constexpr U32                 kSectionAlignment       = 64u;
inline constexpr U32                 kTableAlignment         = 8u;
inline constexpr U32                 kDefaultBlockFrames     = 65536u;
inline constexpr U64                 kInlineSourcePathOffset = 0x0100u;
inline constexpr U32                 kMaxInlineSourcePath    = kPageAlignment - static_cast<U32>(kInlineSourcePathOffset);

inline constexpr U32 kMetadataSectionVersion = 1u;
inline constexpr U32 kLoudnessSectionVersion = 1u;
inline constexpr U32 kWaveformSectionVersion = 1u;
inline constexpr U32 kSilenceSectionVersion  = 1u;
inline constexpr U32 kBeatGridSectionVersion = 1u;

enum class BlockCompression : U8 {
    None = 0,
    Lz4  = 1,
    Zstd = 2,
};

enum class SectionId : FourCc {
    Samples         = makeFourCc('S', 'A', 'M', 'P'),
    BlockTable      = makeFourCc('B', 'T', 'B', 'L'),
    Metadata        = makeFourCc('M', 'E', 'T', 'A'),
    AnalysisSummary = makeFourCc('P', 'E', 'A', 'K'),
    WaveformPyramid = makeFourCc('W', 'A', 'V', 'E'),
    SilenceSpans    = makeFourCc('S', 'L', 'N', 'C'),
    BeatGrid        = makeFourCc('B', 'E', 'A', 'T'),
};

enum class HeaderFlag : U32 {
    None             = 0u,
    Complete         = 1u << 0u,
    CompressedBlocks = 1u << 1u,
};

enum class SectionFlag : U32 {
    None = 0u,
};

enum class MetadataFlag : U32 {
    None               = 0u,
    HasBwfTimeReference = 1u << 0u,
};

enum class LoopFlag : U8 {
    None = 0u,
};

enum class MarkerFlag : U32 {
    None     = 0u,
    IsRegion = 1u << 0u,
};

enum class TempoEventFlag : U32 {
    None       = 0u,
    HasTempo   = 1u << 0u,
    HasTimeSig = 1u << 1u,
    LinearRamp = 1u << 2u,
};

enum class LoudnessFlag : U32 {
    None        = 0u,
    HasTruePeak = 1u << 0u,
    HasLufs     = 1u << 1u,
    HasDcOffset = 1u << 2u,
};

enum class WaveformBucketFormat : U8 {
    Unknown          = 0,
    MinMaxFloat32    = 1,
    MinMaxRmsFloat32 = 2,
};

[[nodiscard]] constexpr U32 bucketByteSize(WaveformBucketFormat format_) noexcept {
    switch (format_) {
        case WaveformBucketFormat::MinMaxFloat32:    return 8u;
        case WaveformBucketFormat::MinMaxRmsFloat32: return 12u;
        case WaveformBucketFormat::Unknown:
        default:                                     return 0u;
    }
}

enum class BeatGridFlag : U32 {
    None     = 0u,
    Advisory = 1u << 0u,
};

enum class BeatEventFlag : U8 {
    None       = 0u,
    IsDownbeat = 1u << 0u,
};

// ============================================================================
// Binary On-Disk POD Layouts (Little-Endian, Zero Implicit Padding)
// ============================================================================

struct alignas(8) TrackDesc {
    U64                total_frames{0u};
    U64                channel_mask{0u};
    U32                sample_rate{0u};
    U32                block_frame_count{kDefaultBlockFrames};
    U16                channel_count{0u};
    SampleFormat       sample_format{SampleFormat::Unknown};
    BlockCompression   compression{BlockCompression::None};
    ChannelLayoutKind  layout_kind{ChannelLayoutKind::Unspecified};
    std::array<U8, 3>  reserved{};

    [[nodiscard]] constexpr U32 bytesPerFrame() const noexcept {
        return static_cast<U32>(channel_count) * bytesPerSample(sample_format);
    }

    [[nodiscard]] constexpr U64 blockCount() const noexcept {
        if (block_frame_count == 0u || total_frames == 0u) {
            return 0u;
        }
        return (total_frames - 1u) / block_frame_count + 1u;
    }

    [[nodiscard]] constexpr std::optional<U64> logicalSampleBytes() const noexcept {
        return checkedMul(total_frames, bytesPerFrame());
    }
};
static_assert(sizeof(TrackDesc) == 32u && alignof(TrackDesc) == 8u);
static_assert(std::is_trivially_copyable_v<TrackDesc>);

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
    TrackDesc           track{};
    U64                 file_size{0u};
    U64                 section_table_offset{0u};
    U32                 section_count{0u};
    U32                 source_path_length{0u};
    U64                 source_path_offset{0u};
    std::array<U8, 80>  reserved{};
};
static_assert(sizeof(FileHeader) == 256u && alignof(FileHeader) == 8u);
static_assert(offsetof(FileHeader, track) == 0x70u);
static_assert(offsetof(FileHeader, file_size) == 0x90u);
static_assert(offsetof(FileHeader, source_path_offset) == 0xA8u);
static_assert(std::is_trivially_copyable_v<FileHeader>);

struct alignas(8) SectionEntry {
    SectionId   id{};
    SectionFlag flags{SectionFlag::None};
    U64         offset{0u};
    U64         stored_size{0u};
    U64         logical_size{0u};
    U32         crc32c{0u};
    U32         alignment{kSectionAlignment};
};
static_assert(sizeof(SectionEntry) == 40u && alignof(SectionEntry) == 8u);
static_assert(std::is_trivially_copyable_v<SectionEntry>);

struct alignas(8) BlockEntry {
    U64 byte_offset{0u};
    U32 compressed_size{0u};
    U32 uncompressed_size{0u};
    U32 frame_count{0u};
    U32 crc32c{0u};
};
static_assert(sizeof(BlockEntry) == 24u && alignof(BlockEntry) == 8u);
static_assert(std::is_trivially_copyable_v<BlockEntry>);

// ---------------- META Section PODs ----------------

struct TableRef {
    U32 offset{0u};
    U32 count{0u};
};
static_assert(sizeof(TableRef) == 8u && std::is_trivially_copyable_v<TableRef>);

struct MusicalInfo {
    U8  has_musical_info{0u};
    U8  root_midi_note{0u};
    U8  key_tonic{0u};
    U8  key_mode{0u};
    F32 fine_tune_cents{0.0f};
    F32 default_bpm{0.0f};
    U8  default_time_sig_num{0u};
    U8  default_time_sig_den{0u};
    U16 reserved{0u};
};
static_assert(sizeof(MusicalInfo) == 16u && std::is_trivially_copyable_v<MusicalInfo>);

struct alignas(8) MetadataHeader {
    U32          version{kMetadataSectionVersion};
    MetadataFlag flags{MetadataFlag::None};
    TableRef     loops{};
    TableRef     markers{};
    TableRef     tempo_events{};
    TableRef     tags{};
    TableRef     channel_roles{};
    U32          string_pool_offset{0u};
    U32          string_pool_size{0u};
    MusicalInfo  musical{};
    U64          bwf_time_reference{0u};
};
static_assert(sizeof(MetadataHeader) == 80u && alignof(MetadataHeader) == 8u);
static_assert(std::is_trivially_copyable_v<MetadataHeader>);

struct alignas(8) LoopPoint {
    U64               start_frame{0u};
    U64               end_frame{0u};
    U32               id{0u};
    U32               play_count{0u};
    StringRef         name{};
    LoopType          type{LoopType::Forward};
    LoopFlag          flags{LoopFlag::None};
    std::array<U8, 6> reserved{};
};
static_assert(sizeof(LoopPoint) == 40u && alignof(LoopPoint) == 8u);
static_assert(std::is_trivially_copyable_v<LoopPoint>);

struct alignas(8) MarkerEntry {
    U64        start_frame{0u};
    U64        length_frames{0u};
    U32        id{0u};
    MarkerFlag flags{MarkerFlag::None};
    StringRef  label{};
    StringRef  comment{};
};
static_assert(sizeof(MarkerEntry) == 40u && alignof(MarkerEntry) == 8u);
static_assert(std::is_trivially_copyable_v<MarkerEntry>);

struct alignas(8) TempoEvent {
    U64            frame{0u};
    F64            bpm{0.0};
    U16            time_sig_num{0u};
    U16            time_sig_den{0u};
    TempoEventFlag flags{TempoEventFlag::None};
};
static_assert(sizeof(TempoEvent) == 24u && alignof(TempoEvent) == 8u);
static_assert(std::is_trivially_copyable_v<TempoEvent>);

// ---------------- Analysis Section PODs ----------------

struct alignas(8) LoudnessSummaryHeader {
    U32               version{kLoudnessSectionVersion};
    LoudnessFlag      flags{LoudnessFlag::None};
    F32               integrated_lufs{-70.0f};
    F32               loudness_range_lu{0.0f};
    F32               max_momentary_lufs{-70.0f};
    F32               max_short_term_lufs{-70.0f};
    F32               global_sample_peak{0.0f};
    F32               global_true_peak_dbtp{-144.0f};
    F32               global_rms{0.0f};
    U32               total_clipped_samples{0u};
    U16               channel_count{0u};
    std::array<U8, 6> reserved{};
};
static_assert(sizeof(LoudnessSummaryHeader) == 48u && alignof(LoudnessSummaryHeader) == 8u);
static_assert(std::is_trivially_copyable_v<LoudnessSummaryHeader>);

struct alignas(8) ChannelMetrics {
    F32 sample_peak{0.0f};
    F32 true_peak_dbtp{-144.0f};
    F32 rms{0.0f};
    F32 dc_offset{0.0f};
    U64 peak_frame_index{0u};
    U32 clipped_samples{0u};
    U32 reserved{0u};
};
static_assert(sizeof(ChannelMetrics) == 32u && alignof(ChannelMetrics) == 8u);
static_assert(std::is_trivially_copyable_v<ChannelMetrics>);

struct alignas(8) WaveformHeader {
    U32                  version{kWaveformSectionVersion};
    U32                  base_frames_per_bucket{256u};
    U16                  decimation_factor{4u};
    U16                  level_count{0u};
    U16                  channel_count{0u};
    WaveformBucketFormat bucket_format{WaveformBucketFormat::MinMaxRmsFloat32};
    U8                   reserved0{0u};
    U64                  data_offset{0u};
    U64                  reserved1{0u};
};
static_assert(sizeof(WaveformHeader) == 32u && alignof(WaveformHeader) == 8u);
static_assert(std::is_trivially_copyable_v<WaveformHeader>);

struct alignas(8) WaveformLevelDesc {
    U64 byte_offset{0u};
    U32 frames_per_bucket{0u};
    U32 buckets_per_channel{0u};
    U32 channel_stride_bytes{0u};
    U32 reserved{0u};
};
static_assert(sizeof(WaveformLevelDesc) == 24u && alignof(WaveformLevelDesc) == 8u);
static_assert(std::is_trivially_copyable_v<WaveformLevelDesc>);

struct WaveformBucketMinMaxRms {
    F32 min_val{0.0f};
    F32 max_val{0.0f};
    F32 rms_val{0.0f};
};
static_assert(sizeof(WaveformBucketMinMaxRms) == 12u && std::is_trivially_copyable_v<WaveformBucketMinMaxRms>);

struct alignas(8) SilenceHeader {
    U32 version{kSilenceSectionVersion};
    F32 threshold_db{-60.0f};
    U32 min_duration_ms{0u};
    U32 span_count{0u};
    U64 leading_silence_frames{0u};
    U64 trailing_silence_frames{0u};
};
static_assert(sizeof(SilenceHeader) == 32u && alignof(SilenceHeader) == 8u);
static_assert(std::is_trivially_copyable_v<SilenceHeader>);

struct alignas(8) SilenceSpan {
    U64 start_frame{0u};
    U64 frame_count{0u};
};
static_assert(sizeof(SilenceSpan) == 16u && alignof(SilenceSpan) == 8u);
static_assert(std::is_trivially_copyable_v<SilenceSpan>);

struct alignas(8) BeatGridHeader {
    U32          version{kBeatGridSectionVersion};
    U32          algorithm_id{0u};
    BeatGridFlag flags{BeatGridFlag::Advisory};
    U32          beat_count{0u};
    F64          estimated_bpm{0.0};
    F32          bpm_confidence{0.0f};
    U8           estimated_time_sig_num{0u};
    U8           estimated_time_sig_den{0u};
    U16          reserved{0u};
};
static_assert(sizeof(BeatGridHeader) == 32u && alignof(BeatGridHeader) == 8u);
static_assert(std::is_trivially_copyable_v<BeatGridHeader>);

struct alignas(8) BeatEvent {
    U64           frame{0u};
    F32           strength{0.0f};
    U8            beat_in_bar{0u};
    BeatEventFlag flags{BeatEventFlag::None};
    U16           reserved{0u};
};
static_assert(sizeof(BeatEvent) == 16u && alignof(BeatEvent) == 8u);
static_assert(std::is_trivially_copyable_v<BeatEvent>);

// ---------------- Format Addressing & Checksum Helpers ----------------

[[nodiscard]] constexpr std::optional<U64> computeUncompressedFrameOffset(
    U64 samples_section_offset_,
    const TrackDesc& track_,
    U64 frame_index_
) noexcept {
    if (frame_index_ > track_.total_frames) {
        return std::nullopt;
    }
    const auto byte_delta = checkedMul(frame_index_, track_.bytesPerFrame());
    if (!byte_delta.has_value()) {
        return std::nullopt;
    }
    return checkedAdd(samples_section_offset_, *byte_delta);
}

[[nodiscard]] constexpr std::optional<U64> computeUncompressedBlockOffset(
    U64 samples_section_offset_,
    const TrackDesc& track_,
    U64 block_index_
) noexcept {
    const auto start_frame = checkedMul(block_index_, track_.block_frame_count);
    if (!start_frame.has_value() || *start_frame >= track_.total_frames) {
        return std::nullopt;
    }
    return computeUncompressedFrameOffset(samples_section_offset_, track_, *start_frame);
}

[[nodiscard]] constexpr U32 computeBlockFrameCount(
    const TrackDesc& track_,
    U64 block_index_
) noexcept {
    if (track_.block_frame_count == 0u || block_index_ >= track_.blockCount()) {
        return 0u;
    }
    const U64 start_frame = block_index_ * track_.block_frame_count;
    const U64 remaining = track_.total_frames - start_frame;
    return remaining < track_.block_frame_count
        ? static_cast<U32>(remaining)
        : track_.block_frame_count;
}

[[nodiscard]] inline U32 computeHeaderCrc32c(FileHeader header_) noexcept {
    header_.header_crc32c = 0u;
    return computeCrc32c(std::as_bytes(std::span<const FileHeader, 1>(&header_, 1u)));
}

} // namespace Melosyne::Format::Mair

namespace Melosyne::Format {

template <>
struct EnableBitmaskOperators<Mair::HeaderFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mair::SectionFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mair::MetadataFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mair::LoopFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mair::MarkerFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mair::TempoEventFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mair::LoudnessFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mair::BeatGridFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mair::BeatEventFlag> : std::true_type {};

} // namespace Melosyne::Format

#pragma once

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Mair/Format.hpp"
#include "MelosyneFormat/Mair/Validation.hpp"

#include <concepts>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#if defined(__has_include)
#if __has_include(<mdspan>)
#include <mdspan>
#endif
#endif

namespace Melosyne::Format::Mair {

using Audio::DirectMappableSample;
using Audio::InterleavedSampleView;
using Audio::packInt24LittleEndian;
using Audio::sampleFormatOf;
using Audio::unpackInt24LittleEndian;

class BlockTableView {
public:
    BlockTableView(
        std::span<const Byte> block_table_bytes_,
        std::span<const Byte> sample_bytes_,
        U64 block_count_
    ) noexcept;

    [[nodiscard]] U64 blockCount() const noexcept { return block_count; }
    [[nodiscard]] Result<BlockEntry> entry(U64 block_index_) const;
    [[nodiscard]] Result<std::span<const Byte>> compressedBlockBytes(U64 block_index_) const;

private:
    std::span<const Byte> block_table_bytes{};
    std::span<const Byte> sample_bytes{};
    U64                   block_count{0u};
};

class MetadataView {
public:
    MetadataView(std::span<const Byte> section_bytes_, const MetadataHeader& header_) noexcept;

    [[nodiscard]] const MetadataHeader& header() const noexcept { return meta_header; }
    [[nodiscard]] Result<std::string_view> resolveString(StringRef ref_) const;

    [[nodiscard]] U32 loopCount() const noexcept { return meta_header.loops.count; }
    [[nodiscard]] Result<LoopPoint> loop(U32 index_) const;

    [[nodiscard]] U32 markerCount() const noexcept { return meta_header.markers.count; }
    [[nodiscard]] Result<MarkerEntry> marker(U32 index_) const;

    [[nodiscard]] U32 tempoEventCount() const noexcept { return meta_header.tempo_events.count; }
    [[nodiscard]] Result<TempoEvent> tempoEvent(U32 index_) const;

    [[nodiscard]] U32 tagCount() const noexcept { return meta_header.tags.count; }
    [[nodiscard]] Result<TagEntry> tag(U32 index_) const;

    [[nodiscard]] U32 channelRoleCount() const noexcept { return meta_header.channel_roles.count; }
    [[nodiscard]] Result<ChannelRole> channelRole(U32 index_) const;

private:
    std::span<const Byte> section_bytes{};
    MetadataHeader        meta_header{};
};

class LoudnessView {
public:
    LoudnessView(std::span<const Byte> section_bytes_, const LoudnessSummaryHeader& header_) noexcept;

    [[nodiscard]] const LoudnessSummaryHeader& summary() const noexcept { return summary_header; }
    [[nodiscard]] U16 channelCount() const noexcept { return summary_header.channel_count; }
    [[nodiscard]] Result<ChannelMetrics> channelMetrics(U16 channel_) const;

private:
    std::span<const Byte> section_bytes{};
    LoudnessSummaryHeader summary_header{};
};

class WaveformView {
public:
    WaveformView(std::span<const Byte> section_bytes_, const WaveformHeader& header_) noexcept;

    [[nodiscard]] const WaveformHeader& header() const noexcept { return waveform_header; }
    [[nodiscard]] U16 levelCount() const noexcept { return waveform_header.level_count; }
    [[nodiscard]] Result<WaveformLevelDesc> levelDesc(U16 level_) const;

    [[nodiscard]] Result<std::span<const Byte>> channelBucketBytes(U16 level_, U16 channel_) const;
    [[nodiscard]] Result<WaveformBucketMinMax> bucketMinMax(U16 level_, U16 channel_, U32 bucket_index_) const;
    [[nodiscard]] Result<WaveformBucketMinMaxRms> bucketMinMaxRms(U16 level_, U16 channel_, U32 bucket_index_) const;

    [[nodiscard]] U16 selectLevel(U64 visible_frames_, U32 viewport_pixels_) const noexcept;

private:
    std::span<const Byte> section_bytes{};
    WaveformHeader        waveform_header{};
};

class SilenceView {
public:
    SilenceView(std::span<const Byte> section_bytes_, const SilenceHeader& header_) noexcept;

    [[nodiscard]] const SilenceHeader& header() const noexcept { return silence_header; }
    [[nodiscard]] U32 spanCount() const noexcept { return silence_header.span_count; }
    [[nodiscard]] Result<SilenceSpan> span(U32 index_) const;

private:
    std::span<const Byte> section_bytes{};
    SilenceHeader         silence_header{};
};

class BeatGridView {
public:
    BeatGridView(std::span<const Byte> section_bytes_, const BeatGridHeader& header_) noexcept;

    [[nodiscard]] const BeatGridHeader& header() const noexcept { return beat_header; }
    [[nodiscard]] U32 beatCount() const noexcept { return beat_header.beat_count; }
    [[nodiscard]] Result<BeatEvent> beat(U32 index_) const;

private:
    std::span<const Byte> section_bytes{};
    BeatGridHeader        beat_header{};
};

class MairView {
public:
    [[nodiscard]] static Result<MairView> parse(
        std::span<const Byte> bytes_,
        const ValidationOptions& options_ = {}
    );

    [[nodiscard]] const FileHeader& header() const noexcept { return file_header; }
    [[nodiscard]] const TrackDesc& track() const noexcept { return file_header.track; }
    [[nodiscard]] std::string_view sourcePath() const noexcept;
    [[nodiscard]] bool isUncompressed() const noexcept {
        return file_header.track.compression == BlockCompression::None;
    }

    [[nodiscard]] std::span<const SectionEntry> sections() const noexcept { return section_entries; }
    [[nodiscard]] std::optional<SectionEntry> findSection(SectionId id_) const noexcept;
    [[nodiscard]] std::optional<std::span<const Byte>> sectionBytes(SectionId id_) const noexcept;

    [[nodiscard]] Result<std::span<const Byte>> sampleBytes(U64 start_frame_, U64 frame_count_) const;
    [[nodiscard]] Result<std::span<const Byte>> uncompressedBlockBytes(U64 block_index_) const;

    template <DirectMappableSample SampleT>
    [[nodiscard]] Result<InterleavedSampleView<SampleT>> sampleView(
        U64 start_frame_,
        U64 frame_count_
    ) const {
        if constexpr (std::endian::native != std::endian::little) {
            return makeError(FormatErrorCode::FormatMismatch, "Zero-copy sampleView requires little-endian host");
        }
        if (file_header.track.sample_format != sampleFormatOf<SampleT>()) {
            return makeError(FormatErrorCode::FormatMismatch, "Requested SampleT does not match TrackDesc sample_format");
        }
        const auto raw_res = sampleBytes(start_frame_, frame_count_);
        if (!raw_res) {
            return std::unexpected(raw_res.error());
        }
        const auto ptr_addr = reinterpret_cast<std::uintptr_t>(raw_res->data());
        if ((ptr_addr % alignof(SampleT)) != 0u) {
            return makeError(
                FormatErrorCode::InvalidAlignment,
                "Backing buffer is not aligned for zero-copy typed sample view"
            );
        }
        const auto total_samples = static_cast<USize>(frame_count_ * file_header.track.channel_count);
#if defined(__cpp_lib_start_lifetime_as) && __cpp_lib_start_lifetime_as >= 202207L
        const auto* typed_ptr = std::start_lifetime_as_array<const SampleT>(raw_res->data(), total_samples);
#else
        const auto* typed_ptr = reinterpret_cast<const SampleT*>(raw_res->data());
#endif
        return InterleavedSampleView<SampleT>(
            std::span<const SampleT>(typed_ptr, total_samples),
            static_cast<USize>(frame_count_),
            static_cast<USize>(file_header.track.channel_count)
        );
    }

    [[nodiscard]] Result<std::optional<BlockTableView>> blockTable() const;
    [[nodiscard]] Result<std::optional<MetadataView>> metadata() const;
    [[nodiscard]] Result<std::optional<LoudnessView>> loudness() const;
    [[nodiscard]] Result<std::optional<WaveformView>> waveform() const;
    [[nodiscard]] Result<std::optional<SilenceView>> silence() const;
    [[nodiscard]] Result<std::optional<BeatGridView>> beatGrid() const;

private:
    std::span<const Byte>     file_bytes{};
    FileHeader                file_header{};
    std::vector<SectionEntry> section_entries{};
    SectionEntry              samples_section{};
};

} // namespace Melosyne::Format::Mair

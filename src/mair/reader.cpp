#include "MelosyneFormat/Mair/Reader.hpp"

#include <algorithm>
#include <cstring>

namespace Melosyne::Format::Mair {

// ---------------- BlockTableView ----------------

BlockTableView::BlockTableView(
    std::span<const Byte> block_table_bytes_,
    std::span<const Byte> sample_bytes_,
    U64 block_count_
) noexcept
    : block_table_bytes(block_table_bytes_)
    , sample_bytes(sample_bytes_)
    , block_count(block_count_) {}

Result<BlockEntry> BlockTableView::entry(U64 block_index_) const {
    if (block_index_ >= block_count) {
        return makeError(FormatErrorCode::OutOfRange, "Block index out of range");
    }
    return readPod<BlockEntry>(block_table_bytes, block_index_ * sizeof(BlockEntry));
}

Result<std::span<const Byte>> BlockTableView::compressedBlockBytes(U64 block_index_) const {
    const auto entry_res = entry(block_index_);
    if (!entry_res) {
        return std::unexpected(entry_res.error());
    }
    return sliceBytes(sample_bytes, entry_res->byte_offset, entry_res->compressed_size);
}

// ---------------- MetadataView ----------------

MetadataView::MetadataView(std::span<const Byte> section_bytes_, const MetadataHeader& header_) noexcept
    : section_bytes(section_bytes_)
    , meta_header(header_) {}

Result<std::string_view> MetadataView::resolveString(StringRef ref_) const {
    const auto pool_end = checkedAdd(ref_.offset, ref_.length);
    if (!pool_end.has_value() || *pool_end > meta_header.string_pool_size) {
        return makeError(FormatErrorCode::OutOfRange, "StringRef out of string pool bounds");
    }
    const auto abs_offset = checkedAdd(meta_header.string_pool_offset, ref_.offset);
    if (!abs_offset.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "StringRef offset overflow");
    }
    const auto slice = sliceBytes(section_bytes, *abs_offset, ref_.length);
    if (!slice) {
        return std::unexpected(slice.error());
    }
    return std::string_view(
        reinterpret_cast<const char*>(slice->data()),
        slice->size()
    );
}

Result<LoopPoint> MetadataView::loop(U32 index_) const {
    if (index_ >= meta_header.loops.count) {
        return makeError(FormatErrorCode::OutOfRange, "Loop index out of range");
    }
    return readPod<LoopPoint>(section_bytes, meta_header.loops.offset + static_cast<U64>(index_) * sizeof(LoopPoint));
}

Result<MarkerEntry> MetadataView::marker(U32 index_) const {
    if (index_ >= meta_header.markers.count) {
        return makeError(FormatErrorCode::OutOfRange, "Marker index out of range");
    }
    return readPod<MarkerEntry>(section_bytes, meta_header.markers.offset + static_cast<U64>(index_) * sizeof(MarkerEntry));
}

Result<TempoEvent> MetadataView::tempoEvent(U32 index_) const {
    if (index_ >= meta_header.tempo_events.count) {
        return makeError(FormatErrorCode::OutOfRange, "TempoEvent index out of range");
    }
    return readPod<TempoEvent>(section_bytes, meta_header.tempo_events.offset + static_cast<U64>(index_) * sizeof(TempoEvent));
}

Result<TagEntry> MetadataView::tag(U32 index_) const {
    if (index_ >= meta_header.tags.count) {
        return makeError(FormatErrorCode::OutOfRange, "Tag index out of range");
    }
    return readPod<TagEntry>(section_bytes, meta_header.tags.offset + static_cast<U64>(index_) * sizeof(TagEntry));
}

Result<ChannelRole> MetadataView::channelRole(U32 index_) const {
    if (index_ >= meta_header.channel_roles.count) {
        return makeError(FormatErrorCode::OutOfRange, "ChannelRole index out of range");
    }
    return readPod<ChannelRole>(
        section_bytes,
        meta_header.channel_roles.offset + static_cast<U64>(index_) * sizeof(ChannelRole)
    );
}

// ---------------- LoudnessView ----------------

LoudnessView::LoudnessView(std::span<const Byte> section_bytes_, const LoudnessSummaryHeader& header_) noexcept
    : section_bytes(section_bytes_)
    , summary_header(header_) {}

Result<ChannelMetrics> LoudnessView::channelMetrics(U16 channel_) const {
    if (channel_ >= summary_header.channel_count) {
        return makeError(FormatErrorCode::OutOfRange, "Channel index out of range");
    }
    return readPod<ChannelMetrics>(
        section_bytes,
        sizeof(LoudnessSummaryHeader) + static_cast<U64>(channel_) * sizeof(ChannelMetrics)
    );
}

// ---------------- WaveformView ----------------

WaveformView::WaveformView(std::span<const Byte> section_bytes_, const WaveformHeader& header_) noexcept
    : section_bytes(section_bytes_)
    , waveform_header(header_) {}

Result<WaveformLevelDesc> WaveformView::levelDesc(U16 level_) const {
    if (level_ >= waveform_header.level_count) {
        return makeError(FormatErrorCode::OutOfRange, "Waveform level out of range");
    }
    return readPod<WaveformLevelDesc>(
        section_bytes,
        sizeof(WaveformHeader) + static_cast<U64>(level_) * sizeof(WaveformLevelDesc)
    );
}

Result<std::span<const Byte>> WaveformView::channelBucketBytes(U16 level_, U16 channel_) const {
    if (channel_ >= waveform_header.channel_count) {
        return makeError(FormatErrorCode::OutOfRange, "Waveform channel out of range");
    }
    const auto desc_res = levelDesc(level_);
    if (!desc_res) {
        return std::unexpected(desc_res.error());
    }
    const U32 bucket_size = bucketByteSize(waveform_header.bucket_format);
    const auto channel_offset = checkedAdd(
        desc_res->byte_offset,
        static_cast<U64>(channel_) * desc_res->channel_stride_bytes
    );
    const auto bucket_bytes = checkedMul(desc_res->buckets_per_channel, bucket_size);
    if (!channel_offset.has_value() || !bucket_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Waveform bucket offset overflow");
    }
    return sliceBytes(section_bytes, *channel_offset, *bucket_bytes);
}

Result<WaveformBucketMinMax> WaveformView::bucketMinMax(U16 level_, U16 channel_, U32 bucket_index_) const {
    if (waveform_header.bucket_format != WaveformBucketFormat::MinMaxFloat32) {
        return makeError(FormatErrorCode::FormatMismatch, "Waveform bucket format is not MinMaxFloat32");
    }
    const auto bytes_res = channelBucketBytes(level_, channel_);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }
    return readPod<WaveformBucketMinMax>(*bytes_res, static_cast<U64>(bucket_index_) * sizeof(WaveformBucketMinMax));
}

Result<WaveformBucketMinMaxRms> WaveformView::bucketMinMaxRms(U16 level_, U16 channel_, U32 bucket_index_) const {
    if (waveform_header.bucket_format != WaveformBucketFormat::MinMaxRmsFloat32) {
        return makeError(FormatErrorCode::FormatMismatch, "Waveform bucket format is not MinMaxRmsFloat32");
    }
    const auto bytes_res = channelBucketBytes(level_, channel_);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }
    return readPod<WaveformBucketMinMaxRms>(
        *bytes_res,
        static_cast<U64>(bucket_index_) * sizeof(WaveformBucketMinMaxRms)
    );
}

U16 WaveformView::selectLevel(U64 visible_frames_, U32 viewport_pixels_) const noexcept {
    if (waveform_header.level_count <= 1u || viewport_pixels_ == 0u) {
        return 0u;
    }
    const U64 target_frames_per_pixel = std::max<U64>(1u, visible_frames_ / viewport_pixels_);
    U16 chosen = 0u;
    for (U16 level = 0u; level < waveform_header.level_count; ++level) {
        const U64 offset = sizeof(WaveformHeader) + static_cast<U64>(level) * sizeof(WaveformLevelDesc);
        if (offset + sizeof(WaveformLevelDesc) > section_bytes.size()) {
            break;
        }
        WaveformLevelDesc desc{};
        std::memcpy(&desc, section_bytes.data() + static_cast<USize>(offset), sizeof(WaveformLevelDesc));
        if (desc.frames_per_bucket <= target_frames_per_pixel) {
            chosen = level;
        } else {
            break;
        }
    }
    return chosen;
}

// ---------------- SilenceView ----------------

SilenceView::SilenceView(std::span<const Byte> section_bytes_, const SilenceHeader& header_) noexcept
    : section_bytes(section_bytes_)
    , silence_header(header_) {}

Result<SilenceSpan> SilenceView::span(U32 index_) const {
    if (index_ >= silence_header.span_count) {
        return makeError(FormatErrorCode::OutOfRange, "Silence span index out of range");
    }
    return readPod<SilenceSpan>(
        section_bytes,
        sizeof(SilenceHeader) + static_cast<U64>(index_) * sizeof(SilenceSpan)
    );
}

// ---------------- BeatGridView ----------------

BeatGridView::BeatGridView(std::span<const Byte> section_bytes_, const BeatGridHeader& header_) noexcept
    : section_bytes(section_bytes_)
    , beat_header(header_) {}

Result<BeatEvent> BeatGridView::beat(U32 index_) const {
    if (index_ >= beat_header.beat_count) {
        return makeError(FormatErrorCode::OutOfRange, "Beat index out of range");
    }
    return readPod<BeatEvent>(
        section_bytes,
        sizeof(BeatGridHeader) + static_cast<U64>(index_) * sizeof(BeatEvent)
    );
}

// ---------------- MairView ----------------

Result<MairView> MairView::parse(
    std::span<const Byte> bytes_,
    const ValidationOptions& options_
) {
    const auto header_res = validateContainer(bytes_, options_);
    if (!header_res) {
        return std::unexpected(header_res.error());
    }

    MairView view{};
    view.file_bytes = bytes_;
    view.file_header = *header_res;
    view.section_entries.reserve(view.file_header.section_count);

    for (U32 index = 0u; index < view.file_header.section_count; ++index) {
        const auto entry_res = readPod<SectionEntry>(
            bytes_,
            view.file_header.section_table_offset + static_cast<U64>(index) * sizeof(SectionEntry)
        );
        if (!entry_res) {
            return std::unexpected(entry_res.error());
        }
        if (entry_res->id == SectionId::Samples) {
            view.samples_section = *entry_res;
        }
        view.section_entries.push_back(*entry_res);
    }

    return view;
}

std::string_view MairView::sourcePath() const noexcept {
    if (file_header.source_path_length == 0u) {
        return {};
    }
    return std::string_view(
        reinterpret_cast<const char*>(file_bytes.data() + static_cast<USize>(file_header.source_path_offset)),
        file_header.source_path_length
    );
}

std::optional<SectionEntry> MairView::findSection(SectionId id_) const noexcept {
    for (const auto& entry : section_entries) {
        if (entry.id == id_) {
            return entry;
        }
    }
    return std::nullopt;
}

std::optional<std::span<const Byte>> MairView::sectionBytes(SectionId id_) const noexcept {
    const auto entry = findSection(id_);
    if (!entry.has_value()) {
        return std::nullopt;
    }
    return file_bytes.subspan(
        static_cast<USize>(entry->offset),
        static_cast<USize>(entry->stored_size)
    );
}

Result<std::span<const Byte>> MairView::sampleBytes(U64 start_frame_, U64 frame_count_) const {
    if (!isUncompressed()) {
        return makeError(
            FormatErrorCode::FormatMismatch,
            "Direct sampleBytes access is only valid for uncompressed MAIR containers"
        );
    }
    const auto end_frame = checkedAdd(start_frame_, frame_count_);
    if (!end_frame.has_value() || *end_frame > file_header.track.total_frames) {
        return makeError(FormatErrorCode::OutOfRange, "Requested frame range exceeds total_frames");
    }
    const auto byte_offset = computeUncompressedFrameOffset(
        samples_section.offset,
        file_header.track,
        start_frame_
    );
    const auto byte_size = checkedMul(frame_count_, file_header.track.bytesPerFrame());
    if (!byte_offset.has_value() || !byte_size.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Sample byte range overflow");
    }
    return sliceBytes(file_bytes, *byte_offset, *byte_size);
}

Result<std::span<const Byte>> MairView::uncompressedBlockBytes(U64 block_index_) const {
    if (!isUncompressed()) {
        return makeError(
            FormatErrorCode::FormatMismatch,
            "uncompressedBlockBytes requires uncompressed MAIR container"
        );
    }
    if (block_index_ >= file_header.track.blockCount()) {
        return makeError(FormatErrorCode::OutOfRange, "Block index out of range");
    }
    const U64 start_frame = block_index_ * file_header.track.block_frame_count;
    const U32 frame_count = computeBlockFrameCount(file_header.track, block_index_);
    return sampleBytes(start_frame, frame_count);
}

Result<std::optional<BlockTableView>> MairView::blockTable() const {
    const auto table_bytes = sectionBytes(SectionId::BlockTable);
    if (!table_bytes.has_value()) {
        return std::optional<BlockTableView>{std::nullopt};
    }
    const auto sample_bytes = sectionBytes(SectionId::Samples);
    if (!sample_bytes.has_value()) {
        return makeError(FormatErrorCode::MissingRequiredSection, "SAMP section missing");
    }
    return std::optional<BlockTableView>{
        BlockTableView(*table_bytes, *sample_bytes, file_header.track.blockCount())
    };
}

Result<std::optional<MetadataView>> MairView::metadata() const {
    const auto bytes = sectionBytes(SectionId::Metadata);
    if (!bytes.has_value()) {
        return std::optional<MetadataView>{std::nullopt};
    }
    const auto meta_header = readPod<MetadataHeader>(*bytes, 0u);
    if (!meta_header) {
        return std::unexpected(meta_header.error());
    }
    return std::optional<MetadataView>{MetadataView(*bytes, *meta_header)};
}

Result<std::optional<LoudnessView>> MairView::loudness() const {
    const auto bytes = sectionBytes(SectionId::AnalysisSummary);
    if (!bytes.has_value()) {
        return std::optional<LoudnessView>{std::nullopt};
    }
    const auto summary = readPod<LoudnessSummaryHeader>(*bytes, 0u);
    if (!summary) {
        return std::unexpected(summary.error());
    }
    return std::optional<LoudnessView>{LoudnessView(*bytes, *summary)};
}

Result<std::optional<WaveformView>> MairView::waveform() const {
    const auto bytes = sectionBytes(SectionId::WaveformPyramid);
    if (!bytes.has_value()) {
        return std::optional<WaveformView>{std::nullopt};
    }
    const auto wave_header = readPod<WaveformHeader>(*bytes, 0u);
    if (!wave_header) {
        return std::unexpected(wave_header.error());
    }
    return std::optional<WaveformView>{WaveformView(*bytes, *wave_header)};
}

Result<std::optional<SilenceView>> MairView::silence() const {
    const auto bytes = sectionBytes(SectionId::SilenceSpans);
    if (!bytes.has_value()) {
        return std::optional<SilenceView>{std::nullopt};
    }
    const auto silence_header = readPod<SilenceHeader>(*bytes, 0u);
    if (!silence_header) {
        return std::unexpected(silence_header.error());
    }
    return std::optional<SilenceView>{SilenceView(*bytes, *silence_header)};
}

Result<std::optional<BeatGridView>> MairView::beatGrid() const {
    const auto bytes = sectionBytes(SectionId::BeatGrid);
    if (!bytes.has_value()) {
        return std::optional<BeatGridView>{std::nullopt};
    }
    const auto beat_header = readPod<BeatGridHeader>(*bytes, 0u);
    if (!beat_header) {
        return std::unexpected(beat_header.error());
    }
    return std::optional<BeatGridView>{BeatGridView(*bytes, *beat_header)};
}

} // namespace Melosyne::Format::Mair

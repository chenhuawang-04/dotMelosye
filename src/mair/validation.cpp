#include "MelosyneFormat/Mair/Validation.hpp"

#include "MelosyneFormat/Core/Binary.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Melosyne::Format::Mair {
namespace detail {

struct ByteRange {
    U64 begin{0u};
    U64 end{0u};
};

[[nodiscard]] constexpr bool isKnownSectionId(SectionId id_) noexcept {
    switch (id_) {
        case SectionId::Samples:
        case SectionId::BlockTable:
        case SectionId::Metadata:
        case SectionId::AnalysisSummary:
        case SectionId::WaveformPyramid:
        case SectionId::SilenceSpans:
        case SectionId::BeatGrid:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool isValidCompression(BlockCompression compression_) noexcept {
    switch (compression_) {
        case BlockCompression::None:
        case BlockCompression::Lz4:
        case BlockCompression::Zstd:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool isValidChannelLayout(ChannelLayoutKind layout_) noexcept {
    switch (layout_) {
        case ChannelLayoutKind::Unspecified:
        case ChannelLayoutKind::StandardMask:
        case ChannelLayoutKind::AmbisonicsAcnSn3d:
        case ChannelLayoutKind::Discrete:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] inline Result<void> validateTableRef(
    TableRef table_,
    U64 element_size_,
    U64 section_size_
) {
    if (table_.count == 0u) {
        return {};
    }
    if (!isAligned(table_.offset, kTableAlignment)) {
        return makeError(FormatErrorCode::InvalidAlignment, "META sub-table is not 8-byte aligned");
    }
    const auto byte_size = checkedMul(table_.count, element_size_);
    if (!byte_size.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "META sub-table byte size overflow");
    }
    const auto end = checkedAdd(table_.offset, *byte_size);
    if (!end.has_value() || *end > section_size_) {
        return makeError(FormatErrorCode::CorruptedSection, "META sub-table exceeds section bounds");
    }
    return {};
}

[[nodiscard]] inline Result<void> validateStringRef(
    StringRef ref_,
    U32 string_pool_size_
) {
    const auto end = checkedAdd(ref_.offset, ref_.length);
    if (!end.has_value() || *end > string_pool_size_) {
        return makeError(FormatErrorCode::CorruptedSection, "StringRef exceeds META string pool");
    }
    return {};
}

} // namespace detail

Result<void> validateTrackDesc(const TrackDesc& track_) {
    if (track_.sample_rate == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "TrackDesc sample_rate must be non-zero");
    }
    if (track_.channel_count == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "TrackDesc channel_count must be non-zero");
    }
    if (bytesPerSample(track_.sample_format) == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "TrackDesc sample_format is unknown");
    }
    if (!isPowerOfTwo(track_.block_frame_count)) {
        return makeError(FormatErrorCode::InvalidHeader, "TrackDesc block_frame_count must be a power of two");
    }
    if (!detail::isValidCompression(track_.compression)) {
        return makeError(FormatErrorCode::InvalidHeader, "TrackDesc compression enum is invalid");
    }
    if (!detail::isValidChannelLayout(track_.layout_kind)) {
        return makeError(FormatErrorCode::InvalidHeader, "TrackDesc layout_kind enum is invalid");
    }
    if (!track_.logicalSampleBytes().has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "TrackDesc logical sample byte size overflow");
    }
    return {};
}

Result<void> validateHeader(
    std::span<const Byte> bytes_,
    const FileHeader& header_
) {
    if (bytes_.size() < kPageAlignment) {
        return makeError(FormatErrorCode::BufferTooSmall, "Buffer is smaller than 4096-byte header page");
    }
    if (header_.magic != kMagic) {
        return makeError(FormatErrorCode::InvalidMagic, "Invalid MAIR magic bytes");
    }
    if (header_.format_major != kFormatMajor) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported MAIR major format version");
    }
    if (!hasFlag(header_.flags, HeaderFlag::Complete)) {
        return makeError(FormatErrorCode::IncompleteFile, "MAIR file does not have Complete flag set");
    }
    if (header_.file_size != bytes_.size()) {
        return makeError(FormatErrorCode::InvalidHeader, "FileHeader file_size does not match buffer size");
    }

    const U32 expected_crc = computeHeaderCrc32c(header_);
    if (header_.header_crc32c != expected_crc) {
        return makeError(FormatErrorCode::ChecksumMismatch, "FileHeader CRC-32C mismatch");
    }

    if (const auto track_status = validateTrackDesc(header_.track); !track_status) {
        return track_status;
    }

    const bool header_compressed = hasFlag(header_.flags, HeaderFlag::CompressedBlocks);
    const bool track_compressed = header_.track.compression != BlockCompression::None;
    if (header_compressed != track_compressed) {
        return makeError(FormatErrorCode::InvalidHeader, "Header CompressedBlocks flag mismatches TrackDesc compression");
    }

    if (header_.source_path_length > 0u) {
        if (header_.source_path_offset < sizeof(FileHeader)) {
            return makeError(FormatErrorCode::InvalidHeader, "source_path_offset overlaps FileHeader");
        }
        const auto path_end = checkedAdd(header_.source_path_offset, header_.source_path_length);
        if (!path_end.has_value() || *path_end > header_.file_size) {
            return makeError(FormatErrorCode::InvalidHeader, "source_path range exceeds file_size");
        }
        if (header_.source_path_offset < kPageAlignment && *path_end > kPageAlignment) {
            return makeError(FormatErrorCode::InvalidHeader, "Inline source_path crosses header page boundary");
        }
    }

    if (header_.section_count == 0u) {
        return makeError(FormatErrorCode::InvalidSectionTable, "section_count must be at least 1");
    }
    if (!isAligned(header_.section_table_offset, kTableAlignment)) {
        return makeError(FormatErrorCode::InvalidAlignment, "SectionTable offset must be 8-byte aligned");
    }
    if (header_.section_table_offset < kPageAlignment) {
        return makeError(FormatErrorCode::InvalidSectionTable, "SectionTable overlaps header page");
    }
    const auto table_bytes = checkedMul(header_.section_count, sizeof(SectionEntry));
    if (!table_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "SectionTable byte size overflow");
    }
    const auto table_end = checkedAdd(header_.section_table_offset, *table_bytes);
    if (!table_end.has_value() || *table_end > header_.file_size) {
        return makeError(FormatErrorCode::InvalidSectionTable, "SectionTable exceeds file_size");
    }

    return {};
}

Result<void> validateBlockTableSection(
    std::span<const Byte> block_table_bytes_,
    std::span<const Byte> sample_bytes_,
    const TrackDesc& track_,
    bool verify_block_crc_
) {
    const U64 expected_blocks = track_.blockCount();
    const auto expected_size = checkedMul(expected_blocks, sizeof(BlockEntry));
    if (!expected_size.has_value() || block_table_bytes_.size() != *expected_size) {
        return makeError(FormatErrorCode::CorruptedSection, "BTBL size does not match expected block count");
    }

    const U32 bpf = track_.bytesPerFrame();
    U64 total_frames_accum = 0u;

    for (U64 block_index = 0u; block_index < expected_blocks; ++block_index) {
        const auto entry_res = readPod<BlockEntry>(block_table_bytes_, block_index * sizeof(BlockEntry));
        if (!entry_res) {
            return std::unexpected(entry_res.error());
        }
        const BlockEntry& entry = *entry_res;

        const U32 expected_frames = computeBlockFrameCount(track_, block_index);
        if (entry.frame_count != expected_frames) {
            return makeError(FormatErrorCode::CorruptedSection, "BlockEntry frame_count mismatch");
        }
        const auto expected_uncompressed = checkedMul(entry.frame_count, bpf);
        if (!expected_uncompressed.has_value() || entry.uncompressed_size != *expected_uncompressed) {
            return makeError(FormatErrorCode::CorruptedSection, "BlockEntry uncompressed_size mismatch");
        }

        const auto block_end = checkedAdd(entry.byte_offset, entry.compressed_size);
        if (!block_end.has_value() || *block_end > sample_bytes_.size()) {
            return makeError(FormatErrorCode::CorruptedSection, "BlockEntry payload exceeds SAMP section");
        }

        if (verify_block_crc_ && entry.crc32c != 0u) {
            const auto payload = sample_bytes_.subspan(
                static_cast<USize>(entry.byte_offset),
                static_cast<USize>(entry.compressed_size)
            );
            if (computeCrc32c(payload) != entry.crc32c) {
                return makeError(FormatErrorCode::ChecksumMismatch, "Compressed sample block CRC-32C mismatch");
            }
        }

        total_frames_accum += entry.frame_count;
    }

    if (total_frames_accum != track_.total_frames) {
        return makeError(FormatErrorCode::CorruptedSection, "BTBL frame count sum mismatches TrackDesc total_frames");
    }

    return {};
}

Result<void> validateMetadataSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
) {
    const auto header_res = readPod<MetadataHeader>(section_bytes_, 0u);
    if (!header_res) {
        return makeError(FormatErrorCode::CorruptedSection, "META section smaller than MetadataHeader");
    }
    const MetadataHeader& meta = *header_res;
    if (meta.version != kMetadataSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported META section version");
    }

    const U64 section_size = section_bytes_.size();
    const auto pool_end = checkedAdd(meta.string_pool_offset, meta.string_pool_size);
    if (!pool_end.has_value() || *pool_end > section_size) {
        return makeError(FormatErrorCode::CorruptedSection, "META string pool exceeds section bounds");
    }
    if (meta.string_pool_size > 0u && meta.string_pool_offset < sizeof(MetadataHeader)) {
        return makeError(FormatErrorCode::CorruptedSection, "META string pool overlaps MetadataHeader");
    }

    if (const auto status = detail::validateTableRef(meta.loops, sizeof(LoopPoint), section_size); !status) {
        return status;
    }
    if (const auto status = detail::validateTableRef(meta.markers, sizeof(MarkerEntry), section_size); !status) {
        return status;
    }
    if (const auto status = detail::validateTableRef(meta.tempo_events, sizeof(TempoEvent), section_size); !status) {
        return status;
    }
    if (const auto status = detail::validateTableRef(meta.tags, sizeof(TagEntry), section_size); !status) {
        return status;
    }
    if (const auto status = detail::validateTableRef(meta.channel_roles, sizeof(ChannelRole), section_size); !status) {
        return status;
    }

    if (meta.channel_roles.count != 0u && meta.channel_roles.count != track_.channel_count) {
        return makeError(FormatErrorCode::CorruptedSection, "META channel_roles count mismatches TrackDesc channel_count");
    }

    for (U32 index = 0u; index < meta.loops.count; ++index) {
        const auto loop_res = readPod<LoopPoint>(section_bytes_, meta.loops.offset + static_cast<U64>(index) * sizeof(LoopPoint));
        if (!loop_res) {
            return std::unexpected(loop_res.error());
        }
        if (loop_res->start_frame > loop_res->end_frame || loop_res->end_frame > track_.total_frames) {
            return makeError(FormatErrorCode::CorruptedSection, "META LoopPoint frame range out of bounds");
        }
        if (const auto status = detail::validateStringRef(loop_res->name, meta.string_pool_size); !status) {
            return status;
        }
    }

    for (U32 index = 0u; index < meta.markers.count; ++index) {
        const auto marker_res = readPod<MarkerEntry>(section_bytes_, meta.markers.offset + static_cast<U64>(index) * sizeof(MarkerEntry));
        if (!marker_res) {
            return std::unexpected(marker_res.error());
        }
        const auto marker_end = checkedAdd(marker_res->start_frame, marker_res->length_frames);
        if (!marker_end.has_value() || *marker_end > track_.total_frames) {
            return makeError(FormatErrorCode::CorruptedSection, "META MarkerEntry frame range out of bounds");
        }
        if (const auto status = detail::validateStringRef(marker_res->label, meta.string_pool_size); !status) {
            return status;
        }
        if (const auto status = detail::validateStringRef(marker_res->comment, meta.string_pool_size); !status) {
            return status;
        }
    }

    for (U32 index = 0u; index < meta.tempo_events.count; ++index) {
        const auto tempo_res = readPod<TempoEvent>(section_bytes_, meta.tempo_events.offset + static_cast<U64>(index) * sizeof(TempoEvent));
        if (!tempo_res) {
            return std::unexpected(tempo_res.error());
        }
        if (tempo_res->frame > track_.total_frames) {
            return makeError(FormatErrorCode::CorruptedSection, "META TempoEvent frame exceeds total_frames");
        }
        if (hasFlag(tempo_res->flags, TempoEventFlag::HasTempo) && (!std::isfinite(tempo_res->bpm) || tempo_res->bpm <= 0.0)) {
            return makeError(FormatErrorCode::CorruptedSection, "META TempoEvent has invalid BPM");
        }
    }

    for (U32 index = 0u; index < meta.tags.count; ++index) {
        const auto tag_res = readPod<TagEntry>(section_bytes_, meta.tags.offset + static_cast<U64>(index) * sizeof(TagEntry));
        if (!tag_res) {
            return std::unexpected(tag_res.error());
        }
        if (const auto status = detail::validateStringRef(tag_res->key, meta.string_pool_size); !status) {
            return status;
        }
        if (const auto status = detail::validateStringRef(tag_res->value, meta.string_pool_size); !status) {
            return status;
        }
    }

    return {};
}

Result<void> validateLoudnessSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
) {
    const auto header_res = readPod<LoudnessSummaryHeader>(section_bytes_, 0u);
    if (!header_res) {
        return makeError(FormatErrorCode::CorruptedSection, "PEAK section smaller than LoudnessSummaryHeader");
    }
    const LoudnessSummaryHeader& summary = *header_res;
    if (summary.version != kLoudnessSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported PEAK section version");
    }
    if (summary.channel_count != track_.channel_count) {
        return makeError(FormatErrorCode::CorruptedSection, "PEAK channel_count mismatches TrackDesc");
    }
    const auto channels_bytes = checkedMul(summary.channel_count, sizeof(ChannelMetrics));
    if (!channels_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "PEAK channel metrics size overflow");
    }
    const auto expected_size = checkedAdd(sizeof(LoudnessSummaryHeader), *channels_bytes);
    if (!expected_size.has_value() || section_bytes_.size() != *expected_size) {
        return makeError(FormatErrorCode::CorruptedSection, "PEAK section size mismatch");
    }
    return {};
}

Result<void> validateWaveformSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
) {
    const auto header_res = readPod<WaveformHeader>(section_bytes_, 0u);
    if (!header_res) {
        return makeError(FormatErrorCode::CorruptedSection, "WAVE section smaller than WaveformHeader");
    }
    const WaveformHeader& wave = *header_res;
    if (wave.version != kWaveformSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported WAVE section version");
    }
    if (!isPowerOfTwo(wave.base_frames_per_bucket) || !isPowerOfTwo(wave.decimation_factor) || wave.decimation_factor < 2u) {
        return makeError(FormatErrorCode::CorruptedSection, "WAVE bucket/decimation parameters invalid");
    }
    if (wave.channel_count != track_.channel_count) {
        return makeError(FormatErrorCode::CorruptedSection, "WAVE channel_count mismatches TrackDesc");
    }
    const U32 bucket_size = bucketByteSize(wave.bucket_format);
    if (bucket_size == 0u) {
        return makeError(FormatErrorCode::CorruptedSection, "WAVE bucket_format is unknown");
    }

    const auto descs_bytes = checkedMul(wave.level_count, sizeof(WaveformLevelDesc));
    if (!descs_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "WAVE level descriptor size overflow");
    }
    const auto descs_end = checkedAdd(sizeof(WaveformHeader), *descs_bytes);
    if (!descs_end.has_value() || *descs_end > section_bytes_.size()) {
        return makeError(FormatErrorCode::CorruptedSection, "WAVE level descriptors exceed section bounds");
    }
    if (wave.data_offset < *descs_end || !isAligned(wave.data_offset, kSectionAlignment) || wave.data_offset > section_bytes_.size()) {
        return makeError(FormatErrorCode::CorruptedSection, "WAVE data_offset is invalid or misaligned");
    }

    U32 prev_frames_per_bucket = 0u;
    for (U16 level = 0u; level < wave.level_count; ++level) {
        const auto desc_res = readPod<WaveformLevelDesc>(
            section_bytes_,
            sizeof(WaveformHeader) + static_cast<U64>(level) * sizeof(WaveformLevelDesc)
        );
        if (!desc_res) {
            return std::unexpected(desc_res.error());
        }
        const WaveformLevelDesc& desc = *desc_res;
        if (desc.frames_per_bucket == 0u || (level > 0u && desc.frames_per_bucket <= prev_frames_per_bucket)) {
            return makeError(FormatErrorCode::CorruptedSection, "WAVE levels must have strictly increasing frames_per_bucket");
        }
        prev_frames_per_bucket = desc.frames_per_bucket;

        const auto min_channel_bytes = checkedMul(desc.buckets_per_channel, bucket_size);
        if (!min_channel_bytes.has_value() || desc.channel_stride_bytes < *min_channel_bytes) {
            return makeError(FormatErrorCode::CorruptedSection, "WAVE channel_stride_bytes smaller than bucket data");
        }
        const auto level_bytes = checkedMul(desc.channel_stride_bytes, wave.channel_count);
        if (!level_bytes.has_value()) {
            return makeError(FormatErrorCode::IntegerOverflow, "WAVE level byte size overflow");
        }
        if (desc.byte_offset < wave.data_offset) {
            return makeError(FormatErrorCode::CorruptedSection, "WAVE level byte_offset precedes data_offset");
        }
        const auto level_end = checkedAdd(desc.byte_offset, *level_bytes);
        if (!level_end.has_value() || *level_end > section_bytes_.size()) {
            return makeError(FormatErrorCode::CorruptedSection, "WAVE level payload exceeds section bounds");
        }
    }

    return {};
}

Result<void> validateSilenceSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
) {
    const auto header_res = readPod<SilenceHeader>(section_bytes_, 0u);
    if (!header_res) {
        return makeError(FormatErrorCode::CorruptedSection, "SLNC section smaller than SilenceHeader");
    }
    const SilenceHeader& silence = *header_res;
    if (silence.version != kSilenceSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported SLNC section version");
    }
    if (silence.leading_silence_frames > track_.total_frames || silence.trailing_silence_frames > track_.total_frames) {
        return makeError(FormatErrorCode::CorruptedSection, "SLNC leading/trailing silence exceeds total_frames");
    }

    const auto spans_bytes = checkedMul(silence.span_count, sizeof(SilenceSpan));
    if (!spans_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "SLNC span array size overflow");
    }
    const auto expected_size = checkedAdd(sizeof(SilenceHeader), *spans_bytes);
    if (!expected_size.has_value() || section_bytes_.size() != *expected_size) {
        return makeError(FormatErrorCode::CorruptedSection, "SLNC section size mismatch");
    }

    U64 prev_end = 0u;
    for (U32 index = 0u; index < silence.span_count; ++index) {
        const auto span_res = readPod<SilenceSpan>(
            section_bytes_,
            sizeof(SilenceHeader) + static_cast<U64>(index) * sizeof(SilenceSpan)
        );
        if (!span_res) {
            return std::unexpected(span_res.error());
        }
        const auto span_end = checkedAdd(span_res->start_frame, span_res->frame_count);
        if (!span_end.has_value() || *span_end > track_.total_frames) {
            return makeError(FormatErrorCode::CorruptedSection, "SLNC span exceeds total_frames");
        }
        if (index > 0u && span_res->start_frame < prev_end) {
            return makeError(FormatErrorCode::CorruptedSection, "SLNC spans are unsorted or overlapping");
        }
        prev_end = *span_end;
    }

    return {};
}

Result<void> validateBeatGridSection(
    std::span<const Byte> section_bytes_,
    const TrackDesc& track_
) {
    const auto header_res = readPod<BeatGridHeader>(section_bytes_, 0u);
    if (!header_res) {
        return makeError(FormatErrorCode::CorruptedSection, "BEAT section smaller than BeatGridHeader");
    }
    const BeatGridHeader& beat_grid = *header_res;
    if (beat_grid.version != kBeatGridSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported BEAT section version");
    }
    if (!std::isfinite(beat_grid.estimated_bpm) || beat_grid.estimated_bpm < 0.0) {
        return makeError(FormatErrorCode::CorruptedSection, "BEAT estimated_bpm is invalid");
    }
    if (!std::isfinite(beat_grid.bpm_confidence) || beat_grid.bpm_confidence < 0.0f || beat_grid.bpm_confidence > 1.0f) {
        return makeError(FormatErrorCode::CorruptedSection, "BEAT bpm_confidence must be within [0, 1]");
    }

    const auto beats_bytes = checkedMul(beat_grid.beat_count, sizeof(BeatEvent));
    if (!beats_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "BEAT event array size overflow");
    }
    const auto expected_size = checkedAdd(sizeof(BeatGridHeader), *beats_bytes);
    if (!expected_size.has_value() || section_bytes_.size() != *expected_size) {
        return makeError(FormatErrorCode::CorruptedSection, "BEAT section size mismatch");
    }

    U64 prev_frame = 0u;
    for (U32 index = 0u; index < beat_grid.beat_count; ++index) {
        const auto event_res = readPod<BeatEvent>(
            section_bytes_,
            sizeof(BeatGridHeader) + static_cast<U64>(index) * sizeof(BeatEvent)
        );
        if (!event_res) {
            return std::unexpected(event_res.error());
        }
        if (event_res->frame >= track_.total_frames && track_.total_frames > 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "BEAT event frame exceeds total_frames");
        }
        if (index > 0u && event_res->frame <= prev_frame) {
            return makeError(FormatErrorCode::CorruptedSection, "BEAT events must be strictly ascending");
        }
        prev_frame = event_res->frame;
    }

    return {};
}

Result<FileHeader> validateContainer(
    std::span<const Byte> bytes_,
    const ValidationOptions& options_
) {
    const auto header_res = readPod<FileHeader>(bytes_, 0u);
    if (!header_res) {
        return makeError(FormatErrorCode::BufferTooSmall, "Buffer is smaller than FileHeader");
    }
    const FileHeader& header = *header_res;
    if (const auto status = validateHeader(bytes_, header); !status) {
        return std::unexpected(status.error());
    }

    std::vector<SectionEntry> entries;
    entries.reserve(header.section_count);

    std::vector<detail::ByteRange> occupied_ranges;
    occupied_ranges.reserve(static_cast<USize>(header.section_count) + 3u);
    occupied_ranges.push_back({0u, kPageAlignment});

    if (header.source_path_length > 0u && header.source_path_offset >= kPageAlignment) {
        occupied_ranges.push_back({
            header.source_path_offset,
            header.source_path_offset + header.source_path_length,
        });
    }

    occupied_ranges.push_back({
        header.section_table_offset,
        header.section_table_offset + static_cast<U64>(header.section_count) * sizeof(SectionEntry),
    });

    std::optional<SectionEntry> samples_entry;
    std::optional<SectionEntry> block_table_entry;

    for (U32 index = 0u; index < header.section_count; ++index) {
        const auto entry_res = readPod<SectionEntry>(
            bytes_,
            header.section_table_offset + static_cast<U64>(index) * sizeof(SectionEntry)
        );
        if (!entry_res) {
            return std::unexpected(entry_res.error());
        }
        const SectionEntry& entry = *entry_res;

        if (!options_.allow_unknown_sections && !detail::isKnownSectionId(entry.id)) {
            return makeError(FormatErrorCode::UnexpectedSection, "Encountered unknown SectionId");
        }
        if (!isPowerOfTwo(entry.alignment)) {
            return makeError(FormatErrorCode::InvalidAlignment, "SectionEntry alignment must be a power of two");
        }
        if (!isAligned(entry.offset, entry.alignment)) {
            return makeError(FormatErrorCode::InvalidAlignment, "Section offset violates alignment requirement");
        }
        const auto section_end = checkedAdd(entry.offset, entry.stored_size);
        if (!section_end.has_value() || *section_end > header.file_size) {
            return makeError(FormatErrorCode::InvalidSectionTable, "Section range exceeds file_size");
        }

        for (const auto& existing : entries) {
            if (existing.id == entry.id) {
                return makeError(FormatErrorCode::DuplicateSection, "Duplicate SectionId in SectionTable");
            }
        }

        if (options_.verify_section_crc && entry.crc32c != 0u) {
            const auto payload = bytes_.subspan(
                static_cast<USize>(entry.offset),
                static_cast<USize>(entry.stored_size)
            );
            if (computeCrc32c(payload) != entry.crc32c) {
                return makeError(FormatErrorCode::ChecksumMismatch, "Section payload CRC-32C mismatch");
            }
        }

        if (entry.stored_size > 0u) {
            occupied_ranges.push_back({entry.offset, *section_end});
        }

        if (entry.id == SectionId::Samples) {
            samples_entry = entry;
        } else if (entry.id == SectionId::BlockTable) {
            block_table_entry = entry;
        }

        entries.push_back(entry);
    }

    std::sort(
        occupied_ranges.begin(),
        occupied_ranges.end(),
        [](const detail::ByteRange& lhs_, const detail::ByteRange& rhs_) noexcept {
            return lhs_.begin < rhs_.begin;
        }
    );
    for (USize index = 1u; index < occupied_ranges.size(); ++index) {
        if (occupied_ranges[index].begin < occupied_ranges[index - 1u].end) {
            return makeError(FormatErrorCode::OverlappingSections, "Detected overlapping sections or reserved regions");
        }
    }

    if (!samples_entry.has_value()) {
        return makeError(FormatErrorCode::MissingRequiredSection, "Required SAMP section is missing");
    }
    if (!isAligned(samples_entry->offset, kPageAlignment)) {
        return makeError(FormatErrorCode::InvalidAlignment, "SAMP section must be 4096-byte page aligned");
    }

    const U64 expected_logical_samples = *header.track.logicalSampleBytes();
    if (samples_entry->logical_size != expected_logical_samples) {
        return makeError(FormatErrorCode::CorruptedSection, "SAMP logical_size mismatches TrackDesc");
    }

    const auto sample_bytes = bytes_.subspan(
        static_cast<USize>(samples_entry->offset),
        static_cast<USize>(samples_entry->stored_size)
    );

    if (header.track.compression == BlockCompression::None) {
        if (block_table_entry.has_value()) {
            return makeError(FormatErrorCode::UnexpectedSection, "Uncompressed MAIR must not contain BTBL section");
        }
        if (samples_entry->stored_size != expected_logical_samples) {
            return makeError(FormatErrorCode::CorruptedSection, "Uncompressed SAMP stored_size mismatches logical_size");
        }
    } else {
        if (!block_table_entry.has_value()) {
            return makeError(FormatErrorCode::MissingRequiredSection, "Compressed MAIR requires BTBL section");
        }
        const auto block_table_bytes = bytes_.subspan(
            static_cast<USize>(block_table_entry->offset),
            static_cast<USize>(block_table_entry->stored_size)
        );
        if (const auto status = validateBlockTableSection(
                block_table_bytes,
                sample_bytes,
                header.track,
                options_.verify_block_crc
            );
            !status) {
            return std::unexpected(status.error());
        }
    }

    if (options_.validate_known_section_payloads) {
        for (const auto& entry : entries) {
            const auto payload = bytes_.subspan(
                static_cast<USize>(entry.offset),
                static_cast<USize>(entry.stored_size)
            );
            Result<void> status{};
            switch (entry.id) {
                case SectionId::Metadata:
                    status = validateMetadataSection(payload, header.track);
                    break;
                case SectionId::AnalysisSummary:
                    status = validateLoudnessSection(payload, header.track);
                    break;
                case SectionId::WaveformPyramid:
                    status = validateWaveformSection(payload, header.track);
                    break;
                case SectionId::SilenceSpans:
                    status = validateSilenceSection(payload, header.track);
                    break;
                case SectionId::BeatGrid:
                    status = validateBeatGridSection(payload, header.track);
                    break;
                case SectionId::Samples:
                case SectionId::BlockTable:
                default:
                    break;
            }
            if (!status) {
                return std::unexpected(status.error());
            }
        }
    }

    return header;
}

} // namespace Melosyne::Format::Mair

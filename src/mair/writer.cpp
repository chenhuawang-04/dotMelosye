#include "MelosyneFormat/Mair/Writer.hpp"

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Mair/Validation.hpp"

#include <cstring>
#include <unordered_map>
#include <utility>

namespace Melosyne::Format::Mair {
namespace detail {

inline void padToAlignment(std::vector<Byte>& buffer_, U64 alignment_) {
    const auto aligned = alignUp(buffer_.size(), alignment_);
    if (aligned.has_value() && *aligned > buffer_.size()) {
        buffer_.resize(static_cast<USize>(*aligned), Byte{0});
    }
}

template <typename PodT>
    requires std::is_trivially_copyable_v<PodT>
inline void appendPod(std::vector<Byte>& buffer_, const PodT& value_) {
    const USize old_size = buffer_.size();
    buffer_.resize(old_size + sizeof(PodT));
    std::memcpy(buffer_.data() + old_size, &value_, sizeof(PodT));
}

inline void appendBytes(std::vector<Byte>& buffer_, std::span<const Byte> bytes_) {
    if (bytes_.empty()) {
        return;
    }
    const USize old_size = buffer_.size();
    buffer_.resize(old_size + bytes_.size());
    std::memcpy(buffer_.data() + old_size, bytes_.data(), bytes_.size());
}

class StringPoolBuilder {
public:
    [[nodiscard]] StringRef intern(std::string_view text_) {
        if (text_.empty()) {
            return StringRef{0u, 0u};
        }
        const std::string key(text_);
        if (const auto it = offsets.find(key); it != offsets.end()) {
            return it->second;
        }
        const StringRef ref{
            static_cast<U32>(pool.size()),
            static_cast<U32>(text_.size()),
        };
        const auto raw = std::as_bytes(std::span<const char>(text_.data(), text_.size()));
        appendBytes(pool, raw);
        pool.push_back(Byte{0});
        offsets.emplace(key, ref);
        return ref;
    }

    [[nodiscard]] std::span<const Byte> bytes() const noexcept { return pool; }

private:
    std::vector<Byte>                        pool{};
    std::unordered_map<std::string, StringRef> offsets{};
};

[[nodiscard]] inline Result<std::vector<Byte>> serializeMetadata(
    const MetadataInput& input_,
    const TrackDesc& track_
) {
    if (!input_.channel_roles.empty() && input_.channel_roles.size() != track_.channel_count) {
        return makeError(FormatErrorCode::InvalidArgument, "META channel_roles count must match channel_count");
    }

    std::vector<Byte> section(sizeof(MetadataHeader), Byte{0});
    StringPoolBuilder string_pool{};

    MetadataHeader header{};
    header.version = kMetadataSectionVersion;
    header.flags = input_.flags;
    header.musical = input_.musical;
    header.bwf_time_reference = input_.bwf_time_reference;

    if (!input_.loops.empty()) {
        padToAlignment(section, kTableAlignment);
        header.loops.offset = static_cast<U32>(section.size());
        header.loops.count = static_cast<U32>(input_.loops.size());
        for (const auto& loop_in : input_.loops) {
            if (loop_in.start_frame > loop_in.end_frame || loop_in.end_frame > track_.total_frames) {
                return makeError(FormatErrorCode::InvalidArgument, "LoopPoint frame range out of bounds");
            }
            LoopPoint pod{};
            pod.start_frame = loop_in.start_frame;
            pod.end_frame = loop_in.end_frame;
            pod.id = loop_in.id;
            pod.play_count = loop_in.play_count;
            pod.name = string_pool.intern(loop_in.name);
            pod.type = loop_in.type;
            pod.flags = loop_in.flags;
            appendPod(section, pod);
        }
    }

    if (!input_.markers.empty()) {
        padToAlignment(section, kTableAlignment);
        header.markers.offset = static_cast<U32>(section.size());
        header.markers.count = static_cast<U32>(input_.markers.size());
        for (const auto& marker_in : input_.markers) {
            const auto end_frame = checkedAdd(marker_in.start_frame, marker_in.length_frames);
            if (!end_frame.has_value() || *end_frame > track_.total_frames) {
                return makeError(FormatErrorCode::InvalidArgument, "MarkerEntry frame range out of bounds");
            }
            MarkerEntry pod{};
            pod.start_frame = marker_in.start_frame;
            pod.length_frames = marker_in.length_frames;
            pod.id = marker_in.id;
            pod.flags = marker_in.flags;
            pod.label = string_pool.intern(marker_in.label);
            pod.comment = string_pool.intern(marker_in.comment);
            appendPod(section, pod);
        }
    }

    if (!input_.tempo_events.empty()) {
        padToAlignment(section, kTableAlignment);
        header.tempo_events.offset = static_cast<U32>(section.size());
        header.tempo_events.count = static_cast<U32>(input_.tempo_events.size());
        for (const auto& tempo : input_.tempo_events) {
            appendPod(section, tempo);
        }
    }

    if (!input_.tags.empty()) {
        padToAlignment(section, kTableAlignment);
        header.tags.offset = static_cast<U32>(section.size());
        header.tags.count = static_cast<U32>(input_.tags.size());
        for (const auto& tag_in : input_.tags) {
            TagEntry pod{};
            pod.key = string_pool.intern(tag_in.key);
            pod.value = string_pool.intern(tag_in.value);
            appendPod(section, pod);
        }
    }

    if (!input_.channel_roles.empty()) {
        padToAlignment(section, kTableAlignment);
        header.channel_roles.offset = static_cast<U32>(section.size());
        header.channel_roles.count = static_cast<U32>(input_.channel_roles.size());
        for (const auto role : input_.channel_roles) {
            appendPod(section, role);
        }
    }

    const auto pool_bytes = string_pool.bytes();
    header.string_pool_offset = static_cast<U32>(section.size());
    header.string_pool_size = static_cast<U32>(pool_bytes.size());
    appendBytes(section, pool_bytes);

    if (const auto status = writePod(std::span<Byte>(section), 0u, header); !status) {
        return std::unexpected(status.error());
    }
    if (const auto status = validateMetadataSection(section, track_); !status) {
        return std::unexpected(status.error());
    }
    return section;
}

[[nodiscard]] inline Result<std::vector<Byte>> serializeLoudness(
    const LoudnessInput& input_,
    const TrackDesc& track_
) {
    if (input_.channels.size() != track_.channel_count) {
        return makeError(FormatErrorCode::InvalidArgument, "Loudness channels count must match channel_count");
    }
    LoudnessSummaryHeader header = input_.summary;
    header.version = kLoudnessSectionVersion;
    header.channel_count = track_.channel_count;

    std::vector<Byte> section;
    section.reserve(sizeof(LoudnessSummaryHeader) + input_.channels.size() * sizeof(ChannelMetrics));
    appendPod(section, header);
    for (const auto& metrics : input_.channels) {
        appendPod(section, metrics);
    }

    if (const auto status = validateLoudnessSection(section, track_); !status) {
        return std::unexpected(status.error());
    }
    return section;
}

[[nodiscard]] inline Result<std::vector<Byte>> serializeWaveform(
    const WaveformInput& input_,
    const TrackDesc& track_
) {
    const U32 bucket_size = bucketByteSize(input_.bucket_format);
    if (bucket_size == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Waveform bucket_format is unknown");
    }

    const U64 descs_end = sizeof(WaveformHeader) + input_.levels.size() * sizeof(WaveformLevelDesc);
    const auto data_offset_opt = alignUp(descs_end, kSectionAlignment);
    if (!data_offset_opt.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Waveform data_offset overflow");
    }

    WaveformHeader header{};
    header.version = kWaveformSectionVersion;
    header.base_frames_per_bucket = input_.base_frames_per_bucket;
    header.decimation_factor = input_.decimation_factor;
    header.level_count = static_cast<U16>(input_.levels.size());
    header.channel_count = track_.channel_count;
    header.bucket_format = input_.bucket_format;
    header.data_offset = *data_offset_opt;

    std::vector<Byte> section(static_cast<USize>(header.data_offset), Byte{0});
    std::vector<WaveformLevelDesc> descs;
    descs.reserve(input_.levels.size());

    for (const auto& level_in : input_.levels) {
        if (level_in.channel_bucket_bytes.size() != track_.channel_count) {
            return makeError(FormatErrorCode::InvalidArgument, "Waveform level channel count mismatch");
        }
        padToAlignment(section, 16u);
        const U64 expected_channel_bytes = static_cast<U64>(level_in.buckets_per_channel) * bucket_size;
        const auto stride_opt = alignUp(expected_channel_bytes, 16u);
        if (!stride_opt.has_value()) {
            return makeError(FormatErrorCode::IntegerOverflow, "Waveform channel stride overflow");
        }

        WaveformLevelDesc desc{};
        desc.byte_offset = section.size();
        desc.frames_per_bucket = level_in.frames_per_bucket;
        desc.buckets_per_channel = level_in.buckets_per_channel;
        desc.channel_stride_bytes = static_cast<U32>(*stride_opt);
        descs.push_back(desc);

        for (U16 channel = 0u; channel < track_.channel_count; ++channel) {
            const auto& ch_bytes = level_in.channel_bucket_bytes[channel];
            if (ch_bytes.size() != expected_channel_bytes) {
                return makeError(FormatErrorCode::InvalidArgument, "Waveform channel bucket byte length mismatch");
            }
            appendBytes(section, ch_bytes);
            if (*stride_opt > expected_channel_bytes) {
                section.resize(section.size() + static_cast<USize>(*stride_opt - expected_channel_bytes), Byte{0});
            }
        }
    }

    if (const auto status = writePod(std::span<Byte>(section), 0u, header); !status) {
        return std::unexpected(status.error());
    }
    for (USize index = 0u; index < descs.size(); ++index) {
        if (const auto status = writePod(
                std::span<Byte>(section),
                sizeof(WaveformHeader) + index * sizeof(WaveformLevelDesc),
                descs[index]
            );
            !status) {
            return std::unexpected(status.error());
        }
    }

    if (const auto status = validateWaveformSection(section, track_); !status) {
        return std::unexpected(status.error());
    }
    return section;
}

[[nodiscard]] inline Result<std::vector<Byte>> serializeSilence(
    const SilenceInput& input_,
    const TrackDesc& track_
) {
    SilenceHeader header{};
    header.version = kSilenceSectionVersion;
    header.threshold_db = input_.threshold_db;
    header.min_duration_ms = input_.min_duration_ms;
    header.span_count = static_cast<U32>(input_.spans.size());
    header.leading_silence_frames = input_.leading_silence_frames;
    header.trailing_silence_frames = input_.trailing_silence_frames;

    std::vector<Byte> section;
    section.reserve(sizeof(SilenceHeader) + input_.spans.size() * sizeof(SilenceSpan));
    appendPod(section, header);
    for (const auto& span : input_.spans) {
        appendPod(section, span);
    }

    if (const auto status = validateSilenceSection(section, track_); !status) {
        return std::unexpected(status.error());
    }
    return section;
}

[[nodiscard]] inline Result<std::vector<Byte>> serializeBeatGrid(
    const BeatGridInput& input_,
    const TrackDesc& track_
) {
    BeatGridHeader header{};
    header.version = kBeatGridSectionVersion;
    header.algorithm_id = input_.algorithm_id;
    header.flags = input_.flags;
    header.beat_count = static_cast<U32>(input_.beats.size());
    header.estimated_bpm = input_.estimated_bpm;
    header.bpm_confidence = input_.bpm_confidence;
    header.estimated_time_sig_num = input_.estimated_time_sig_num;
    header.estimated_time_sig_den = input_.estimated_time_sig_den;

    std::vector<Byte> section;
    section.reserve(sizeof(BeatGridHeader) + input_.beats.size() * sizeof(BeatEvent));
    appendPod(section, header);
    for (const auto& event : input_.beats) {
        appendPod(section, event);
    }

    if (const auto status = validateBeatGridSection(section, track_); !status) {
        return std::unexpected(status.error());
    }
    return section;
}

} // namespace detail

Result<MairBuilder> MairBuilder::create(MairHeaderInput header_input_) {
    TrackDesc check_track = header_input_.track;
    check_track.total_frames = 0u;
    if (const auto status = validateTrackDesc(check_track); !status) {
        return std::unexpected(status.error());
    }

    MairBuilder builder{};
    builder.header_input = std::move(header_input_);
    builder.header_input.track.total_frames = 0u;
    builder.buffer.resize(kPageAlignment, Byte{0});
    return builder;
}

Result<void> MairBuilder::appendUncompressedSamples(
    std::span<const Byte> raw_interleaved_,
    U64 frame_count_
) {
    if (header_input.track.compression != BlockCompression::None) {
        return makeError(
            FormatErrorCode::FormatMismatch,
            "Cannot append uncompressed samples when TrackDesc compression != None"
        );
    }
    const auto expected_bytes = checkedMul(frame_count_, header_input.track.bytesPerFrame());
    if (!expected_bytes.has_value() || raw_interleaved_.size() != *expected_bytes) {
        return makeError(
            FormatErrorCode::InvalidArgument,
            "raw_interleaved byte length does not match frame_count * bytesPerFrame"
        );
    }
    const auto new_total = checkedAdd(written_frames, frame_count_);
    if (!new_total.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Total frame count overflow");
    }

    detail::appendBytes(buffer, raw_interleaved_);
    written_frames = *new_total;
    return {};
}

Result<void> MairBuilder::appendCompressedBlock(
    std::span<const Byte> compressed_bytes_,
    U32 frame_count_
) {
    if (header_input.track.compression == BlockCompression::None) {
        return makeError(
            FormatErrorCode::FormatMismatch,
            "Cannot append compressed block when TrackDesc compression == None"
        );
    }
    if (has_partial_compressed_tail) {
        return makeError(
            FormatErrorCode::InvalidArgument,
            "Cannot append more blocks after a partial tail block"
        );
    }
    if (frame_count_ == 0u || frame_count_ > header_input.track.block_frame_count) {
        return makeError(
            FormatErrorCode::InvalidArgument,
            "Compressed block frame_count must be in [1, block_frame_count]"
        );
    }
    const auto uncompressed_bytes = checkedMul(frame_count_, header_input.track.bytesPerFrame());
    if (!uncompressed_bytes.has_value() || *uncompressed_bytes > 0xFFFFFFFFull) {
        return makeError(FormatErrorCode::IntegerOverflow, "Block uncompressed size overflow");
    }
    const auto new_total = checkedAdd(written_frames, frame_count_);
    if (!new_total.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Total frame count overflow");
    }

    BlockEntry entry{};
    entry.byte_offset = buffer.size() - kPageAlignment;
    entry.compressed_size = static_cast<U32>(compressed_bytes_.size());
    entry.uncompressed_size = static_cast<U32>(*uncompressed_bytes);
    entry.frame_count = frame_count_;
    entry.crc32c = computeCrc32c(compressed_bytes_);

    detail::appendBytes(buffer, compressed_bytes_);
    block_entries.push_back(entry);
    written_frames = *new_total;
    if (frame_count_ < header_input.track.block_frame_count) {
        has_partial_compressed_tail = true;
    }
    return {};
}

void MairBuilder::setMetadata(MetadataInput metadata_) {
    metadata_input = std::move(metadata_);
}

void MairBuilder::setLoudness(LoudnessInput loudness_) {
    loudness_input = std::move(loudness_);
}

void MairBuilder::setWaveform(WaveformInput waveform_) {
    waveform_input = std::move(waveform_);
}

void MairBuilder::setSilence(SilenceInput silence_) {
    silence_input = std::move(silence_);
}

void MairBuilder::setBeatGrid(BeatGridInput beat_grid_) {
    beat_grid_input = std::move(beat_grid_);
}

Result<void> MairBuilder::addCustomSection(
    SectionId id_,
    std::span<const Byte> payload_,
    U32 alignment_
) {
    if (!isPowerOfTwo(alignment_) || alignment_ < kTableAlignment) {
        return makeError(FormatErrorCode::InvalidAlignment, "Custom section alignment must be a power of two >= 8");
    }
    if (id_ == SectionId::Samples || id_ == SectionId::BlockTable) {
        return makeError(FormatErrorCode::InvalidArgument, "Reserved SectionId cannot be added as custom section");
    }
    custom_sections.push_back(CustomSectionInput{
        id_,
        alignment_,
        std::vector<Byte>(payload_.begin(), payload_.end()),
    });
    return {};
}

Result<std::vector<Byte>> MairBuilder::finalize() && {
    TrackDesc final_track = header_input.track;
    final_track.total_frames = written_frames;

    if (const auto status = validateTrackDesc(final_track); !status) {
        return std::unexpected(status.error());
    }

    const U64 samples_stored_size = buffer.size() - kPageAlignment;
    const U64 samples_logical_size = *final_track.logicalSampleBytes();
    const auto samples_span = std::span<const Byte>(
        buffer.data() + kPageAlignment,
        static_cast<USize>(samples_stored_size)
    );

    std::vector<SectionEntry> sections;
    sections.push_back(SectionEntry{
        SectionId::Samples,
        SectionFlag::None,
        kPageAlignment,
        samples_stored_size,
        samples_logical_size,
        computeCrc32c(samples_span),
        kPageAlignment,
    });

    auto append_section = [&](SectionId id_, std::span<const Byte> payload_, U32 alignment_) {
        detail::padToAlignment(buffer, alignment_);
        const U64 offset = buffer.size();
        detail::appendBytes(buffer, payload_);
        sections.push_back(SectionEntry{
            id_,
            SectionFlag::None,
            offset,
            payload_.size(),
            payload_.size(),
            computeCrc32c(payload_),
            alignment_,
        });
    };

    if (final_track.compression != BlockCompression::None) {
        std::vector<Byte> btbl_bytes;
        btbl_bytes.reserve(block_entries.size() * sizeof(BlockEntry));
        for (const auto& entry : block_entries) {
            detail::appendPod(btbl_bytes, entry);
        }
        append_section(SectionId::BlockTable, btbl_bytes, kSectionAlignment);
    }

    if (metadata_input.has_value()) {
        const auto bytes_res = detail::serializeMetadata(*metadata_input, final_track);
        if (!bytes_res) {
            return std::unexpected(bytes_res.error());
        }
        append_section(SectionId::Metadata, *bytes_res, kSectionAlignment);
    }

    if (loudness_input.has_value()) {
        const auto bytes_res = detail::serializeLoudness(*loudness_input, final_track);
        if (!bytes_res) {
            return std::unexpected(bytes_res.error());
        }
        append_section(SectionId::AnalysisSummary, *bytes_res, kSectionAlignment);
    }

    if (waveform_input.has_value()) {
        const auto bytes_res = detail::serializeWaveform(*waveform_input, final_track);
        if (!bytes_res) {
            return std::unexpected(bytes_res.error());
        }
        append_section(SectionId::WaveformPyramid, *bytes_res, kSectionAlignment);
    }

    if (silence_input.has_value()) {
        const auto bytes_res = detail::serializeSilence(*silence_input, final_track);
        if (!bytes_res) {
            return std::unexpected(bytes_res.error());
        }
        append_section(SectionId::SilenceSpans, *bytes_res, kSectionAlignment);
    }

    if (beat_grid_input.has_value()) {
        const auto bytes_res = detail::serializeBeatGrid(*beat_grid_input, final_track);
        if (!bytes_res) {
            return std::unexpected(bytes_res.error());
        }
        append_section(SectionId::BeatGrid, *bytes_res, kSectionAlignment);
    }

    for (const auto& custom : custom_sections) {
        append_section(custom.id, custom.payload, custom.alignment);
    }

    U64 source_path_offset = 0u;
    const auto source_path_length = static_cast<U32>(header_input.source_path.size());
    if (source_path_length > 0u) {
        const auto path_bytes = std::as_bytes(
            std::span<const char>(header_input.source_path.data(), header_input.source_path.size())
        );
        if (source_path_length <= kMaxInlineSourcePath) {
            source_path_offset = kInlineSourcePathOffset;
            std::memcpy(buffer.data() + static_cast<USize>(source_path_offset), path_bytes.data(), path_bytes.size());
        } else {
            detail::padToAlignment(buffer, kTableAlignment);
            source_path_offset = buffer.size();
            detail::appendBytes(buffer, path_bytes);
        }
    }

    detail::padToAlignment(buffer, kSectionAlignment);
    const U64 section_table_offset = buffer.size();
    for (const auto& entry : sections) {
        detail::appendPod(buffer, entry);
    }

    FileHeader header{};
    header.magic = kMagic;
    header.format_major = kFormatMajor;
    header.format_minor = kFormatMinor;
    header.flags = HeaderFlag::Complete;
    if (final_track.compression != BlockCompression::None) {
        header.flags |= HeaderFlag::CompressedBlocks;
    }
    header.importer_version = header_input.importer_version;
    header.analysis_version = header_input.analysis_version;
    header.source_file_size = header_input.source_file_size;
    header.source_content_hash = header_input.source_content_hash;
    header.cache_key = header_input.cache_key;
    header.source_codec = header_input.source_codec;
    header.source_bit_depth = header_input.source_bit_depth;
    header.trimmed_leading_frames = header_input.trimmed_leading_frames;
    header.trimmed_trailing_frames = header_input.trimmed_trailing_frames;
    header.track = final_track;
    header.file_size = buffer.size();
    header.section_table_offset = section_table_offset;
    header.section_count = static_cast<U32>(sections.size());
    header.source_path_length = source_path_length;
    header.source_path_offset = source_path_offset;
    header.header_crc32c = computeHeaderCrc32c(header);

    if (const auto status = writePod(std::span<Byte>(buffer), 0u, header); !status) {
        return std::unexpected(status.error());
    }

    ValidationOptions verify_opts{};
    verify_opts.verify_section_crc = true;
    verify_opts.verify_block_crc = true;
    if (const auto verify_res = validateContainer(buffer, verify_opts); !verify_res) {
        return std::unexpected(verify_res.error());
    }

    return std::move(buffer);
}

} // namespace Melosyne::Format::Mair

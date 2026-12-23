#include "MelosyneFormat/Msir/Validation.hpp"

#include "MelosyneFormat/Core/Binary.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace Melosyne::Format::Msir {
namespace detail {

struct ByteRange {
    U64 begin{0u};
    U64 end{0u};
};

[[nodiscard]] constexpr bool isValidCompression(PayloadCompression compression_) noexcept {
    switch (compression_) {
        case PayloadCompression::None:
        case PayloadCompression::Lz4:
        case PayloadCompression::Zstd:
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

[[nodiscard]] constexpr bool isValidPreviewMode(PreviewMode mode_) noexcept {
    switch (mode_) {
        case PreviewMode::None:
        case PreviewMode::MonoMixedMinMaxF32:
        case PreviewMode::PerChannelMinMaxF32:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool isValidLoopType(LoopType type_) noexcept {
    switch (type_) {
        case LoopType::Forward:
        case LoopType::PingPong:
        case LoopType::Backward:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] inline Result<void> validateHeaderInternal(const FileHeader& header_) {
    if (header_.magic != kMagic) {
        return makeError(FormatErrorCode::InvalidMagic, "Invalid MSIR magic bytes");
    }
    if (header_.format_major != kFormatMajor) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported MSIR major format version");
    }
    if (!hasFlag(header_.flags, HeaderFlag::Complete)) {
        return makeError(FormatErrorCode::IncompleteFile, "MSIR file does not have Complete flag set");
    }

    const U32 expected_crc = computeHeaderCrc32c(header_);
    if (header_.header_crc32c != expected_crc) {
        return makeError(FormatErrorCode::ChecksumMismatch, "MSIR FileHeader CRC-32C mismatch");
    }

    if (const auto status = validateTrackDesc(header_.track); !status) {
        return status;
    }

    const bool header_compressed = hasFlag(header_.flags, HeaderFlag::CompressedPayload);
    const bool track_compressed = header_.track.compression != PayloadCompression::None;
    if (header_compressed != track_compressed) {
        return makeError(FormatErrorCode::InvalidHeader, "CompressedPayload flag mismatches SfxTrackDesc compression");
    }

    if (hasFlag(header_.flags, HeaderFlag::HasLoop)) {
        if (!isValidLoopType(header_.track.loop_type)) {
            return makeError(FormatErrorCode::InvalidHeader, "Invalid LoopType in SfxTrackDesc");
        }
        if (header_.loop.start_frame > header_.loop.end_frame ||
            header_.loop.end_frame > header_.track.total_frames) {
            return makeError(FormatErrorCode::InvalidHeader, "Inline SfxLoopRange exceeds total_frames");
        }
    }

    const SfxAnalysis& a = header_.analysis;
    if (!std::isfinite(a.sample_peak) || a.sample_peak < 0.0f ||
        !std::isfinite(a.rms) || a.rms < 0.0f ||
        !std::isfinite(a.active_rms) || a.active_rms < 0.0f) {
        return makeError(FormatErrorCode::InvalidHeader, "SfxAnalysis contains invalid peak/RMS values");
    }
    if (hasFlag(header_.flags, HeaderFlag::HasTruePeak) && !std::isfinite(a.true_peak_dbtp)) {
        return makeError(FormatErrorCode::InvalidHeader, "SfxAnalysis true_peak_dbtp is not finite");
    }
    if (hasFlag(header_.flags, HeaderFlag::HasDcOffset) && !std::isfinite(a.dc_offset)) {
        return makeError(FormatErrorCode::InvalidHeader, "SfxAnalysis dc_offset is not finite");
    }
    if (header_.track.total_frames > 0u) {
        if (a.peak_frame >= header_.track.total_frames) {
            return makeError(FormatErrorCode::InvalidHeader, "SfxAnalysis peak_frame exceeds total_frames");
        }
        if (hasFlag(header_.flags, HeaderFlag::HasAttackInfo) && a.attack_frame >= header_.track.total_frames) {
            return makeError(FormatErrorCode::InvalidHeader, "SfxAnalysis attack_frame exceeds total_frames");
        }
    }
    if (hasFlag(header_.flags, HeaderFlag::HasSilenceInfo)) {
        if (!std::isfinite(a.silence_threshold_db) ||
            a.leading_silence_frames > header_.track.total_frames ||
            a.trailing_silence_frames > header_.track.total_frames) {
            return makeError(FormatErrorCode::InvalidHeader, "SfxAnalysis silence metadata out of range");
        }
    }

    const U32 sample_align = sampleAlignmentBytes(header_.sample_alignment_log2);
    if (sample_align == 0u) {
        return makeError(FormatErrorCode::InvalidAlignment, "sample_alignment_log2 must be in [3, 12]");
    }
    if (header_.file_size < sizeof(FileHeader)) {
        return makeError(FormatErrorCode::InvalidHeader, "file_size smaller than FileHeader");
    }
    if (header_.samples_offset < sizeof(FileHeader) || !isAligned(header_.samples_offset, sample_align)) {
        return makeError(FormatErrorCode::InvalidAlignment, "samples_offset is invalid or misaligned");
    }

    const auto logical_opt = header_.track.logicalSampleBytes();
    if (!logical_opt.has_value() || *logical_opt > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Logical sample size exceeds MSIR 32-bit limit");
    }
    if (header_.samples_logical_size != static_cast<U32>(*logical_opt)) {
        return makeError(FormatErrorCode::InvalidHeader, "samples_logical_size mismatches SfxTrackDesc");
    }
    if (header_.track.compression == PayloadCompression::None &&
        header_.samples_stored_size != header_.samples_logical_size) {
        return makeError(FormatErrorCode::InvalidHeader, "Uncompressed samples_stored_size mismatches logical size");
    }

    const auto samples_end = checkedAdd(header_.samples_offset, header_.samples_stored_size);
    if (!samples_end.has_value() || *samples_end > header_.file_size) {
        return makeError(FormatErrorCode::InvalidHeader, "Samples range exceeds file_size");
    }

    if (!isValidPreviewMode(header_.preview_mode)) {
        return makeError(FormatErrorCode::InvalidHeader, "Invalid preview_mode");
    }
    const bool has_preview_flag = hasFlag(header_.flags, HeaderFlag::HasPreview);
    const bool has_preview_mode = header_.preview_mode != PreviewMode::None;
    if (has_preview_flag != has_preview_mode) {
        return makeError(FormatErrorCode::InvalidHeader, "HasPreview flag mismatches preview_mode");
    }
    if (has_preview_mode && header_.preview_bucket_count == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "Preview enabled with zero buckets");
    }
    if (!has_preview_mode && (header_.preview_offset != 0u || header_.preview_bucket_count != 0u)) {
        return makeError(FormatErrorCode::InvalidHeader, "Preview fields must be zero when preview_mode == None");
    }

    return {};
}

} // namespace detail

Result<void> validateTrackDesc(const SfxTrackDesc& track_) {
    if (track_.sample_rate == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "SfxTrackDesc sample_rate must be non-zero");
    }
    if (track_.channel_count == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "SfxTrackDesc channel_count must be non-zero");
    }
    if (bytesPerSample(track_.sample_format) == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "SfxTrackDesc sample_format is unknown");
    }
    if (!detail::isValidCompression(track_.compression)) {
        return makeError(FormatErrorCode::InvalidHeader, "SfxTrackDesc compression is invalid");
    }
    if (!detail::isValidChannelLayout(track_.layout_kind)) {
        return makeError(FormatErrorCode::InvalidHeader, "SfxTrackDesc layout_kind is invalid");
    }
    const auto logical = track_.logicalSampleBytes();
    if (!logical.has_value() || *logical > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "SfxTrackDesc logical sample bytes exceed MSIR limit");
    }
    return {};
}

Result<FileHeader> validateHeaderPrefix(std::span<const Byte> prefix_bytes_) {
    const auto header_res = readPod<FileHeader>(prefix_bytes_, 0u);
    if (!header_res) {
        return makeError(FormatErrorCode::BufferTooSmall, "Prefix smaller than 256-byte MSIR FileHeader");
    }
    if (const auto status = detail::validateHeaderInternal(*header_res); !status) {
        return std::unexpected(status.error());
    }
    return *header_res;
}

Result<FileHeader> validateContainer(
    std::span<const Byte> bytes_,
    const ValidationOptions& options_
) {
    const auto header_res = validateHeaderPrefix(bytes_);
    if (!header_res) {
        return std::unexpected(header_res.error());
    }
    const FileHeader& header = *header_res;

    if (header.file_size != bytes_.size()) {
        return makeError(FormatErrorCode::InvalidHeader, "FileHeader file_size does not match buffer size");
    }

    std::array<detail::ByteRange, 8> regions{};
    USize region_count = 0u;
    regions[region_count++] = {0u, sizeof(FileHeader)};

    auto add_metadata_region = [&](U64 offset_, U64 size_, U64 alignment_, std::string_view label_) -> Result<void> {
        if (size_ == 0u) {
            return {};
        }
        if (offset_ < sizeof(FileHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, label_);
        }
        if (!isAligned(offset_, alignment_)) {
            return makeError(FormatErrorCode::InvalidAlignment, label_);
        }
        const auto end = checkedAdd(offset_, size_);
        if (!end.has_value() || *end > header.samples_offset) {
            return makeError(FormatErrorCode::CorruptedSection, label_);
        }
        regions[region_count++] = {offset_, *end};
        return {};
    };

    if (header.source_path_length > 0u) {
        if (const auto status = add_metadata_region(
                header.source_path_offset,
                header.source_path_length,
                1u,
                "MSIR source_path range invalid"
            );
            !status) {
            return std::unexpected(status.error());
        }
    }

    if (header.channel_roles_offset != 0u) {
        const U64 roles_bytes = static_cast<U64>(header.track.channel_count) * sizeof(ChannelRole);
        if (const auto status = add_metadata_region(
                header.channel_roles_offset,
                roles_bytes,
                kTableAlignment,
                "MSIR channel_roles range invalid"
            );
            !status) {
            return std::unexpected(status.error());
        }
    }

    if (header.tag_count > 0u) {
        const auto tags_bytes = checkedMul(header.tag_count, sizeof(TagEntry));
        if (!tags_bytes.has_value()) {
            return makeError(FormatErrorCode::IntegerOverflow, "MSIR tag table overflow");
        }
        if (const auto status = add_metadata_region(
                header.tags_offset,
                *tags_bytes,
                kTableAlignment,
                "MSIR tags table range invalid"
            );
            !status) {
            return std::unexpected(status.error());
        }
        if (header.tag_string_pool_size > 0u) {
            if (const auto status = add_metadata_region(
                    header.tag_string_pool_offset,
                    header.tag_string_pool_size,
                    1u,
                    "MSIR tag string pool range invalid"
                );
                !status) {
                return std::unexpected(status.error());
            }
        }
        for (U32 index = 0u; index < header.tag_count; ++index) {
            const auto tag_res = readPod<TagEntry>(
                bytes_,
                static_cast<U64>(header.tags_offset) + static_cast<U64>(index) * sizeof(TagEntry)
            );
            if (!tag_res) {
                return std::unexpected(tag_res.error());
            }
            const auto key_end = checkedAdd(tag_res->key.offset, tag_res->key.length);
            const auto val_end = checkedAdd(tag_res->value.offset, tag_res->value.length);
            if (!key_end.has_value() || *key_end > header.tag_string_pool_size ||
                !val_end.has_value() || *val_end > header.tag_string_pool_size) {
                return makeError(FormatErrorCode::CorruptedSection, "MSIR TagEntry StringRef exceeds tag string pool");
            }
        }
    } else if (header.tags_offset != 0u || header.tag_string_pool_size != 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "Tag offsets must be zero when tag_count == 0");
    }

    if (header.preview_mode != PreviewMode::None) {
        const auto preview_bytes = computePreviewByteSize(
            header.preview_mode,
            header.preview_bucket_count,
            header.track.channel_count
        );
        if (!preview_bytes.has_value() || *preview_bytes == 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "MSIR preview byte size invalid");
        }
        if (const auto status = add_metadata_region(
                header.preview_offset,
                *preview_bytes,
                kPreviewAlignment,
                "MSIR preview range invalid"
            );
            !status) {
            return std::unexpected(status.error());
        }
    }

    if (header.samples_stored_size > 0u) {
        regions[region_count++] = {
            header.samples_offset,
            static_cast<U64>(header.samples_offset) + header.samples_stored_size,
        };
    }

    std::sort(
        regions.begin(),
        regions.begin() + static_cast<std::ptrdiff_t>(region_count),
        [](const detail::ByteRange& lhs_, const detail::ByteRange& rhs_) noexcept {
            return lhs_.begin < rhs_.begin;
        }
    );
    for (USize index = 1u; index < region_count; ++index) {
        if (regions[index].begin < regions[index - 1u].end) {
            return makeError(FormatErrorCode::OverlappingSections, "Detected overlapping regions in MSIR file");
        }
    }

    if (options_.verify_metadata_crc && header.metadata_crc32c != 0u) {
        const auto meta_span = bytes_.subspan(
            sizeof(FileHeader),
            static_cast<USize>(header.samples_offset - sizeof(FileHeader))
        );
        if (computeCrc32c(meta_span) != header.metadata_crc32c) {
            return makeError(FormatErrorCode::ChecksumMismatch, "MSIR metadata region CRC-32C mismatch");
        }
    }

    if (options_.verify_samples_crc && header.samples_crc32c != 0u) {
        const auto sample_span = bytes_.subspan(
            header.samples_offset,
            header.samples_stored_size
        );
        if (computeCrc32c(sample_span) != header.samples_crc32c) {
            return makeError(FormatErrorCode::ChecksumMismatch, "MSIR samples payload CRC-32C mismatch");
        }
    }

    return header;
}

} // namespace Melosyne::Format::Msir

#include "MelosyneFormat/Msir/Writer.hpp"

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Msir/Validation.hpp"

#include <cstring>
#include <limits>
#include <unordered_map>
#include <utility>

namespace Melosyne::Format::Msir {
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
    std::vector<Byte>                          pool{};
    std::unordered_map<std::string, StringRef> offsets{};
};

} // namespace detail

Result<MsirBuilder> MsirBuilder::create(MsirHeaderInput header_input_) {
    if (sampleAlignmentBytes(header_input_.sample_alignment_log2) == 0u) {
        return makeError(FormatErrorCode::InvalidAlignment, "sample_alignment_log2 must be in [3, 12]");
    }
    SfxTrackDesc check_track = header_input_.track;
    check_track.total_frames = 0u;
    if (const auto status = validateTrackDesc(check_track); !status) {
        return std::unexpected(status.error());
    }

    MsirBuilder builder{};
    builder.header_input = std::move(header_input_);
    builder.header_input.track.total_frames = 0u;
    return builder;
}

Result<void> MsirBuilder::setUncompressedSamples(
    std::span<const Byte> raw_interleaved_,
    U32 frame_count_
) {
    if (header_input.track.compression != PayloadCompression::None) {
        return makeError(
            FormatErrorCode::FormatMismatch,
            "Cannot set uncompressed samples when PayloadCompression != None"
        );
    }
    const auto expected_bytes = checkedMul(frame_count_, header_input.track.bytesPerFrame());
    if (!expected_bytes.has_value() || *expected_bytes > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Uncompressed sample byte size exceeds MSIR 32-bit limit");
    }
    if (raw_interleaved_.size() != *expected_bytes) {
        return makeError(
            FormatErrorCode::InvalidArgument,
            "raw_interleaved byte length does not match frame_count * bytesPerFrame"
        );
    }
    sample_payload.assign(raw_interleaved_.begin(), raw_interleaved_.end());
    frame_count = frame_count_;
    return {};
}

Result<void> MsirBuilder::setCompressedPayload(
    std::span<const Byte> compressed_bytes_,
    U32 frame_count_
) {
    if (header_input.track.compression == PayloadCompression::None) {
        return makeError(
            FormatErrorCode::FormatMismatch,
            "Cannot set compressed payload when PayloadCompression == None"
        );
    }
    const auto logical_bytes = checkedMul(frame_count_, header_input.track.bytesPerFrame());
    if (!logical_bytes.has_value() || *logical_bytes > std::numeric_limits<U32>::max() ||
        compressed_bytes_.size() > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Payload size exceeds MSIR 32-bit limit");
    }
    sample_payload.assign(compressed_bytes_.begin(), compressed_bytes_.end());
    frame_count = frame_count_;
    return {};
}

void MsirBuilder::setAnalysis(SfxAnalysis analysis_, HeaderFlag analysis_flags_) {
    analysis = analysis_;
    constexpr HeaderFlag kAllowedAnalysisFlags =
        HeaderFlag::HasTruePeak | HeaderFlag::HasDcOffset |
        HeaderFlag::HasAttackInfo | HeaderFlag::HasSilenceInfo;
    analysis_flags = analysis_flags_ & kAllowedAnalysisFlags;
}

void MsirBuilder::setLoop(SfxLoopRange loop_, LoopType loop_type_) {
    loop_range = loop_;
    loop_type = loop_type_;
}

void MsirBuilder::setChannelRoles(std::vector<ChannelRole> roles_) {
    channel_roles = std::move(roles_);
}

void MsirBuilder::addTag(std::string key_, std::string value_) {
    tags.push_back(TagInput{std::move(key_), std::move(value_)});
}

Result<void> MsirBuilder::setPreviewMono(std::span<const WaveformBucketMinMax> buckets_) {
    if (buckets_.empty() || buckets_.size() > std::numeric_limits<U16>::max()) {
        return makeError(FormatErrorCode::InvalidArgument, "Mono preview bucket count must be in [1, 65535]");
    }
    preview_mode = PreviewMode::MonoMixedMinMaxF32;
    preview_bucket_count = static_cast<U16>(buckets_.size());
    preview_buckets.assign(buckets_.begin(), buckets_.end());
    return {};
}

Result<void> MsirBuilder::setPreviewPerChannel(
    U16 buckets_per_channel_,
    std::span<const std::vector<WaveformBucketMinMax>> channel_buckets_
) {
    if (buckets_per_channel_ == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Per-channel preview requires buckets_per_channel > 0");
    }
    if (channel_buckets_.size() != header_input.track.channel_count) {
        return makeError(FormatErrorCode::InvalidArgument, "Preview channel count mismatches SfxTrackDesc");
    }
    preview_buckets.clear();
    preview_buckets.reserve(static_cast<USize>(buckets_per_channel_) * channel_buckets_.size());
    for (const auto& ch_vec : channel_buckets_) {
        if (ch_vec.size() != buckets_per_channel_) {
            return makeError(FormatErrorCode::InvalidArgument, "Preview channel bucket vector length mismatch");
        }
        preview_buckets.insert(preview_buckets.end(), ch_vec.begin(), ch_vec.end());
    }
    preview_mode = PreviewMode::PerChannelMinMaxF32;
    preview_bucket_count = buckets_per_channel_;
    return {};
}

Result<std::vector<Byte>> MsirBuilder::finalize() && {
    SfxTrackDesc final_track = header_input.track;
    final_track.total_frames = frame_count;
    final_track.loop_type = loop_range.has_value() ? loop_type : LoopType::Forward;

    if (const auto status = validateTrackDesc(final_track); !status) {
        return std::unexpected(status.error());
    }
    if (!channel_roles.empty() && channel_roles.size() != final_track.channel_count) {
        return makeError(FormatErrorCode::InvalidArgument, "channel_roles count must match channel_count");
    }

    const U32 sample_align = sampleAlignmentBytes(header_input.sample_alignment_log2);
    const U32 logical_bytes = static_cast<U32>(*final_track.logicalSampleBytes());

    std::vector<Byte> buffer(sizeof(FileHeader), Byte{0});

    // 1. SourcePath directly at 0x0100 (no 4KB padding hole!)
    U32 source_path_offset = 0u;
    const auto source_path_length = static_cast<U32>(header_input.source_path.size());
    if (source_path_length > 0u) {
        source_path_offset = static_cast<U32>(buffer.size());
        const auto path_raw = std::as_bytes(
            std::span<const char>(header_input.source_path.data(), header_input.source_path.size())
        );
        detail::appendBytes(buffer, path_raw);
    }

    // 2. Optional ChannelRoles
    U32 channel_roles_offset = 0u;
    if (!channel_roles.empty()) {
        detail::padToAlignment(buffer, kTableAlignment);
        channel_roles_offset = static_cast<U32>(buffer.size());
        for (const ChannelRole role : channel_roles) {
            detail::appendPod(buffer, role);
        }
    }

    // 3. Optional Tags + StringPool
    U32 tags_offset = 0u;
    const auto tag_count = static_cast<U32>(tags.size());
    U32 tag_string_pool_offset = 0u;
    U32 tag_string_pool_size = 0u;
    if (tag_count > 0u) {
        detail::padToAlignment(buffer, kTableAlignment);
        tags_offset = static_cast<U32>(buffer.size());
        detail::StringPoolBuilder pool{};
        for (const auto& tag_in : tags) {
            TagEntry pod{};
            pod.key = pool.intern(tag_in.key);
            pod.value = pool.intern(tag_in.value);
            detail::appendPod(buffer, pod);
        }
        const auto pool_bytes = pool.bytes();
        tag_string_pool_offset = static_cast<U32>(buffer.size());
        tag_string_pool_size = static_cast<U32>(pool_bytes.size());
        detail::appendBytes(buffer, pool_bytes);
    }

    // 4. Optional Mini-Waveform Preview (16B aligned)
    U32 preview_offset = 0u;
    if (preview_mode != PreviewMode::None) {
        detail::padToAlignment(buffer, kPreviewAlignment);
        preview_offset = static_cast<U32>(buffer.size());
        detail::appendBytes(buffer, std::as_bytes(std::span<const WaveformBucketMinMax>(preview_buckets)));
    }

    // 5. Align to sample_align (default 64B) and compute metadata CRC over [0x100, samples_offset)
    detail::padToAlignment(buffer, sample_align);
    if (buffer.size() > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "MSIR metadata exceeds 32-bit offset limit");
    }
    const auto samples_offset = static_cast<U32>(buffer.size());
    const U32 metadata_crc = computeCrc32c(
        std::span<const Byte>(buffer.data() + sizeof(FileHeader), samples_offset - sizeof(FileHeader))
    );

    // 6. Contiguous Samples Payload
    const auto final_size_opt = checkedAdd(samples_offset, sample_payload.size());
    if (!final_size_opt.has_value() || *final_size_opt > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "MSIR total file size exceeds 4 GiB limit");
    }
    detail::appendBytes(buffer, sample_payload);
    const U32 samples_crc = computeCrc32c(sample_payload);

    // 7. Fill & commit FileHeader
    FileHeader header{};
    header.magic = kMagic;
    header.format_major = kFormatMajor;
    header.format_minor = kFormatMinor;
    header.flags = HeaderFlag::Complete | analysis_flags;
    if (final_track.compression != PayloadCompression::None) {
        header.flags |= HeaderFlag::CompressedPayload;
    }
    if (loop_range.has_value()) {
        header.flags |= HeaderFlag::HasLoop;
        header.loop = *loop_range;
    }
    if (preview_mode != PreviewMode::None) {
        header.flags |= HeaderFlag::HasPreview;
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
    header.analysis = analysis;
    header.file_size = static_cast<U32>(buffer.size());
    header.source_path_offset = source_path_offset;
    header.source_path_length = source_path_length;
    header.tags_offset = tags_offset;
    header.tag_count = tag_count;
    header.tag_string_pool_offset = tag_string_pool_offset;
    header.tag_string_pool_size = tag_string_pool_size;
    header.preview_offset = preview_offset;
    header.preview_bucket_count = preview_bucket_count;
    header.preview_mode = preview_mode;
    header.sample_alignment_log2 = header_input.sample_alignment_log2;
    header.samples_offset = samples_offset;
    header.samples_stored_size = static_cast<U32>(sample_payload.size());
    header.samples_logical_size = logical_bytes;
    header.samples_crc32c = samples_crc;
    header.metadata_crc32c = metadata_crc;
    header.channel_roles_offset = channel_roles_offset;
    header.header_crc32c = computeHeaderCrc32c(header);

    if (const auto status = writePod(std::span<Byte>(buffer), 0u, header); !status) {
        return std::unexpected(status.error());
    }

    ValidationOptions verify_opts{};
    verify_opts.verify_metadata_crc = true;
    verify_opts.verify_samples_crc = true;
    if (const auto verify_res = validateContainer(buffer, verify_opts); !verify_res) {
        return std::unexpected(verify_res.error());
    }

    return std::move(buffer);
}

} // namespace Melosyne::Format::Msir

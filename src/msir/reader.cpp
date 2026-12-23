#include "MelosyneFormat/Msir/Reader.hpp"

namespace Melosyne::Format::Msir {

Result<MsirView> MsirView::parse(
    std::span<const Byte> bytes_,
    const ValidationOptions& options_
) {
    const auto header_res = validateContainer(bytes_, options_);
    if (!header_res) {
        return std::unexpected(header_res.error());
    }

    MsirView view{};
    view.file_bytes = bytes_;
    view.file_header = *header_res;
    return view;
}

std::optional<SfxLoopRange> MsirView::loop() const noexcept {
    if (!hasFlag(file_header.flags, HeaderFlag::HasLoop)) {
        return std::nullopt;
    }
    return file_header.loop;
}

std::string_view MsirView::sourcePath() const noexcept {
    if (file_header.source_path_length == 0u) {
        return {};
    }
    return std::string_view(
        reinterpret_cast<const char*>(file_bytes.data() + file_header.source_path_offset),
        file_header.source_path_length
    );
}

Result<ChannelRole> MsirView::channelRole(U16 index_) const {
    if (file_header.channel_roles_offset == 0u || index_ >= file_header.track.channel_count) {
        return makeError(FormatErrorCode::OutOfRange, "ChannelRole index out of range");
    }
    return readPod<ChannelRole>(
        file_bytes,
        static_cast<U64>(file_header.channel_roles_offset) + static_cast<U64>(index_) * sizeof(ChannelRole)
    );
}

Result<TagEntry> MsirView::tag(U32 index_) const {
    if (index_ >= file_header.tag_count) {
        return makeError(FormatErrorCode::OutOfRange, "Tag index out of range");
    }
    return readPod<TagEntry>(
        file_bytes,
        static_cast<U64>(file_header.tags_offset) + static_cast<U64>(index_) * sizeof(TagEntry)
    );
}

Result<std::string_view> MsirView::resolveTagString(StringRef ref_) const {
    const auto pool_end = checkedAdd(ref_.offset, ref_.length);
    if (!pool_end.has_value() || *pool_end > file_header.tag_string_pool_size) {
        return makeError(FormatErrorCode::OutOfRange, "Tag StringRef exceeds tag string pool");
    }
    const auto abs_offset = checkedAdd(file_header.tag_string_pool_offset, ref_.offset);
    if (!abs_offset.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Tag StringRef offset overflow");
    }
    const auto slice = sliceBytes(file_bytes, *abs_offset, ref_.length);
    if (!slice) {
        return std::unexpected(slice.error());
    }
    return std::string_view(reinterpret_cast<const char*>(slice->data()), slice->size());
}

Result<std::span<const Byte>> MsirView::previewChannelBytes(U16 channel_) const {
    if (file_header.preview_mode == PreviewMode::None) {
        return makeError(FormatErrorCode::OutOfRange, "MSIR file has no mini-waveform preview");
    }
    const U64 channel_bytes = static_cast<U64>(file_header.preview_bucket_count) * sizeof(WaveformBucketMinMax);
    if (file_header.preview_mode == PreviewMode::MonoMixedMinMaxF32) {
        if (channel_ != 0u) {
            return makeError(FormatErrorCode::OutOfRange, "MonoMixed preview only supports channel 0");
        }
        return sliceBytes(file_bytes, file_header.preview_offset, channel_bytes);
    }
    if (channel_ >= file_header.track.channel_count) {
        return makeError(FormatErrorCode::OutOfRange, "Preview channel out of range");
    }
    const auto offset = checkedAdd(file_header.preview_offset, static_cast<U64>(channel_) * channel_bytes);
    if (!offset.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Preview channel offset overflow");
    }
    return sliceBytes(file_bytes, *offset, channel_bytes);
}

Result<WaveformBucketMinMax> MsirView::previewBucket(U16 bucket_index_, U16 channel_) const {
    if (bucket_index_ >= file_header.preview_bucket_count) {
        return makeError(FormatErrorCode::OutOfRange, "Preview bucket index out of range");
    }
    const auto ch_bytes = previewChannelBytes(channel_);
    if (!ch_bytes) {
        return std::unexpected(ch_bytes.error());
    }
    return readPod<WaveformBucketMinMax>(
        *ch_bytes,
        static_cast<U64>(bucket_index_) * sizeof(WaveformBucketMinMax)
    );
}

std::span<const Byte> MsirView::rawSamplesBytes() const noexcept {
    return file_bytes.subspan(file_header.samples_offset, file_header.samples_stored_size);
}

Result<std::span<const Byte>> MsirView::sampleBytes(U32 start_frame_, U32 frame_count_) const {
    if (!isUncompressed()) {
        return makeError(
            FormatErrorCode::FormatMismatch,
            "Direct sampleBytes requires uncompressed MSIR payload"
        );
    }
    const auto end_frame = checkedAdd(start_frame_, frame_count_);
    if (!end_frame.has_value() || *end_frame > file_header.track.total_frames) {
        return makeError(FormatErrorCode::OutOfRange, "Requested frame range exceeds total_frames");
    }
    const U32 bpf = file_header.track.bytesPerFrame();
    const auto byte_delta = checkedMul(start_frame_, bpf);
    const auto byte_size = checkedMul(frame_count_, bpf);
    if (!byte_delta.has_value() || !byte_size.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Sample byte range overflow");
    }
    const auto abs_offset = checkedAdd(file_header.samples_offset, *byte_delta);
    if (!abs_offset.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Sample byte offset overflow");
    }
    return sliceBytes(file_bytes, *abs_offset, *byte_size);
}

} // namespace Melosyne::Format::Msir

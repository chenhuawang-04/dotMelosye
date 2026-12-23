#pragma once

#include "MelosyneFormat/Core/AudioTypes.hpp"
#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Msir/Format.hpp"
#include "MelosyneFormat/Msir/Validation.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace Melosyne::Format::Msir {

using Audio::DirectMappableSample;
using Audio::InterleavedSampleView;
using Audio::packInt24LittleEndian;
using Audio::sampleFormatOf;
using Audio::unpackInt24LittleEndian;

// Non-owning, zero-heap-allocation view over a complete MSIR container buffer.
class MsirView {
public:
    [[nodiscard]] static Result<MsirView> parse(
        std::span<const Byte> bytes_,
        const ValidationOptions& options_ = {}
    );

    [[nodiscard]] const FileHeader& header() const noexcept { return file_header; }
    [[nodiscard]] const SfxTrackDesc& track() const noexcept { return file_header.track; }
    [[nodiscard]] const SfxAnalysis& analysis() const noexcept { return file_header.analysis; }

    [[nodiscard]] std::optional<SfxLoopRange> loop() const noexcept;
    [[nodiscard]] std::string_view sourcePath() const noexcept;
    [[nodiscard]] bool isUncompressed() const noexcept {
        return file_header.track.compression == PayloadCompression::None;
    }

    // Channel roles (optional, populated when channel_roles_offset != 0)
    [[nodiscard]] U16 channelRoleCount() const noexcept {
        return file_header.channel_roles_offset != 0u ? file_header.track.channel_count : 0u;
    }
    [[nodiscard]] Result<ChannelRole> channelRole(U16 index_) const;

    // Optional UTF-8 tags
    [[nodiscard]] U32 tagCount() const noexcept { return file_header.tag_count; }
    [[nodiscard]] Result<TagEntry> tag(U32 index_) const;
    [[nodiscard]] Result<std::string_view> resolveTagString(StringRef ref_) const;

    // Optional mini-waveform preview
    [[nodiscard]] bool hasPreview() const noexcept {
        return file_header.preview_mode != PreviewMode::None;
    }
    [[nodiscard]] PreviewMode previewMode() const noexcept { return file_header.preview_mode; }
    [[nodiscard]] U16 previewBucketCount() const noexcept { return file_header.preview_bucket_count; }
    [[nodiscard]] Result<std::span<const Byte>> previewChannelBytes(U16 channel_ = 0u) const;
    [[nodiscard]] Result<WaveformBucketMinMax> previewBucket(U16 bucket_index_, U16 channel_ = 0u) const;

    // Raw payload bytes (compressed or uncompressed)
    [[nodiscard]] std::span<const Byte> rawSamplesBytes() const noexcept;

    // Uncompressed sample slicing & zero-copy typed 2D view
    [[nodiscard]] Result<std::span<const Byte>> sampleBytes(U32 start_frame_, U32 frame_count_) const;

    template <DirectMappableSample SampleT>
    [[nodiscard]] Result<InterleavedSampleView<SampleT>> sampleView(
        U32 start_frame_,
        U32 frame_count_
    ) const {
        if constexpr (std::endian::native != std::endian::little) {
            return makeError(FormatErrorCode::FormatMismatch, "Zero-copy sampleView requires little-endian host");
        }
        if (file_header.track.sample_format != sampleFormatOf<SampleT>()) {
            return makeError(FormatErrorCode::FormatMismatch, "Requested SampleT mismatches SfxTrackDesc sample_format");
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
        const auto total_samples = static_cast<USize>(frame_count_) * file_header.track.channel_count;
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

private:
    std::span<const Byte> file_bytes{};
    FileHeader            file_header{};
};

} // namespace Melosyne::Format::Msir

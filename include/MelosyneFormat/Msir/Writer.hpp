#pragma once

#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Msir/Format.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Melosyne::Format::Msir {

struct TagInput {
    std::string key{};
    std::string value{};
};

struct MsirHeaderInput {
    U32          importer_version{0u};
    U32          analysis_version{0u};
    U64          source_file_size{0u};
    Hash256      source_content_hash{};
    Hash256      cache_key{};
    SourceCodec  source_codec{SourceCodec::Unknown};
    U16          source_bit_depth{0u};
    U32          trimmed_leading_frames{0u};
    U32          trimmed_trailing_frames{0u};
    U8           sample_alignment_log2{kDefaultSampleAlignmentLog2};
    std::string  source_path{};
    SfxTrackDesc track{};
};

class MsirBuilder {
public:
    [[nodiscard]] static Result<MsirBuilder> create(MsirHeaderInput header_input_);

    [[nodiscard]] Result<void> setUncompressedSamples(
        std::span<const Byte> raw_interleaved_,
        U32 frame_count_
    );

    [[nodiscard]] Result<void> setCompressedPayload(
        std::span<const Byte> compressed_bytes_,
        U32 frame_count_
    );

    void setAnalysis(SfxAnalysis analysis_, HeaderFlag analysis_flags_);
    void setLoop(SfxLoopRange loop_, LoopType loop_type_ = LoopType::Forward);
    void setChannelRoles(std::vector<ChannelRole> roles_);
    void addTag(std::string key_, std::string value_);

    [[nodiscard]] Result<void> setPreviewMono(std::span<const WaveformBucketMinMax> buckets_);
    [[nodiscard]] Result<void> setPreviewPerChannel(
        U16 buckets_per_channel_,
        std::span<const std::vector<WaveformBucketMinMax>> channel_buckets_
    );

    [[nodiscard]] Result<std::vector<Byte>> finalize() &&;

private:
    MsirHeaderInput                  header_input{};
    std::vector<Byte>                sample_payload{};
    U32                              frame_count{0u};
    SfxAnalysis                      analysis{};
    HeaderFlag                       analysis_flags{HeaderFlag::None};
    std::optional<SfxLoopRange>      loop_range{};
    LoopType                         loop_type{LoopType::Forward};
    std::vector<ChannelRole>         channel_roles{};
    std::vector<TagInput>            tags{};
    PreviewMode                      preview_mode{PreviewMode::None};
    U16                              preview_bucket_count{0u};
    std::vector<WaveformBucketMinMax> preview_buckets{};
};

} // namespace Melosyne::Format::Msir

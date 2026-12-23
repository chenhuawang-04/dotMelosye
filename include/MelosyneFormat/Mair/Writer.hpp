#pragma once

#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Mair/Format.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Melosyne::Format::Mair {

struct LoopPointInput {
    U64         start_frame{0u};
    U64         end_frame{0u};
    U32         id{0u};
    U32         play_count{0u};
    LoopType    type{LoopType::Forward};
    LoopFlag    flags{LoopFlag::None};
    std::string name{};
};

struct MarkerInput {
    U64         start_frame{0u};
    U64         length_frames{0u};
    U32         id{0u};
    MarkerFlag  flags{MarkerFlag::None};
    std::string label{};
    std::string comment{};
};

struct TagInput {
    std::string key{};
    std::string value{};
};

struct MetadataInput {
    MetadataFlag               flags{MetadataFlag::None};
    MusicalInfo                musical{};
    U64                        bwf_time_reference{0u};
    std::vector<LoopPointInput> loops{};
    std::vector<MarkerInput>   markers{};
    std::vector<TempoEvent>    tempo_events{};
    std::vector<TagInput>      tags{};
    std::vector<ChannelRole>   channel_roles{};
};

struct LoudnessInput {
    LoudnessSummaryHeader       summary{};
    std::vector<ChannelMetrics> channels{};
};

struct WaveformLevelInput {
    U32                            frames_per_bucket{0u};
    U32                            buckets_per_channel{0u};
    std::vector<std::vector<Byte>> channel_bucket_bytes{};
};

struct WaveformInput {
    U32                             base_frames_per_bucket{256u};
    U16                             decimation_factor{4u};
    WaveformBucketFormat            bucket_format{WaveformBucketFormat::MinMaxRmsFloat32};
    std::vector<WaveformLevelInput> levels{};
};

struct SilenceInput {
    F32                      threshold_db{-60.0f};
    U32                      min_duration_ms{0u};
    U64                      leading_silence_frames{0u};
    U64                      trailing_silence_frames{0u};
    std::vector<SilenceSpan> spans{};
};

struct BeatGridInput {
    U32                    algorithm_id{0u};
    BeatGridFlag           flags{BeatGridFlag::Advisory};
    F64                    estimated_bpm{0.0};
    F32                    bpm_confidence{0.0f};
    U8                     estimated_time_sig_num{0u};
    U8                     estimated_time_sig_den{0u};
    std::vector<BeatEvent> beats{};
};

struct MairHeaderInput {
    U32         importer_version{0u};
    U32         analysis_version{0u};
    U64         source_file_size{0u};
    Hash256     source_content_hash{};
    Hash256     cache_key{};
    SourceCodec source_codec{SourceCodec::Unknown};
    U16         source_bit_depth{0u};
    U32         trimmed_leading_frames{0u};
    U32         trimmed_trailing_frames{0u};
    std::string source_path{};
    TrackDesc   track{};
};

struct CustomSectionInput {
    SectionId         id{};
    U32               alignment{kSectionAlignment};
    std::vector<Byte> payload{};
};

class MairBuilder {
public:
    [[nodiscard]] static Result<MairBuilder> create(MairHeaderInput header_input_);

    [[nodiscard]] Result<void> appendUncompressedSamples(
        std::span<const Byte> raw_interleaved_,
        U64 frame_count_
    );

    [[nodiscard]] Result<void> appendCompressedBlock(
        std::span<const Byte> compressed_bytes_,
        U32 frame_count_
    );

    void setMetadata(MetadataInput metadata_);
    void setLoudness(LoudnessInput loudness_);
    void setWaveform(WaveformInput waveform_);
    void setSilence(SilenceInput silence_);
    void setBeatGrid(BeatGridInput beat_grid_);

    [[nodiscard]] Result<void> addCustomSection(
        SectionId id_,
        std::span<const Byte> payload_,
        U32 alignment_ = kSectionAlignment
    );

    [[nodiscard]] Result<std::vector<Byte>> finalize() &&;

private:
    MairHeaderInput                 header_input{};
    std::vector<Byte>               buffer{};
    std::vector<BlockEntry>         block_entries{};
    U64                             written_frames{0u};
    bool                            has_partial_compressed_tail{false};
    std::optional<MetadataInput>    metadata_input{};
    std::optional<LoudnessInput>    loudness_input{};
    std::optional<WaveformInput>    waveform_input{};
    std::optional<SilenceInput>     silence_input{};
    std::optional<BeatGridInput>    beat_grid_input{};
    std::vector<CustomSectionInput> custom_sections{};
};

} // namespace Melosyne::Format::Mair

#include "MelosyneFormat/Mair/Mair.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace Melosyne::Format;
using namespace Melosyne::Format::Mair;

int failed_checks = 0;

void expectTrue(bool condition_, std::string_view expr_, int line_) {
    if (!condition_) {
        std::cerr << "[FAIL] line " << line_ << ": " << expr_ << '\n';
        ++failed_checks;
    }
}

#define MELOSYNE_EXPECT(...) expectTrue(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __LINE__)

std::vector<Byte> toBytes(std::string_view text_) {
    const auto raw = std::as_bytes(std::span<const char>(text_.data(), text_.size()));
    return std::vector<Byte>(raw.begin(), raw.end());
}

void testCrc32cStandardVector() {
    const auto bytes = toBytes("123456789");
    const U32 crc = computeCrc32c(bytes);
    MELOSYNE_EXPECT(crc == 0xE3069283u);
}

void testInt24PackUnpack() {
    constexpr std::array<I32, 6> kValues = {
        -8388608,
        -1,
        0,
        1,
        123456,
        8388607,
    };
    for (const I32 expected : kValues) {
        std::array<Byte, 3> packed{};
        packInt24LittleEndian(expected, packed);
        const I32 unpacked = unpackInt24LittleEndian(packed);
        MELOSYNE_EXPECT(unpacked == expected);
    }
}

void testFullUncompressedRoundTrip() {
    constexpr U32 kSampleRate = 48000u;
    constexpr U16 kChannels = 2u;
    constexpr U64 kFrames = 1000u;
    constexpr U32 kBlockFrames = 256u;

    MairHeaderInput header_in{};
    header_in.importer_version = 3u;
    header_in.analysis_version = 2u;
    header_in.source_file_size = 987654u;
    header_in.source_content_hash.fill(0xABu);
    header_in.cache_key.fill(0xCDu);
    header_in.source_codec = SourceCodec::Mp3;
    header_in.source_bit_depth = 0u;
    header_in.trimmed_leading_frames = 1105u;
    header_in.trimmed_trailing_frames = 432u;
    header_in.source_path = "Assets/Audio/BGM/theme_boss.mp3";
    header_in.track.sample_rate = kSampleRate;
    header_in.track.channel_count = kChannels;
    header_in.track.channel_mask = std::to_underlying(ChannelMask::Stereo);
    header_in.track.layout_kind = ChannelLayoutKind::StandardMask;
    header_in.track.sample_format = SampleFormat::Float32;
    header_in.track.block_frame_count = kBlockFrames;
    header_in.track.compression = BlockCompression::None;

    auto builder_res = MairBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res) {
        return;
    }

    // Generate deterministic float32 interleaved samples including > 1.0f overshoot
    std::vector<F32> pcm(static_cast<USize>(kFrames * kChannels));
    for (U64 frame = 0u; frame < kFrames; ++frame) {
        pcm[static_cast<USize>(frame * 2u)] = static_cast<F32>(frame) * 0.0015f;
        pcm[static_cast<USize>(frame * 2u + 1u)] = -static_cast<F32>(frame) * 0.001f;
    }
    pcm[10] = 1.25f; // inter-sample / MDCT overshoot preserved in Float32

    // Stream in two chunks to exercise incremental sample append
    const auto first_chunk = std::as_bytes(std::span<const F32>(pcm.data(), 400u * kChannels));
    const auto second_chunk = std::as_bytes(std::span<const F32>(pcm.data() + 400u * kChannels, 600u * kChannels));
    MELOSYNE_EXPECT(builder_res->appendUncompressedSamples(first_chunk, 400u).has_value());
    MELOSYNE_EXPECT(builder_res->appendUncompressedSamples(second_chunk, 600u).has_value());

    MetadataInput meta{};
    meta.flags = MetadataFlag::HasBwfTimeReference;
    meta.bwf_time_reference = 123456789ull;
    meta.musical.has_musical_info = 1u;
    meta.musical.root_midi_note = 60u;
    meta.musical.key_tonic = 1u;
    meta.musical.key_mode = 2u;
    meta.musical.default_bpm = 138.0f;
    meta.musical.default_time_sig_num = 4u;
    meta.musical.default_time_sig_den = 4u;
    meta.loops.push_back(LoopPointInput{100u, 900u, 1u, 0u, LoopType::Forward, LoopFlag::None, "MainLoop"});
    meta.markers.push_back(MarkerInput{100u, 0u, 10u, MarkerFlag::None, "IntroEnd", "Drop starts"});
    meta.markers.push_back(MarkerInput{100u, 800u, 11u, MarkerFlag::IsRegion, "MainLoop", "Loop region"});
    meta.tempo_events.push_back(TempoEvent{0u, 138.0, 4u, 4u, TempoEventFlag::HasTempo | TempoEventFlag::HasTimeSig});
    meta.tags.push_back(TagInput{"Title", "Boss Theme"});
    meta.tags.push_back(TagInput{"LoopTag", "MainLoop"}); // duplicates string pool entry
    meta.channel_roles = {ChannelRole::FrontLeft, ChannelRole::FrontRight};
    builder_res->setMetadata(std::move(meta));

    LoudnessInput loudness{};
    loudness.summary.flags = LoudnessFlag::HasTruePeak | LoudnessFlag::HasLufs | LoudnessFlag::HasDcOffset;
    loudness.summary.integrated_lufs = -14.2f;
    loudness.summary.loudness_range_lu = 6.5f;
    loudness.summary.global_sample_peak = 1.25f;
    loudness.summary.global_true_peak_dbtp = 1.94f;
    loudness.summary.global_rms = 0.31f;
    loudness.summary.total_clipped_samples = 1u;
    loudness.channels.push_back(ChannelMetrics{1.25f, 1.94f, 0.35f, 0.001f, 5u, 1u, 0u});
    loudness.channels.push_back(ChannelMetrics{0.999f, -0.01f, 0.27f, -0.002f, 999u, 0u, 0u});
    builder_res->setLoudness(std::move(loudness));

    WaveformInput wave{};
    wave.base_frames_per_bucket = 256u;
    wave.decimation_factor = 4u;
    wave.bucket_format = WaveformBucketFormat::MinMaxRmsFloat32;

    auto pack_buckets = [](std::span<const WaveformBucketMinMaxRms> buckets_) {
        const auto raw = std::as_bytes(buckets_);
        return std::vector<Byte>(raw.begin(), raw.end());
    };
    const std::array<WaveformBucketMinMaxRms, 4> lvl0_ch0 = {{
        {0.0f, 1.25f, 0.2f},
        {0.3f, 0.7f, 0.5f},
        {0.7f, 1.1f, 0.9f},
        {1.1f, 1.49f, 1.3f},
    }};
    const std::array<WaveformBucketMinMaxRms, 4> lvl0_ch1 = {{
        {-0.25f, 0.0f, 0.15f},
        {-0.51f, -0.25f, 0.38f},
        {-0.76f, -0.51f, 0.63f},
        {-0.99f, -0.76f, 0.88f},
    }};
    const std::array<WaveformBucketMinMaxRms, 1> lvl1_ch0 = {{{0.0f, 1.49f, 0.82f}}};
    const std::array<WaveformBucketMinMaxRms, 1> lvl1_ch1 = {{{-0.99f, 0.0f, 0.58f}}};
    wave.levels.push_back(WaveformLevelInput{256u, 4u, {pack_buckets(lvl0_ch0), pack_buckets(lvl0_ch1)}});
    wave.levels.push_back(WaveformLevelInput{1024u, 1u, {pack_buckets(lvl1_ch0), pack_buckets(lvl1_ch1)}});
    builder_res->setWaveform(std::move(wave));

    SilenceInput silence{};
    silence.threshold_db = -60.0f;
    silence.min_duration_ms = 50u;
    silence.leading_silence_frames = 12u;
    silence.trailing_silence_frames = 8u;
    silence.spans = {SilenceSpan{0u, 12u}, SilenceSpan{992u, 8u}};
    builder_res->setSilence(std::move(silence));

    BeatGridInput beat_grid{};
    beat_grid.algorithm_id = 1u;
    beat_grid.flags = BeatGridFlag::Advisory;
    beat_grid.estimated_bpm = 138.02;
    beat_grid.bpm_confidence = 0.93f;
    beat_grid.estimated_time_sig_num = 4u;
    beat_grid.estimated_time_sig_den = 4u;
    beat_grid.beats = {
        BeatEvent{100u, 0.98f, 1u, BeatEventFlag::IsDownbeat, 0u},
        BeatEvent{350u, 0.72f, 2u, BeatEventFlag::None, 0u},
        BeatEvent{600u, 0.75f, 3u, BeatEventFlag::None, 0u},
        BeatEvent{850u, 0.71f, 4u, BeatEventFlag::None, 0u},
    };
    builder_res->setBeatGrid(std::move(beat_grid));

    const auto image_res = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(image_res.has_value());
    if (!image_res) {
        return;
    }

    // Parse & verify
    const auto view_res = MairView::parse(*image_res);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res) {
        return;
    }
    const MairView& view = *view_res;
    MELOSYNE_EXPECT(view.isUncompressed());
    MELOSYNE_EXPECT(view.sourcePath() == "Assets/Audio/BGM/theme_boss.mp3");
    MELOSYNE_EXPECT(view.header().source_path_offset == kInlineSourcePathOffset);
    MELOSYNE_EXPECT(view.track().total_frames == kFrames);
    MELOSYNE_EXPECT(view.track().blockCount() == 4u);
    MELOSYNE_EXPECT(view.header().trimmed_leading_frames == 1105u);
    MELOSYNE_EXPECT(view.header().trimmed_trailing_frames == 432u);

    // Direct typed sample view (std::vector<Byte> on 64-bit platforms is >= 8-byte aligned)
    const auto samples_res = view.sampleView<F32>(0u, kFrames);
    MELOSYNE_EXPECT(samples_res.has_value());
    if (samples_res) {
        MELOSYNE_EXPECT(samples_res->frameCount() == kFrames);
        MELOSYNE_EXPECT(samples_res->channelCount() == kChannels);
        MELOSYNE_EXPECT((*samples_res)[5u, 0u] == 1.25f);
        MELOSYNE_EXPECT(std::fabs((*samples_res)[999u, 1u] - (-0.999f)) < 1e-6f);
#if defined(__cpp_lib_mdspan) && __cpp_lib_mdspan >= 202207L
        const auto md = samples_res->asMdspan();
        MELOSYNE_EXPECT(md[5u, 0u] == 1.25f);
#endif
    }

    // Uncompressed block math check (last block has 1000 - 768 = 232 frames)
    const auto last_block = view.uncompressedBlockBytes(3u);
    MELOSYNE_EXPECT(last_block.has_value());
    if (last_block) {
        MELOSYNE_EXPECT(last_block->size() == 232u * kChannels * sizeof(F32));
    }

    // Metadata checks
    const auto meta_res = view.metadata();
    MELOSYNE_EXPECT(meta_res.has_value() && meta_res->has_value());
    if (meta_res && *meta_res) {
        const auto& m = **meta_res;
        MELOSYNE_EXPECT(m.header().bwf_time_reference == 123456789ull);
        MELOSYNE_EXPECT(m.loopCount() == 1u);
        const auto loop0 = m.loop(0u);
        MELOSYNE_EXPECT(loop0.has_value());
        if (loop0) {
            MELOSYNE_EXPECT(loop0->start_frame == 100u && loop0->end_frame == 900u);
            const auto name = m.resolveString(loop0->name);
            MELOSYNE_EXPECT(name.has_value() && *name == "MainLoop");
        }
        const auto tag1 = m.tag(1u);
        MELOSYNE_EXPECT(tag1.has_value());
        if (tag1 && loop0) {
            // Verify string deduplication in string pool
            MELOSYNE_EXPECT(tag1->value.offset == loop0->name.offset);
        }
        const auto role1 = m.channelRole(1u);
        MELOSYNE_EXPECT(role1.has_value() && *role1 == ChannelRole::FrontRight);
    }

    // Loudness checks
    const auto loud_res = view.loudness();
    MELOSYNE_EXPECT(loud_res.has_value() && loud_res->has_value());
    if (loud_res && *loud_res) {
        MELOSYNE_EXPECT(std::fabs((*loud_res)->summary().integrated_lufs - (-14.2f)) < 1e-5f);
        const auto ch0 = (*loud_res)->channelMetrics(0u);
        MELOSYNE_EXPECT(ch0.has_value() && ch0->peak_frame_index == 5u);
    }

    // Waveform checks
    const auto wave_res = view.waveform();
    MELOSYNE_EXPECT(wave_res.has_value() && wave_res->has_value());
    if (wave_res && *wave_res) {
        const auto& w = **wave_res;
        MELOSYNE_EXPECT(w.levelCount() == 2u);
        const auto bucket = w.bucketMinMaxRms(0u, 0u, 0u);
        MELOSYNE_EXPECT(bucket.has_value() && bucket->max_val == 1.25f);
        MELOSYNE_EXPECT(w.selectLevel(100000u, 50u) == 1u);
        MELOSYNE_EXPECT(w.selectLevel(10000u, 500u) == 0u);
    }

    // Silence & BeatGrid checks
    const auto slnc_res = view.silence();
    MELOSYNE_EXPECT(slnc_res.has_value() && slnc_res->has_value());
    if (slnc_res && *slnc_res) {
        MELOSYNE_EXPECT((*slnc_res)->spanCount() == 2u);
        const auto s1 = (*slnc_res)->span(1u);
        MELOSYNE_EXPECT(s1.has_value() && s1->start_frame == 992u && s1->frame_count == 8u);
    }

    const auto beat_res = view.beatGrid();
    MELOSYNE_EXPECT(beat_res.has_value() && beat_res->has_value());
    if (beat_res && *beat_res) {
        MELOSYNE_EXPECT((*beat_res)->beatCount() == 4u);
        const auto b0 = (*beat_res)->beat(0u);
        MELOSYNE_EXPECT(b0.has_value() && hasFlag(b0->flags, BeatEventFlag::IsDownbeat));
    }
}

void testCompressedBlocksRoundTrip() {
    MairHeaderInput header_in{};
    header_in.track.sample_rate = 44100u;
    header_in.track.channel_count = 1u;
    header_in.track.sample_format = SampleFormat::Int24Packed;
    header_in.track.block_frame_count = 64u;
    header_in.track.compression = BlockCompression::Zstd;
    header_in.source_path = "sfx_click.flac";

    auto builder_res = MairBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res) {
        return;
    }

    const auto blk0 = toBytes("compressed_block_payload_0");
    const auto blk1 = toBytes("compressed_tail_1");
    MELOSYNE_EXPECT(builder_res->appendCompressedBlock(blk0, 64u).has_value());
    MELOSYNE_EXPECT(builder_res->appendCompressedBlock(blk1, 20u).has_value());
    // Appending after partial tail must fail
    MELOSYNE_EXPECT(!builder_res->appendCompressedBlock(blk1, 10u).has_value());

    const auto image_res = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(image_res.has_value());
    if (!image_res) {
        return;
    }

    ValidationOptions opts{};
    opts.verify_section_crc = true;
    opts.verify_block_crc = true;
    const auto view_res = MairView::parse(*image_res, opts);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res) {
        return;
    }

    MELOSYNE_EXPECT(!view_res->isUncompressed());
    MELOSYNE_EXPECT(!view_res->sampleBytes(0u, 10u).has_value());

    const auto btbl_res = view_res->blockTable();
    MELOSYNE_EXPECT(btbl_res.has_value() && btbl_res->has_value());
    if (btbl_res && *btbl_res) {
        MELOSYNE_EXPECT((*btbl_res)->blockCount() == 2u);
        const auto p0 = (*btbl_res)->compressedBlockBytes(0u);
        const auto p1 = (*btbl_res)->compressedBlockBytes(1u);
        MELOSYNE_EXPECT(p0.has_value() && p0->size() == blk0.size());
        MELOSYNE_EXPECT(p1.has_value() && p1->size() == blk1.size());
    }
}

void testLongSourcePathAndCustomSectionAndZeroFrames() {
    MairHeaderInput header_in{};
    header_in.track.sample_rate = 96000u;
    header_in.track.channel_count = 6u;
    header_in.track.sample_format = SampleFormat::Int32;
    header_in.track.block_frame_count = 65536u;
    header_in.track.compression = BlockCompression::None;
    header_in.source_path = std::string(4200u, 'x'); // exceeds 3840B inline header page

    auto builder_res = MairBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res) {
        return;
    }

    const auto custom_id = static_cast<SectionId>(makeFourCc('X', 'T', 'S', 'T'));
    const auto custom_payload = toBytes("forward-compatible-payload");
    MELOSYNE_EXPECT(builder_res->addCustomSection(custom_id, custom_payload).has_value());

    const auto image_res = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(image_res.has_value());
    if (!image_res) {
        return;
    }

    // Default allows unknown sections
    const auto view_res = MairView::parse(*image_res);
    MELOSYNE_EXPECT(view_res.has_value());
    if (view_res) {
        MELOSYNE_EXPECT(view_res->track().total_frames == 0u);
        MELOSYNE_EXPECT(view_res->header().source_path_offset >= kPageAlignment);
        MELOSYNE_EXPECT(view_res->sourcePath() == header_in.source_path);
        const auto found = view_res->sectionBytes(custom_id);
        MELOSYNE_EXPECT(found.has_value() && found->size() == custom_payload.size());
    }

    // Strict mode rejects unknown sections
    ValidationOptions strict_opts{};
    strict_opts.allow_unknown_sections = false;
    const auto strict_res = MairView::parse(*image_res, strict_opts);
    MELOSYNE_EXPECT(!strict_res.has_value() && strict_res.error().code == FormatErrorCode::UnexpectedSection);
}

void testValidationRejectsCorruption() {
    MairHeaderInput header_in{};
    header_in.track.sample_rate = 48000u;
    header_in.track.channel_count = 1u;
    header_in.track.sample_format = SampleFormat::Int16;
    header_in.track.block_frame_count = 256u;

    auto builder_res = MairBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    std::array<I16, 16> samples{};
    samples.fill(1024);
    MELOSYNE_EXPECT(builder_res->appendUncompressedSamples(std::as_bytes(std::span(samples)), 16u).has_value());
    auto valid_res = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(valid_res.has_value());
    if (!valid_res) {
        return;
    }

    // 1. Bad magic
    {
        auto corrupted = *valid_res;
        corrupted[0] = Byte{'X'};
        const auto res = MairView::parse(corrupted);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::InvalidMagic);
    }

    // 2. Corrupted header CRC
    {
        auto corrupted = *valid_res;
        corrupted[0x10] = static_cast<Byte>(static_cast<U8>(corrupted[0x10]) ^ 0xFFu);
        const auto res = MairView::parse(corrupted);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 3. Missing Complete flag (with recomputed header CRC)
    {
        auto corrupted = *valid_res;
        auto header = *readPod<FileHeader>(corrupted, 0u);
        header.flags = HeaderFlag::None;
        header.header_crc32c = computeHeaderCrc32c(header);
        MELOSYNE_EXPECT(writePod(std::span<Byte>(corrupted), 0u, header).has_value());
        const auto res = MairView::parse(corrupted);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::IncompleteFile);
    }

    // 4. Corrupted SAMP payload CRC
    {
        auto corrupted = *valid_res;
        corrupted[kPageAlignment] = static_cast<Byte>(static_cast<U8>(corrupted[kPageAlignment]) ^ 0x01u);
        const auto res = MairView::parse(corrupted);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 5. Truncated buffer
    {
        const auto truncated = std::span<const Byte>(*valid_res).subspan(0u, valid_res->size() - 4u);
        const auto res = MairView::parse(truncated);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::InvalidHeader);
    }
}

} // namespace

int main() {
    try {
        testCrc32cStandardVector();
        testInt24PackUnpack();
        testFullUncompressedRoundTrip();
        testCompressedBlocksRoundTrip();
        testLongSourcePathAndCustomSectionAndZeroFrames();
        testValidationRejectsCorruption();

        if (failed_checks != 0) {
            std::cerr << "Total failed checks: " << failed_checks << '\n';
            return EXIT_FAILURE;
        }
        std::cout << "All MAIR format tests passed.\n";
        return EXIT_SUCCESS;
    } catch (...) {
        return EXIT_FAILURE;
    }
}

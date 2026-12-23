#include "MelosyneFormat/Msir/Msir.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace Melosyne::Format;
using namespace Melosyne::Format::Msir;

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

void testCompactSinglePageShortSfx() {
    // 20 ms mono 48 kHz Int16 UI click = 960 frames = 1920 bytes PCM
    constexpr U32 kFrames = 960u;
    MsirHeaderInput header_in{};
    header_in.importer_version = 1u;
    header_in.analysis_version = 1u;
    header_in.source_file_size = 1964u;
    header_in.source_codec = SourceCodec::Wav;
    header_in.source_bit_depth = 16u;
    header_in.source_path = "Assets/Audio/SFX/ui_click.wav";
    header_in.track.sample_rate = 48000u;
    header_in.track.channel_count = 1u;
    header_in.track.channel_mask = std::to_underlying(ChannelMask::FrontCenter);
    header_in.track.layout_kind = ChannelLayoutKind::StandardMask;
    header_in.track.sample_format = SampleFormat::Int16;
    header_in.track.compression = PayloadCompression::None;

    auto builder_res = MsirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res) {
        return;
    }

    std::vector<I16> pcm(kFrames, 0);
    pcm[12] = 28000;
    pcm[13] = -24000;
    MELOSYNE_EXPECT(builder_res->setUncompressedSamples(std::as_bytes(std::span(pcm)), kFrames).has_value());

    SfxAnalysis analysis{};
    analysis.sample_peak = 28000.0f / 32768.0f;
    analysis.true_peak_dbtp = -1.2f;
    analysis.rms = 0.05f;
    analysis.active_rms = 0.42f;
    analysis.dc_offset = 0.0001f;
    analysis.silence_threshold_db = -60.0f;
    analysis.clipped_samples = 0u;
    analysis.peak_frame = 12u;
    analysis.attack_frame = 10u;
    analysis.leading_silence_frames = 10u;
    analysis.trailing_silence_frames = 940u;
    builder_res->setAnalysis(
        analysis,
        HeaderFlag::HasTruePeak | HeaderFlag::HasDcOffset |
            HeaderFlag::HasAttackInfo | HeaderFlag::HasSilenceInfo
    );

    const auto image_res = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(image_res.has_value());
    if (!image_res) {
        return;
    }

    // Entire 20ms SFX must fit comfortably inside a single 4096-byte page!
    MELOSYNE_EXPECT(image_res->size() < 4096u);
    MELOSYNE_EXPECT(image_res->size() == 320u + kFrames * sizeof(I16));

    // Validate header-only prefix (first 256 bytes without reading PCM)
    const auto prefix_res = validateHeaderPrefix(std::span<const Byte>(*image_res).subspan(0u, sizeof(FileHeader)));
    MELOSYNE_EXPECT(prefix_res.has_value());
    if (prefix_res) {
        MELOSYNE_EXPECT(prefix_res->analysis.attack_frame == 10u);
        MELOSYNE_EXPECT(prefix_res->analysis.leading_silence_frames == 10u);
        MELOSYNE_EXPECT(std::fabs(prefix_res->analysis.active_rms - 0.42f) < 1e-6f);
    }

    // Parse full zero-heap view
    const auto view_res = MsirView::parse(*image_res);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res) {
        return;
    }
    MELOSYNE_EXPECT(view_res->sourcePath() == "Assets/Audio/SFX/ui_click.wav");
    MELOSYNE_EXPECT(view_res->isUncompressed());
    MELOSYNE_EXPECT(!view_res->loop().has_value());
    MELOSYNE_EXPECT(!view_res->hasPreview());

    const auto samples_res = view_res->sampleView<I16>(0u, kFrames);
    MELOSYNE_EXPECT(samples_res.has_value());
    if (samples_res) {
        MELOSYNE_EXPECT((*samples_res)[12u, 0u] == 28000);
        MELOSYNE_EXPECT((*samples_res)[13u, 0u] == -24000);
#if defined(__cpp_lib_mdspan) && __cpp_lib_mdspan >= 202207L
        const auto md = samples_res->asMdspan();
        MELOSYNE_EXPECT(md[12u, 0u] == 28000);
#endif
    }
}

void testFullStereoLoopTagsAndPerChannelPreview() {
    constexpr U32 kFrames = 2048u;
    constexpr U16 kChannels = 2u;

    MsirHeaderInput header_in{};
    header_in.importer_version = 2u;
    header_in.analysis_version = 3u;
    header_in.source_file_size = 65536u;
    header_in.source_content_hash.fill(0x11u);
    header_in.cache_key.fill(0x22u);
    header_in.source_codec = SourceCodec::OggVorbis;
    header_in.trimmed_leading_frames = 128u;
    header_in.trimmed_trailing_frames = 64u;
    header_in.source_path = "Assets/Audio/SFX/fire_loop.ogg";
    header_in.track.sample_rate = 48000u;
    header_in.track.channel_count = kChannels;
    header_in.track.layout_kind = ChannelLayoutKind::Discrete;
    header_in.track.sample_format = SampleFormat::Float32;
    header_in.track.compression = PayloadCompression::None;

    auto builder_res = MsirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res) {
        return;
    }

    std::vector<F32> pcm(static_cast<USize>(kFrames * kChannels), 0.0f);
    pcm[100u * 2u] = 1.15f;     // overshoot peak on ch0
    pcm[100u * 2u + 1u] = -0.8f;
    MELOSYNE_EXPECT(builder_res->setUncompressedSamples(std::as_bytes(std::span(pcm)), kFrames).has_value());

    SfxAnalysis analysis{};
    analysis.sample_peak = 1.15f;
    analysis.true_peak_dbtp = 1.25f;
    analysis.rms = 0.12f;
    analysis.active_rms = 0.12f;
    analysis.peak_frame = 100u;
    analysis.clipped_samples = 1u;
    builder_res->setAnalysis(analysis, HeaderFlag::HasTruePeak);
    builder_res->setLoop(SfxLoopRange{64u, 1984u}, LoopType::PingPong);
    builder_res->setChannelRoles({ChannelRole::FrontLeft, ChannelRole::FrontRight});
    builder_res->addTag("Category", "AmbienceLoop");
    builder_res->addTag("DuplicateTest", "AmbienceLoop");

    const std::array<std::vector<WaveformBucketMinMax>, 2> preview_channels = {{
        {{-0.2f, 1.15f}, {-0.1f, 0.5f}, {-0.3f, 0.4f}, {-0.2f, 0.2f}},
        {{-0.8f, 0.1f}, {-0.4f, 0.2f}, {-0.2f, 0.3f}, {-0.1f, 0.1f}},
    }};
    MELOSYNE_EXPECT(builder_res->setPreviewPerChannel(4u, preview_channels).has_value());

    const auto image_res = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(image_res.has_value());
    if (!image_res) {
        return;
    }

    const auto view_res = MsirView::parse(*image_res);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res) {
        return;
    }

    const MsirView& view = *view_res;
    MELOSYNE_EXPECT(view.loop().has_value());
    if (const auto loop = view.loop(); loop.has_value()) {
        MELOSYNE_EXPECT(loop->start_frame == 64u && loop->end_frame == 1984u);
        MELOSYNE_EXPECT(view.track().loop_type == LoopType::PingPong);
    }

    MELOSYNE_EXPECT(view.channelRoleCount() == 2u);
    const auto r0 = view.channelRole(0u);
    const auto r1 = view.channelRole(1u);
    MELOSYNE_EXPECT(r0.has_value() && *r0 == ChannelRole::FrontLeft);
    MELOSYNE_EXPECT(r1.has_value() && *r1 == ChannelRole::FrontRight);

    MELOSYNE_EXPECT(view.tagCount() == 2u);
    const auto t0 = view.tag(0u);
    const auto t1 = view.tag(1u);
    MELOSYNE_EXPECT(t0.has_value() && t1.has_value());
    if (t0 && t1) {
        MELOSYNE_EXPECT(t0->value.offset == t1->value.offset); // string deduplication
        const auto v0 = view.resolveTagString(t0->value);
        MELOSYNE_EXPECT(v0.has_value() && *v0 == "AmbienceLoop");
    }

    MELOSYNE_EXPECT(view.hasPreview());
    MELOSYNE_EXPECT(view.previewMode() == PreviewMode::PerChannelMinMaxF32);
    MELOSYNE_EXPECT(view.previewBucketCount() == 4u);
    const auto b_ch0 = view.previewBucket(0u, 0u);
    const auto b_ch1 = view.previewBucket(0u, 1u);
    MELOSYNE_EXPECT(b_ch0.has_value() && b_ch0->max_val == 1.15f);
    MELOSYNE_EXPECT(b_ch1.has_value() && b_ch1->min_val == -0.8f);

    const auto slice_res = view.sampleView<F32>(100u, 1u);
    MELOSYNE_EXPECT(slice_res.has_value());
    if (slice_res) {
        MELOSYNE_EXPECT((*slice_res)[0u, 0u] == 1.15f);
        MELOSYNE_EXPECT((*slice_res)[0u, 1u] == -0.8f);
    }
}

void testCompressedSinglePayloadAndMonoPreview() {
    MsirHeaderInput header_in{};
    header_in.track.sample_rate = 48000u;
    header_in.track.channel_count = 2u;
    header_in.track.sample_format = SampleFormat::Int24Packed;
    header_in.track.compression = PayloadCompression::Lz4;
    header_in.source_path = "hit_metal.flac";

    auto builder_res = MsirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res) {
        return;
    }

    const auto compressed = toBytes("simulated_lz4_whole_sfx_payload");
    MELOSYNE_EXPECT(builder_res->setCompressedPayload(compressed, 512u).has_value());

    const std::array<WaveformBucketMinMax, 3> mono_preview = {{
        {-0.9f, 0.95f},
        {-0.4f, 0.45f},
        {-0.05f, 0.05f},
    }};
    MELOSYNE_EXPECT(builder_res->setPreviewMono(mono_preview).has_value());

    const auto image_res = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(image_res.has_value());
    if (!image_res) {
        return;
    }

    const auto view_res = MsirView::parse(*image_res);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res) {
        return;
    }

    MELOSYNE_EXPECT(!view_res->isUncompressed());
    MELOSYNE_EXPECT(view_res->rawSamplesBytes().size() == compressed.size());
    MELOSYNE_EXPECT(view_res->header().samples_logical_size == 512u * 2u * 3u);
    MELOSYNE_EXPECT(!view_res->sampleBytes(0u, 10u).has_value());

    const auto b0 = view_res->previewBucket(0u, 0u);
    MELOSYNE_EXPECT(b0.has_value() && b0->max_val == 0.95f);
    MELOSYNE_EXPECT(!view_res->previewBucket(0u, 1u).has_value());
}

void testValidationRejectsCorruption() {
    MsirHeaderInput header_in{};
    header_in.track.sample_rate = 44100u;
    header_in.track.channel_count = 1u;
    header_in.track.sample_format = SampleFormat::Int16;
    header_in.source_path = "step.wav";

    auto builder_res = MsirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    std::array<I16, 32> pcm{};
    pcm[5] = 1000;
    MELOSYNE_EXPECT(builder_res->setUncompressedSamples(std::as_bytes(std::span(pcm)), 32u).has_value());
    const auto valid_res = std::move(*builder_res).finalize();
    MELOSYNE_EXPECT(valid_res.has_value());
    if (!valid_res) {
        return;
    }

    // 1. Bad magic
    {
        auto bad = *valid_res;
        bad[0] = Byte{'X'};
        const auto res = MsirView::parse(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::InvalidMagic);
    }

    // 2. Corrupted header CRC
    {
        auto bad = *valid_res;
        bad[0x10] = static_cast<Byte>(static_cast<U8>(bad[0x10]) ^ 0xFFu);
        const auto res = MsirView::parse(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 3. Corrupted metadata region CRC (flip byte in source_path)
    {
        auto bad = *valid_res;
        bad[sizeof(FileHeader)] = static_cast<Byte>(static_cast<U8>(bad[sizeof(FileHeader)]) ^ 0x01u);
        const auto res = MsirView::parse(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 4. Corrupted samples CRC
    {
        auto bad = *valid_res;
        const auto header = *readPod<FileHeader>(bad, 0u);
        bad[header.samples_offset] = static_cast<Byte>(static_cast<U8>(bad[header.samples_offset]) ^ 0x01u);
        const auto res = MsirView::parse(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 5. Missing Complete flag (with recomputed header CRC)
    {
        auto bad = *valid_res;
        auto header = *readPod<FileHeader>(bad, 0u);
        header.flags = HeaderFlag::None;
        header.header_crc32c = computeHeaderCrc32c(header);
        MELOSYNE_EXPECT(writePod(std::span<Byte>(bad), 0u, header).has_value());
        const auto res = MsirView::parse(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::IncompleteFile);
    }

    // 6. Out-of-range attack_frame (with recomputed header CRC)
    {
        auto bad = *valid_res;
        auto header = *readPod<FileHeader>(bad, 0u);
        header.flags |= HeaderFlag::HasAttackInfo;
        header.analysis.attack_frame = 999u;
        header.header_crc32c = computeHeaderCrc32c(header);
        MELOSYNE_EXPECT(writePod(std::span<Byte>(bad), 0u, header).has_value());
        const auto res = MsirView::parse(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::InvalidHeader);
    }
}

} // namespace

int main() {
    try {
        testCompactSinglePageShortSfx();
        testFullStereoLoopTagsAndPerChannelPreview();
        testCompressedSinglePayloadAndMonoPreview();
        testValidationRejectsCorruption();

        if (failed_checks != 0) {
            std::cerr << "Total failed checks: " << failed_checks << '\n';
            return EXIT_FAILURE;
        }
        std::cout << "All MSIR format tests passed.\n";
        return EXIT_SUCCESS;
    } catch (...) {
        return EXIT_FAILURE;
    }
}

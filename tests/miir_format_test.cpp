#include "MelosyneFormat/Miir/Miir.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace Melosyne::Format;
using namespace Melosyne::Format::Miir;

int g_failures = 0;

void reportFailure(const char* expr_, int line_) {
    std::cerr << "[FAIL] line " << line_ << ": " << expr_ << "\n";
    ++g_failures;
}

#define MELOSYNE_EXPECT(...)                 \
    do {                                     \
        if (!(__VA_ARGS__)) {                \
            reportFailure(#__VA_ARGS__, __LINE__); \
        }                                    \
    } while (false)

void testFloat16Conversions() {
    // Exact zero, negative zero, normal, subnormal, inf, NaN
    MELOSYNE_EXPECT(float32ToFloat16(0.0f) == 0x0000u);
    MELOSYNE_EXPECT(float32ToFloat16(-0.0f) == 0x8000u);
    MELOSYNE_EXPECT(float32ToFloat16(1.0f) == 0x3C00u);
    MELOSYNE_EXPECT(float32ToFloat16(-2.0f) == 0xC000u);
    MELOSYNE_EXPECT(float32ToFloat16(65504.0f) == 0x7BFFu);
    MELOSYNE_EXPECT(float32ToFloat16(100000.0f) == 0x7C00u); // overflow -> +Inf
    MELOSYNE_EXPECT(float32ToFloat16(-100000.0f) == 0xFC00u); // overflow -> -Inf

    MELOSYNE_EXPECT(float16ToFloat32(0x3C00u) == 1.0f);
    MELOSYNE_EXPECT(float16ToFloat32(0xC000u) == -2.0f);
    MELOSYNE_EXPECT(float16ToFloat32(0x7BFFu) == 65504.0f);
    MELOSYNE_EXPECT(std::isinf(float16ToFloat32(0x7C00u)) && float16ToFloat32(0x7C00u) > 0.0f);
    MELOSYNE_EXPECT(std::isinf(float16ToFloat32(0xFC00u)) && float16ToFloat32(0xFC00u) < 0.0f);
    MELOSYNE_EXPECT(std::isnan(float16ToFloat32(0x7E01u)));

    // Smallest positive subnormal: 2^-24
    const F32 min_sub = float16ToFloat32(0x0001u);
    MELOSYNE_EXPECT(min_sub == std::ldexp(1.0f, -24));
    MELOSYNE_EXPECT(float32ToFloat16(min_sub) == 0x0001u);

    // Exhaustive bit-exact round-trip across all non-NaN 16-bit half values.
    for (U32 bits = 0u; bits <= 0xFFFFu; ++bits) {
        const U16 h = static_cast<U16>(bits);
        const U16 exp = static_cast<U16>((h >> 10u) & 0x1Fu);
        const U16 mant = static_cast<U16>(h & 0x03FFu);
        const F32 f = float16ToFloat32(h);
        if (exp == 31u && mant != 0u) {
            MELOSYNE_EXPECT(std::isnan(f));
        } else {
            const U16 roundtrip = float32ToFloat16(f);
            if (roundtrip != h) {
                reportFailure("float16 exhaustive roundtrip mismatch", __LINE__);
                break;
            }
        }
    }
}

void testLinearMultiMipAndAllSections() {
    MiirHeaderInput header_in{};
    header_in.importer_version     = 2u;
    header_in.analysis_version     = 1u;
    header_in.source_codec         = SourceImageCodec::Png;
    header_in.source_bit_depth     = 8u;
    header_in.source_channel_count = 4u;
    header_in.source_orientation   = 1u;
    header_in.source_file_size     = 123456u;
    header_in.source_path          = "assets/textures/ui/panel_9slice.png";
    header_in.source_content_hash.fill(0x3Au);
    header_in.cache_key.fill(0x5Cu);

    header_in.image.width                = 16u;
    header_in.image.height               = 12u;
    header_in.image.depth                = 1u;
    header_in.image.array_layers         = 1u;
    header_in.image.mip_levels           = 3u; // 16x12, 8x6, 4x3
    header_in.image.pixel_format         = PixelFormat::Rgba8Unorm;
    header_in.image.dimension            = ImageDimension::Dim2D;
    header_in.image.storage_layout       = StorageLayout::Linear;
    header_in.image.color_primaries      = ColorPrimaries::DisplayP3;
    header_in.image.transfer_function    = TransferFunction::Srgb;
    header_in.image.alpha_mode           = AlphaMode::Straight;
    header_in.image.pixel_semantic       = PixelSemantic::UiSprite;
    header_in.image.pixel_alignment_log2 = kDefaultCompactAlignmentLog2; // 64 B compact!
    header_in.image.row_pitch_alignment  = 256u; // D3D12 staging alignment!

    auto builder_res = MiirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    auto builder = std::move(*builder_res);

    for (U32 mip = 0u; mip < 3u; ++mip) {
        const auto ext = computeMipExtent(16u, 12u, 1u, mip);
        std::vector<Byte> pixels(static_cast<USize>(ext.width) * ext.height * 4u);
        for (U32 y = 0u; y < ext.height; ++y) {
            for (U32 x = 0u; x < ext.width; ++x) {
                const USize base = (static_cast<USize>(y) * ext.width + x) * 4u;
                pixels[base + 0u] = static_cast<Byte>((x * 13u + mip * 31u) & 0xFFu);
                pixels[base + 1u] = static_cast<Byte>((y * 17u + mip * 19u) & 0xFFu);
                pixels[base + 2u] = static_cast<Byte>((x + y + mip) & 0xFFu);
                pixels[base + 3u] = static_cast<Byte>(255u);
            }
        }
        MELOSYNE_EXPECT(builder.setLinearUncompressedSubresource(0u, 0u, mip, pixels).has_value());
    }

    ColorProfileInput colr{};
    colr.flags = ColorProfileFlag::HasChromaticity | ColorProfileFlag::HasHdrMastering;
    colr.red_x = 0.680f;
    colr.red_y = 0.320f;
    colr.green_x = 0.265f;
    colr.green_y = 0.690f;
    colr.blue_x = 0.150f;
    colr.blue_y = 0.060f;
    colr.white_x = 0.3127f;
    colr.white_y = 0.3290f;
    colr.white_point_nits = 80.0f;
    colr.max_luminance_nits = 1000.0f;
    colr.icc_profile = {Byte{0x49}, Byte{0x43}, Byte{0x43}, Byte{0x31}};
    builder.setColorProfile(colr);

    ImageStatsInput stats{};
    stats.summary.flags = ImageStatsFlag::HasOpaqueBounds | ImageStatsFlag::HasLuminance |
                          ImageStatsFlag::HasDominantColor | ImageStatsFlag::IsOpaque;
    stats.summary.opaque_bounds_x      = 1u;
    stats.summary.opaque_bounds_y      = 2u;
    stats.summary.opaque_bounds_width  = 14u;
    stats.summary.opaque_bounds_height = 9u;
    stats.summary.average_luminance    = 0.42;
    stats.summary.log_average_luminance = 0.37;
    stats.summary.min_luminance        = 0.05f;
    stats.summary.max_luminance        = 0.95f;
    stats.summary.dominant_color_rgba  = {0.2f, 0.4f, 0.6f, 1.0f};
    stats.channels.resize(4u);
    stats.channels[0] = ChannelStats{0.0, 1.0, 0.5, 0.25, 0.02f, 0.98f};
    stats.channels[3] = ChannelStats{1.0, 1.0, 1.0, 0.0, 1.0f, 1.0f};
    builder.setImageStats(stats);

    MetadataInput meta{};
    meta.flags           = MetadataFlag::HasDpi | MetadataFlag::HasDefaultPivot;
    meta.dpi_x           = 144.0f;
    meta.dpi_y           = 144.0f;
    meta.default_pivot_x = 0.5f;
    meta.default_pivot_y = 0.5f;
    meta.regions.push_back(RegionInput{
        .id            = 101u,
        .flags         = RegionFlag::HasNineSlice | RegionFlag::HasPivot,
        .x             = 0u,
        .y             = 0u,
        .width         = 16u,
        .height        = 12u,
        .pivot_x       = 0.5f,
        .pivot_y       = 0.5f,
        .border_left   = 3u,
        .border_right  = 3u,
        .border_top    = 2u,
        .border_bottom = 2u,
        .name          = "button_bg",
    });
    meta.tags.push_back(TagInput{"author", "Melosyne"});
    meta.tags.push_back(TagInput{"author_dup", "Melosyne"}); // tests deduplication
    builder.setMetadata(meta);

    HistogramInput hist{};
    hist.bin_count = 16u;
    hist.range_min = 0.0f;
    hist.range_max = 1.0f;
    hist.channel_bins.assign(3u, std::vector<U32>(16u, 12u));
    hist.channel_bins[1][7] = 99u;
    builder.setHistogram(hist);

    ThumbnailInput thumb{};
    thumb.width  = 4u;
    thumb.height = 4u;
    thumb.pixel_format = PixelFormat::Rgba8Unorm;
    thumb.pixel_bytes.assign(4u * 4u * 4u, Byte{0x7Fu});
    thumb.pixel_bytes[0] = Byte{0xAB};
    builder.setThumbnail(thumb);

    CustomSectionInput custom{};
    custom.id        = static_cast<SectionId>(makeFourCc('U', 'S', 'E', 'R'));
    custom.alignment = 16u;
    custom.payload   = {Byte{0xDE}, Byte{0xAD}, Byte{0xBE}, Byte{0xEF}};
    MELOSYNE_EXPECT(builder.addCustomSection(custom).has_value());

    auto built = builder.build();
    MELOSYNE_EXPECT(built.has_value());
    if (!built.has_value()) {
        return;
    }

    // 256-byte prefix header validation only
    auto prefix = validateHeaderPrefix(std::span<const Byte>(built->data(), kHeaderSize));
    MELOSYNE_EXPECT(prefix.has_value());
    if (prefix.has_value()) {
        MELOSYNE_EXPECT(prefix->image.width == 16u);
        MELOSYNE_EXPECT(prefix->image.height == 12u);
        MELOSYNE_EXPECT(prefix->image.mip_levels == 3u);
        MELOSYNE_EXPECT(hasFlag(prefix->flags, HeaderFlag::HasMipChain));
        MELOSYNE_EXPECT(hasFlag(prefix->flags, HeaderFlag::HasThumbnail));
        MELOSYNE_EXPECT(hasFlag(prefix->flags, HeaderFlag::HasColorProfile));
    }

    auto view_res = MiirView::open(*built);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res.has_value()) {
        return;
    }
    const auto& view = *view_res;
    MELOSYNE_EXPECT(view.sourcePath() == "assets/textures/ui/panel_9slice.png");
    MELOSYNE_EXPECT(!view.tileTable()->has_value());

    // Check PIXL alignment (64 B) and zero-copy StridedImageView with 256 B row_pitch
    const auto pixl_sec = view.findSection(SectionId::Pixels);
    MELOSYNE_EXPECT(pixl_sec.has_value() && isAligned(pixl_sec->offset, 64u));

    auto mip0 = view.linearSliceView<U8>(0u, 0u, 0u);
    MELOSYNE_EXPECT(mip0.has_value());
    if (mip0.has_value()) {
        MELOSYNE_EXPECT(mip0->imageWidth() == 16u);
        MELOSYNE_EXPECT(mip0->imageHeight() == 12u);
        MELOSYNE_EXPECT(mip0->rowPitch() == 256u);
        MELOSYNE_EXPECT(!mip0->isTightlyPacked());
        MELOSYNE_EXPECT((*mip0)[5u, 7u, 0u] == static_cast<U8>((7u * 13u) & 0xFFu));
        MELOSYNE_EXPECT((*mip0)[5u, 7u, 1u] == static_cast<U8>((5u * 17u) & 0xFFu));
        MELOSYNE_EXPECT((*mip0)[5u, 7u, 3u] == 255u);
    }

    auto mip2 = view.linearSliceView<U8>(0u, 0u, 2u);
    MELOSYNE_EXPECT(mip2.has_value());
    if (mip2.has_value()) {
        MELOSYNE_EXPECT(mip2->imageWidth() == 4u && mip2->imageHeight() == 3u);
        MELOSYNE_EXPECT((*mip2)[2u, 3u, 0u] == static_cast<U8>((3u * 13u + 2u * 31u) & 0xFFu));
    }

    // Wrong channel type rejected
    MELOSYNE_EXPECT(!view.linearSliceView<F32>(0u, 0u, 0u).has_value());

    // Verify optional sections
    auto colr_view = view.colorProfile();
    MELOSYNE_EXPECT(colr_view.has_value() && colr_view->has_value());
    if (colr_view.has_value() && colr_view->has_value()) {
        MELOSYNE_EXPECT((*colr_view)->header().red_x == 0.680f);
        auto icc = (*colr_view)->iccProfileBytes();
        MELOSYNE_EXPECT(icc.has_value() && icc->size() == 4u && (*icc)[0] == Byte{0x49});
    }

    auto stat_view = view.imageStats();
    MELOSYNE_EXPECT(stat_view.has_value() && stat_view->has_value());
    if (stat_view.has_value() && stat_view->has_value()) {
        MELOSYNE_EXPECT((*stat_view)->header().opaque_bounds_width == 14u);
        auto c0 = (*stat_view)->channelStats(0u);
        MELOSYNE_EXPECT(c0.has_value() && c0->mean_value == 0.5);
    }

    auto meta_view = view.metadata();
    MELOSYNE_EXPECT(meta_view.has_value() && meta_view->has_value());
    if (meta_view.has_value() && meta_view->has_value()) {
        MELOSYNE_EXPECT((*meta_view)->regionCount() == 1u);
        auto reg = (*meta_view)->region(0u);
        MELOSYNE_EXPECT(reg.has_value() && reg->border_left == 3u);
        if (reg.has_value()) {
            auto rname = (*meta_view)->resolveString(reg->name);
            MELOSYNE_EXPECT(rname.has_value() && *rname == "button_bg");
        }
        auto t0 = (*meta_view)->tag(0u);
        auto t1 = (*meta_view)->tag(1u);
        MELOSYNE_EXPECT(t0.has_value() && t1.has_value());
        if (t0.has_value() && t1.has_value()) {
            // String pool deduplication check
            MELOSYNE_EXPECT(t0->value.offset == t1->value.offset);
            MELOSYNE_EXPECT((*meta_view)->resolveString(t0->value) == "Melosyne");
        }
    }

    auto hist_view = view.histogram();
    MELOSYNE_EXPECT(hist_view.has_value() && hist_view->has_value());
    if (hist_view.has_value() && hist_view->has_value()) {
        MELOSYNE_EXPECT((*hist_view)->binValue(1u, 7u) == 99u);
    }

    auto thumb_view = view.thumbnail();
    MELOSYNE_EXPECT(thumb_view.has_value() && thumb_view->has_value());
    if (thumb_view.has_value() && thumb_view->has_value()) {
        auto tv = (*thumb_view)->asStridedView<U8>();
        MELOSYNE_EXPECT(tv.has_value() && (*tv)[0u, 0u, 0u] == 0xABu);
    }

    auto custom_bytes = view.sectionBytes(custom.id);
    MELOSYNE_EXPECT(custom_bytes.has_value() && custom_bytes->size() == 4u && (*custom_bytes)[0] == Byte{0xDE});
}

void testTiledMixedCompressionAndEdgeTiles() {
    // 50x36 with 32x32 tiles -> 2x2 tiles:
    // (0,0)=32x32, (1,0)=18x32, (0,1)=32x4, (1,1)=18x4 (unpadded edge tiles!)
    MiirHeaderInput header_in{};
    header_in.source_codec                 = SourceImageCodec::Exr;
    header_in.source_path                  = "assets/env/hdr_panel.exr";
    header_in.image.width                  = 50u;
    header_in.image.height                 = 36u;
    header_in.image.depth                  = 1u;
    header_in.image.array_layers           = 1u;
    header_in.image.mip_levels             = 1u;
    header_in.image.pixel_format           = PixelFormat::Rgba16Float;
    header_in.image.dimension              = ImageDimension::Dim2D;
    header_in.image.storage_layout         = StorageLayout::Tiled;
    header_in.image.color_primaries        = ColorPrimaries::AcesCg;
    header_in.image.transfer_function      = TransferFunction::Linear;
    header_in.image.alpha_mode             = AlphaMode::Opaque;
    header_in.image.pixel_semantic         = PixelSemantic::EmissiveHdr;
    header_in.image.default_compression    = PixelCompression::Lz4;
    header_in.image.default_filter         = PixelFilter::ByteShuffle;
    header_in.image.pixel_alignment_log2   = kDefaultPageAlignmentLog2; // 4096 B page aligned
    header_in.image.tile_width             = 32u;
    header_in.image.tile_height            = 32u;

    auto builder_res = MiirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    auto builder = std::move(*builder_res);

    // Tile (0,0): compressed payload (simulated LZ4 + ByteShuffle)
    std::vector<Byte> fake_lz4(128u, Byte{0x5A});
    MELOSYNE_EXPECT(
        builder.setTile(0u, 0u, 0u, 0u, 0u, 0u, fake_lz4, PixelCompression::Lz4, PixelFilter::ByteShuffle).has_value()
    );

    // Tile (1,0): uncompressed raw 18x32 RGBA16Float (adaptive raw fallback!)
    std::vector<U16> raw_tile_10(18u * 32u * 4u, float32ToFloat16(3.5f));
    raw_tile_10[(7u * 18u + 11u) * 4u + 2u] = float32ToFloat16(12.25f);
    MELOSYNE_EXPECT(
        builder.setTile(
            0u,
            0u,
            0u,
            1u,
            0u,
            0u,
            std::as_bytes(std::span<const U16>(raw_tile_10)),
            PixelCompression::None,
            PixelFilter::None
        ).has_value()
    );

    // Tile (0,1): compressed 32x4
    std::vector<Byte> fake_lz4_01(48u, Byte{0x33});
    MELOSYNE_EXPECT(
        builder.setTile(0u, 0u, 0u, 0u, 1u, 0u, fake_lz4_01, PixelCompression::Lz4, PixelFilter::ByteShuffle).has_value()
    );

    // Tile (1,1): uncompressed edge corner 18x4 RGBA16Float
    std::vector<U16> raw_tile_11(18u * 4u * 4u, float32ToFloat16(0.5f));
    MELOSYNE_EXPECT(
        builder.setTile(
            0u,
            0u,
            0u,
            1u,
            1u,
            0u,
            std::as_bytes(std::span<const U16>(raw_tile_11)),
            PixelCompression::None,
            PixelFilter::None
        ).has_value()
    );

    auto built = builder.build();
    MELOSYNE_EXPECT(built.has_value());
    if (!built.has_value()) {
        return;
    }

    auto view_res = MiirView::open(*built);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res.has_value()) {
        return;
    }
    const auto& view = *view_res;
    MELOSYNE_EXPECT(hasFlag(view.header().flags, HeaderFlag::TiledStorage));
    MELOSYNE_EXPECT(hasFlag(view.header().flags, HeaderFlag::CompressedPixels));

    const auto pixl_sec = view.findSection(SectionId::Pixels);
    MELOSYNE_EXPECT(pixl_sec.has_value() && isAligned(pixl_sec->offset, 4096u));

    auto subr = view.subresources();
    auto ttbl = view.tileTable();
    MELOSYNE_EXPECT(subr.has_value() && ttbl.has_value() && ttbl->has_value());
    if (!subr.has_value() || !ttbl.has_value() || !ttbl->has_value()) {
        return;
    }

    auto s0 = subr->desc(0u, 0u, 0u);
    MELOSYNE_EXPECT(s0.has_value() && s0->tile_count == 4u);
    if (!s0.has_value()) {
        return;
    }

    auto idx_10 = (*ttbl)->tileIndexInSubresource(*s0, 1u, 0u, 0u);
    MELOSYNE_EXPECT(idx_10.has_value() && *idx_10 == 1u);
    if (idx_10.has_value()) {
        auto tv = view.uncompressedTileView<U16>(*idx_10);
        MELOSYNE_EXPECT(tv.has_value());
        if (tv.has_value()) {
            MELOSYNE_EXPECT(tv->imageWidth() == 18u && tv->imageHeight() == 32u);
            MELOSYNE_EXPECT(float16ToFloat32((*tv)[7u, 11u, 2u]) == 12.25f);
        }
    }

    // Compressed tile (0,0) must refuse direct uncompressedTileView
    MELOSYNE_EXPECT(!view.uncompressedTileView<U16>(0u).has_value());
}

void testCubeAnd3dSubresources() {
    // 6-face Cubemap with 2 mip levels (8x8 and 4x4) -> 12 subresources
    MiirHeaderInput header_in{};
    header_in.image.width                = 8u;
    header_in.image.height               = 8u;
    header_in.image.depth                = 1u;
    header_in.image.array_layers         = 1u;
    header_in.image.mip_levels           = 2u;
    header_in.image.pixel_format         = PixelFormat::Rgba32Float;
    header_in.image.dimension            = ImageDimension::Cube;
    header_in.image.storage_layout       = StorageLayout::Linear;
    header_in.image.pixel_alignment_log2 = kDefaultCompactAlignmentLog2;
    header_in.image.row_pitch_alignment  = 16u;

    auto builder_res = MiirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    auto builder = std::move(*builder_res);

    for (U32 face = 0u; face < 6u; ++face) {
        for (U32 mip = 0u; mip < 2u; ++mip) {
            const auto ext = computeMipExtent(8u, 8u, 1u, mip);
            std::vector<F32> data(static_cast<USize>(ext.width) * ext.height * 4u, static_cast<F32>(face * 10u + mip));
            MELOSYNE_EXPECT(
                builder.setLinearUncompressedSubresource(0u, face, mip, std::as_bytes(std::span<const F32>(data))).has_value()
            );
        }
    }

    auto built = builder.build();
    MELOSYNE_EXPECT(built.has_value());
    if (!built.has_value()) {
        return;
    }
    auto view_res = MiirView::open(*built);
    MELOSYNE_EXPECT(view_res.has_value());
    if (view_res.has_value()) {
        MELOSYNE_EXPECT(view_res->image().face_count == 6u);
        MELOSYNE_EXPECT(view_res->image().subresource_count == 12u);
        auto face4_mip1 = view_res->linearSliceView<F32>(0u, 4u, 1u);
        MELOSYNE_EXPECT(face4_mip1.has_value());
        if (face4_mip1.has_value()) {
            MELOSYNE_EXPECT((*face4_mip1)[2u, 2u, 0u] == 41.0f);
        }
    }
}

void testCorruptionRejection() {
    MiirHeaderInput header_in{};
    header_in.image.width                = 8u;
    header_in.image.height               = 8u;
    header_in.image.pixel_format         = PixelFormat::Rgba8Unorm;
    header_in.image.storage_layout       = StorageLayout::Linear;
    header_in.image.pixel_alignment_log2 = kDefaultCompactAlignmentLog2;
    header_in.image.row_pitch_alignment  = 64u;

    auto builder_res = MiirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    std::vector<Byte> pixels(8u * 8u * 4u, Byte{0x22});
    MELOSYNE_EXPECT(builder_res->setLinearUncompressedSubresource(0u, 0u, 0u, pixels).has_value());
    auto valid = builder_res->build();
    MELOSYNE_EXPECT(valid.has_value());
    if (!valid.has_value()) {
        return;
    }

    // 1. Corrupt magic
    {
        auto bad = *valid;
        bad[0] = Byte{'X'};
        auto res = validateContainer(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::InvalidMagic);
    }

    // 2. Clear Complete flag (and update header CRC so Complete check triggers)
    {
        auto bad = *valid;
        FileHeader hdr{};
        std::memcpy(&hdr, bad.data(), sizeof(FileHeader));
        hdr.flags &= ~HeaderFlag::Complete;
        hdr.header_crc32c = computeHeaderCrc32c(hdr);
        std::memcpy(bad.data(), &hdr, sizeof(FileHeader));
        auto res = validateContainer(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::IncompleteFile);
    }

    // 3. Corrupt header byte without updating CRC
    {
        auto bad = *valid;
        bad[0x15] ^= Byte{0x01};
        auto res = validateContainer(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 4. Corrupt PIXL payload byte
    {
        auto bad = *valid;
        bad.back() ^= Byte{0xFF};
        auto res = validateContainer(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 5. Truncated file
    {
        std::vector<Byte> truncated(valid->begin(), valid->end() - 16);
        auto res = validateContainer(truncated);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::InvalidHeader);
    }

    // 6. Strict reject unknown custom section when allow_unknown_sections == false
    {
        CustomSectionInput custom{};
        custom.id      = static_cast<SectionId>(makeFourCc('X', 'Y', 'Z', '1'));
        custom.payload = {Byte{1}, Byte{2}};
        MELOSYNE_EXPECT(builder_res->addCustomSection(custom).has_value());
        auto with_custom = builder_res->build();
        MELOSYNE_EXPECT(with_custom.has_value());
        if (with_custom.has_value()) {
            ValidationOptions strict_opts{};
            strict_opts.allow_unknown_sections = false;
            auto res = validateContainer(*with_custom, strict_opts);
            MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::UnexpectedSection);
        }
    }
}

} // namespace

int main() {
    try {
        testFloat16Conversions();
        testLinearMultiMipAndAllSections();
        testTiledMixedCompressionAndEdgeTiles();
        testCubeAnd3dSubresources();
        testCorruptionRejection();

        if (g_failures != 0) {
            std::fprintf(stderr, "MIIR format tests failed with %d failure(s).\n", g_failures);
            return 1;
        }
        std::printf("All MIIR format tests passed.\n");
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Unhandled exception: %s\n", ex.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "Unhandled unknown exception.\n");
        return 1;
    }
}

#include "MelosyneFormat/Miir/Miir.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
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

#define MELOSYNE_EXPECT(...)                       \
    do {                                           \
        if (!(__VA_ARGS__)) {                      \
            reportFailure(#__VA_ARGS__, __LINE__); \
        }                                          \
    } while (false)

[[nodiscard]] bool writeBinaryFile(
    const std::filesystem::path& path_,
    std::span<const Byte> bytes_
) {
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(
        reinterpret_cast<const char*>(bytes_.data()),
        static_cast<std::streamsize>(bytes_.size())
    );
    return out.good();
}

[[nodiscard]] std::vector<Byte> readBinaryFile(const std::filesystem::path& path_) {
    std::ifstream in(path_, std::ios::binary | std::ios::ate);
    if (!in) {
        return {};
    }
    const auto size = in.tellg();
    if (size <= 0) {
        return {};
    }
    std::vector<Byte> bytes(static_cast<USize>(size));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!in.good()) {
        return {};
    }
    return bytes;
}

[[nodiscard]] bool writePpmRgb8(
    const std::filesystem::path& path_,
    U32 width_,
    U32 height_,
    std::span<const U8> rgb_bytes_
) {
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << "P6\n" << width_ << " " << height_ << "\n255\n";
    out.write(
        reinterpret_cast<const char*>(rgb_bytes_.data()),
        static_cast<std::streamsize>(rgb_bytes_.size())
    );
    return out.good();
}

[[nodiscard]] U8 linearToSrgb8(F32 linear_) noexcept {
    const F32 clamped = std::clamp(linear_, 0.0f, 1.0f);
    const F32 srgb    = clamped <= 0.0031308f
        ? clamped * 12.92f
        : 1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f;
    return static_cast<U8>(std::clamp(std::lround(srgb * 255.0f), 0L, 255L));
}

[[nodiscard]] F32 acesFilmToneMap(F32 x_) noexcept {
    const F32 a = 2.51f;
    const F32 b = 0.03f;
    const F32 c = 2.43f;
    const F32 d = 0.59f;
    const F32 e = 0.14f;
    const F32 v = std::max(0.0f, x_);
    return std::clamp((v * (a * v + b)) / (v * (c * v + d) + e), 0.0f, 1.0f);
}

void synthesizeSrgbSpriteWithMipChain(const std::filesystem::path& out_dir_) {
    constexpr U32 kWidth     = 256u;
    constexpr U32 kHeight    = 256u;
    constexpr U16 kMipLevels = 9u; // 256 -> 1

    std::vector<U8> mip0(static_cast<USize>(kWidth) * kHeight * 4u, 0u);
    U32 min_x = kWidth;
    U32 min_y = kHeight;
    U32 max_x = 0u;
    U32 max_y = 0u;

    std::vector<std::vector<U32>> hist_bins(4u, std::vector<U32>(256u, 0u));
    std::array<F64, 4> sum{};
    std::array<F64, 4> min_val{1.0, 1.0, 1.0, 1.0};
    std::array<F64, 4> max_val{0.0, 0.0, 0.0, 0.0};

    // Synthesize a clean rounded emblem sprite with transparent margin & crisp color bars
    for (U32 y = 0u; y < kHeight; ++y) {
        for (U32 x = 0u; x < kWidth; ++x) {
            const F32 nx = (static_cast<F32>(x) + 0.5f) / static_cast<F32>(kWidth) * 2.0f - 1.0f;
            const F32 ny = (static_cast<F32>(y) + 0.5f) / static_cast<F32>(kHeight) * 2.0f - 1.0f;
            const F32 r  = std::sqrt(nx * nx + ny * ny);

            U8 red   = 0u;
            U8 green = 0u;
            U8 blue  = 0u;
            U8 alpha = 0u;

            if (r <= 0.82f) {
                const F32 ring = std::abs(r - 0.68f);
                const F32 checker = ((x / 16u + y / 16u) % 2u == 0u) ? 1.0f : 0.78f;
                const F32 grad_r = (0.5f + 0.5f * nx) * checker;
                const F32 grad_g = (0.5f - 0.5f * ny) * checker;
                const F32 grad_b = (0.35f + 0.55f * (1.0f - r)) * checker;
                red   = linearToSrgb8(ring < 0.035f ? 0.95f : grad_r);
                green = linearToSrgb8(ring < 0.035f ? 0.85f : grad_g);
                blue  = linearToSrgb8(ring < 0.035f ? 0.30f : grad_b);
                alpha = r <= 0.78f ? 255u : static_cast<U8>(std::clamp((0.82f - r) / 0.04f * 255.0f, 0.0f, 255.0f));
            }

            if (alpha > 0u) {
                min_x = std::min(min_x, x);
                min_y = std::min(min_y, y);
                max_x = std::max(max_x, x);
                max_y = std::max(max_y, y);
            }

            const USize base = (static_cast<USize>(y) * kWidth + x) * 4u;
            mip0[base + 0u] = red;
            mip0[base + 1u] = green;
            mip0[base + 2u] = blue;
            mip0[base + 3u] = alpha;

            const std::array<U8, 4> px{red, green, blue, alpha};
            for (USize c = 0u; c < 4u; ++c) {
                ++hist_bins[c][px[c]];
                const F64 norm = static_cast<F64>(px[c]) / 255.0;
                sum[c] += norm;
                min_val[c] = std::min(min_val[c], norm);
                max_val[c] = std::max(max_val[c], norm);
            }
        }
    }

    // Build box-filtered mip chain
    std::vector<std::vector<U8>> mips;
    mips.reserve(kMipLevels);
    mips.push_back(mip0);
    for (U16 mip = 1u; mip < kMipLevels; ++mip) {
        const auto prev_ext = computeMipExtent(kWidth, kHeight, 1u, static_cast<U32>(mip - 1u));
        const auto ext      = computeMipExtent(kWidth, kHeight, 1u, mip);
        const auto& prev    = mips.back();
        std::vector<U8> cur(static_cast<USize>(ext.width) * ext.height * 4u, 0u);
        for (U32 y = 0u; y < ext.height; ++y) {
            for (U32 x = 0u; x < ext.width; ++x) {
                const U32 sx0 = std::min(x * 2u, prev_ext.width - 1u);
                const U32 sx1 = std::min(x * 2u + 1u, prev_ext.width - 1u);
                const U32 sy0 = std::min(y * 2u, prev_ext.height - 1u);
                const U32 sy1 = std::min(y * 2u + 1u, prev_ext.height - 1u);
                const USize dst = (static_cast<USize>(y) * ext.width + x) * 4u;
                for (USize c = 0u; c < 4u; ++c) {
                    const U32 acc =
                        prev[(static_cast<USize>(sy0) * prev_ext.width + sx0) * 4u + c] +
                        prev[(static_cast<USize>(sy0) * prev_ext.width + sx1) * 4u + c] +
                        prev[(static_cast<USize>(sy1) * prev_ext.width + sx0) * 4u + c] +
                        prev[(static_cast<USize>(sy1) * prev_ext.width + sx1) * 4u + c];
                    cur[dst + c] = static_cast<U8>((acc + 2u) / 4u);
                }
            }
        }
        mips.push_back(std::move(cur));
    }

    MiirHeaderInput header_in{};
    header_in.importer_version           = 1u;
    header_in.analysis_version           = 1u;
    header_in.source_codec               = SourceImageCodec::Png;
    header_in.source_bit_depth           = 8u;
    header_in.source_channel_count       = 4u;
    header_in.source_path                = "synthetic/sprite_emblem_srgb.png";
    header_in.image.width                = kWidth;
    header_in.image.height               = kHeight;
    header_in.image.mip_levels           = kMipLevels;
    header_in.image.pixel_format         = PixelFormat::Rgba8Unorm;
    header_in.image.dimension            = ImageDimension::Dim2D;
    header_in.image.storage_layout       = StorageLayout::Linear;
    header_in.image.color_primaries      = ColorPrimaries::Bt709;
    header_in.image.transfer_function    = TransferFunction::Srgb;
    header_in.image.alpha_mode           = AlphaMode::Straight;
    header_in.image.pixel_semantic       = PixelSemantic::UiSprite;
    header_in.image.pixel_alignment_log2 = kDefaultPageAlignmentLog2;
    header_in.image.row_pitch_alignment  = 256u;

    auto builder_res = MiirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    auto builder = std::move(*builder_res);

    for (U16 mip = 0u; mip < kMipLevels; ++mip) {
        MELOSYNE_EXPECT(
            builder.setLinearUncompressedSubresource(
                0u,
                0u,
                mip,
                std::as_bytes(std::span<const U8>(mips[mip]))
            ).has_value()
        );
    }

    ImageStatsInput stats{};
    stats.summary.flags                = ImageStatsFlag::HasOpaqueBounds | ImageStatsFlag::HasLuminance;
    stats.summary.opaque_bounds_x      = min_x;
    stats.summary.opaque_bounds_y      = min_y;
    stats.summary.opaque_bounds_width  = max_x - min_x + 1u;
    stats.summary.opaque_bounds_height = max_y - min_y + 1u;
    const F64 pixel_count              = static_cast<F64>(kWidth) * static_cast<F64>(kHeight);
    stats.channels.resize(4u);
    for (USize c = 0u; c < 4u; ++c) {
        stats.channels[c].min_value  = min_val[c];
        stats.channels[c].max_value  = max_val[c];
        stats.channels[c].mean_value = sum[c] / pixel_count;
    }
    builder.setImageStats(stats);

    HistogramInput hist{};
    hist.bin_count    = 256u;
    hist.range_min    = 0.0f;
    hist.range_max    = 1.0f;
    hist.channel_bins = std::move(hist_bins);
    builder.setHistogram(std::move(hist));

    // Reuse mip 2 (64x64) as instant asset-browser thumbnail
    ThumbnailInput thumb{};
    thumb.width             = 64u;
    thumb.height            = 64u;
    thumb.pixel_format      = PixelFormat::Rgba8Unorm;
    thumb.transfer_function = TransferFunction::Srgb;
    thumb.pixel_bytes.assign(
        std::as_bytes(std::span<const U8>(mips[2])).begin(),
        std::as_bytes(std::span<const U8>(mips[2])).end()
    );
    builder.setThumbnail(std::move(thumb));

    MetadataInput meta{};
    meta.flags           = MetadataFlag::HasDefaultPivot;
    meta.default_pivot_x = 0.5f;
    meta.default_pivot_y = 0.5f;
    meta.regions.push_back(RegionInput{
        .id     = 1u,
        .flags  = RegionFlag::HasPivot,
        .x      = min_x,
        .y      = min_y,
        .width  = max_x - min_x + 1u,
        .height = max_y - min_y + 1u,
        .pivot_x = 0.5f,
        .pivot_y = 0.5f,
        .name   = "emblem_tight_bounds",
    });
    meta.tags.push_back(TagInput{"generator", "MelosyneFormat synthetic test"});
    builder.setMetadata(std::move(meta));

    auto built = builder.build();
    MELOSYNE_EXPECT(built.has_value());
    if (!built.has_value()) {
        return;
    }

    const auto miir_path = out_dir_ / "sprite_emblem_srgb.miir";
    MELOSYNE_EXPECT(writeBinaryFile(miir_path, *built));

    const auto reloaded = readBinaryFile(miir_path);
    auto view_res = MiirView::open(reloaded);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res.has_value()) {
        return;
    }

    auto view_mip0 = view_res->linearSliceView<U8>(0u, 0u, 0u);
    MELOSYNE_EXPECT(view_mip0.has_value());
    if (view_mip0.has_value()) {
        // Verify bit-exact round-trip & export viewable PPM
        std::vector<U8> ppm_rgb(static_cast<USize>(kWidth) * kHeight * 3u);
        for (U32 y = 0u; y < kHeight; ++y) {
            for (U32 x = 0u; x < kWidth; ++x) {
                const USize src_base = (static_cast<USize>(y) * kWidth + x) * 4u;
                for (USize c = 0u; c < 4u; ++c) {
                    if ((*view_mip0)[y, x, c] != mip0[src_base + c]) {
                        reportFailure("sRGB sprite pixel mismatch after disk roundtrip", __LINE__);
                        return;
                    }
                }
                const USize dst_base = (static_cast<USize>(y) * kWidth + x) * 3u;
                // Composite over dark checkerboard for PPM visualization
                const F32 a  = static_cast<F32>((*view_mip0)[y, x, 3u]) / 255.0f;
                const U8 bg  = ((x / 8u + y / 8u) % 2u == 0u) ? 40u : 56u;
                ppm_rgb[dst_base + 0u] = static_cast<U8>((*view_mip0)[y, x, 0u] * a + bg * (1.0f - a));
                ppm_rgb[dst_base + 1u] = static_cast<U8>((*view_mip0)[y, x, 1u] * a + bg * (1.0f - a));
                ppm_rgb[dst_base + 2u] = static_cast<U8>((*view_mip0)[y, x, 2u] * a + bg * (1.0f - a));
            }
        }
        MELOSYNE_EXPECT(writePpmRgb8(out_dir_ / "sprite_emblem_srgb.ppm", kWidth, kHeight, ppm_rgb));
    }

    std::cout << "[OK] sprite_emblem_srgb.miir: " << built->size()
              << " B (256x256 RGBA8Unorm, 9 mips, opaque bounds "
              << (max_x - min_x + 1u) << "x" << (max_y - min_y + 1u) << ")\n";
}

void synthesizeHdrTiledSky(const std::filesystem::path& out_dir_) {
    constexpr U32 kWidth  = 256u;
    constexpr U32 kHeight = 128u;
    constexpr U16 kTile   = 64u;

    std::vector<U16> hdr_pixels(static_cast<USize>(kWidth) * kHeight * 4u);
    F32 max_lum = 0.0f;
    F64 sum_lum = 0.0;
    F64 log_sum = 0.0;

    for (U32 y = 0u; y < kHeight; ++y) {
        const F32 v = (static_cast<F32>(y) + 0.5f) / static_cast<F32>(kHeight);
        for (U32 x = 0u; x < kWidth; ++x) {
            const F32 u = (static_cast<F32>(x) + 0.5f) / static_cast<F32>(kWidth);
            // Sky gradient + bright HDR sun disk peaking around 16.0 linear luminance
            const F32 horizon = std::exp(-std::abs(v - 0.58f) * 6.0f);
            F32 r = 0.08f + 0.85f * horizon;
            F32 g = 0.14f + 0.48f * horizon;
            F32 b = 0.36f * (1.0f - v * 0.7f) + 0.25f * horizon;

            const F32 du = u - 0.65f;
            const F32 dv = (v - 0.42f) * 0.5f;
            const F32 dist2 = du * du + dv * dv;
            const F32 sun = 15.0f * std::exp(-dist2 / 0.00045f) + 1.8f * std::exp(-dist2 / 0.008f);
            r += sun * 1.00f;
            g += sun * 0.82f;
            b += sun * 0.55f;

            const F32 lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            max_lum = std::max(max_lum, lum);
            sum_lum += static_cast<F64>(lum);
            log_sum += std::log(std::max<F64>(1e-4, static_cast<F64>(lum)));

            const USize base = (static_cast<USize>(y) * kWidth + x) * 4u;
            hdr_pixels[base + 0u] = float32ToFloat16(r);
            hdr_pixels[base + 1u] = float32ToFloat16(g);
            hdr_pixels[base + 2u] = float32ToFloat16(b);
            hdr_pixels[base + 3u] = float32ToFloat16(1.0f);
        }
    }

    MiirHeaderInput header_in{};
    header_in.importer_version           = 1u;
    header_in.analysis_version           = 1u;
    header_in.source_codec               = SourceImageCodec::Exr;
    header_in.source_bit_depth           = 16u;
    header_in.source_channel_count       = 4u;
    header_in.source_path                = "synthetic/sunset_sky_hdr.exr";
    header_in.image.width                = kWidth;
    header_in.image.height               = kHeight;
    header_in.image.mip_levels           = 1u;
    header_in.image.pixel_format         = PixelFormat::Rgba16Float;
    header_in.image.dimension            = ImageDimension::Dim2D;
    header_in.image.storage_layout       = StorageLayout::Tiled;
    header_in.image.color_primaries      = ColorPrimaries::Bt709;
    header_in.image.transfer_function    = TransferFunction::Linear;
    header_in.image.alpha_mode           = AlphaMode::Opaque;
    header_in.image.pixel_semantic       = PixelSemantic::EnvironmentMap;
    header_in.image.pixel_alignment_log2 = kDefaultPageAlignmentLog2;
    header_in.image.tile_width           = kTile;
    header_in.image.tile_height          = kTile;

    auto builder_res = MiirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    auto builder = std::move(*builder_res);

    MELOSYNE_EXPECT(
        builder.setTiledUncompressedSubresource(
            0u,
            0u,
            0u,
            std::as_bytes(std::span<const U16>(hdr_pixels))
        ).has_value()
    );

    ColorProfileInput colr{};
    colr.flags                = ColorProfileFlag::HasHdrMastering | ColorProfileFlag::HasExposure;
    colr.white_point_nits     = 100.0f;
    colr.max_luminance_nits   = max_lum * 100.0f;
    colr.exposure_ev          = -0.5f;
    builder.setColorProfile(colr);

    const F64 total_px = static_cast<F64>(kWidth) * static_cast<F64>(kHeight);
    ImageStatsInput stats{};
    stats.summary.flags                 = ImageStatsFlag::HasLuminance | ImageStatsFlag::IsOpaque | ImageStatsFlag::HasHdrValues;
    stats.summary.average_luminance     = sum_lum / total_px;
    stats.summary.log_average_luminance = std::exp(log_sum / total_px);
    stats.summary.max_luminance         = max_lum;
    stats.channels.resize(4u);
    stats.channels[0].max_value = max_lum;
    builder.setImageStats(stats);

    // Tone-mapped 64x32 RGBA8Unorm preview thumbnail
    ThumbnailInput thumb{};
    thumb.width             = 64u;
    thumb.height            = 32u;
    thumb.pixel_format      = PixelFormat::Rgba8Unorm;
    thumb.transfer_function = TransferFunction::Srgb;
    thumb.pixel_bytes.resize(64u * 32u * 4u);
    for (U32 y = 0u; y < 32u; ++y) {
        for (U32 x = 0u; x < 64u; ++x) {
            const USize src = (static_cast<USize>(y * 4u) * kWidth + x * 4u) * 4u;
            const USize dst = (static_cast<USize>(y) * 64u + x) * 4u;
            thumb.pixel_bytes[dst + 0u] = static_cast<Byte>(linearToSrgb8(acesFilmToneMap(float16ToFloat32(hdr_pixels[src + 0u]))));
            thumb.pixel_bytes[dst + 1u] = static_cast<Byte>(linearToSrgb8(acesFilmToneMap(float16ToFloat32(hdr_pixels[src + 1u]))));
            thumb.pixel_bytes[dst + 2u] = static_cast<Byte>(linearToSrgb8(acesFilmToneMap(float16ToFloat32(hdr_pixels[src + 2u]))));
            thumb.pixel_bytes[dst + 3u] = Byte{255};
        }
    }
    builder.setThumbnail(std::move(thumb));

    auto built = builder.build();
    MELOSYNE_EXPECT(built.has_value());
    if (!built.has_value()) {
        return;
    }

    const auto miir_path = out_dir_ / "sunset_sky_hdr_tiled.miir";
    MELOSYNE_EXPECT(writeBinaryFile(miir_path, *built));

    const auto reloaded = readBinaryFile(miir_path);
    auto view_res = MiirView::open(reloaded);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res.has_value()) {
        return;
    }

    auto subr = view_res->subresources();
    auto ttbl = view_res->tileTable();
    MELOSYNE_EXPECT(subr.has_value() && ttbl.has_value() && ttbl->has_value());
    if (!subr.has_value() || !ttbl.has_value() || !ttbl->has_value()) {
        return;
    }
    auto s0 = subr->desc(0u, 0u, 0u);
    MELOSYNE_EXPECT(s0.has_value() && s0->tile_count == 8u);
    if (!s0.has_value()) {
        return;
    }

    // Reconstruct full image from tiles and verify bit-exact Float16 round-trip
    std::vector<U8> tonemapped_ppm(static_cast<USize>(kWidth) * kHeight * 3u);
    for (U16 ty = 0u; ty < 2u; ++ty) {
        for (U16 tx = 0u; tx < 4u; ++tx) {
            auto idx = (*ttbl)->tileIndexInSubresource(*s0, tx, ty, 0u);
            MELOSYNE_EXPECT(idx.has_value());
            if (!idx.has_value()) {
                return;
            }
            auto tv = view_res->uncompressedTileView<U16>(*idx);
            MELOSYNE_EXPECT(tv.has_value());
            if (!tv.has_value()) {
                return;
            }
            for (U32 dy = 0u; dy < tv->imageHeight(); ++dy) {
                for (U32 dx = 0u; dx < tv->imageWidth(); ++dx) {
                    const U32 gx = static_cast<U32>(tx) * kTile + dx;
                    const U32 gy = static_cast<U32>(ty) * kTile + dy;
                    const USize orig = (static_cast<USize>(gy) * kWidth + gx) * 4u;
                    for (USize c = 0u; c < 4u; ++c) {
                        if ((*tv)[dy, dx, c] != hdr_pixels[orig + c]) {
                            reportFailure("HDR Float16 tile mismatch after disk roundtrip", __LINE__);
                            return;
                        }
                    }
                    const USize dst = (static_cast<USize>(gy) * kWidth + gx) * 3u;
                    tonemapped_ppm[dst + 0u] = linearToSrgb8(acesFilmToneMap(float16ToFloat32((*tv)[dy, dx, 0u])));
                    tonemapped_ppm[dst + 1u] = linearToSrgb8(acesFilmToneMap(float16ToFloat32((*tv)[dy, dx, 1u])));
                    tonemapped_ppm[dst + 2u] = linearToSrgb8(acesFilmToneMap(float16ToFloat32((*tv)[dy, dx, 2u])));
                }
            }
        }
    }
    MELOSYNE_EXPECT(writePpmRgb8(out_dir_ / "sunset_sky_hdr_tonemapped.ppm", kWidth, kHeight, tonemapped_ppm));

    std::cout << "[OK] sunset_sky_hdr_tiled.miir: " << built->size()
              << " B (256x128 RGBA16Float, 64x64 tiled, peak HDR lum " << max_lum << ")\n";
}

void synthesizeNormalMapRg16Snorm(const std::filesystem::path& out_dir_) {
    constexpr U32 kSize = 128u;
    std::vector<I16> normal_xy(static_cast<USize>(kSize) * kSize * 2u);
    std::vector<U8> preview_ppm(static_cast<USize>(kSize) * kSize * 3u);

    constexpr F32 kTwoPi = 6.283185307f;
    for (U32 y = 0u; y < kSize; ++y) {
        const F32 v = static_cast<F32>(y) / static_cast<F32>(kSize);
        for (U32 x = 0u; x < kSize; ++x) {
            const F32 u  = static_cast<F32>(x) / static_cast<F32>(kSize);
            const F32 dx = 0.45f * std::cos(u * kTwoPi * 3.0f) * std::sin(v * kTwoPi * 3.0f);
            const F32 dy = 0.45f * std::sin(u * kTwoPi * 3.0f) * std::cos(v * kTwoPi * 3.0f);
            const F32 inv_len = 1.0f / std::sqrt(dx * dx + dy * dy + 1.0f);
            const F32 nx = -dx * inv_len;
            const F32 ny = -dy * inv_len;
            const F32 nz = inv_len;

            const USize base = (static_cast<USize>(y) * kSize + x) * 2u;
            normal_xy[base + 0u] = static_cast<I16>(std::lround(std::clamp(nx, -1.0f, 1.0f) * 32767.0f));
            normal_xy[base + 1u] = static_cast<I16>(std::lround(std::clamp(ny, -1.0f, 1.0f) * 32767.0f));

            const USize pbase = (static_cast<USize>(y) * kSize + x) * 3u;
            preview_ppm[pbase + 0u] = static_cast<U8>(std::lround((nx * 0.5f + 0.5f) * 255.0f));
            preview_ppm[pbase + 1u] = static_cast<U8>(std::lround((ny * 0.5f + 0.5f) * 255.0f));
            preview_ppm[pbase + 2u] = static_cast<U8>(std::lround((nz * 0.5f + 0.5f) * 255.0f));
        }
    }

    MiirHeaderInput header_in{};
    header_in.importer_version           = 1u;
    header_in.source_codec               = SourceImageCodec::Tiff;
    header_in.source_bit_depth           = 16u;
    header_in.source_channel_count       = 2u;
    header_in.source_path                = "synthetic/wave_normal_rg16s.tif";
    header_in.image.width                = kSize;
    header_in.image.height               = kSize;
    header_in.image.pixel_format         = PixelFormat::Rg16Snorm;
    header_in.image.dimension            = ImageDimension::Dim2D;
    header_in.image.storage_layout       = StorageLayout::Linear;
    header_in.image.color_primaries      = ColorPrimaries::UnspecifiedLinear;
    header_in.image.transfer_function    = TransferFunction::Linear;
    header_in.image.alpha_mode           = AlphaMode::ChannelData;
    header_in.image.pixel_semantic       = PixelSemantic::NormalMapTangent;
    header_in.image.normal_convention    = NormalConvention::OpenGlPlusY;
    header_in.image.channel_semantics    = {
        ChannelSemantic::NormalX,
        ChannelSemantic::NormalY,
        ChannelSemantic::Unused,
        ChannelSemantic::Unused,
    };
    header_in.image.pixel_alignment_log2 = kDefaultCompactAlignmentLog2;
    header_in.image.row_pitch_alignment  = 64u;

    auto builder_res = MiirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    MELOSYNE_EXPECT(
        builder_res->setLinearUncompressedSubresource(
            0u,
            0u,
            0u,
            std::as_bytes(std::span<const I16>(normal_xy))
        ).has_value()
    );

    auto built = builder_res->build();
    MELOSYNE_EXPECT(built.has_value());
    if (!built.has_value()) {
        return;
    }

    const auto miir_path = out_dir_ / "wave_normal_rg16s.miir";
    MELOSYNE_EXPECT(writeBinaryFile(miir_path, *built));
    MELOSYNE_EXPECT(writePpmRgb8(out_dir_ / "wave_normal_preview.ppm", kSize, kSize, preview_ppm));

    const auto reloaded = readBinaryFile(miir_path);
    auto view_res = MiirView::open(reloaded);
    MELOSYNE_EXPECT(view_res.has_value());
    if (view_res.has_value()) {
        MELOSYNE_EXPECT(view_res->image().normal_convention == NormalConvention::OpenGlPlusY);
        MELOSYNE_EXPECT(view_res->image().alpha_mode == AlphaMode::ChannelData);
        auto slice = view_res->linearSliceView<I16>(0u, 0u, 0u);
        MELOSYNE_EXPECT(slice.has_value());
        if (slice.has_value()) {
            MELOSYNE_EXPECT((*slice)[17u, 41u, 0u] == normal_xy[(17u * kSize + 41u) * 2u + 0u]);
            MELOSYNE_EXPECT((*slice)[17u, 41u, 1u] == normal_xy[(17u * kSize + 41u) * 2u + 1u]);
        }
    }

    std::cout << "[OK] wave_normal_rg16s.miir: " << built->size()
              << " B (128x128 RG16Snorm tangent normal map, OpenGL +Y)\n";
}

int runAll() {
    const std::filesystem::path out_dir = std::filesystem::current_path() / "generated_images";
    std::filesystem::create_directories(out_dir);

    synthesizeSrgbSpriteWithMipChain(out_dir);
    synthesizeHdrTiledSky(out_dir);
    synthesizeNormalMapRg16Snorm(out_dir);

    if (g_failures != 0) {
        std::cerr << "Image synthesis roundtrip tests failed with " << g_failures << " failure(s).\n";
        return 1;
    }
    std::cout << "All MIIR image synthesis roundtrip tests passed.\n";
    return 0;
}

} // namespace

int main() {
    try {
        return runAll();
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Unhandled exception: %s\n", ex.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "Unhandled unknown exception.\n");
        return 1;
    }
}

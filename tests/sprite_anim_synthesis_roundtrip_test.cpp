#include "MelosyneFormat/Miir/Miir.hpp"
#include "MelosyneFormat/Mmir/Mmir.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using namespace Melosyne::Format;

int g_failures = 0;

void reportFailure(const char* expr_, int line_) {
    std::fprintf(stderr, "[FAIL] line %d: %s\n", line_, expr_);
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

void drawFilledCircle(
    std::vector<U8>& rgba_,
    U32 sheet_w_,
    U32 origin_x_,
    U32 origin_y_,
    F32 cx_,
    F32 cy_,
    F32 radius_,
    Motion::ColorRgba8 color_
) {
    for (U32 y = 0u; y < 32u; ++y) {
        for (U32 x = 0u; x < 32u; ++x) {
            const F32 dx = static_cast<F32>(x) + 0.5f - cx_;
            const F32 dy = static_cast<F32>(y) + 0.5f - cy_;
            if (dx * dx + dy * dy <= radius_ * radius_) {
                const USize idx = (static_cast<USize>(origin_y_ + y) * sheet_w_ + (origin_x_ + x)) * 4u;
                rgba_[idx + 0u] = color_.r;
                rgba_[idx + 1u] = color_.g;
                rgba_[idx + 2u] = color_.b;
                rgba_[idx + 3u] = color_.a;
            }
        }
    }
}

void drawFilledRect(
    std::vector<U8>& rgba_,
    U32 sheet_w_,
    U32 origin_x_,
    U32 origin_y_,
    U32 x0_,
    U32 y0_,
    U32 w_,
    U32 h_,
    Motion::ColorRgba8 color_
) {
    for (U32 y = y0_; y < std::min(32u, y0_ + h_); ++y) {
        for (U32 x = x0_; x < std::min(32u, x0_ + w_); ++x) {
            const USize idx = (static_cast<USize>(origin_y_ + y) * sheet_w_ + (origin_x_ + x)) * 4u;
            rgba_[idx + 0u] = color_.r;
            rgba_[idx + 1u] = color_.g;
            rgba_[idx + 2u] = color_.b;
            rgba_[idx + 3u] = color_.a;
        }
    }
}

int runAll() {
    const std::filesystem::path out_dir = std::filesystem::current_path() / "generated_sprite_anim";
    std::filesystem::create_directories(out_dir);

    // 1. Synthesize a 256x64 RGBA8Unorm sprite sheet (.miir) with:
    //    Row 0 (y=0):  8 character body frames (32x32 each): 2 idle, 3 run, 3 slash
    //    Row 1 (y=32): 3 additive slash arc FX frames (32x32 each) + 1 ground shadow (32x32)
    constexpr U32 kSheetW = 256u;
    constexpr U32 kSheetH = 64u;
    std::vector<U8> sheet_rgba(static_cast<USize>(kSheetW) * kSheetH * 4u, 0u);

    for (U32 f = 0u; f < 8u; ++f) {
        const U32 ox  = f * 32u;
        const F32 bob = (f == 1u || f == 3u || f == 6u) ? -2.0f : 0.0f;
        const F32 lean = (f >= 5u) ? 3.0f : 0.0f;
        // Knight body & visor
        drawFilledRect(sheet_rgba, kSheetW, ox, 0u, 11u + static_cast<U32>(lean), static_cast<U32>(14.0f + bob), 10u, 13u, Motion::ColorRgba8{70u, 120u, 220u, 255u});
        drawFilledCircle(sheet_rgba, kSheetW, ox, 0u, 16.0f + lean, 10.0f + bob, 5.2f, Motion::ColorRgba8{230u, 235u, 245u, 255u});
        drawFilledRect(sheet_rgba, kSheetW, ox, 0u, 15u + static_cast<U32>(lean), static_cast<U32>(9.0f + bob), 5u, 2u, Motion::ColorRgba8{40u, 220u, 255u, 255u});
    }

    // Row 1: 3 slash glow arcs + shadow at col 3
    for (U32 k = 0u; k < 3u; ++k) {
        const U32 ox = k * 32u;
        drawFilledCircle(
            sheet_rgba,
            kSheetW,
            ox,
            32u,
            18.0f + static_cast<F32>(k) * 2.0f,
            16.0f,
            8.0f + static_cast<F32>(k) * 1.5f,
            Motion::ColorRgba8{255u, static_cast<U8>(180u + k * 25u), 60u, 210u}
        );
    }
    drawFilledRect(sheet_rgba, kSheetW, 3u * 32u, 32u, 9u, 25u, 14u, 4u, Motion::ColorRgba8{15u, 15u, 25u, 140u});

    Miir::MiirHeaderInput miir_in{};
    miir_in.importer_version           = 1u;
    miir_in.source_codec               = Image::SourceImageCodec::Aseprite;
    miir_in.source_bit_depth           = 8u;
    miir_in.source_channel_count       = 4u;
    miir_in.source_path                = "synthetic/knight_sheet.aseprite";
    miir_in.image.width                = kSheetW;
    miir_in.image.height               = kSheetH;
    miir_in.image.pixel_format         = Image::PixelFormat::Rgba8Unorm;
    miir_in.image.dimension            = Image::ImageDimension::Dim2D;
    miir_in.image.storage_layout       = Image::StorageLayout::Linear;
    miir_in.image.pixel_semantic       = Image::PixelSemantic::UiSprite;
    miir_in.image.pixel_alignment_log2 = Miir::kDefaultCompactAlignmentLog2;
    miir_in.image.row_pitch_alignment  = 64u;

    auto miir_builder = Miir::MiirBuilder::create(miir_in);
    MELOSYNE_EXPECT(miir_builder.has_value());
    if (!miir_builder.has_value()) {
        return 1;
    }
    MELOSYNE_EXPECT(
        miir_builder->setLinearUncompressedSubresource(
            0u,
            0u,
            0u,
            std::as_bytes(std::span<const U8>(sheet_rgba))
        ).has_value()
    );
    auto miir_bytes = miir_builder->build();
    MELOSYNE_EXPECT(miir_bytes.has_value());
    if (!miir_bytes.has_value()) {
        return 1;
    }
    const auto miir_path = out_dir / "knight_sheet.miir";
    MELOSYNE_EXPECT(writeBinaryFile(miir_path, *miir_bytes));

    // 2. Build linked .mmir sprite animation referencing knight_sheet.miir
    Mmir::MmirHeaderInput mmir_in{};
    mmir_in.importer_version           = 1u;
    mmir_in.analysis_version           = 1u;
    mmir_in.source_codec               = Motion::SourceSpriteAnimCodec::Aseprite;
    mmir_in.source_path                = "synthetic/knight_sheet.aseprite";
    mmir_in.anim.canvas_width          = 32u;
    mmir_in.anim.canvas_height         = 32u;
    mmir_in.anim.pixels_per_unit       = 16.0f;
    mmir_in.anim.default_pivot_x       = 0.5f;
    mmir_in.anim.default_pivot_y       = 0.9f;
    mmir_in.anim.tick_rate_num         = 1000u;
    mmir_in.anim.tick_rate_den         = 1u;
    mmir_in.anim.section_alignment_log2 = Mmir::kDefaultAlignmentLog2;

    auto mmir_builder_res = Mmir::MmirBuilder::create(mmir_in);
    MELOSYNE_EXPECT(mmir_builder_res.has_value());
    if (!mmir_builder_res.has_value()) {
        return 1;
    }
    auto mmir_builder = std::move(*mmir_builder_res);
    mmir_builder.enableAutoStats(true);

    Hash256 linked_hash{};
    const U32 sheet_crc = computeCrc32c(*miir_bytes);
    linked_hash[0] = static_cast<U8>(sheet_crc & 0xFFu);
    linked_hash[1] = static_cast<U8>((sheet_crc >> 8u) & 0xFFu);
    linked_hash[2] = static_cast<U8>((sheet_crc >> 16u) & 0xFFu);
    linked_hash[3] = static_cast<U8>((sheet_crc >> 24u) & 0xFFu);

    MELOSYNE_EXPECT(mmir_builder.addAtlas(Mmir::AtlasSourceInput{
        .id           = 1u,
        .asset_hash   = linked_hash,
        .atlas_width  = kSheetW,
        .atlas_height = kSheetH,
        .flags        = Mmir::AtlasRefFlag::IsMiirAsset,
        .path         = "knight_sheet.miir",
        .name         = "knight_atlas",
    }).has_value());

    // Regions 0..7: body frames; 8..10: slash FX; 11: shadow
    for (U32 i = 0u; i < 8u; ++i) {
        MELOSYNE_EXPECT(mmir_builder.addRegion(Mmir::SpriteRegionInput{
            .atlas_index      = 0u,
            .id               = i,
            .source_rect      = Motion::RectU32{i * 32u, 0u, 32u, 32u},
            .untrimmed_width  = 32u,
            .untrimmed_height = 32u,
            .name             = "body_" + std::to_string(i),
        }).has_value());
    }
    for (U32 k = 0u; k < 3u; ++k) {
        MELOSYNE_EXPECT(mmir_builder.addRegion(Mmir::SpriteRegionInput{
            .atlas_index      = 0u,
            .id               = 8u + k,
            .source_rect      = Motion::RectU32{k * 32u, 32u, 32u, 32u},
            .untrimmed_width  = 32u,
            .untrimmed_height = 32u,
            .name             = "slash_fx_" + std::to_string(k),
        }).has_value());
    }
    MELOSYNE_EXPECT(mmir_builder.addRegion(Mmir::SpriteRegionInput{
        .atlas_index      = 0u,
        .id               = 11u,
        .source_rect      = Motion::RectU32{96u, 32u, 32u, 32u},
        .untrimmed_width  = 32u,
        .untrimmed_height = 32u,
        .name             = "shadow",
    }).has_value());

    // Layers: shadow (z=-1), body (z=0), slash_fx (z=1, Additive)
    MELOSYNE_EXPECT(mmir_builder.addLayer(Mmir::LayerInput{.id = 1u, .z_order = -1, .opacity = 160u, .name = "shadow"}).has_value());
    MELOSYNE_EXPECT(mmir_builder.addLayer(Mmir::LayerInput{.id = 2u, .z_order = 0, .name = "body"}).has_value());
    MELOSYNE_EXPECT(mmir_builder.addLayer(Mmir::LayerInput{
        .id         = 3u,
        .z_order    = 1,
        .blend_mode = Motion::BlendMode2D::Additive,
        .name       = "slash_fx",
    }).has_value());

    // 8 frames: idle [0,2) @220ms, run [2,5) @90ms, slash [5,8) @60/70/130ms
    const std::array<U32, 8> frame_durs = {220u, 220u, 90u, 90u, 90u, 60u, 70u, 130u};
    for (U32 f = 0u; f < 8u; ++f) {
        Mmir::FrameInput fin{};
        fin.duration_ticks = frame_durs[f];
        if (f >= 2u && f < 5u) {
            fin.root_delta_x = 3.0f;
        } else if (f == 6u) {
            fin.root_delta_x = 5.0f;
        }
        fin.cels.push_back(Mmir::CelInput{.layer_index = 0u, .region_index = 11u});
        fin.cels.push_back(Mmir::CelInput{.layer_index = 1u, .region_index = f});
        if (f >= 5u) {
            fin.cels.push_back(Mmir::CelInput{
                .layer_index  = 2u,
                .region_index = 8u + (f - 5u),
                .offset_x     = 4.0f,
            });
        }
        MELOSYNE_EXPECT(mmir_builder.addFrame(std::move(fin)).has_value());
    }

    MELOSYNE_EXPECT(mmir_builder.addClip(Mmir::ClipInput{
        .id = 1u, .start_frame = 0u, .frame_count = 2u, .loop_mode = Motion::LoopMode::Forward, .name = "idle"
    }).has_value());
    MELOSYNE_EXPECT(mmir_builder.addClip(Mmir::ClipInput{
        .id = 2u, .start_frame = 2u, .frame_count = 3u, .loop_mode = Motion::LoopMode::Forward, .flags = Mmir::ClipFlag::HasRootMotion, .name = "run"
    }).has_value());
    MELOSYNE_EXPECT(mmir_builder.addClip(Mmir::ClipInput{
        .id = 3u, .start_frame = 5u, .frame_count = 3u, .repeat_count = 1u, .loop_mode = Motion::LoopMode::Once, .flags = Mmir::ClipFlag::HasRootMotion, .name = "slash"
    }).has_value());

    MELOSYNE_EXPECT(mmir_builder.addCollisionBox(Mmir::BoxInput{
        .id = 1u, .start_frame = 0u, .frame_count = 8u,
        .shape = Motion::BoxShape2D::Rect, .category = Motion::BoxCategory2D::Hurtbox,
        .x = 16.0f, .y = 18.0f, .width = 12.0f, .height = 22.0f, .name = "knight_hurtbox"
    }).has_value());
    MELOSYNE_EXPECT(mmir_builder.addCollisionBox(Mmir::BoxInput{
        .id = 2u, .start_frame = 6u, .frame_count = 1u,
        .shape = Motion::BoxShape2D::Circle, .category = Motion::BoxCategory2D::Hitbox,
        .x = 24.0f, .y = 16.0f, .width = 10.0f, .height = 10.0f, .name = "slash_hitbox"
    }).has_value());

    MELOSYNE_EXPECT(mmir_builder.addEvent(Mmir::EventInput{
        .id = 1u, .start_frame = 2u, .frame_count = 1u, .name = "sfx.footstep"
    }).has_value());
    MELOSYNE_EXPECT(mmir_builder.addEvent(Mmir::EventInput{
        .id = 2u, .start_frame = 6u, .frame_count = 1u, .name = "sfx.sword_swing", .string_param = "sfx_impact_hit.msir"
    }).has_value());

    auto mmir_bytes = mmir_builder.build();
    MELOSYNE_EXPECT(mmir_bytes.has_value());
    if (!mmir_bytes.has_value()) {
        return 1;
    }

    const auto mmir_path = out_dir / "knight_anim.mmir";
    MELOSYNE_EXPECT(writeBinaryFile(mmir_path, *mmir_bytes));

    // 3. Reload BOTH knight_sheet.miir & knight_anim.mmir from disk and render an 8-frame contact sheet PPM
    const auto reloaded_miir = readBinaryFile(miir_path);
    const auto reloaded_mmir = readBinaryFile(mmir_path);
    auto tex_view  = Miir::MiirView::open(reloaded_miir);
    auto anim_view = Mmir::MmirView::open(reloaded_mmir);
    MELOSYNE_EXPECT(tex_view.has_value() && anim_view.has_value());
    if (!tex_view.has_value() || !anim_view.has_value()) {
        return 1;
    }

    auto tex_slice = tex_view->linearSliceView<U8>(0u, 0u, 0u);
    auto atls_v    = anim_view->atlases();
    auto layr_v    = anim_view->layers();
    auto frms_v    = anim_view->frames();
    MELOSYNE_EXPECT(tex_slice.has_value() && atls_v.has_value() && layr_v.has_value() && frms_v.has_value());
    if (!tex_slice.has_value() || !atls_v.has_value() || !layr_v.has_value() || !frms_v.has_value()) {
        return 1;
    }

    constexpr U32 kStripW = 8u * 32u;
    constexpr U32 kStripH = 32u;
    std::vector<U8> strip_rgb(static_cast<USize>(kStripW) * kStripH * 3u, 28u);

    for (U32 f = 0u; f < 8u; ++f) {
        auto cels = frms_v->frameCels(f);
        MELOSYNE_EXPECT(cels.has_value());
        if (!cels.has_value()) {
            return 1;
        }
        for (const auto& cel : *cels) {
            auto reg   = atls_v->region(cel.region_index);
            auto layer = layr_v->layer(cel.layer_index);
            MELOSYNE_EXPECT(reg.has_value() && layer.has_value());
            if (!reg.has_value() || !layer.has_value()) {
                return 1;
            }
            const bool additive = (layer->blend_mode == Motion::BlendMode2D::Additive);
            for (U32 sy = 0u; sy < reg->source_rect.height; ++sy) {
                for (U32 sx = 0u; sx < reg->source_rect.width; ++sx) {
                    const I32 dx = static_cast<I32>(sx) + static_cast<I32>(cel.offset_x);
                    const I32 dy = static_cast<I32>(sy) + static_cast<I32>(cel.offset_y);
                    if (dx < 0 || dx >= 32 || dy < 0 || dy >= 32) {
                        continue;
                    }
                    const U32 ax = reg->source_rect.x + sx;
                    const U32 ay = reg->source_rect.y + sy;
                    const F32 a  = (static_cast<F32>((*tex_slice)[ay, ax, 3u]) / 255.0f) *
                                   (static_cast<F32>(layer->opacity) / 255.0f);
                    const USize dst = (static_cast<USize>(dy) * kStripW + (f * 32u + static_cast<U32>(dx))) * 3u;
                    for (USize c = 0u; c < 3u; ++c) {
                        const F32 src_c = static_cast<F32>((*tex_slice)[ay, ax, c]);
                        const F32 dst_c = static_cast<F32>(strip_rgb[dst + c]);
                        const F32 out_c = additive
                            ? std::min(255.0f, dst_c + src_c * a)
                            : (src_c * a + dst_c * (1.0f - a));
                        strip_rgb[dst + c] = static_cast<U8>(std::clamp(out_c, 0.0f, 255.0f));
                    }
                }
            }
        }
    }

    MELOSYNE_EXPECT(writePpmRgb8(out_dir / "knight_contact_sheet.ppm", kStripW, kStripH, strip_rgb));

    std::cout << "[OK] knight_anim.mmir: " << mmir_bytes->size()
              << " B (8 frames, 3 clips, 3 layers, linked to knight_sheet.miir "
              << miir_bytes->size() << " B)\n";

    if (g_failures != 0) {
        std::fprintf(stderr, "Sprite animation roundtrip tests failed with %d failure(s).\n", g_failures);
        return 1;
    }
    std::printf("All MMIR + MIIR sprite animation roundtrip tests passed.\n");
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

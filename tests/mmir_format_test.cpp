#include "MelosyneFormat/Mmir/Mmir.hpp"

#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace Melosyne::Format;
using namespace Melosyne::Format::Mmir;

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

void testCompactUniformFlipbook() {
    MmirHeaderInput header_in{};
    header_in.importer_version           = 1u;
    header_in.source_codec               = SourceSpriteAnimCodec::SpriteSheetGrid;
    header_in.source_path                = "assets/sprites/coin_spin.png";
    header_in.anim.canvas_width          = 16u;
    header_in.anim.canvas_height         = 16u;
    header_in.anim.pixels_per_unit       = 16.0f;
    header_in.anim.tick_rate_num         = 60u;
    header_in.anim.tick_rate_den         = 1u;
    header_in.anim.section_alignment_log2 = kDefaultAlignmentLog2; // 64 B compact

    auto builder_res = MmirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    auto builder = std::move(*builder_res);

    auto atlas_idx = builder.addAtlas(AtlasSourceInput{
        .id           = 1u,
        .atlas_width  = 64u,
        .atlas_height = 16u,
        .flags        = AtlasRefFlag::IsMiirAsset,
        .path         = "textures/coin_spin.miir",
        .name         = "coin_sheet",
    });
    MELOSYNE_EXPECT(atlas_idx.has_value() && *atlas_idx == 0u);

    auto layer_idx = builder.addLayer(LayerInput{
        .id      = 1u,
        .z_order = 0,
        .name    = "coin",
    });
    MELOSYNE_EXPECT(layer_idx.has_value() && *layer_idx == 0u);

    // 4 uniform frames of 6 ticks each (10 fps at 60 Hz timebase)
    for (U32 i = 0u; i < 4u; ++i) {
        auto reg_idx = builder.addRegion(SpriteRegionInput{
            .atlas_index      = 0u,
            .id               = i,
            .source_rect      = RectU32{i * 16u, 0u, 16u, 16u},
            .untrimmed_width  = 16u,
            .untrimmed_height = 16u,
            .name             = "coin_" + std::to_string(i),
        });
        MELOSYNE_EXPECT(reg_idx.has_value());

        FrameInput frame{};
        frame.duration_ticks = 6u;
        frame.cels.push_back(CelInput{
            .layer_index  = 0u,
            .region_index = *reg_idx,
        });
        MELOSYNE_EXPECT(builder.addFrame(std::move(frame)).has_value());
    }

    // No explicit clip -> builder synthesizes default clip spanning [0, 4)
    auto built = builder.build();
    MELOSYNE_EXPECT(built.has_value());
    if (!built.has_value()) {
        return;
    }

    // Compact sprite animation fits easily inside a single 4 KB page!
    MELOSYNE_EXPECT(built->size() < 2048u);

    auto prefix = validateHeaderPrefix(std::span<const Byte>(built->data(), kHeaderSize));
    MELOSYNE_EXPECT(prefix.has_value());
    if (prefix.has_value()) {
        MELOSYNE_EXPECT(hasFlag(prefix->flags, HeaderFlag::UniformFrameDuration));
        MELOSYNE_EXPECT(!hasFlag(prefix->flags, HeaderFlag::HasMultiLayer));
        MELOSYNE_EXPECT(prefix->anim.default_frame_duration_ticks == 6u);
        MELOSYNE_EXPECT(prefix->anim.total_duration_ticks == 24u);
        MELOSYNE_EXPECT(prefix->anim.clip_count == 1u);
    }

    auto view_res = MmirView::open(*built);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res.has_value()) {
        return;
    }
    const auto& view = *view_res;
    auto frames_v    = view.frames();
    auto clips_v     = view.clips();
    MELOSYNE_EXPECT(frames_v.has_value() && clips_v.has_value());
    if (!frames_v.has_value() || !clips_v.has_value()) {
        return;
    }

    // O(1) uniform tick lookup
    MELOSYNE_EXPECT(frames_v->findFrameAtTick(0u) == 0u);
    MELOSYNE_EXPECT(frames_v->findFrameAtTick(5u) == 0u);
    MELOSYNE_EXPECT(frames_v->findFrameAtTick(6u) == 1u);
    MELOSYNE_EXPECT(frames_v->findFrameAtTick(17u) == 2u);
    MELOSYNE_EXPECT(frames_v->findFrameAtTick(18u) == 3u);
    MELOSYNE_EXPECT(frames_v->findFrameAtTick(999u) == 3u);

    auto def_clip = clips_v->clip(0u);
    MELOSYNE_EXPECT(def_clip.has_value());
    if (def_clip.has_value()) {
        MELOSYNE_EXPECT(clips_v->resolveString(def_clip->name) == "default");
        MELOSYNE_EXPECT(frames_v->sampleClipFrame(*def_clip, 24u) == 0u); // Forward loop wraps
        MELOSYNE_EXPECT(frames_v->sampleClipFrame(*def_clip, 30u) == 1u);
    }
}

void testMultiLayerVariableDurationClipsBoxesEventsStats() {
    MmirHeaderInput header_in{};
    header_in.importer_version     = 2u;
    header_in.analysis_version     = 1u;
    header_in.source_codec         = SourceSpriteAnimCodec::Aseprite;
    header_in.source_file_size     = 84210u;
    header_in.source_path          = "assets/characters/hero.aseprite";
    header_in.source_content_hash.fill(0x19u);
    header_in.cache_key.fill(0x74u);

    header_in.anim.canvas_width           = 64u;
    header_in.anim.canvas_height          = 64u;
    header_in.anim.pixels_per_unit        = 32.0f;
    header_in.anim.default_pivot_x        = 0.5f;
    header_in.anim.default_pivot_y        = 1.0f;
    header_in.anim.tick_rate_num          = 1000u; // 1 ms ticks (Aseprite native)
    header_in.anim.tick_rate_den          = 1u;
    header_in.anim.origin                 = CoordinateOrigin2D::TopLeftYDown;
    header_in.anim.section_alignment_log2 = kDefaultAlignmentLog2;

    auto builder_res = MmirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    auto builder = std::move(*builder_res);
    builder.enableAutoStats(true);

    Hash256 atlas_hash{};
    atlas_hash.fill(0xAAu);
    MELOSYNE_EXPECT(builder.addAtlas(AtlasSourceInput{
        .id           = 10u,
        .asset_hash   = atlas_hash,
        .atlas_width  = 256u,
        .atlas_height = 128u,
        .flags        = AtlasRefFlag::IsMiirAsset | AtlasRefFlag::PremultipliedAlpha,
        .path         = "textures/hero_atlas.miir",
        .name         = "hero_main",
    }).has_value());

    // Regions with trim offsets and packer rotation
    for (U32 i = 0u; i < 6u; ++i) {
        MELOSYNE_EXPECT(builder.addRegion(SpriteRegionInput{
            .atlas_index      = 0u,
            .id               = 100u + i,
            .source_rect      = RectU32{(i % 4u) * 48u, (i / 4u) * 48u, 40u, 44u},
            .trim_offset_x    = 12,
            .trim_offset_y    = 16,
            .untrimmed_width  = 64u,
            .untrimmed_height = 64u,
            .flags            = (i == 5u) ? FlipFlags::Rotate90Cw : FlipFlags::None,
            .name             = "hero_reg_" + std::to_string(i),
        }).has_value());
    }

    // Layer hierarchy: group(0) -> body(1, z=10), weapon_fx(2, z=20, Additive), shadow(3, z=-10)
    MELOSYNE_EXPECT(builder.addLayer(LayerInput{
        .id                 = 1u,
        .parent_layer_index = kNoParentLayer,
        .z_order            = 0,
        .flags              = LayerFlag::Visible | LayerFlag::IsGroup,
        .name               = "character_root",
    }).has_value());
    MELOSYNE_EXPECT(builder.addLayer(LayerInput{
        .id                 = 2u,
        .parent_layer_index = 0,
        .z_order            = 10,
        .flags              = LayerFlag::Visible,
        .name               = "body",
        .user_tag           = "character",
    }).has_value());
    MELOSYNE_EXPECT(builder.addLayer(LayerInput{
        .id                 = 3u,
        .parent_layer_index = 0,
        .z_order            = 20,
        .flags              = LayerFlag::Visible,
        .blend_mode         = BlendMode2D::Additive,
        .opacity            = 220u,
        .name               = "weapon_fx",
        .user_tag           = "vfx",
    }).has_value());
    MELOSYNE_EXPECT(builder.addLayer(LayerInput{
        .id                 = 4u,
        .parent_layer_index = kNoParentLayer,
        .z_order            = -10,
        .flags              = LayerFlag::Visible,
        .opacity            = 128u,
        .name               = "shadow",
    }).has_value());

    // 5 frames with variable hand-drawn durations: [120, 120, 60, 80, 140] ms
    const std::array<U32, 5> durations = {120u, 120u, 60u, 80u, 140u};
    for (U32 f = 0u; f < 5u; ++f) {
        FrameInput frame{};
        frame.duration_ticks = durations[f];
        if (f >= 2u) {
            frame.root_delta_x = 4.5f;
        }
        // Intentionally push cels out of z_order to verify builder sorts them!
        if (f == 3u) {
            frame.cels.push_back(CelInput{
                .layer_index  = 2u, // weapon_fx z=20
                .region_index = 5u,
                .tint         = ColorRgba8{255u, 220u, 120u, 255u},
                .offset_x     = 8.0f,
                .offset_y     = -2.0f,
                .scale_x      = 1.25f,
                .scale_y      = 1.25f,
            });
        }
        frame.cels.push_back(CelInput{
            .layer_index  = 1u, // body z=10
            .region_index = f,
            .offset_x     = 0.0f,
            .offset_y     = 0.0f,
        });
        frame.cels.push_back(CelInput{
            .layer_index  = 3u, // shadow z=-10
            .region_index = 0u,
            .offset_x     = 0.0f,
            .offset_y     = 4.0f,
        });
        MELOSYNE_EXPECT(builder.addFrame(std::move(frame)).has_value());
    }

    // Two clips: "idle" [0, 2) PingPong, "slash" [2, 5) Once
    MELOSYNE_EXPECT(builder.addClip(ClipInput{
        .id           = 1u,
        .start_frame  = 0u,
        .frame_count  = 2u,
        .repeat_count = 0u,
        .loop_mode    = LoopMode::PingPong,
        .flags        = ClipFlag::SeamlessLoop,
        .name         = "idle",
    }).has_value());
    MELOSYNE_EXPECT(builder.addClip(ClipInput{
        .id           = 2u,
        .start_frame  = 2u,
        .frame_count  = 3u,
        .repeat_count = 1u,
        .loop_mode    = LoopMode::Once,
        .flags        = ClipFlag::HasRootMotion,
        .name         = "slash",
    }).has_value());

    // Collision boxes: persistent hurtbox + active slash hitbox on frames [3, 4) + sword socket
    MELOSYNE_EXPECT(builder.addCollisionBox(BoxInput{
        .id          = 1u,
        .start_frame = 0u,
        .frame_count = 5u,
        .shape       = BoxShape2D::Rect,
        .category    = BoxCategory2D::Hurtbox,
        .flags       = BoxFlag::Active | BoxFlag::InheritFlipX,
        .x           = 32.0f,
        .y           = 36.0f,
        .width       = 20.0f,
        .height      = 40.0f,
        .tag_mask    = 0x01u,
        .name        = "body_hurtbox",
    }).has_value());
    MELOSYNE_EXPECT(builder.addCollisionBox(BoxInput{
        .id          = 2u,
        .start_frame = 3u,
        .frame_count = 1u,
        .shape       = BoxShape2D::OrientedRect,
        .category    = BoxCategory2D::Hitbox,
        .flags       = BoxFlag::Active | BoxFlag::InheritFlipX,
        .x           = 50.0f,
        .y           = 30.0f,
        .width       = 28.0f,
        .height      = 14.0f,
        .rotation_rad = 0.35f,
        .tag_mask    = 0x04u,
        .name        = "slash_arc",
        .user_data   = "heavy_cut",
    }).has_value());
    MELOSYNE_EXPECT(builder.addCollisionBox(BoxInput{
        .id          = 3u,
        .start_frame = 3u,
        .frame_count = 2u,
        .shape       = BoxShape2D::Point,
        .category    = BoxCategory2D::Socket,
        .x           = 56.0f,
        .y           = 28.0f,
        .name        = "spark_socket",
    }).has_value());

    // Events: instant slash sfx on frame 3, cancel state window on frames [3, 5)
    MELOSYNE_EXPECT(builder.addEvent(EventInput{
        .id           = 1u,
        .start_frame  = 3u,
        .frame_count  = 1u,
        .float_param  = 0.85f,
        .int_param    = 2,
        .name         = "sfx.slash",
        .string_param = "audio/sfx_slash.msir",
    }).has_value());
    MELOSYNE_EXPECT(builder.addEvent(EventInput{
        .id          = 2u,
        .start_frame = 3u,
        .frame_count = 2u,
        .flags       = EventFlag::IsStateSpan,
        .name        = "state.combo_cancel",
    }).has_value());

    // Metadata: 9-slice + deduplicated tags
    MetadataInput meta{};
    meta.slices.push_back(SliceInput{
        .id            = 1u,
        .flags         = SliceFlag::HasNineSlice | SliceFlag::HasPivot,
        .x             = 8u,
        .y             = 8u,
        .width         = 48u,
        .height        = 48u,
        .pivot_x       = 0.5f,
        .pivot_y       = 1.0f,
        .border_left   = 4u,
        .border_right  = 4u,
        .border_top    = 4u,
        .border_bottom = 4u,
        .name          = "hero_frame",
    });
    meta.tags.push_back(TagInput{"artist", "Melosyne"});
    meta.tags.push_back(TagInput{"studio", "Melosyne"});
    builder.setMetadata(std::move(meta));

    CustomSectionInput custom{};
    custom.id        = static_cast<SectionId>(makeFourCc('P', 'A', 'L', 'X'));
    custom.alignment = 16u;
    custom.payload   = {Byte{0x10}, Byte{0x20}, Byte{0x30}, Byte{0x40}};
    MELOSYNE_EXPECT(builder.addCustomSection(custom).has_value());

    auto built = builder.build();
    MELOSYNE_EXPECT(built.has_value());
    if (!built.has_value()) {
        return;
    }

    auto view_res = MmirView::open(*built);
    MELOSYNE_EXPECT(view_res.has_value());
    if (!view_res.has_value()) {
        return;
    }
    const auto& view = *view_res;
    MELOSYNE_EXPECT(view.sourcePath() == "assets/characters/hero.aseprite");
    MELOSYNE_EXPECT(!hasFlag(view.header().flags, HeaderFlag::UniformFrameDuration));
    MELOSYNE_EXPECT(hasFlag(view.header().flags, HeaderFlag::HasMultiLayer));
    MELOSYNE_EXPECT(hasFlag(view.header().flags, HeaderFlag::HasCollisionBoxes));
    MELOSYNE_EXPECT(hasFlag(view.header().flags, HeaderFlag::HasEvents));
    MELOSYNE_EXPECT(hasFlag(view.header().flags, HeaderFlag::HasRootMotion));
    MELOSYNE_EXPECT(hasFlag(view.header().flags, HeaderFlag::HasSlices));
    MELOSYNE_EXPECT(view.anim().total_duration_ticks == 520u);

    // Check variable-duration binary search: ticks [0..120), [120..240), [240..300), [300..380), [380..520)
    auto frames_v = view.frames();
    MELOSYNE_EXPECT(frames_v.has_value());
    if (frames_v.has_value()) {
        MELOSYNE_EXPECT(frames_v->findFrameAtTick(0u) == 0u);
        MELOSYNE_EXPECT(frames_v->findFrameAtTick(119u) == 0u);
        MELOSYNE_EXPECT(frames_v->findFrameAtTick(120u) == 1u);
        MELOSYNE_EXPECT(frames_v->findFrameAtTick(240u) == 2u);
        MELOSYNE_EXPECT(frames_v->findFrameAtTick(299u) == 2u);
        MELOSYNE_EXPECT(frames_v->findFrameAtTick(300u) == 3u);
        MELOSYNE_EXPECT(frames_v->findFrameAtTick(380u) == 4u);

        // Verify cels in frame 3 are draw-order sorted: shadow(layer 3, z=-10) -> body(1, z=10) -> weapon_fx(2, z=20)
        auto cels3 = frames_v->frameCels(3u);
        MELOSYNE_EXPECT(cels3.has_value() && cels3->size() == 3u);
        if (cels3.has_value() && cels3->size() == 3u) {
            MELOSYNE_EXPECT((*cels3)[0].layer_index == 3u);
            MELOSYNE_EXPECT((*cels3)[1].layer_index == 1u);
            MELOSYNE_EXPECT((*cels3)[2].layer_index == 2u);
            MELOSYNE_EXPECT((*cels3)[2].scale_x == 1.25f);
        }
    }

    // Verify Clip lookup by name and LoopMode evaluation
    auto clips_v = view.clips();
    MELOSYNE_EXPECT(clips_v.has_value());
    if (clips_v.has_value() && frames_v.has_value()) {
        const auto idle_idx  = clips_v->findClipIndexByName("idle");
        const auto slash_idx = clips_v->findClipIndexByName("slash");
        MELOSYNE_EXPECT(idle_idx.has_value() && *idle_idx == 0u);
        MELOSYNE_EXPECT(slash_idx.has_value() && *slash_idx == 1u);

        if (idle_idx.has_value()) {
            auto idle = clips_v->clip(*idle_idx);
            MELOSYNE_EXPECT(idle.has_value() && idle->duration_ticks == 240u);
            if (idle.has_value()) {
                // PingPong: [0..240) forward -> frame 0 then 1; [240..480) reverse -> frame 1 then 0
                MELOSYNE_EXPECT(frames_v->sampleClipFrame(*idle, 10u) == 0u);
                MELOSYNE_EXPECT(frames_v->sampleClipFrame(*idle, 150u) == 1u);
                MELOSYNE_EXPECT(frames_v->sampleClipFrame(*idle, 250u) == 1u);
                MELOSYNE_EXPECT(frames_v->sampleClipFrame(*idle, 400u) == 0u);
            }
        }
        if (slash_idx.has_value()) {
            auto slash = clips_v->clip(*slash_idx);
            MELOSYNE_EXPECT(slash.has_value() && slash->start_tick == 240u && slash->duration_ticks == 280u);
            if (slash.has_value()) {
                // Once: clamps to last frame (frame 4)
                MELOSYNE_EXPECT(frames_v->sampleClipFrame(*slash, 0u) == 2u);
                MELOSYNE_EXPECT(frames_v->sampleClipFrame(*slash, 70u) == 3u);
                MELOSYNE_EXPECT(frames_v->sampleClipFrame(*slash, 5000u) == 4u);
            }
        }
    }

    // Verify active boxes & events per frame
    auto bbox_v = view.collisionBoxes();
    MELOSYNE_EXPECT(bbox_v.has_value() && bbox_v->has_value());
    if (bbox_v.has_value() && bbox_v->has_value()) {
        MELOSYNE_EXPECT((*bbox_v)->activeBoxesAtFrame(0u).size() == 1u);
        MELOSYNE_EXPECT((*bbox_v)->activeBoxesAtFrame(3u).size() == 3u);
        MELOSYNE_EXPECT((*bbox_v)->activeBoxesAtFrame(4u).size() == 2u);
    }

    auto evnt_v = view.events();
    MELOSYNE_EXPECT(evnt_v.has_value() && evnt_v->has_value());
    if (evnt_v.has_value() && evnt_v->has_value()) {
        MELOSYNE_EXPECT((*evnt_v)->activeEventsAtFrame(2u).empty());
        MELOSYNE_EXPECT((*evnt_v)->activeEventsAtFrame(3u).size() == 2u);
        MELOSYNE_EXPECT((*evnt_v)->activeEventsAtFrame(4u).size() == 1u);
    }

    // Verify AutoStats
    auto stat_v = view.motionStats();
    MELOSYNE_EXPECT(stat_v.has_value() && stat_v->has_value());
    if (stat_v.has_value() && stat_v->has_value()) {
        const auto& s = (*stat_v)->summary();
        MELOSYNE_EXPECT(hasFlag(s.flags, MotionStatsFlag::UsesNonNormalBlend));
        MELOSYNE_EXPECT(hasFlag(s.flags, MotionStatsFlag::UsesRotationOrScale));
        MELOSYNE_EXPECT(hasFlag(s.flags, MotionStatsFlag::HasRootMotion));
        MELOSYNE_EXPECT(s.min_frame_duration_ticks == 60u);
        MELOSYNE_EXPECT(s.max_frame_duration_ticks == 140u);
        MELOSYNE_EXPECT(s.max_cels_per_frame == 3u);
        MELOSYNE_EXPECT(s.total_root_delta_x == 13.5f);
        auto cs1 = (*stat_v)->clipStats(1u);
        MELOSYNE_EXPECT(cs1.has_value() && cs1->max_cels_per_frame == 3u && cs1->root_delta_x == 13.5f);
    }

    // Verify metadata string pool deduplication & custom section
    auto meta_v = view.metadata();
    MELOSYNE_EXPECT(meta_v.has_value() && meta_v->has_value());
    if (meta_v.has_value() && meta_v->has_value()) {
        auto t0 = (*meta_v)->tag(0u);
        auto t1 = (*meta_v)->tag(1u);
        MELOSYNE_EXPECT(t0.has_value() && t1.has_value() && t0->value.offset == t1->value.offset);
    }
    auto custom_bytes = view.sectionBytes(custom.id);
    MELOSYNE_EXPECT(custom_bytes.has_value() && custom_bytes->size() == 4u && (*custom_bytes)[0] == Byte{0x10});
}

void testCorruptionRejection() {
    MmirHeaderInput header_in{};
    header_in.anim.canvas_width  = 32u;
    header_in.anim.canvas_height = 32u;
    auto builder_res = MmirBuilder::create(header_in);
    MELOSYNE_EXPECT(builder_res.has_value());
    if (!builder_res.has_value()) {
        return;
    }
    auto builder = std::move(*builder_res);
    MELOSYNE_EXPECT(builder.addAtlas(AtlasSourceInput{.atlas_width = 32u, .atlas_height = 32u}).has_value());
    MELOSYNE_EXPECT(builder.addRegion(SpriteRegionInput{.atlas_index = 0u, .source_rect = RectU32{0u, 0u, 32u, 32u}}).has_value());
    MELOSYNE_EXPECT(builder.addLayer(LayerInput{.name = "base"}).has_value());
    FrameInput f{};
    f.duration_ticks = 100u;
    f.cels.push_back(CelInput{.layer_index = 0u, .region_index = 0u});
    MELOSYNE_EXPECT(builder.addFrame(std::move(f)).has_value());

    auto valid = builder.build();
    MELOSYNE_EXPECT(valid.has_value());
    if (!valid.has_value()) {
        return;
    }

    // 1. Corrupt magic
    {
        auto bad = *valid;
        bad[0]   = Byte{'Z'};
        auto res = validateContainer(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::InvalidMagic);
    }

    // 2. Clear Complete flag with updated header CRC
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
        bad[0x22] ^= Byte{0x04};
        auto res = validateContainer(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 4. Corrupt section payload byte
    {
        auto bad = *valid;
        bad.back() ^= Byte{0xAA};
        auto res = validateContainer(bad);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::ChecksumMismatch);
    }

    // 5. Truncated container
    {
        std::vector<Byte> truncated(valid->begin(), valid->end() - 12);
        auto res = validateContainer(truncated);
        MELOSYNE_EXPECT(!res.has_value() && res.error().code == FormatErrorCode::InvalidHeader);
    }

    // 6. Strict reject unknown custom section
    {
        CustomSectionInput custom{};
        custom.id      = static_cast<SectionId>(makeFourCc('C', 'U', 'S', 'T'));
        custom.payload = {Byte{1}, Byte{2}, Byte{3}};
        MELOSYNE_EXPECT(builder.addCustomSection(custom).has_value());
        auto with_custom = builder.build();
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
        testCompactUniformFlipbook();
        testMultiLayerVariableDurationClipsBoxesEventsStats();
        testCorruptionRejection();

        if (g_failures != 0) {
            std::fprintf(stderr, "MMIR format tests failed with %d failure(s).\n", g_failures);
            return 1;
        }
        std::printf("All MMIR sprite animation format tests passed.\n");
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Unhandled exception: %s\n", ex.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "Unhandled unknown exception.\n");
        return 1;
    }
}

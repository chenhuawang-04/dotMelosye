#pragma once

#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Mmir/Format.hpp"

#include <optional>
#include <string>
#include <vector>

namespace Melosyne::Format::Mmir {

struct AtlasSourceInput {
    U32          id{0u};
    Hash256      asset_hash{};
    U32          atlas_width{0u};
    U32          atlas_height{0u};
    AtlasRefFlag flags{AtlasRefFlag::IsMiirAsset};
    std::string  path{};
    std::string  name{};
};

struct SpriteRegionInput {
    U32         atlas_index{0u};
    U32         id{0u};
    RectU32     source_rect{};
    I32         trim_offset_x{0};
    I32         trim_offset_y{0};
    U32         untrimmed_width{0u};
    U32         untrimmed_height{0u};
    FlipFlags   flags{FlipFlags::None};
    std::string name{};
};

struct LayerInput {
    U32         id{0u};
    I32         parent_layer_index{kNoParentLayer};
    I32         z_order{0};
    LayerFlag   flags{LayerFlag::Visible};
    BlendMode2D blend_mode{BlendMode2D::Normal};
    U8          opacity{255u};
    std::string name{};
    std::string user_tag{};
};

struct CelInput {
    U16         layer_index{0u};
    I16         z_offset{0};
    FlipFlags   flip_flags{FlipFlags::None};
    BlendMode2D blend_mode_override{BlendMode2D::Normal};
    U8          opacity{255u};
    CelFlag     flags{CelFlag::Visible};
    U32         region_index{0u};
    ColorRgba8  tint{};
    F32         offset_x{0.0f};
    F32         offset_y{0.0f};
    F32         scale_x{1.0f};
    F32         scale_y{1.0f};
    F32         rotation_rad{0.0f};
    F32         pivot_x{0.5f};
    F32         pivot_y{0.5f};
};

struct FrameInput {
    U32                   duration_ticks{100u};
    FrameFlag             flags{FrameFlag::None};
    F32                   root_delta_x{0.0f};
    F32                   root_delta_y{0.0f};
    U32                   linked_source_frame{kNoLinkedFrame};
    std::vector<CelInput> cels{};
};

struct ClipInput {
    U32         id{0u};
    U32         start_frame{0u};
    U32         frame_count{0u};
    U32         repeat_count{0u};
    LoopMode    loop_mode{LoopMode::Forward};
    ClipFlag    flags{ClipFlag::None};
    F32         playback_speed{1.0f};
    std::string name{};
};

struct BoxInput {
    U32           id{0u};
    U32           start_frame{0u};
    U32           frame_count{1u};
    BoxShape2D    shape{BoxShape2D::Rect};
    BoxCategory2D category{BoxCategory2D::Generic};
    BoxFlag       flags{BoxFlag::Active};
    F32           x{0.0f};
    F32           y{0.0f};
    F32           width{0.0f};
    F32           height{0.0f};
    F32           rotation_rad{0.0f};
    U32           tag_mask{0u};
    std::string   name{};
    std::string   user_data{};
};

struct EventInput {
    U32         id{0u};
    U32         start_frame{0u};
    U32         frame_count{1u};
    EventFlag   flags{EventFlag::None};
    F32         float_param{0.0f};
    I32         int_param{0};
    std::string name{};
    std::string string_param{};
};

struct SliceInput {
    U32         id{0u};
    SliceFlag   flags{SliceFlag::None};
    U32         x{0u};
    U32         y{0u};
    U32         width{0u};
    U32         height{0u};
    F32         pivot_x{0.5f};
    F32         pivot_y{0.5f};
    U32         border_left{0u};
    U32         border_right{0u};
    U32         border_top{0u};
    U32         border_bottom{0u};
    std::string name{};
};

struct TagInput {
    std::string key{};
    std::string value{};
};

struct MetadataInput {
    MetadataFlag            flags{MetadataFlag::None};
    std::vector<SliceInput> slices{};
    std::vector<TagInput>   tags{};
};

struct MotionStatsInput {
    MotionStatsHeader           summary{};
    std::vector<ClipStatsEntry> clip_stats{};
};

struct CustomSectionInput {
    SectionId         id{SectionId::Unknown};
    U32               alignment{64u};
    std::vector<Byte> payload{};
};

struct MmirHeaderInput {
    U32                   importer_version{0u};
    U32                   analysis_version{0u};
    SourceSpriteAnimCodec source_codec{SourceSpriteAnimCodec::Unknown};
    U64                   source_file_size{0u};
    Hash256               source_content_hash{};
    Hash256               cache_key{};
    std::string           source_path{};
    SpriteAnimDesc        anim{};
};

class MmirBuilder {
public:
    [[nodiscard]] static Result<MmirBuilder> create(MmirHeaderInput header_input_);

    [[nodiscard]] Result<U32> addAtlas(AtlasSourceInput atlas_);
    [[nodiscard]] Result<U32> addRegion(SpriteRegionInput region_);
    [[nodiscard]] Result<U32> addLayer(LayerInput layer_);
    [[nodiscard]] Result<U32> addFrame(FrameInput frame_);
    [[nodiscard]] Result<U32> addClip(ClipInput clip_);

    [[nodiscard]] Result<void> addCollisionBox(BoxInput box_);
    [[nodiscard]] Result<void> addEvent(EventInput event_);

    // Optional explicit stats; if not set, caller may call computeAutoStats()
    // or omit the STAT section entirely.
    void setMotionStats(MotionStatsInput stats_);
    void enableAutoStats(bool enable_ = true) noexcept;
    void setMetadata(MetadataInput metadata_);
    [[nodiscard]] Result<void> addCustomSection(CustomSectionInput section_);

    [[nodiscard]] Result<std::vector<Byte>> build() const;

private:
    MmirHeaderInput                 header_input{};
    std::vector<AtlasSourceInput>   atlases{};
    std::vector<SpriteRegionInput>  regions{};
    std::vector<LayerInput>         layers{};
    std::vector<FrameInput>         frames{};
    std::vector<ClipInput>          clips{};
    std::vector<BoxInput>           boxes{};
    std::vector<EventInput>         events{};
    std::optional<MotionStatsInput> explicit_stats{};
    bool                            auto_stats{false};
    std::optional<MetadataInput>    metadata{};
    std::vector<CustomSectionInput> custom_sections{};
};

} // namespace Melosyne::Format::Mmir

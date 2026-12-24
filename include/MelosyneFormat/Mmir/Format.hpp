#pragma once

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/MotionTypes.hpp"
#include "MelosyneFormat/Core/Types.hpp"

#include <array>
#include <cstddef>
#include <cstring>
#include <type_traits>

namespace Melosyne::Format::Mmir {

using Motion::Aabb2;
using Motion::BlendMode2D;
using Motion::BoxCategory2D;
using Motion::BoxShape2D;
using Motion::ColorRgba8;
using Motion::CoordinateOrigin2D;
using Motion::FlipFlags;
using Motion::LoopMode;
using Motion::RectU32;
using Motion::SourceSpriteAnimCodec;
using Motion::StringRef;
using Motion::TagEntry;
using Motion::Vec2;

inline constexpr std::array<char, 8> kMagic = {'M', 'E', 'L', 'M', 'I', 'R', '\0', '\0'};
inline constexpr U16                 kFormatMajor           = 1u;
inline constexpr U16                 kFormatMinor           = 0u;
inline constexpr U32                 kHeaderSize            = 256u;
inline constexpr U32                 kTableAlignment        = 8u;
inline constexpr U8                  kMinAlignmentLog2      = 4u;  // 16 B
inline constexpr U8                  kDefaultAlignmentLog2  = 6u;  // 64 B compact
inline constexpr U8                  kMaxAlignmentLog2      = 12u; // 4096 B page aligned
inline constexpr U64                 kSourcePathOffset      = 0x0100u;
inline constexpr U32                 kNoLinkedFrame         = 0xFFFFFFFFu;
inline constexpr I32                 kNoParentLayer         = -1;

inline constexpr U32 kAtlasSectionVersion    = 1u;
inline constexpr U32 kClipSectionVersion     = 1u;
inline constexpr U32 kLayerSectionVersion    = 1u;
inline constexpr U32 kFrameSectionVersion    = 1u;
inline constexpr U32 kBoxSectionVersion      = 1u;
inline constexpr U32 kEventSectionVersion    = 1u;
inline constexpr U32 kStatsSectionVersion    = 1u;
inline constexpr U32 kMetadataSectionVersion = 1u;

enum class SectionId : FourCc {
    Unknown        = 0u,
    AtlasRefs      = makeFourCc('A', 'T', 'L', 'S'),
    Clips          = makeFourCc('C', 'L', 'I', 'P'),
    Layers         = makeFourCc('L', 'A', 'Y', 'R'),
    Frames         = makeFourCc('F', 'R', 'M', 'S'),
    CollisionBoxes = makeFourCc('B', 'B', 'O', 'X'),
    Events         = makeFourCc('E', 'V', 'N', 'T'),
    MotionStats    = makeFourCc('S', 'T', 'A', 'T'),
    Metadata       = makeFourCc('M', 'E', 'T', 'A'),
};

enum class HeaderFlag : U32 {
    None                 = 0u,
    Complete             = 1u << 0u,
    UniformFrameDuration = 1u << 1u,
    HasMultiLayer        = 1u << 2u,
    HasCollisionBoxes    = 1u << 3u,
    HasEvents            = 1u << 4u,
    HasRootMotion        = 1u << 5u,
    HasSlices            = 1u << 6u,
};

enum class SectionFlag : U32 {
    None = 0u,
};

enum class AtlasRefFlag : U32 {
    None               = 0u,
    IsMiirAsset        = 1u << 0u,
    IsExternalPath     = 1u << 1u,
    PremultipliedAlpha = 1u << 2u,
};

enum class ClipFlag : U8 {
    None          = 0u,
    HasRootMotion = 1u << 0u,
    SeamlessLoop  = 1u << 1u,
};

enum class LayerFlag : U32 {
    None       = 0u,
    Visible    = 1u << 0u,
    IsGroup    = 1u << 1u,
    Locked     = 1u << 2u,
    UseTint    = 1u << 3u,
    IgnoreTrim = 1u << 4u,
};

enum class FrameFlag : U16 {
    None          = 0u,
    KeyFrame      = 1u << 0u,
    HasRootMotion = 1u << 1u,
};

enum class CelFlag : U8 {
    None              = 0u,
    Visible           = 1u << 0u,
    OverrideBlendMode = 1u << 1u,
    OverridePivot     = 1u << 2u,
    LinkedCel         = 1u << 3u,
};

enum class BoxFlag : U16 {
    None         = 0u,
    Active       = 1u << 0u,
    InheritFlipX = 1u << 1u,
    InheritFlipY = 1u << 2u,
};

enum class EventFlag : U32 {
    None        = 0u,
    IsStateSpan = 1u << 0u,
};

enum class MotionStatsFlag : U32 {
    None                = 0u,
    HasGlobalBounds     = 1u << 0u,
    HasClipBounds       = 1u << 1u,
    UsesNonNormalBlend  = 1u << 2u,
    UsesRotationOrScale = 1u << 3u,
    HasMultiAtlas       = 1u << 4u,
    HasRootMotion       = 1u << 5u,
};

enum class MetadataFlag : U32 {
    None = 0u,
};

enum class SliceFlag : U32 {
    None         = 0u,
    HasNineSlice = 1u << 0u,
    HasPivot     = 1u << 1u,
};

struct SpriteAnimDesc {
    U32                canvas_width{0u};
    U32                canvas_height{0u};
    F32                pixels_per_unit{16.0f};
    F32                default_pivot_x{0.5f};
    F32                default_pivot_y{0.5f};
    U32                tick_rate_num{1000u};
    U32                tick_rate_den{1u};
    U32                frame_count{0u};
    U64                total_duration_ticks{0u};
    U16                layer_count{0u};
    U16                clip_count{0u};
    U32                atlas_count{0u};
    U32                cel_count{0u};
    CoordinateOrigin2D origin{CoordinateOrigin2D::TopLeftYDown};
    U8                 section_alignment_log2{kDefaultAlignmentLog2};
    U16                reserved0{0u};
    U32                default_frame_duration_ticks{0u};
    U32                reserved1{0u};
};
static_assert(sizeof(SpriteAnimDesc) == 64u && std::is_trivially_copyable_v<SpriteAnimDesc>);
static_assert(offsetof(SpriteAnimDesc, tick_rate_num) == 0x14u);
static_assert(offsetof(SpriteAnimDesc, total_duration_ticks) == 0x20u);
static_assert(offsetof(SpriteAnimDesc, cel_count) == 0x30u);
static_assert(offsetof(SpriteAnimDesc, default_frame_duration_ticks) == 0x38u);

struct FileHeader {
    std::array<char, 8>   magic{kMagic};
    U16                   format_major{kFormatMajor};
    U16                   format_minor{kFormatMinor};
    U32                   header_size{kHeaderSize};
    HeaderFlag            flags{HeaderFlag::None};
    U32                   importer_version{0u};
    U32                   analysis_version{0u};
    SourceSpriteAnimCodec source_codec{SourceSpriteAnimCodec::Unknown};
    U16                   reserved_pad0{0u};
    U64                   file_size{0u};
    U64                   section_table_offset{0u};
    U32                   section_count{0u};
    U32                   reserved_pad1{0u};
    U64                   source_file_size{0u};
    Hash256               source_content_hash{};
    Hash256               cache_key{};
    U64                   source_path_offset{kSourcePathOffset};
    U32                   source_path_size{0u};
    U32                   header_crc32c{0u};
    SpriteAnimDesc        anim{};
    std::array<U8, 48>    reserved{};
};
static_assert(sizeof(FileHeader) == 256u && std::is_trivially_copyable_v<FileHeader>);
static_assert(offsetof(FileHeader, file_size) == 0x20u);
static_assert(offsetof(FileHeader, source_file_size) == 0x38u);
static_assert(offsetof(FileHeader, source_content_hash) == 0x40u);
static_assert(offsetof(FileHeader, cache_key) == 0x60u);
static_assert(offsetof(FileHeader, source_path_offset) == 0x80u);
static_assert(offsetof(FileHeader, header_crc32c) == 0x8Cu);
static_assert(offsetof(FileHeader, anim) == 0x90u);
static_assert(offsetof(FileHeader, reserved) == 0xD0u);

struct SectionEntry {
    SectionId   id{SectionId::Unknown};
    SectionFlag flags{SectionFlag::None};
    U64         offset{0u};
    U64         size{0u};
    U32         crc32c{0u};
    U32         alignment{64u};
    U64         reserved{0u};
};
static_assert(sizeof(SectionEntry) == 40u && std::is_trivially_copyable_v<SectionEntry>);

struct AtlasSectionHeader {
    U32 version{kAtlasSectionVersion};
    U32 atlas_count{0u};
    U32 region_count{0u};
    U32 atlases_offset{0u};
    U32 regions_offset{0u};
    U32 string_pool_offset{0u};
    U32 string_pool_size{0u};
    U32 reserved{0u};
};
static_assert(sizeof(AtlasSectionHeader) == 32u && std::is_trivially_copyable_v<AtlasSectionHeader>);

struct AtlasSourceEntry {
    Hash256      asset_hash{};
    U32          atlas_width{0u};
    U32          atlas_height{0u};
    U32          id{0u};
    AtlasRefFlag flags{AtlasRefFlag::None};
    StringRef    path{};
    StringRef    name{};
};
static_assert(sizeof(AtlasSourceEntry) == 64u && std::is_trivially_copyable_v<AtlasSourceEntry>);

struct SpriteRegionEntry {
    U32       atlas_index{0u};
    U32       id{0u};
    RectU32   source_rect{};
    I32       trim_offset_x{0};
    I32       trim_offset_y{0};
    U32       untrimmed_width{0u};
    U32       untrimmed_height{0u};
    StringRef name{};
    FlipFlags flags{FlipFlags::None};
    U8        reserved0{0u};
    U16       reserved1{0u};
    U32       reserved2{0u};
};
static_assert(sizeof(SpriteRegionEntry) == 56u && std::is_trivially_copyable_v<SpriteRegionEntry>);

struct ClipSectionHeader {
    U32                version{kClipSectionVersion};
    U32                clip_count{0u};
    U32                clips_offset{0u};
    U32                string_pool_offset{0u};
    U32                string_pool_size{0u};
    std::array<U32, 3> reserved{};
};
static_assert(sizeof(ClipSectionHeader) == 32u && std::is_trivially_copyable_v<ClipSectionHeader>);

struct ClipEntry {
    U32       id{0u};
    U32       start_frame{0u};
    U32       frame_count{0u};
    U32       repeat_count{0u};
    U64       start_tick{0u};
    U64       duration_ticks{0u};
    LoopMode  loop_mode{LoopMode::Forward};
    ClipFlag  flags{ClipFlag::None};
    U16       reserved{0u};
    F32       playback_speed{1.0f};
    StringRef name{};
};
static_assert(sizeof(ClipEntry) == 48u && std::is_trivially_copyable_v<ClipEntry>);

struct LayerSectionHeader {
    U32                version{kLayerSectionVersion};
    U32                layer_count{0u};
    U32                layers_offset{0u};
    U32                string_pool_offset{0u};
    U32                string_pool_size{0u};
    std::array<U32, 3> reserved{};
};
static_assert(sizeof(LayerSectionHeader) == 32u && std::is_trivially_copyable_v<LayerSectionHeader>);

struct LayerEntry {
    U32         id{0u};
    I32         parent_layer_index{kNoParentLayer};
    I32         z_order{0};
    LayerFlag   flags{LayerFlag::Visible};
    BlendMode2D blend_mode{BlendMode2D::Normal};
    U8          opacity{255u};
    U16         reserved0{0u};
    U32         reserved1{0u};
    StringRef   name{};
    StringRef   user_tag{};
};
static_assert(sizeof(LayerEntry) == 40u && std::is_trivially_copyable_v<LayerEntry>);

struct FrameSectionHeader {
    U32                version{kFrameSectionVersion};
    U32                frame_count{0u};
    U32                cel_count{0u};
    U32                frames_offset{0u};
    U32                cels_offset{0u};
    std::array<U32, 3> reserved{};
};
static_assert(sizeof(FrameSectionHeader) == 32u && std::is_trivially_copyable_v<FrameSectionHeader>);

struct FrameEntry {
    U64       start_tick{0u};
    U32       duration_ticks{0u};
    U32       first_cel_index{0u};
    U16       cel_count{0u};
    FrameFlag flags{FrameFlag::None};
    F32       root_delta_x{0.0f};
    F32       root_delta_y{0.0f};
    U32       linked_source_frame{kNoLinkedFrame};
};
static_assert(sizeof(FrameEntry) == 32u && std::is_trivially_copyable_v<FrameEntry>);

struct CelEntry {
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
    U32         reserved{0u};
};
static_assert(sizeof(CelEntry) == 48u && std::is_trivially_copyable_v<CelEntry>);

struct BoxSectionHeader {
    U32                version{kBoxSectionVersion};
    U32                box_count{0u};
    U32                boxes_offset{0u};
    U32                string_pool_offset{0u};
    U32                string_pool_size{0u};
    std::array<U32, 3> reserved{};
};
static_assert(sizeof(BoxSectionHeader) == 32u && std::is_trivially_copyable_v<BoxSectionHeader>);

struct BoxEntry {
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
    StringRef     name{};
    StringRef     user_data{};
};
static_assert(sizeof(BoxEntry) == 56u && std::is_trivially_copyable_v<BoxEntry>);

struct EventSectionHeader {
    U32                version{kEventSectionVersion};
    U32                event_count{0u};
    U32                events_offset{0u};
    U32                string_pool_offset{0u};
    U32                string_pool_size{0u};
    std::array<U32, 3> reserved{};
};
static_assert(sizeof(EventSectionHeader) == 32u && std::is_trivially_copyable_v<EventSectionHeader>);

struct EventEntry {
    U32       id{0u};
    U32       start_frame{0u};
    U32       frame_count{1u};
    EventFlag flags{EventFlag::None};
    F32       float_param{0.0f};
    I32       int_param{0};
    StringRef name{};
    StringRef string_param{};
    U64       reserved{0u};
};
static_assert(sizeof(EventEntry) == 48u && std::is_trivially_copyable_v<EventEntry>);

struct MotionStatsHeader {
    U32             version{kStatsSectionVersion};
    MotionStatsFlag flags{MotionStatsFlag::None};
    U32             clip_stats_count{0u};
    U32             clip_stats_offset{0u};
    Aabb2           global_bounds{};
    U32             min_frame_duration_ticks{0u};
    U32             max_frame_duration_ticks{0u};
    U32             max_cels_per_frame{0u};
    U32             unique_region_count{0u};
    F32             total_root_delta_x{0.0f};
    F32             total_root_delta_y{0.0f};
    U64             reserved{0u};
};
static_assert(sizeof(MotionStatsHeader) == 64u && std::is_trivially_copyable_v<MotionStatsHeader>);

struct ClipStatsEntry {
    U32   clip_index{0u};
    U32   max_cels_per_frame{0u};
    Aabb2 bounds{};
    F32   root_delta_x{0.0f};
    F32   root_delta_y{0.0f};
};
static_assert(sizeof(ClipStatsEntry) == 32u && std::is_trivially_copyable_v<ClipStatsEntry>);

struct TableSpan {
    U32 offset{0u};
    U32 count{0u};
};
static_assert(sizeof(TableSpan) == 8u && std::is_trivially_copyable_v<TableSpan>);

struct MetadataHeader {
    U32                version{kMetadataSectionVersion};
    MetadataFlag       flags{MetadataFlag::None};
    TableSpan          slices{};
    TableSpan          tags{};
    U32                string_pool_offset{0u};
    U32                string_pool_size{0u};
    std::array<U32, 4> reserved{};
};
static_assert(sizeof(MetadataHeader) == 48u && std::is_trivially_copyable_v<MetadataHeader>);

struct SliceEntry {
    U32       id{0u};
    SliceFlag flags{SliceFlag::None};
    U32       x{0u};
    U32       y{0u};
    U32       width{0u};
    U32       height{0u};
    F32       pivot_x{0.5f};
    F32       pivot_y{0.5f};
    U32       border_left{0u};
    U32       border_right{0u};
    U32       border_top{0u};
    U32       border_bottom{0u};
    StringRef name{};
};
static_assert(sizeof(SliceEntry) == 56u && std::is_trivially_copyable_v<SliceEntry>);

[[nodiscard]] constexpr U32 sectionAlignmentBytes(U8 alignment_log2_) noexcept {
    if (alignment_log2_ < kMinAlignmentLog2 || alignment_log2_ > kMaxAlignmentLog2) {
        return 0u;
    }
    return 1u << alignment_log2_;
}

[[nodiscard]] constexpr F64 ticksToSeconds(
    U64 ticks_,
    U32 tick_rate_num_,
    U32 tick_rate_den_
) noexcept {
    if (tick_rate_num_ == 0u || tick_rate_den_ == 0u) {
        return 0.0;
    }
    return static_cast<F64>(ticks_) * static_cast<F64>(tick_rate_den_) /
           static_cast<F64>(tick_rate_num_);
}

[[nodiscard]] inline U32 computeHeaderCrc32c(FileHeader header_) noexcept {
    header_.header_crc32c = 0u;
    std::array<Byte, sizeof(FileHeader)> bytes{};
    std::memcpy(bytes.data(), &header_, sizeof(FileHeader));
    return computeCrc32c(bytes);
}

} // namespace Melosyne::Format::Mmir

namespace Melosyne::Format {

template <>
struct EnableBitmaskOperators<Mmir::HeaderFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::SectionFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::AtlasRefFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::ClipFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::LayerFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::FrameFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::CelFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::BoxFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::EventFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::MotionStatsFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::MetadataFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Mmir::SliceFlag> : std::true_type {};

} // namespace Melosyne::Format

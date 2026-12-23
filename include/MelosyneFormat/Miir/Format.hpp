#pragma once

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/ImageTypes.hpp"
#include "MelosyneFormat/Core/Types.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <type_traits>

namespace Melosyne::Format::Miir {

using Image::AlphaMode;
using Image::bytesPerChannel;
using Image::bytesPerPixel;
using Image::channelCount;
using Image::ChannelDataType;
using Image::channelDataType;
using Image::ChannelSemantic;
using Image::ColorPrimaries;
using Image::computeMaxMipLevels;
using Image::computeMipExtent;
using Image::DirectMappableChannel;
using Image::float16ToFloat32;
using Image::float32ToFloat16;
using Image::ImageDimension;
using Image::isFloatingPoint;
using Image::isIntegerFormat;
using Image::isSignedNormalized;
using Image::isUnsignedNormalized;
using Image::matchesChannelType;
using Image::MipExtent;
using Image::NormalConvention;
using Image::PixelCompression;
using Image::PixelFilter;
using Image::PixelFormat;
using Image::PixelSemantic;
using Image::SourceImageCodec;
using Image::StorageLayout;
using Image::StridedImageView;
using Image::StringRef;
using Image::subresourceIndex;
using Image::TagEntry;
using Image::TransferFunction;

inline constexpr std::array<char, 8> kMagic = {'M', 'E', 'L', 'I', 'I', 'R', '\0', '\0'};
inline constexpr U16                 kFormatMajor                 = 1u;
inline constexpr U16                 kFormatMinor                 = 0u;
inline constexpr U32                 kHeaderSize                  = 256u;
inline constexpr U32                 kSectionAlignment            = 64u;
inline constexpr U32                 kTableAlignment              = 8u;
inline constexpr U8                  kMinPixelAlignmentLog2       = 4u;  // 16 B
inline constexpr U8                  kDefaultCompactAlignmentLog2 = 6u;  // 64 B
inline constexpr U8                  kDefaultPageAlignmentLog2    = 12u; // 4096 B
inline constexpr U8                  kMaxPixelAlignmentLog2       = 12u; // 4096 B
inline constexpr U32                 kDefaultRowPitchAlignment    = 64u;
inline constexpr U32                 kMaxRowPitchAlignment        = 4096u;
inline constexpr U16                 kMinTileDimension            = 16u;
inline constexpr U16                 kDefaultTileDimension        = 64u;
inline constexpr U16                 kMaxTileDimension            = 1024u;
inline constexpr U64                 kSourcePathOffset            = 0x0100u;

inline constexpr U32 kSubresourceTableVersion = 1u;
inline constexpr U32 kTileTableVersion        = 1u;
inline constexpr U32 kColorProfileVersion     = 1u;
inline constexpr U32 kImageStatsVersion       = 1u;
inline constexpr U32 kThumbnailVersion        = 1u;
inline constexpr U32 kMetadataVersion         = 1u;
inline constexpr U32 kHistogramVersion        = 1u;

enum class SectionId : FourCc {
    Unknown          = 0u,
    Pixels           = makeFourCc('P', 'I', 'X', 'L'),
    SubresourceTable = makeFourCc('S', 'U', 'B', 'R'),
    TileTable        = makeFourCc('T', 'T', 'B', 'L'),
    ColorProfile     = makeFourCc('C', 'O', 'L', 'R'),
    ImageStats       = makeFourCc('S', 'T', 'A', 'T'),
    Thumbnail        = makeFourCc('T', 'H', 'M', 'B'),
    Metadata         = makeFourCc('M', 'E', 'T', 'A'),
    Histogram        = makeFourCc('H', 'I', 'S', 'T'),
};

enum class HeaderFlag : U32 {
    None             = 0u,
    Complete         = 1u << 0u,
    HasMipChain      = 1u << 1u,
    TiledStorage     = 1u << 2u,
    CompressedPixels = 1u << 3u,
    HasThumbnail     = 1u << 4u,
    HasColorProfile  = 1u << 5u,
};

enum class SectionFlag : U32 {
    None = 0u,
};

enum class SubresourceFlag : U16 {
    None        = 0u,
    Compressed  = 1u << 0u,
    Filtered    = 1u << 1u,
    Tiled       = 1u << 2u,
};

enum class ColorProfileFlag : U32 {
    None            = 0u,
    HasChromaticity = 1u << 0u,
    HasHdrMastering = 1u << 1u,
    HasIccProfile   = 1u << 2u,
    HasExposure     = 1u << 3u,
};

enum class ImageStatsFlag : U32 {
    None              = 0u,
    HasOpaqueBounds   = 1u << 0u,
    HasLuminance      = 1u << 1u,
    HasDominantColor  = 1u << 2u,
    HasQuantiles      = 1u << 3u,
    IsGrayscale       = 1u << 4u,
    IsOpaque          = 1u << 5u,
    IsBinaryAlpha     = 1u << 6u,
    HasHdrValues      = 1u << 7u,
    HasNegativeValues = 1u << 8u,
    HasNanOrInf       = 1u << 9u,
};

enum class MetadataFlag : U32 {
    None            = 0u,
    HasDpi          = 1u << 0u,
    HasDefaultPivot = 1u << 1u,
};

enum class RegionFlag : U32 {
    None         = 0u,
    HasNineSlice = 1u << 0u,
    HasPivot     = 1u << 1u,
    Rotated90Cw  = 1u << 2u,
};

enum class HistogramFlag : U32 {
    None     = 0u,
    LogScale = 1u << 0u,
};

struct ImageDesc {
    U32                           width{0u};
    U32                           height{0u};
    U32                           depth{1u};
    U32                           array_layers{1u};
    U16                           mip_levels{1u};
    U16                           face_count{1u};
    PixelFormat                   pixel_format{PixelFormat::Unknown};
    ImageDimension                dimension{ImageDimension::Dim2D};
    StorageLayout                 storage_layout{StorageLayout::Linear};
    ColorPrimaries                color_primaries{ColorPrimaries::Bt709};
    TransferFunction              transfer_function{TransferFunction::Srgb};
    AlphaMode                     alpha_mode{AlphaMode::Straight};
    PixelSemantic                 pixel_semantic{PixelSemantic::GenericColor};
    NormalConvention              normal_convention{NormalConvention::Unspecified};
    PixelCompression              default_compression{PixelCompression::None};
    PixelFilter                   default_filter{PixelFilter::None};
    U8                            pixel_alignment_log2{kDefaultPageAlignmentLog2};
    U16                           tile_width{0u};
    U16                           tile_height{0u};
    U32                           row_pitch_alignment{kDefaultRowPitchAlignment};
    std::array<ChannelSemantic, 4> channel_semantics{
        ChannelSemantic::Red,
        ChannelSemantic::Green,
        ChannelSemantic::Blue,
        ChannelSemantic::Alpha,
    };
    F32                           custom_gamma{0.0f};
    U64                           total_uncompressed_bytes{0u};
    U32                           subresource_count{0u};
    U32                           reserved{0u};
};
static_assert(sizeof(ImageDesc) == 64u && std::is_trivially_copyable_v<ImageDesc>);
static_assert(offsetof(ImageDesc, pixel_format) == 0x14u);
static_assert(offsetof(ImageDesc, pixel_alignment_log2) == 0x1Fu);
static_assert(offsetof(ImageDesc, row_pitch_alignment) == 0x24u);
static_assert(offsetof(ImageDesc, total_uncompressed_bytes) == 0x30u);
static_assert(offsetof(ImageDesc, subresource_count) == 0x38u);

struct FileHeader {
    std::array<char, 8> magic{kMagic};
    U16                 format_major{kFormatMajor};
    U16                 format_minor{kFormatMinor};
    U32                 header_size{kHeaderSize};
    HeaderFlag          flags{HeaderFlag::None};
    U32                 importer_version{0u};
    U32                 analysis_version{0u};
    SourceImageCodec    source_codec{SourceImageCodec::Unknown};
    U8                  source_bit_depth{0u};
    U8                  source_channel_count{0u};
    U64                 file_size{0u};
    U64                 section_table_offset{0u};
    U32                 section_count{0u};
    U8                  source_orientation{0u};
    std::array<U8, 3>   reserved_pad{};
    U64                 source_file_size{0u};
    Hash256             source_content_hash{};
    Hash256             cache_key{};
    U64                 source_path_offset{kSourcePathOffset};
    U32                 source_path_size{0u};
    U32                 header_crc32c{0u};
    ImageDesc           image{};
    std::array<U8, 48>  reserved{};
};
static_assert(sizeof(FileHeader) == 256u && std::is_trivially_copyable_v<FileHeader>);
static_assert(offsetof(FileHeader, file_size) == 0x20u);
static_assert(offsetof(FileHeader, source_file_size) == 0x38u);
static_assert(offsetof(FileHeader, source_content_hash) == 0x40u);
static_assert(offsetof(FileHeader, cache_key) == 0x60u);
static_assert(offsetof(FileHeader, source_path_offset) == 0x80u);
static_assert(offsetof(FileHeader, header_crc32c) == 0x8Cu);
static_assert(offsetof(FileHeader, image) == 0x90u);
static_assert(offsetof(FileHeader, reserved) == 0xD0u);

struct SectionEntry {
    SectionId   id{};
    SectionFlag flags{SectionFlag::None};
    U64         offset{0u};
    U64         size{0u};
    U32         crc32c{0u};
    U32         alignment{kSectionAlignment};
    U64         reserved{0u};
};
static_assert(sizeof(SectionEntry) == 40u && std::is_trivially_copyable_v<SectionEntry>);

struct SubresourceTableHeader {
    U32 version{kSubresourceTableVersion};
    U32 subresource_count{0u};
    U64 reserved{0u};
};
static_assert(sizeof(SubresourceTableHeader) == 16u && std::is_trivially_copyable_v<SubresourceTableHeader>);

struct SubresourceDesc {
    U16              mip_level{0u};
    U16              face_index{0u};
    U32              array_layer{0u};
    U32              width{0u};
    U32              height{0u};
    U32              depth{1u};
    U32              row_pitch{0u};
    U64              slice_pitch{0u};
    U64              pixel_offset{0u};
    U64              stored_size{0u};
    U64              uncompressed_size{0u};
    U32              first_tile_index{0u};
    U32              tile_count{0u};
    U32              crc32c{0u};
    PixelCompression compression{PixelCompression::None};
    PixelFilter      filter{PixelFilter::None};
    SubresourceFlag  flags{SubresourceFlag::None};
};
static_assert(sizeof(SubresourceDesc) == 72u && std::is_trivially_copyable_v<SubresourceDesc>);
static_assert(offsetof(SubresourceDesc, slice_pitch) == 0x18u);
static_assert(offsetof(SubresourceDesc, pixel_offset) == 0x20u);
static_assert(offsetof(SubresourceDesc, first_tile_index) == 0x38u);
static_assert(offsetof(SubresourceDesc, crc32c) == 0x40u);

struct TileTableHeader {
    U32 version{kTileTableVersion};
    U16 tile_width{0u};
    U16 tile_height{0u};
    U32 total_tile_count{0u};
    U32 reserved{0u};
};
static_assert(sizeof(TileTableHeader) == 16u && std::is_trivially_copyable_v<TileTableHeader>);

struct TileEntry {
    U64              pixel_offset{0u};
    U32              stored_size{0u};
    U32              uncompressed_size{0u};
    U16              tile_x{0u};
    U16              tile_y{0u};
    U16              valid_width{0u};
    U16              valid_height{0u};
    U16              slice_z{0u};
    PixelCompression compression{PixelCompression::None};
    PixelFilter      filter{PixelFilter::None};
    U32              crc32c{0u};
};
static_assert(sizeof(TileEntry) == 32u && std::is_trivially_copyable_v<TileEntry>);

struct ColorProfileHeader {
    U32                 version{kColorProfileVersion};
    ColorProfileFlag    flags{ColorProfileFlag::None};
    F32                 red_x{0.0f};
    F32                 red_y{0.0f};
    F32                 green_x{0.0f};
    F32                 green_y{0.0f};
    F32                 blue_x{0.0f};
    F32                 blue_y{0.0f};
    F32                 white_x{0.0f};
    F32                 white_y{0.0f};
    F32                 white_point_nits{0.0f};
    F32                 max_luminance_nits{0.0f};
    F32                 min_luminance_nits{0.0f};
    F32                 max_content_light_level{0.0f};
    F32                 max_frame_average_light_level{0.0f};
    F32                 exposure_ev{0.0f};
    U32                 icc_profile_offset{0u};
    U32                 icc_profile_size{0u};
    std::array<U32, 2>  reserved{};
};
static_assert(sizeof(ColorProfileHeader) == 80u && std::is_trivially_copyable_v<ColorProfileHeader>);

struct ImageStatsHeader {
    U32                version{kImageStatsVersion};
    ImageStatsFlag     flags{ImageStatsFlag::None};
    U16                channel_count{0u};
    U16                reserved0{0u};
    U32                channel_stats_offset{0u};
    U32                opaque_bounds_x{0u};
    U32                opaque_bounds_y{0u};
    U32                opaque_bounds_width{0u};
    U32                opaque_bounds_height{0u};
    F64                average_luminance{0.0};
    F64                log_average_luminance{0.0};
    F32                min_luminance{0.0f};
    F32                max_luminance{0.0f};
    std::array<F32, 4> dominant_color_rgba{};
    U64                nan_pixel_count{0u};
    U64                inf_pixel_count{0u};
    U64                reserved1{0u};
};
static_assert(sizeof(ImageStatsHeader) == 96u && std::is_trivially_copyable_v<ImageStatsHeader>);
static_assert(offsetof(ImageStatsHeader, average_luminance) == 0x20u);
static_assert(offsetof(ImageStatsHeader, dominant_color_rgba) == 0x38u);
static_assert(offsetof(ImageStatsHeader, nan_pixel_count) == 0x48u);

struct ChannelStats {
    F64 min_value{0.0};
    F64 max_value{0.0};
    F64 mean_value{0.0};
    F64 std_dev{0.0};
    F32 percentile_01{0.0f};
    F32 percentile_99{0.0f};
};
static_assert(sizeof(ChannelStats) == 40u && std::is_trivially_copyable_v<ChannelStats>);

struct ThumbnailHeader {
    U32              version{kThumbnailVersion};
    U32              width{0u};
    U32              height{0u};
    U32              row_pitch{0u};
    PixelFormat      pixel_format{PixelFormat::Rgba8Unorm};
    TransferFunction transfer_function{TransferFunction::Srgb};
    PixelCompression compression{PixelCompression::None};
    U32              stored_size{0u};
    U32              uncompressed_size{0u};
    U32              pixel_data_offset{0u};
};
static_assert(sizeof(ThumbnailHeader) == 32u && std::is_trivially_copyable_v<ThumbnailHeader>);

struct TableSpan {
    U32 offset{0u};
    U32 count{0u};
};
static_assert(sizeof(TableSpan) == 8u && std::is_trivially_copyable_v<TableSpan>);

struct MetadataHeader {
    U32                version{kMetadataVersion};
    MetadataFlag       flags{MetadataFlag::None};
    F32                dpi_x{0.0f};
    F32                dpi_y{0.0f};
    F32                default_pivot_x{0.5f};
    F32                default_pivot_y{0.5f};
    TableSpan          regions{};
    TableSpan          tags{};
    U32                string_pool_offset{0u};
    U32                string_pool_size{0u};
    std::array<U32, 4> reserved{};
};
static_assert(sizeof(MetadataHeader) == 64u && std::is_trivially_copyable_v<MetadataHeader>);

struct RegionEntry {
    U32        id{0u};
    RegionFlag flags{RegionFlag::None};
    U32        x{0u};
    U32        y{0u};
    U32        width{0u};
    U32        height{0u};
    F32        pivot_x{0.5f};
    F32        pivot_y{0.5f};
    U32        border_left{0u};
    U32        border_right{0u};
    U32        border_top{0u};
    U32        border_bottom{0u};
    StringRef  name{};
};
static_assert(sizeof(RegionEntry) == 56u && std::is_trivially_copyable_v<RegionEntry>);

struct HistogramHeader {
    U32                version{kHistogramVersion};
    HistogramFlag      flags{HistogramFlag::None};
    U16                channel_count{0u};
    U16                bin_count{0u};
    U32                bins_offset{0u};
    F32                range_min{0.0f};
    F32                range_max{1.0f};
    std::array<U32, 2> reserved{};
};
static_assert(sizeof(HistogramHeader) == 32u && std::is_trivially_copyable_v<HistogramHeader>);

[[nodiscard]] constexpr U32 pixelAlignmentBytes(U8 alignment_log2_) noexcept {
    if (alignment_log2_ < kMinPixelAlignmentLog2 || alignment_log2_ > kMaxPixelAlignmentLog2) {
        return 0u;
    }
    return 1u << alignment_log2_;
}

[[nodiscard]] constexpr std::optional<U32> computeAlignedRowPitch(
    U32 width_,
    PixelFormat format_,
    U32 row_pitch_alignment_
) noexcept {
    const U32 bpp = bytesPerPixel(format_);
    if (width_ == 0u || bpp == 0u || row_pitch_alignment_ == 0u || !isPowerOfTwo(row_pitch_alignment_)) {
        return std::nullopt;
    }
    const auto tight = checkedMul(width_, bpp);
    if (!tight.has_value()) {
        return std::nullopt;
    }
    const auto aligned = alignUp(*tight, row_pitch_alignment_);
    if (!aligned.has_value() || *aligned > std::numeric_limits<U32>::max()) {
        return std::nullopt;
    }
    return static_cast<U32>(*aligned);
}

[[nodiscard]] constexpr std::optional<U64> computeSubresourceCount(
    U32 array_layers_,
    U16 face_count_,
    U16 mip_levels_
) noexcept {
    const auto layer_faces = checkedMul(array_layers_, face_count_);
    if (!layer_faces.has_value()) {
        return std::nullopt;
    }
    return checkedMul(*layer_faces, mip_levels_);
}

[[nodiscard]] constexpr U32 computeTileGridCount(U32 extent_, U16 tile_extent_) noexcept {
    if (extent_ == 0u || tile_extent_ == 0u) {
        return 0u;
    }
    return (extent_ + static_cast<U32>(tile_extent_) - 1u) / static_cast<U32>(tile_extent_);
}

[[nodiscard]] inline U32 computeHeaderCrc32c(FileHeader header_) noexcept {
    header_.header_crc32c = 0u;
    std::array<Byte, sizeof(FileHeader)> bytes{};
    std::memcpy(bytes.data(), &header_, sizeof(FileHeader));
    return computeCrc32c(bytes);
}

} // namespace Melosyne::Format::Miir

namespace Melosyne::Format {

template <>
struct EnableBitmaskOperators<Miir::HeaderFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Miir::SectionFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Miir::SubresourceFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Miir::ColorProfileFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Miir::ImageStatsFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Miir::MetadataFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Miir::RegionFlag> : std::true_type {};

template <>
struct EnableBitmaskOperators<Miir::HistogramFlag> : std::true_type {};

} // namespace Melosyne::Format

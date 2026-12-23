#pragma once

#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Miir/Format.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Melosyne::Format::Miir {

struct ColorProfileInput {
    ColorProfileFlag  flags{ColorProfileFlag::None};
    F32               red_x{0.0f};
    F32               red_y{0.0f};
    F32               green_x{0.0f};
    F32               green_y{0.0f};
    F32               blue_x{0.0f};
    F32               blue_y{0.0f};
    F32               white_x{0.0f};
    F32               white_y{0.0f};
    F32               white_point_nits{0.0f};
    F32               max_luminance_nits{0.0f};
    F32               min_luminance_nits{0.0f};
    F32               max_content_light_level{0.0f};
    F32               max_frame_average_light_level{0.0f};
    F32               exposure_ev{0.0f};
    std::vector<Byte> icc_profile{};
};

struct ImageStatsInput {
    ImageStatsHeader          summary{};
    std::vector<ChannelStats> channels{};
};

struct ThumbnailInput {
    U32               width{0u};
    U32               height{0u};
    U32               row_pitch{0u};
    PixelFormat       pixel_format{PixelFormat::Rgba8Unorm};
    TransferFunction  transfer_function{TransferFunction::Srgb};
    PixelCompression  compression{PixelCompression::None};
    U32               uncompressed_size{0u};
    std::vector<Byte> pixel_bytes{};
};

struct RegionInput {
    U32         id{0u};
    RegionFlag  flags{RegionFlag::None};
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
    MetadataFlag             flags{MetadataFlag::None};
    F32                      dpi_x{0.0f};
    F32                      dpi_y{0.0f};
    F32                      default_pivot_x{0.5f};
    F32                      default_pivot_y{0.5f};
    std::vector<RegionInput> regions{};
    std::vector<TagInput>    tags{};
};

struct HistogramInput {
    HistogramFlag                 flags{HistogramFlag::None};
    U16                           bin_count{256u};
    F32                           range_min{0.0f};
    F32                           range_max{1.0f};
    std::vector<std::vector<U32>> channel_bins{};
};

struct CustomSectionInput {
    SectionId         id{};
    U32               alignment{kSectionAlignment};
    std::vector<Byte> payload{};
};

struct MiirHeaderInput {
    U32              importer_version{0u};
    U32              analysis_version{0u};
    SourceImageCodec source_codec{SourceImageCodec::Unknown};
    U8               source_bit_depth{0u};
    U8               source_channel_count{0u};
    U8               source_orientation{0u};
    U64              source_file_size{0u};
    Hash256          source_content_hash{};
    Hash256          cache_key{};
    std::string      source_path{};
    ImageDesc        image{};
};

class MiirBuilder {
public:
    [[nodiscard]] static Result<MiirBuilder> create(MiirHeaderInput header_input_);

    // For StorageLayout::Linear, uncompressed:
    // Accepts either tightly-packed rows (src_row_pitch_ == 0 or == width * bpp)
    // or caller-strided rows (src_row_pitch_ >= width * bpp), and automatically
    // pads each row to image.row_pitch_alignment with zero padding bytes.
    [[nodiscard]] Result<void> setLinearUncompressedSubresource(
        U32 array_layer_,
        U32 face_index_,
        U32 mip_level_,
        std::span<const Byte> raw_pixels_,
        U32 src_row_pitch_ = 0u,
        U64 src_slice_pitch_ = 0u
    );

    // For StorageLayout::Linear, pre-compressed / pre-filtered payload:
    [[nodiscard]] Result<void> setLinearEncodedSubresource(
        U32 array_layer_,
        U32 face_index_,
        U32 mip_level_,
        std::span<const Byte> encoded_bytes_,
        PixelCompression compression_,
        PixelFilter filter_ = PixelFilter::None
    );

    // For StorageLayout::Tiled:
    // Convenience helper that slices an uncompressed linear subresource buffer into
    // canonical tiles (edge tiles are tightly packed without padding).
    [[nodiscard]] Result<void> setTiledUncompressedSubresource(
        U32 array_layer_,
        U32 face_index_,
        U32 mip_level_,
        std::span<const Byte> raw_pixels_,
        U32 src_row_pitch_ = 0u,
        U64 src_slice_pitch_ = 0u
    );

    // For StorageLayout::Tiled:
    // Stores a single tile (either raw uncompressed valid_w * valid_h * bpp,
    // or compressed/filtered payload with explicit compression & filter).
    [[nodiscard]] Result<void> setTile(
        U32 array_layer_,
        U32 face_index_,
        U32 mip_level_,
        U16 tile_x_,
        U16 tile_y_,
        U16 slice_z_,
        std::span<const Byte> tile_bytes_,
        PixelCompression compression_ = PixelCompression::None,
        PixelFilter filter_ = PixelFilter::None
    );

    void setColorProfile(ColorProfileInput color_profile_);
    void setImageStats(ImageStatsInput stats_);
    void setThumbnail(ThumbnailInput thumbnail_);
    void setMetadata(MetadataInput metadata_);
    void setHistogram(HistogramInput histogram_);
    [[nodiscard]] Result<void> addCustomSection(CustomSectionInput section_);

    [[nodiscard]] Result<std::vector<Byte>> build() const;

private:
    struct PendingLinearSubresource {
        bool              populated{false};
        PixelCompression  compression{PixelCompression::None};
        PixelFilter       filter{PixelFilter::None};
        U32               row_pitch{0u};
        U64               slice_pitch{0u};
        U64               uncompressed_size{0u};
        std::vector<Byte> payload{};
    };

    struct PendingTile {
        bool              populated{false};
        U16               tile_x{0u};
        U16               tile_y{0u};
        U16               valid_width{0u};
        U16               valid_height{0u};
        U16               slice_z{0u};
        U32               uncompressed_size{0u};
        PixelCompression  compression{PixelCompression::None};
        PixelFilter       filter{PixelFilter::None};
        std::vector<Byte> payload{};
    };

    struct PendingTiledSubresource {
        U32                      tiles_x{0u};
        U32                      tiles_y{0u};
        U32                      depth{1u};
        std::vector<PendingTile> tiles{};
    };

    MiirHeaderInput                      header_input{};
    std::vector<PendingLinearSubresource> linear_subresources{};
    std::vector<PendingTiledSubresource>  tiled_subresources{};
    std::optional<ColorProfileInput>     color_profile{};
    std::optional<ImageStatsInput>       image_stats{};
    std::optional<ThumbnailInput>        thumbnail{};
    std::optional<MetadataInput>         metadata{};
    std::optional<HistogramInput>        histogram{};
    std::vector<CustomSectionInput>      custom_sections{};
};

} // namespace Melosyne::Format::Miir

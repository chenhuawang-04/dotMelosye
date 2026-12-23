#pragma once

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Miir/Format.hpp"
#include "MelosyneFormat/Miir/Validation.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Melosyne::Format::Miir {

class SubresourceTableView {
public:
    SubresourceTableView(
        std::span<const Byte> section_bytes_,
        std::span<const Byte> pixel_bytes_,
        const ImageDesc& image_desc_
    ) noexcept;

    [[nodiscard]] U32 subresourceCount() const noexcept { return image_desc.subresource_count; }
    [[nodiscard]] Result<SubresourceDesc> desc(U32 index_) const;
    [[nodiscard]] Result<SubresourceDesc> desc(
        U32 array_layer_,
        U32 face_index_,
        U32 mip_level_
    ) const;

    [[nodiscard]] Result<std::span<const Byte>> linearPayloadBytes(U32 index_) const;
    [[nodiscard]] Result<std::span<const Byte>> linearSliceBytes(U32 index_, U32 slice_z_ = 0u) const;

private:
    std::span<const Byte> section_bytes{};
    std::span<const Byte> pixel_bytes{};
    ImageDesc             image_desc{};
};

class TileTableView {
public:
    TileTableView(
        std::span<const Byte> section_bytes_,
        std::span<const Byte> pixel_bytes_,
        const TileTableHeader& header_
    ) noexcept;

    [[nodiscard]] const TileTableHeader& header() const noexcept { return tile_header; }
    [[nodiscard]] U16 tileWidth() const noexcept { return tile_header.tile_width; }
    [[nodiscard]] U16 tileHeight() const noexcept { return tile_header.tile_height; }
    [[nodiscard]] U32 totalTileCount() const noexcept { return tile_header.total_tile_count; }

    [[nodiscard]] Result<TileEntry> entry(U32 tile_index_) const;
    [[nodiscard]] Result<std::span<const Byte>> tileBytes(U32 tile_index_) const;
    [[nodiscard]] Result<U32> tileIndexInSubresource(
        const SubresourceDesc& subresource_,
        U16 tile_x_,
        U16 tile_y_,
        U16 slice_z_ = 0u
    ) const;

private:
    std::span<const Byte> section_bytes{};
    std::span<const Byte> pixel_bytes{};
    TileTableHeader       tile_header{};
};

class ColorProfileView {
public:
    ColorProfileView(
        std::span<const Byte> section_bytes_,
        const ColorProfileHeader& header_
    ) noexcept;

    [[nodiscard]] const ColorProfileHeader& header() const noexcept { return profile_header; }
    [[nodiscard]] Result<std::span<const Byte>> iccProfileBytes() const;

private:
    std::span<const Byte> section_bytes{};
    ColorProfileHeader    profile_header{};
};

class ImageStatsView {
public:
    ImageStatsView(
        std::span<const Byte> section_bytes_,
        const ImageStatsHeader& header_
    ) noexcept;

    [[nodiscard]] const ImageStatsHeader& header() const noexcept { return stats_header; }
    [[nodiscard]] U16 channelCount() const noexcept { return stats_header.channel_count; }
    [[nodiscard]] Result<ChannelStats> channelStats(U16 channel_) const;

private:
    std::span<const Byte> section_bytes{};
    ImageStatsHeader      stats_header{};
};

class ThumbnailView {
public:
    ThumbnailView(
        std::span<const Byte> section_bytes_,
        const ThumbnailHeader& header_
    ) noexcept;

    [[nodiscard]] const ThumbnailHeader& header() const noexcept { return thumb_header; }
    [[nodiscard]] Result<std::span<const Byte>> pixelBytes() const;

    template <DirectMappableChannel ChannelT>
    [[nodiscard]] Result<StridedImageView<ChannelT>> asStridedView() const {
        if (thumb_header.compression != PixelCompression::None) {
            return makeError(FormatErrorCode::FormatMismatch, "Thumbnail payload is compressed");
        }
        if (!matchesChannelType<ChannelT>(thumb_header.pixel_format)) {
            return makeError(FormatErrorCode::FormatMismatch, "Requested channel type mismatches thumbnail PixelFormat");
        }
        auto bytes = pixelBytes();
        if (!bytes.has_value()) {
            return std::unexpected(bytes.error());
        }
        if constexpr (alignof(ChannelT) > 1u) {
            const auto addr = reinterpret_cast<std::uintptr_t>(bytes->data());
            if ((addr % alignof(ChannelT)) != 0u || (thumb_header.row_pitch % alignof(ChannelT)) != 0u) {
                return makeError(FormatErrorCode::InvalidAlignment, "Thumbnail buffer is misaligned for ChannelT");
            }
        }
        return StridedImageView<ChannelT>(
            *bytes,
            static_cast<USize>(thumb_header.width),
            static_cast<USize>(thumb_header.height),
            static_cast<USize>(channelCount(thumb_header.pixel_format)),
            static_cast<USize>(thumb_header.row_pitch)
        );
    }

private:
    std::span<const Byte> section_bytes{};
    ThumbnailHeader       thumb_header{};
};

class MetadataView {
public:
    MetadataView(
        std::span<const Byte> section_bytes_,
        const MetadataHeader& header_
    ) noexcept;

    [[nodiscard]] const MetadataHeader& header() const noexcept { return meta_header; }
    [[nodiscard]] Result<std::string_view> resolveString(StringRef ref_) const;

    [[nodiscard]] U32 regionCount() const noexcept { return meta_header.regions.count; }
    [[nodiscard]] Result<RegionEntry> region(U32 index_) const;

    [[nodiscard]] U32 tagCount() const noexcept { return meta_header.tags.count; }
    [[nodiscard]] Result<TagEntry> tag(U32 index_) const;

private:
    std::span<const Byte> section_bytes{};
    MetadataHeader        meta_header{};
};

class HistogramView {
public:
    HistogramView(
        std::span<const Byte> section_bytes_,
        const HistogramHeader& header_
    ) noexcept;

    [[nodiscard]] const HistogramHeader& header() const noexcept { return hist_header; }
    [[nodiscard]] U16 channelCount() const noexcept { return hist_header.channel_count; }
    [[nodiscard]] U16 binCount() const noexcept { return hist_header.bin_count; }
    [[nodiscard]] Result<U32> binValue(U16 channel_, U16 bin_index_) const;
    [[nodiscard]] Result<std::span<const Byte>> channelBinBytes(U16 channel_) const;

private:
    std::span<const Byte> section_bytes{};
    HistogramHeader       hist_header{};
};

class MiirView {
public:
    [[nodiscard]] static Result<MiirView> open(
        std::span<const Byte> file_bytes_,
        const ValidationOptions& options_ = {}
    );

    [[nodiscard]] const FileHeader& header() const noexcept { return file_header; }
    [[nodiscard]] const ImageDesc& image() const noexcept { return file_header.image; }
    [[nodiscard]] std::string_view sourcePath() const noexcept { return source_path; }
    [[nodiscard]] std::span<const SectionEntry> sections() const noexcept { return section_entries; }

    [[nodiscard]] std::optional<SectionEntry> findSection(SectionId id_) const noexcept;
    [[nodiscard]] Result<std::span<const Byte>> sectionBytes(SectionId id_) const;
    [[nodiscard]] std::span<const Byte> pixelSectionBytes() const noexcept { return pixel_bytes; }

    [[nodiscard]] Result<SubresourceTableView> subresources() const;
    [[nodiscard]] Result<std::optional<TileTableView>> tileTable() const;
    [[nodiscard]] Result<std::optional<ColorProfileView>> colorProfile() const;
    [[nodiscard]] Result<std::optional<ImageStatsView>> imageStats() const;
    [[nodiscard]] Result<std::optional<ThumbnailView>> thumbnail() const;
    [[nodiscard]] Result<std::optional<MetadataView>> metadata() const;
    [[nodiscard]] Result<std::optional<HistogramView>> histogram() const;

    template <DirectMappableChannel ChannelT>
    [[nodiscard]] Result<StridedImageView<ChannelT>> linearSliceView(
        U32 array_layer_,
        U32 face_index_,
        U32 mip_level_,
        U32 slice_z_ = 0u
    ) const {
        if (file_header.image.storage_layout != StorageLayout::Linear) {
            return makeError(FormatErrorCode::FormatMismatch, "Image storage layout is not Linear");
        }
        if (!matchesChannelType<ChannelT>(file_header.image.pixel_format)) {
            return makeError(FormatErrorCode::FormatMismatch, "Requested channel type mismatches image PixelFormat");
        }
        auto subr_view = subresources();
        if (!subr_view.has_value()) {
            return std::unexpected(subr_view.error());
        }
        auto subr_desc = subr_view->desc(array_layer_, face_index_, mip_level_);
        if (!subr_desc.has_value()) {
            return std::unexpected(subr_desc.error());
        }
        if (subr_desc->compression != PixelCompression::None || subr_desc->filter != PixelFilter::None) {
            return makeError(FormatErrorCode::FormatMismatch, "Subresource is compressed or filtered; cannot map directly");
        }
        const U32 index = subresourceIndex(
            array_layer_,
            face_index_,
            mip_level_,
            file_header.image.face_count,
            file_header.image.mip_levels
        );
        auto slice_bytes = subr_view->linearSliceBytes(index, slice_z_);
        if (!slice_bytes.has_value()) {
            return std::unexpected(slice_bytes.error());
        }
        if constexpr (alignof(ChannelT) > 1u) {
            const auto addr = reinterpret_cast<std::uintptr_t>(slice_bytes->data());
            if ((addr % alignof(ChannelT)) != 0u || (subr_desc->row_pitch % alignof(ChannelT)) != 0u) {
                return makeError(FormatErrorCode::InvalidAlignment, "Linear slice memory is misaligned for ChannelT");
            }
        }
        return StridedImageView<ChannelT>(
            *slice_bytes,
            static_cast<USize>(subr_desc->width),
            static_cast<USize>(subr_desc->height),
            static_cast<USize>(channelCount(file_header.image.pixel_format)),
            static_cast<USize>(subr_desc->row_pitch)
        );
    }

    template <DirectMappableChannel ChannelT>
    [[nodiscard]] Result<StridedImageView<ChannelT>> uncompressedTileView(U32 tile_index_) const {
        if (file_header.image.storage_layout != StorageLayout::Tiled) {
            return makeError(FormatErrorCode::FormatMismatch, "Image storage layout is not Tiled");
        }
        if (!matchesChannelType<ChannelT>(file_header.image.pixel_format)) {
            return makeError(FormatErrorCode::FormatMismatch, "Requested channel type mismatches image PixelFormat");
        }
        auto ttbl = tileTable();
        if (!ttbl.has_value()) {
            return std::unexpected(ttbl.error());
        }
        if (!ttbl->has_value()) {
            return makeError(FormatErrorCode::MissingRequiredSection, "Missing TTBL section");
        }
        auto tile_entry = (*ttbl)->entry(tile_index_);
        if (!tile_entry.has_value()) {
            return std::unexpected(tile_entry.error());
        }
        if (tile_entry->compression != PixelCompression::None || tile_entry->filter != PixelFilter::None) {
            return makeError(FormatErrorCode::FormatMismatch, "Tile is compressed or filtered; cannot map directly");
        }
        auto bytes = (*ttbl)->tileBytes(tile_index_);
        if (!bytes.has_value()) {
            return std::unexpected(bytes.error());
        }
        const U32 bpp       = bytesPerPixel(file_header.image.pixel_format);
        const U32 row_pitch = static_cast<U32>(tile_entry->valid_width) * bpp;
        if constexpr (alignof(ChannelT) > 1u) {
            const auto addr = reinterpret_cast<std::uintptr_t>(bytes->data());
            if ((addr % alignof(ChannelT)) != 0u || (row_pitch % alignof(ChannelT)) != 0u) {
                return makeError(FormatErrorCode::InvalidAlignment, "Tile memory is misaligned for ChannelT");
            }
        }
        return StridedImageView<ChannelT>(
            *bytes,
            static_cast<USize>(tile_entry->valid_width),
            static_cast<USize>(tile_entry->valid_height),
            static_cast<USize>(channelCount(file_header.image.pixel_format)),
            static_cast<USize>(row_pitch)
        );
    }

private:
    std::span<const Byte>     file_bytes{};
    FileHeader                file_header{};
    std::string_view          source_path{};
    std::vector<SectionEntry> section_entries{};
    std::span<const Byte>     pixel_bytes{};
};

} // namespace Melosyne::Format::Miir

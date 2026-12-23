#include "MelosyneFormat/Miir/Reader.hpp"

#include "MelosyneFormat/Core/Binary.hpp"

#include <cstring>

namespace Melosyne::Format::Miir {

SubresourceTableView::SubresourceTableView(
    std::span<const Byte> section_bytes_,
    std::span<const Byte> pixel_bytes_,
    const ImageDesc& image_desc_
) noexcept
    : section_bytes(section_bytes_)
    , pixel_bytes(pixel_bytes_)
    , image_desc(image_desc_) {}

Result<SubresourceDesc> SubresourceTableView::desc(U32 index_) const {
    if (index_ >= image_desc.subresource_count) {
        return makeError(FormatErrorCode::OutOfRange, "Subresource index out of range");
    }
    const U64 offset = sizeof(SubresourceTableHeader) +
                       static_cast<U64>(index_) * sizeof(SubresourceDesc);
    return readPod<SubresourceDesc>(section_bytes, offset);
}

Result<SubresourceDesc> SubresourceTableView::desc(
    U32 array_layer_,
    U32 face_index_,
    U32 mip_level_
) const {
    if (array_layer_ >= image_desc.array_layers ||
        face_index_ >= image_desc.face_count ||
        mip_level_ >= image_desc.mip_levels) {
        return makeError(FormatErrorCode::OutOfRange, "Subresource coordinates out of range");
    }
    const U32 index = subresourceIndex(
        array_layer_,
        face_index_,
        mip_level_,
        image_desc.face_count,
        image_desc.mip_levels
    );
    return desc(index);
}

Result<std::span<const Byte>> SubresourceTableView::linearPayloadBytes(U32 index_) const {
    if (image_desc.storage_layout != StorageLayout::Linear) {
        return makeError(FormatErrorCode::FormatMismatch, "Subresource is stored in Tiled layout");
    }
    auto entry = desc(index_);
    if (!entry.has_value()) {
        return std::unexpected(entry.error());
    }
    return sliceBytes(pixel_bytes, entry->pixel_offset, entry->stored_size);
}

Result<std::span<const Byte>> SubresourceTableView::linearSliceBytes(U32 index_, U32 slice_z_) const {
    if (image_desc.storage_layout != StorageLayout::Linear) {
        return makeError(FormatErrorCode::FormatMismatch, "Subresource is stored in Tiled layout");
    }
    auto entry = desc(index_);
    if (!entry.has_value()) {
        return std::unexpected(entry.error());
    }
    if (entry->compression != PixelCompression::None || entry->filter != PixelFilter::None) {
        return makeError(FormatErrorCode::FormatMismatch, "Subresource is compressed or filtered");
    }
    if (slice_z_ >= entry->depth) {
        return makeError(FormatErrorCode::OutOfRange, "slice_z out of range");
    }
    const auto slice_rel = checkedMul(slice_z_, entry->slice_pitch);
    const auto offset    = slice_rel.has_value() ? checkedAdd(entry->pixel_offset, *slice_rel) : std::nullopt;
    if (!offset.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Linear slice offset overflow");
    }
    return sliceBytes(pixel_bytes, *offset, entry->slice_pitch);
}

TileTableView::TileTableView(
    std::span<const Byte> section_bytes_,
    std::span<const Byte> pixel_bytes_,
    const TileTableHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , pixel_bytes(pixel_bytes_)
    , tile_header(header_) {}

Result<TileEntry> TileTableView::entry(U32 tile_index_) const {
    if (tile_index_ >= tile_header.total_tile_count) {
        return makeError(FormatErrorCode::OutOfRange, "Tile index out of range");
    }
    const U64 offset = sizeof(TileTableHeader) + static_cast<U64>(tile_index_) * sizeof(TileEntry);
    return readPod<TileEntry>(section_bytes, offset);
}

Result<std::span<const Byte>> TileTableView::tileBytes(U32 tile_index_) const {
    auto tile = entry(tile_index_);
    if (!tile.has_value()) {
        return std::unexpected(tile.error());
    }
    return sliceBytes(pixel_bytes, tile->pixel_offset, tile->stored_size);
}

Result<U32> TileTableView::tileIndexInSubresource(
    const SubresourceDesc& subresource_,
    U16 tile_x_,
    U16 tile_y_,
    U16 slice_z_
) const {
    const U32 tiles_x = computeTileGridCount(subresource_.width, tile_header.tile_width);
    const U32 tiles_y = computeTileGridCount(subresource_.height, tile_header.tile_height);
    if (tile_x_ >= tiles_x || tile_y_ >= tiles_y || slice_z_ >= subresource_.depth) {
        return makeError(FormatErrorCode::OutOfRange, "Tile coordinates out of range");
    }
    const U64 local_index =
        (static_cast<U64>(slice_z_) * static_cast<U64>(tiles_y) + static_cast<U64>(tile_y_)) *
            static_cast<U64>(tiles_x) +
        static_cast<U64>(tile_x_);
    if (local_index >= subresource_.tile_count) {
        return makeError(FormatErrorCode::OutOfRange, "Local tile index exceeds subresource tile_count");
    }
    const U64 global_index = static_cast<U64>(subresource_.first_tile_index) + local_index;
    if (global_index >= tile_header.total_tile_count) {
        return makeError(FormatErrorCode::OutOfRange, "Global tile index exceeds total_tile_count");
    }
    return static_cast<U32>(global_index);
}

ColorProfileView::ColorProfileView(
    std::span<const Byte> section_bytes_,
    const ColorProfileHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , profile_header(header_) {}

Result<std::span<const Byte>> ColorProfileView::iccProfileBytes() const {
    if (profile_header.icc_profile_size == 0u) {
        return std::span<const Byte>{};
    }
    return sliceBytes(
        section_bytes,
        profile_header.icc_profile_offset,
        profile_header.icc_profile_size
    );
}

ImageStatsView::ImageStatsView(
    std::span<const Byte> section_bytes_,
    const ImageStatsHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , stats_header(header_) {}

Result<ChannelStats> ImageStatsView::channelStats(U16 channel_) const {
    if (channel_ >= stats_header.channel_count) {
        return makeError(FormatErrorCode::OutOfRange, "Channel stats index out of range");
    }
    const U64 offset = static_cast<U64>(stats_header.channel_stats_offset) +
                       static_cast<U64>(channel_) * sizeof(ChannelStats);
    return readPod<ChannelStats>(section_bytes, offset);
}

ThumbnailView::ThumbnailView(
    std::span<const Byte> section_bytes_,
    const ThumbnailHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , thumb_header(header_) {}

Result<std::span<const Byte>> ThumbnailView::pixelBytes() const {
    return sliceBytes(section_bytes, thumb_header.pixel_data_offset, thumb_header.stored_size);
}

MetadataView::MetadataView(
    std::span<const Byte> section_bytes_,
    const MetadataHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , meta_header(header_) {}

Result<std::string_view> MetadataView::resolveString(StringRef ref_) const {
    if (ref_.length == 0u) {
        return std::string_view{};
    }
    const auto end = checkedAdd(ref_.offset, ref_.length);
    if (!end.has_value() || *end > meta_header.string_pool_size) {
        return makeError(FormatErrorCode::OutOfRange, "StringRef exceeds META string pool");
    }
    auto slice = sliceBytes(
        section_bytes,
        static_cast<U64>(meta_header.string_pool_offset) + ref_.offset,
        ref_.length
    );
    if (!slice.has_value()) {
        return std::unexpected(slice.error());
    }
    return std::string_view(reinterpret_cast<const char*>(slice->data()), slice->size());
}

Result<RegionEntry> MetadataView::region(U32 index_) const {
    if (index_ >= meta_header.regions.count) {
        return makeError(FormatErrorCode::OutOfRange, "Region index out of range");
    }
    const U64 offset = static_cast<U64>(meta_header.regions.offset) +
                       static_cast<U64>(index_) * sizeof(RegionEntry);
    return readPod<RegionEntry>(section_bytes, offset);
}

Result<TagEntry> MetadataView::tag(U32 index_) const {
    if (index_ >= meta_header.tags.count) {
        return makeError(FormatErrorCode::OutOfRange, "Tag index out of range");
    }
    const U64 offset = static_cast<U64>(meta_header.tags.offset) +
                       static_cast<U64>(index_) * sizeof(TagEntry);
    return readPod<TagEntry>(section_bytes, offset);
}

HistogramView::HistogramView(
    std::span<const Byte> section_bytes_,
    const HistogramHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , hist_header(header_) {}

Result<U32> HistogramView::binValue(U16 channel_, U16 bin_index_) const {
    if (channel_ >= hist_header.channel_count || bin_index_ >= hist_header.bin_count) {
        return makeError(FormatErrorCode::OutOfRange, "Histogram channel or bin index out of range");
    }
    const U64 elem_index = static_cast<U64>(channel_) * static_cast<U64>(hist_header.bin_count) +
                           static_cast<U64>(bin_index_);
    const U64 offset = static_cast<U64>(hist_header.bins_offset) + elem_index * sizeof(U32);
    return readPod<U32>(section_bytes, offset);
}

Result<std::span<const Byte>> HistogramView::channelBinBytes(U16 channel_) const {
    if (channel_ >= hist_header.channel_count) {
        return makeError(FormatErrorCode::OutOfRange, "Histogram channel index out of range");
    }
    const U64 row_bytes = static_cast<U64>(hist_header.bin_count) * sizeof(U32);
    const U64 offset    = static_cast<U64>(hist_header.bins_offset) +
                          static_cast<U64>(channel_) * row_bytes;
    return sliceBytes(section_bytes, offset, row_bytes);
}

Result<MiirView> MiirView::open(
    std::span<const Byte> file_bytes_,
    const ValidationOptions& options_
) {
    auto header = validateContainer(file_bytes_, options_);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }

    MiirView view;
    view.file_bytes  = file_bytes_;
    view.file_header = *header;

    if (header->source_path_size > 0u) {
        auto path_slice = sliceBytes(file_bytes_, header->source_path_offset, header->source_path_size);
        if (!path_slice.has_value()) {
            return std::unexpected(path_slice.error());
        }
        view.source_path = std::string_view(
            reinterpret_cast<const char*>(path_slice->data()),
            path_slice->size()
        );
    }

    view.section_entries.reserve(header->section_count);
    for (U32 i = 0u; i < header->section_count; ++i) {
        const U64 offset = header->section_table_offset + static_cast<U64>(i) * sizeof(SectionEntry);
        auto entry = readPod<SectionEntry>(file_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        view.section_entries.push_back(*entry);
    }

    auto pixl = view.sectionBytes(SectionId::Pixels);
    if (!pixl.has_value()) {
        return std::unexpected(pixl.error());
    }
    view.pixel_bytes = *pixl;

    return view;
}

std::optional<SectionEntry> MiirView::findSection(SectionId id_) const noexcept {
    for (const auto& entry : section_entries) {
        if (entry.id == id_) {
            return entry;
        }
    }
    return std::nullopt;
}

Result<std::span<const Byte>> MiirView::sectionBytes(SectionId id_) const {
    const auto entry = findSection(id_);
    if (!entry.has_value()) {
        return makeError(FormatErrorCode::MissingRequiredSection, "Requested section not present");
    }
    return sliceBytes(file_bytes, entry->offset, entry->size);
}

Result<SubresourceTableView> MiirView::subresources() const {
    auto bytes = sectionBytes(SectionId::SubresourceTable);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    return SubresourceTableView(*bytes, pixel_bytes, file_header.image);
}

Result<std::optional<TileTableView>> MiirView::tileTable() const {
    if (!findSection(SectionId::TileTable).has_value()) {
        return std::optional<TileTableView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::TileTable);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<TileTableHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<TileTableView>{TileTableView(*bytes, pixel_bytes, *header)};
}

Result<std::optional<ColorProfileView>> MiirView::colorProfile() const {
    if (!findSection(SectionId::ColorProfile).has_value()) {
        return std::optional<ColorProfileView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::ColorProfile);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<ColorProfileHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<ColorProfileView>{ColorProfileView(*bytes, *header)};
}

Result<std::optional<ImageStatsView>> MiirView::imageStats() const {
    if (!findSection(SectionId::ImageStats).has_value()) {
        return std::optional<ImageStatsView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::ImageStats);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<ImageStatsHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<ImageStatsView>{ImageStatsView(*bytes, *header)};
}

Result<std::optional<ThumbnailView>> MiirView::thumbnail() const {
    if (!findSection(SectionId::Thumbnail).has_value()) {
        return std::optional<ThumbnailView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::Thumbnail);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<ThumbnailHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<ThumbnailView>{ThumbnailView(*bytes, *header)};
}

Result<std::optional<MetadataView>> MiirView::metadata() const {
    if (!findSection(SectionId::Metadata).has_value()) {
        return std::optional<MetadataView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::Metadata);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<MetadataHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<MetadataView>{MetadataView(*bytes, *header)};
}

Result<std::optional<HistogramView>> MiirView::histogram() const {
    if (!findSection(SectionId::Histogram).has_value()) {
        return std::optional<HistogramView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::Histogram);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<HistogramHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<HistogramView>{HistogramView(*bytes, *header)};
}

} // namespace Melosyne::Format::Miir

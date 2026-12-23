#include "MelosyneFormat/Miir/Writer.hpp"

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Miir/Validation.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace Melosyne::Format::Miir {
namespace {

template <typename PodT>
    requires std::is_trivially_copyable_v<PodT>
void appendPod(std::vector<Byte>& out_, const PodT& value_) {
    const auto old_size = out_.size();
    out_.resize(old_size + sizeof(PodT));
    std::memcpy(out_.data() + old_size, &value_, sizeof(PodT));
}

void appendBytes(std::vector<Byte>& out_, std::span<const Byte> bytes_) {
    if (bytes_.empty()) {
        return;
    }
    const auto old_size = out_.size();
    out_.resize(old_size + bytes_.size());
    std::memcpy(out_.data() + old_size, bytes_.data(), bytes_.size());
}

void padToAlignment(std::vector<Byte>& out_, U64 alignment_) {
    const auto aligned = alignUp(out_.size(), alignment_);
    if (aligned.has_value() && *aligned > out_.size()) {
        out_.resize(static_cast<USize>(*aligned), Byte{0});
    }
}

[[nodiscard]] bool isStandardSectionId(SectionId id_) noexcept {
    switch (id_) {
        case SectionId::Pixels:
        case SectionId::SubresourceTable:
        case SectionId::TileTable:
        case SectionId::ColorProfile:
        case SectionId::ImageStats:
        case SectionId::Thumbnail:
        case SectionId::Metadata:
        case SectionId::Histogram: return true;
        default:                   return false;
    }
}

class StringPoolBuilder {
public:
    [[nodiscard]] StringRef intern(std::string_view text_) {
        if (text_.empty()) {
            return StringRef{0u, 0u};
        }
        const std::string key(text_);
        if (const auto it = offsets.find(key); it != offsets.end()) {
            return StringRef{it->second, static_cast<U32>(text_.size())};
        }
        const U32 offset = static_cast<U32>(pool.size());
        offsets.emplace(key, offset);
        const auto old_size = pool.size();
        pool.resize(old_size + text_.size());
        std::memcpy(pool.data() + old_size, text_.data(), text_.size());
        return StringRef{offset, static_cast<U32>(text_.size())};
    }

    [[nodiscard]] std::span<const Byte> bytes() const noexcept { return pool; }

private:
    std::vector<Byte>                   pool{};
    std::unordered_map<std::string, U32> offsets{};
};

struct BuiltSection {
    SectionId         id{};
    U32               alignment{kSectionAlignment};
    std::vector<Byte> payload{};
};

[[nodiscard]] Result<std::vector<Byte>> serializeColorProfile(const ColorProfileInput& input_) {
    ColorProfileHeader header{};
    header.version                       = kColorProfileVersion;
    header.flags                         = input_.flags;
    header.red_x                         = input_.red_x;
    header.red_y                         = input_.red_y;
    header.green_x                       = input_.green_x;
    header.green_y                       = input_.green_y;
    header.blue_x                        = input_.blue_x;
    header.blue_y                        = input_.blue_y;
    header.white_x                       = input_.white_x;
    header.white_y                       = input_.white_y;
    header.white_point_nits              = input_.white_point_nits;
    header.max_luminance_nits            = input_.max_luminance_nits;
    header.min_luminance_nits            = input_.min_luminance_nits;
    header.max_content_light_level       = input_.max_content_light_level;
    header.max_frame_average_light_level = input_.max_frame_average_light_level;
    header.exposure_ev                   = input_.exposure_ev;

    if (!input_.icc_profile.empty()) {
        if (input_.icc_profile.size() > std::numeric_limits<U32>::max()) {
            return makeError(FormatErrorCode::IntegerOverflow, "ICC profile exceeds 32-bit size");
        }
        header.flags |= ColorProfileFlag::HasIccProfile;
        header.icc_profile_offset = static_cast<U32>(sizeof(ColorProfileHeader));
        header.icc_profile_size   = static_cast<U32>(input_.icc_profile.size());
    }

    std::vector<Byte> out;
    out.reserve(sizeof(ColorProfileHeader) + input_.icc_profile.size());
    appendPod(out, header);
    appendBytes(out, input_.icc_profile);
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeImageStats(
    const ImageStatsInput& input_,
    const ImageDesc& image_
) {
    const U16 expected_channels = channelCount(image_.pixel_format);
    if (input_.channels.size() != expected_channels) {
        return makeError(FormatErrorCode::InvalidArgument, "ImageStats channels size mismatches PixelFormat");
    }

    ImageStatsHeader header     = input_.summary;
    header.version              = kImageStatsVersion;
    header.channel_count        = expected_channels;
    header.reserved0            = 0u;
    header.channel_stats_offset = static_cast<U32>(sizeof(ImageStatsHeader));
    header.reserved1            = 0u;

    std::vector<Byte> out;
    out.reserve(sizeof(ImageStatsHeader) + input_.channels.size() * sizeof(ChannelStats));
    appendPod(out, header);
    for (const auto& stats : input_.channels) {
        appendPod(out, stats);
    }
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeThumbnail(const ThumbnailInput& input_) {
    const U32 bpp = bytesPerPixel(input_.pixel_format);
    if (input_.width == 0u || input_.height == 0u || bpp == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Invalid thumbnail dimensions or PixelFormat");
    }
    const auto tight_row = checkedMul(input_.width, bpp);
    if (!tight_row.has_value() || *tight_row > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Thumbnail row size overflow");
    }
    const U32 row_pitch = input_.row_pitch == 0u ? static_cast<U32>(*tight_row) : input_.row_pitch;
    if (row_pitch < *tight_row) {
        return makeError(FormatErrorCode::InvalidArgument, "Thumbnail row_pitch smaller than width * bpp");
    }
    const auto expected_uncomp = checkedMul(row_pitch, input_.height);
    if (!expected_uncomp.has_value() || *expected_uncomp > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Thumbnail uncompressed size overflow");
    }
    const U32 uncomp_size = input_.uncompressed_size == 0u
        ? static_cast<U32>(*expected_uncomp)
        : input_.uncompressed_size;
    if (uncomp_size != static_cast<U32>(*expected_uncomp)) {
        return makeError(FormatErrorCode::InvalidArgument, "Thumbnail uncompressed_size mismatch");
    }
    if (input_.compression == PixelCompression::None && input_.pixel_bytes.size() != uncomp_size) {
        return makeError(FormatErrorCode::InvalidArgument, "Uncompressed thumbnail byte size mismatch");
    }
    if (input_.pixel_bytes.size() > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Thumbnail payload exceeds 32-bit size");
    }

    ThumbnailHeader header{};
    header.version           = kThumbnailVersion;
    header.width             = input_.width;
    header.height            = input_.height;
    header.row_pitch         = row_pitch;
    header.pixel_format      = input_.pixel_format;
    header.transfer_function = input_.transfer_function;
    header.compression       = input_.compression;
    header.stored_size       = static_cast<U32>(input_.pixel_bytes.size());
    header.uncompressed_size = uncomp_size;
    header.pixel_data_offset = static_cast<U32>(sizeof(ThumbnailHeader));

    std::vector<Byte> out;
    out.reserve(sizeof(ThumbnailHeader) + input_.pixel_bytes.size());
    appendPod(out, header);
    appendBytes(out, input_.pixel_bytes);
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeMetadata(
    const MetadataInput& input_,
    const ImageDesc& image_
) {
    StringPoolBuilder pool;

    std::vector<RegionEntry> regions;
    regions.reserve(input_.regions.size());
    for (const auto& reg_in : input_.regions) {
        const auto rx_end = checkedAdd(reg_in.x, reg_in.width);
        const auto ry_end = checkedAdd(reg_in.y, reg_in.height);
        if (!rx_end.has_value() || !ry_end.has_value() ||
            *rx_end > image_.width || *ry_end > image_.height) {
            return makeError(FormatErrorCode::InvalidArgument, "RegionEntry exceeds image bounds");
        }
        RegionEntry entry{};
        entry.id            = reg_in.id;
        entry.flags         = reg_in.flags;
        entry.x             = reg_in.x;
        entry.y             = reg_in.y;
        entry.width         = reg_in.width;
        entry.height        = reg_in.height;
        entry.pivot_x       = reg_in.pivot_x;
        entry.pivot_y       = reg_in.pivot_y;
        entry.border_left   = reg_in.border_left;
        entry.border_right  = reg_in.border_right;
        entry.border_top    = reg_in.border_top;
        entry.border_bottom = reg_in.border_bottom;
        entry.name          = pool.intern(reg_in.name);
        regions.push_back(entry);
    }

    std::vector<TagEntry> tags;
    tags.reserve(input_.tags.size());
    for (const auto& tag_in : input_.tags) {
        TagEntry entry{};
        entry.key   = pool.intern(tag_in.key);
        entry.value = pool.intern(tag_in.value);
        tags.push_back(entry);
    }

    std::vector<Byte> out(sizeof(MetadataHeader), Byte{0});
    MetadataHeader header{};
    header.version         = kMetadataVersion;
    header.flags           = input_.flags;
    header.dpi_x           = input_.dpi_x;
    header.dpi_y           = input_.dpi_y;
    header.default_pivot_x = input_.default_pivot_x;
    header.default_pivot_y = input_.default_pivot_y;

    if (!regions.empty()) {
        padToAlignment(out, 8u);
        header.regions = TableSpan{static_cast<U32>(out.size()), static_cast<U32>(regions.size())};
        for (const auto& entry : regions) {
            appendPod(out, entry);
        }
    }

    if (!tags.empty()) {
        padToAlignment(out, 8u);
        header.tags = TableSpan{static_cast<U32>(out.size()), static_cast<U32>(tags.size())};
        for (const auto& entry : tags) {
            appendPod(out, entry);
        }
    }

    const auto pool_bytes = pool.bytes();
    if (!pool_bytes.empty()) {
        header.string_pool_offset = static_cast<U32>(out.size());
        header.string_pool_size   = static_cast<U32>(pool_bytes.size());
        appendBytes(out, pool_bytes);
    }

    std::memcpy(out.data(), &header, sizeof(MetadataHeader));
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeHistogram(
    const HistogramInput& input_,
    const ImageDesc& image_
) {
    if (input_.channel_bins.empty() ||
        input_.channel_bins.size() > channelCount(image_.pixel_format) ||
        input_.bin_count == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Invalid HistogramInput channel/bin count");
    }
    if (!std::isfinite(input_.range_min) || !std::isfinite(input_.range_max) ||
        input_.range_min >= input_.range_max) {
        return makeError(FormatErrorCode::InvalidArgument, "Invalid HistogramInput range");
    }
    for (const auto& bins : input_.channel_bins) {
        if (bins.size() != input_.bin_count) {
            return makeError(FormatErrorCode::InvalidArgument, "Histogram channel bin count mismatch");
        }
    }

    HistogramHeader header{};
    header.version       = kHistogramVersion;
    header.flags         = input_.flags;
    header.channel_count = static_cast<U16>(input_.channel_bins.size());
    header.bin_count     = input_.bin_count;
    header.bins_offset   = static_cast<U32>(sizeof(HistogramHeader));
    header.range_min     = input_.range_min;
    header.range_max     = input_.range_max;

    std::vector<Byte> out;
    out.reserve(
        sizeof(HistogramHeader) +
        input_.channel_bins.size() * static_cast<USize>(input_.bin_count) * sizeof(U32)
    );
    appendPod(out, header);
    for (const auto& bins : input_.channel_bins) {
        for (const U32 count : bins) {
            appendPod(out, count);
        }
    }
    return out;
}

} // namespace

Result<MiirBuilder> MiirBuilder::create(MiirHeaderInput header_input_) {
    auto& image = header_input_.image;

    if (image.width == 0u || image.height == 0u || image.depth == 0u ||
        image.array_layers == 0u || image.mip_levels == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Image dimensions and counts must be non-zero");
    }
    if (bytesPerPixel(image.pixel_format) == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Invalid PixelFormat");
    }

    if (image.dimension == ImageDimension::Cube || image.dimension == ImageDimension::CubeArray) {
        image.face_count = 6u;
    } else if (image.face_count == 0u) {
        image.face_count = 1u;
    }

    if (image.storage_layout == StorageLayout::Linear) {
        image.tile_width  = 0u;
        image.tile_height = 0u;
        if (image.row_pitch_alignment == 0u) {
            image.row_pitch_alignment = kDefaultRowPitchAlignment;
        }
        if (image.row_pitch_alignment > kMaxRowPitchAlignment ||
            !isPowerOfTwo(image.row_pitch_alignment)) {
            return makeError(FormatErrorCode::InvalidAlignment, "Invalid row_pitch_alignment");
        }
    } else if (image.storage_layout == StorageLayout::Tiled) {
        if (image.tile_width == 0u) {
            image.tile_width = kDefaultTileDimension;
        }
        if (image.tile_height == 0u) {
            image.tile_height = kDefaultTileDimension;
        }
        if (image.tile_width < kMinTileDimension || image.tile_width > kMaxTileDimension ||
            !isPowerOfTwo(image.tile_width) ||
            image.tile_height < kMinTileDimension || image.tile_height > kMaxTileDimension ||
            !isPowerOfTwo(image.tile_height)) {
            return makeError(FormatErrorCode::InvalidArgument, "Invalid tile dimensions");
        }
    } else {
        return makeError(FormatErrorCode::InvalidArgument, "Unknown StorageLayout");
    }

    if (pixelAlignmentBytes(image.pixel_alignment_log2) == 0u) {
        return makeError(FormatErrorCode::InvalidAlignment, "pixel_alignment_log2 must be in [4, 12]");
    }

    const U32 max_mips = computeMaxMipLevels(image.width, image.height, image.depth);
    if (image.mip_levels > max_mips) {
        return makeError(FormatErrorCode::InvalidArgument, "mip_levels exceeds max mip chain for dimensions");
    }

    const auto total_subr = computeSubresourceCount(
        image.array_layers,
        image.face_count,
        image.mip_levels
    );
    if (!total_subr.has_value() || *total_subr == 0u ||
        *total_subr > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Subresource count overflow");
    }
    image.subresource_count = static_cast<U32>(*total_subr);
    image.reserved          = 0u;

    if (header_input_.source_path.size() > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "source_path exceeds 32-bit length");
    }
    if (header_input_.source_orientation > 8u) {
        return makeError(FormatErrorCode::InvalidArgument, "Invalid EXIF source_orientation (> 8)");
    }

    // Validate dimension invariants cleanly via a synthetic header check.
    MiirBuilder builder;
    builder.header_input = std::move(header_input_);

    const auto& img = builder.header_input.image;
    switch (img.dimension) {
        case ImageDimension::Dim1D:
            if (img.height != 1u || img.depth != 1u || img.array_layers != 1u || img.face_count != 1u) {
                return makeError(FormatErrorCode::InvalidArgument, "Dim1D requires height=1, depth=1, layers=1, faces=1");
            }
            break;
        case ImageDimension::Dim2D:
            if (img.depth != 1u || img.array_layers != 1u || img.face_count != 1u) {
                return makeError(FormatErrorCode::InvalidArgument, "Dim2D requires depth=1, layers=1, faces=1");
            }
            break;
        case ImageDimension::Dim3D:
            if (img.array_layers != 1u || img.face_count != 1u) {
                return makeError(FormatErrorCode::InvalidArgument, "Dim3D requires layers=1, faces=1");
            }
            break;
        case ImageDimension::Cube:
            if (img.width != img.height || img.depth != 1u || img.array_layers != 1u || img.face_count != 6u) {
                return makeError(FormatErrorCode::InvalidArgument, "Cube requires width==height, depth=1, layers=1, faces=6");
            }
            break;
        case ImageDimension::Dim2DArray:
            if (img.depth != 1u || img.face_count != 1u) {
                return makeError(FormatErrorCode::InvalidArgument, "Dim2DArray requires depth=1, faces=1");
            }
            break;
        case ImageDimension::CubeArray:
            if (img.width != img.height || img.depth != 1u || img.face_count != 6u) {
                return makeError(FormatErrorCode::InvalidArgument, "CubeArray requires width==height, depth=1, faces=6");
            }
            break;
        case ImageDimension::Unknown:
        default:
            return makeError(FormatErrorCode::InvalidArgument, "Invalid ImageDimension");
    }

    if (img.storage_layout == StorageLayout::Linear) {
        builder.linear_subresources.resize(img.subresource_count);
    } else {
        builder.tiled_subresources.resize(img.subresource_count);
        const U32 bpp = bytesPerPixel(img.pixel_format);
        for (U32 layer = 0u; layer < img.array_layers; ++layer) {
            for (U16 face = 0u; face < img.face_count; ++face) {
                for (U16 mip = 0u; mip < img.mip_levels; ++mip) {
                    const U32 idx = subresourceIndex(layer, face, mip, img.face_count, img.mip_levels);
                    const auto ext = computeMipExtent(img.width, img.height, img.depth, mip);
                    const U32 tx_count = computeTileGridCount(ext.width, img.tile_width);
                    const U32 ty_count = computeTileGridCount(ext.height, img.tile_height);
                    const auto tiles_2d = checkedMul(tx_count, ty_count);
                    const auto tiles_3d = tiles_2d.has_value()
                        ? checkedMul(*tiles_2d, ext.depth)
                        : std::nullopt;
                    if (!tiles_3d.has_value() || *tiles_3d > std::numeric_limits<U32>::max()) {
                        return makeError(FormatErrorCode::IntegerOverflow, "Tile grid count overflow");
                    }

                    auto& subr   = builder.tiled_subresources[idx];
                    subr.tiles_x = tx_count;
                    subr.tiles_y = ty_count;
                    subr.depth   = ext.depth;
                    subr.tiles.resize(static_cast<USize>(*tiles_3d));

                    U32 local_idx = 0u;
                    for (U32 z = 0u; z < ext.depth; ++z) {
                        for (U32 ty = 0u; ty < ty_count; ++ty) {
                            const U16 valid_h = static_cast<U16>(
                                std::min<U32>(img.tile_height, ext.height - ty * img.tile_height)
                            );
                            for (U32 tx = 0u; tx < tx_count; ++tx) {
                                const U16 valid_w = static_cast<U16>(
                                    std::min<U32>(img.tile_width, ext.width - tx * img.tile_width)
                                );
                                auto& slot             = subr.tiles[local_idx++];
                                slot.tile_x            = static_cast<U16>(tx);
                                slot.tile_y            = static_cast<U16>(ty);
                                slot.valid_width       = valid_w;
                                slot.valid_height      = valid_h;
                                slot.slice_z           = static_cast<U16>(z);
                                slot.uncompressed_size = static_cast<U32>(valid_w) *
                                                         static_cast<U32>(valid_h) * bpp;
                            }
                        }
                    }
                }
            }
        }
    }

    return builder;
}

Result<void> MiirBuilder::setLinearUncompressedSubresource(
    U32 array_layer_,
    U32 face_index_,
    U32 mip_level_,
    std::span<const Byte> raw_pixels_,
    U32 src_row_pitch_,
    U64 src_slice_pitch_
) {
    const auto& img = header_input.image;
    if (img.storage_layout != StorageLayout::Linear) {
        return makeError(FormatErrorCode::FormatMismatch, "Builder is configured for Tiled layout");
    }
    if (array_layer_ >= img.array_layers || face_index_ >= img.face_count || mip_level_ >= img.mip_levels) {
        return makeError(FormatErrorCode::OutOfRange, "Subresource coordinates out of range");
    }

    const auto ext     = computeMipExtent(img.width, img.height, img.depth, mip_level_);
    const U32 bpp      = bytesPerPixel(img.pixel_format);
    const U64 tight_row = static_cast<U64>(ext.width) * static_cast<U64>(bpp);
    const U64 src_row   = src_row_pitch_ == 0u ? tight_row : static_cast<U64>(src_row_pitch_);
    if (src_row < tight_row) {
        return makeError(FormatErrorCode::InvalidArgument, "src_row_pitch smaller than width * bpp");
    }
    const auto min_src_slice = checkedMul(src_row, ext.height);
    if (!min_src_slice.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Source slice pitch overflow");
    }
    const U64 src_slice = src_slice_pitch_ == 0u ? *min_src_slice : src_slice_pitch_;
    if (src_slice < *min_src_slice) {
        return makeError(FormatErrorCode::InvalidArgument, "src_slice_pitch smaller than src_row * height");
    }
    const auto required_src = checkedMul(src_slice, ext.depth);
    if (!required_src.has_value() || raw_pixels_.size() < *required_src) {
        return makeError(FormatErrorCode::BufferTooSmall, "raw_pixels smaller than expected subresource bytes");
    }

    const auto dst_row_opt = computeAlignedRowPitch(ext.width, img.pixel_format, img.row_pitch_alignment);
    if (!dst_row_opt.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Aligned row_pitch overflow");
    }
    const U32 dst_row   = *dst_row_opt;
    const auto dst_slice = checkedMul(dst_row, ext.height);
    const auto dst_total = dst_slice.has_value() ? checkedMul(*dst_slice, ext.depth) : std::nullopt;
    if (!dst_slice.has_value() || !dst_total.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Linear subresource size overflow");
    }

    const U32 idx = subresourceIndex(array_layer_, face_index_, mip_level_, img.face_count, img.mip_levels);
    auto& slot    = linear_subresources[idx];
    slot.populated         = true;
    slot.compression       = PixelCompression::None;
    slot.filter            = PixelFilter::None;
    slot.row_pitch         = dst_row;
    slot.slice_pitch       = *dst_slice;
    slot.uncompressed_size = *dst_total;
    slot.payload.assign(static_cast<USize>(*dst_total), Byte{0});

    for (U32 z = 0u; z < ext.depth; ++z) {
        const U64 src_z_base = static_cast<U64>(z) * src_slice;
        const U64 dst_z_base = static_cast<U64>(z) * (*dst_slice);
        for (U32 y = 0u; y < ext.height; ++y) {
            const U64 src_offset = src_z_base + static_cast<U64>(y) * src_row;
            const U64 dst_offset = dst_z_base + static_cast<U64>(y) * static_cast<U64>(dst_row);
            std::memcpy(
                slot.payload.data() + static_cast<USize>(dst_offset),
                raw_pixels_.data() + static_cast<USize>(src_offset),
                static_cast<USize>(tight_row)
            );
        }
    }

    return {};
}

Result<void> MiirBuilder::setLinearEncodedSubresource(
    U32 array_layer_,
    U32 face_index_,
    U32 mip_level_,
    std::span<const Byte> encoded_bytes_,
    PixelCompression compression_,
    PixelFilter filter_
) {
    const auto& img = header_input.image;
    if (img.storage_layout != StorageLayout::Linear) {
        return makeError(FormatErrorCode::FormatMismatch, "Builder is configured for Tiled layout");
    }
    if (array_layer_ >= img.array_layers || face_index_ >= img.face_count || mip_level_ >= img.mip_levels) {
        return makeError(FormatErrorCode::OutOfRange, "Subresource coordinates out of range");
    }

    const auto ext         = computeMipExtent(img.width, img.height, img.depth, mip_level_);
    const auto dst_row_opt = computeAlignedRowPitch(ext.width, img.pixel_format, img.row_pitch_alignment);
    if (!dst_row_opt.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Aligned row_pitch overflow");
    }
    const U32 dst_row    = *dst_row_opt;
    const auto dst_slice = checkedMul(dst_row, ext.height);
    const auto dst_total = dst_slice.has_value() ? checkedMul(*dst_slice, ext.depth) : std::nullopt;
    if (!dst_slice.has_value() || !dst_total.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Linear subresource size overflow");
    }
    if (compression_ == PixelCompression::None && encoded_bytes_.size() != *dst_total) {
        return makeError(FormatErrorCode::InvalidArgument, "Uncompressed Linear encoded_bytes size mismatch");
    }

    const U32 idx = subresourceIndex(array_layer_, face_index_, mip_level_, img.face_count, img.mip_levels);
    auto& slot    = linear_subresources[idx];
    slot.populated         = true;
    slot.compression       = compression_;
    slot.filter            = filter_;
    slot.row_pitch         = dst_row;
    slot.slice_pitch       = *dst_slice;
    slot.uncompressed_size = *dst_total;
    slot.payload.assign(encoded_bytes_.begin(), encoded_bytes_.end());
    return {};
}

Result<void> MiirBuilder::setTiledUncompressedSubresource(
    U32 array_layer_,
    U32 face_index_,
    U32 mip_level_,
    std::span<const Byte> raw_pixels_,
    U32 src_row_pitch_,
    U64 src_slice_pitch_
) {
    const auto& img = header_input.image;
    if (img.storage_layout != StorageLayout::Tiled) {
        return makeError(FormatErrorCode::FormatMismatch, "Builder is configured for Linear layout");
    }
    if (array_layer_ >= img.array_layers || face_index_ >= img.face_count || mip_level_ >= img.mip_levels) {
        return makeError(FormatErrorCode::OutOfRange, "Subresource coordinates out of range");
    }

    const auto ext      = computeMipExtent(img.width, img.height, img.depth, mip_level_);
    const U32 bpp       = bytesPerPixel(img.pixel_format);
    const U64 tight_row = static_cast<U64>(ext.width) * static_cast<U64>(bpp);
    const U64 src_row   = src_row_pitch_ == 0u ? tight_row : static_cast<U64>(src_row_pitch_);
    if (src_row < tight_row) {
        return makeError(FormatErrorCode::InvalidArgument, "src_row_pitch smaller than width * bpp");
    }
    const auto min_src_slice = checkedMul(src_row, ext.height);
    if (!min_src_slice.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Source slice pitch overflow");
    }
    const U64 src_slice = src_slice_pitch_ == 0u ? *min_src_slice : src_slice_pitch_;
    if (src_slice < *min_src_slice) {
        return makeError(FormatErrorCode::InvalidArgument, "src_slice_pitch smaller than src_row * height");
    }
    const auto required_src = checkedMul(src_slice, ext.depth);
    if (!required_src.has_value() || raw_pixels_.size() < *required_src) {
        return makeError(FormatErrorCode::BufferTooSmall, "raw_pixels smaller than expected subresource bytes");
    }

    const U32 idx = subresourceIndex(array_layer_, face_index_, mip_level_, img.face_count, img.mip_levels);
    auto& subr    = tiled_subresources[idx];

    for (auto& slot : subr.tiles) {
        const U32 x0       = static_cast<U32>(slot.tile_x) * static_cast<U32>(img.tile_width);
        const U32 y0       = static_cast<U32>(slot.tile_y) * static_cast<U32>(img.tile_height);
        const U64 row_copy = static_cast<U64>(slot.valid_width) * static_cast<U64>(bpp);
        slot.populated     = true;
        slot.compression   = PixelCompression::None;
        slot.filter        = PixelFilter::None;
        slot.payload.resize(slot.uncompressed_size);

        const U64 slice_base = static_cast<U64>(slot.slice_z) * src_slice;
        for (U32 dy = 0u; dy < slot.valid_height; ++dy) {
            const U64 src_offset = slice_base +
                                   static_cast<U64>(y0 + dy) * src_row +
                                   static_cast<U64>(x0) * static_cast<U64>(bpp);
            const U64 dst_offset = static_cast<U64>(dy) * row_copy;
            std::memcpy(
                slot.payload.data() + static_cast<USize>(dst_offset),
                raw_pixels_.data() + static_cast<USize>(src_offset),
                static_cast<USize>(row_copy)
            );
        }
    }

    return {};
}

Result<void> MiirBuilder::setTile(
    U32 array_layer_,
    U32 face_index_,
    U32 mip_level_,
    U16 tile_x_,
    U16 tile_y_,
    U16 slice_z_,
    std::span<const Byte> tile_bytes_,
    PixelCompression compression_,
    PixelFilter filter_
) {
    const auto& img = header_input.image;
    if (img.storage_layout != StorageLayout::Tiled) {
        return makeError(FormatErrorCode::FormatMismatch, "Builder is configured for Linear layout");
    }
    if (array_layer_ >= img.array_layers || face_index_ >= img.face_count || mip_level_ >= img.mip_levels) {
        return makeError(FormatErrorCode::OutOfRange, "Subresource coordinates out of range");
    }
    const U32 idx = subresourceIndex(array_layer_, face_index_, mip_level_, img.face_count, img.mip_levels);
    auto& subr    = tiled_subresources[idx];
    if (tile_x_ >= subr.tiles_x || tile_y_ >= subr.tiles_y || slice_z_ >= subr.depth) {
        return makeError(FormatErrorCode::OutOfRange, "Tile coordinates out of range");
    }
    const USize local_idx =
        (static_cast<USize>(slice_z_) * static_cast<USize>(subr.tiles_y) + static_cast<USize>(tile_y_)) *
            static_cast<USize>(subr.tiles_x) +
        static_cast<USize>(tile_x_);
    auto& slot = subr.tiles[local_idx];
    if (compression_ == PixelCompression::None && tile_bytes_.size() != slot.uncompressed_size) {
        return makeError(FormatErrorCode::InvalidArgument, "Uncompressed tile byte size mismatch");
    }
    if (tile_bytes_.size() > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Tile payload exceeds 32-bit size");
    }
    slot.populated   = true;
    slot.compression = compression_;
    slot.filter      = filter_;
    slot.payload.assign(tile_bytes_.begin(), tile_bytes_.end());
    return {};
}

void MiirBuilder::setColorProfile(ColorProfileInput color_profile_) {
    color_profile = std::move(color_profile_);
}

void MiirBuilder::setImageStats(ImageStatsInput stats_) {
    image_stats = std::move(stats_);
}

void MiirBuilder::setThumbnail(ThumbnailInput thumbnail_) {
    thumbnail = std::move(thumbnail_);
}

void MiirBuilder::setMetadata(MetadataInput metadata_) {
    metadata = std::move(metadata_);
}

void MiirBuilder::setHistogram(HistogramInput histogram_) {
    histogram = std::move(histogram_);
}

Result<void> MiirBuilder::addCustomSection(CustomSectionInput section_) {
    if (section_.id == SectionId::Unknown || isStandardSectionId(section_.id)) {
        return makeError(FormatErrorCode::InvalidArgument, "Cannot add unknown or standard section as custom section");
    }
    if (section_.alignment == 0u || !isPowerOfTwo(section_.alignment)) {
        return makeError(FormatErrorCode::InvalidAlignment, "Custom section alignment must be a power of two");
    }
    for (const auto& existing : custom_sections) {
        if (existing.id == section_.id) {
            return makeError(FormatErrorCode::DuplicateSection, "Duplicate custom section ID");
        }
    }
    custom_sections.push_back(std::move(section_));
    return {};
}

Result<std::vector<Byte>> MiirBuilder::build() const {
    const auto& img = header_input.image;

    std::vector<Byte> pixl_bytes;
    std::vector<Byte> subr_bytes;
    std::vector<Byte> ttbl_bytes;

    SubresourceTableHeader subr_header{};
    subr_header.version           = kSubresourceTableVersion;
    subr_header.subresource_count = img.subresource_count;
    appendPod(subr_bytes, subr_header);

    bool any_compressed        = false;
    U64 total_uncompressed_sum = 0u;

    if (img.storage_layout == StorageLayout::Linear) {
        for (U32 layer = 0u; layer < img.array_layers; ++layer) {
            for (U16 face = 0u; face < img.face_count; ++face) {
                for (U16 mip = 0u; mip < img.mip_levels; ++mip) {
                    const U32 idx  = subresourceIndex(layer, face, mip, img.face_count, img.mip_levels);
                    const auto& sr = linear_subresources[idx];
                    if (!sr.populated) {
                        return makeError(FormatErrorCode::InvalidArgument, "Not all linear subresources are populated");
                    }
                    const auto ext = computeMipExtent(img.width, img.height, img.depth, mip);

                    // Align each subresource inside PIXL to at least 16B for clean SIMD/typed mapping.
                    if (sr.compression == PixelCompression::None) {
                        padToAlignment(pixl_bytes, std::max<U32>(16u, img.row_pitch_alignment));
                    } else {
                        any_compressed = true;
                        padToAlignment(pixl_bytes, 16u);
                    }

                    const U64 rel_offset = pixl_bytes.size();
                    appendBytes(pixl_bytes, sr.payload);

                    SubresourceDesc desc{};
                    desc.mip_level         = mip;
                    desc.face_index        = face;
                    desc.array_layer       = layer;
                    desc.width             = ext.width;
                    desc.height            = ext.height;
                    desc.depth             = ext.depth;
                    desc.row_pitch         = sr.row_pitch;
                    desc.slice_pitch       = sr.slice_pitch;
                    desc.pixel_offset      = rel_offset;
                    desc.stored_size       = sr.payload.size();
                    desc.uncompressed_size = sr.uncompressed_size;
                    desc.first_tile_index  = 0u;
                    desc.tile_count        = 0u;
                    desc.crc32c            = computeCrc32c(sr.payload);
                    desc.compression       = sr.compression;
                    desc.filter            = sr.filter;
                    desc.flags             = SubresourceFlag::None;
                    if (sr.compression != PixelCompression::None) {
                        desc.flags |= SubresourceFlag::Compressed;
                    }
                    if (sr.filter != PixelFilter::None) {
                        desc.flags |= SubresourceFlag::Filtered;
                    }
                    appendPod(subr_bytes, desc);

                    const auto next_sum = checkedAdd(total_uncompressed_sum, desc.uncompressed_size);
                    if (!next_sum.has_value()) {
                        return makeError(FormatErrorCode::IntegerOverflow, "total_uncompressed_bytes overflow");
                    }
                    total_uncompressed_sum = *next_sum;
                }
            }
        }
    } else {
        U32 total_tiles = 0u;
        for (const auto& subr : tiled_subresources) {
            const auto next_tiles = checkedAdd(total_tiles, subr.tiles.size());
            if (!next_tiles.has_value() || *next_tiles > std::numeric_limits<U32>::max()) {
                return makeError(FormatErrorCode::IntegerOverflow, "Total tile count overflow");
            }
            total_tiles = static_cast<U32>(*next_tiles);
        }

        TileTableHeader ttbl_header{};
        ttbl_header.version          = kTileTableVersion;
        ttbl_header.tile_width       = img.tile_width;
        ttbl_header.tile_height      = img.tile_height;
        ttbl_header.total_tile_count = total_tiles;
        appendPod(ttbl_bytes, ttbl_header);

        const U32 bpp   = bytesPerPixel(img.pixel_format);
        U32 tile_cursor = 0u;
        for (U32 layer = 0u; layer < img.array_layers; ++layer) {
            for (U16 face = 0u; face < img.face_count; ++face) {
                for (U16 mip = 0u; mip < img.mip_levels; ++mip) {
                    const U32 idx    = subresourceIndex(layer, face, mip, img.face_count, img.mip_levels);
                    const auto& subr = tiled_subresources[idx];
                    const auto ext   = computeMipExtent(img.width, img.height, img.depth, mip);

                    U64 subr_stored_sum = 0u;
                    bool subr_has_comp  = false;
                    bool subr_has_filt  = false;

                    for (const auto& tile : subr.tiles) {
                        if (!tile.populated) {
                            return makeError(FormatErrorCode::InvalidArgument, "Not all tiles are populated");
                        }
                        if (tile.compression != PixelCompression::None) {
                            any_compressed = true;
                            subr_has_comp  = true;
                        }
                        if (tile.filter != PixelFilter::None) {
                            subr_has_filt = true;
                        }

                        padToAlignment(pixl_bytes, 16u);
                        const U64 rel_offset = pixl_bytes.size();
                        appendBytes(pixl_bytes, tile.payload);

                        TileEntry entry{};
                        entry.pixel_offset      = rel_offset;
                        entry.stored_size       = static_cast<U32>(tile.payload.size());
                        entry.uncompressed_size = tile.uncompressed_size;
                        entry.tile_x            = tile.tile_x;
                        entry.tile_y            = tile.tile_y;
                        entry.valid_width       = tile.valid_width;
                        entry.valid_height      = tile.valid_height;
                        entry.slice_z           = tile.slice_z;
                        entry.compression       = tile.compression;
                        entry.filter            = tile.filter;
                        entry.crc32c            = computeCrc32c(tile.payload);
                        appendPod(ttbl_bytes, entry);

                        subr_stored_sum += entry.stored_size;
                    }

                    const U64 subr_uncomp = static_cast<U64>(ext.width) *
                                            static_cast<U64>(ext.height) *
                                            static_cast<U64>(ext.depth) *
                                            static_cast<U64>(bpp);

                    SubresourceDesc desc{};
                    desc.mip_level         = mip;
                    desc.face_index        = face;
                    desc.array_layer       = layer;
                    desc.width             = ext.width;
                    desc.height            = ext.height;
                    desc.depth             = ext.depth;
                    desc.row_pitch         = 0u;
                    desc.slice_pitch       = 0u;
                    desc.pixel_offset      = 0u;
                    desc.stored_size       = subr_stored_sum;
                    desc.uncompressed_size = subr_uncomp;
                    desc.first_tile_index  = tile_cursor;
                    desc.tile_count        = static_cast<U32>(subr.tiles.size());
                    desc.crc32c            = 0u;
                    desc.compression       = subr_has_comp ? img.default_compression : PixelCompression::None;
                    desc.filter            = subr_has_filt ? img.default_filter : PixelFilter::None;
                    desc.flags             = SubresourceFlag::Tiled;
                    if (subr_has_comp) {
                        desc.flags |= SubresourceFlag::Compressed;
                    }
                    if (subr_has_filt) {
                        desc.flags |= SubresourceFlag::Filtered;
                    }
                    appendPod(subr_bytes, desc);

                    tile_cursor += desc.tile_count;
                    const auto next_sum = checkedAdd(total_uncompressed_sum, subr_uncomp);
                    if (!next_sum.has_value()) {
                        return makeError(FormatErrorCode::IntegerOverflow, "total_uncompressed_bytes overflow");
                    }
                    total_uncompressed_sum = *next_sum;
                }
            }
        }
    }

    // Front-load small index/metadata/preview sections before PIXL so asset browsers
    // and cookers can inspect header + tables + stats + thumbnail in a single prefix read!
    std::vector<BuiltSection> sections;
    sections.push_back(BuiltSection{SectionId::SubresourceTable, kSectionAlignment, std::move(subr_bytes)});
    if (img.storage_layout == StorageLayout::Tiled) {
        sections.push_back(BuiltSection{SectionId::TileTable, kSectionAlignment, std::move(ttbl_bytes)});
    }
    if (color_profile.has_value()) {
        auto bytes = serializeColorProfile(*color_profile);
        if (!bytes.has_value()) {
            return std::unexpected(bytes.error());
        }
        sections.push_back(BuiltSection{SectionId::ColorProfile, kSectionAlignment, std::move(*bytes)});
    }
    if (image_stats.has_value()) {
        auto bytes = serializeImageStats(*image_stats, img);
        if (!bytes.has_value()) {
            return std::unexpected(bytes.error());
        }
        sections.push_back(BuiltSection{SectionId::ImageStats, kSectionAlignment, std::move(*bytes)});
    }
    if (metadata.has_value()) {
        auto bytes = serializeMetadata(*metadata, img);
        if (!bytes.has_value()) {
            return std::unexpected(bytes.error());
        }
        sections.push_back(BuiltSection{SectionId::Metadata, kSectionAlignment, std::move(*bytes)});
    }
    if (histogram.has_value()) {
        auto bytes = serializeHistogram(*histogram, img);
        if (!bytes.has_value()) {
            return std::unexpected(bytes.error());
        }
        sections.push_back(BuiltSection{SectionId::Histogram, kSectionAlignment, std::move(*bytes)});
    }
    if (thumbnail.has_value()) {
        auto bytes = serializeThumbnail(*thumbnail);
        if (!bytes.has_value()) {
            return std::unexpected(bytes.error());
        }
        sections.push_back(BuiltSection{SectionId::Thumbnail, kSectionAlignment, std::move(*bytes)});
    }
    for (const auto& custom : custom_sections) {
        sections.push_back(BuiltSection{custom.id, custom.alignment, custom.payload});
    }

    const U32 pixl_alignment = pixelAlignmentBytes(img.pixel_alignment_log2);
    sections.push_back(BuiltSection{SectionId::Pixels, pixl_alignment, std::move(pixl_bytes)});

    // Assemble file:
    // [0..255]     FileHeader
    // [256..]      source_path (UTF-8)
    // [8B aligned] SectionTable (section_count * 40B)
    // [aligned]    Sections (SUBR, [TTBL], [COLR], [STAT], [META], [HIST], [THMB], [custom...], PIXL)
    std::vector<Byte> out(kHeaderSize, Byte{0});

    if (!header_input.source_path.empty()) {
        const auto* ptr = reinterpret_cast<const Byte*>(header_input.source_path.data());
        appendBytes(out, std::span<const Byte>(ptr, header_input.source_path.size()));
    }

    padToAlignment(out, kTableAlignment);
    const U64 section_table_offset = out.size();
    const USize section_table_bytes = sections.size() * sizeof(SectionEntry);
    out.resize(out.size() + section_table_bytes, Byte{0});

    std::vector<SectionEntry> entries;
    entries.reserve(sections.size());
    for (const auto& sec : sections) {
        padToAlignment(out, sec.alignment);
        const U64 sec_offset = out.size();
        appendBytes(out, sec.payload);

        SectionEntry entry{};
        entry.id        = sec.id;
        entry.flags     = SectionFlag::None;
        entry.offset    = sec_offset;
        entry.size      = sec.payload.size();
        entry.crc32c    = computeCrc32c(sec.payload);
        entry.alignment = sec.alignment;
        entry.reserved  = 0u;
        entries.push_back(entry);
    }

    for (USize i = 0u; i < entries.size(); ++i) {
        const U64 entry_offset = section_table_offset + static_cast<U64>(i) * sizeof(SectionEntry);
        std::memcpy(out.data() + static_cast<USize>(entry_offset), &entries[i], sizeof(SectionEntry));
    }

    FileHeader header{};
    header.magic                = kMagic;
    header.format_major         = kFormatMajor;
    header.format_minor         = kFormatMinor;
    header.header_size          = kHeaderSize;
    header.flags                = HeaderFlag::Complete;
    if (img.mip_levels > 1u) {
        header.flags |= HeaderFlag::HasMipChain;
    }
    if (img.storage_layout == StorageLayout::Tiled) {
        header.flags |= HeaderFlag::TiledStorage;
    }
    if (any_compressed) {
        header.flags |= HeaderFlag::CompressedPixels;
    }
    if (thumbnail.has_value()) {
        header.flags |= HeaderFlag::HasThumbnail;
    }
    if (color_profile.has_value()) {
        header.flags |= HeaderFlag::HasColorProfile;
    }
    header.importer_version     = header_input.importer_version;
    header.analysis_version     = header_input.analysis_version;
    header.source_codec         = header_input.source_codec;
    header.source_bit_depth     = header_input.source_bit_depth;
    header.source_channel_count = header_input.source_channel_count;
    header.file_size            = out.size();
    header.section_table_offset = section_table_offset;
    header.section_count        = static_cast<U32>(entries.size());
    header.source_orientation   = header_input.source_orientation;
    header.source_file_size     = header_input.source_file_size;
    header.source_content_hash  = header_input.source_content_hash;
    header.cache_key            = header_input.cache_key;
    header.source_path_offset   = header_input.source_path.empty() ? 0u : kSourcePathOffset;
    header.source_path_size     = static_cast<U32>(header_input.source_path.size());
    header.image                = img;
    header.image.total_uncompressed_bytes = total_uncompressed_sum;
    header.header_crc32c        = computeHeaderCrc32c(header);

    std::memcpy(out.data(), &header, sizeof(FileHeader));

    // Self-verify output container before returning.
    auto check = validateContainer(out);
    if (!check.has_value()) {
        return std::unexpected(check.error());
    }

    return out;
}

} // namespace Melosyne::Format::Miir

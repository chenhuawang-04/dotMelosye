#include "MelosyneFormat/Miir/Validation.hpp"

#include "MelosyneFormat/Core/Binary.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace Melosyne::Format::Miir {
namespace {

struct ByteRange {
    U64 begin{0u};
    U64 end{0u};
};

[[nodiscard]] bool isAllZero(std::span<const U8> bytes_) noexcept {
    return std::all_of(bytes_.begin(), bytes_.end(), [](U8 value_) noexcept { return value_ == 0u; });
}

[[nodiscard]] bool isValidPixelCompression(PixelCompression value_) noexcept {
    switch (value_) {
        case PixelCompression::None:
        case PixelCompression::Lz4:
        case PixelCompression::Zstd: return true;
        default:                     return false;
    }
}

[[nodiscard]] bool isValidPixelFilter(PixelFilter value_) noexcept {
    switch (value_) {
        case PixelFilter::None:
        case PixelFilter::Sub:
        case PixelFilter::Up:
        case PixelFilter::Average:
        case PixelFilter::Paeth:
        case PixelFilter::ByteShuffle:
        case PixelFilter::DeltaByteShuffle: return true;
        default:                            return false;
    }
}

[[nodiscard]] bool isValidColorPrimaries(ColorPrimaries value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(ColorPrimaries::Custom);
}

[[nodiscard]] bool isValidTransferFunction(TransferFunction value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(TransferFunction::CustomGamma);
}

[[nodiscard]] bool isValidAlphaMode(AlphaMode value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(AlphaMode::ChannelData);
}

[[nodiscard]] bool isValidPixelSemantic(PixelSemantic value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(PixelSemantic::DataMask);
}

[[nodiscard]] bool isValidNormalConvention(NormalConvention value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(NormalConvention::DirectXMinusY);
}

[[nodiscard]] bool isKnownSectionId(SectionId id_) noexcept {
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

[[nodiscard]] Result<void> validateNonOverlappingRanges(
    std::vector<ByteRange>& ranges_,
    FormatErrorCode overlap_code_,
    std::string_view message_
) {
    std::sort(ranges_.begin(), ranges_.end(), [](const ByteRange& lhs_, const ByteRange& rhs_) noexcept {
        if (lhs_.begin != rhs_.begin) {
            return lhs_.begin < rhs_.begin;
        }
        return lhs_.end < rhs_.end;
    });
    for (USize i = 1u; i < ranges_.size(); ++i) {
        if (ranges_[i].begin < ranges_[i - 1u].end) {
            return makeError(overlap_code_, message_);
        }
    }
    return {};
}

[[nodiscard]] Result<void> validateStringRef(StringRef ref_, U32 pool_size_) {
    const auto end = checkedAdd(ref_.offset, ref_.length);
    if (!end.has_value() || *end > pool_size_) {
        return makeError(FormatErrorCode::CorruptedSection, "StringRef exceeds string pool bounds");
    }
    return {};
}

[[nodiscard]] Result<void> validateImageDesc(
    const ImageDesc& image_,
    HeaderFlag header_flags_,
    const ValidationOptions& options_
) {
    if (options_.strict_zero_reserved && image_.reserved != 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "Non-zero reserved field in ImageDesc");
    }

    if (image_.width == 0u || image_.height == 0u || image_.depth == 0u ||
        image_.array_layers == 0u || image_.mip_levels == 0u || image_.face_count == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "Image dimensions and counts must be non-zero");
    }

    if (bytesPerPixel(image_.pixel_format) == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "Invalid or unknown PixelFormat");
    }

    switch (image_.dimension) {
        case ImageDimension::Dim1D:
            if (image_.height != 1u || image_.depth != 1u || image_.array_layers != 1u || image_.face_count != 1u) {
                return makeError(FormatErrorCode::InvalidHeader, "Dim1D requires height=1, depth=1, layers=1, faces=1");
            }
            break;
        case ImageDimension::Dim2D:
            if (image_.depth != 1u || image_.array_layers != 1u || image_.face_count != 1u) {
                return makeError(FormatErrorCode::InvalidHeader, "Dim2D requires depth=1, layers=1, faces=1");
            }
            break;
        case ImageDimension::Dim3D:
            if (image_.array_layers != 1u || image_.face_count != 1u) {
                return makeError(FormatErrorCode::InvalidHeader, "Dim3D requires layers=1, faces=1");
            }
            break;
        case ImageDimension::Cube:
            if (image_.width != image_.height || image_.depth != 1u || image_.array_layers != 1u || image_.face_count != 6u) {
                return makeError(FormatErrorCode::InvalidHeader, "Cube requires width==height, depth=1, layers=1, faces=6");
            }
            break;
        case ImageDimension::Dim2DArray:
            if (image_.depth != 1u || image_.face_count != 1u) {
                return makeError(FormatErrorCode::InvalidHeader, "Dim2DArray requires depth=1, faces=1");
            }
            break;
        case ImageDimension::CubeArray:
            if (image_.width != image_.height || image_.depth != 1u || image_.face_count != 6u) {
                return makeError(FormatErrorCode::InvalidHeader, "CubeArray requires width==height, depth=1, faces=6");
            }
            break;
        case ImageDimension::Unknown:
        default:
            return makeError(FormatErrorCode::InvalidHeader, "Invalid ImageDimension");
    }

    const U32 max_mips = computeMaxMipLevels(image_.width, image_.height, image_.depth);
    if (image_.mip_levels > max_mips) {
        return makeError(FormatErrorCode::InvalidHeader, "mip_levels exceeds maximum possible mip chain");
    }

    const auto expected_subr = computeSubresourceCount(
        image_.array_layers,
        image_.face_count,
        image_.mip_levels
    );
    if (!expected_subr.has_value() || *expected_subr == 0u ||
        *expected_subr > std::numeric_limits<U32>::max() ||
        image_.subresource_count != static_cast<U32>(*expected_subr)) {
        return makeError(FormatErrorCode::InvalidHeader, "subresource_count mismatch");
    }

    if (pixelAlignmentBytes(image_.pixel_alignment_log2) == 0u) {
        return makeError(FormatErrorCode::InvalidAlignment, "pixel_alignment_log2 out of supported range [4, 12]");
    }

    if (!isValidColorPrimaries(image_.color_primaries) ||
        !isValidTransferFunction(image_.transfer_function) ||
        !isValidAlphaMode(image_.alpha_mode) ||
        !isValidPixelSemantic(image_.pixel_semantic) ||
        !isValidNormalConvention(image_.normal_convention) ||
        !isValidPixelCompression(image_.default_compression) ||
        !isValidPixelFilter(image_.default_filter)) {
        return makeError(FormatErrorCode::InvalidHeader, "Invalid enum value in ImageDesc");
    }

    if (image_.transfer_function == TransferFunction::CustomGamma &&
        (!std::isfinite(image_.custom_gamma) || image_.custom_gamma <= 0.0f)) {
        return makeError(FormatErrorCode::InvalidHeader, "CustomGamma requires finite positive custom_gamma");
    }

    if (image_.storage_layout == StorageLayout::Linear) {
        if (hasFlag(header_flags_, HeaderFlag::TiledStorage)) {
            return makeError(FormatErrorCode::InvalidHeader, "HeaderFlag::TiledStorage set for Linear storage_layout");
        }
        if (image_.tile_width != 0u || image_.tile_height != 0u) {
            return makeError(FormatErrorCode::InvalidHeader, "Linear storage_layout requires tile_width=0 and tile_height=0");
        }
        if (image_.row_pitch_alignment == 0u ||
            image_.row_pitch_alignment > kMaxRowPitchAlignment ||
            !isPowerOfTwo(image_.row_pitch_alignment)) {
            return makeError(FormatErrorCode::InvalidAlignment, "Invalid row_pitch_alignment");
        }
    } else if (image_.storage_layout == StorageLayout::Tiled) {
        if (!hasFlag(header_flags_, HeaderFlag::TiledStorage)) {
            return makeError(FormatErrorCode::InvalidHeader, "HeaderFlag::TiledStorage missing for Tiled storage_layout");
        }
        if (image_.tile_width < kMinTileDimension || image_.tile_width > kMaxTileDimension ||
            !isPowerOfTwo(image_.tile_width) ||
            image_.tile_height < kMinTileDimension || image_.tile_height > kMaxTileDimension ||
            !isPowerOfTwo(image_.tile_height)) {
            return makeError(FormatErrorCode::InvalidHeader, "Invalid Tiled tile_width/tile_height");
        }
    } else {
        return makeError(FormatErrorCode::InvalidHeader, "Unknown StorageLayout");
    }

    return {};
}

[[nodiscard]] Result<void> validateColorProfileSection(
    std::span<const Byte> section_bytes_,
    const ValidationOptions& options_
) {
    auto header = readPod<ColorProfileHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "COLR section smaller than ColorProfileHeader");
    }
    if (header->version != kColorProfileVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported COLR section version");
    }
    if (options_.strict_zero_reserved && (header->reserved[0] != 0u || header->reserved[1] != 0u)) {
        return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in COLR");
    }
    if (header->icc_profile_size > 0u) {
        if (header->icc_profile_offset < sizeof(ColorProfileHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "COLR icc_profile_offset overlaps header");
        }
        const auto icc_end = checkedAdd(header->icc_profile_offset, header->icc_profile_size);
        if (!icc_end.has_value() || *icc_end > section_bytes_.size()) {
            return makeError(FormatErrorCode::CorruptedSection, "COLR icc_profile exceeds section bounds");
        }
    }
    return {};
}

[[nodiscard]] Result<void> validateImageStatsSection(
    std::span<const Byte> section_bytes_,
    const ImageDesc& image_,
    const ValidationOptions& options_
) {
    auto header = readPod<ImageStatsHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "STAT section smaller than ImageStatsHeader");
    }
    if (header->version != kImageStatsVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported STAT section version");
    }
    if (options_.strict_zero_reserved && (header->reserved0 != 0u || header->reserved1 != 0u)) {
        return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in STAT");
    }
    if (header->channel_count != channelCount(image_.pixel_format)) {
        return makeError(FormatErrorCode::CorruptedSection, "STAT channel_count mismatches PixelFormat");
    }
    if (header->channel_stats_offset < sizeof(ImageStatsHeader) ||
        !isAligned(header->channel_stats_offset, 8u)) {
        return makeError(FormatErrorCode::CorruptedSection, "Invalid STAT channel_stats_offset");
    }
    const auto table_bytes = checkedMul(header->channel_count, sizeof(ChannelStats));
    if (!table_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "STAT table size overflow");
    }
    const auto table_end = checkedAdd(header->channel_stats_offset, *table_bytes);
    if (!table_end.has_value() || *table_end > section_bytes_.size()) {
        return makeError(FormatErrorCode::CorruptedSection, "STAT channel stats exceed section bounds");
    }
    if (hasFlag(header->flags, ImageStatsFlag::HasOpaqueBounds)) {
        const auto bx_end = checkedAdd(header->opaque_bounds_x, header->opaque_bounds_width);
        const auto by_end = checkedAdd(header->opaque_bounds_y, header->opaque_bounds_height);
        if (!bx_end.has_value() || !by_end.has_value() ||
            *bx_end > image_.width || *by_end > image_.height) {
            return makeError(FormatErrorCode::CorruptedSection, "STAT opaque bounds exceed image dimensions");
        }
    }
    return {};
}

[[nodiscard]] Result<void> validateThumbnailSection(std::span<const Byte> section_bytes_) {
    auto header = readPod<ThumbnailHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "THMB section smaller than ThumbnailHeader");
    }
    if (header->version != kThumbnailVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported THMB section version");
    }
    const U32 bpp = bytesPerPixel(header->pixel_format);
    if (header->width == 0u || header->height == 0u || bpp == 0u) {
        return makeError(FormatErrorCode::CorruptedSection, "Invalid THMB dimensions or PixelFormat");
    }
    if (!isValidTransferFunction(header->transfer_function) ||
        !isValidPixelCompression(header->compression)) {
        return makeError(FormatErrorCode::CorruptedSection, "Invalid THMB transfer function or compression");
    }
    const auto min_row_bytes = checkedMul(header->width, bpp);
    if (!min_row_bytes.has_value() || header->row_pitch < *min_row_bytes) {
        return makeError(FormatErrorCode::CorruptedSection, "THMB row_pitch smaller than width * bpp");
    }
    const auto expected_uncompressed = checkedMul(header->row_pitch, header->height);
    if (!expected_uncompressed.has_value() ||
        header->uncompressed_size != *expected_uncompressed) {
        return makeError(FormatErrorCode::CorruptedSection, "THMB uncompressed_size mismatch");
    }
    if (header->compression == PixelCompression::None &&
        header->stored_size != header->uncompressed_size) {
        return makeError(FormatErrorCode::CorruptedSection, "Uncompressed THMB stored_size mismatch");
    }
    if (header->pixel_data_offset < sizeof(ThumbnailHeader)) {
        return makeError(FormatErrorCode::CorruptedSection, "THMB pixel_data_offset overlaps header");
    }
    const auto data_end = checkedAdd(header->pixel_data_offset, header->stored_size);
    if (!data_end.has_value() || *data_end > section_bytes_.size()) {
        return makeError(FormatErrorCode::CorruptedSection, "THMB pixel data exceeds section bounds");
    }
    return {};
}

[[nodiscard]] Result<void> validateMetadataSection(
    std::span<const Byte> section_bytes_,
    const ImageDesc& image_,
    const ValidationOptions& options_
) {
    auto header = readPod<MetadataHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "META section smaller than MetadataHeader");
    }
    if (header->version != kMetadataVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported META section version");
    }
    if (options_.strict_zero_reserved) {
        for (const U32 word : header->reserved) {
            if (word != 0u) {
                return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in META");
            }
        }
    }

    std::vector<ByteRange> ranges;
    ranges.push_back(ByteRange{0u, sizeof(MetadataHeader)});

    const auto validate_span = [&](TableSpan span_, U64 elem_size_) -> Result<void> {
        if (span_.count == 0u) {
            return {};
        }
        const auto byte_size = checkedMul(span_.count, elem_size_);
        if (!byte_size.has_value()) {
            return makeError(FormatErrorCode::IntegerOverflow, "META sub-table size overflow");
        }
        const auto end = checkedAdd(span_.offset, *byte_size);
        if (!end.has_value() || *end > section_bytes_.size() || span_.offset < sizeof(MetadataHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "META sub-table out of bounds");
        }
        ranges.push_back(ByteRange{span_.offset, *end});
        return {};
    };

    if (auto status = validate_span(header->regions, sizeof(RegionEntry)); !status.has_value()) {
        return status;
    }
    if (auto status = validate_span(header->tags, sizeof(TagEntry)); !status.has_value()) {
        return status;
    }
    if (header->string_pool_size > 0u) {
        const auto pool_end = checkedAdd(header->string_pool_offset, header->string_pool_size);
        if (!pool_end.has_value() || *pool_end > section_bytes_.size() ||
            header->string_pool_offset < sizeof(MetadataHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "META string pool out of bounds");
        }
        ranges.push_back(ByteRange{header->string_pool_offset, *pool_end});
    }

    if (auto status = validateNonOverlappingRanges(
            ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping sub-tables inside META section"
        );
        !status.has_value()) {
        return status;
    }

    for (U32 i = 0u; i < header->regions.count; ++i) {
        const U64 offset = static_cast<U64>(header->regions.offset) +
                           static_cast<U64>(i) * sizeof(RegionEntry);
        auto entry = readPod<RegionEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        const auto rx_end = checkedAdd(entry->x, entry->width);
        const auto ry_end = checkedAdd(entry->y, entry->height);
        if (!rx_end.has_value() || !ry_end.has_value() ||
            *rx_end > image_.width || *ry_end > image_.height) {
            return makeError(FormatErrorCode::CorruptedSection, "META RegionEntry exceeds image bounds");
        }
        if (auto status = validateStringRef(entry->name, header->string_pool_size); !status.has_value()) {
            return status;
        }
    }

    for (U32 i = 0u; i < header->tags.count; ++i) {
        const U64 offset = static_cast<U64>(header->tags.offset) +
                           static_cast<U64>(i) * sizeof(TagEntry);
        auto entry = readPod<TagEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (auto status = validateStringRef(entry->key, header->string_pool_size); !status.has_value()) {
            return status;
        }
        if (auto status = validateStringRef(entry->value, header->string_pool_size); !status.has_value()) {
            return status;
        }
    }

    return {};
}

[[nodiscard]] Result<void> validateHistogramSection(
    std::span<const Byte> section_bytes_,
    const ImageDesc& image_,
    const ValidationOptions& options_
) {
    auto header = readPod<HistogramHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "HIST section smaller than HistogramHeader");
    }
    if (header->version != kHistogramVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported HIST section version");
    }
    if (options_.strict_zero_reserved && (header->reserved[0] != 0u || header->reserved[1] != 0u)) {
        return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in HIST");
    }
    if (header->channel_count == 0u || header->channel_count > channelCount(image_.pixel_format) ||
        header->bin_count == 0u) {
        return makeError(FormatErrorCode::CorruptedSection, "Invalid HIST channel_count or bin_count");
    }
    if (!std::isfinite(header->range_min) || !std::isfinite(header->range_max) ||
        header->range_min >= header->range_max) {
        return makeError(FormatErrorCode::CorruptedSection, "Invalid HIST range_min/range_max");
    }
    if (header->bins_offset < sizeof(HistogramHeader) || !isAligned(header->bins_offset, 4u)) {
        return makeError(FormatErrorCode::CorruptedSection, "Invalid HIST bins_offset");
    }
    const auto total_bins = checkedMul(header->channel_count, header->bin_count);
    const auto bin_bytes  = total_bins.has_value() ? checkedMul(*total_bins, sizeof(U32)) : std::nullopt;
    if (!bin_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "HIST bin array size overflow");
    }
    const auto end = checkedAdd(header->bins_offset, *bin_bytes);
    if (!end.has_value() || *end > section_bytes_.size()) {
        return makeError(FormatErrorCode::CorruptedSection, "HIST bins exceed section bounds");
    }
    return {};
}

} // namespace

Result<FileHeader> validateHeaderPrefix(
    std::span<const Byte> prefix_bytes_,
    const ValidationOptions& options_
) {
    auto header = readPod<FileHeader>(prefix_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::BufferTooSmall, "Buffer smaller than 256-byte MIIR FileHeader");
    }

    if (header->magic != kMagic) {
        return makeError(FormatErrorCode::InvalidMagic, "Invalid MIIR magic");
    }
    if (header->format_major != kFormatMajor) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported MIIR major version");
    }
    if (header->header_size != kHeaderSize) {
        return makeError(FormatErrorCode::InvalidHeader, "Unexpected MIIR header_size");
    }
    if (options_.verify_complete_flag && !hasFlag(header->flags, HeaderFlag::Complete)) {
        return makeError(FormatErrorCode::IncompleteFile, "MIIR Complete flag is not set");
    }
    if (options_.verify_header_crc32c) {
        const U32 actual_crc = computeHeaderCrc32c(*header);
        if (actual_crc != header->header_crc32c) {
            return makeError(FormatErrorCode::ChecksumMismatch, "MIIR header CRC-32C mismatch");
        }
    }
    if (options_.strict_zero_reserved) {
        if (!isAllZero(header->reserved_pad) || !isAllZero(header->reserved)) {
            return makeError(FormatErrorCode::InvalidHeader, "Non-zero reserved bytes in MIIR FileHeader");
        }
    }
    if (header->source_orientation > 8u) {
        return makeError(FormatErrorCode::InvalidHeader, "Invalid EXIF source_orientation (> 8)");
    }

    if (auto status = validateImageDesc(header->image, header->flags, options_); !status.has_value()) {
        return std::unexpected(status.error());
    }

    if (header->file_size < kHeaderSize) {
        return makeError(FormatErrorCode::InvalidHeader, "file_size smaller than FileHeader");
    }

    if (header->source_path_size > 0u) {
        if (header->source_path_offset != kSourcePathOffset) {
            return makeError(FormatErrorCode::InvalidHeader, "source_path_offset must be 0x0100");
        }
        const auto path_end = checkedAdd(header->source_path_offset, header->source_path_size);
        if (!path_end.has_value() || *path_end > header->file_size) {
            return makeError(FormatErrorCode::InvalidHeader, "source_path exceeds file_size");
        }
    }

    if (header->section_count < 2u) {
        return makeError(FormatErrorCode::InvalidSectionTable, "MIIR requires at least PIXL and SUBR sections");
    }
    if (!isAligned(header->section_table_offset, kTableAlignment) ||
        header->section_table_offset < kHeaderSize) {
        return makeError(FormatErrorCode::InvalidAlignment, "section_table_offset misaligned or inside FileHeader");
    }
    const auto table_bytes = checkedMul(header->section_count, sizeof(SectionEntry));
    if (!table_bytes.has_value()) {
        return makeError(FormatErrorCode::IntegerOverflow, "SectionTable size overflow");
    }
    const auto table_end = checkedAdd(header->section_table_offset, *table_bytes);
    if (!table_end.has_value() || *table_end > header->file_size) {
        return makeError(FormatErrorCode::InvalidSectionTable, "SectionTable exceeds file_size");
    }

    return *header;
}

Result<FileHeader> validateContainer(
    std::span<const Byte> file_bytes_,
    const ValidationOptions& options_
) {
    auto header = validateHeaderPrefix(file_bytes_, options_);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }

    if (file_bytes_.size() != header->file_size) {
        return makeError(FormatErrorCode::InvalidHeader, "Buffer size does not match header.file_size");
    }

    std::vector<ByteRange> occupied_ranges;
    occupied_ranges.reserve(static_cast<USize>(header->section_count) + 3u);
    occupied_ranges.push_back(ByteRange{0u, kHeaderSize});

    if (header->source_path_size > 0u) {
        occupied_ranges.push_back(ByteRange{
            header->source_path_offset,
            header->source_path_offset + header->source_path_size,
        });
    }

    const U64 section_table_size = static_cast<U64>(header->section_count) * sizeof(SectionEntry);
    occupied_ranges.push_back(ByteRange{
        header->section_table_offset,
        header->section_table_offset + section_table_size,
    });

    std::vector<SectionEntry> sections;
    sections.reserve(header->section_count);

    auto find_section = [&sections](SectionId id_) noexcept -> const SectionEntry* {
        for (const auto& entry : sections) {
            if (entry.id == id_) {
                return &entry;
            }
        }
        return nullptr;
    };

    for (U32 i = 0u; i < header->section_count; ++i) {
        const U64 entry_offset = header->section_table_offset +
                                 static_cast<U64>(i) * sizeof(SectionEntry);
        auto entry = readPod<SectionEntry>(file_bytes_, entry_offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (options_.strict_zero_reserved && entry->reserved != 0u) {
            return makeError(FormatErrorCode::InvalidSectionTable, "Non-zero reserved field in SectionEntry");
        }
        if (entry->id == SectionId::Unknown) {
            return makeError(FormatErrorCode::InvalidSectionTable, "SectionId::Unknown is not allowed");
        }
        if (!options_.allow_unknown_sections && !isKnownSectionId(entry->id)) {
            return makeError(FormatErrorCode::UnexpectedSection, "Unknown section encountered");
        }
        if (find_section(entry->id) != nullptr) {
            return makeError(FormatErrorCode::DuplicateSection, "Duplicate section ID in SectionTable");
        }
        if (entry->alignment == 0u || !isPowerOfTwo(entry->alignment)) {
            return makeError(FormatErrorCode::InvalidAlignment, "Section alignment is not a power of two");
        }
        if (!isAligned(entry->offset, entry->alignment)) {
            return makeError(FormatErrorCode::InvalidAlignment, "Section offset violates declared alignment");
        }
        auto section_span = sliceBytes(file_bytes_, entry->offset, entry->size);
        if (!section_span.has_value()) {
            return makeError(FormatErrorCode::InvalidSectionTable, "Section exceeds file bounds");
        }
        if (options_.verify_section_crc32c) {
            const U32 actual_crc = computeCrc32c(*section_span);
            if (actual_crc != entry->crc32c) {
                return makeError(FormatErrorCode::ChecksumMismatch, "Section CRC-32C mismatch");
            }
        }
        if (entry->size > 0u) {
            occupied_ranges.push_back(ByteRange{entry->offset, entry->offset + entry->size});
        }
        sections.push_back(*entry);
    }

    if (auto status = validateNonOverlappingRanges(
            occupied_ranges,
            FormatErrorCode::OverlappingSections,
            "Overlapping regions in MIIR container"
        );
        !status.has_value()) {
        return std::unexpected(status.error());
    }

    const SectionEntry* pixl_entry = find_section(SectionId::Pixels);
    const SectionEntry* subr_entry = find_section(SectionId::SubresourceTable);
    const SectionEntry* ttbl_entry = find_section(SectionId::TileTable);
    if (pixl_entry == nullptr || subr_entry == nullptr) {
        return makeError(FormatErrorCode::MissingRequiredSection, "MIIR requires PIXL and SUBR sections");
    }

    const U32 req_pixel_align = pixelAlignmentBytes(header->image.pixel_alignment_log2);
    if (!isAligned(pixl_entry->offset, req_pixel_align)) {
        return makeError(FormatErrorCode::InvalidAlignment, "PIXL section offset violates pixel_alignment_log2");
    }

    if (header->image.storage_layout == StorageLayout::Tiled) {
        if (ttbl_entry == nullptr) {
            return makeError(FormatErrorCode::MissingRequiredSection, "Tiled MIIR requires TTBL section");
        }
    } else if (ttbl_entry != nullptr) {
        return makeError(FormatErrorCode::UnexpectedSection, "Linear MIIR must not contain TTBL section");
    }

    const auto pixl_bytes = *sliceBytes(file_bytes_, pixl_entry->offset, pixl_entry->size);
    const auto subr_bytes = *sliceBytes(file_bytes_, subr_entry->offset, subr_entry->size);

    auto subr_header = readPod<SubresourceTableHeader>(subr_bytes, 0u);
    if (!subr_header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "SUBR section smaller than header");
    }
    if (subr_header->version != kSubresourceTableVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported SUBR section version");
    }
    if (options_.strict_zero_reserved && subr_header->reserved != 0u) {
        return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in SUBR header");
    }
    if (subr_header->subresource_count != header->image.subresource_count) {
        return makeError(FormatErrorCode::CorruptedSection, "SUBR subresource_count mismatches header");
    }
    const auto expected_subr_size = checkedAdd(
        sizeof(SubresourceTableHeader),
        static_cast<U64>(subr_header->subresource_count) * sizeof(SubresourceDesc)
    );
    if (!expected_subr_size.has_value() || subr_bytes.size() != *expected_subr_size) {
        return makeError(FormatErrorCode::CorruptedSection, "SUBR section size mismatch");
    }

    const U32 bpp = bytesPerPixel(header->image.pixel_format);
    U64 total_uncompressed_sum = 0u;
    std::vector<ByteRange> pixel_ranges;
    std::vector<SubresourceDesc> subr_descs;
    subr_descs.reserve(subr_header->subresource_count);

    U32 expected_tile_cursor = 0u;
    for (U32 layer = 0u; layer < header->image.array_layers; ++layer) {
        for (U16 face = 0u; face < header->image.face_count; ++face) {
            for (U16 mip = 0u; mip < header->image.mip_levels; ++mip) {
                const U32 index = subresourceIndex(
                    layer,
                    face,
                    mip,
                    header->image.face_count,
                    header->image.mip_levels
                );
                const U64 desc_offset = sizeof(SubresourceTableHeader) +
                                        static_cast<U64>(index) * sizeof(SubresourceDesc);
                auto desc = readPod<SubresourceDesc>(subr_bytes, desc_offset);
                if (!desc.has_value()) {
                    return std::unexpected(desc.error());
                }
                const auto extent = computeMipExtent(
                    header->image.width,
                    header->image.height,
                    header->image.depth,
                    mip
                );
                if (desc->array_layer != layer || desc->face_index != face || desc->mip_level != mip ||
                    desc->width != extent.width || desc->height != extent.height || desc->depth != extent.depth) {
                    return makeError(FormatErrorCode::CorruptedSection, "SUBR entry coordinates or extent mismatch");
                }
                if (!isValidPixelCompression(desc->compression) || !isValidPixelFilter(desc->filter)) {
                    return makeError(FormatErrorCode::CorruptedSection, "Invalid compression or filter in SUBR");
                }

                if (header->image.storage_layout == StorageLayout::Linear) {
                    if (desc->first_tile_index != 0u || desc->tile_count != 0u) {
                        return makeError(FormatErrorCode::CorruptedSection, "Linear SUBR must have zero tile indices");
                    }
                    const auto expected_pitch = computeAlignedRowPitch(
                        desc->width,
                        header->image.pixel_format,
                        header->image.row_pitch_alignment
                    );
                    if (!expected_pitch.has_value() || desc->row_pitch != *expected_pitch) {
                        return makeError(FormatErrorCode::CorruptedSection, "Linear SUBR row_pitch mismatch");
                    }
                    const auto expected_slice = checkedMul(desc->row_pitch, desc->height);
                    const auto expected_uncomp = expected_slice.has_value()
                        ? checkedMul(*expected_slice, desc->depth)
                        : std::nullopt;
                    if (!expected_slice.has_value() || !expected_uncomp.has_value() ||
                        desc->slice_pitch != *expected_slice ||
                        desc->uncompressed_size != *expected_uncomp) {
                        return makeError(FormatErrorCode::CorruptedSection, "Linear SUBR slice_pitch or uncompressed_size mismatch");
                    }
                    if (desc->compression == PixelCompression::None &&
                        desc->stored_size != desc->uncompressed_size) {
                        return makeError(FormatErrorCode::CorruptedSection, "Uncompressed Linear SUBR stored_size mismatch");
                    }
                    auto payload_span = sliceBytes(pixl_bytes, desc->pixel_offset, desc->stored_size);
                    if (!payload_span.has_value()) {
                        return makeError(FormatErrorCode::CorruptedSection, "Linear SUBR payload exceeds PIXL bounds");
                    }
                    if (options_.verify_pixel_crc32c) {
                        const U32 actual_crc = computeCrc32c(*payload_span);
                        if (actual_crc != desc->crc32c) {
                            return makeError(FormatErrorCode::ChecksumMismatch, "Linear SUBR payload CRC-32C mismatch");
                        }
                    }
                    if (desc->stored_size > 0u) {
                        pixel_ranges.push_back(ByteRange{
                            desc->pixel_offset,
                            desc->pixel_offset + desc->stored_size,
                        });
                    }
                } else {
                    if (desc->row_pitch != 0u || desc->slice_pitch != 0u || desc->pixel_offset != 0u) {
                        return makeError(FormatErrorCode::CorruptedSection, "Tiled SUBR must have zero linear pitches/offset");
                    }
                    const auto tight_row = checkedMul(desc->width, bpp);
                    const auto tight_slice = tight_row.has_value() ? checkedMul(*tight_row, desc->height) : std::nullopt;
                    const auto tight_total = tight_slice.has_value() ? checkedMul(*tight_slice, desc->depth) : std::nullopt;
                    if (!tight_total.has_value() || desc->uncompressed_size != *tight_total) {
                        return makeError(FormatErrorCode::CorruptedSection, "Tiled SUBR uncompressed_size mismatch");
                    }
                    const U32 tiles_x = computeTileGridCount(desc->width, header->image.tile_width);
                    const U32 tiles_y = computeTileGridCount(desc->height, header->image.tile_height);
                    const auto tiles_2d = checkedMul(tiles_x, tiles_y);
                    const auto tiles_3d = tiles_2d.has_value() ? checkedMul(*tiles_2d, desc->depth) : std::nullopt;
                    if (!tiles_3d.has_value() || *tiles_3d > std::numeric_limits<U32>::max() ||
                        desc->tile_count != static_cast<U32>(*tiles_3d) ||
                        desc->first_tile_index != expected_tile_cursor) {
                        return makeError(FormatErrorCode::CorruptedSection, "Tiled SUBR tile count or start index mismatch");
                    }
                    const auto next_cursor = checkedAdd(expected_tile_cursor, desc->tile_count);
                    if (!next_cursor.has_value() || *next_cursor > std::numeric_limits<U32>::max()) {
                        return makeError(FormatErrorCode::IntegerOverflow, "Total tile count overflow");
                    }
                    expected_tile_cursor = static_cast<U32>(*next_cursor);
                }

                const auto next_sum = checkedAdd(total_uncompressed_sum, desc->uncompressed_size);
                if (!next_sum.has_value()) {
                    return makeError(FormatErrorCode::IntegerOverflow, "total_uncompressed_bytes overflow");
                }
                total_uncompressed_sum = *next_sum;
                subr_descs.push_back(*desc);
            }
        }
    }

    if (total_uncompressed_sum != header->image.total_uncompressed_bytes) {
        return makeError(FormatErrorCode::CorruptedSection, "Header total_uncompressed_bytes mismatches SUBR sum");
    }

    if (ttbl_entry != nullptr) {
        const auto ttbl_bytes = *sliceBytes(file_bytes_, ttbl_entry->offset, ttbl_entry->size);
        auto ttbl_header = readPod<TileTableHeader>(ttbl_bytes, 0u);
        if (!ttbl_header.has_value()) {
            return makeError(FormatErrorCode::CorruptedSection, "TTBL section smaller than header");
        }
        if (ttbl_header->version != kTileTableVersion) {
            return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported TTBL version");
        }
        if (options_.strict_zero_reserved && ttbl_header->reserved != 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in TTBL header");
        }
        if (ttbl_header->tile_width != header->image.tile_width ||
            ttbl_header->tile_height != header->image.tile_height ||
            ttbl_header->total_tile_count != expected_tile_cursor) {
            return makeError(FormatErrorCode::CorruptedSection, "TTBL header mismatches image tile parameters");
        }
        const auto expected_ttbl_size = checkedAdd(
            sizeof(TileTableHeader),
            static_cast<U64>(ttbl_header->total_tile_count) * sizeof(TileEntry)
        );
        if (!expected_ttbl_size.has_value() || ttbl_bytes.size() != *expected_ttbl_size) {
            return makeError(FormatErrorCode::CorruptedSection, "TTBL section size mismatch");
        }

        pixel_ranges.reserve(ttbl_header->total_tile_count);

        for (const auto& subr : subr_descs) {
            const U32 tiles_x = computeTileGridCount(subr.width, header->image.tile_width);
            const U32 tiles_y = computeTileGridCount(subr.height, header->image.tile_height);
            U64 subr_stored_sum = 0u;
            U32 local_tile_idx  = 0u;

            for (U32 z = 0u; z < subr.depth; ++z) {
                for (U32 ty = 0u; ty < tiles_y; ++ty) {
                    const U32 rem_h = subr.height - ty * header->image.tile_height;
                    const U16 expected_h = static_cast<U16>(
                        std::min<U32>(header->image.tile_height, rem_h)
                    );
                    for (U32 tx = 0u; tx < tiles_x; ++tx) {
                        const U32 rem_w = subr.width - tx * header->image.tile_width;
                        const U16 expected_w = static_cast<U16>(
                            std::min<U32>(header->image.tile_width, rem_w)
                        );
                        const U32 global_tile_idx = subr.first_tile_index + local_tile_idx;
                        const U64 entry_offset = sizeof(TileTableHeader) +
                                                 static_cast<U64>(global_tile_idx) * sizeof(TileEntry);
                        auto tile = readPod<TileEntry>(ttbl_bytes, entry_offset);
                        if (!tile.has_value()) {
                            return std::unexpected(tile.error());
                        }
                        if (tile->tile_x != tx || tile->tile_y != ty || tile->slice_z != z ||
                            tile->valid_width != expected_w || tile->valid_height != expected_h) {
                            return makeError(FormatErrorCode::CorruptedSection, "TTBL entry coordinates or valid extent mismatch");
                        }
                        if (!isValidPixelCompression(tile->compression) || !isValidPixelFilter(tile->filter)) {
                            return makeError(FormatErrorCode::CorruptedSection, "Invalid compression or filter in TTBL");
                        }
                        const U64 expected_uncomp = static_cast<U64>(expected_w) *
                                                    static_cast<U64>(expected_h) *
                                                    static_cast<U64>(bpp);
                        if (tile->uncompressed_size != expected_uncomp) {
                            return makeError(FormatErrorCode::CorruptedSection, "TTBL uncompressed_size mismatch");
                        }
                        if (tile->compression == PixelCompression::None &&
                            tile->stored_size != tile->uncompressed_size) {
                            return makeError(FormatErrorCode::CorruptedSection, "Uncompressed TTBL stored_size mismatch");
                        }
                        auto tile_span = sliceBytes(pixl_bytes, tile->pixel_offset, tile->stored_size);
                        if (!tile_span.has_value()) {
                            return makeError(FormatErrorCode::CorruptedSection, "TTBL tile payload exceeds PIXL bounds");
                        }
                        if (options_.verify_pixel_crc32c) {
                            const U32 actual_crc = computeCrc32c(*tile_span);
                            if (actual_crc != tile->crc32c) {
                                return makeError(FormatErrorCode::ChecksumMismatch, "TTBL tile payload CRC-32C mismatch");
                            }
                        }
                        if (tile->stored_size > 0u) {
                            pixel_ranges.push_back(ByteRange{
                                tile->pixel_offset,
                                tile->pixel_offset + tile->stored_size,
                            });
                        }
                        const auto next_stored = checkedAdd(subr_stored_sum, tile->stored_size);
                        if (!next_stored.has_value()) {
                            return makeError(FormatErrorCode::IntegerOverflow, "Tiled stored_size overflow");
                        }
                        subr_stored_sum = *next_stored;
                        ++local_tile_idx;
                    }
                }
            }

            if (subr_stored_sum != subr.stored_size) {
                return makeError(FormatErrorCode::CorruptedSection, "Tiled SUBR stored_size mismatches TTBL sum");
            }
        }
    }

    if (auto status = validateNonOverlappingRanges(
            pixel_ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping pixel payloads inside PIXL section"
        );
        !status.has_value()) {
        return std::unexpected(status.error());
    }

    if (const auto* colr = find_section(SectionId::ColorProfile); colr != nullptr) {
        const auto bytes = *sliceBytes(file_bytes_, colr->offset, colr->size);
        if (auto status = validateColorProfileSection(bytes, options_); !status.has_value()) {
            return std::unexpected(status.error());
        }
    }
    if (const auto* stat = find_section(SectionId::ImageStats); stat != nullptr) {
        const auto bytes = *sliceBytes(file_bytes_, stat->offset, stat->size);
        if (auto status = validateImageStatsSection(bytes, header->image, options_); !status.has_value()) {
            return std::unexpected(status.error());
        }
    }
    if (const auto* thmb = find_section(SectionId::Thumbnail); thmb != nullptr) {
        const auto bytes = *sliceBytes(file_bytes_, thmb->offset, thmb->size);
        if (auto status = validateThumbnailSection(bytes); !status.has_value()) {
            return std::unexpected(status.error());
        }
    }
    if (const auto* meta = find_section(SectionId::Metadata); meta != nullptr) {
        const auto bytes = *sliceBytes(file_bytes_, meta->offset, meta->size);
        if (auto status = validateMetadataSection(bytes, header->image, options_); !status.has_value()) {
            return std::unexpected(status.error());
        }
    }
    if (const auto* hist = find_section(SectionId::Histogram); hist != nullptr) {
        const auto bytes = *sliceBytes(file_bytes_, hist->offset, hist->size);
        if (auto status = validateHistogramSection(bytes, header->image, options_); !status.has_value()) {
            return std::unexpected(status.error());
        }
    }

    return *header;
}

} // namespace Melosyne::Format::Miir

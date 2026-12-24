#include "MelosyneFormat/Mmir/Validation.hpp"

#include "MelosyneFormat/Core/Binary.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace Melosyne::Format::Mmir {
namespace {

struct ByteRange {
    U64 begin{0u};
    U64 end{0u};
};

[[nodiscard]] bool isAllZero(std::span<const U8> bytes_) noexcept {
    return std::all_of(bytes_.begin(), bytes_.end(), [](U8 value_) noexcept { return value_ == 0u; });
}

[[nodiscard]] bool isValidBlendMode(BlendMode2D value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(BlendMode2D::Erase);
}

[[nodiscard]] bool isValidLoopMode(LoopMode value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(LoopMode::PingPongReverse);
}

[[nodiscard]] bool isValidBoxShape(BoxShape2D value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(BoxShape2D::Point);
}

[[nodiscard]] bool isValidBoxCategory(BoxCategory2D value_) noexcept {
    return std::to_underlying(value_) <= std::to_underlying(BoxCategory2D::Socket);
}

[[nodiscard]] bool isValidOrigin(CoordinateOrigin2D value_) noexcept {
    return value_ == CoordinateOrigin2D::TopLeftYDown ||
           value_ == CoordinateOrigin2D::BottomLeftYUp;
}

[[nodiscard]] bool isKnownSectionId(SectionId id_) noexcept {
    switch (id_) {
        case SectionId::AtlasRefs:
        case SectionId::Clips:
        case SectionId::Layers:
        case SectionId::Frames:
        case SectionId::CollisionBoxes:
        case SectionId::Events:
        case SectionId::MotionStats:
        case SectionId::Metadata: return true;
        case SectionId::Unknown:
        default:                  return false;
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

[[nodiscard]] Result<void> validateSpriteAnimDesc(
    const SpriteAnimDesc& anim_,
    HeaderFlag flags_,
    const ValidationOptions& options_
) {
    if (options_.strict_zero_reserved && (anim_.reserved0 != 0u || anim_.reserved1 != 0u)) {
        return makeError(FormatErrorCode::InvalidHeader, "Non-zero reserved field in SpriteAnimDesc");
    }
    if (anim_.canvas_width == 0u || anim_.canvas_height == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "Canvas width and height must be non-zero");
    }
    if (!std::isfinite(anim_.pixels_per_unit) || anim_.pixels_per_unit <= 0.0f) {
        return makeError(FormatErrorCode::InvalidHeader, "pixels_per_unit must be finite and positive");
    }
    if (!std::isfinite(anim_.default_pivot_x) || !std::isfinite(anim_.default_pivot_y)) {
        return makeError(FormatErrorCode::InvalidHeader, "Default pivot must be finite");
    }
    if (anim_.tick_rate_num == 0u || anim_.tick_rate_den == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "Rational tick rate must be non-zero");
    }
    if (anim_.frame_count == 0u || anim_.layer_count == 0u ||
        anim_.clip_count == 0u || anim_.atlas_count == 0u ||
        anim_.total_duration_ticks == 0u) {
        return makeError(FormatErrorCode::InvalidHeader, "Animation counts and duration must be non-zero");
    }
    if (!isValidOrigin(anim_.origin)) {
        return makeError(FormatErrorCode::InvalidHeader, "Invalid CoordinateOrigin2D");
    }
    if (sectionAlignmentBytes(anim_.section_alignment_log2) == 0u) {
        return makeError(FormatErrorCode::InvalidAlignment, "section_alignment_log2 must be in [4, 12]");
    }
    if (hasFlag(flags_, HeaderFlag::UniformFrameDuration)) {
        if (anim_.default_frame_duration_ticks == 0u) {
            return makeError(FormatErrorCode::InvalidHeader, "UniformFrameDuration requires non-zero default_frame_duration_ticks");
        }
        const auto expected_total = checkedMul(anim_.frame_count, anim_.default_frame_duration_ticks);
        if (!expected_total.has_value() || *expected_total != anim_.total_duration_ticks) {
            return makeError(FormatErrorCode::InvalidHeader, "UniformFrameDuration total_duration_ticks mismatch");
        }
    }
    if (hasFlag(flags_, HeaderFlag::HasMultiLayer) && anim_.layer_count <= 1u) {
        return makeError(FormatErrorCode::InvalidHeader, "HasMultiLayer set with layer_count <= 1");
    }
    return {};
}

[[nodiscard]] Result<U32> validateAtlasSection(
    std::span<const Byte> section_bytes_,
    const SpriteAnimDesc& anim_,
    const ValidationOptions& options_
) {
    auto header = readPod<AtlasSectionHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "ATLS section smaller than header");
    }
    if (header->version != kAtlasSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported ATLS section version");
    }
    if (options_.strict_zero_reserved && header->reserved != 0u) {
        return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in ATLS header");
    }
    if (header->atlas_count != anim_.atlas_count || header->atlas_count == 0u) {
        return makeError(FormatErrorCode::CorruptedSection, "ATLS atlas_count mismatches header");
    }

    std::vector<ByteRange> ranges;
    ranges.push_back(ByteRange{0u, sizeof(AtlasSectionHeader)});

    const auto atlases_bytes = checkedMul(header->atlas_count, sizeof(AtlasSourceEntry));
    const auto atlases_end   = atlases_bytes.has_value()
        ? checkedAdd(header->atlases_offset, *atlases_bytes)
        : std::nullopt;
    if (!atlases_end.has_value() || *atlases_end > section_bytes_.size() ||
        header->atlases_offset < sizeof(AtlasSectionHeader)) {
        return makeError(FormatErrorCode::CorruptedSection, "ATLS atlases table out of bounds");
    }
    ranges.push_back(ByteRange{header->atlases_offset, *atlases_end});

    if (header->region_count > 0u) {
        const auto regions_bytes = checkedMul(header->region_count, sizeof(SpriteRegionEntry));
        const auto regions_end   = regions_bytes.has_value()
            ? checkedAdd(header->regions_offset, *regions_bytes)
            : std::nullopt;
        if (!regions_end.has_value() || *regions_end > section_bytes_.size() ||
            header->regions_offset < sizeof(AtlasSectionHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "ATLS regions table out of bounds");
        }
        ranges.push_back(ByteRange{header->regions_offset, *regions_end});
    }

    if (header->string_pool_size > 0u) {
        const auto pool_end = checkedAdd(header->string_pool_offset, header->string_pool_size);
        if (!pool_end.has_value() || *pool_end > section_bytes_.size() ||
            header->string_pool_offset < sizeof(AtlasSectionHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "ATLS string pool out of bounds");
        }
        ranges.push_back(ByteRange{header->string_pool_offset, *pool_end});
    }

    if (auto status = validateNonOverlappingRanges(
            ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping sub-tables inside ATLS section"
        );
        !status.has_value()) {
        return std::unexpected(status.error());
    }

    std::vector<AtlasSourceEntry> atlases;
    atlases.reserve(header->atlas_count);
    for (U32 i = 0u; i < header->atlas_count; ++i) {
        const U64 offset = static_cast<U64>(header->atlases_offset) +
                           static_cast<U64>(i) * sizeof(AtlasSourceEntry);
        auto entry = readPod<AtlasSourceEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (entry->atlas_width == 0u || entry->atlas_height == 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "AtlasSourceEntry dimensions must be non-zero");
        }
        if (auto st = validateStringRef(entry->path, header->string_pool_size); !st.has_value()) {
            return std::unexpected(st.error());
        }
        if (auto st = validateStringRef(entry->name, header->string_pool_size); !st.has_value()) {
            return std::unexpected(st.error());
        }
        atlases.push_back(*entry);
    }

    for (U32 i = 0u; i < header->region_count; ++i) {
        const U64 offset = static_cast<U64>(header->regions_offset) +
                           static_cast<U64>(i) * sizeof(SpriteRegionEntry);
        auto entry = readPod<SpriteRegionEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (options_.strict_zero_reserved &&
            (entry->reserved0 != 0u || entry->reserved1 != 0u || entry->reserved2 != 0u)) {
            return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in SpriteRegionEntry");
        }
        if (entry->atlas_index >= atlases.size()) {
            return makeError(FormatErrorCode::CorruptedSection, "SpriteRegionEntry atlas_index out of range");
        }
        const auto& atlas = atlases[entry->atlas_index];
        const auto rx_end = checkedAdd(entry->source_rect.x, entry->source_rect.width);
        const auto ry_end = checkedAdd(entry->source_rect.y, entry->source_rect.height);
        if (!rx_end.has_value() || !ry_end.has_value() ||
            entry->source_rect.width == 0u || entry->source_rect.height == 0u ||
            *rx_end > atlas.atlas_width || *ry_end > atlas.atlas_height) {
            return makeError(FormatErrorCode::CorruptedSection, "SpriteRegionEntry source_rect exceeds atlas bounds");
        }
        if (entry->untrimmed_width == 0u || entry->untrimmed_height == 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "SpriteRegionEntry untrimmed dimensions must be non-zero");
        }
        if (auto st = validateStringRef(entry->name, header->string_pool_size); !st.has_value()) {
            return std::unexpected(st.error());
        }
    }

    return header->region_count;
}

[[nodiscard]] Result<void> validateLayerSection(
    std::span<const Byte> section_bytes_,
    const SpriteAnimDesc& anim_,
    const ValidationOptions& options_
) {
    auto header = readPod<LayerSectionHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "LAYR section smaller than header");
    }
    if (header->version != kLayerSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported LAYR section version");
    }
    if (options_.strict_zero_reserved) {
        for (const U32 word : header->reserved) {
            if (word != 0u) {
                return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in LAYR header");
            }
        }
    }
    if (header->layer_count != anim_.layer_count) {
        return makeError(FormatErrorCode::CorruptedSection, "LAYR layer_count mismatches header");
    }

    std::vector<ByteRange> ranges;
    ranges.push_back(ByteRange{0u, sizeof(LayerSectionHeader)});

    const auto layers_bytes = checkedMul(header->layer_count, sizeof(LayerEntry));
    const auto layers_end   = layers_bytes.has_value()
        ? checkedAdd(header->layers_offset, *layers_bytes)
        : std::nullopt;
    if (!layers_end.has_value() || *layers_end > section_bytes_.size() ||
        header->layers_offset < sizeof(LayerSectionHeader)) {
        return makeError(FormatErrorCode::CorruptedSection, "LAYR layers table out of bounds");
    }
    ranges.push_back(ByteRange{header->layers_offset, *layers_end});

    if (header->string_pool_size > 0u) {
        const auto pool_end = checkedAdd(header->string_pool_offset, header->string_pool_size);
        if (!pool_end.has_value() || *pool_end > section_bytes_.size() ||
            header->string_pool_offset < sizeof(LayerSectionHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "LAYR string pool out of bounds");
        }
        ranges.push_back(ByteRange{header->string_pool_offset, *pool_end});
    }

    if (auto status = validateNonOverlappingRanges(
            ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping sub-tables inside LAYR section"
        );
        !status.has_value()) {
        return status;
    }

    for (U32 i = 0u; i < header->layer_count; ++i) {
        const U64 offset = static_cast<U64>(header->layers_offset) +
                           static_cast<U64>(i) * sizeof(LayerEntry);
        auto entry = readPod<LayerEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (options_.strict_zero_reserved && (entry->reserved0 != 0u || entry->reserved1 != 0u)) {
            return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in LayerEntry");
        }
        if (entry->parent_layer_index != kNoParentLayer &&
            (entry->parent_layer_index < 0 || static_cast<U32>(entry->parent_layer_index) >= i)) {
            return makeError(FormatErrorCode::CorruptedSection, "LayerEntry parent_layer_index violates topological order");
        }
        if (!isValidBlendMode(entry->blend_mode)) {
            return makeError(FormatErrorCode::CorruptedSection, "Invalid LayerEntry blend_mode");
        }
        if (auto st = validateStringRef(entry->name, header->string_pool_size); !st.has_value()) {
            return st;
        }
        if (auto st = validateStringRef(entry->user_tag, header->string_pool_size); !st.has_value()) {
            return st;
        }
    }

    return {};
}

[[nodiscard]] Result<std::vector<FrameEntry>> validateFrameSection(
    std::span<const Byte> section_bytes_,
    const SpriteAnimDesc& anim_,
    HeaderFlag header_flags_,
    U32 region_count_,
    const ValidationOptions& options_
) {
    auto header = readPod<FrameSectionHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "FRMS section smaller than header");
    }
    if (header->version != kFrameSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported FRMS section version");
    }
    if (options_.strict_zero_reserved) {
        for (const U32 word : header->reserved) {
            if (word != 0u) {
                return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in FRMS header");
            }
        }
    }
    if (header->frame_count != anim_.frame_count || header->cel_count != anim_.cel_count) {
        return makeError(FormatErrorCode::CorruptedSection, "FRMS counts mismatch header");
    }

    std::vector<ByteRange> ranges;
    ranges.push_back(ByteRange{0u, sizeof(FrameSectionHeader)});

    const auto frames_bytes = checkedMul(header->frame_count, sizeof(FrameEntry));
    const auto frames_end   = frames_bytes.has_value()
        ? checkedAdd(header->frames_offset, *frames_bytes)
        : std::nullopt;
    if (!frames_end.has_value() || *frames_end > section_bytes_.size() ||
        header->frames_offset < sizeof(FrameSectionHeader) ||
        !isAligned(header->frames_offset, 8u)) {
        return makeError(FormatErrorCode::CorruptedSection, "FRMS frames table out of bounds or misaligned");
    }
    ranges.push_back(ByteRange{header->frames_offset, *frames_end});

    if (header->cel_count > 0u) {
        const auto cels_bytes = checkedMul(header->cel_count, sizeof(CelEntry));
        const auto cels_end   = cels_bytes.has_value()
            ? checkedAdd(header->cels_offset, *cels_bytes)
            : std::nullopt;
        if (!cels_end.has_value() || *cels_end > section_bytes_.size() ||
            header->cels_offset < sizeof(FrameSectionHeader) ||
            !isAligned(header->cels_offset, 8u)) {
            return makeError(FormatErrorCode::CorruptedSection, "FRMS cels table out of bounds or misaligned");
        }
        ranges.push_back(ByteRange{header->cels_offset, *cels_end});
    }

    if (auto status = validateNonOverlappingRanges(
            ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping sub-tables inside FRMS section"
        );
        !status.has_value()) {
        return std::unexpected(status.error());
    }

    std::vector<FrameEntry> frames;
    frames.reserve(header->frame_count);

    U64 expected_tick     = 0u;
    U32 expected_cel_base = 0u;
    const bool uniform    = hasFlag(header_flags_, HeaderFlag::UniformFrameDuration);

    for (U32 i = 0u; i < header->frame_count; ++i) {
        const U64 offset = static_cast<U64>(header->frames_offset) +
                           static_cast<U64>(i) * sizeof(FrameEntry);
        auto entry = readPod<FrameEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (entry->duration_ticks == 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "FrameEntry duration_ticks must be >= 1");
        }
        if (entry->start_tick != expected_tick) {
            return makeError(FormatErrorCode::CorruptedSection, "FrameEntry start_tick prefix sum mismatch");
        }
        if (uniform && entry->duration_ticks != anim_.default_frame_duration_ticks) {
            return makeError(FormatErrorCode::CorruptedSection, "FrameEntry duration violates UniformFrameDuration");
        }
        if (entry->first_cel_index != expected_cel_base) {
            return makeError(FormatErrorCode::CorruptedSection, "FrameEntry cel span is not contiguous");
        }
        if (!std::isfinite(entry->root_delta_x) || !std::isfinite(entry->root_delta_y)) {
            return makeError(FormatErrorCode::CorruptedSection, "FrameEntry root delta is non-finite");
        }
        if (entry->linked_source_frame != kNoLinkedFrame &&
            entry->linked_source_frame >= header->frame_count) {
            return makeError(FormatErrorCode::CorruptedSection, "FrameEntry linked_source_frame out of range");
        }

        const auto next_tick = checkedAdd(expected_tick, entry->duration_ticks);
        const auto next_cel  = checkedAdd(expected_cel_base, entry->cel_count);
        if (!next_tick.has_value() || !next_cel.has_value() || *next_cel > header->cel_count) {
            return makeError(FormatErrorCode::CorruptedSection, "FrameEntry tick or cel index overflow");
        }
        expected_tick     = *next_tick;
        expected_cel_base = static_cast<U32>(*next_cel);
        frames.push_back(*entry);
    }

    if (expected_tick != anim_.total_duration_ticks) {
        return makeError(FormatErrorCode::CorruptedSection, "Sum of frame durations mismatches total_duration_ticks");
    }
    if (expected_cel_base != header->cel_count) {
        return makeError(FormatErrorCode::CorruptedSection, "Sum of frame cel counts mismatches cel_count");
    }

    for (U32 i = 0u; i < header->cel_count; ++i) {
        const U64 offset = static_cast<U64>(header->cels_offset) +
                           static_cast<U64>(i) * sizeof(CelEntry);
        auto entry = readPod<CelEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (options_.strict_zero_reserved && entry->reserved != 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in CelEntry");
        }
        if (entry->layer_index >= anim_.layer_count) {
            return makeError(FormatErrorCode::CorruptedSection, "CelEntry layer_index out of range");
        }
        if (entry->region_index >= region_count_) {
            return makeError(FormatErrorCode::CorruptedSection, "CelEntry region_index out of range");
        }
        if (!isValidBlendMode(entry->blend_mode_override)) {
            return makeError(FormatErrorCode::CorruptedSection, "Invalid CelEntry blend_mode_override");
        }
        if (!std::isfinite(entry->offset_x) || !std::isfinite(entry->offset_y) ||
            !std::isfinite(entry->scale_x) || !std::isfinite(entry->scale_y) ||
            !std::isfinite(entry->rotation_rad) ||
            !std::isfinite(entry->pivot_x) || !std::isfinite(entry->pivot_y)) {
            return makeError(FormatErrorCode::CorruptedSection, "CelEntry transform contains non-finite value");
        }
    }

    return frames;
}

[[nodiscard]] Result<void> validateClipSection(
    std::span<const Byte> section_bytes_,
    const SpriteAnimDesc& anim_,
    std::span<const FrameEntry> frames_,
    const ValidationOptions& options_
) {
    auto header = readPod<ClipSectionHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "CLIP section smaller than header");
    }
    if (header->version != kClipSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported CLIP section version");
    }
    if (options_.strict_zero_reserved) {
        for (const U32 word : header->reserved) {
            if (word != 0u) {
                return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in CLIP header");
            }
        }
    }
    if (header->clip_count != anim_.clip_count) {
        return makeError(FormatErrorCode::CorruptedSection, "CLIP clip_count mismatches header");
    }

    std::vector<ByteRange> ranges;
    ranges.push_back(ByteRange{0u, sizeof(ClipSectionHeader)});

    const auto clips_bytes = checkedMul(header->clip_count, sizeof(ClipEntry));
    const auto clips_end   = clips_bytes.has_value()
        ? checkedAdd(header->clips_offset, *clips_bytes)
        : std::nullopt;
    if (!clips_end.has_value() || *clips_end > section_bytes_.size() ||
        header->clips_offset < sizeof(ClipSectionHeader)) {
        return makeError(FormatErrorCode::CorruptedSection, "CLIP table out of bounds");
    }
    ranges.push_back(ByteRange{header->clips_offset, *clips_end});

    if (header->string_pool_size > 0u) {
        const auto pool_end = checkedAdd(header->string_pool_offset, header->string_pool_size);
        if (!pool_end.has_value() || *pool_end > section_bytes_.size() ||
            header->string_pool_offset < sizeof(ClipSectionHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "CLIP string pool out of bounds");
        }
        ranges.push_back(ByteRange{header->string_pool_offset, *pool_end});
    }

    if (auto status = validateNonOverlappingRanges(
            ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping sub-tables inside CLIP section"
        );
        !status.has_value()) {
        return status;
    }

    for (U32 i = 0u; i < header->clip_count; ++i) {
        const U64 offset = static_cast<U64>(header->clips_offset) +
                           static_cast<U64>(i) * sizeof(ClipEntry);
        auto entry = readPod<ClipEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (options_.strict_zero_reserved && entry->reserved != 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in ClipEntry");
        }
        if (entry->frame_count == 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "ClipEntry frame_count must be >= 1");
        }
        const auto end_frame = checkedAdd(entry->start_frame, entry->frame_count);
        if (!end_frame.has_value() || *end_frame > frames_.size()) {
            return makeError(FormatErrorCode::CorruptedSection, "ClipEntry frame range exceeds frame_count");
        }
        if (!isValidLoopMode(entry->loop_mode)) {
            return makeError(FormatErrorCode::CorruptedSection, "Invalid ClipEntry loop_mode");
        }
        if (!std::isfinite(entry->playback_speed) || entry->playback_speed <= 0.0f) {
            return makeError(FormatErrorCode::CorruptedSection, "ClipEntry playback_speed must be finite positive");
        }

        const auto& first_frame = frames_[entry->start_frame];
        const auto& last_frame  = frames_[static_cast<USize>(*end_frame - 1u)];
        const U64 expected_dur  = (last_frame.start_tick + last_frame.duration_ticks) - first_frame.start_tick;
        if (entry->start_tick != first_frame.start_tick || entry->duration_ticks != expected_dur) {
            return makeError(FormatErrorCode::CorruptedSection, "ClipEntry start_tick or duration_ticks mismatch");
        }
        if (auto st = validateStringRef(entry->name, header->string_pool_size); !st.has_value()) {
            return st;
        }
    }

    return {};
}

[[nodiscard]] Result<void> validateBoxSection(
    std::span<const Byte> section_bytes_,
    const SpriteAnimDesc& anim_,
    const ValidationOptions& options_
) {
    auto header = readPod<BoxSectionHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "BBOX section smaller than header");
    }
    if (header->version != kBoxSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported BBOX section version");
    }
    if (options_.strict_zero_reserved) {
        for (const U32 word : header->reserved) {
            if (word != 0u) {
                return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in BBOX header");
            }
        }
    }

    std::vector<ByteRange> ranges;
    ranges.push_back(ByteRange{0u, sizeof(BoxSectionHeader)});

    if (header->box_count > 0u) {
        const auto boxes_bytes = checkedMul(header->box_count, sizeof(BoxEntry));
        const auto boxes_end   = boxes_bytes.has_value()
            ? checkedAdd(header->boxes_offset, *boxes_bytes)
            : std::nullopt;
        if (!boxes_end.has_value() || *boxes_end > section_bytes_.size() ||
            header->boxes_offset < sizeof(BoxSectionHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "BBOX table out of bounds");
        }
        ranges.push_back(ByteRange{header->boxes_offset, *boxes_end});
    }

    if (header->string_pool_size > 0u) {
        const auto pool_end = checkedAdd(header->string_pool_offset, header->string_pool_size);
        if (!pool_end.has_value() || *pool_end > section_bytes_.size() ||
            header->string_pool_offset < sizeof(BoxSectionHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "BBOX string pool out of bounds");
        }
        ranges.push_back(ByteRange{header->string_pool_offset, *pool_end});
    }

    if (auto status = validateNonOverlappingRanges(
            ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping sub-tables inside BBOX section"
        );
        !status.has_value()) {
        return status;
    }

    for (U32 i = 0u; i < header->box_count; ++i) {
        const U64 offset = static_cast<U64>(header->boxes_offset) +
                           static_cast<U64>(i) * sizeof(BoxEntry);
        auto entry = readPod<BoxEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        const auto end_frame = checkedAdd(entry->start_frame, entry->frame_count);
        if (entry->frame_count == 0u || !end_frame.has_value() || *end_frame > anim_.frame_count) {
            return makeError(FormatErrorCode::CorruptedSection, "BoxEntry frame range out of bounds");
        }
        if (!isValidBoxShape(entry->shape) || !isValidBoxCategory(entry->category)) {
            return makeError(FormatErrorCode::CorruptedSection, "Invalid BoxEntry shape or category");
        }
        if (!std::isfinite(entry->x) || !std::isfinite(entry->y) ||
            !std::isfinite(entry->width) || !std::isfinite(entry->height) ||
            !std::isfinite(entry->rotation_rad) || entry->width < 0.0f || entry->height < 0.0f) {
            return makeError(FormatErrorCode::CorruptedSection, "Invalid BoxEntry geometry");
        }
        if (auto st = validateStringRef(entry->name, header->string_pool_size); !st.has_value()) {
            return st;
        }
        if (auto st = validateStringRef(entry->user_data, header->string_pool_size); !st.has_value()) {
            return st;
        }
    }

    return {};
}

[[nodiscard]] Result<void> validateEventSection(
    std::span<const Byte> section_bytes_,
    const SpriteAnimDesc& anim_,
    const ValidationOptions& options_
) {
    auto header = readPod<EventSectionHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "EVNT section smaller than header");
    }
    if (header->version != kEventSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported EVNT section version");
    }
    if (options_.strict_zero_reserved) {
        for (const U32 word : header->reserved) {
            if (word != 0u) {
                return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in EVNT header");
            }
        }
    }

    std::vector<ByteRange> ranges;
    ranges.push_back(ByteRange{0u, sizeof(EventSectionHeader)});

    if (header->event_count > 0u) {
        const auto events_bytes = checkedMul(header->event_count, sizeof(EventEntry));
        const auto events_end   = events_bytes.has_value()
            ? checkedAdd(header->events_offset, *events_bytes)
            : std::nullopt;
        if (!events_end.has_value() || *events_end > section_bytes_.size() ||
            header->events_offset < sizeof(EventSectionHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "EVNT table out of bounds");
        }
        ranges.push_back(ByteRange{header->events_offset, *events_end});
    }

    if (header->string_pool_size > 0u) {
        const auto pool_end = checkedAdd(header->string_pool_offset, header->string_pool_size);
        if (!pool_end.has_value() || *pool_end > section_bytes_.size() ||
            header->string_pool_offset < sizeof(EventSectionHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "EVNT string pool out of bounds");
        }
        ranges.push_back(ByteRange{header->string_pool_offset, *pool_end});
    }

    if (auto status = validateNonOverlappingRanges(
            ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping sub-tables inside EVNT section"
        );
        !status.has_value()) {
        return status;
    }

    for (U32 i = 0u; i < header->event_count; ++i) {
        const U64 offset = static_cast<U64>(header->events_offset) +
                           static_cast<U64>(i) * sizeof(EventEntry);
        auto entry = readPod<EventEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (options_.strict_zero_reserved && entry->reserved != 0u) {
            return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in EventEntry");
        }
        const auto end_frame = checkedAdd(entry->start_frame, entry->frame_count);
        if (entry->frame_count == 0u || !end_frame.has_value() || *end_frame > anim_.frame_count) {
            return makeError(FormatErrorCode::CorruptedSection, "EventEntry frame range out of bounds");
        }
        if (auto st = validateStringRef(entry->name, header->string_pool_size); !st.has_value()) {
            return st;
        }
        if (auto st = validateStringRef(entry->string_param, header->string_pool_size); !st.has_value()) {
            return st;
        }
    }

    return {};
}

[[nodiscard]] Result<void> validateStatsSection(
    std::span<const Byte> section_bytes_,
    const SpriteAnimDesc& anim_,
    const ValidationOptions& options_
) {
    auto header = readPod<MotionStatsHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "STAT section smaller than header");
    }
    if (header->version != kStatsSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported STAT section version");
    }
    if (options_.strict_zero_reserved && header->reserved != 0u) {
        return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in STAT header");
    }
    if (header->min_frame_duration_ticks > header->max_frame_duration_ticks) {
        return makeError(FormatErrorCode::CorruptedSection, "STAT min_frame_duration_ticks > max");
    }
    if (header->clip_stats_count != 0u && header->clip_stats_count != anim_.clip_count) {
        return makeError(FormatErrorCode::CorruptedSection, "STAT clip_stats_count must be 0 or clip_count");
    }
    if (header->clip_stats_count > 0u) {
        if (header->clip_stats_offset < sizeof(MotionStatsHeader) ||
            !isAligned(header->clip_stats_offset, 4u)) {
            return makeError(FormatErrorCode::CorruptedSection, "Invalid STAT clip_stats_offset");
        }
        const auto table_bytes = checkedMul(header->clip_stats_count, sizeof(ClipStatsEntry));
        const auto table_end   = table_bytes.has_value()
            ? checkedAdd(header->clip_stats_offset, *table_bytes)
            : std::nullopt;
        if (!table_end.has_value() || *table_end > section_bytes_.size()) {
            return makeError(FormatErrorCode::CorruptedSection, "STAT clip stats table out of bounds");
        }
        for (U32 i = 0u; i < header->clip_stats_count; ++i) {
            const U64 offset = static_cast<U64>(header->clip_stats_offset) +
                               static_cast<U64>(i) * sizeof(ClipStatsEntry);
            auto entry = readPod<ClipStatsEntry>(section_bytes_, offset);
            if (!entry.has_value()) {
                return std::unexpected(entry.error());
            }
            if (entry->clip_index >= anim_.clip_count) {
                return makeError(FormatErrorCode::CorruptedSection, "STAT ClipStatsEntry clip_index out of range");
            }
        }
    }
    return {};
}

[[nodiscard]] Result<void> validateMetadataSection(
    std::span<const Byte> section_bytes_,
    const SpriteAnimDesc& anim_,
    const ValidationOptions& options_
) {
    auto header = readPod<MetadataHeader>(section_bytes_, 0u);
    if (!header.has_value()) {
        return makeError(FormatErrorCode::CorruptedSection, "META section smaller than header");
    }
    if (header->version != kMetadataSectionVersion) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported META section version");
    }
    if (options_.strict_zero_reserved) {
        for (const U32 word : header->reserved) {
            if (word != 0u) {
                return makeError(FormatErrorCode::CorruptedSection, "Non-zero reserved field in META header");
            }
        }
    }

    std::vector<ByteRange> ranges;
    ranges.push_back(ByteRange{0u, sizeof(MetadataHeader)});

    const auto validate_span = [&](TableSpan span_, U64 elem_size_) -> Result<void> {
        if (span_.count == 0u) {
            return {};
        }
        const auto bytes = checkedMul(span_.count, elem_size_);
        const auto end   = bytes.has_value() ? checkedAdd(span_.offset, *bytes) : std::nullopt;
        if (!end.has_value() || *end > section_bytes_.size() || span_.offset < sizeof(MetadataHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "META sub-table out of bounds");
        }
        ranges.push_back(ByteRange{span_.offset, *end});
        return {};
    };

    if (auto st = validate_span(header->slices, sizeof(SliceEntry)); !st.has_value()) {
        return st;
    }
    if (auto st = validate_span(header->tags, sizeof(TagEntry)); !st.has_value()) {
        return st;
    }
    if (header->string_pool_size > 0u) {
        const auto pool_end = checkedAdd(header->string_pool_offset, header->string_pool_size);
        if (!pool_end.has_value() || *pool_end > section_bytes_.size() ||
            header->string_pool_offset < sizeof(MetadataHeader)) {
            return makeError(FormatErrorCode::CorruptedSection, "META string pool out of bounds");
        }
        ranges.push_back(ByteRange{header->string_pool_offset, *pool_end});
    }

    if (auto st = validateNonOverlappingRanges(
            ranges,
            FormatErrorCode::CorruptedSection,
            "Overlapping sub-tables inside META section"
        );
        !st.has_value()) {
        return st;
    }

    for (U32 i = 0u; i < header->slices.count; ++i) {
        const U64 offset = static_cast<U64>(header->slices.offset) +
                           static_cast<U64>(i) * sizeof(SliceEntry);
        auto entry = readPod<SliceEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        const auto sx_end = checkedAdd(entry->x, entry->width);
        const auto sy_end = checkedAdd(entry->y, entry->height);
        if (!sx_end.has_value() || !sy_end.has_value() ||
            *sx_end > anim_.canvas_width || *sy_end > anim_.canvas_height) {
            return makeError(FormatErrorCode::CorruptedSection, "META SliceEntry exceeds canvas dimensions");
        }
        if (auto st = validateStringRef(entry->name, header->string_pool_size); !st.has_value()) {
            return st;
        }
    }

    for (U32 i = 0u; i < header->tags.count; ++i) {
        const U64 offset = static_cast<U64>(header->tags.offset) +
                           static_cast<U64>(i) * sizeof(TagEntry);
        auto entry = readPod<TagEntry>(section_bytes_, offset);
        if (!entry.has_value()) {
            return std::unexpected(entry.error());
        }
        if (auto st = validateStringRef(entry->key, header->string_pool_size); !st.has_value()) {
            return st;
        }
        if (auto st = validateStringRef(entry->value, header->string_pool_size); !st.has_value()) {
            return st;
        }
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
        return makeError(FormatErrorCode::BufferTooSmall, "Buffer smaller than 256-byte MMIR FileHeader");
    }
    if (header->magic != kMagic) {
        return makeError(FormatErrorCode::InvalidMagic, "Invalid MMIR magic");
    }
    if (header->format_major != kFormatMajor) {
        return makeError(FormatErrorCode::UnsupportedVersion, "Unsupported MMIR major version");
    }
    if (header->header_size != kHeaderSize) {
        return makeError(FormatErrorCode::InvalidHeader, "Unexpected MMIR header_size");
    }
    if (options_.verify_complete_flag && !hasFlag(header->flags, HeaderFlag::Complete)) {
        return makeError(FormatErrorCode::IncompleteFile, "MMIR Complete flag is not set");
    }
    if (options_.verify_header_crc32c) {
        const U32 actual_crc = computeHeaderCrc32c(*header);
        if (actual_crc != header->header_crc32c) {
            return makeError(FormatErrorCode::ChecksumMismatch, "MMIR header CRC-32C mismatch");
        }
    }
    if (options_.strict_zero_reserved) {
        if (header->reserved_pad0 != 0u || header->reserved_pad1 != 0u ||
            !isAllZero(header->reserved)) {
            return makeError(FormatErrorCode::InvalidHeader, "Non-zero reserved bytes in MMIR FileHeader");
        }
    }

    if (auto st = validateSpriteAnimDesc(header->anim, header->flags, options_); !st.has_value()) {
        return std::unexpected(st.error());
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

    if (header->section_count < 4u) {
        return makeError(FormatErrorCode::InvalidSectionTable, "MMIR requires at least ATLS, CLIP, LAYR, FRMS sections");
    }
    if (!isAligned(header->section_table_offset, kTableAlignment) ||
        header->section_table_offset < kHeaderSize) {
        return makeError(FormatErrorCode::InvalidAlignment, "section_table_offset misaligned or inside FileHeader");
    }
    const auto table_bytes = checkedMul(header->section_count, sizeof(SectionEntry));
    const auto table_end   = table_bytes.has_value()
        ? checkedAdd(header->section_table_offset, *table_bytes)
        : std::nullopt;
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

    std::vector<ByteRange> occupied;
    occupied.reserve(static_cast<USize>(header->section_count) + 3u);
    occupied.push_back(ByteRange{0u, kHeaderSize});
    if (header->source_path_size > 0u) {
        occupied.push_back(ByteRange{
            header->source_path_offset,
            header->source_path_offset + header->source_path_size,
        });
    }
    const U64 table_size = static_cast<U64>(header->section_count) * sizeof(SectionEntry);
    occupied.push_back(ByteRange{
        header->section_table_offset,
        header->section_table_offset + table_size,
    });

    std::vector<SectionEntry> sections;
    sections.reserve(header->section_count);

    const auto find_section = [&sections](SectionId id_) noexcept -> const SectionEntry* {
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
            return makeError(FormatErrorCode::InvalidAlignment, "Section alignment must be a power of two");
        }
        if (!isAligned(entry->offset, entry->alignment)) {
            return makeError(FormatErrorCode::InvalidAlignment, "Section offset violates declared alignment");
        }
        auto sec_span = sliceBytes(file_bytes_, entry->offset, entry->size);
        if (!sec_span.has_value()) {
            return makeError(FormatErrorCode::InvalidSectionTable, "Section exceeds file bounds");
        }
        if (options_.verify_section_crc32c) {
            if (computeCrc32c(*sec_span) != entry->crc32c) {
                return makeError(FormatErrorCode::ChecksumMismatch, "Section CRC-32C mismatch");
            }
        }
        if (entry->size > 0u) {
            occupied.push_back(ByteRange{entry->offset, entry->offset + entry->size});
        }
        sections.push_back(*entry);
    }

    if (auto st = validateNonOverlappingRanges(
            occupied,
            FormatErrorCode::OverlappingSections,
            "Overlapping regions in MMIR container"
        );
        !st.has_value()) {
        return std::unexpected(st.error());
    }

    const SectionEntry* atls = find_section(SectionId::AtlasRefs);
    const SectionEntry* clip = find_section(SectionId::Clips);
    const SectionEntry* layr = find_section(SectionId::Layers);
    const SectionEntry* frms = find_section(SectionId::Frames);
    if (atls == nullptr || clip == nullptr || layr == nullptr || frms == nullptr) {
        return makeError(FormatErrorCode::MissingRequiredSection, "MMIR requires ATLS, CLIP, LAYR, FRMS sections");
    }

    const U32 req_align = sectionAlignmentBytes(header->anim.section_alignment_log2);
    if (!isAligned(frms->offset, req_align)) {
        return makeError(FormatErrorCode::InvalidAlignment, "FRMS offset violates section_alignment_log2");
    }

    auto region_count = validateAtlasSection(
        *sliceBytes(file_bytes_, atls->offset, atls->size),
        header->anim,
        options_
    );
    if (!region_count.has_value()) {
        return std::unexpected(region_count.error());
    }

    if (auto st = validateLayerSection(
            *sliceBytes(file_bytes_, layr->offset, layr->size),
            header->anim,
            options_
        );
        !st.has_value()) {
        return std::unexpected(st.error());
    }

    auto frames = validateFrameSection(
        *sliceBytes(file_bytes_, frms->offset, frms->size),
        header->anim,
        header->flags,
        *region_count,
        options_
    );
    if (!frames.has_value()) {
        return std::unexpected(frames.error());
    }

    if (auto st = validateClipSection(
            *sliceBytes(file_bytes_, clip->offset, clip->size),
            header->anim,
            *frames,
            options_
        );
        !st.has_value()) {
        return std::unexpected(st.error());
    }

    if (const auto* bbox = find_section(SectionId::CollisionBoxes); bbox != nullptr) {
        if (auto st = validateBoxSection(
                *sliceBytes(file_bytes_, bbox->offset, bbox->size),
                header->anim,
                options_
            );
            !st.has_value()) {
            return std::unexpected(st.error());
        }
    }

    if (const auto* evnt = find_section(SectionId::Events); evnt != nullptr) {
        if (auto st = validateEventSection(
                *sliceBytes(file_bytes_, evnt->offset, evnt->size),
                header->anim,
                options_
            );
            !st.has_value()) {
            return std::unexpected(st.error());
        }
    }

    if (const auto* stat = find_section(SectionId::MotionStats); stat != nullptr) {
        if (auto st = validateStatsSection(
                *sliceBytes(file_bytes_, stat->offset, stat->size),
                header->anim,
                options_
            );
            !st.has_value()) {
            return std::unexpected(st.error());
        }
    }

    if (const auto* meta = find_section(SectionId::Metadata); meta != nullptr) {
        if (auto st = validateMetadataSection(
                *sliceBytes(file_bytes_, meta->offset, meta->size),
                header->anim,
                options_
            );
            !st.has_value()) {
            return std::unexpected(st.error());
        }
    }

    return *header;
}

} // namespace Melosyne::Format::Mmir

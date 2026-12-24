#include "MelosyneFormat/Mmir/Reader.hpp"

#include "MelosyneFormat/Core/Binary.hpp"

#include <cstdint>
#include <cstring>
#include <memory>

namespace Melosyne::Format::Mmir {
namespace {

[[nodiscard]] Result<std::string_view> resolvePooledString(
    std::span<const Byte> section_bytes_,
    U32 pool_offset_,
    U32 pool_size_,
    StringRef ref_
) {
    if (ref_.length == 0u) {
        return std::string_view{};
    }
    const auto end = checkedAdd(ref_.offset, ref_.length);
    if (!end.has_value() || *end > pool_size_) {
        return makeError(FormatErrorCode::OutOfRange, "StringRef exceeds string pool");
    }
    auto slice = sliceBytes(
        section_bytes_,
        static_cast<U64>(pool_offset_) + ref_.offset,
        ref_.length
    );
    if (!slice.has_value()) {
        return std::unexpected(slice.error());
    }
    return std::string_view(reinterpret_cast<const char*>(slice->data()), slice->size());
}

} // namespace

AtlasSectionView::AtlasSectionView(
    std::span<const Byte> section_bytes_,
    const AtlasSectionHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , atlas_header(header_) {}

Result<AtlasSourceEntry> AtlasSectionView::atlas(U32 index_) const {
    if (index_ >= atlas_header.atlas_count) {
        return makeError(FormatErrorCode::OutOfRange, "Atlas index out of range");
    }
    const U64 offset = static_cast<U64>(atlas_header.atlases_offset) +
                       static_cast<U64>(index_) * sizeof(AtlasSourceEntry);
    return readPod<AtlasSourceEntry>(section_bytes, offset);
}

Result<SpriteRegionEntry> AtlasSectionView::region(U32 index_) const {
    if (index_ >= atlas_header.region_count) {
        return makeError(FormatErrorCode::OutOfRange, "Sprite region index out of range");
    }
    const U64 offset = static_cast<U64>(atlas_header.regions_offset) +
                       static_cast<U64>(index_) * sizeof(SpriteRegionEntry);
    return readPod<SpriteRegionEntry>(section_bytes, offset);
}

Result<std::string_view> AtlasSectionView::resolveString(StringRef ref_) const {
    return resolvePooledString(
        section_bytes,
        atlas_header.string_pool_offset,
        atlas_header.string_pool_size,
        ref_
    );
}

ClipSectionView::ClipSectionView(
    std::span<const Byte> section_bytes_,
    const ClipSectionHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , clip_header(header_) {}

Result<ClipEntry> ClipSectionView::clip(U32 index_) const {
    if (index_ >= clip_header.clip_count) {
        return makeError(FormatErrorCode::OutOfRange, "Clip index out of range");
    }
    const U64 offset = static_cast<U64>(clip_header.clips_offset) +
                       static_cast<U64>(index_) * sizeof(ClipEntry);
    return readPod<ClipEntry>(section_bytes, offset);
}

Result<std::string_view> ClipSectionView::resolveString(StringRef ref_) const {
    return resolvePooledString(
        section_bytes,
        clip_header.string_pool_offset,
        clip_header.string_pool_size,
        ref_
    );
}

std::optional<U32> ClipSectionView::findClipIndexByName(std::string_view name_) const noexcept {
    for (U32 i = 0u; i < clip_header.clip_count; ++i) {
        const U64 offset = static_cast<U64>(clip_header.clips_offset) +
                           static_cast<U64>(i) * sizeof(ClipEntry);
        if (offset + sizeof(ClipEntry) > section_bytes.size()) {
            break;
        }
        ClipEntry entry{};
        std::memcpy(&entry, section_bytes.data() + static_cast<USize>(offset), sizeof(ClipEntry));
        const U64 str_offset = static_cast<U64>(clip_header.string_pool_offset) + entry.name.offset;
        if (entry.name.offset <= clip_header.string_pool_size &&
            entry.name.length <= clip_header.string_pool_size - entry.name.offset &&
            str_offset + entry.name.length <= section_bytes.size()) {
            const std::string_view cur_name(
                reinterpret_cast<const char*>(section_bytes.data() + static_cast<USize>(str_offset)),
                entry.name.length
            );
            if (cur_name == name_) {
                return i;
            }
        }
    }
    return std::nullopt;
}

LayerSectionView::LayerSectionView(
    std::span<const Byte> section_bytes_,
    const LayerSectionHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , layer_header(header_) {}

Result<LayerEntry> LayerSectionView::layer(U32 index_) const {
    if (index_ >= layer_header.layer_count) {
        return makeError(FormatErrorCode::OutOfRange, "Layer index out of range");
    }
    const U64 offset = static_cast<U64>(layer_header.layers_offset) +
                       static_cast<U64>(index_) * sizeof(LayerEntry);
    return readPod<LayerEntry>(section_bytes, offset);
}

Result<std::string_view> LayerSectionView::resolveString(StringRef ref_) const {
    return resolvePooledString(
        section_bytes,
        layer_header.string_pool_offset,
        layer_header.string_pool_size,
        ref_
    );
}

FrameSectionView::FrameSectionView(
    std::span<const Byte> section_bytes_,
    const FrameSectionHeader& header_,
    const SpriteAnimDesc& anim_desc_,
    HeaderFlag header_flags_
) noexcept
    : section_bytes(section_bytes_)
    , frame_header(header_)
    , anim_desc(anim_desc_)
    , header_flags(header_flags_) {}

Result<FrameEntry> FrameSectionView::frame(U32 frame_index_) const {
    if (frame_index_ >= frame_header.frame_count) {
        return makeError(FormatErrorCode::OutOfRange, "Frame index out of range");
    }
    const U64 offset = static_cast<U64>(frame_header.frames_offset) +
                       static_cast<U64>(frame_index_) * sizeof(FrameEntry);
    return readPod<FrameEntry>(section_bytes, offset);
}

Result<CelEntry> FrameSectionView::cel(U32 cel_index_) const {
    if (cel_index_ >= frame_header.cel_count) {
        return makeError(FormatErrorCode::OutOfRange, "Cel index out of range");
    }
    const U64 offset = static_cast<U64>(frame_header.cels_offset) +
                       static_cast<U64>(cel_index_) * sizeof(CelEntry);
    return readPod<CelEntry>(section_bytes, offset);
}

Result<std::span<const CelEntry>> FrameSectionView::frameCels(U32 frame_index_) const {
    auto f = frame(frame_index_);
    if (!f.has_value()) {
        return std::unexpected(f.error());
    }
    if (f->cel_count == 0u) {
        return std::span<const CelEntry>{};
    }
    const U64 byte_offset = static_cast<U64>(frame_header.cels_offset) +
                            static_cast<U64>(f->first_cel_index) * sizeof(CelEntry);
    const U64 byte_size   = static_cast<U64>(f->cel_count) * sizeof(CelEntry);
    auto slice = sliceBytes(section_bytes, byte_offset, byte_size);
    if (!slice.has_value()) {
        return std::unexpected(slice.error());
    }
    const auto addr = reinterpret_cast<std::uintptr_t>(slice->data());
    if ((addr % alignof(CelEntry)) != 0u) {
        return makeError(FormatErrorCode::InvalidAlignment, "CelEntry buffer is misaligned for direct span view");
    }
#if defined(__cpp_lib_start_lifetime_as) && __cpp_lib_start_lifetime_as >= 202207L
    const auto* ptr = std::start_lifetime_as_array<const CelEntry>(slice->data(), f->cel_count);
#else
    const auto* ptr = reinterpret_cast<const CelEntry*>(slice->data());
#endif
    return std::span<const CelEntry>(ptr, f->cel_count);
}

Result<U32> FrameSectionView::findFrameAtTick(U64 tick_) const {
    if (frame_header.frame_count == 0u) {
        return makeError(FormatErrorCode::OutOfRange, "Timeline has no frames");
    }
    if (tick_ >= anim_desc.total_duration_ticks) {
        return frame_header.frame_count - 1u;
    }
    if (hasFlag(header_flags, HeaderFlag::UniformFrameDuration) &&
        anim_desc.default_frame_duration_ticks > 0u) {
        const U64 idx = tick_ / anim_desc.default_frame_duration_ticks;
        return idx < frame_header.frame_count
            ? static_cast<U32>(idx)
            : (frame_header.frame_count - 1u);
    }

    // Binary search on strictly increasing FrameEntry::start_tick
    U32 lo = 0u;
    U32 hi = frame_header.frame_count;
    while (lo + 1u < hi) {
        const U32 mid = lo + (hi - lo) / 2u;
        auto f = frame(mid);
        if (!f.has_value()) {
            return std::unexpected(f.error());
        }
        if (f->start_tick <= tick_) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

Result<U32> FrameSectionView::sampleClipFrame(const ClipEntry& clip_, U64 elapsed_ticks_) const {
    if (clip_.frame_count == 0u || clip_.duration_ticks == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Invalid empty ClipEntry");
    }
    if (clip_.start_frame >= frame_header.frame_count ||
        clip_.frame_count > frame_header.frame_count - clip_.start_frame) {
        return makeError(FormatErrorCode::OutOfRange, "ClipEntry exceeds frame timeline");
    }

    const U64 dur = clip_.duration_ticks;
    U64 local_tick = 0u;

    switch (clip_.loop_mode) {
        case LoopMode::Once: {
            local_tick = elapsed_ticks_ >= dur ? (dur - 1u) : elapsed_ticks_;
            break;
        }
        case LoopMode::Forward: {
            if (clip_.repeat_count > 0u) {
                const auto max_ticks = checkedMul(dur, clip_.repeat_count);
                if (max_ticks.has_value() && elapsed_ticks_ >= *max_ticks) {
                    local_tick = dur - 1u;
                    break;
                }
            }
            local_tick = elapsed_ticks_ % dur;
            break;
        }
        case LoopMode::Reverse: {
            if (clip_.repeat_count > 0u) {
                const auto max_ticks = checkedMul(dur, clip_.repeat_count);
                if (max_ticks.has_value() && elapsed_ticks_ >= *max_ticks) {
                    local_tick = 0u;
                    break;
                }
            }
            const U64 rem = elapsed_ticks_ % dur;
            local_tick    = (dur - 1u) - rem;
            break;
        }
        case LoopMode::PingPong:
        case LoopMode::PingPongReverse: {
            U64 cycle = elapsed_ticks_ / dur;
            U64 rem   = elapsed_ticks_ % dur;
            if (clip_.repeat_count > 0u && cycle >= clip_.repeat_count) {
                cycle = clip_.repeat_count - 1u;
                rem   = dur - 1u;
            }
            const bool reverse_phase = (clip_.loop_mode == LoopMode::PingPong)
                ? ((cycle & 1ull) == 1ull)
                : ((cycle & 1ull) == 0ull);
            local_tick = reverse_phase ? ((dur - 1u) - rem) : rem;
            break;
        }
        default:
            return makeError(FormatErrorCode::InvalidArgument, "Unknown LoopMode");
    }

    const U64 target_tick = clip_.start_tick + local_tick;
    auto found = findFrameAtTick(target_tick);
    if (!found.has_value()) {
        return std::unexpected(found.error());
    }
    const U32 clip_last = clip_.start_frame + clip_.frame_count - 1u;
    if (*found < clip_.start_frame) {
        return clip_.start_frame;
    }
    if (*found > clip_last) {
        return clip_last;
    }
    return *found;
}

BoxSectionView::BoxSectionView(
    std::span<const Byte> section_bytes_,
    const BoxSectionHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , box_header(header_) {}

Result<BoxEntry> BoxSectionView::box(U32 index_) const {
    if (index_ >= box_header.box_count) {
        return makeError(FormatErrorCode::OutOfRange, "Box index out of range");
    }
    const U64 offset = static_cast<U64>(box_header.boxes_offset) +
                       static_cast<U64>(index_) * sizeof(BoxEntry);
    return readPod<BoxEntry>(section_bytes, offset);
}

Result<std::string_view> BoxSectionView::resolveString(StringRef ref_) const {
    return resolvePooledString(
        section_bytes,
        box_header.string_pool_offset,
        box_header.string_pool_size,
        ref_
    );
}

std::vector<BoxEntry> BoxSectionView::activeBoxesAtFrame(U32 frame_index_) const {
    std::vector<BoxEntry> result;
    for (U32 i = 0u; i < box_header.box_count; ++i) {
        auto entry = box(i);
        if (entry.has_value() && isBoxActiveAtFrame(*entry, frame_index_)) {
            result.push_back(*entry);
        }
    }
    return result;
}

EventSectionView::EventSectionView(
    std::span<const Byte> section_bytes_,
    const EventSectionHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , event_header(header_) {}

Result<EventEntry> EventSectionView::event(U32 index_) const {
    if (index_ >= event_header.event_count) {
        return makeError(FormatErrorCode::OutOfRange, "Event index out of range");
    }
    const U64 offset = static_cast<U64>(event_header.events_offset) +
                       static_cast<U64>(index_) * sizeof(EventEntry);
    return readPod<EventEntry>(section_bytes, offset);
}

Result<std::string_view> EventSectionView::resolveString(StringRef ref_) const {
    return resolvePooledString(
        section_bytes,
        event_header.string_pool_offset,
        event_header.string_pool_size,
        ref_
    );
}

std::vector<EventEntry> EventSectionView::activeEventsAtFrame(U32 frame_index_) const {
    std::vector<EventEntry> result;
    for (U32 i = 0u; i < event_header.event_count; ++i) {
        auto entry = event(i);
        if (entry.has_value() && isEventActiveAtFrame(*entry, frame_index_)) {
            result.push_back(*entry);
        }
    }
    return result;
}

MotionStatsView::MotionStatsView(
    std::span<const Byte> section_bytes_,
    const MotionStatsHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , stats_header(header_) {}

Result<ClipStatsEntry> MotionStatsView::clipStats(U32 index_) const {
    if (index_ >= stats_header.clip_stats_count) {
        return makeError(FormatErrorCode::OutOfRange, "ClipStats index out of range");
    }
    const U64 offset = static_cast<U64>(stats_header.clip_stats_offset) +
                       static_cast<U64>(index_) * sizeof(ClipStatsEntry);
    return readPod<ClipStatsEntry>(section_bytes, offset);
}

MetadataView::MetadataView(
    std::span<const Byte> section_bytes_,
    const MetadataHeader& header_
) noexcept
    : section_bytes(section_bytes_)
    , meta_header(header_) {}

Result<std::string_view> MetadataView::resolveString(StringRef ref_) const {
    return resolvePooledString(
        section_bytes,
        meta_header.string_pool_offset,
        meta_header.string_pool_size,
        ref_
    );
}

Result<SliceEntry> MetadataView::slice(U32 index_) const {
    if (index_ >= meta_header.slices.count) {
        return makeError(FormatErrorCode::OutOfRange, "Slice index out of range");
    }
    const U64 offset = static_cast<U64>(meta_header.slices.offset) +
                       static_cast<U64>(index_) * sizeof(SliceEntry);
    return readPod<SliceEntry>(section_bytes, offset);
}

Result<TagEntry> MetadataView::tag(U32 index_) const {
    if (index_ >= meta_header.tags.count) {
        return makeError(FormatErrorCode::OutOfRange, "Tag index out of range");
    }
    const U64 offset = static_cast<U64>(meta_header.tags.offset) +
                       static_cast<U64>(index_) * sizeof(TagEntry);
    return readPod<TagEntry>(section_bytes, offset);
}

Result<MmirView> MmirView::open(
    std::span<const Byte> file_bytes_,
    const ValidationOptions& options_
) {
    auto header = validateContainer(file_bytes_, options_);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }

    MmirView view;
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

    return view;
}

std::optional<SectionEntry> MmirView::findSection(SectionId id_) const noexcept {
    for (const auto& entry : section_entries) {
        if (entry.id == id_) {
            return entry;
        }
    }
    return std::nullopt;
}

Result<std::span<const Byte>> MmirView::sectionBytes(SectionId id_) const {
    const auto entry = findSection(id_);
    if (!entry.has_value()) {
        return makeError(FormatErrorCode::MissingRequiredSection, "Requested section not present");
    }
    return sliceBytes(file_bytes, entry->offset, entry->size);
}

Result<AtlasSectionView> MmirView::atlases() const {
    auto bytes = sectionBytes(SectionId::AtlasRefs);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<AtlasSectionHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return AtlasSectionView(*bytes, *header);
}

Result<ClipSectionView> MmirView::clips() const {
    auto bytes = sectionBytes(SectionId::Clips);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<ClipSectionHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return ClipSectionView(*bytes, *header);
}

Result<LayerSectionView> MmirView::layers() const {
    auto bytes = sectionBytes(SectionId::Layers);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<LayerSectionHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return LayerSectionView(*bytes, *header);
}

Result<FrameSectionView> MmirView::frames() const {
    auto bytes = sectionBytes(SectionId::Frames);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<FrameSectionHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return FrameSectionView(*bytes, *header, file_header.anim, file_header.flags);
}

Result<std::optional<BoxSectionView>> MmirView::collisionBoxes() const {
    if (!findSection(SectionId::CollisionBoxes).has_value()) {
        return std::optional<BoxSectionView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::CollisionBoxes);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<BoxSectionHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<BoxSectionView>{BoxSectionView(*bytes, *header)};
}

Result<std::optional<EventSectionView>> MmirView::events() const {
    if (!findSection(SectionId::Events).has_value()) {
        return std::optional<EventSectionView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::Events);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<EventSectionHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<EventSectionView>{EventSectionView(*bytes, *header)};
}

Result<std::optional<MotionStatsView>> MmirView::motionStats() const {
    if (!findSection(SectionId::MotionStats).has_value()) {
        return std::optional<MotionStatsView>{std::nullopt};
    }
    auto bytes = sectionBytes(SectionId::MotionStats);
    if (!bytes.has_value()) {
        return std::unexpected(bytes.error());
    }
    auto header = readPod<MotionStatsHeader>(*bytes, 0u);
    if (!header.has_value()) {
        return std::unexpected(header.error());
    }
    return std::optional<MotionStatsView>{MotionStatsView(*bytes, *header)};
}

Result<std::optional<MetadataView>> MmirView::metadata() const {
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

} // namespace Melosyne::Format::Mmir

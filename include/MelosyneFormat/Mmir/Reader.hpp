#pragma once

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Core/Status.hpp"
#include "MelosyneFormat/Mmir/Format.hpp"
#include "MelosyneFormat/Mmir/Validation.hpp"

#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Melosyne::Format::Mmir {

class AtlasSectionView {
public:
    AtlasSectionView(
        std::span<const Byte> section_bytes_,
        const AtlasSectionHeader& header_
    ) noexcept;

    [[nodiscard]] const AtlasSectionHeader& header() const noexcept { return atlas_header; }
    [[nodiscard]] U32 atlasCount() const noexcept { return atlas_header.atlas_count; }
    [[nodiscard]] U32 regionCount() const noexcept { return atlas_header.region_count; }

    [[nodiscard]] Result<AtlasSourceEntry> atlas(U32 index_) const;
    [[nodiscard]] Result<SpriteRegionEntry> region(U32 index_) const;
    [[nodiscard]] Result<std::string_view> resolveString(StringRef ref_) const;

private:
    std::span<const Byte> section_bytes{};
    AtlasSectionHeader    atlas_header{};
};

class ClipSectionView {
public:
    ClipSectionView(
        std::span<const Byte> section_bytes_,
        const ClipSectionHeader& header_
    ) noexcept;

    [[nodiscard]] const ClipSectionHeader& header() const noexcept { return clip_header; }
    [[nodiscard]] U32 clipCount() const noexcept { return clip_header.clip_count; }

    [[nodiscard]] Result<ClipEntry> clip(U32 index_) const;
    [[nodiscard]] Result<std::string_view> resolveString(StringRef ref_) const;
    [[nodiscard]] std::optional<U32> findClipIndexByName(std::string_view name_) const noexcept;

private:
    std::span<const Byte> section_bytes{};
    ClipSectionHeader     clip_header{};
};

class LayerSectionView {
public:
    LayerSectionView(
        std::span<const Byte> section_bytes_,
        const LayerSectionHeader& header_
    ) noexcept;

    [[nodiscard]] const LayerSectionHeader& header() const noexcept { return layer_header; }
    [[nodiscard]] U32 layerCount() const noexcept { return layer_header.layer_count; }

    [[nodiscard]] Result<LayerEntry> layer(U32 index_) const;
    [[nodiscard]] Result<std::string_view> resolveString(StringRef ref_) const;

private:
    std::span<const Byte> section_bytes{};
    LayerSectionHeader    layer_header{};
};

class FrameSectionView {
public:
    FrameSectionView(
        std::span<const Byte> section_bytes_,
        const FrameSectionHeader& header_,
        const SpriteAnimDesc& anim_desc_,
        HeaderFlag header_flags_
    ) noexcept;

    [[nodiscard]] const FrameSectionHeader& header() const noexcept { return frame_header; }
    [[nodiscard]] U32 frameCount() const noexcept { return frame_header.frame_count; }
    [[nodiscard]] U32 celCount() const noexcept { return frame_header.cel_count; }

    [[nodiscard]] Result<FrameEntry> frame(U32 frame_index_) const;
    [[nodiscard]] Result<CelEntry> cel(U32 cel_index_) const;
    [[nodiscard]] Result<std::span<const CelEntry>> frameCels(U32 frame_index_) const;

    // O(1) when HeaderFlag::UniformFrameDuration is set, O(log N) binary search otherwise.
    // Clamps ticks >= total_duration_ticks to the last frame.
    [[nodiscard]] Result<U32> findFrameAtTick(U64 tick_) const;

    // Evaluates a clip at elapsed_ticks (relative to clip start) according to its LoopMode
    // and repeat_count, returning the global frame index on the timeline.
    [[nodiscard]] Result<U32> sampleClipFrame(const ClipEntry& clip_, U64 elapsed_ticks_) const;

private:
    std::span<const Byte> section_bytes{};
    FrameSectionHeader    frame_header{};
    SpriteAnimDesc        anim_desc{};
    HeaderFlag            header_flags{HeaderFlag::None};
};

class BoxSectionView {
public:
    BoxSectionView(
        std::span<const Byte> section_bytes_,
        const BoxSectionHeader& header_
    ) noexcept;

    [[nodiscard]] const BoxSectionHeader& header() const noexcept { return box_header; }
    [[nodiscard]] U32 boxCount() const noexcept { return box_header.box_count; }

    [[nodiscard]] Result<BoxEntry> box(U32 index_) const;
    [[nodiscard]] Result<std::string_view> resolveString(StringRef ref_) const;
    [[nodiscard]] std::vector<BoxEntry> activeBoxesAtFrame(U32 frame_index_) const;

    [[nodiscard]] static constexpr bool isBoxActiveAtFrame(
        const BoxEntry& entry_,
        U32 frame_index_
    ) noexcept {
        return hasFlag(entry_.flags, BoxFlag::Active) &&
               frame_index_ >= entry_.start_frame &&
               frame_index_ - entry_.start_frame < entry_.frame_count;
    }

private:
    std::span<const Byte> section_bytes{};
    BoxSectionHeader      box_header{};
};

class EventSectionView {
public:
    EventSectionView(
        std::span<const Byte> section_bytes_,
        const EventSectionHeader& header_
    ) noexcept;

    [[nodiscard]] const EventSectionHeader& header() const noexcept { return event_header; }
    [[nodiscard]] U32 eventCount() const noexcept { return event_header.event_count; }

    [[nodiscard]] Result<EventEntry> event(U32 index_) const;
    [[nodiscard]] Result<std::string_view> resolveString(StringRef ref_) const;
    [[nodiscard]] std::vector<EventEntry> activeEventsAtFrame(U32 frame_index_) const;

    [[nodiscard]] static constexpr bool isEventActiveAtFrame(
        const EventEntry& entry_,
        U32 frame_index_
    ) noexcept {
        return frame_index_ >= entry_.start_frame &&
               frame_index_ - entry_.start_frame < entry_.frame_count;
    }

private:
    std::span<const Byte> section_bytes{};
    EventSectionHeader    event_header{};
};

class MotionStatsView {
public:
    MotionStatsView(
        std::span<const Byte> section_bytes_,
        const MotionStatsHeader& header_
    ) noexcept;

    [[nodiscard]] const MotionStatsHeader& summary() const noexcept { return stats_header; }
    [[nodiscard]] U32 clipStatsCount() const noexcept { return stats_header.clip_stats_count; }
    [[nodiscard]] Result<ClipStatsEntry> clipStats(U32 index_) const;

private:
    std::span<const Byte> section_bytes{};
    MotionStatsHeader     stats_header{};
};

class MetadataView {
public:
    MetadataView(
        std::span<const Byte> section_bytes_,
        const MetadataHeader& header_
    ) noexcept;

    [[nodiscard]] const MetadataHeader& header() const noexcept { return meta_header; }
    [[nodiscard]] Result<std::string_view> resolveString(StringRef ref_) const;

    [[nodiscard]] U32 sliceCount() const noexcept { return meta_header.slices.count; }
    [[nodiscard]] Result<SliceEntry> slice(U32 index_) const;

    [[nodiscard]] U32 tagCount() const noexcept { return meta_header.tags.count; }
    [[nodiscard]] Result<TagEntry> tag(U32 index_) const;

private:
    std::span<const Byte> section_bytes{};
    MetadataHeader        meta_header{};
};

class MmirView {
public:
    [[nodiscard]] static Result<MmirView> open(
        std::span<const Byte> file_bytes_,
        const ValidationOptions& options_ = {}
    );

    [[nodiscard]] const FileHeader& header() const noexcept { return file_header; }
    [[nodiscard]] const SpriteAnimDesc& anim() const noexcept { return file_header.anim; }
    [[nodiscard]] std::string_view sourcePath() const noexcept { return source_path; }
    [[nodiscard]] std::span<const SectionEntry> sections() const noexcept { return section_entries; }

    [[nodiscard]] std::optional<SectionEntry> findSection(SectionId id_) const noexcept;
    [[nodiscard]] Result<std::span<const Byte>> sectionBytes(SectionId id_) const;

    [[nodiscard]] Result<AtlasSectionView> atlases() const;
    [[nodiscard]] Result<ClipSectionView> clips() const;
    [[nodiscard]] Result<LayerSectionView> layers() const;
    [[nodiscard]] Result<FrameSectionView> frames() const;

    [[nodiscard]] Result<std::optional<BoxSectionView>> collisionBoxes() const;
    [[nodiscard]] Result<std::optional<EventSectionView>> events() const;
    [[nodiscard]] Result<std::optional<MotionStatsView>> motionStats() const;
    [[nodiscard]] Result<std::optional<MetadataView>> metadata() const;

private:
    std::span<const Byte>     file_bytes{};
    FileHeader                file_header{};
    std::string_view          source_path{};
    std::vector<SectionEntry> section_entries{};
};

} // namespace Melosyne::Format::Mmir

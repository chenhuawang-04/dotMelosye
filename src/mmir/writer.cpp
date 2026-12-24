#include "MelosyneFormat/Mmir/Writer.hpp"

#include "MelosyneFormat/Core/Binary.hpp"
#include "MelosyneFormat/Mmir/Validation.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace Melosyne::Format::Mmir {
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
    std::vector<Byte>                    pool{};
    std::unordered_map<std::string, U32> offsets{};
};

struct BuiltSection {
    SectionId         id{SectionId::Unknown};
    U32               alignment{64u};
    std::vector<Byte> payload{};
};

void expandBoundsForCel(
    Aabb2& bounds_,
    bool& initialized_,
    const CelEntry& cel_,
    const SpriteRegionInput& region_
) noexcept {
    const F32 min_x = cel_.offset_x + static_cast<F32>(region_.trim_offset_x) * cel_.scale_x;
    const F32 min_y = cel_.offset_y + static_cast<F32>(region_.trim_offset_y) * cel_.scale_y;
    const F32 max_x = min_x + static_cast<F32>(region_.source_rect.width) * cel_.scale_x;
    const F32 max_y = min_y + static_cast<F32>(region_.source_rect.height) * cel_.scale_y;

    const F32 lo_x = std::min(min_x, max_x);
    const F32 hi_x = std::max(min_x, max_x);
    const F32 lo_y = std::min(min_y, max_y);
    const F32 hi_y = std::max(min_y, max_y);

    if (!initialized_) {
        bounds_      = Aabb2{lo_x, lo_y, hi_x, hi_y};
        initialized_ = true;
    } else {
        bounds_.min_x = std::min(bounds_.min_x, lo_x);
        bounds_.min_y = std::min(bounds_.min_y, lo_y);
        bounds_.max_x = std::max(bounds_.max_x, hi_x);
        bounds_.max_y = std::max(bounds_.max_y, hi_y);
    }
}

[[nodiscard]] Result<std::vector<Byte>> serializeAtlasSection(
    const std::vector<AtlasSourceInput>& atlases_,
    const std::vector<SpriteRegionInput>& regions_
) {
    StringPoolBuilder pool;

    std::vector<AtlasSourceEntry> atlas_entries;
    atlas_entries.reserve(atlases_.size());
    for (const auto& atlas_in : atlases_) {
        AtlasSourceEntry entry{};
        entry.asset_hash   = atlas_in.asset_hash;
        entry.atlas_width  = atlas_in.atlas_width;
        entry.atlas_height = atlas_in.atlas_height;
        entry.id           = atlas_in.id;
        entry.flags        = atlas_in.flags;
        entry.path         = pool.intern(atlas_in.path);
        entry.name         = pool.intern(atlas_in.name);
        atlas_entries.push_back(entry);
    }

    std::vector<SpriteRegionEntry> region_entries;
    region_entries.reserve(regions_.size());
    for (const auto& reg_in : regions_) {
        SpriteRegionEntry entry{};
        entry.atlas_index      = reg_in.atlas_index;
        entry.id               = reg_in.id;
        entry.source_rect      = reg_in.source_rect;
        entry.trim_offset_x    = reg_in.trim_offset_x;
        entry.trim_offset_y    = reg_in.trim_offset_y;
        entry.untrimmed_width  = reg_in.untrimmed_width == 0u
            ? reg_in.source_rect.width
            : reg_in.untrimmed_width;
        entry.untrimmed_height = reg_in.untrimmed_height == 0u
            ? reg_in.source_rect.height
            : reg_in.untrimmed_height;
        entry.name             = pool.intern(reg_in.name);
        entry.flags            = reg_in.flags;
        region_entries.push_back(entry);
    }

    std::vector<Byte> out(sizeof(AtlasSectionHeader), Byte{0});
    AtlasSectionHeader header{};
    header.version      = kAtlasSectionVersion;
    header.atlas_count  = static_cast<U32>(atlas_entries.size());
    header.region_count = static_cast<U32>(region_entries.size());

    padToAlignment(out, 8u);
    header.atlases_offset = static_cast<U32>(out.size());
    for (const auto& entry : atlas_entries) {
        appendPod(out, entry);
    }

    if (!region_entries.empty()) {
        padToAlignment(out, 8u);
        header.regions_offset = static_cast<U32>(out.size());
        for (const auto& entry : region_entries) {
            appendPod(out, entry);
        }
    }

    const auto pool_bytes = pool.bytes();
    if (!pool_bytes.empty()) {
        header.string_pool_offset = static_cast<U32>(out.size());
        header.string_pool_size   = static_cast<U32>(pool_bytes.size());
        appendBytes(out, pool_bytes);
    }

    std::memcpy(out.data(), &header, sizeof(AtlasSectionHeader));
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeLayerSection(
    const std::vector<LayerInput>& layers_
) {
    StringPoolBuilder pool;

    std::vector<LayerEntry> entries;
    entries.reserve(layers_.size());
    for (const auto& layer_in : layers_) {
        LayerEntry entry{};
        entry.id                 = layer_in.id;
        entry.parent_layer_index = layer_in.parent_layer_index;
        entry.z_order            = layer_in.z_order;
        entry.flags              = layer_in.flags;
        entry.blend_mode         = layer_in.blend_mode;
        entry.opacity            = layer_in.opacity;
        entry.name               = pool.intern(layer_in.name);
        entry.user_tag           = pool.intern(layer_in.user_tag);
        entries.push_back(entry);
    }

    std::vector<Byte> out(sizeof(LayerSectionHeader), Byte{0});
    LayerSectionHeader header{};
    header.version     = kLayerSectionVersion;
    header.layer_count = static_cast<U32>(entries.size());

    padToAlignment(out, 8u);
    header.layers_offset = static_cast<U32>(out.size());
    for (const auto& entry : entries) {
        appendPod(out, entry);
    }

    const auto pool_bytes = pool.bytes();
    if (!pool_bytes.empty()) {
        header.string_pool_offset = static_cast<U32>(out.size());
        header.string_pool_size   = static_cast<U32>(pool_bytes.size());
        appendBytes(out, pool_bytes);
    }

    std::memcpy(out.data(), &header, sizeof(LayerSectionHeader));
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeClipSection(
    const std::vector<ClipInput>& clips_,
    const std::vector<FrameEntry>& frame_entries_
) {
    StringPoolBuilder pool;

    std::vector<ClipEntry> entries;
    entries.reserve(clips_.size());
    for (const auto& clip_in : clips_) {
        if (clip_in.frame_count == 0u) {
            return makeError(FormatErrorCode::InvalidArgument, "Clip frame_count must be >= 1");
        }
        const auto end_frame = checkedAdd(clip_in.start_frame, clip_in.frame_count);
        if (!end_frame.has_value() || *end_frame > frame_entries_.size()) {
            return makeError(FormatErrorCode::OutOfRange, "Clip frame range exceeds frame count");
        }
        if (!std::isfinite(clip_in.playback_speed) || clip_in.playback_speed <= 0.0f) {
            return makeError(FormatErrorCode::InvalidArgument, "Clip playback_speed must be finite positive");
        }

        const auto& first_f = frame_entries_[clip_in.start_frame];
        const auto& last_f  = frame_entries_[static_cast<USize>(*end_frame - 1u)];
        const U64 duration  = (last_f.start_tick + last_f.duration_ticks) - first_f.start_tick;

        ClipEntry entry{};
        entry.id             = clip_in.id;
        entry.start_frame    = clip_in.start_frame;
        entry.frame_count    = clip_in.frame_count;
        entry.repeat_count   = clip_in.repeat_count;
        entry.start_tick     = first_f.start_tick;
        entry.duration_ticks = duration;
        entry.loop_mode      = clip_in.loop_mode;
        entry.flags          = clip_in.flags;
        entry.playback_speed = clip_in.playback_speed;
        entry.name           = pool.intern(clip_in.name);
        entries.push_back(entry);
    }

    std::vector<Byte> out(sizeof(ClipSectionHeader), Byte{0});
    ClipSectionHeader header{};
    header.version    = kClipSectionVersion;
    header.clip_count = static_cast<U32>(entries.size());

    padToAlignment(out, 8u);
    header.clips_offset = static_cast<U32>(out.size());
    for (const auto& entry : entries) {
        appendPod(out, entry);
    }

    const auto pool_bytes = pool.bytes();
    if (!pool_bytes.empty()) {
        header.string_pool_offset = static_cast<U32>(out.size());
        header.string_pool_size   = static_cast<U32>(pool_bytes.size());
        appendBytes(out, pool_bytes);
    }

    std::memcpy(out.data(), &header, sizeof(ClipSectionHeader));
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeBoxSection(
    const std::vector<BoxInput>& boxes_,
    U32 frame_count_
) {
    StringPoolBuilder pool;

    std::vector<BoxEntry> entries;
    entries.reserve(boxes_.size());
    for (const auto& box_in : boxes_) {
        const auto end_frame = checkedAdd(box_in.start_frame, box_in.frame_count);
        if (box_in.frame_count == 0u || !end_frame.has_value() || *end_frame > frame_count_) {
            return makeError(FormatErrorCode::OutOfRange, "BoxInput frame range exceeds frame count");
        }
        BoxEntry entry{};
        entry.id           = box_in.id;
        entry.start_frame  = box_in.start_frame;
        entry.frame_count  = box_in.frame_count;
        entry.shape        = box_in.shape;
        entry.category     = box_in.category;
        entry.flags        = box_in.flags;
        entry.x            = box_in.x;
        entry.y            = box_in.y;
        entry.width        = box_in.width;
        entry.height       = box_in.height;
        entry.rotation_rad = box_in.rotation_rad;
        entry.tag_mask     = box_in.tag_mask;
        entry.name         = pool.intern(box_in.name);
        entry.user_data    = pool.intern(box_in.user_data);
        entries.push_back(entry);
    }

    std::vector<Byte> out(sizeof(BoxSectionHeader), Byte{0});
    BoxSectionHeader header{};
    header.version   = kBoxSectionVersion;
    header.box_count = static_cast<U32>(entries.size());

    if (!entries.empty()) {
        padToAlignment(out, 8u);
        header.boxes_offset = static_cast<U32>(out.size());
        for (const auto& entry : entries) {
            appendPod(out, entry);
        }
    }

    const auto pool_bytes = pool.bytes();
    if (!pool_bytes.empty()) {
        header.string_pool_offset = static_cast<U32>(out.size());
        header.string_pool_size   = static_cast<U32>(pool_bytes.size());
        appendBytes(out, pool_bytes);
    }

    std::memcpy(out.data(), &header, sizeof(BoxSectionHeader));
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeEventSection(
    const std::vector<EventInput>& events_,
    U32 frame_count_
) {
    StringPoolBuilder pool;

    std::vector<EventEntry> entries;
    entries.reserve(events_.size());
    for (const auto& ev_in : events_) {
        const auto end_frame = checkedAdd(ev_in.start_frame, ev_in.frame_count);
        if (ev_in.frame_count == 0u || !end_frame.has_value() || *end_frame > frame_count_) {
            return makeError(FormatErrorCode::OutOfRange, "EventInput frame range exceeds frame count");
        }
        EventEntry entry{};
        entry.id           = ev_in.id;
        entry.start_frame  = ev_in.start_frame;
        entry.frame_count  = ev_in.frame_count;
        entry.flags        = ev_in.flags;
        entry.float_param  = ev_in.float_param;
        entry.int_param    = ev_in.int_param;
        entry.name         = pool.intern(ev_in.name);
        entry.string_param = pool.intern(ev_in.string_param);
        entries.push_back(entry);
    }

    std::vector<Byte> out(sizeof(EventSectionHeader), Byte{0});
    EventSectionHeader header{};
    header.version     = kEventSectionVersion;
    header.event_count = static_cast<U32>(entries.size());

    if (!entries.empty()) {
        padToAlignment(out, 8u);
        header.events_offset = static_cast<U32>(out.size());
        for (const auto& entry : entries) {
            appendPod(out, entry);
        }
    }

    const auto pool_bytes = pool.bytes();
    if (!pool_bytes.empty()) {
        header.string_pool_offset = static_cast<U32>(out.size());
        header.string_pool_size   = static_cast<U32>(pool_bytes.size());
        appendBytes(out, pool_bytes);
    }

    std::memcpy(out.data(), &header, sizeof(EventSectionHeader));
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeStatsSection(
    const MotionStatsInput& stats_,
    U32 clip_count_
) {
    if (!stats_.clip_stats.empty() && stats_.clip_stats.size() != clip_count_) {
        return makeError(FormatErrorCode::InvalidArgument, "clip_stats size must be 0 or clip_count");
    }

    MotionStatsHeader header = stats_.summary;
    header.version           = kStatsSectionVersion;
    header.clip_stats_count  = static_cast<U32>(stats_.clip_stats.size());
    header.clip_stats_offset = stats_.clip_stats.empty()
        ? 0u
        : static_cast<U32>(sizeof(MotionStatsHeader));
    header.reserved          = 0u;

    std::vector<Byte> out;
    out.reserve(sizeof(MotionStatsHeader) + stats_.clip_stats.size() * sizeof(ClipStatsEntry));
    appendPod(out, header);
    for (const auto& entry : stats_.clip_stats) {
        appendPod(out, entry);
    }
    return out;
}

[[nodiscard]] Result<std::vector<Byte>> serializeMetadataSection(
    const MetadataInput& meta_,
    const SpriteAnimDesc& anim_
) {
    StringPoolBuilder pool;

    std::vector<SliceEntry> slices;
    slices.reserve(meta_.slices.size());
    for (const auto& sl_in : meta_.slices) {
        const auto sx_end = checkedAdd(sl_in.x, sl_in.width);
        const auto sy_end = checkedAdd(sl_in.y, sl_in.height);
        if (!sx_end.has_value() || !sy_end.has_value() ||
            *sx_end > anim_.canvas_width || *sy_end > anim_.canvas_height) {
            return makeError(FormatErrorCode::InvalidArgument, "SliceInput exceeds canvas dimensions");
        }
        SliceEntry entry{};
        entry.id            = sl_in.id;
        entry.flags         = sl_in.flags;
        entry.x             = sl_in.x;
        entry.y             = sl_in.y;
        entry.width         = sl_in.width;
        entry.height        = sl_in.height;
        entry.pivot_x       = sl_in.pivot_x;
        entry.pivot_y       = sl_in.pivot_y;
        entry.border_left   = sl_in.border_left;
        entry.border_right  = sl_in.border_right;
        entry.border_top    = sl_in.border_top;
        entry.border_bottom = sl_in.border_bottom;
        entry.name          = pool.intern(sl_in.name);
        slices.push_back(entry);
    }

    std::vector<TagEntry> tags;
    tags.reserve(meta_.tags.size());
    for (const auto& tag_in : meta_.tags) {
        TagEntry entry{};
        entry.key   = pool.intern(tag_in.key);
        entry.value = pool.intern(tag_in.value);
        tags.push_back(entry);
    }

    std::vector<Byte> out(sizeof(MetadataHeader), Byte{0});
    MetadataHeader header{};
    header.version = kMetadataSectionVersion;
    header.flags   = meta_.flags;

    if (!slices.empty()) {
        padToAlignment(out, 8u);
        header.slices = TableSpan{static_cast<U32>(out.size()), static_cast<U32>(slices.size())};
        for (const auto& entry : slices) {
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

} // namespace

Result<MmirBuilder> MmirBuilder::create(MmirHeaderInput header_input_) {
    auto& anim = header_input_.anim;
    if (anim.canvas_width == 0u || anim.canvas_height == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Canvas width and height must be non-zero");
    }
    if (!std::isfinite(anim.pixels_per_unit) || anim.pixels_per_unit <= 0.0f) {
        return makeError(FormatErrorCode::InvalidArgument, "pixels_per_unit must be finite positive");
    }
    if (anim.tick_rate_num == 0u || anim.tick_rate_den == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Rational tick rate must be non-zero");
    }
    if (sectionAlignmentBytes(anim.section_alignment_log2) == 0u) {
        return makeError(FormatErrorCode::InvalidAlignment, "section_alignment_log2 must be in [4, 12]");
    }
    if (header_input_.source_path.size() > std::numeric_limits<U32>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "source_path exceeds 32-bit length");
    }

    MmirBuilder builder;
    builder.header_input = std::move(header_input_);
    return builder;
}

Result<U32> MmirBuilder::addAtlas(AtlasSourceInput atlas_) {
    if (atlas_.atlas_width == 0u || atlas_.atlas_height == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Atlas width and height must be non-zero");
    }
    const U32 index = static_cast<U32>(atlases.size());
    atlases.push_back(std::move(atlas_));
    return index;
}

Result<U32> MmirBuilder::addRegion(SpriteRegionInput region_) {
    if (region_.atlas_index >= atlases.size()) {
        return makeError(FormatErrorCode::OutOfRange, "SpriteRegionInput atlas_index out of range");
    }
    const auto& atlas = atlases[region_.atlas_index];
    const auto rx_end = checkedAdd(region_.source_rect.x, region_.source_rect.width);
    const auto ry_end = checkedAdd(region_.source_rect.y, region_.source_rect.height);
    if (region_.source_rect.width == 0u || region_.source_rect.height == 0u ||
        !rx_end.has_value() || !ry_end.has_value() ||
        *rx_end > atlas.atlas_width || *ry_end > atlas.atlas_height) {
        return makeError(FormatErrorCode::OutOfRange, "SpriteRegionInput source_rect exceeds atlas bounds");
    }
    if (region_.untrimmed_width == 0u) {
        region_.untrimmed_width = region_.source_rect.width;
    }
    if (region_.untrimmed_height == 0u) {
        region_.untrimmed_height = region_.source_rect.height;
    }
    const U32 index = static_cast<U32>(regions.size());
    regions.push_back(std::move(region_));
    return index;
}

Result<U32> MmirBuilder::addLayer(LayerInput layer_) {
    if (layers.size() >= std::numeric_limits<U16>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Layer count exceeds 16-bit limit");
    }
    const I32 cur_index = static_cast<I32>(layers.size());
    if (layer_.parent_layer_index != kNoParentLayer &&
        (layer_.parent_layer_index < 0 || layer_.parent_layer_index >= cur_index)) {
        return makeError(FormatErrorCode::InvalidArgument, "Layer parent_layer_index must precede current layer");
    }
    layers.push_back(std::move(layer_));
    return static_cast<U32>(cur_index);
}

Result<U32> MmirBuilder::addFrame(FrameInput frame_) {
    if (frame_.duration_ticks == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Frame duration_ticks must be >= 1");
    }
    if (frame_.cels.size() > std::numeric_limits<U16>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Frame cel count exceeds 16-bit limit");
    }
    if (!std::isfinite(frame_.root_delta_x) || !std::isfinite(frame_.root_delta_y)) {
        return makeError(FormatErrorCode::InvalidArgument, "Frame root delta must be finite");
    }
    const U32 index = static_cast<U32>(frames.size());
    frames.push_back(std::move(frame_));
    return index;
}

Result<U32> MmirBuilder::addClip(ClipInput clip_) {
    if (clips.size() >= std::numeric_limits<U16>::max()) {
        return makeError(FormatErrorCode::IntegerOverflow, "Clip count exceeds 16-bit limit");
    }
    if (clip_.frame_count == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Clip frame_count must be >= 1");
    }
    const U32 index = static_cast<U32>(clips.size());
    clips.push_back(std::move(clip_));
    return index;
}

Result<void> MmirBuilder::addCollisionBox(BoxInput box_) {
    if (box_.frame_count == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Box frame_count must be >= 1");
    }
    if (!std::isfinite(box_.x) || !std::isfinite(box_.y) ||
        !std::isfinite(box_.width) || !std::isfinite(box_.height) ||
        !std::isfinite(box_.rotation_rad) || box_.width < 0.0f || box_.height < 0.0f) {
        return makeError(FormatErrorCode::InvalidArgument, "Invalid BoxInput geometry");
    }
    boxes.push_back(std::move(box_));
    return {};
}

Result<void> MmirBuilder::addEvent(EventInput event_) {
    if (event_.frame_count == 0u) {
        return makeError(FormatErrorCode::InvalidArgument, "Event frame_count must be >= 1");
    }
    events.push_back(std::move(event_));
    return {};
}

void MmirBuilder::setMotionStats(MotionStatsInput stats_) {
    explicit_stats = std::move(stats_);
}

void MmirBuilder::enableAutoStats(bool enable_) noexcept {
    auto_stats = enable_;
}

void MmirBuilder::setMetadata(MetadataInput metadata_) {
    metadata = std::move(metadata_);
}

Result<void> MmirBuilder::addCustomSection(CustomSectionInput section_) {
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

Result<std::vector<Byte>> MmirBuilder::build() const {
    if (atlases.empty() || layers.empty() || frames.empty()) {
        return makeError(FormatErrorCode::InvalidArgument, "MMIR requires at least 1 atlas, 1 layer, and 1 frame");
    }

    // If caller didn't explicitly add a clip, automatically synthesize a default "default" clip spanning all frames.
    std::vector<ClipInput> effective_clips = clips;
    if (effective_clips.empty()) {
        effective_clips.push_back(ClipInput{
            .id             = 0u,
            .start_frame    = 0u,
            .frame_count    = static_cast<U32>(frames.size()),
            .repeat_count   = 0u,
            .loop_mode      = LoopMode::Forward,
            .flags          = ClipFlag::None,
            .playback_speed = 1.0f,
            .name           = "default",
        });
    }

    // Build FrameEntry[] and draw-order sorted CelEntry[]
    std::vector<FrameEntry> frame_entries;
    std::vector<CelEntry>   cel_entries;
    frame_entries.reserve(frames.size());

    U64 tick_cursor        = 0u;
    bool uniform_duration  = true;
    const U32 first_dur    = frames[0].duration_ticks;
    bool any_root_motion   = false;
    bool any_non_normal    = false;
    bool any_rot_or_scale  = false;
    U32 min_dur            = std::numeric_limits<U32>::max();
    U32 max_dur            = 0u;
    U32 max_cels           = 0u;
    F32 total_root_dx      = 0.0f;
    F32 total_root_dy      = 0.0f;
    std::unordered_set<U32> unique_regions;
    Aabb2 global_bounds{};
    bool global_bounds_init = false;

    for (const auto& layer : layers) {
        if (layer.blend_mode != BlendMode2D::Normal) {
            any_non_normal = true;
        }
    }

    for (USize fi = 0u; fi < frames.size(); ++fi) {
        const auto& fin = frames[fi];
        if (fin.duration_ticks != first_dur) {
            uniform_duration = false;
        }
        min_dur = std::min(min_dur, fin.duration_ticks);
        max_dur = std::max(max_dur, fin.duration_ticks);
        max_cels = std::max(max_cels, static_cast<U32>(fin.cels.size()));

        if (fin.root_delta_x != 0.0f || fin.root_delta_y != 0.0f) {
            any_root_motion = true;
            total_root_dx += fin.root_delta_x;
            total_root_dy += fin.root_delta_y;
        }

        if (fin.linked_source_frame != kNoLinkedFrame && fin.linked_source_frame >= frames.size()) {
            return makeError(FormatErrorCode::OutOfRange, "Frame linked_source_frame out of range");
        }

        FrameEntry fentry{};
        fentry.start_tick          = tick_cursor;
        fentry.duration_ticks      = fin.duration_ticks;
        fentry.first_cel_index     = static_cast<U32>(cel_entries.size());
        fentry.cel_count           = static_cast<U16>(fin.cels.size());
        fentry.flags               = fin.flags;
        if (fin.root_delta_x != 0.0f || fin.root_delta_y != 0.0f) {
            fentry.flags |= FrameFlag::HasRootMotion;
        }
        fentry.root_delta_x        = fin.root_delta_x;
        fentry.root_delta_y        = fin.root_delta_y;
        fentry.linked_source_frame = fin.linked_source_frame;
        frame_entries.push_back(fentry);

        const auto next_tick = checkedAdd(tick_cursor, fin.duration_ticks);
        if (!next_tick.has_value()) {
            return makeError(FormatErrorCode::IntegerOverflow, "Total duration ticks overflow");
        }
        tick_cursor = *next_tick;

        std::vector<CelEntry> frame_cels;
        frame_cels.reserve(fin.cels.size());
        for (const auto& cin : fin.cels) {
            if (cin.layer_index >= layers.size()) {
                return makeError(FormatErrorCode::OutOfRange, "Cel layer_index out of range");
            }
            if (cin.region_index >= regions.size()) {
                return makeError(FormatErrorCode::OutOfRange, "Cel region_index out of range");
            }
            CelEntry centry{};
            centry.layer_index         = cin.layer_index;
            centry.z_offset            = cin.z_offset;
            centry.flip_flags          = cin.flip_flags;
            centry.blend_mode_override = cin.blend_mode_override;
            centry.opacity             = cin.opacity;
            centry.flags               = cin.flags;
            centry.region_index        = cin.region_index;
            centry.tint                = cin.tint;
            centry.offset_x            = cin.offset_x;
            centry.offset_y            = cin.offset_y;
            centry.scale_x             = cin.scale_x;
            centry.scale_y             = cin.scale_y;
            centry.rotation_rad        = cin.rotation_rad;
            centry.pivot_x             = cin.pivot_x;
            centry.pivot_y             = cin.pivot_y;

            if (hasFlag(centry.flags, CelFlag::OverrideBlendMode) &&
                centry.blend_mode_override != BlendMode2D::Normal) {
                any_non_normal = true;
            }
            if (centry.rotation_rad != 0.0f || centry.scale_x != 1.0f || centry.scale_y != 1.0f) {
                any_rot_or_scale = true;
            }
            unique_regions.insert(centry.region_index);
            expandBoundsForCel(global_bounds, global_bounds_init, centry, regions[centry.region_index]);
            frame_cels.push_back(centry);
        }

        // Sort cels deterministically in ascending draw order: (layer.z_order + cel.z_offset, cel.layer_index)
        std::stable_sort(
            frame_cels.begin(),
            frame_cels.end(),
            [this](const CelEntry& lhs_, const CelEntry& rhs_) noexcept {
                const I64 lhs_z = static_cast<I64>(layers[lhs_.layer_index].z_order) + lhs_.z_offset;
                const I64 rhs_z = static_cast<I64>(layers[rhs_.layer_index].z_order) + rhs_.z_offset;
                if (lhs_z != rhs_z) {
                    return lhs_z < rhs_z;
                }
                return lhs_.layer_index < rhs_.layer_index;
            }
        );

        for (const auto& centry : frame_cels) {
            cel_entries.push_back(centry);
        }
    }

    // Serialize FRMS section
    std::vector<Byte> frms_bytes(sizeof(FrameSectionHeader), Byte{0});
    FrameSectionHeader frms_header{};
    frms_header.version     = kFrameSectionVersion;
    frms_header.frame_count = static_cast<U32>(frame_entries.size());
    frms_header.cel_count   = static_cast<U32>(cel_entries.size());

    padToAlignment(frms_bytes, 8u);
    frms_header.frames_offset = static_cast<U32>(frms_bytes.size());
    for (const auto& fe : frame_entries) {
        appendPod(frms_bytes, fe);
    }

    if (!cel_entries.empty()) {
        padToAlignment(frms_bytes, 8u);
        frms_header.cels_offset = static_cast<U32>(frms_bytes.size());
        for (const auto& ce : cel_entries) {
            appendPod(frms_bytes, ce);
        }
    }
    std::memcpy(frms_bytes.data(), &frms_header, sizeof(FrameSectionHeader));

    SpriteAnimDesc anim = header_input.anim;
    anim.frame_count                  = static_cast<U32>(frame_entries.size());
    anim.total_duration_ticks         = tick_cursor;
    anim.layer_count                  = static_cast<U16>(layers.size());
    anim.clip_count                   = static_cast<U16>(effective_clips.size());
    anim.atlas_count                  = static_cast<U32>(atlases.size());
    anim.cel_count                    = static_cast<U32>(cel_entries.size());
    anim.default_frame_duration_ticks = uniform_duration ? first_dur : 0u;
    anim.reserved0                    = 0u;
    anim.reserved1                    = 0u;

    const U32 sec_align = sectionAlignmentBytes(anim.section_alignment_log2);

    std::vector<BuiltSection> built_sections;

    auto atls_bytes = serializeAtlasSection(atlases, regions);
    if (!atls_bytes.has_value()) {
        return std::unexpected(atls_bytes.error());
    }
    built_sections.push_back(BuiltSection{SectionId::AtlasRefs, sec_align, std::move(*atls_bytes)});

    auto clip_bytes = serializeClipSection(effective_clips, frame_entries);
    if (!clip_bytes.has_value()) {
        return std::unexpected(clip_bytes.error());
    }
    built_sections.push_back(BuiltSection{SectionId::Clips, sec_align, std::move(*clip_bytes)});

    auto layr_bytes = serializeLayerSection(layers);
    if (!layr_bytes.has_value()) {
        return std::unexpected(layr_bytes.error());
    }
    built_sections.push_back(BuiltSection{SectionId::Layers, sec_align, std::move(*layr_bytes)});

    if (!boxes.empty()) {
        auto bbox_bytes = serializeBoxSection(boxes, anim.frame_count);
        if (!bbox_bytes.has_value()) {
            return std::unexpected(bbox_bytes.error());
        }
        built_sections.push_back(BuiltSection{SectionId::CollisionBoxes, sec_align, std::move(*bbox_bytes)});
    }

    if (!events.empty()) {
        auto evnt_bytes = serializeEventSection(events, anim.frame_count);
        if (!evnt_bytes.has_value()) {
            return std::unexpected(evnt_bytes.error());
        }
        built_sections.push_back(BuiltSection{SectionId::Events, sec_align, std::move(*evnt_bytes)});
    }

    if (explicit_stats.has_value()) {
        auto stat_bytes = serializeStatsSection(*explicit_stats, anim.clip_count);
        if (!stat_bytes.has_value()) {
            return std::unexpected(stat_bytes.error());
        }
        built_sections.push_back(BuiltSection{SectionId::MotionStats, sec_align, std::move(*stat_bytes)});
    } else if (auto_stats) {
        MotionStatsInput computed{};
        computed.summary.flags = MotionStatsFlag::HasClipBounds;
        if (global_bounds_init) {
            computed.summary.flags |= MotionStatsFlag::HasGlobalBounds;
            computed.summary.global_bounds = global_bounds;
        }
        if (any_non_normal) {
            computed.summary.flags |= MotionStatsFlag::UsesNonNormalBlend;
        }
        if (any_rot_or_scale) {
            computed.summary.flags |= MotionStatsFlag::UsesRotationOrScale;
        }
        if (atlases.size() > 1u) {
            computed.summary.flags |= MotionStatsFlag::HasMultiAtlas;
        }
        if (any_root_motion) {
            computed.summary.flags |= MotionStatsFlag::HasRootMotion;
        }
        computed.summary.min_frame_duration_ticks = min_dur;
        computed.summary.max_frame_duration_ticks = max_dur;
        computed.summary.max_cels_per_frame       = max_cels;
        computed.summary.unique_region_count      = static_cast<U32>(unique_regions.size());
        computed.summary.total_root_delta_x       = total_root_dx;
        computed.summary.total_root_delta_y       = total_root_dy;

        computed.clip_stats.reserve(effective_clips.size());
        for (U32 ci = 0u; ci < effective_clips.size(); ++ci) {
            const auto& cin = effective_clips[ci];
            ClipStatsEntry cs{};
            cs.clip_index = ci;
            bool clip_bounds_init = false;
            for (U32 f = cin.start_frame; f < cin.start_frame + cin.frame_count; ++f) {
                const auto& fe = frame_entries[f];
                cs.max_cels_per_frame = std::max<U32>(cs.max_cels_per_frame, fe.cel_count);
                cs.root_delta_x += fe.root_delta_x;
                cs.root_delta_y += fe.root_delta_y;
                for (U32 c = 0u; c < fe.cel_count; ++c) {
                    const auto& ce = cel_entries[fe.first_cel_index + c];
                    expandBoundsForCel(cs.bounds, clip_bounds_init, ce, regions[ce.region_index]);
                }
            }
            computed.clip_stats.push_back(cs);
        }

        auto stat_bytes = serializeStatsSection(computed, anim.clip_count);
        if (!stat_bytes.has_value()) {
            return std::unexpected(stat_bytes.error());
        }
        built_sections.push_back(BuiltSection{SectionId::MotionStats, sec_align, std::move(*stat_bytes)});
    }

    if (metadata.has_value()) {
        auto meta_bytes = serializeMetadataSection(*metadata, anim);
        if (!meta_bytes.has_value()) {
            return std::unexpected(meta_bytes.error());
        }
        built_sections.push_back(BuiltSection{SectionId::Metadata, sec_align, std::move(*meta_bytes)});
    }

    for (const auto& custom : custom_sections) {
        built_sections.push_back(BuiltSection{custom.id, custom.alignment, custom.payload});
    }

    // Place FRMS last (bulk frame & cel stream), aligned to section_alignment_log2
    built_sections.push_back(BuiltSection{SectionId::Frames, sec_align, std::move(frms_bytes)});

    std::vector<Byte> out(kHeaderSize, Byte{0});
    if (!header_input.source_path.empty()) {
        const auto* ptr = reinterpret_cast<const Byte*>(header_input.source_path.data());
        appendBytes(out, std::span<const Byte>(ptr, header_input.source_path.size()));
    }

    padToAlignment(out, kTableAlignment);
    const U64 section_table_offset = out.size();
    out.resize(out.size() + built_sections.size() * sizeof(SectionEntry), Byte{0});

    std::vector<SectionEntry> entries;
    entries.reserve(built_sections.size());
    for (const auto& sec : built_sections) {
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
        const U64 offset = section_table_offset + static_cast<U64>(i) * sizeof(SectionEntry);
        std::memcpy(out.data() + static_cast<USize>(offset), &entries[i], sizeof(SectionEntry));
    }

    FileHeader header{};
    header.magic                = kMagic;
    header.format_major         = kFormatMajor;
    header.format_minor         = kFormatMinor;
    header.header_size          = kHeaderSize;
    header.flags                = HeaderFlag::Complete;
    if (uniform_duration) {
        header.flags |= HeaderFlag::UniformFrameDuration;
    }
    if (layers.size() > 1u) {
        header.flags |= HeaderFlag::HasMultiLayer;
    }
    if (!boxes.empty()) {
        header.flags |= HeaderFlag::HasCollisionBoxes;
    }
    if (!events.empty()) {
        header.flags |= HeaderFlag::HasEvents;
    }
    if (any_root_motion) {
        header.flags |= HeaderFlag::HasRootMotion;
    }
    if (metadata.has_value() && !metadata->slices.empty()) {
        header.flags |= HeaderFlag::HasSlices;
    }
    header.importer_version     = header_input.importer_version;
    header.analysis_version     = header_input.analysis_version;
    header.source_codec         = header_input.source_codec;
    header.file_size            = out.size();
    header.section_table_offset = section_table_offset;
    header.section_count        = static_cast<U32>(entries.size());
    header.source_file_size     = header_input.source_file_size;
    header.source_content_hash  = header_input.source_content_hash;
    header.cache_key            = header_input.cache_key;
    header.source_path_offset   = header_input.source_path.empty() ? 0u : kSourcePathOffset;
    header.source_path_size     = static_cast<U32>(header_input.source_path.size());
    header.anim                 = anim;
    header.header_crc32c        = computeHeaderCrc32c(header);

    std::memcpy(out.data(), &header, sizeof(FileHeader));

    auto check = validateContainer(out);
    if (!check.has_value()) {
        return std::unexpected(check.error());
    }

    return out;
}

} // namespace Melosyne::Format::Mmir

# `.mmir` — Melosyne Motion Intermediate Representation (2D Sprite Animation) v1.0

## 1. Design Goals

`.mmir` (`Melosyne::Format::Mmir`) is a **lossless, compact, fast-to-read intermediate container specifically for 2D sprite animations** (flipbooks, Aseprite files, TexturePacker sheets, GIF/APNG/image sequences). It decouples animation timing, layering, hitboxes, and events from raw pixel storage (which lives in `.miir` texture assets).

| Goal | Mechanism in `.mmir` v1.0 |
| :--- | :--- |
| **Fast reading** | Front-loaded 256 B `FileHeader` + `source_path` + `SectionTable`; compact default 64 B alignment (`section_alignment_log2 = 6`) avoids 4 KB page waste on small sprites (a typical 8-frame sprite fits in < 2 KB); `validateHeaderPrefix` scans headers in 256 B. |
| **Fast playback & lookup** | Strictly increasing `FrameEntry::start_tick` prefix sums enable **O(1)** lookup when `HeaderFlag::UniformFrameDuration` is set and **O(log N)** binary search for variable frame durations; `CelEntry[]` within each frame is pre-sorted in ascending draw order for zero-sort zero-copy `std::span<const CelEntry>` rendering. |
| **Lossless sprite preservation** | Exact rational tick rate (`tick_rate_num / tick_rate_den`, e.g. `1000/1` ms or `60/1` fps); per-frame variable durations; lossless atlas trim offsets (`trim_offset_x/y`, `untrimmed_width/height`) and packer rotation flags (`FlipFlags`); multi-layer hierarchy, blend modes, per-cel tint/scale/rotation/pivot; explicit `CoordinateOrigin2D` (`TopLeftYDown` / `BottomLeftYUp`). |
| **Game & post-processing ready** | Multi-clip/tag slicing (`CLIP`) with `Once`/`Forward`/`Reverse`/`PingPong`/`PingPongReverse`; per-frame 2D collision boxes & sockets (`BBOX`: `Hitbox`/`Hurtbox`/`Pushbox`/`Grabbox`/`Trigger`/`Socket`); instant & state-span events (`EVNT`); precomputed global & per-clip 2D AABBs, max cels per frame, and root-motion sums (`STAT`); named 9-slice/pivot slices & UTF-8 tag pool (`META`); forward-compatible custom sections. |
| **Incremental caching & integrity** | Two-level SHA-256 cache invalidation (`source_content_hash` + `cache_key`), per-atlas `asset_hash` dependency tracking (`ATLS`), `HeaderFlag::Complete`, and CRC-32C over header and every section. |

---

## 2. Binary Layout Overview

All integers and floats are **Little-Endian**. All structs have zero implicit padding.

```text
+-------------------------------------------------------------------+
| 0x0000 .. 0x00FF : FileHeader (256 B)                             |
|                    - Magic "MELMIR\0\0", version 1.0, flags       |
|                    - Two-level SHA-256 cache keys & provenance    |
|                    - Inline SpriteAnimDesc (64 B @ 0x0090)        |
|                    - header_crc32c (@ 0x008C)                     |
+-------------------------------------------------------------------+
| 0x0100 ..        : UTF-8 source_path (source_path_size B)         |
+-------------------------------------------------------------------+
| [8 B aligned]    : SectionTable (section_count * 40 B)            |
+-------------------------------------------------------------------+
| [2^log2 aligned] : Required Sections                              |
|                    - ATLS: Atlas sources & sprite regions         |
|                    - CLIP: Named clips / tags & loop modes        |
|                    - LAYR: Layer hierarchy, z-order, blend modes  |
|                    - FRMS: Timeline frames & draw-sorted cels     |
|                    Optional Sections                              |
|                    - BBOX: 2D hitboxes, hurtboxes, sockets        |
|                    - EVNT: Frame events & state windows           |
|                    - STAT: 2D AABBs, cel budgets, root motion     |
|                    - META: Named slices (9-slice/pivot) & tags    |
|                    - Custom forward-compatible sections           |
+-------------------------------------------------------------------+
```

---

## 3. Core Structures

### 3.1 `FileHeader` (256 B) & `SpriteAnimDesc` (64 B @ `0x0090`)

- `FileHeader`: matches the common `MelosyneFormat` header layout (`magic` `"MELMIR\0\0"`, `format_major = 1`, `format_minor = 0`, `header_size = 256`, `flags`, `importer_version`, `analysis_version`, `source_codec`, `file_size`, `section_table_offset`, `section_count`, `source_file_size`, `source_content_hash`, `cache_key`, `source_path_offset`, `source_path_size`, `header_crc32c`, inline `anim`).
- `SpriteAnimDesc`:
  - Canvas & scale: `canvas_width`, `canvas_height`, `pixels_per_unit`, `default_pivot_x/y`, `origin` (`TopLeftYDown` / `BottomLeftYUp`).
  - Timebase: `tick_rate_num`, `tick_rate_den`, `frame_count`, `total_duration_ticks`, `default_frame_duration_ticks` (set when `HeaderFlag::UniformFrameDuration` holds).
  - Counts & alignment: `layer_count`, `clip_count`, `atlas_count`, `cel_count`, `section_alignment_log2` (`[4, 12]`, default `6` = 64 B).

### 3.2 Sections

1. **`ATLS` (`AtlasRefs`)**:
   - `AtlasSourceEntry` (64 B): external `.miir` / texture path, logical name, `asset_hash` (SHA-256), `atlas_width`, `atlas_height`, `AtlasRefFlag`.
   - `SpriteRegionEntry` (56 B): `atlas_index`, `source_rect` (`RectU32`), `trim_offset_x/y`, `untrimmed_width/height`, `FlipFlags` (including atlas-packer rotation), `StringRef name`.
2. **`CLIP` (`Clips`)**:
   - `ClipEntry` (48 B): `start_frame`, `frame_count`, precomputed `start_tick` & `duration_ticks`, `repeat_count` (`0` = infinite), `LoopMode`, `ClipFlag`, `playback_speed`, `StringRef name`.
3. **`LAYR` (`Layers`)**:
   - `LayerEntry` (40 B): topological `parent_layer_index` (`-1` or `< index`), `z_order`, `LayerFlag`, `BlendMode2D`, `opacity`, `name`, `user_tag`.
4. **`FRMS` (`Frames`)**:
   - `FrameEntry` (32 B): cumulative `start_tick`, `duration_ticks >= 1`, contiguous `first_cel_index` / `cel_count`, `FrameFlag`, `root_delta_x/y`, optional `linked_source_frame`.
   - `CelEntry` (48 B): `layer_index`, `z_offset`, `flip_flags`, `blend_mode_override`, `opacity`, `CelFlag`, `region_index`, `ColorRgba8 tint`, `offset_x/y`, `scale_x/y`, `rotation_rad`, `pivot_x/y`. Sorted deterministically by `(layer.z_order + cel.z_offset, layer_index)`.
5. **`BBOX` (`CollisionBoxes`)**:
   - `BoxEntry` (56 B): `start_frame`, `frame_count`, `BoxShape2D` (`Rect`/`OrientedRect`/`Circle`/`Capsule`/`Point`), `BoxCategory2D` (`Hitbox`/`Hurtbox`/`Pushbox`/`Grabbox`/`Trigger`/`Socket`), `BoxFlag`, `x/y/width/height/rotation_rad`, `tag_mask`, `name`, `user_data`.
6. **`EVNT` (`Events`)**:
   - `EventEntry` (48 B): `start_frame`, `frame_count`, `EventFlag::IsStateSpan`, `float_param`, `int_param`, `name`, `string_param`.
7. **`STAT` (`MotionStats`)**:
   - `MotionStatsHeader` (64 B) + optional `ClipStatsEntry[]` (32 B): global & per-clip 2D `Aabb2`, `min/max_frame_duration_ticks`, `max_cels_per_frame`, `unique_region_count`, `total_root_delta_x/y`, and batching hint flags (`UsesNonNormalBlend`, `UsesRotationOrScale`, `HasMultiAtlas`, `HasRootMotion`).
8. **`META` (`Metadata`)**:
   - `SliceEntry` (56 B, 9-slice borders & pivot) + `TagEntry` (16 B) + deduplicated UTF-8 string pool.

---

## 4. C++23 Library API

- `Melosyne::Format::Motion` (`Core/MotionTypes.hpp`): Shared 2D geometry, color, blend mode, flip/loop/box enums.
- `Melosyne::Format::Mmir` (`Mmir/Mmir.hpp`): `validateHeaderPrefix`, `validateContainer`, `MmirView`, typed views (`FrameSectionView::frameCels`, `findFrameAtTick`, `sampleClipFrame`, `BoxSectionView::activeBoxesAtFrame`, `EventSectionView::activeEventsAtFrame`), and `MmirBuilder` (with `enableAutoStats`).

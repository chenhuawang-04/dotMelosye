# `.miir` — Melosyne Image Intermediate Representation v1.0

## 1. Design Goals

`.miir` (`Melosyne::Format::Miir`) is a **lossless, import-settings-independent, platform-independent** intermediate image/texture container designed for game engine import, post-processing, editor inspection, and asset cooking pipelines.

| Goal | Mechanism in `.miir` v1.0 |
| :--- | :--- |
| **Fast reading** | Front-loaded 256 B `FileHeader` + `source_path` + `SectionTable` + `SUBR`/`STAT`/`COLR`/`THMB` before `PIXL`; configurable `pixel_alignment_log2` (`16 B .. 4096 B`) avoids 4 KB bloat on small UI sprites while preserving 4 KB page alignment for `mmap`/DirectStorage on large textures. |
| **Fast decoding** | Zero-decode direct access for uncompressed `Linear` (configurable GPU-friendly `row_pitch_alignment`, e.g. 64 B / 256 B) and `Tiled` layouts; O(1) tile indexing (`TTBL`) for partial crop reads and multi-threaded per-tile LZ4/Zstd + reversible spatial filter (`Sub`/`Paeth`/`ByteShuffle`) decoding; precomputed mip chain (`SUBR`) and instant thumbnail (`THMB`). |
| **Maximum quality preservation** | Format-preserving lossless pixel storage (`8/16-bit Unorm/Snorm/Uint`, `16-bit IEEE-754 Float`, `32-bit Float/Uint`, 1–4 channels); unambiguous `ColorPrimaries`, `TransferFunction`, `AlphaMode` (`Opaque`/`Straight`/`Premultiplied`/`ChannelData`), `PixelSemantic`, `NormalConvention`, per-channel `ChannelSemantic[4]`, CIE xy chromaticities, HDR mastering metadata, and raw ICC profile blob (`COLR`). |
| **Post-processing friendly** | Precomputed per-channel statistics, luminance, dominant color, opaque bounding box, NaN/Inf/HDR/grayscale/binary-alpha flags (`STAT`), per-channel linear/log histograms (`HIST`), sprite/atlas regions, 9-slice UI borders, pivots, DPI, and UTF-8 key-value tags (`META`), plus forward-compatible custom sections. |
| **Incremental caching & integrity** | Two-level cache invalidation (`source_content_hash` + `cache_key` + `importer_version` + `analysis_version`), atomic completion marker (`HeaderFlag::Complete`), and CRC-32C verification across header, sections, linear subresources, and individual tiles. |

---

## 2. Binary Layout Overview

All integers and floating-point values are **Little-Endian**. All structs have explicit natural alignment and zero implicit padding.

```text
+-------------------------------------------------------------------+
| 0x0000 .. 0x00FF : FileHeader (256 B)                             |
|                    - Magic "MELIIR\0\0", version 1.0, flags       |
|                    - Provenance & 2-level SHA-256 cache keys      |
|                    - Inline ImageDesc (64 B @ 0x0090)             |
|                    - header_crc32c (@ 0x008C)                     |
+-------------------------------------------------------------------+
| 0x0100 ..        : UTF-8 source_path (source_path_size B)         |
+-------------------------------------------------------------------+
| [8 B aligned]    : SectionTable (section_count * 40 B)            |
+-------------------------------------------------------------------+
| [64 B aligned]   : Front-loaded Index, Metadata & Preview         |
|                    - SUBR (required): SubresourceTable            |
|                    - TTBL (if Tiled): TileTable                   |
|                    - COLR (optional): Colorimetry / HDR / ICC     |
|                    - STAT (optional): Per-channel & bounds stats  |
|                    - META (optional): Regions / 9-Slice / Tags    |
|                    - HIST (optional): Per-channel histogram       |
|                    - THMB (optional): Asset-browser thumbnail     |
|                    - Custom forward-compatible sections           |
+-------------------------------------------------------------------+
| [2^log2 aligned] : PIXL (required): Pixel Payloads                |
|                    - Default 4096 B (log2=12) for page-aligned    |
|                      mmap / DirectStorage                         |
|                    - Compact 64 B (log2=6) for small UI sprites   |
+-------------------------------------------------------------------+
```

Because `FileHeader`, `source_path`, `SectionTable`, and all small metadata/thumbnail sections are placed at the front of the file, an asset browser or cooker checking cache freshness or rendering previews reads only the file prefix without seeking past multi-megabyte `PIXL` payloads.

---

## 3. Core Structures

### 3.1 `FileHeader` (256 B)

| Offset | Size | Field | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | 8 | `magic` | `"MELIIR\0\0"` |
| `0x08` | 2 | `format_major` | `1` |
| `0x0A` | 2 | `format_minor` | `0` |
| `0x0C` | 4 | `header_size` | `256` |
| `0x10` | 4 | `flags` | `HeaderFlag` bitmask (`Complete`, `HasMipChain`, `TiledStorage`, `CompressedPixels`, `HasThumbnail`, `HasColorProfile`) |
| `0x14` | 4 | `importer_version` | Importer algorithm version |
| `0x18` | 4 | `analysis_version` | Analysis (`STAT`/`HIST`/`THMB`) version |
| `0x1C` | 2 | `source_codec` | `SourceImageCodec` (`Png`, `Exr`, `Tiff`, `Psd`, …) |
| `0x1E` | 1 | `source_bit_depth` | Original bit depth per channel (e.g. 8, 10, 12, 16, 32) |
| `0x1F` | 1 | `source_channel_count` | Original channel count (1..4) |
| `0x20` | 8 | `file_size` | Exact total file byte size |
| `0x28` | 8 | `section_table_offset` | 8-byte aligned offset to `SectionEntry[]` |
| `0x30` | 4 | `section_count` | Number of sections (`>= 2`) |
| `0x34` | 1 | `source_orientation` | EXIF orientation (`0..8`) |
| `0x35` | 3 | `reserved_pad` | Zero |
| `0x38` | 8 | `source_file_size` | Source asset byte size |
| `0x40` | 32 | `source_content_hash` | SHA-256 of source asset bytes |
| `0x60` | 32 | `cache_key` | SHA-256 incremental cache key |
| `0x80` | 8 | `source_path_offset` | `0x0100` when `source_path_size > 0`, else `0` |
| `0x88` | 4 | `source_path_size` | UTF-8 byte length (no NUL terminator) |
| `0x8C` | 4 | `header_crc32c` | CRC-32C over `[0x00..0xFF]` with `header_crc32c = 0` |
| `0x90` | 64 | `image` | Inline `ImageDesc` |
| `0xD0` | 48 | `reserved` | Zero |

### 3.2 `ImageDesc` (64 B)

- Dimensions: `width`, `height`, `depth`, `array_layers`, `mip_levels`, `face_count` (`6` for `Cube`/`CubeArray`, `1` otherwise), `dimension` (`Dim1D`, `Dim2D`, `Dim3D`, `Cube`, `Dim2DArray`, `CubeArray`).
- Pixel format & colorimetry: `pixel_format` (31 lossless formats from `R8Unorm` through `Rgba16Float`, `Rgba16Snorm`, `Rgba32Float`, `Rgba32Uint`), `color_primaries`, `transfer_function`, `alpha_mode`, `pixel_semantic`, `normal_convention`, `channel_semantics[4]`, `custom_gamma`.
- Storage & alignment: `storage_layout` (`Linear` or `Tiled`), `default_compression` (`None`, `Lz4`, `Zstd`), `default_filter` (`None`, `Sub`, `Up`, `Average`, `Paeth`, `ByteShuffle`, `DeltaByteShuffle`), `pixel_alignment_log2` (`[4, 12]`), `tile_width`/`tile_height` (power-of-2 in `[16, 1024]` for `Tiled`, `0` for `Linear`), `row_pitch_alignment` (power-of-2 in `[1, 4096]` for `Linear`), `total_uncompressed_bytes`, `subresource_count`.

---

## 4. Subresource & Tile Addressing

### 4.1 Canonical Subresource Index (`SUBR`)

```text
index = (array_layer * face_count + face_index) * mip_levels + mip_level
```

Each `SubresourceDesc` (72 B) stores exact mip dimensions, `row_pitch`, `slice_pitch` (64-bit, overflow-safe even at 16K `RGBA32Float`), `pixel_offset` relative to `PIXL`, `stored_size`, `uncompressed_size`, `first_tile_index`, `tile_count`, per-subresource `crc32c`, `compression`, `filter`, and `SubresourceFlag`.

### 4.2 Canonical Tile Index (`TTBL`)

For `StorageLayout::Tiled`, each subresource is divided into a `(tiles_x, tiles_y, depth)` grid where `tiles_x = ceil(width / tile_width)` and `tiles_y = ceil(height / tile_height)`. Edge tiles are **not padded** (`valid_width <= tile_width`, `valid_height <= tile_height`).

```text
global_tile_index = first_tile_index + (slice_z * tiles_y + tile_y) * tiles_x + tile_x
```

Each `TileEntry` (32 B) carries its own `pixel_offset`, `stored_size`, `uncompressed_size`, `compression`, `filter`, and `crc32c`, enabling adaptive per-tile compression (storing incompressible tiles raw while compressing smooth tiles) and lock-free multi-threaded decoding.

---

## 5. Optional Sections

- **`COLR` (ColorProfile)**: `ColorProfileHeader` (80 B) storing CIE 1931 xy chromaticities, HDR mastering luminance (`white_point_nits`, `max/min_luminance_nits`, `MaxCLL`, `MaxFALL`, `exposure_ev`), plus optional raw ICC profile blob.
- **`STAT` (ImageStats)**: `ImageStatsHeader` (96 B) + `channel_count * ChannelStats` (40 B: `min`, `max`, `mean`, `std_dev`, `p01`, `p99`), opaque bounding box (`x, y, width, height`), average/log-average/min/max luminance, dominant RGBA color, NaN/Inf pixel counts, and cooker shortcut flags (`IsGrayscale`, `IsOpaque`, `IsBinaryAlpha`, `HasHdrValues`, `HasNegativeValues`).
- **`THMB` (Thumbnail)**: `ThumbnailHeader` (32 B) + compact preview image (typically `RGBA8Unorm` sRGB) for instant asset browser display even for giant HDR textures.
- **`META` (Metadata)**: `MetadataHeader` (64 B) + `RegionEntry[]` (56 B: sprite/atlas rect, pivot, 9-slice borders, name) + `TagEntry[]` (16 B) + deduplicated UTF-8 string pool.
- **`HIST` (Histogram)**: `HistogramHeader` (32 B) + `channel_count * bin_count * U32` (linear or `LogScale` EV range).

---

## 6. C++23 Library API

- `Melosyne::Format::Image` (`Core/ImageTypes.hpp`): Shared pixel format enums, `constexpr` bit-exact IEEE-754 `float16ToFloat32` / `float32ToFloat16`, mip/subresource math, and zero-copy `StridedImageView<ChannelT>` with C++23 `operator[y, x, c]` and `std::mdspan`.
- `Melosyne::Format::Miir` (`Miir/Miir.hpp`): `validateHeaderPrefix`, `validateContainer`, `MiirView`, typed section views, and `MiirBuilder`.

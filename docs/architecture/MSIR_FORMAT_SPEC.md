# MSIR Format Specification (`.msir`, v1.0)

`MSIR`（Melosyne SFX Intermediate Representation）是面向**短音效（UI、脚步、打击、枪声、拟音、短循环音效）**的无损、平台无关、导入设置无关的紧凑中转音频格式，与面向长音频流式读写的 `.mair` 互补。

## 1. 设计原则与与 `.mair` 的分工

- **极简扁平前置布局**：无 `SectionTable`、无 `BlockTable`、无 4096 字节头部填充空洞。20 ms 单声道音效可完整落入单个 4 KB 页内。
- **核心分析全量内联**：峰值、真峰值、整体 RMS、**有效发声区 RMS（`active_rms`）**、DC 偏置、削波数、峰值帧、**瞬态起音帧（`attack_frame`）**及首尾静音帧全部内联于前 256 字节 `FileHeader`，资源浏览器扫描数万音效只需读头部即可。
- **严格零堆分配解析**：`MsirView` 仅持有栈上 `FileHeader` 与原始 `std::span<const Byte>`。
- **与 `.mair` 一致的无损保真规则**：复用 `MelosyneFormat/Core/AudioTypes.hpp` 中的 `SampleFormat`（`Int16`、`Int24Packed`、`Int32`、`Float32`、`Float64`）、声道掩码/角色与零拷贝交错二维视图。

## 2. 物理布局

```text
Offset 0x0000  FileHeader (256B, 8B 对齐，内联 SfxTrackDesc / SfxLoopRange / SfxAnalysis / 直接偏移)
Offset 0x0100  SourcePath UTF-8 bytes（紧接头部，无 4KB 空洞）
(8B aligned)   ChannelRole[channel_count]（可选，仅 channel_roles_offset != 0）
(8B aligned)   TagEntry[tag_count] + Tag StringPool（可选，仅 tag_count > 0）
(16B aligned)  MiniWaveform Preview（可选，MonoMixed 或 PerChannel 固定桶数 Min/Max F32）
(默认 64B 对齐) Contiguous Interleaved PCM Payload（未压缩连续 PCM 或整段单块无损压缩流）
```

## 3. 完整性与三段校验

- `header_crc32c`：覆盖 256B `FileHeader`（计算时自身置 0）；同时要求 `HeaderFlag::Complete` 置位。
- `metadata_crc32c`：覆盖 `[0x0100, samples_offset)` 全部元数据与微缩波形区。
- `samples_crc32c`：覆盖 `[samples_offset, samples_offset + samples_stored_size)` 采样负载区。
- `validateHeaderPrefix(...)` 允许仅读取前 256 字节完成头部与分析指标校验，无需加载 PCM 数据。

## 4. C++23 模块结构

- `include/MelosyneFormat/Core/AudioTypes.hpp`：`.mair` 与 `.msir` 共享的音频基础枚举、Int24 编解码与 `InterleavedSampleView`。
- `include/MelosyneFormat/Msir/Format.hpp`：`FileHeader`（256B）、`SfxTrackDesc`（24B）、`SfxLoopRange`（8B）、`SfxAnalysis`（48B）及编译期布局断言。
- `include/MelosyneFormat/Msir/Validation.hpp`：零堆分配头部前缀与全容器边界/重叠/CRC 校验。
- `include/MelosyneFormat/Msir/Reader.hpp`：零堆分配只读视图 `MsirView`。
- `include/MelosyneFormat/Msir/Writer.hpp`：规范合规的 `.msir` 二进制构建器 `MsirBuilder`。

# MAIR Format Specification (`.mair`, v1.0)

`MAIR`（Melosyne Audio Intermediate Representation）是引擎在开发与打包阶段使用的**无损、平台无关、导入设置无关**的音频中转容器格式。

## 1. 全局约定

- **字节序**：固定 Little-Endian。
- **字符串**：UTF-8 编码，无 BOM。
- **时间坐标**：全部以 0-based 采样帧（`U64`）表达，区间均为半开区间 `[start_frame, end_frame)`。
- **对齐规则**：
  - 头部保留区占满首个 `4096` 字节页（`[0x0000, 0x1000)`）。
  - `SAMP`（采样段）强制 `4096` 字节页对齐，支持直接内存映射与 $O(1)$ 偏移计算。
  - 其余所有段与 `SectionTable` 强制 `64` 字节对齐；段内定长子表强制 `8` 字节对齐。
- **校验与完整性**：使用 CRC-32C（Castagnoli, `0x82F63B78`）。仅当 `FileHeader.flags` 置位 `HeaderFlag::Complete` 且 `header_crc32c` 校验通过时，文件被视为完整有效。
- **版本策略**：
  - `format_major` 变更表示不兼容，缓存直接失效重建。
  - `format_minor` 变更仅允许使用 `reserved` 字节或新增可选段；读者默认忽略未知 `SectionId`。

## 2. 物理布局

读者始终经由 `SectionTable` 定位各段，不依赖物理排列顺序。标准流式写入布局如下：

```text
Offset 0x0000  FileHeader (256B, 内联 TrackDesc)
Offset 0x0100  SourcePath UTF-8 bytes (长度 <= 3840B 时内嵌于此页内)
               Zero padding 至 0x1000
Offset 0x1000  [SAMP] 交错 PCM 采样流（未压缩或独立分块压缩）
(64B aligned)  [BTBL] 块索引表（仅 TrackDesc.compression != None 时存在）
(64B aligned)  [META] 元数据（循环点 / 标记与区域 / 速度拍号表 / 标签 / 声道角色 / 字符串池）
(64B aligned)  [PEAK] 峰值 / 真峰值 / RMS / LUFS / DC 偏置汇总及逐声道指标
(64B aligned)  [WAVE] 多级分辨率波形金字塔（平面分声道 [level][channel][bucket]）
(64B aligned)  [SLNC] 静音区间（可选）
(64B aligned)  [BEAT] 节拍估计建议数据（可选，Advisory）
(8B aligned)   SourcePath UTF-8 bytes (仅当长度 > 3840B 时溢出于此)
(64B aligned)  SectionTable (SectionEntry[section_count])
```

## 3. 采样格式与寻址

| `SampleFormat` | 值 | 字节/样本 | 说明 |
|---|---:|---:|---|
| `Int16` | 1 | 2 | 有符号小端 16 位整型 |
| `Int24Packed` | 2 | 3 | 紧缩 3 字节有符号小端 24 位整型 |
| `Int32` | 3 | 4 | 有符号小端 32 位整型（不降级为 Float32） |
| `Float32` | 4 | 4 | IEEE 754 binary32，允许 `|x| > 1.0` 过冲 |
| `Float64` | 5 | 8 | IEEE 754 binary64 |

- 采样按帧交错存储：`[F0_C0, F0_C1, ..., F1_C0, ...]`。
- `block_frame_count` 必须为 2 的幂（默认 `65536`）。最后一块仅包含剩余帧，不补静音帧。
- 未压缩模式下禁止存在 `BTBL` 段，任意帧 `f` 的偏移为：
  `SAMP.offset + f * (channel_count * bytesPerSample(sample_format))`。
- 压缩模式下必须存在 `BTBL` 段，`BlockEntry`（24B）逐块记录相对 `SAMP.offset` 的字节偏移、压缩/解压大小、帧数与块级 CRC-32C。

## 4. C++23 模块结构

- `include/MelosyneFormat/Core/Types.hpp`：通用基础类型别名（`U8`..`U64`, `F32`, `F64`, `Byte`, `Hash256`）与位掩码运算符模板。
- `include/MelosyneFormat/Core/Status.hpp`：`FormatErrorCode`、`FormatError`、`Result<T>`（`std::expected`）。
- `include/MelosyneFormat/Core/Binary.hpp`：FourCC、溢出安全算术、对齐、小端转换、安全 POD 读写与 CRC-32C。
- `include/MelosyneFormat/Mair/Format.hpp`：所有 `.mair` 磁盘 POD 结构体、枚举与编译期布局断言。
- `include/MelosyneFormat/Mair/Validation.hpp`：容器及全部标准段的完整性与边界不变量校验。
- `include/MelosyneFormat/Mair/Reader.hpp`：非拥有零拷贝只读视图 `MairView`（支持 C++23 多维下标 `operator[frame, channel]` 与 `std::mdspan`）。
- `include/MelosyneFormat/Mair/Writer.hpp`：规范合规的 `.mair` 二进制构建器 `MairBuilder`。

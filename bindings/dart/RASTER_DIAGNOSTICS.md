# 光栅完整性与诊断

`rasterize()` 返回的 `Raster` 除像素外还携带原生诊断。旧的阅读调用方式不变；
新增字段均有默认值，旧调用者不需要修改。

## Dart 接口

```dart
final raster = await source.rasterize(
  const RasterRequest(
    page: 0,
    scale: 1,
    outWidth: 200,
    outHeight: 300,
    maxPixels: 60000,      // 可选：设备像素上限
    allowTruncated: false, // 可选：默认 false，超预算抛 limit
  ),
);

raster.opsSkipped;       // 未应用的显示列表操作数
raster.truncated;        // 像素预算是否裁掉了底部行
raster.completeness;     // complete / incomplete / unknown
raster.diagnostics?.gaps;      // skippedOperations / truncated
raster.diagnostics?.coverage;  // 本次结果可依赖的原生诊断范围
```

`maxPixels` 为 null 时沿用 SDK 原有预算策略。超出预算且
`allowTruncated` 为 false 时抛
`EngineException(EngineErrorCode.limit)`；为 true 时返回被裁掉底部行的部分位图，
`Raster.truncated` 为 true。

旧动态库没有 `qwv_raster_page_report` 时，设置 `allowTruncated: true` 会抛
`EngineException(EngineErrorCode.unsupported)`，不会静默返回整页。

### 完整性判定

| 条件 | `RasterCompleteness` |
| --- | --- |
| `opsSkipped > 0` 或 `truncated == true` | `incomplete` |
| 没有缺失或截断，且 `coverage.coversRasterAccounting == true` | `complete` |
| 其他情况，包括只有 ABI 2 跳过计数的旧库 | `unknown` |

`opsSkipped == 0` **不能单独**推出 `complete`。旧库的 `qwv_raster_page`
只返回跳过计数，所以干净页是 `unknown`。`complete` 只表示本报告覆盖的
光栅阶段没有已知缺失或截断，不代表 PDF 的全部特性均受支持，也不代表
缺失外观或不可用字体已被排除；跨卡调用必须合并用途与资源诊断（见文末
交接约定）。

## 阶段覆盖说明

原生接口为 `qwv_raster_page_report`（新增）与 `qw_pdf_raster_diagnostic_coverage`
（新增查询）。`coverage` 的位值：

| 位 | 含义 |
| --- | --- |
| `1` operations | `opsSkipped` 统计被拒绝应用的显示列表操作 |
| `2` imageDecode | JPEG/JPEG 2000/JBIG2 解码失败计入 `opsSkipped` |
| `4` truncation | `truncated` 报告像素预算截断 |
| `8` completeAccounting | 本构建对上述显示列表与图像阶段的缺失计数完整 |

| 阶段 / 情况 | 是否在计数内 | 字段与说明 |
| --- | --- | --- |
| 显示列表中出现未知 op kind | 是 | `opsSkipped + 1` |
| JPEG / JPEG 2000 / JBIG2 解码失败 | 是 | `opsSkipped + 1`，PDF 仍可打开 |
| 不支持的图像 media type、原始样本不足、图像表索引非法 | 是 | `opsSkipped + 1`（本次补齐） |
| 文本 / 字体表索引越界或片元越界 | 是 | `opsSkipped + 1`（本次补齐） |
| 软遮罩等内容组内的上述跳过 | 是 | 汇总到页面的 `opsSkipped`（本次补齐） |
| 字形轮廓提取失败、空字形（空格、`.notdef`） | 否 | 静默跳过，不视为缺失 |
| 零面积图形、零缩放等退化几何 | 否 | 没有可见内容，不视为缺失 |
| 像素预算裁掉底部行 | 是 | `truncated == 1`，返回部分位图 |
| 渲染阶段生成显示列表前的省略（未支持 PDF 特性、render 层丢字等） | 否 | 超出本计数；可能为 `unknown` 或 `unsupported` |
| 内存分配失败 | 否 | 属于错误/资源问题，不计入 `opsSkipped`；由 U07 统一收口 |
| 取消 | 当前光栅路径没有取消注入点 | 状态 `-12` 映射为 `canceled`；取消入口由 U07 提供 |

`completeAccounting` 仅承诺：本光栅器整体拒绝应用的显示列表操作（未知 op、
图像负载失败、文本/字体表索引越界，含软遮罩组内）都已计入 `opsSkipped`。
不承诺 PDF 全特性支持，也不包含逐字形轮廓失败、空字形、分配失败和渲染层
之前的省略。

## 错误映射表

`mapStatus()` 是固定的，顺序不可重排：

| `QwStatus` | 数值 | Dart `EngineErrorCode` | 说明 |
| --- | ---: | --- | --- |
| `QW_STATUS_OK` | 0 | — | 成功；截断不是错误，看 `truncated` |
| `ERR_INVALID_ARGUMENT` | -1 | `argument` | 调用参数或像素预算非法 |
| `ERR_OUT_OF_MEMORY` | -2 | `limit` | 资源不足 |
| `ERR_IO` | -3 | `io` | 读取失败 |
| `ERR_FORMAT` | -4 | `format` | 格式错误 |
| `ERR_UNSUPPORTED` | -5 | `unsupported` | 不支持的特性；旧库缺诊断入口也用它 |
| `ERR_DECODE` | -6 | `format` | 解码失败 |
| `ERR_EMPTY` | -8 | `format` | 空输入 |
| `ERR_EXTERNAL_DECODER_REQUIRED` | -9 | `unsupported` | 需要外部解码器 |
| `ERR_RESOURCE_LIMIT` | -11 | `limit` | 超像素预算且未允许截断 |
| `ERR_CANCELLED` | -12 | `canceled` | 取消 |
| `ERR_SECURITY` | -13 | `locked` | 锁定或密码问题 |
| `ERR_INTERNAL` | -14 | `internal` | 内部错误 |
| 未列出的状态 | 其他 | `internal` | 未知状态统一归为未知/内部 |

### 缩略图错误映射的已知不一致（U06 发现，待集成修复）

`qw_pdf_raster_thumbnail` 目前把 `qw_pdf_view_page_info` 的失败折叠为
`ERR_INVALID_ARGUMENT (-1)`。锁定文档上实测：
`qw_pdf_raster_page` → `-13`（`ERR_SECURITY`，Dart `locked`），
`qw_pdf_raster_thumbnail` → `-1`（`argument`）。统一方向是在入口直接传播
`qw_pdf_view_page_info` 的状态，并补锁定缩略图断言。U03 已把公开入口迁到
`raster/src/pdf_raster_entry.c`，U02 分支未改此处以免与入口迁移冲突；由
U02×U03 合并后的集成或 U06 修复后复测。

## 动态库能力探测与旧库回退

- `qwv_abi_version()` 仍返回 2，`qwv_raster_page` 等 ABI 2 符号和
  调用约定不变。
- 新增 `qwv_raster_page_report`、`qwv_raster_report_free`、
  `qwv_raster_diagnostic_coverage`。Dart 侧用 `providesSymbol` 探测，
  `QuirewiseBindings.supportsRasterReport` 为 false 时回退到
  `qwv_raster_page`。
- 旧库上：正常页、损坏图片页仍可用；`opsSkipped` 照常返回，完整性为
  `unknown`（损坏图片为 `incomplete`）；`allowTruncated: true` 报
  `unsupported`；截断状态不会伪造。
- `QwvRasterReport.struct_size` 必须不小于当前结构体大小；调用方可传更大的
  结构体，本版本只写已知字段（新增字段必须追加在末尾）。失败时字段清零、
  不分配像素；像素由 `qwv_raster_report_free` 释放，Dart 在 `finally` 中调用，
  失败和取消路径不会遗留像素缓冲。

## 交接约定（U03 / U04 / U07）

- **U03**（屏幕/打印用途）：复用 `RasterDiagnostics`。新增用途差异时请
  保留 `opsSkipped`/`truncated`/`completeness` 语义；缺失外观计数非零时
  必须让同一次打印调用的 `completeness` 为 `incomplete`（扩展 `RasterGap`，
  例如 `missingAppearance`），并保证一次调用能同时报告跳过、缺失外观、
  截断与预算错误。不要把 `opsSkipped == 0` 或 `complete` 单独当作打印
  内容完整的证明。
- **U04**（区域/分带）：可直接复用 `RasterRequest.maxPixels`、
  `allowTruncated` 与 `Raster.truncated`/`diagnostics`。分带渲染的每一带
  应返回独立诊断，拼接后不要把 `complete` 外推到未覆盖的区域。
  `qwv_raster_page_ex` 必须沿用同一预算/截断错误语义（超限默认
  `ERR_RESOURCE_LIMIT`，显式允许才截断）；旧库缺少 `ex` 时明确报
  `unsupported`，不得把整页输出冒充区域结果。
- **U07**（取消/资源上限）：继续使用 `EngineErrorCode.limit` /
  `canceled`；取消实现后请确认 `qwv_raster_report_free` 在取消路径同样
  被调用，并约定取消后句柄与再次调用的可用性。当前 `completeAccounting`
  不含分配失败；当前没有取消注入点，取消路径尚未验证。

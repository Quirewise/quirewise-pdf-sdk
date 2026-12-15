# 光栅完整性与诊断

`rasterize()` 返回的 `Raster` 除像素外还携带原生诊断。旧调用方式保持兼容；
新增字段均有默认值。集成后，区域、输出用途、像素预算/截断、诊断与取消在统一
的 `qwv_raster_page_ex` 调用内一次完成；`qwv_raster_page_report` 与
`qwv_raster_page_for_purpose` 作为既有加性入口保留。

## Dart 接口

```dart
final operation = RasterOperation.begin(); // 仅需要取消时分配
final raster = await source.rasterize(
  const RasterRequest(
    page: 0,
    scale: 1,
    outWidth: 200,
    outHeight: 300,
    // 显示空间区域（旋转裁剪后左上原点、y 向下、显示点）：
    x: 0, y: 0, width: 0, height: 0, // 宽高都为 0 表示整页
    maxPixels: 60000,                // 可选：输出像素上限
    allowTruncated: false,           // 超预算时是否允许保留顶部行
    purpose: RasterPurpose.print,    // legacy / view / print
  ),
  operation: operation,              // 可选：协作取消
);

raster.opsSkipped;       // 未应用的显示列表操作数
raster.truncated;        // 像素预算是否裁掉了底部行
raster.completeness;     // complete / incomplete / unknown
raster.diagnostics?.gaps;      // skippedOperations / truncated / missingAppearance
raster.diagnostics?.coverage;  // 本次结果可依赖的原生诊断范围
raster.diagnostics?.missingAppearances; // 应绘制但缺 /AP /N 的注释数
raster.diagnostics?.missingWidgets;     // 其中表单控件数
raster.diagnostics?.needsAppearances;   // /AcroForm /NeedAppearances
```

- `RasterRequest.purpose`：默认 `legacy`（历史绘制行为）；`view`/`print` 走
  U03 用途感知入口（注释 `/F`、`/AS` 与可选内容 `/Usage` 按用途评估）。
  用途与打印授权相互独立：`DocumentSecurity.printPermission` 由调用端判断，
  成功 PRINT 渲染不代表获得打印授权。
- 区域与缩放：`width>0 && height>0` 为区域，二者均为 0 为整页；单边为 0、负值、
  整页带非零原点均为 `argument`。`outWidth>0 && outHeight>0` 时按
  `min(outW/可见宽, outH/可见高)` 等比适配，只给一边按该边，都不给才用
  `scale`；输出尺寸为 `ceil(可见宽×scale) × ceil(可见高×scale)` 且不超过请求框。
  完全越界或零面积抛 `argument`。
- `maxPixels` 为 null 时沿用 SDK 默认预算；显式值必须为正。超出预算且
  `allowTruncated` 为 false 时抛 `EngineException(EngineErrorCode.limit)`；
  为 true 时返回保留顶部行的部分位图，`Raster.truncated` 为 true。预算不足
  一整行时仍报 `limit`。
- `operation`：`rasterize(request, operation: op)` 将 `op.id` 传入统一入口的
  `operation_id`。预取消或执行中观察到取消时抛
  `EngineException(EngineErrorCode.canceled)`，不返回部分位图，报告不分配像素；
  重复取消幂等，完成后取消返回 `tooLate`。取消后句柄仍可继续翻页/渲染。
- 原生调用前的预检失败（锁定文档、非法区域/缩放/预算参数、不可用操作）发生
  在提交之前：新分配的操作保持 `QUEUED`（未执行渲染，不会变成 `FAILED`），
  调用方应 `release()`；提交后的取消/失败由原生操作表记为
  `CANCELLED(-12)` / `FAILED(status)`。

### 完整性判定

| 条件 | `RasterCompleteness` |
| --- | --- |
| `opsSkipped > 0`、`truncated == true`、`missingAppearances > 0` 或 `missingWidgets > 0` | `incomplete` |
| 没有已知缺失，但 `needsAppearances == true` | `unknown`（不得判 `complete`） |
| 没有缺失或截断、`needsAppearances == false`，且 `coverage.coversRasterAccounting == true` | `complete` |
| 其他情况，包括只有 ABI 2 跳过计数的旧库 | `unknown` |

`opsSkipped == 0` **不能单独**推出 `complete`。旧库的 `qwv_raster_page`
只返回跳过计数，所以干净页是 `unknown`。`complete` 只表示本报告覆盖的
光栅阶段没有已知缺失或截断，不代表 PDF 的全部特性均受支持，也不代表缺失
外观或不可用字体已被排除；调用端必须合并权限、用途与资源诊断。

## 阶段覆盖说明

原生接口为统一 `qwv_raster_page_ex`、`qwv_raster_page_report` 与
`qw_pdf_raster_diagnostic_coverage`（加性查询）。`coverage` 的位值：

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
| 不支持的图像 media type、原始样本不足、图像表索引非法 | 是 | `opsSkipped + 1` |
| 没有可用字体程序/字形表的文本 op（未内嵌字体、字体索引无效、字形表为空或片元越界） | 是 | 每个 TEXT op `opsSkipped + 1`（不是每缺一个字计 1） |
| 软遮罩等内容组内的上述跳过 | 是 | 汇总到页面的 `opsSkipped` |
| 应绘制但缺可用 `/AP /N` 的注释/表单控件（purpose 路径） | 是（U03 字段） | `missingAppearances`/`missingWidgets`，`flags & INCOMPLETE` |
| `/NeedAppearances` 为真但未确认缺失 | 单独出现不得判 `complete` | `needsAppearances`，完整性至多 `unknown` |
| 字形轮廓提取失败、空字形（空格、`.notdef`） | 否 | 静默跳过，不视为缺失 |
| 零面积图形、零缩放等退化几何 | 否 | 没有可见内容，不视为缺失 |
| 像素预算裁掉底部行 | 是 | `truncated == 1`，返回部分位图 |
| 渲染阶段生成显示列表前的省略（未支持 PDF 特性、render 层丢字等） | 否 | 超出本计数；可能为 `unknown` 或 `unsupported` |
| 内存分配失败 | 否 | 属于错误/资源问题，不计入 `opsSkipped` |
| 取消 | 取消是错误而非部分结果 | `-12` → `canceled`，无像素；报告清零 |

`completeAccounting` 仅承诺：本光栅器整体拒绝应用的显示列表操作（未知 op、
图像负载失败、没有可用字体程序/字形表的文本 op，含软遮罩组内）都已计入
`opsSkipped`。每个这样的 TEXT op 计 1，而非每缺一个字计 1。不承诺 PDF 全特性
支持，也不包含逐字形轮廓失败、空字形、分配失败和渲染层之前的省略。

## 错误映射表

`mapStatus()` 是固定的，顺序不可重排：

| `QwStatus` | 数值 | Dart `EngineErrorCode` | 说明 |
| --- | ---: | --- | --- |
| `QW_STATUS_OK` | 0 | — | 成功；截断不是错误，看 `truncated` |
| `ERR_INVALID_ARGUMENT` | -1 | `argument` | 调用参数、像素预算或操作状态非法 |
| `ERR_OUT_OF_MEMORY` | -2 | `limit` | 资源不足 |
| `ERR_IO` | -3 | `io` | 读取失败 |
| `ERR_FORMAT` | -4 | `format` | 格式错误 |
| `ERR_UNSUPPORTED` | -5 | `unsupported` | 不支持的特性；旧库缺入口也用它 |
| `ERR_DECODE` | -6 | `format` | 解码失败 |
| `ERR_EMPTY` | -8 | `format` | 空输入 |
| `ERR_EXTERNAL_DECODER_REQUIRED` | -9 | `unsupported` | 需要外部解码器 |
| `ERR_RESOURCE_LIMIT` | -11 | `limit` | 超像素预算且未允许截断 |
| `ERR_CANCELLED` | -12 | `canceled` | 取消（预取消优先于锁定/预算检查） |
| `ERR_SECURITY` | -13 | `locked` | 锁定或密码问题 |
| `ERR_INTERNAL` | -14 | `internal` | 内部错误 |
| 未列出的状态 | 其他 | `internal` | 未知状态统一归为未知/内部 |

### 缩略图错误映射

`qw_pdf_raster_thumbnail` 已直接传播 `qw_pdf_view_page_info` 的状态并在入口清零
输出：锁定文档返回 `ERR_SECURITY (-13)`（Dart `locked`），不再折叠为 `-1`；
`qwv_raster_page`、`qwv_raster_page_for_purpose` 与统一入口的锁定错误一致。

## 动态库能力探测与旧库回退

- `qwv_abi_version()` 仍返回 2，16 个旧 `qwv_*` 符号与调用约定不变；
  `qwv_raster_abi_version()` 为 3（加性能力探测）。
- 统一能力探测：`QuirewiseBindings.supportsRasterRegion` 要求同时导出
  `qwv_raster_page_ex` 与统一 80B 报告符号（`qwv_raster_page_report` /
  `qwv_raster_report_free`）；满足时 `rasterize()` 走统一 `ex` 入口
  （80B `QwvRasterRequest`，其中 `operation_id` 用于取消）。
- 仅导出 U02 报告入口的旧库：整页请求走 `qwv_raster_page_report`，
  `allowTruncated` 可用；区域/用途/取消请求报 `unsupported`。
- 仅导出 U07 取消符号的旧库（有 `qwv_operation_*` +
  `qwv_raster_page_cancellable`、无统一 `ex`）：整页、legacy 用途请求走
  `qwv_raster_page_cancellable`；区域/用途请求报 `unsupported`。该入口不输出
  `truncated`，需要截断诊断时使用统一入口；回退路径拒绝
  `allowTruncated=true`（抛 `unsupported`），不会把可能截断的结果报成
  `truncated=false`。
- 发行基线（无上述新符号）：正常页、损坏图片页仍可用；`opsSkipped` 照常返回，
  完整性为 `unknown`（损坏图片为 `incomplete`）；`allowTruncated: true` 报
  `unsupported`；截断状态不会伪造；区域请求报 `unsupported`。
- `QwvRasterReport`（x64 80 字节 = U02 九字段 + U03 三字段）在
  `qwv_raster_page_report` 与 `qwv_raster_page_ex` 中都只要求
  `struct_size >= sizeof` 并保留调用方 `struct_size`；`QwvRasterRequest`
  （x64 80 字节）是输入布局，要求 `struct_size == sizeof`，追加字段即改变
  布局、旧调用方须重建。失败时报告字段清零、不分配像素；像素由
  `qwv_raster_report_free`（或 `qwv_free_pixels`）释放。
- 旧库缺能力时明确返回未知或不支持，不把整页冒充区域、不把 legacy 输出冒充
  指定用途、不把未知内容标志当作 false/true。

## 页面内容标志与快速路径（U09）

`pageInfo(page, {detectContent = false})` 默认只读几何与页码标签，内容字段
`hasText`/`hasTransparency`/`hasVisibleText`/`hasSearchableText` 保持 `null`
（未知）且不触发全文提取或整页渲染；`detectContent: true` 才调用
`qwv_page_content_flags`。字段为三态（`null`/`true`/`false`），
`contentUnknownReason` 给出未知原因位（`pageContentUnknownUnavailable = 1<<31`
表示旧库或调用失败）。旧库缺符号时所有内容字段为 `null`，不得当作“无文字/
无透明”；`rasterize()` 仍走默认快速路径。

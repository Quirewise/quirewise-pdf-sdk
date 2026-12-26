# Quirewise PDF raster

RGBA8 rasterizer for the Quirewise PDF display list. It consumes
`quirewise-pdf-render` output and produces a top-down RGBA byte image that can
be uploaded as a texture or written as PNG by a host.

## 状态（v1）

已实现：

- 路径填充：`re`/`m`/`l`/`c`/`h`，非零与奇偶规则，曲线按设备像素误差自适应
  折线化；
- 路径、文字及裁剪共用面积覆盖算法，按顶点与交点分割扫描行，保留亚像素灰度。
  组合绘制先填充和描边，再应用裁剪；
- 图形状态：`q/Q`、填充色、描边色、线宽、填充/描边常量透明度（ca/CA）；
- 混合模式：Normal/Multiply/Screen/Overlay/Darken/Lighten/ColorDodge/
  ColorBurn/HardLight/SoftLight/Difference/Exclusion/Hue/Saturation/Color/
  Luminosity 均参与像素混合；
- 描边：按用户空间线宽生成圆头、圆角轮廓，同一路径一次合成，零线宽为一个设备
  像素；
- 文本：TrueType 字形轮廓填充（按设备空间误差自适应细分二次曲线、文本矩阵、
  cmap/hmtx），
  CFF 字形（/Encoding 字形名 → charset → 扁平化 charstring）同样填充；
  文本按显示列表的字体表/字形表绘制（form/annotation 内嵌字体同样生效）；
  Type3 的 CharProc 由 render 内联解释；Type0/Identity-H 按原始两字节码
  经 CIDToGIDMap（CFF 走 charset CID→GID）
  取字形；简单字体先经
  /Encoding（含 /Differences）与 /ToUnicode 解析 Unicode 再查 cmap；
- 渐变：`SHADING_AXIAL`、`SHADING_RADIAL`（逐像素解两圆参数，含 ramp stops
  与 extend），`MESH_GOURAUD`（三角形重心坐标插值）；
- 图像：8 位灰度/RGB/CMYK 原始样本（XObject + 内联），单位正方形 + CTM，
  轴对齐灰度和 RGB 缩图、同尺寸蒙版及 RGBA 使用像素面积积分。旋转、倾斜及不同
  分辨率的蒙版采用自适应多点采样与双线性插值，颜色按透明度预乘后累加。普通
  无蒙版图片放大保留最近邻。Indexed 调色板由 view 展开为 RGB；JPEG（DCT）经
  quirewise-jpeg、JPEG 2000（JPX）经
  quirewise-jp2 解码后绘制；
- 页面范围：`CropBox`，按 `options->scale` 缩放，像素预算 `max_pixels`；
- 视口：`has_viewport` + `viewport_{x0,y0,x1,y1}` 只渲染页面指定矩形（缩略图）；
- 截断：预算不足时 `allow_truncated` 保留整宽、裁剪行，`image.truncated` 置 1；
- 加密句柄：`ERR_SECURITY`。

`ops_skipped` 统计光栅器整体未应用的显示列表操作：未知 op kind、编码图像解码
失败、不支持的图像负载，以及**没有布局且**没有可用字体程序/字形表的文本 op
（例如布局未建模的注释外观/Type 3 在字体缺失时；含软遮罩组内）。每个这样的 TEXT op 计 1，而不是每缺一个
字形计 1。逐字形轮廓提取失败、空字形、分配失败与 render 层省略不计入；各构建
声明的覆盖范围见 `pdf_raster.h` 的 `QW_PDF_RASTER_DIAG_*` 与
`qw_pdf_raster_diagnostic_coverage()`。该计数是发现漏绘的必要信号，但不能单独
证明输出完整：已有字形中个别缺少的 glyph id、被裁剪或透明覆盖的内容仍可能不
增加计数。文本、图像、描边、径向渐变、网格阴影与透明组均已实现。

## 布局文本、诊断与分带

- **文本路径**：带 `QW_PDF_RENDER_TEXT_FLAG_LAYOUT` 的 TEXT op 走布局路径。
  每个字形按 `QwPdfRenderLayoutGlyph` 的矩阵与 `advance_1000` 绘制：嵌入
  字体用字体解析层轮廓，标准 14 等无内嵌字体用内置确定性 Noto 回退，
  自研轮廓与 Type 3 仍走原有分支。Tr 4–7 裁剪、Tr 3/7 不可见、dest 空间
  advance 由布局几何决定；整 op 不再因个别缺字计入 `ops_skipped`。
- **竖排**：竖排/多源等不在复杂文本细化子集内的基础布局原样返回（保留
  `writing_mode = vertical`、`direction = TTB` 与 `selection_quad`），
  `advance_1000` 按竖排书写轴计算；多列、文本状态（缩放/旋转/镜像）、
  横竖混排与 `/Rotate 90` + `/UserUnit 2` 页面均有像素与几何断言。
- **诊断**（`QwPdfRasterDiagnostics`，`QW_PDF_RASTER_DIAG_FLAG_TEXT_LAYOUT`）：
  `text_clusters_{total,invisible,blank,semantic_only,unknown_visibility}`、
  `text_glyphs_{total,drawn,substituted,missing,unmapped,unknown}`、
  `text_missing_{unmapped,no_glyph}`、`text_ops_with_{missing,substitution}`。
  替代成功（`substituted`）与缺字（`missing`）分开；UNKNOWN_OPAQUE 的
  未知可见性计入 `unknown` 而不计入 `missing`；真空白与主动不可见不计缺字；
  glyphless SEMANTIC_ONLY 簇不绘出、不产生字形计数。`ops_skipped`
  不再把整段可回退文本计为跳过（旧测试断言的“非嵌入文本跳过”已按新语义更新）。
- **分带**：`QwPdfRasterOptions.has_device_rect` +
  `device_{x0,y0,x1,y1}` 按整数设备矩形取 extent，并在设备空间减去 band
  原点；任意 `/Rotate`、`/UserUnit` 与小数缩放（如 1.37）下，分带与整页
  渲染的对应裁剪逐字节一致（`pdf_coordinate_transform_test`、
  `pdf_raster_text_layout_test`、`pdf_raster_image_band_test`）。图像原点与
  路径共用 `qw_raster_point` 的设备映射，设备分带原点在设备空间统一扣除；
  含栅格图像的页面（含遮罩、JPEG/JPX/索引色/CMYK 等）在 1×/4× 行、列分带
  下均与全页裁剪一致。旧 `has_viewport` 保持 `ceil()` 契约，不改变旧调用方
  行为。
- **通用采样**：`src/pdf_sample.{h,c}` 提供设备采样入口，锁定目标像素
  中心 `(x+0.5, y+0.5)`、源像素 `[i,i+1)` 且行 0 为顶行、直通 Alpha 在
  预乘空间过滤。`qw_raster_image` 的通用 RGB/RGBA/灰度路径走 AREA + 透明
  外部（轴对齐为精确面积积分，旋转/倾斜为面积超采样）；蒙版、CMYK、
  二值及解码数组保留既有采样路径；BILINEAR 仅作为显式 API 模式，不作默认。
  该接线不改变既有 raster golden 像素（既有逐字节基线保持）。

## 小字号与字形缓存

对直立、字宽接近全角、每 em 为 6 至不足 21 个设备像素的填充字形，按轮廓方向
配对细笔画，微调笔画中心和宽度，按字号逐渐减弱灰度 Gamma 校正。文字裁剪和填充
使用相同覆盖率。识别依据是字宽和变换，可能覆盖同宽的非汉字。使用自动微调，
不执行字体内嵌的 TrueType 指令。

缓存由 raster 组件自行持有（基于字体程序内容指纹，不依赖 view 私有接口），
每个线程最多缓存 512 个字形轮廓和 512 份覆盖掩码，总预算为 4 MiB。相同字体
程序内容、字形、字号和线性变换可复用轮廓。覆盖掩码另校验亚像素位置、描边宽度
与微调强度，颜色及透明度在绘制时应用。裁切过的字形不写入掩码缓存。渲染另一
文档时释放上一文档的块；预算淘汰或线程/进程结束时释放。当前不随
`qw_pdf_view_close()` 单独释放，也不受文档 `max_memory` 的 1/16 限制；若需要
按 view 句柄的生命周期释放，需在公开 view 契约中提供接口。句柄重开时
`qw_pdf_view_document_serial` 的序列号变化也会使旧字形条目在下一次访问时丢弃，
即使分配器复用了地址。

调用方可通过公开的 `qw_pdf_raster_glyph_cache_set_enabled`、`..._enabled`、
`..._set_budget`、`..._clear`、`..._reset_stats` 与 `..._stats`（结构
`QwPdfRasterGlyphCacheStats`，调用前设 `struct_size`）控制当前线程的字形缓存
开关/预算、清空并读取轮廓/掩码条目数、字节、解析/构建、命中/未命中、替换、
淘汰、清空、文档切换与预算拒绝计数。预算默认 4 MiB，`set_budget(0)` 恢复默认，
其他值立即生效；缩小预算会立即按槽位顺序淘汰已缓存块（低于存储开销的预算会让
后续存储按预算拒绝计数，渲染继续）。`reset_stats` 只清计数，保留开关、预算与
条目；这些函数只影响调用线程，不改变渲染像素，也不改变上述随另一文档释放或
线程退出的生命周期。

## 解码图像缓存

JPEG、JP2 与 JBIG2 的像素解码按线程缓存，供 `IMAGE` 绘制复用。缓存的键是
codec 类型、声明宽高和压缩字节的精确比较（FNV 仅作查找提示），不保存
PDF/view/显示列表指针，也不按资源名或对象号推断内容；因此同一线程重建
显示列表或重复渲染页面仍可命中，不同文档只有压缩字节与解释尺寸完全相同时
才共享。JP2 的 RGBA/RGB/灰度结果、JBIG2 的行字节与位图长度随条目保存；
`/Decode`、`/SMask`、翻转、CTM、裁剪、透明度和混合仍在每次绘制时应用。

每线程默认预算 **16 MiB**，计入压缩字节副本与解码后像素；超预算时按最近
最少使用淘汰旧条目。单个结果本身超过预算时不写入缓存，该次绘制仍使用由调用
释放的临时结果，像素不变；取消在开始绘制前返回时不解码、不写缓存。缓存随
线程退出释放。调用方可通过公开的 `qw_pdf_raster_image_cache_set_enabled`、
`..._enabled`、`..._set_budget`、`..._set_document_bound`、`..._clear`、
`..._reset_stats` 与 `..._stats`（结构 `QwPdfRasterImageCacheStats`，调用前设
`struct_size`）控制当前线程的开关/预算/文档作用域/清空并读取命中、解码次数、
活动条目与字节、淘汰、预算拒绝及文档变更计数；这些函数只影响调用线程，零预算
恢复 16 MiB 默认值，缩小预算立即按 LRU 淘汰，`reset_stats` 保留开关、预算与
文档作用域。默认按压缩字节内容寻址、可跨文档复用；`set_document_bound(1)`
开启文档作用域。文档最后一次释放返回前，各线程绑定的图像条目及存储表均已回收。
仅关闭一个仍有其他引用的句柄时保留缓存。切换到另一文档序列号或观察到页数、
内存池回退、锁状态变化时计入 `document_changes`。切换模式会清空当前线程条目。
观察令牌不延长文档寿命，绑定失败或缺少句柄时改为单次解码。
空闲线程仅保留小型绑定记录和令牌，直到下次绑定、主动清空或线程退出。
两者不计入 `occupied_bytes`。卸载前须等待调用完成并清空各线程缓存或退出线程。
它不是 Image SDK 的跨格式解码结果缓存，
也不处理多帧选择或跨线程共享。

## 可选 Graphics 显示列表消费

当 `QUIREWISE_PDF_SDK_USE_GRAPHICS=ON` 时，raster 会在旧 PDF op 执行器之前
尝试把 `QwPdfDisplayList` 翻译为独立 `Quirewise::Graphics` 的 `QgrDisplayList`
并冻结，再由 `pdf_raster_graphics.c` 按解析命令回放现有 RasterCtx 绘制原语。
翻译在写像素前整体完成。默认配置下，含文字、未知混合、状态不平衡、超过
16 层软遮罩或超过 8 层透明组的页面返回不支持，由旧执行器完整处理。支持子集
为实色路径/描边、裁剪/结束路径、线宽/颜色/alpha、16 种可分离混合、轴向/径向
渐变资源、Gouraud 网格资源、最多 16 层嵌套软遮罩作用域、最多 8 层嵌套透明组
作用域（isolated/knockout，组起始时的 alpha/stroke alpha/blend 随命令快照，
组合成时沿用旧执行器语义）、SAVE/RESTORE 与图像；Graphics
列表的 SAVE/RESTORE 作用域标记让裁剪状态保持旧语义。
转换实现位于 `render/src/pdf_render_graphics_adapter.c`，由 Render 在
`QUIREWISE_PDF_SDK_USE_GRAPHICS=ON` 时编入库并公开为
`qw_pdf_display_list_to_graphics()`（公开头 `quirewise/pdf_render/pdf_render_graphics.h`，
另有页级 `qw_pdf_render_page_to_graphics()`）；Raster 路由与桥接测试共用这一
公开入口。Raster 传借用图像策略（零载荷复制），桥接测试用深拷贝策略验证独立
所有权。

此路线是生产代码的架构接线，不是性能优化：每个 PDF 图像条目通过
`qgr_display_list_add_image_borrowed()` 借用原显示列表的载荷/遮罩/媒体类型，
不额外复制像素缓冲；借用只在临时 Graphics 列表存在期间有效，销毁后原 PDF
列表才释放。`ops_applied`/`ops_skipped` 保持旧执行器计数语义（软遮罩内部 op
和 END 不计入外层 applied）。未测整页墙钟/峰值内存，默认 OFF
构建不编译该路线。私有测试可切换开关并读取接受/回退/命令/图像/借用资源计数；
`pdf_raster_graphics_test` 对照文字、图像、混合、渐变、网格、图案、嵌套软遮罩与透明组的像素与计数。
`ocg-pattern.pdf` 已由 Graphics 路径接受并与旧 CPU 逐字节一致；17 层软遮罩、循环软遮罩及 9 层透明组仍须完整回退，输出与旧路径一致。超出图案预检/资源限制的页同样整体回退或明确失败。

同一 Graphics 回放还公开为独立消费者
`qw_pdf_raster_graphics_display(graphics, target, out_image)`（头
`quirewise/pdf_raster/pdf_raster_graphics.h`，仅 `QUIREWISE_PDF_SDK_USE_GRAPHICS=ON`
构建导出）。它不接收 PDF view/document/display list：调用者用
`QwPdfRasterGraphicsTarget` 给设备宽高、scale、origin_x/origin_y（
`device_x=(x-origin_x)*scale`, `device_y=(origin_y-y)*scale`）、背景与
像素预算；支持同一命令子集，返回 top-down 预乘 RGBA8 与 malloc 所有的像素
（透明背景上 50% 红为约 `128,0,0,128`）。
未完成列表、无效目标、超预算、未支持命令/状态均先拒绝并把输出清零，
不返回部分像素；成功输出在源 Graphics 列表/资源销毁后仍归调用者所有。
该入口不伪装成完整 Layout/字体生产者，也不把 PDF 私有指针带入 Graphics；
现有 PDF 路由仍走同一回放实现与旧执行器回退。
`pdf_raster_graphics_png_source_test` 另用 Quirewise::Png 解码真实 24×16 PNG
页，把 RGB 样本借入同一个 `QgrDisplayList` 类型，再经该公共入口 1:1 渲染；
384 个 RGBA 像素与解码页完全一致，证明 PDF 之外的第二个真实栅格页面来源
可复用同一 Graphics→Raster 消费者（不等于 Render 自有调度或性能签出）。

`Quirewise::Render` 现提供格式无关的同一调度入口 `qwrender_graphics`：Render
负责命令顺序、延迟裁剪、软遮罩递归与作用域预检，Raster 后端只做像素原语。
Graphics ON 时 Raster 公开 `qw_pdf_raster_graphics_backend()`，调用方先
`qwrender_backend_register(...)`，再把 PDF 与 PNG 冻结的 `QgrDisplayList`
交给同一入口；`QwRenderFrame` 记录 `backend=raster`、dispatch id，
`QwRenderStats` 记录实际后端调用次数。断开后端后该入口返回
`ERR_BACKEND_UNAVAILABLE` 并清零输出，不返回旧帧。该库位于独立
`quirewise-render` 包，不链接 PDF/View/Font；Raster 对 Render/Graphics 的边
是单向的，Direct `qw_pdf_raster_graphics_display` 仅作兼容对照。
`pdf_raster_graphics_render_dispatch_test` 在 CTest 中复核 PDF 整页/旋转/
软遮罩/渐变/网格/透明组与真实 PNG 的逐字节差分，并覆盖断开与重连。
Graphics ON 的 PDF 页产品路由也已把既有 `RasterCtx` 经后端私有
attach/detach 借给 `qwrender_graphics_existing()`，accepted 页由
Quirewise::Render 调度。

公开接口 `qw_pdf_render_page_to_graphics()` 可把受支持的版面文字转换为字形运行。
文字模式 4–7 使用字形内部形成裁剪区域。标有 `QGR_GLYPH_RUN_FLAG_DEFER_CLIP`
的运行累积覆盖率，直到最后一个裁剪运行绘制结束，再把合并区域与原裁剪区域相交。
使用方应同步更新 Graphics 和回放后端。产品默认启用通用文字回放，支持的版面
文字页由 Graphics/Render/Raster 执行；测试仍可用私有开关显式禁用文字回放，
观察整页回退路径。直接绘制接口 `qw_pdf_raster_graphics_display()` 仍拒绝字形
命令。`clip-runs.pdf` 与 `ocg-pattern.pdf` 默认均经通用路径 accepted=1、
fallbacks=0，像素、ops 与旧 CPU 一致。重叠步长等预检拒绝会尝试整页回退；
旧 CPU 也拒绝时页面返回 `-5` 且不输出像素，非法步长在 PDF 显示列表生成阶段
即可失败。

## 平铺图案

旧 CPU 执行器支持有色、不重叠的矩形瓦片填充：按设备像素中心反算瓦片坐标，
保留边界框内空白、外部路径覆盖率与裁剪；图案描边、未着色、嵌套图案与文字
瓦片超出旧 CPU 范围并明确失败。启用 Graphics 后，产品路由经 PDF 适配器、
Render 与 Raster 后端处理图案资源：有色不透明矩形填充走与旧 CPU 语义一致的
点采样快速路径（包含正负步长、相位、矩阵、裁剪与 1.25 倍非整数边界）；其他
已接纳的瓦片内容在透明层中渲染后按当前路径/裁剪/遮罩合成。当前新增测试覆盖
未着色填充、有色描边；图案内嵌 TrueType 文字经字形命令回放，
每个瓦片与旧 CPU 参考页逐像素一致。图案定义可嵌套（深度上限 8，自引用达到
上限时 RESOURCE_LIMIT 且不返回部分列表）。图案作用域内的 Type3 字体会按当前
资源域解析 CharProc，并作为瓦片几何直接进入子列表，不依赖文字回放开关；
测试核对 20×20 页四个瓦片中的蓝色方块像素。
资源上限和复验命令见[平铺契约](../docs/TILING-PATTERNS.md)。

## 缩略图

`qw_pdf_raster_thumbnail(doc, page, max_w, max_h, options, &image)` 按最大边
等比缩放，不放大超过 `options->scale`；其余选项（背景、视口、预算）照常生效。

## 用法

```c
QwPdfRasterOptions options;
qw_pdf_raster_options_init(&options);
options.scale = 1.5;              /* 1.5 px per point */
QwPdfRasterImage image;
QwStatus status = qw_pdf_raster_page(doc, 0, &options, &image);
/* image.pixels: RGBA, image.width x image.height */
qw_pdf_raster_image_free(&image);
```

## 屏幕与打印用途

`qw_pdf_raster_page_for_purpose(doc, page, purpose, &options, &image,
&diagnostics)` 接受显式用途
（`QW_PDF_PURPOSE_VIEW` / `QW_PDF_PURPOSE_PRINT`）。VIEW 按注释 `Hidden` /
`NoView` 和可选内容 `/AS /Event /View`、`/Usage /View` 过滤；PRINT 按
`Hidden` / `Print` 和 `/AS /Event /Print`、`/Usage /Print` 过滤。view、
render、raster 三层分别有 `*_for_purpose` 入口，旧入口保持原有阅读行为
（注释不按 `/F` 过滤，可选内容只看 `/D /ON`、`/OFF`）。

打印调用端必须读取诊断，不能用 `ops_skipped == 0` 证明完整：
`QwPdfRasterDiagnostics` 报告 `annotations_missing_appearance`、
`widgets_missing_appearance`、`needs_appearances` 与
`QW_PDF_RASTER_DIAG_FLAG_*`。存在应绘制但无可用 `/AP /N` 的注释时
`QW_PDF_RASTER_DIAG_FLAG_INCOMPLETE` 置位；此时位图缺少内容，不得当作完整
打印或屏幕输出。C 接口通过 `options.allow_truncated` 与 `image.truncated`
表达像素预算截断，预算不足默认返回 `ERR_RESOURCE_LIMIT`，同一次调用同时
返回跳过计数与缺失外观诊断。

共享库 ABI 3 统一使用 `qwv_raster(doc, page, &QwvRasterRequest,
&QwvRasterReport)`：`purpose` 只有 `VIEW=0` / `PRINT=1`，不再有 legacy 数值；
请求同时携带 `scale`、`max_pixels`、区域（display 坐标、`ceil()` 范围）、
`QWV_RASTER_FLAG_ALLOW_TRUNCATED` 与 `operation_id`。失败时 report 清零且不分配
像素；`allow_truncated` 时返回顶部并置 report flag 位 0；`qwv_raster_free()`
释放 report 像素。旧 `qwv_raster_page*`、`qwv_free_pixels`、
`qwv_raster_purpose_mask` 与 `qwv_cancel_capabilities` 均已删除（见
`../docs/ABI-3.md` 与 `../docs/MIGRATION-ABI-3.md`）。

静态 C 入口（`qw_pdf_raster_page_for_purpose()` 等）仍使用 `QwPdfPurpose`
（`VIEW=0`/`PRINT=1`），与 `QwvRasterRequest.purpose` 数值相同；qwv 不再接受
legacy 目的，未知值返回 `-1`。Dart 绑定必须由下游按 ABI 3 重做，不再保留
legacy 目的或旧库回退。

用途与打印授权在 ABI 3 中由库统一：PRINT 按打印语义绘制，并要求 `qwv_security_info`
的有效打印权限为 `ALLOWED` 或 `REDUCED_QUALITY`；`DENIED`/未知返回 `SECURITY`
（-13）且不产生像素，VIEW 不受打印权限限制。预取消优先于权限与预算判定。
调用端仍必须在仅受限质量时走低质量打印路径，不得把原始文档或全分辨率位图
交给打印机。

合成样本、生成方式、像素区域断言与已知限制见
[`tests/data/purpose/README.md`](tests/data/purpose/README.md)；样本矩阵由
`tests/generate_purpose_samples.py` 生成，`tests/pdf_raster_purpose_matrix.py`
在 CTest 中逐区域断言。qwv ABI 3 的导出面只包含公开符号；能力由
`qwv_capabilities()` 一次返回，旧库必须在读取结构前经 `qwv_abi_version()` 拒绝。

## qwv 共享库 ABI 与镜像

共享库 `qwv_*` 的规范声明在 [`native/include/quirewise/qwv.h`](../native/include/quirewise/qwv.h)，
唯一实现是 [`bindings/quirewise_view_shim.c`](bindings/quirewise_view_shim.c) 与
[`bindings/qwv_text.c`](bindings/qwv_text.c)。实现包含该头，并在 x64 上以
`_Static_assert` 与 `native/tests/qwv_layout_exact.h` 固定全部 23 个结构的尺寸/对齐/
字段偏移（`QwvRasterRequest` 88B、`QwvRasterReport` 96B、`QwvMetadataInfo` 120B、
`QwvPageInfo` 120B 等），避免声明与实现漂移。Windows 由
`native/quirewise_view.def`、Linux 由 `native/quirewise_view.map` 只导出 86 个
`qwv_*` 符号。修改 qwv 结构或函数时，先改 `native/include/quirewise/qwv.h`，
再同步生成布局断言与导出清单。镜像：

- **Dart FFI**：下游绑定按 [`../docs/ABI-3.md`](../docs/ABI-3.md) 与
  [`../docs/MIGRATION-ABI-3.md`](../docs/MIGRATION-ABI-3.md) 重做；ABI 2 绑定与
  旧库回退矩阵不再适用。
- **Python 验证脚本**：`native/tools/verify_abi.py`、`verify_native.py`、
  `verify_security.py`、`verify_metadata.py`、`verify_page_geometry.py`、
  `verify_raster_report.py`、`verify_cancel.py`（全部 ABI 3，共享 `qwv_ctypes.py`）。
  `verify_abi.py --expect-mismatch` 用于真 ABI 2 库的显式拒绝负例。
- **原生测试**：`native/tests/qwv_abi_test.c`、`qwv_text_test.c`、
  `qwv_raster_test.c` 与 `native/examples/qwv_consumer.c`，由
  `-DQUIREWISE_VIEW_BUILD_TESTS=ON` 构建并只链接共享库/公开头。
- **文档**：本文件、[`../view/README.md`](../view/README.md)、根
  [`../README.md`](../README.md)、[`../docs/ABI-3.md`](../docs/ABI-3.md)。

`qwv` 为 ABI 3（`QWV_ABI_VERSION 3`）；不再保留 ABI 2 兼容符号、旧结构或旧库
回退。`QUIREWISE_PDF_SDK_VERSION` 为 0.66.0；`native-v*` 发布标签由发布流程打在
当前候选上。

## 构建

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DQUIREWISE_TYPES_SOURCE_DIR=../quirewise-types `
  -DQUIREWISE_CORE_SOURCE_DIR=../quirewise-core `
  ... -DQUIREWISE_PDF_RENDER_SOURCE_DIR=../quirewise-pdf-render
cmake --build build
ctest --test-dir build --output-on-failure
```

依赖：types → core → pdf → pdf-view → pdf-render → pdf-raster（严格 DAG）。

## 像素 golden

`pdfrasterdump` 输出稳定摘要（尺寸、非背景像素数、包围盒、平均色、skipped），
`tests/pdf_raster_golden.py` 与 `tests/golden/*.txt` 对比；尺寸/skipped 精确，
计数与颜色带小容差以兼容不同编译器。格式有意变更后用::

    $env:QW_UPDATE_GOLDEN = "1"
    python tests/pdf_raster_golden.py <pdfrasterdump> tests/data/pdf tests/golden

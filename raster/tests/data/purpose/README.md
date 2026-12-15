# 屏幕与打印用途样本矩阵（U03）

本目录是 `qw_pdf_*_for_purpose()` 的合成 PDF 与像素区域预期。每个样本由
`raster/tests/generate_purpose_samples.py` 确定性生成，`matrix.json` 给出
每个用途下应命中的区域、主色/白区、深色像素和诊断计数。
`raster/tests/pdf_raster_purpose_matrix.py` 通过 `pdfrasterdump --purpose
view|print --rgba` 取原始 RGBA 后逐区域断言，不以 bbox 或非白像素总数代替。

## 样本与预期

| 文件 | 内容 | 屏幕（view） | 打印（print） |
|---|---|---|---|
| `purpose-annotations.pdf` | 4 个 Square 注释，`/F` 依次为 `0`（仅屏幕）、`36`（Print+NoView，仅打印）、`6`（Print+Hidden）、`4`（Print），均有 `/AP /N` | 绘制第 1、4 个；第 2、3 个区域纯白 | 绘制第 2、4 个；第 1、3 个区域纯白 |
| `purpose-forms.pdf` | 3 个 Widget：选中 `/V /Yes /AS /Yes`（绿色填充 + 内嵌 Type1C 字形 OK）、未选中 `/AS /Off`（黑框）、缺失外观 `/FT /Tx` 且无 `/AP`（`/V (Alice)`）；`/AcroForm /NeedAppearances true` | 选中的绿色区域与深色字形、未选中框；缺外观区域白色；`missing_annotations=1`、`missing_widgets=1`、`needs_appearances=1`、`flags=7` | 同左（Widget 带 `/F 4`） |
| `purpose-forms-rot90.pdf` | 同上，页面 `/Rotate 90`，输出 200×300 | 选中控件位于顶部中央，未选中与缺失控件依次向下 | 同左 |
| `purpose-ocg.pdf` | BDC 图层 `MC1/MC2/MC3`、Form XObject `FmView/FmPrint`、页面图像 `ImView/ImPrint`，均带 `/OC`；默认配置 `/D /ON [/oc1 /oc2]`，`/AS` 的 `/Event /View`、`/Event /Print` 与 `/Usage` 状态相反 | `MC1` 红、`FmView` 蓝、`ImView` 蓝；`MC2`、`FmPrint`、`ImPrint`、`MC3` 白色 | `MC2` 绿、`FmPrint` 黄、`ImPrint` 红；`MC1`、`FmView`、`ImView`、`MC3` 白色 |
| `purpose-ocg-nested.pdf` | 顶层 Form 无 `/OC`，其资源中的图像 XObject 各带 `/OC`，验证 Form 作用域内的图像用途判定 | 屏幕层图像蓝色，打印层图像白色 | 屏幕层图像白色，打印层图像红色 |
| `purpose-transparency-font.pdf` | 50% 红色注释外观叠在蓝色页面内容上；FreeText 注释外观使用内嵌 Type1C 字体绘制 `OK` | 叠加区接近 `[127,0,128]`；字形区有足量深色像素 | 同左（打印不丢失透明度与内嵌字体） |

`purpose-forms.pdf` 与 `purpose-forms-rot90.pdf` 是交 U02 的缺失外观诊断样本：
两种用途下都出现 `ops_skipped=0`、`missing_annotations=1`、`missing_widgets=1`、
`needs_appearances=1`。`skipped=0` 不能据此判为完整，调用端必须读取缺失外观
计数/标志。

## 生成

```bash
python raster/tests/generate_purpose_samples.py
```

脚本只读取同仓 `raster/tests/data/pdf/cff-text.pdf` 中的内嵌 Type1C 字体，其余
全部内联构造；重复运行得到逐字节相同的 PDF。

## 执行区域断言

```bash
# 在 CTest 中（已注册为 quirewise_pdf_raster_purpose_matrix）
python raster/tests/pdf_raster_purpose_matrix.py \
  <build>/raster/pdfrasterdump tests/data/purpose/matrix.json
```

`matrix.json` 的每个 `region` 支持 `rect`（设备像素，左上原点，scale=1）、
`white`、`white_min`、`dark_min`、`nonwhite_min`、`nonwhite_max`、
`dominant_rgb` + `dominant_tolerance` + `dominant_min`。`case.diagnostics`
精确比较 `missing_annotations`、`missing_widgets`、`needs_appearances`、`flags`。

## 默认行为与用途语义

- 历史入口（`qwv_raster_page`、`qw_pdf_raster_page`、`qw_pdf_render_page`、
  `qw_pdf_view_page_annotations/forms/images`、`qw_pdf_view_oc_visible_in_scope`）
  保持原行为：注释不按 `/F` 过滤，可选内容只看默认配置的 `/ON`/`/OFF`，不评估
  `/AS` 与 `/Usage`。这些入口的像素与 `e95a547` 基线逐字节一致。
- 显式用途入口（`*_for_purpose`）按规范评估：VIEW 使用注释 `Hidden`/`NoView`
  与 `/AS /Event /View`、`/Usage /View`；PRINT 使用 `Hidden`/`Print` 与
  `/AS /Event /Print`、`/Usage /Print`。调用端要规范屏幕语义时应使用显式
  VIEW，不要假设历史入口等价于 VIEW。

## 已知限制（无法忠实输出时）

- 不合成外观流。`/AP /N` 缺失或不可解码的可见注释/Widget 不绘制，并计入
  `annotations_missing_appearance` / `widgets_missing_appearance`；页面
  `/AcroForm /NeedAppearances` 为真时额外设置 `needs_appearances` 与
  `QW_PDF_RASTER_DIAG_FLAG_NEEDS_APPEARANCES`。调用端不得把这种结果当作完整。
- 仅枚举页面 `/Annots` 中的注释；只出现在 `/AcroForm /Fields` 的字段不计数。
- Widget 外观按 `/AS` 选择状态；无匹配时退回 `Off` 再退回首个状态。不根据
  `/V` 或 `/MK` 生成外观，也不支持富文本/边栏外观等未实现形式。
- OCG 只评估默认配置 `/D`；不处理 `/Configs` 切换、`/Locked`、`/ListMode`、
  `/Category`、`/Intent`。`/Usage` 通过 `/AS` 中匹配 `/Event` 的条目生效；
  支持 `/OCMD` 的 `/VE` 表达式与 `/OCGs` + `/P` 策略。
- 渲染器不解析 Form 内再嵌套的 Form XObject（原有能力边界）；顶层页面
  Form XObject、Form 内图像及注释外观内的 `/OC` 图像已按用途评估。
- 字体沿用现有渲染器能力；无法绘制的文本/图像属于显示列表跳过统计（U02
  覆盖范围），不属于外观缺失计数。

# 05 · 生成与排版接入

[← 文字与选择](04-text.md) · [总览](../README.md) · [视图与运行时 →](06-viewer.md)

## 0.1.0 范围与后续扩展

当前包只写入内存，支持页回调、图形与图片、按完整行分页、带源文字、元数据和 JPEG 编码策略。绘制失败时中止文档。诊断针对 `drawText / drawLines` 检测到的缺字、合成文字或缺少映射。任意 Canvas 操作、嵌入字体和阅读器的最终逻辑复制结果仍需要独立验证。文件替换、流式输出、严格语义模式和新排版片段适配是后续工作。

## 可独立使用的页画布

`scoop.pdf.writer` 创建新文件。调用者决定页序、尺寸、页边距和内容。首个后端使用已经随 `scoop.graphics 0.1.8` 发布的 SkPDF。无需打开 PDFium、创建窗口、启动应用事件循环或等待新的段落排版引擎。

[0.1.0 实现与示例](../src/scoop.pdf.writer/README.md)已覆盖下列内存输出接口。`layout` 是调用方拥有的 `scoop.graphics.text.TextLayout`，含三行。这里只输出前两行，每页一行。`artwork` 是同一份已录制的 `Drawing`，在回调期间保持有效。

```scoop
import scoop.graphics.*
import scoop.graphics.text.*
import scoop.pdf.*
import scoop.pdf.writer.*

val output = writePdf { document ->
    for (line in 0L..<2L) {
        val width = 300.0 + line.toDouble() * 50.0
        document.page(PdfPageSize(width, 180.0)) { page ->
            page.drawLines(layout, TextLineRange(line, line + 1L), Point(20.0, 20.0))
            page.canvas.translate(10.0, 80.0)
            page.canvas.drawDrawing(artwork)
        }
    }
}
val bytes = output.bytes
```

| 接口 | 语义 |
| --- | --- |
| `writePdf(options: PdfWriteOptions = PdfWriteOptions(), block: (PdfWriter) -> Unit): PdfOutput` | 创建并独占一次文档事务。回调正常返回才完成输出。首版至少一页。 |
| `PdfWriter.page(size: PdfPageSize, draw: (PdfPageWriter) -> Unit)` | 同步打开一页，按正常返回顺序提交。不允许嵌套或并发。 |
| `PdfPageWriter.index: Long / size: PdfPageSize / canvas: Canvas` | 页索引从 0 开始。只在本次回调和创建线程使用。不能保存到其他对象供稍后绘制。 |
| `PdfPageWriter.drawText(layout: TextLayout, origin: Point = Point(0.0, 0.0))` | 使用 `Canvas.drawText(layout, TextDrawMode.WithSource, origin)`。 |
| `PdfPageWriter.drawLines(layout: TextLayout, lines: TextLineRange, origin: Point)` | 调用 `Canvas.drawTextLines(layout, lines, origin, TextDrawMode.WithSource)`。空行范围不绘制。 |
| `PdfOutput` | 独立的 `bytes: Array<Byte>`、`pageCount: Long` 和 `diagnostics: Array<PdfDiagnostic>`。不依赖 writer 或源布局的存活。 |

页坐标和字号都使用 pt，原点为左上角。图像以目标矩形决定纸面尺寸。屏幕缩放和显示器 DPR 不进入文件。页内混合原生画布与文字便捷入口时，文字继承当前变换与裁剪。调用方要为局部变换保存和恢复状态。

## 生成合同

`PdfWriteOptions` 包含共享 `metadata`、`imageEncoding`、`rasterDpi`、`maxPages` 和 `maxOutputBytes`。默认测试配置为 `Lossless`、72 dpi、1 万页、128 MiB。上限为策略值，执行前核对正数、有限性以及 SkScalar 和缓冲区范围。`rasterDpi` 只控制后端必须光栅化的效果，不能改变页面尺寸或重排文字。

- [固定版本 SkPDF 配置](https://github.com/google/skia/blob/f326a1e25fc736704063922b9ce76b527b1c5efe/include/docs/SkPDFDocument.h)中无损编码策略对应 `fEncodingQuality = 101`。`Jpeg(quality)` 仅接受 0 到 100，用于符合条件的不透明图像。通过 [MetadataWithCallbacks](https://github.com/google/skia/blob/f326a1e25fc736704063922b9ce76b527b1c5efe/include/docs/SkPDFJpegHelpers.h) 配置 JPEG 编解码。透明位图不能静默合成白底。新增的 `Image.encodeJpeg` 用于应用另行导出图片，写 PDF 无需逐张预编码。
- 保留可表达的文字、路径与图像。按 [SkPDF 对绘制效果的支持](https://skia.org/docs/user/sample/pdf/) 评估滤镜、透视、混合和阴影。记录能观测到的退化。任意 Canvas 指令和已录制内容可能不可分析，不能靠一个“没有警告”标志保证每个字都可复制。
- 文件接口留到下一步。`writePdfFile` 应先写目标目录内的临时文件，完成并确认底层输出成功后再替换目标。失败不覆盖旧文件。直接流输出若无法回滚，必须单独声明部分写入合同。首版只有内存返回，避免把未完成文件交给调用方。

### 资源状态

```text
创建 → 文档可用 → 页绘制中 → 文档可用 → 正在结束 → 已完成
              任一未完成状态发生致命错误 → 已中止
```

1. 原生桥先创建受限输出流，再调用 `SkPDF::MakeDocument`。流至少存活到文档结束。任一步失败按逆序释放。输出流对超过上限、写入失败设置永久错误位。
2. `beginPage` 返回的指针由 [SkDocument](https://github.com/google/skia/blob/f326a1e25fc736704063922b9ce76b527b1c5efe/include/core/SkDocument.h) 拥有。只在桥内部调用 [withExternalSkiaCanvas](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics/src/native/canvas.scoop)，离开借用后再 `endPage`。回调没有权限提前结束页。保存下来的 Canvas 后续访问必须报错。
3. 页回调抛出异常时先撤销借用，调用 `abort()`，丢弃整份结果，原异常继续向上传播。即使外层捕获了该页错误，此 writer 也已失效。禁止在 finally 中无条件把失败文档当作成功提交。
4. 正常退出时调用 `close()` 完成尾部结构，再检查流错误、页数与最终长度。SkDocument 的 close 没有成功布尔返回值。只有无错误时才能取走字节。流长度上限不代表后端的总峰值内存有硬保证。
5. 文档、页对象和 Canvas 都不跨线程、不可挂起。调用方拥有的布局、图片和 Drawing 仍由调用方释放。生成器不得关闭其借入的字体集合或布局。

## 同宽分页

`PdfWriter.pages(layout: TextLayout, size: PdfPageSize, content: Rect)` 接受已排好的同宽布局，自动分页。调用者需保持布局宽度与内容区匹配。超宽、超高或无效内容框会被拒绝。手动分栏时可直接使用下面的行 API。

现有 [TextLayout.fitLines 和 lineBounds](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics.text/src/lines.scoop) 适合同宽页面。以整行范围 `[first, endExclusive)` 消费已排好的布局。

1. 宿主先确定本页内容框。`fitLines(first, availableHeight)` 选择能完整放入的连续行，`lineBounds(part).height` 给出所占行框高度。
2. `drawLines` 已将所选第一行顶边移到 `origin.y`，并保留原段水平方向的对齐。再次扣减该行的初始 y 会使第二页错位。禁止只把整段平移后裁剪来模拟分行输出，隐藏内容可能仍在文件中被提取。
3. 非空结果令 `first = endExclusive`。空范围时若本页已有内容则换页。全新同尺寸页仍放不下一行时向宿主报告超高行，由宿主明确改变页框、允许溢出或终止，不能无限创建空页。
4. 宽度发生变化时，不能对原布局截取一段字符串后猜测续排。首版便捷分页只承诺同宽路径。复杂版式交给上层排好再送入 writer。

<a id="layout"></a>
## 接入未来的 scoop-text

以 `scoop-text@3db7c0e` 的 `docs/02-model.md`、`03-api.md` 和 `06-validation.md` 为依据。以下只约定衔接点，不把下述提案写入当前发布依赖。

| 文档层已确定的输入 | PDF 适配器要做的事 |
| --- | --- |
| `SourceStamp` 和最终选中的 `ParagraphFragment` | 校验段落身份和修订，按页放置使用片段的局部物理坐标。只消费已提交的片段。 |
| `FontPack / FontKey` 与字体环境 | 恢复同一字节身份、字面索引、变轴和合成参数。无法恢复时报告字体不匹配，不能用家族名重新匹配另一字面。 |
| `SkiaRenderer.draw(canvas, fragment, origin, palette, objects)` | 复用绘制器处理背景、字形、裁剪、行内对象和装饰。对象绘制后恢复状态。不得在 writer 中再次塑形或断行。 |
| `fragment.visit(PaintVisitor)` | 决定视觉层次。同一字形可因分色被多次裁剪绘制。 |
| `fragment.glyphRuns() + fragment.sourceMap` | 以规范字形序列和段落源范围建立独立的语义计划。按文档阅读顺序处理，保留生成、注音、锚点和对象替代文字的区别。 |

现有 `scoop.graphics.text.GlyphRunFont.index` 只在原布局内有效。`GlyphSource.Text / Synthetic / Unavailable` 说明已显示内容的来源，无法仅凭它和字体名还原可嵌入的精确字体。两套 `glyphRuns()` 不能假定同名同义。首版把源文字随原始绘制一同交给 Skia。用 `Drawing` 回放时，必须在**录制时**就选用 `WithSource`。

**贯穿样例。** 按 `scoop-text` 的五行绕图样例，第一块区域消费 `[0,33)`，第二块消费 `[33,48)`。若宿主为孤行规则撤回第一块末行，第一块改为 `[0,24)`，下一块第一行必须从 24 到 36。确认分页后才进入页回调。不要先写出 33，再要求已经关闭的 PDF 页回退。公式对应 `[21,24)` 的对象记录，视觉绘制用对象矩形，语义计划用对象备用文字，不能重复输出占位符。

## 可选择文字的承诺

1. **外观**依靠独立渲染器检查文字、路径、图片及位置。路径化或整块光栅化可以保留外观，通常无法保留可选择文字。
2. **源映射**要求字体、字形、位置、簇和实际 UTF-8 一起进入后端。按受支持字体检查嵌入、子集和 ToUnicode 的实际结果。缺失的映射要显式诊断，不能根据字形 ID 逆推 Unicode。
3. **逻辑文本**要求跨阅读器回读验证。分色连字、RTL、竖排、行内对象、缺字和多栏各有样本。后续评估结构树、标记内容、ActualText 或单次语义发射能否解决目标场景。未证明前不承诺任意阅读器精确复制、PDF/UA 或 PDF/A 合规。

首版提供画布和带源绘制，不开放无法兑现的“强制全部可复制”开关。将来如引入严格模式，必须限制可接受的绘制路径、在输出前验证字面与源映射，并对无法证明的内容拒绝提交。[分色连字实测](07-validation.md#observed)是升级这一承诺的必过案例。

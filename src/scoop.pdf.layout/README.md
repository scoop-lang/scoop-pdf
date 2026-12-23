# scoop.pdf.layout

这一可选库把已经排好的 `ParagraphFragment` 或 `Pagination` 放入 PDF。普通页画布、旧版同宽文字分页和 PDF 阅读器均可单独使用。导出只需字体包和渲染器。PDFium 仅用于回读核验。

## 从已确认的分页导出

```scoop
import scoop.graphics.*
import scoop.pdf.*
import scoop.pdf.writer.*
import scoop.pdf.layout.*
import scoop.text.layout.*
import scoop.text.layout.host.*
import scoop.text.layout.skia.*

val pack = fontPack([FontEntry("Body", bytes)])
val stamp = SourceStamp(42L, 3L)
val style = RunStyle(FontRequest(["Body"], 20.0))
val input = plainParagraph(stamp, "First\nSecond", style)
val result = skiaEngine(pack).use { engine ->
    paginate(engine.prepare(input), [
        rectRegion(120.0, Some(32.0)), rectRegion(120.0)
    ], PagePolicy(1L, 1L))
}
val page = PdfPageSize(320.0, 220.0)
val plan = planPdfLayout(stamp, result, [page, page], [
    PdfColumn(0L, Point(12.0, 20.0)), PdfColumn(1L, Point(12.0, 20.0))
])
val output = skiaRenderer(pack).use { renderer ->
    writeLayoutPdf(plan, renderer, requireComplete = true)
}
```

`bytes` 是调用者提供的字体。示例采用测试字体 Roboto。单位为点，原点在页左上，页和栏索引从 0 开始。栏数组与宿主提供的区域数组一一对应。多个栏可以指向同一物理页，跳过的区域不产生内容。明确给出的空白页保留。已关闭的引擎不参与绘制，渲染器必须来自原字体包。

## 阅读顺序与选择

- `pdfFragment(expected, fragment)` 核对修订，遍历规范字形和源范围，按逻辑顺序给出 `spans`、`text` 和 `issues`。范围是段落原串的 UTF-8 字节。注音和自动生成的标记保留显示来源，正文只保留基文。行内对象使用登记的替代文字。
- `pdfLayoutPlan(pages)` 接受宿主按阅读顺序提供的 `PdfLayoutPage` 与 `PdfBlock`，允许多个段落。每个段落要求连续的完整片段，同一段不能混用修订或不同输入实例。跨页续排不加入分隔符。不同段落由 `logicalText(separator)` 的参数分隔。
- `writeLayoutPdf` 在开页前核对字体域和对象画笔。一个段落使用一个 P 节点。对象按源位置绑定 Figure 或 Formula 和 Alt。宿主可通过 `objectRole` 选择角色。没有 `ObjectPainter` 时拒绝绘制带对象的片段。对象画笔只在当前页的借用画布上同步工作。
- 用 `PdfPageWriter.drawFragment` 可手动放置单一片段或接入自定义标签树、页眉和链接。也可在 `writePdfTo` 或 `writePdfFile` 的回调里调用。手动放置的阅读顺序和跨页连续性由宿主控制。

`requireComplete` 拒绝缺字、缺失对象替代文字、截断和行溢出。它不约束宿主画笔中另画的内容。旧版文字路径的 `PdfTextPolicy.RequireMapped` 禁止任意画布访问，在该适配器中会被拒绝。分色连字只为首个裁剪附带源字节，分色重绘、注音、阴影和描边用轮廓。语义计划不能强制阅读器采用指定复制顺序。SkPDF 的 Alt 也不能替代任意 ActualText。详见[静态审查](../../docs/review-layout.md)。

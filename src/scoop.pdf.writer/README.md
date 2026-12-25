# scoop.pdf.writer

使用 `scoop.graphics 0.1.11` 的 SkPDF 从空白画布生成多页 PDF。库本身不加载 PDFium，也不需要窗口。支持与 scoop.ui 相同的 12 个目标。Web 和无系统字体的宿主应注册字体字节，并为段落指定字体族。

```scoop
import scoop.pdf.*
import scoop.pdf.writer.*
import scoop.graphics.*
import scoop.graphics.text.*

val options = PdfWriteOptions(metadata = PdfMetadata(title = Some("两页文字")))
val output = FontCollection(false).use { fonts ->
    fonts.register(fontBytes, "Document")
    Paragraph(fonts, "Page 1\nPage 2", textStyle { families = ["Document"] }).use { paragraph ->
        paragraph.layout(240.0).use { layout ->
            writePdf(options) { doc ->
                for (i in 0L..<2L) {
                    doc.page(PdfPageSize(300.0, 180.0)) { page ->
                        page.drawLines(layout, TextLineRange(i, i + 1L), Point(20.0, 20.0))
                        page.canvas.drawRect(Rect(20.0, 60.0, 100.0, 2.0), Paint(Color.Black))
                    }
                }
            }
        }
    }
}
val fileBytes = output.bytes
```

页面尺寸和画布坐标均用 pt，原点在左上角。`page.drawText` 和 `page.drawLines` 传递源映射，`page.canvas` 接受现有图形命令。画布借用仅在同步页回调内有效。回调抛错会丢弃文档，调用方继续拥有字体、布局和图像。生成至少一页，默认上限 1 万页与 128 MiB 输出。`PdfImageEncoding.Jpeg(85)` 可压缩适用的不透明位图，默认使用无损编码。

`doc.pages(layout, size, content)` 按可放下的完整行将同宽布局分页，内容框须位于页面内。无法放入一行时抛出 `IllegalArgumentException`。分页不会改变段落宽度。若需重新断行，先由宿主完成排版。

`PdfOutput.diagnostics` 记录便捷文字入口中可观察的缺字、来源缺失和合成文字。任意画布指令、分色连字及字体嵌入结果需要另行回读验证。源码构建使用与 graphics 同一版本的 Skia 头文件，详见仓库工作流。

## 输出目标与限制

三个入口共用一次文档事务，接受相同的 `PdfWriteOptions` 和同步回调。只有成功结束 SkPDF 文档，才开始交付。绘制期间可使用 `page.drawRect`、`drawPath`、`drawImage` 和 `drawDrawing`，图片和录制对象的所有权仍属调用者。

| 入口 | 结果与失败处理 |
| --- | --- |
| `writePdf(options) { doc -> … }` | 返回含独立字节数组、页数和诊断的 `PdfOutput`。 |
| `writePdfFile(path, options, replaceExisting = true) { doc -> … }` | 在目标目录建临时文件，全部写入并同步、关闭后才移动到目标路径。设 `replaceExisting = false` 可拒绝覆盖。 |
| `writePdfTo(sink, options) { doc -> … }` | 将完成的文件分块交给 `scoop.platform.io.ByteSink` 并刷新，调用者负责关闭。接收端出错可能已收到前缀。 |

文件和流接口返回 `PdfExport(byteCount, pageCount, diagnostics)`。原生端在内存中暂存整份输出，`maxOutputBytes` 限制最终文件字节数，无法限制 Skia 的全部中间分配。文件接口使用同目录移动，不承诺断电后目录项持久化。写入和同步错误按底层异常传播。

`compression` 支持默认、不压缩、快速、均衡和最佳压缩。`rasterDpi` 默认 72，仅影响需光栅化的效果。`rasterizeAlphaGradientsForPrinting` 可对半透明渐变启用打印兼容处理。`producer`、`language`、`created`、`modified` 可独立设置，日期用 `PdfDateTime` 表示，时区为相对 UTC 的分钟偏移。`archivalMetadata` 请求附加 XMP、输出意图与文档标识，会影响可重复生成。开启该项不保证 PDF/A 合规。

## 页面结构与链接

先定义结构树，在每页按节点 ID 标记绘制内容。节点须有唯一正整数 ID，根节点为 `Document`。最多 128 层，默认允许 10 万个节点。`tagged` 与 `artifact` 允许嵌套，退出恢复外层标记。

```scoop
val tree = PdfStructureNode(1, PdfRole.Document, children = [
    PdfStructureNode(2, PdfRole.Figure, alt = Some("图例中的黑色方块"))
])
val options = PdfWriteOptions(structure = Some(tree), language = Some("zh-CN"))
val output = writePdf(options) { doc ->
    doc.page(PdfPageSize(300.0, 180.0)) { page ->
        page.destination("legend", Point(20.0, 20.0))
        page.tagged(2) { figure ->
            figure.drawRect(Rect(20.0, 20.0, 16.0, 16.0), Paint(Color.Black))
        }
        page.link("https://example.org/", Rect(20.0, 20.0, 16.0, 16.0))
    }
}
```

`PdfOutline.Headings` 请求按标题生成目录，`Structure` 按结构节点生成。`page.linkTo(name, bounds)` 可引用后续页面上的 `destination`，名称不可重复，所有引用须在交付前解析。链接接受经过转义的可打印 ASCII，支持 http、https 和 mailto。默认最多 10 万个链接与目标。结构节点的 `alt` 和 `language` 是辅助语义，不会改写文字层或强制阅读器采用指定复制内容。

## 文字检查与分页

- 默认 `PdfTextPolicy.Report` 检查传给 `drawText / drawLines` 的实际行。`PdfDiagnostic` 携带页号、行号和可用的 UTF-8 源区间、字形及布局内字体编号、合成或替代文字。检查覆盖缺字、缺少映射、合成省略、截断、行内对象和同次绘制中不同字形运行重复覆盖同一来源。`maxDiagnostics` 默认 10 万条。
- `PdfTextPolicy.RequireMapped` 遇到上述问题会在绘制前拒绝该次文字调用，同时禁用任意 `page.canvas` 和 `drawDrawing`。可直接绘制图片、路径与矩形。检查范围是单次排版结果的已显示来源。字体嵌入许可、跨调用语义去重、目标阅读器的实际复制结果和 PDF/UA 合规均需另行核对。
- `planPdfPages(layout, size, columns, options)` 按传入的同宽栏顺序放入整行，返回只读 `PdfPagePlan`。`PdfPaginationOptions.minFirstLines / minLastLines` 限定有分割时的首段和末段行数。所有栏都无法推进时立即报错。可先检查 `plan.pages` 中的 `placements`，再调用 `doc.pages(plan)`。布局由调用者保持有效。不同宽度、图文绕排、注音与公式的分页由上层排版模块决定。

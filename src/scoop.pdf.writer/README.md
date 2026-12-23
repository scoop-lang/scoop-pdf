# scoop.pdf.writer

使用 `scoop.graphics 0.1.8` 的 SkPDF 从空白画布生成多页 PDF。库本身不加载 PDFium，也不需要窗口。首版支持 macOS、GNU/Linux 和 Windows 的清单目标。

```scoop
import scoop.pdf.*
import scoop.pdf.writer.*
import scoop.graphics.*
import scoop.graphics.text.*

val options = PdfWriteOptions(metadata = PdfMetadata(title = Some("两页文字")))
val output = FontCollection().use { fonts ->
    Paragraph(fonts, "Page 1\nPage 2").use { paragraph ->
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

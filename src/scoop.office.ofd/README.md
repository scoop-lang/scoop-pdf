# scoop.office.ofd

把 OFD 的可见页面转成 PDF，交给现有阅读器、存储或传输接口。转换只依赖 Scoop 的 ZIP、XML、图形和 PDF 写入能力。需要渲染或选字时再接入 `scoop.pdf.reader`。

## 最短路径

```toml
[dependencies]
"scoop:scoop.core" = "0.1.0"
"scoop:scoop.office.ofd" = "0.1.1"
"scoop:scoop.pdf.reader" = "0.1.3"
```

```scoop
import scoop.office.ofd.*
import scoop.pdf.reader.*

fun pageCount(input: Array<Byte>): Long {
    val pdf = openOfd(input).toPdf()
    return openPdf(pdf.bytes).use { it.pageCount }
}
```

`openOfd` 接受 `Array<Byte>`、`ByteSource` 和原生平台的 `Path`。三者都返回内存中的 `OfdDocument`，可多次选择不同输出。不需要关闭文档。流输入从当前位置读到 EOF。调用方拥有流和传入的字体集合。

| 调用 | 结果 |
| --- | --- |
| `document.toPdf(options)` | `PdfOutput`，含 `bytes`、页数和 PDF 文字诊断 |
| `document.writePdfTo(sink, options)` | 写入并刷新 `ByteSink`，返回 `PdfExport` |
| `document.writePdfFile(path, options, replaceExisting = true)` | 原生平台在目标目录暂存，再移动到指定路径，返回 `PdfExport` |

每种输出均可省略 `options`。文件和流来自 `scoop.platform 0.1.6`，显式使用 `PdfExport`、`PdfOutput` 或 `PdfWriteOptions` 时依赖 `scoop.pdf.writer 0.1.2`。

```scoop
import scoop.office.ofd.*
import scoop.platform.fs.Path
import scoop.platform.io.ByteSink

fun convert(path: Path, sink: ByteSink) {
    val options = OfdOptions(onWarning = { w -> println(w.part + " " + w.detail) })
    openOfd(path).writePdfTo(sink, options)
}
```

## 首版的外观范围

- 读取多个文档体，按页序绘制背景模板、页面内容、前景模板。处理页面物理框、页面块、对象边界裁剪、CTM、绘制参数继承和基础颜色。缺少有效纸张尺寸时使用 A4。
- 文字使用字体资源、字号、基线、水平伸缩、字重和斜体。支持 `DeltaX`、`DeltaY` 及其 `g` 重复语法。无逐字位移时按整段排版。显式定位时按 Unicode 标量绘制，复杂文字的连字和字形替换可能不同。
- 图片支持图形库可解码的 PNG、JPEG 和静态 WebP。路径支持 `S M L Q B C`，包括直线、二次和三次曲线、闭合、实色描边和填充。灰阶和 RGB 按 8 位分量处理，CMYK 使用近似转换。
- 支持嵌入的常规字体。若未嵌入或字体不可用，使用宿主字体。无系统字体的平台应在 `scoop.graphics.text.FontCollection` 中注册所需字形，并传入 `OfdOptions(fonts = Some(fonts), fallbackFamilies = ["文档字体"])`。转换会复制集合，不修改原集合。
- 不解释签名及签章、发票业务数据、附件、动作和注释。页面内容里的普通文字、线框和图片照常绘制。复合对象、弧线、JBIG2、复杂剪裁、图案、渐变和特殊字形映射等可能被略过或近似显示。输出不具有原始文件的签名或票据效力。

## 失败与资源边界

缺失的页面或资源、损坏的可选 XML、不可解码的图片及不支持的绘制对象可通过 `onWarning` 获知。其余可绘制内容会继续输出。诊断只覆盖已识别的省略，不能用来判定外观完全一致。格式不合法的 ZIP 或主入口、没有可输出页面、超过限制、PDF 写入和目标 I/O 错误会抛出异常。

转换库默认不另设压缩输入、解压条目、解压总量或 PDF 输出的字节上限。实际容量仍受 ZIP 格式、底层实现和可用内存约束。ZIP 条目只在内存中解析，流输入也需要缓冲。完成整份 PDF 后才向接收端写入，流本身失败时可能已经接收部分字节。

接收外部文件的应用可通过三个 `openOfd` 重载的 `zip` 参数传入 `scoop.archive.zip.ZipReadOptions`，按宿主资源设定输入、解压大小和条目数量。输出策略通过 `OfdOptions.pdf` 传入。显式传入的 `ZipReadOptions` 和 `PdfWriteOptions` 各自的默认限制仍然有效。

[实现和复核记录](../../docs/review-ofd.md)说明了资源作用域、坐标映射和降级边界。

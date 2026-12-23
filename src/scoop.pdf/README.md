# scoop.pdf

阅读与生成 PDF 共用的纯值类型。这个 Cone 仅依赖 `scoop.core`，不会链接 PDFium 或 Skia。

- `PdfPageSize(width, height)` 使用正的有限点数。调用 `validate()` 检查输入。已有页面的尺寸已计入文件旋转与有效裁剪框。
- `PdfMetadata` 的 `title / author / subject / keywords / creator` 均为 `String?`。缺失和空字符串分别存储。
- `PdfException` 携带 `PdfError`、操作描述、可选的零基页号、后端错误码和原始异常 `cause`。原生错误通常没有对应的托管异常。页回调和调用方输出流抛出的异常原样传播。错误码只用于诊断，程序应按 `kind` 分支。

`scoop.pdf.reader` 和 `scoop.pdf.writer` 可以独立使用。它们通过 PDF 字节互通，文档和页面对象各自管理。

# 01 · 架构与依赖

[总览](../README.md) · [页面与坐标 →](02-pages.md)

## 当前实现

[工作区](../Cone.toml)包含五个库。阅读器使用 [PDFium 版本锁](../scripts/pdfium.lock.json)选择支持仓库中单独发布的动态库。Unicode 位置映射已由 [scoop.text](https://github.com/scoop-lang/scoop-text/tree/main/src/scoop.text) 提供。生成端支持独立的页画布和可选的段落导出。接口、所有权和当前限制分别见[读写](review-io.md)、[视图](review-viewer.md)及[排版导出](review-layout.md)的静态审查。

## 两条路径在哪里相遇

阅读端接收已经定型的页面。即使页面有嵌入字体，也不能从提取出的字符串重新塑形来猜测字形在纸上的位置。生成端接收宿主决定的页、画布操作和排版结果。两者通过文件字节、页单位、元数据和错误报告互通。读取对象持有输入副本或只读文件句柄，创建对象拥有一个一次性的输出事务，两者没有共同的可写 `Document` 接口。

```text
文件或字节 → reader → 像素块、文字、几何 → ui → 选择、复制、检索和语义

页画布、图像、TextLayout → writer → 新 PDF → 可选的 reader 回读
段落片段及分页 → scoop.pdf.layout → writer → 新 PDF
```

例如把已有 PDF 的一页作为图片放进新文件，调用方要显式选择分辨率并绘制图像。这会丢失该页的文字层、链接和矢量结构。无损页面拼接、增量保存与批注写回需要独立的 PDF 对象操作能力，不能通过截图路径实现。

## 包边界

| Cone | 直接使用的领域依赖 | 负责 | 禁止依赖 |
| --- | --- | --- | --- |
| `scoop.pdf` | 基础值与异常 | `PdfPageSize`、`PdfMetadata`、`PdfException` 和稳定的错误分类 | PDFium、Skia、窗口、排版 |
| `scoop.pdf.reader` | `scoop.pdf`、`scoop.text`、`scoop.charset`、`scoop.text.backend`、私有 PDFium C 桥 | 文档所有权、页信息、渲染、文字投影、查询、复制 | writer、UI、Skia 画布 |
| `scoop.pdf.writer` | `scoop.pdf`、`scoop.graphics`、`scoop.graphics.text` | 新文档、页回调、内容绘制、SkPDF 输出 | reader、PDFium、UI |
| `scoop.pdf.layout` | writer、`scoop.graphics`、`scoop.text`、`scoop.text.layout` 与其 Skia 适配器 | 已确认分页和片段、语义计划、精确字体和对象绘制 | reader、UI |
| `scoop.pdf.ui` | `scoop.pdf`、reader、`scoop.text`、`scoop.graphics`、`scoop.graphics.text`、`scoop.ui`、实际使用的窗口与并发 API | 视图、调度、图像、选择和语义适配 | writer、原生 PDFium 头文件 |

表中省略各 Cone 的标准库依赖。正式清单按真实 import 声明直接依赖。应用需要两个方向时显式引入两个包。禁止让公共包反向导入后端、通过全局注册寻找实现，或让 `scoop.ui` 引入 PDF 类型。

公共包只收两个方向都用得上的值。阅读端保存 PDF 专用的页坐标和四点轮廓，便于无窗口工具只安装 reader。进入 UI 时逐点转换成现有 `Point / Quad` 并使用 `Transform`。生成端沿用画布的 `Point / Rect / Size`。不复制通用路径库、矩阵类、颜色空间或另一套图像资源管理。

## 与现有 Scoop 库的交界

最初设计基线为 [scoop-ui 合并版本 20fc32d](https://github.com/scoop-lang/scoop-ui/commit/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc)、[scoop-ui-support v0.1.0](https://github.com/scoop-lang/scoop-ui-support/releases/tag/v0.1.0) 和 `scoop-text@3db7c0e` 的设计稿。现在使用[排版实现](https://github.com/scoop-lang/scoop-text/tree/main/src)与 [PDFium v0.2.0 制品](https://github.com/scoop-lang/scoop-ui-support/releases/tag/v0.2.0)。

| 可以直接使用的能力 | PDF 层补足的部分 |
| --- | --- |
| [图形几何](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics/src/geometry/values.scoop)与 [Image.fromPixels](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics/src/drawing/image.scoop) · `scoop.graphics 0.1.8` | 页框归一化、像素原点、缓存键、画布创建线程 |
| [外部画布借用](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics/src/native/canvas.scoop)与 [Drawing](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics/src/drawing/recording.scoop) | 生成器持有 SkDocument，限定页面回调，负责提交和中止 |
| [按行绘制和字形快照](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics.text/src/lines.scoop) · `scoop.graphics.text 0.1.7` | 页放置、`WithSource` 默认入口、字体可嵌入性及文件回读 |
| [选择数据源与几何帧](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/src/text/selection/model.scoop)、[控制器](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/src/text/selection/controller.scoop)、[只读语义](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/src/text/selection/semantics.scoop) · `scoop.ui 0.1.5` | 页内位置、跨页比较、后台补读、当前视口的几何和节点分片 |
| [双页输出测试](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics.text/tests-cones/output/document.cpp)与 [Linux 独立回读](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/.github/scripts/check_text_output.py) | 将已跑通的调用方式固化为公共 API，补足限额、失败原子性、真实文件验证 |

## 与 scoop-text 共享哪些基础

`../scoop-text/docs/01-architecture.md` 以 `scoop-ui@bee8dfe` 为基线，当时 Skia 关闭了 PDF。现在普通 writer 可单独借用 SkPDF 画布。[可选适配器](../src/scoop.pdf.layout/README.md)接收 `scoop.text.layout` 的最终片段与分页，校验源修订、字体域和跨页逻辑顺序。下面的文件均相对于 `../scoop-text/docs/`。

| 排版设计依据 | 可共用的规则或现有实现 | PDF 保留的区别 |
| --- | --- | --- |
| `02-model.md` 的 `SourceStamp / ByteRange / Position` | UTF-8 半开区间、前后亲和性、带身份的不可变快照 | 生成时跟踪段落修订。回读时位置属于一次打开的文档和特定页。页内偏移不能直接拿来定位原段落。 |
| `03-api.md` 的命中、插入点与选区 | 交互端共用 `TextSelectionTarget<P>`、`TextSelectionFrame<P>` 和现有字素分段 | 排版端知道簇和实际断行，阅读端可能只有数个字符共用的包围框。保留几何精度和缺失信息。 |
| `04-composition.md` 的可用区间与续排 | 文档层提供页框、栏宽、对象和换页决策 | 生成端仅在分页提交后接收最终放置。阅读端缩放永远不触发段落续排。 |
| `05-runtime.md` 的字体和快照 | 精确字体身份、只读结果、所属线程释放和取消后拒收 | writer 要能恢复字形使用的确切字面。reader 使用 PDF 已有字形位置，无需具备源字体包。 |
| `06-validation.md` 的绕图案例 | 共用源字节范围、行内对象和回退预期 | 另外检查写入的页、可提取文字、对象替代文字和像素。详见[生成端](05-writer.md#layout)。 |

两个方向已共用 `scoop.text.TextIndex` 的标量、UTF-8 和 UTF-16 边界转换，以及底层 `scoop.charset` 的分段。交互端复用 `scoop.ui` 的泛型选择协议。表只处理同一字符串的边界，原生字符来源和段落源映射分别保留。

## 原生边界

**读取。** 使用 PDFium 公开 C API。[锁定的动态库](../scripts/pdfium.lock.json)启用 AGG，关闭 PDFium 自带的 Skia、V8 和 XFA，逐版对照 [PDFium 构建选项](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/pdfium.gni)与[构建说明](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/README.md)。选择依据是已有页面渲染、字符几何和位置查询，同时可避免把第二套 Skia 带进同一个进程。联合调用已在本机验证，其他目标需分别确认。PDFium 的对象编辑接口不进入首版。

**写入。** 用现有固定版本的 [SkPDF](https://github.com/google/skia/blob/f326a1e25fc736704063922b9ce76b527b1c5efe/include/docs/SkPDFDocument.h) 和 [SkDocument](https://github.com/google/skia/blob/f326a1e25fc736704063922b9ce76b527b1c5efe/include/core/SkDocument.h)。writer 直接依赖 `scoop.graphics` 所提供的静态库。构建桥代码时只取对应版本和目标的配套头文件，参考 [UI 现有的头文件复用流程](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/.github/scripts/graphics_headers.py)。消费工程的 sysroot 不保证自行提供 Skia 头文件。不得包装第二份 `libscoop_skia.a`，更不能把 PDFium 内部的 SkCanvas 指针交给 UI。

**交付。** [scoop-ui-support](https://github.com/scoop-lang/scoop-ui-support/blob/v0.2.0/README.md) 独立发布 Skia 和 PDFium。v0.2.0 为 PDFium 提供 9 份独立归档 `pdfium-<target>.tar.xz`，单独固定源版本、构建参数、依赖、许可、ABI 和 SHA-256。reader 私有桥只公开不透明句柄、固定宽度标量、显式长度的缓冲区及释放函数。禁止导出 C++ 容器和后端对象布局。

同时链接 reader、writer、UI 时检查 FreeType、ICU、zlib、JPEG 等同名符号来源。只关闭 PDFium 的 Skia 还不够。先验证原生依赖隔离、符号可见性和实际加载结果，当前采用显式路径动态加载和私有符号表。冲突未解的平台先不发布组合承诺。

## 暂不抽象的能力

目前没有第二个阅读后端。reader 在[文档与原生桥](../src/scoop.pdf.reader/src/document.scoop)内部处理打开、权限与描述字段、页信息、光栅化和字符采集。文字投影测试可注入确定性字符表，光栅路径使用真实页面。扩展后端时再引入可替换的像素生产者。引入第二个后端时再核对页框、权限、线程序列和文本顺序能否互换。将 UI 选择位置、排版字形源映射和 PDF 字符表统一成一个通用 `TextLayout` 会混淆三种不同的来源，三者只共享边界规则和投影方法。

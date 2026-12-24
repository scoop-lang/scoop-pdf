# scoop.pdf.reader

读取 PDF，支持整页与局部渲染、文字命中、跨页复制、书签、链接和可保存的编辑。与 scoop.ui 的 11 个目标一致。纯阅读无需 Skia 或窗口。

## 静态后端

发布包携带目标的静态 PDFium、匹配头文件和第三方许可。应用不需要部署动态库或设置加载路径。源码构建方式见[仓库说明](https://github.com/scoop-lang/scoop-pdf)。全部文档共用原生调用锁。各文档由创建它的线程使用和关闭。

- 通过 `doc.bookmarks()` 取得前序目录，`doc.links(index)` 返回原始页坐标下的链接，`doc.linkAt(index, point)` 接收页面显示坐标。外部 URI 只返回数据，应用应征得用户同意并限制可用协议。
- `openPdfRange` 适合只取当前页的宿主，HTTP 客户端由 `scoop.pdf.remote` 提供。全局元数据与大纲查询会补全未下载的块。
- 用 `editPdf` 或 `newPdfEditor` 打开独立编辑会话，具体操作与表单边界见[编辑说明](https://github.com/scoop-lang/scoop-pdf/blob/main/docs/edit.md)。`doc.hasSignatures()` 检查已解锁文档中的签名域，字段树不完整时报告错误。签名和验签由 `scoop.pdf.signature` 提供。

## 基本使用

```scoop
import scoop.pdf.*
import scoop.pdf.reader.*

openPdf(bytes).use { doc ->
    if (doc.pageCount > 0L) {
        val page = doc.pageInfo(0L)
        val raster = doc.render(0L, PdfRenderRequest(2.0))
        println(f"width=${page.size.width} pixels=${raster.width}")
        if (doc.permissions.extractText) {
            val text = doc.textPage(0L)
            println(text.text)
        }
    }
}
```

`PdfDocument` 持有输入副本或只读文件句柄，在创建线程使用并关闭。PDFium 调用跨文档串行化。`PdfRaster`、`PdfPageInfo` 和 `PdfTextPage` 脱离文档仍然有效。出错时使用 `PdfException.kind` 区分口令、文档损坏、权限、限额、原生后端等情况。

- 页号从 0 开始，PDF 用户坐标通过 `page.pagePoint(x,y)` 转为含固有旋转和裁剪的左上原点坐标。`page.userPoint(p)` 执行逆变换。额外旋转使用 `PdfRenderRequest.turn`，`region` 为旋转后整页像素坐标中的半开矩形。
- `textPage.position(offset)` 接受页内 UTF-8 扩展字素边界。`hitTest`、`rangeAt`、`quads`、`caret` 和 `slice` 只读快照。默认按 PDFium 的原生记录顺序保留文字，将 CRLF 和 CR 归一为 LF。无法可靠映射的项标记为 `Partial`。扫描页没有文字层时返回 `Empty`。
- `doc.copy(PdfRange(a,b))` 每经过一个页边界插入一个 LF。`doc.readRange(...)` 额外返回 `hasContent`，允许 UI 在全选空页时保留剪贴板。必须传入同一个文档中正序排列的端点。
- 通过 `PdfOpenOptions.permissions` 可进一步限制 `extractText / copy / accessibility / print`。禁止提取会同时禁用复制。若仅禁止复制，`textPage` 仍会把原文交给调用者，宿主要按需要禁用提取。仅无障碍读取的专用通道尚未开放。
- 文字几何来自原生包围框、字符矩阵和局部基线。相同边界的连字仍有多个逻辑停靠点，缺少内部几何时点击只落在两端。复杂旋转、竖排、双向和多栏内容的顺序或形状可能近似，阅读端不会通过重新排版修复文件中的文字层。PDFium 对缺失与空的 Info 字段使用相同结果，均读作 None。
- 读入限额防止无界创建输入副本、像素和正文快照。它们无法限制 PDFium 内部全部分配，处理不受信任的输入时建议在单独进程内处理。

## 打印绘制

`doc.permissions.print` 为基本许可。需要向队列发送原始 PDF 或绘制到设备时，请先检查 `doc.highQualityPrint`。它同时考虑当前打开身份、安全处理器修订和宿主权限。只允许低质量输出的文件仍可预览，打印绘制返回 `PdfError.PermissionDenied`。

```scoop
val request = PdfRenderRequest(600.0 / 72.0, annotations = true, print = true)
val bounds = doc.pageInfo(0L).pixelBounds(request)
val first = PdfPixelRect(0, 0, bounds.width, if (bounds.height > 256) 256 else bounds.height)
val strip = doc.renderTile(0L, request.{region: Some(first)})
```

`print = true` 使用 PDFium 的打印可见性。启用批注时，仅输出适合打印的批注和表单控件。按 `strip.source` 输出核心区域，下一条从 `strip.core.y + strip.core.height` 开始。区域宽度、外扩和行距仍受读入限额约束。

Windows 的 `@Unsafe doc.tryPrintPageToHdc(index, hdc, destination)` 同步借用有效的打印机 HDC。调用者须独占该句柄并已调用 StartPage。透明页、表单或整页缓冲超限时，函数可在落笔前返回 false，允许使用上述条带路径。返回 true 后不要重复绘制，发生异常时应中止作业。reader 不打开打印机、创建任务或释放 HDC。

## 阅读顺序和可见性

在打开文稿时设置 `PdfOpenOptions(readingOrder = PdfReadingOrder.ColumnsLeftToRight, textVisibility = PdfTextVisibility.PaintedOnly)`。多栏支持从左或从右读起，竖排可用 `VerticalRightToLeft` 或 `VerticalLeftToRight`。几何证据不足的页面回退到原生顺序。筛选只剔除明确不绘制的文字，无法判断遮挡或同色背景。选择、复制和检索使用同一个投影，原生编号保留在来源映射中。不同打开会话之间不能复用文字位置。详见[阅读顺序](https://github.com/scoop-lang/scoop-pdf/blob/main/docs/reading-order.md)。

## 文件、区域与取消

原生目标的 `openPdfFile(path, options)` 按需随机读取 `scoop.platform.fs.Path`，文件须在关闭前保持不变。`openPdf(bytes, options)` 复制输入。两个入口都先检查 `PdfReadLimits`，后续从同一文档读取页描述时复用缓存。

`page.size.rasterBounds(scale, turn)` 可在分配瓦片前探测整页尺寸。每边最多 2²⁴ 个像素，超过时返回 None，调用方可降低像素比例。`page.pixelBounds(request)` 与实际绘制在同一条件下报 `LimitExceeded`。

`page.placement(scale, turn, origin)` 的 `map` 和 `inverse` 在页与视口之间转换。`doc.renderTile(index, request, outset = 2)` 的 `request.region` 对应整页旋转后的核心区域。返回的 `tile.raster.region` 含裁到页边界的外扩，按 `tile.raster.rowBytes` 取行，把 `tile.source` 回贴到 `tile.core`。指定 `request.rowBytes` 时应覆盖外扩后的像素宽度，每行按四字节对齐，行尾填充不参与绘制。内存上限按整个缓冲区计算。

每次操作可独立传入 `cancellation = Some(token)`。打开、绘制、复制和检索使用对应选项，`doc.textPage(index, Some(token))` 接受直接参数。跨线程调用 `token.cancel()` 后新操作或下一个检查点抛 `PdfCancelledException`。标志一次有效。`PdfCancellation(Some(parent))` 把本次取消关联到一组操作，父标志会停止所有子操作，单独取消某个子操作不会影响其余操作。取消不会关闭文档，也无法抢占已进入的 PDFium 调用。

## 来源、移动和检索

`pdfRangeBetween(a,b)` 校验文档身份并把两端按来源排序。`text.sourceRecords(range)` 可以找回合并后的 CRLF 和代理对的所有原生记录。`text.rangeForCharacter(nativeIndex)` 给出该记录所在的完整字素。`text.diagnostics` 是映射有误的记录及其原始字节区间。`lines` 按硬换行以及可靠分隔的平行基线分段，`hardBreak` 表示文本中实际存在换行，`direction` 记录行首可辨方向。

`text.lineIndex(p)` 根据偏移和亲和性定位行号，允许逻辑位置没有几何插入边。`text.move(p, movement, preferredX)` 支持字素、词段、行首尾、页首尾和页内方向移动。物理左右查找同行最近的对应插入边，上下查找相邻行并保留页坐标中的横向位置。缺少对应位置时返回 None。复杂竖排和斜行可改用逻辑移动。共享连字内部支持逻辑停靠。当双向文字或软换行的两侧边不重合时，`text.carets(p)` 按亲和性返回主边、次边。

`text.search(query, options)` 在快照内查找，`doc.search(query, options)` 按页号顺序独立查找各页，每次至多保留一页的文字快照。默认精确区分大小写，`match.start` 与 `match.end` 是页内原始 UTF-8 标量边界。`match.range` 向外扩到完整字素，`match.quads` 可直接绘制高亮。可选项如下。

- `ignoreCase` 使用 Unicode 全量大小写折叠。`wholeWord` 要求首尾均在原页的词段边界。
- `canonicalEquivalence` 对每个字素做 NFC。`compatibility` 额外展开兼容字符，如 `ﬃ`。同一个来源扩展出的多个标量都映射到整个来源字素。Unicode 18 兼容表与[生成器](tools/compatibility.py)、[许可](src/data/LICENSE)随源码提供。
- `ignoreLineBreaks` 忽略 LF。`joinHyphenatedWords` 在检索流中去掉连字符及相邻的 LF，支持 ASCII 短横、U+2010、U+00AD。复制保留两者。这个选项按字符处理，可能会连接原先语义独立的词。
- `allowOverlap` 允许交叠的命中。`maxMatches` 默认 10,000，达到即停止。`maxQuads` 默认 1,000,000，超过报限额错误。查询串至多 65,536 字节，转换后至多 65,536 个标量，单个需规范化的来源字素至多 65,536 字节。空查询会被拒绝。

`PdfPageInfo.diagnostics` 区分未提供、无效、部分裁剪及不相交的页框。`PdfPosition.sameBoundary` 和 `PdfRange.isCollapsed` 按逻辑端点判断，选区相等忽略亲和性。直接比较两个插入位置会保留亲和性。文件路径读取超过限制时 `backendCode` 为 -5，发生越界或短读时为 -6。短读后该文档不再交付结果，请关闭并重新打开稳定的输入。

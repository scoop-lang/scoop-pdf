# 03 · 阅读与渲染

[← 页面与坐标](02-pages.md) · [总览](../README.md) · [文字与选择 →](04-text.md)

## 运行方式

[准备脚本](../scripts/prepare_pdfium.py)校验版本锁、目标 ABI、静态链接方式、功能和许可。reader 的目标包携带静态归档，应用可直接使用。远程文档通过 PDFium 可用性接口读取稀疏缓存。

首次使用时初始化全进程唯一的后端。一个文档独占一份内存副本、一个只读文件句柄或一个区间缓存。每次页查询、文字提取、渲染结束就关闭短期子句柄。字符采集按 256 条一批填入两块交替使用的缓存，Scoop 在原生锁外构造快照。重复关闭在原线程有效，跨线程执行原生操作或关闭会抛出异常。关闭最后一个文档不会卸载后端，进程退出时再做全局清理。

## 入口

`scoop.pdf.reader` 提供同步、可在无窗口进程运行的 API。下方 Scoop 片段与 [当前接口](../src/scoop.pdf.reader/README.md)对应，`bytes` 来自调用方。页号从 0 开始，每次调用都检查范围。文档关闭后，已复制的 `PdfRaster` 和 `PdfTextPage` 仍可读取。

```scoop
import scoop.pdf.*
import scoop.pdf.reader.*

openPdf(bytes).use { doc ->
    if (doc.pageCount > 0L) {
        val info = doc.pageInfo(0L)
        val bitmap = doc.render(0L, PdfRenderRequest(2.0))
        println(f"page=${info.size.width}, pixels=${bitmap.width}")
        if (doc.permissions.extractText) {
            val page = doc.textPage(0L)
            println(page.text)
        }
    }
}
```

| 公开入口 | 合同 |
| --- | --- |
| `openPdf(bytes: Array<Byte>, options: PdfOpenOptions = PdfOpenOptions()): PdfDocument` | 取得独立的只读输入所有权，检查长度、打开结果和页数上限。失败不留下文档或临时输入。 |
| `openPdfFile(path: Path, options: PdfOpenOptions = PdfOpenOptions()): PdfDocument` | 使用 `scoop.platform.fs.Path` 按需读取可定位的文件。调用者需保证文件在关闭前保持不变。 |
| `PdfDocument.id: PdfDocumentId`、`pageCount: Long`、`permissions: PdfPermissions`、`limits: PdfReadLimits` | 打开后固定的值。空文档可有零页。身份只在本次打开有效。 |
| `metadata(): PdfMetadata` | 按需读取描述字段。PDFium 对缺失与空字段的返回值相同，两者均读作 None。 |
| `pageInfo(index: Long): PdfPageInfo` | 按页求有效尺寸和旋转。文档缓存成功的页描述，关闭时清空。损坏页可以单独失败。 |
| `render(index: Long, request: PdfRenderRequest): PdfRaster` | 返回整页或指定像素区域的独立快照，调用方可在无窗口环境直接消费像素。 |
| `renderTile(index: Long, request: PdfRenderRequest, outset: Int = 2): PdfTile` | 在整页像素网格内扩展核心区并裁边。`outset` 为非负像素数。 |
| `textPage(index: Long, cancellation: PdfCancellation? = None): PdfTextPage` | 按[文字规则](04-text.md)生成完整页投影，显式区分无字、部分映射和解析失败。 |
| `copy(range: PdfRange, options: PdfCopyOptions = PdfCopyOptions()): String` | 读取逻辑页序列，必要时重取已淘汰的中间页。返回完整结果或抛错。 |
| `readRange(range: PdfRange, options: PdfCopyOptions = PdfCopyOptions()): PdfCopiedText` | 返回文字和实际选中正文的标志。 |
| `search(query: String, options: PdfSearchOptions = PdfSearchOptions()): Array<PdfMatch>` | 按页序逐页扫描，复用编译过的查询，返回[命中来源和显示范围](04-text.md#search)。 |
| `close()`、`isClosed` | 实现 `Closeable`。在创建线程幂等关闭。关闭后任何需要后端的调用立即失败。 |

不公开长期持有的原生 page 或 text page。打开文档时无需遍历全部页面。页操作在内部持有短期页引用，文档只缓存成功的页描述。文字快照与图像由宿主按预算保留。若未来暴露批量访问，也不得让原生指针逃出同步调用。

`readRange(range, options)` 与 `copy` 共用读取逻辑，另行返回 `PdfCopiedText(text, hasContent)`。实际选中的页内文字非空时 `hasContent` 为真，自动插入的页间分隔符不计入。

## 输入、权限与限额

`PdfOpenOptions` 包含 `password: String? = None`、`limits: PdfReadLimits = PdfReadLimits()`、`permissions: PdfPermissions? = None`、`cancellation: PdfCancellation? = None`、`readingOrder` 与 `textVisibility`。后两项见[阅读顺序](reading-order.md)。密码只用于正常打开，按锁定版 API 约定转换，拒绝嵌入 NUL。不得保存到日志、缓存键、错误消息或最近文档记录中。后端不能区分原因时统一报告 `PasswordRequiredOrInvalid`，用户提供另一个密码后重新打开。

- `openPdf` 复制整份输入。`openPdfFile` 使用 `FPDF_LoadCustomDocument` 和文档持有的文件句柄。文件长度同时受 `maxInputBytes` 和后端 `unsigned long` 偏移宽度限制。每次读取先检查剩余长度，越界或短读会锁存输入错误，后续操作也拒绝交付结果。关闭文档后才释放输入。
- `openPdfRange` 按块缓存，PDFium 的同步回调只检查可用性或读取已交付的片段。超时、响应长度、强 ETag 与版本一致性由[远程包](../src/scoop.pdf.remote/README.md)处理。
- `PdfPermissions` 分开描述 `extractText`、`copy`、`accessibility` 和 `print`。实现调用 `FPDF_GetDocPermissions` 获取当前打开身份的权限，再与宿主策略取交集。复制要求同时允许提取。仅无障碍文字读取通道尚未开放。打印用途另检查下述输出质量许可。区分 [FPDF_GetDocPermissions 与 FPDF_GetDocUserPermissions](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdfview.h) 的语义。权限不明时不启用对应操作，不从位图或其他后端补读。
- `textPage` 返回原文，只在允许提取时开放。`copy` 要求同时允许 `extractText` 和 `copy`。`textPage` 已交付可读取的字符串，宿主若要求禁止复制时连应用代码也拿不到正文，须同时禁止提取。首版 UI 在不允许提取时只显示页面，不通过搜索、调试或语义节点泄露正文。仅允许辅助访问的专用通道需要单独设计、测试后启用。已交给调用方的明文字节不能通过关闭对象收回。
- `PdfReadLimits` 包括 `maxInputBytes / maxPages / maxBitmapBytes / maxPixels / maxCharsPerPage / maxTextBytesPerPage / maxCopyBytes`。默认依次取 128 MiB、10 万页、64 MiB、1600 万像素、100 万个原生字符记录、16 MiB、8 MiB。所有限额必须为正，回归用例采用较低配置复现超限。平台可更保守，报告实际生效值。宿主缓存预算单独计算。

例如 4 字节像素、每行有填充时，先验证 `width ≤ min(Int.MAX_VALUE, maxBitmapBytes) / 4` 和 `stride ≥ width × 4`，再检查 `height ≤ maxBitmapBytes / stride`。像素数、行距、矩阵平移和偏移在窄化至 C `int` 前分别检查。请求很小的瓦片时不按整页面积分配内存。

## 渲染合同

| 类型 | 字段与校验 |
| --- | --- |
| `PdfRenderRequest` | `pixelsPerUnit: Double` 有限且正，`turn: PdfTurn = R0` 为额外旋转，`region: PdfPixelRect? = None`，`annotations: Boolean = false`，`rowBytes: Long? = None`，`cancellation: PdfCancellation? = None`，`print: Boolean = false`。自定义行距必须按 4 字节对齐并容纳外扩后整行，默认紧密排列。 |
| `PdfPixelRect` | `x, y, width, height: Int`。D 坐标，不允许负原点，宽高严格为正。显式区域须完全位于整页像素框，边缘瓦片由调度器先求交。 |
| `PdfTile` | `core` 为全局核心区，`source` 为同样大小的缓冲区内矩形，`raster` 为外扩后的像素块。`render` 等同于 `renderTile` 设 `outset = 0` 再取 `raster`。 |
| `PdfRaster` | `documentId: PdfDocumentId`、`pageIndex: Long`、`region: PdfPixelRect`、`width: Int`、`height: Int`、`rowBytes: Long`。宽高须和实际区域一致。`pixels: Array<Byte>` 独立拥有。原点为 region 左上角，完整字节数为 `rowBytes × height`。 |

首版固定白色背景、不透明、按自上向下的 BGRA8 行返回。使用明确的 `FPDFBitmap_BGRA` 布局，先填白色，再按[页矩阵](02-pages.md#mapping)绘制，最终验证或统一 alpha 为 255，填充字节清零。UI 端用 `PixelFormat.Bgra8`、`PixelAlpha.Opaque` 和实际行距。透明输出、色彩管理和印刷校样另列能力，不能把带未使用通道的 BGRx 当作直通 alpha。`annotations=true` 只请求后端支持的静态外观，不包含表单编辑和弹窗交互。

单次原生绘制不具备完整的错误返回值。`FPDF_RenderPageBitmapWithMatrix` 返回 void。成功只表示输入、分配和调用通过可观察的检查。不能因为一片白色就判为失败，也不能对未支持的外观声称完全还原。需要可取消的分段绘制时单独评估 [progressive API](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdf_progressive.h) 的变换、裁剪与释放限制。

## 打印输出

`PdfDocument.highQualityPrint` 在打开时根据当前身份和宿主策略计算。宿主禁止打印或第 3 位未授权时为 false。无加密文档与安全处理器修订 2 的打印质量沿用打印许可。修订 3 及以上还需允许第 12 位，其余无法确认的修订保守拒绝。参见 [PDFium 接口](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdfview.h) 和 [Chromium 权限判断](https://chromium.googlesource.com/chromium/src/+/main/pdf/pdfium/pdfium_permissions.cc)。

`render` 和 `renderTile` 在 `print = true` 时要求上述许可，拒绝时抛出 `PdfError.PermissionDenied`。仅允许低质量打印时继续支持屏幕预览。打印使用 PDFium 的 `FPDF_PRINTING`，`annotations = true` 时按打印标志绘制可打印批注和 AcroForm 控件，屏幕专用控件不进入输出。打印和预览的缓存必须分开。调用者应根据输入限额按条带送页。

Windows 目标另外提供 `@Unsafe PdfDocument.tryPrintPageToHdc(index, hdc, destination, annotations, cancellation)`，调用者在已打开的打印页内独占有效 HDC。目标矩形使用打印设备坐标，允许裁剪时原点可为负值。函数不接管 HDC 或打印作业。返回 false 表示尚未绘制，调用方可改用打印条带。成功绘制返回 true。原生绘制中报错或被取消后需中止当前作业，不能再次覆盖同一页。

## 取消、所有权与线程

打开、渲染、提取、复制、检索可分别传入 `PdfCancellation`，跨线程调用 `cancel()` 后，下一个检查点抛 `PdfCancelledException`。打开时的标志只控制打开过程。要同时取消一组操作，可为各操作创建 `PdfCancellation(Some(parent))`，取消父标志影响所有子操作，取消某个子操作只影响它及其后代。取消不会关闭文档。

[PDFium 的公开头文件](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdfview.h)要求避免并发调用。两个不同文件仍共享这个限制。[原生桥](../src/scoop.pdf.reader/native/reader.cpp)与[运行时](../src/scoop.pdf.reader/native/backend.h)按以下规则处理。

1. 每个 `PdfDocument` 绑定打开线程，涉及后端和关闭状态的操作在该线程执行。每个桌面视图独占一个串行读取线程。直接调用和多个实例仍由同一进程内的原生协调器串行化所有 PDFium 入口，含初始化、查询、释放和终止。每份实际库只初始化一次，最后一个任务和文档退出后才可终止。
2. `FPDF_LoadMemDocument64` 引用的字节须活到 `FPDF_CloseDocument` 之后。原生桥持有不会移动的副本。Scoop 数组只在复制回调内借用，不能跨回调保留指针。初始化失败、页失败、取消和正常关闭都走同一释放合同。
3. 渲染先结束调用，销毁 bitmap，再交付不依赖原生缓冲区的像素。文字路径先复制完字符记录，再关闭 `FPDF_TEXTPAGE`，最后关闭 `FPDF_PAGE`。文档关闭前释放所有子句柄，之后释放输入和运行时引用。
4. 仅在原生调用期间持有协调锁。不得持锁进入用户回调、等待 UI 或执行网络 I/O。后台线程通过宿主安全发布机制交付值快照。C++ 异常、Scoop 异常都在各自一侧处理。
5. 单次原生调用可能长期占用线程，取消只能保证停止后续工作并丢弃迟到结果。输入限额也不等价于对原生库内部内存的硬限制。需硬超时或隔离不可信文件的桌面宿主应将同步阅读端放在独立进程中，进程终止后再释放关联资源。

## 错误边界

`PdfException.backendCode` 的负值由 reader 桥定义。-1 表示库无法加载，-2 表示无法分配输入，-3 表示配置了相对路径，-4 表示缺少必需符号，-5 表示文件长度超限，-6 表示文件读取回调发生越界、定位失败或短读。`openPdfFile` 打开或测量文件失败时返回 2，空文件返回 3。PDFium 本身的打开错误在原生调用失败后立即读取。载入失败时可更正配置重试，成功后不允许在同一进程热替换。

非法页号、区域、非有限比例和非边界文字位置抛 `IllegalArgumentException`。文档错线程使用或关闭后继续读取会抛 `IllegalStateException`。有效但没有几何的查询返回 None 或空数组。

`PdfException` 包含 `kind, operation, pageIndex?, backendCode?, cause?`。原生失败没有托管异常时，`cause` 为 None。绘制回调及外部流抛出的异常原样向上传播。读取错误分为 `InvalidDocument / PasswordRequiredOrInvalid / Unsupported / PermissionDenied / PageFailure / TextFailure / LimitExceeded / InputFailure / BackendFailure`，生成另有 `OutputFailure`。后端错误码只在文档明确允许时立即读取，不能把更早调用留下的状态当作本次错误。交互层的取消不显示成“文件损坏”。

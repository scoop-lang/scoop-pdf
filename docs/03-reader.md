# 03 · 阅读与渲染

[← 页面与坐标](02-pages.md) · [总览](../README.md) · [文字与选择 →](04-text.md)

## 0.1.0 运行方式

[下载脚本](../scripts/prepare_pdfium.py)按[锁定摘要](../scripts/pdfium.lock.json)从 `scoop-ui-support v0.2.0` 获取独立的 PDFium 162.0.8230.0。使用支持的 64 位桌面目标，库位于可执行文件旁，或在首次打开前以 `SCOOP_PDFIUM_LIBRARY` 指定绝对路径。Windows 使用盘符绝对路径，Linux 同目录查找依赖 `/proc/self/exe`，macOS 读取可执行文件路径。动态加载失败不会自动搜索当前工作目录。

首次加载时完整解析用到的符号，再初始化全进程唯一的后端。一个文档独占一份不会移动的输入。每次页查询、文字提取、渲染结束就关闭短期子句柄。复制文字记录后再离开原生锁，用 Scoop 构造快照。重复关闭在原线程有效，跨线程访问、关闭均抛出异常。关闭最后一个文档不会卸载后端，进程退出时再做全局清理。

## 入口

`scoop.pdf.reader` 提供同步、可在无窗口进程运行的 API。下方 Scoop 片段与 [0.1.0 接口](../src/scoop.pdf.reader/README.md)对应，`bytes` 来自调用方。页号从 0 开始，每次调用都检查范围。文档关闭后，已复制的 `PdfRaster` 和 `PdfTextPage` 仍可读取。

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

| 拟议入口 | 合同 |
| --- | --- |
| `openPdf(bytes: Array<Byte>, options: PdfOpenOptions = PdfOpenOptions()): PdfDocument` | 取得独立的只读输入所有权，检查长度、打开结果和页数上限。失败不留下文档或临时输入。 |
| `PdfDocument.id: PdfDocumentId`、`pageCount: Long`、`permissions: PdfPermissions` | 打开后固定的值。空文档可有零页。身份只在本次打开有效。 |
| `metadata(): PdfMetadata` | 按需读取描述字段。PDFium 对缺失与空字段的返回值相同，两者均读作 None。 |
| `pageInfo(index: Long): PdfPageInfo` | 按页求有效尺寸和旋转。宿主可缓存成功的结果。损坏页可以单独失败。 |
| `render(index: Long, request: PdfRenderRequest): PdfRaster` | 返回整页或指定像素区域的独立快照，调用方可在无窗口环境直接消费像素。 |
| `textPage(index: Long): PdfTextPage` | 按[文字规则](04-text.md)生成完整页投影，显式区分无字、部分映射和解析失败。 |
| `copy(range: PdfRange, options: PdfCopyOptions = PdfCopyOptions()): String` | 读取逻辑页序列，必要时重取已淘汰的中间页。返回完整结果或抛错。 |
| `close()`、`isClosed` | 实现 `Closeable`。在创建线程幂等关闭。关闭后任何需要后端的调用立即失败。 |

不公开长期持有的原生 page 或 text page。打开文档时无需遍历全部页面。任一页操作在内部持有短期页引用，缓存只延长宿主可回收的生命期。若未来暴露批量访问，也不得让原生指针逃出同步调用。

0.1.0 的 `readRange(range, options)` 与 `copy` 共用读取逻辑，另行返回 `PdfCopiedText(text, hasContent)`。实际选中的页内文字非空时 `hasContent` 为真，自动插入的页间分隔符不计入。

## 输入、权限与限额

`PdfOpenOptions` 首版包含 `password: String? = None`、`limits: PdfReadLimits` 以及 `permissions: PdfPermissions? = None`。密码只用于正常打开，按锁定版 API 约定转换，拒绝嵌入 NUL。不得保存到日志、缓存键、错误消息或最近文档记录中。后端不能区分原因时统一报告 `PasswordRequiredOrInvalid`，用户提供另一个密码后重新打开。

- 首版只接收完整字节。将来扩展随机读取时按 `length + readAt(offset, size)` 设计，优先原生文件句柄。由调用入口明确关闭责任，拒绝短读和越界。网络请求不能从 PDFium 同步回调中发起。
- `PdfPermissions` 分开描述 `extractText`、`copy`、`accessibility` 和 `print`。首版使用当前打开身份的文件权限，并与宿主策略取交集。复制要求同时允许提取。没有独立打印入口或仅无障碍文字读取通道。区分 [FPDF_GetDocPermissions 与 FPDF_GetDocUserPermissions](https://pdfium.googlesource.com/pdfium/+/refs/heads/main/public/fpdfview.h) 的语义。权限不明时不启用对应操作，不从位图或其他后端补读。
- `textPage` 返回原文，只在允许提取时开放。`copy` 要求同时允许 `extractText` 和 `copy`。`textPage` 已交付可读取的字符串，宿主若要求禁止复制时连应用代码也拿不到正文，须同时禁止提取。首版 UI 在不允许提取时只显示页面，不通过搜索、调试或语义节点泄露正文。仅允许辅助访问的专用通道需要单独设计、测试后启用。已交给调用方的明文字节不能通过关闭对象收回。
- `PdfReadLimits` 包括 `maxInputBytes / maxPages / maxBitmapBytes / maxPixels / maxCharsPerPage / maxTextBytesPerPage / maxCopyBytes`。首版桌面测试配置依次取 128 MiB、10 万页、64 MiB、1600 万像素、100 万个原生字符记录、16 MiB、8 MiB。均为待测上限，覆盖测试要调小到可重复触发。平台可更保守，报告实际生效值。宿主缓存预算单独计算。

例如 4 字节像素、每行有填充时，先验证 `width ≤ min(Int.MAX_VALUE, maxBitmapBytes) / 4` 和 `stride ≥ width × 4`，再检查 `height ≤ maxBitmapBytes / stride`。像素数、行距、矩阵平移和偏移在窄化至 C `int` 前分别检查。请求很小的瓦片时不按整页面积分配内存。

## 渲染合同

| 类型 | 字段与校验 |
| --- | --- |
| `PdfRenderRequest` | `pixelsPerUnit: Double` 有限且正，`turn: PdfTurn = R0` 为额外旋转，`region: PdfPixelRect? = None`，`annotations: Boolean = false`。 |
| `PdfPixelRect` | `x, y, width, height: Int`。D 坐标，不允许负原点，宽高严格为正。显式区域须完全位于整页像素框，边缘瓦片由调度器先求交。 |
| `PdfRaster` | `documentId: PdfDocumentId`、`pageIndex: Long`、`region: PdfPixelRect`、`width: Int`、`height: Int`、`rowBytes: Long`。宽高须和实际区域一致。`pixels: Array<Byte>` 独立拥有。原点为 region 左上角，完整字节数为 `rowBytes × height`。 |

首版固定白色背景、不透明、按自上向下的 BGRA8 行返回。使用明确的 `FPDFBitmap_BGRA` 布局，先填白色，再按[页矩阵](02-pages.md#mapping)绘制，最终验证或统一 alpha 为 255，填充字节清零。UI 端用 `PixelFormat.Bgra8`、`PixelAlpha.Opaque` 和实际行距。透明输出、色彩管理和印刷校样另列能力，不能把带未使用通道的 BGRx 当作直通 alpha。`annotations=true` 只请求后端支持的静态外观，不包含表单编辑和弹窗交互。

单次原生绘制不具备完整的错误返回值。`FPDF_RenderPageBitmapWithMatrix` 返回 void。成功只表示输入、分配和调用通过可观察的检查。不能因为一片白色就判为失败，也不能对未支持的外观声称完全还原。需要可取消的分段绘制时单独评估 [progressive API](https://pdfium.googlesource.com/pdfium/+/refs/heads/main/public/fpdf_progressive.h) 的变换、裁剪与释放限制。

## 所有权与线程

[PDFium 的公开头文件](https://pdfium.googlesource.com/pdfium/+/refs/heads/main/public/fpdfview.h)要求避免并发调用。两个不同文件仍共享这个限制。拟按以下顺序实现。

1. 每个 `PdfDocument` 绑定打开线程，所有操作同线程且不可重入。桌面视图共用专属串行工作线程。直接调用和多个实例仍由同一进程内的原生协调器串行化所有 PDFium 入口，含初始化、查询、释放和终止。每份实际库只初始化一次，最后一个任务和文档退出后才可终止。
2. `FPDF_LoadMemDocument64` 引用的字节须活到 `FPDF_CloseDocument` 之后。原生桥持有不会移动的副本。Scoop 数组只在复制回调内借用，不能跨回调保留指针。初始化失败、页失败、取消和正常关闭都走同一释放合同。
3. 渲染先结束调用，销毁 bitmap，再交付不依赖原生缓冲区的像素。文字路径先复制完字符记录，再关闭 `FPDF_TEXTPAGE`，最后关闭 `FPDF_PAGE`。文档关闭前释放所有子句柄，之后释放输入和运行时引用。
4. 仅在原生调用期间持有协调锁。不得持锁进入用户回调、等待 UI 或执行网络 I/O。后台线程通过宿主安全发布机制交付值快照。C++ 异常、Scoop 异常都在各自一侧处理。
5. 单次原生调用可能长期占用线程，取消只能保证停止后续工作并丢弃迟到结果。输入限额也不等价于对原生库内部内存的硬限制。需硬超时或隔离不可信文件的桌面宿主应将同步阅读端放在独立进程中，进程终止后再释放关联资源。

## 错误边界

`PdfException.backendCode` 的负值由 reader 桥定义。-1 表示库无法加载，-2 表示无法分配输入，-3 表示配置了相对路径，-4 表示缺少必需符号。其余打开错误在 PDFium 失败后立即读取。载入失败时可更正配置重试，成功后不允许在同一进程热替换。

非法页号、区域、非有限比例和非边界文字位置抛 `IllegalArgumentException`。错线程、已关闭、回调越界和重入抛 `IllegalStateException`。有效但没有几何的查询返回 None 或空数组。

`PdfException` 包含 `kind, operation, pageIndex?, backendCode?, cause?`。读取错误分为 `InvalidDocument / PasswordRequiredOrInvalid / Unsupported / PermissionDenied / PageFailure / TextFailure / LimitExceeded / InputFailure / BackendFailure`，生成另有 `OutputFailure`。后端错误码只在文档明确允许时立即读取，不能把更早调用留下的状态当作本次错误。交互层的取消不显示成“文件损坏”。

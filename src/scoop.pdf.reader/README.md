# scoop.pdf.reader

读取现有 PDF、按整页或区域渲染不透明 BGRA8、生成与原生句柄独立的文字与几何快照、命中和跨页复制。首版的运行目标为 macOS、GNU/Linux 和 Windows 64 位桌面。纯阅读无需 Skia 或窗口。

## 准备 PDFium

从 [scoop-pdf 仓库](https://github.com/scoop-lang/scoop-pdf) 根目录运行。脚本和[版本锁](https://github.com/scoop-lang/scoop-pdf/blob/main/scripts/pdfium.lock.json)必须放在一起。使用 Python 3.10+ 和 curl，目标改为实际编译目标。

```sh
python3 scripts/prepare_pdfium.py --target x86_64-unknown-linux-gnu --output target/sdk
export SCOOP_PDFIUM_LIBRARY="$PWD/target/sdk/lib/libpdfium.so"
```

- 脚本从 [scoop-ui-support v0.2.0](https://github.com/scoop-lang/scoop-ui-support/releases/tag/v0.2.0) 取得对应归档，校验 SHA-256、平台、ABI、功能与许可，最后打印库的绝对路径。可传 `--archive-dir <dir> --offline` 使用已有的 `pdfium-<目标>.tar.xz`。缓存命中仍会校验摘要。
- macOS 对应 `lib/libpdfium.dylib`，Windows 对应 `bin/pdfium.dll`。开发环境可将 `SCOOP_PDFIUM_LIBRARY` 指向受信任的绝对文件路径。部署时也可以把该文件直接放在可执行文件旁，连同许可目录一起分发。不会在工作目录或系统 PATH 里尝试同名文件。
- 后端在首次打开文档时初始化。一个进程内只使用一份库。SDK 脚本也可解包 iOS framework，但移动端集成和签名不在 0.1.0 阅读端的发布范围。

首次调用失败时，`PdfException.backendCode` 为 `-1` 表示无法加载库，`-3` 表示路径不是绝对路径，`-4` 表示所需符号缺失。修正配置后可重试。加载成功后，在同一个进程内更改环境变量不会切换后端。窗口应在后台工作线程打开与关闭文件，同一进程中的 PDFium 调用由原生互斥锁串行执行。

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

`PdfDocument` 拥有输入副本，在创建线程使用并关闭。PDFium 调用跨文档串行化。`PdfRaster`、`PdfPageInfo` 和 `PdfTextPage` 脱离文档仍然有效。出错时使用 `PdfException.kind` 区分口令、文档损坏、权限、限额、后端加载等情况。

- 页号从 0 开始，PDF 用户坐标通过 `page.pagePoint(x,y)` 转为含固有旋转和裁剪的左上原点坐标。`page.userPoint(p)` 执行逆变换。额外旋转使用 `PdfRenderRequest.turn`，`region` 为旋转后整页像素坐标中的半开矩形。
- `textPage.position(offset)` 接受页内 UTF-8 扩展字素边界。`hitTest`、`rangeAt`、`quads`、`caret` 和 `slice` 只读快照。按 PDFium 的原生记录顺序保留文字，将 CRLF 和 CR 归一为 LF。无法可靠映射的项标记为 `Partial`。扫描页没有文字层时返回 `Empty`。
- `doc.copy(PdfRange(a,b))` 每经过一个页边界插入一个 LF。`doc.readRange(...)` 额外返回 `hasContent`，允许 UI 在全选空页时保留剪贴板。必须传入同一个文档中正序排列的端点。
- 通过 `PdfOpenOptions.permissions` 可进一步限制 `extractText / copy / accessibility / print`。禁止提取会同时禁用复制。若仅禁止复制，`textPage` 仍会把原文交给调用者，宿主要按需要禁用提取。首版不提供专用无障碍读取通道或打印入口。
- 文字几何来自原生包围框、字符矩阵和局部基线。相同边界的连字仍有多个逻辑停靠点，缺少内部几何时点击只落在两端。复杂旋转、竖排、双向和多栏内容的顺序或形状可能近似，阅读端不会通过重新排版修复文件中的文字层。PDFium 对缺失与空的 Info 字段使用相同结果，均读作 None。
- 读入限额防止无界创建输入副本、像素和正文快照。它们无法限制 PDFium 内部全部分配，处理不受信任的输入时建议在单独进程内处理。

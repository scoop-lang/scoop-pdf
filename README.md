# scoop-pdf

**Scoop PDF 阅读、文字选择和多页生成**

给定一份已有 PDF，可以按需绘制页面、跨页选择并复制文字。给定一组已经排好的内容，可以直接生成多页 PDF。两个方向可以单独安装，也可以在同一个程序里完成导出与预览。

## 选包

| Cone | 用途 | 原生依赖 |
| --- | --- | --- |
| [scoop.pdf](src/scoop.pdf/README.md) | 页尺寸、描述信息和错误 | 无 |
| [scoop.pdf.reader](src/scoop.pdf.reader/README.md) | 字节或文件输入、分块渲染、提取、命中、检索和跨页复制 | 独立的 PDFium 运行库 |
| [scoop.pdf.writer](src/scoop.pdf.writer/README.md) | 页画布、同宽分页、带源文字、图片、矢量、结构和链接 | `scoop.graphics` 携带的 SkPDF |
| [scoop.pdf.ui](src/scoop.pdf.ui/README.md) | 单页及连续阅读、缩放旋转、检索、跨页选择、复制和只读语义 | reader 与 Scoop UI |
| [scoop.pdf.layout](src/scoop.pdf.layout/README.md) | 从 `ParagraphFragment` 或 `Pagination` 导出多栏、续排、注音与行内对象 | writer 与 `scoop.text.layout.skia` |

本页描述当前源码。每个 Cone 的 group 为 `scoop`。本轮目标版本为公共值和 writer `0.1.1`，reader、ui 和 layout `0.1.0`。使用已发布的包时，请按实际版本查阅接口。

排版适配器另需 [scoop-text](https://github.com/scoop-lang/scoop-text) 的 `scoop.text.layout` 和 `scoop.text.layout.skia`。只生成 PDF 时无需下载 PDFium。

## 运行示例

本地源码核验使用 Scoop 0.1.9。CI 和发布的实际版本见[工具链锁](.github/scoop-version)。Ubuntu 26.04 x86_64 上带 GTK 与 Skia 的应用曾遇到 HarfBuzz 隐藏符号链接错误，需按目标单独验证。

示例是独立消费工程，默认按各自的 `Cone.toml` 解析已发布依赖。核验本地改动时，可在示例的临时副本中通过 `[overrides]` 指向本地依赖。

安装 Scoop 后从仓库根目录执行。下面是 macOS ARM64 的例子，Linux x86_64 将目标改成 `x86_64-unknown-linux-gnu`。脚本从 [scoop-ui-support v0.2.0](https://github.com/scoop-lang/scoop-ui-support/releases/tag/v0.2.0) 下载并校验固定版本的 PDFium。部署应用时携带所选平台的库和配套许可，放到可执行文件旁或设置绝对路径。

```sh
mkdir -p target
export SCOOP_PDFIUM_LIBRARY=$(python3 scripts/prepare_pdfium.py --target aarch64-apple-darwin --output target/pdfium/sdk)
scoop run examples/roundtrip --release -- "$PWD/target/pages.pdf"
scoop run examples/viewer --release -- "$PWD/target/pages.pdf"
```

[读写联合示例](examples/roundtrip/README.md)从固定字体生成两页，检查页尺寸、文字、轮廓和像素。[阅读器示例](examples/viewer/README.md)展示滚轮、拖选与键盘操作。已声明的阅读与生成目标为 7 个桌面 ABI，详见各自清单。iOS SDK 归档独立提供，当前 Cone 不声明 iOS 支持。

## 在源码上运行测试

与 [scoop-ui](https://github.com/scoop-lang/scoop-ui) 并列检出，使用 Python 3.13、curl、zstd 和官方 Scoop 工具链。图形头文件通过已发布的 `scoop.graphics` 获取。Linux 上的联合测试还需要 [CI 清单](.github/workflows/ci.yml)中的 GTK、Xvfb、D-Bus、Mesa 和 PyMuPDF。使用已发布依赖的应用无需克隆相邻仓库。

工作区脚本会为本仓库的成员临时设置覆盖路径。以下命令要求所有外部依赖的对应版本都已发布。尚未发布的排版依赖需通过并列源码单独核验。

```sh
python3 .github/scripts/workspace.py test --target aarch64-apple-darwin --ui ../scoop-ui
```

[CI](https://github.com/scoop-lang/scoop-pdf/actions/workflows/ci.yml) 在 Linux 与 Windows 编译和测试本地工作区，逐包构建候选并验证 registry 发布与重试。手动触发 [Release](https://github.com/scoop-lang/scoop-pdf/actions/workflows/release.yml) 只生成候选包。`scoop/<包名>/v<版本>` 标签指向的提交必须先通过主线 CI 才能正式发布。

## 从两个操作看分工

**在阅读器里从第 2 页拖到第 4 页。** 第 3 页已被滚出视口，缩放又让旧瓦片失效。选区仍由文档身份、页号和页内 UTF-8 位置确定。视口只画当前帧能看到的高亮。用户复制时，后台按页补读未驻留的文字，完成后由同一个 UI 选择控制器检查选区是否仍然有效。

**把排好的一段文字输出到两页。** 使用同宽栏时，writer 可以按整行预排并检查首尾行数。变宽或绕图时，宿主先通过 `scoop.text.layout` 确认放置，再由 `scoop.pdf.layout` 核对来源和绘制。生成器把页画布借给调用方，按已确定的字形位置输出路径、文字和图片。导出不需要启动阅读器，预览可以用阅读端重新打开最终字节。PDF 的复制结果由实际文件和独立阅读器验证。

## 与现有排版和 UI 的关系

- 阅读已有 PDF 时，字形已经定位，偏移与分段复用 `scoop.text.TextIndex` 和 `scoop.charset`，跨页拖选和剪贴板复用 `scoop.ui`。PDF 层负责把原生字符和页内几何对应到可复制文字。
- 生成新 PDF 时，可以把 `scoop.graphics.text` 已有的整行布局交给 writer。采用 [scoop-text](https://github.com/scoop-lang/scoop-text) 的宿主还可用 `planPdfLayout` 固定页栏位置，再用 `writeLayoutPdf` 绘制。适配器从源映射单独生成语义计划。详见[排版交界](docs/01-architecture.md)与[绕图换页示例](docs/05-writer.md#layout)。

## 设计文档

| 文档 | 回答的问题 |
| --- | --- |
| [01 · 架构与依赖](docs/01-architecture.md) | 哪些功能复用现有库，哪些属于 PDF，为什么分开交付两个后端 |
| [02 · 页面与坐标](docs/02-pages.md) | 裁剪、旋转、缩放、滚动和瓦片原点怎样只应用一次 |
| [03 · 阅读与渲染](docs/03-reader.md) | 如何打开、按需渲染、管理句柄、处理权限和失败 |
| [04 · 文字、命中与选择](docs/04-text.md) | 如何从 PDF 字符得到可复制文本、字素边界、选区轮廓与搜索结果 |
| [05 · 生成与排版接入](docs/05-writer.md) | 如何复用现有行布局，以及未来如何接入 `scoop-text` 的片段与源映射 |
| [06 · 视图与运行时](docs/06-viewer.md) | 如何与 `scoop.ui` 的输入、帧提交、剪贴板和无障碍协议协作 |
| [07 · 实测与验收](docs/07-validation.md) | 已经验证了什么，哪些文件仍有差异，如何判断实现达标 |
| [08 · 实施与发布](docs/08-roadmap.md) | 两条开发路径如何独立推进、会合和按目标发版 |

[读写审查](docs/review-io.md)、[视图审查](docs/review-viewer.md)和[排版导出审查](docs/review-layout.md)记录各条调用路径、发现的问题与修正。

## 能力边界

- 读取固定版式文档。保留页面原有位置与阅读顺序的证据，扫描页在没有文字层时仍可显示。首版不做 OCR、现有 PDF 编辑、表单交互、脚本执行或签名。
- 生成新文件。基本单位为已确定尺寸的页，默认保留可表达的矢量内容。同宽栏支持按整行分页和首尾行数回退。高级分栏、脚注与表格由文档布局确定，适配器只消费已确认的片段。
- 使用不同 PDF 阅读器时，分色连字、组合重音、多栏和双向文字的提取结果可能不同。应用需要分开验证外观、可复制文字和文档语义。

先读[双页样例的实测结果](docs/07-validation.md#observed)。同一份分色连字文件在三个阅读器里显示出不同的复制行为，这是本设计把绘制、逻辑文字和最终文件验证分开的直接原因。

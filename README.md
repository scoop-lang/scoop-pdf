# scoop-pdf

阅读、编辑和生成 PDF。先试[预览应用](docs/preview.md)，内置三页中文文稿，可直接检查导航、搜索、选择、批注、表单、页面操作和保存。

[在浏览器中预览 PDF 和 OFD](https://registry.scoop-lang.org/artifacts/pdf-viewer/index.html)，可试读《潮汐手记》或从文稿菜单打开《近岸潮位观测单》。拖入本地文件即可预览，网页接受最大 100 MiB 的文件。文稿留在浏览器内。[Web 示例与独立发布流程](examples/web-viewer/README.md)说明了构建方法、浏览器要求和限制。

## 选包

| Cone | 用途 | 原生依赖 |
| --- | --- | --- |
| [scoop.pdf](src/scoop.pdf/README.md) | 页尺寸、描述信息和错误 | 无 |
| [scoop.pdf.reader](src/scoop.pdf.reader/README.md) | 渲染、选字、导航、[编辑已有文档](docs/edit.md)、拼接、表单和批注 | 自带静态 PDFium |
| [scoop.pdf.remote](src/scoop.pdf.remote/README.md) | 版本一致的远程分段阅读或完整下载 | reader 与原生 HTTP 客户端，Web 由宿主提供传输 |
| [scoop.pdf.signature](src/scoop.pdf.signature/README.md) | 增量签署、验签与修订覆盖 | reader 与原生 OpenSSL，Web 由宿主提供 CMS |
| [scoop.pdf.writer](src/scoop.pdf.writer/README.md) | 页画布、同宽分页、带源文字、图片、矢量、结构和链接 | `scoop.graphics` 携带的 SkPDF |
| [scoop.pdf.ui](src/scoop.pdf.ui/README.md) | 单页及连续阅读、缩放旋转、检索、跨页选择、复制和只读语义 | reader 与 Scoop UI |
| [scoop.pdf.layout](src/scoop.pdf.layout/README.md) | 从 `ParagraphFragment` 或 `Pagination` 导出多栏、续排、注音与行内对象 | writer 与 `scoop.text.layout.skia` |
| [scoop.office.ofd](src/scoop.office.ofd/README.md) | 将 OFD 的可见页面转成 PDF 字节、文件或字节流 | XML、ZIP 和 PDF writer，转换时无需 PDFium |

本页描述当前源码。reader 和 writer 的版本为 0.1.3，ui 和 layout 为 0.1.2，公共值、remote、signature 和 office.ofd 为 0.1.1。生成端可单独使用，布局适配器另需 [scoop-text](https://github.com/scoop-lang/scoop-text)。

## 运行示例

采用 [Scoop 0.1.12](.github/scoop-version)。在相应版本已发布的环境中，可直接运行独立示例。检查工作区源码时，使用下面的本地方式。

```sh
scoop run examples/preview --release
scoop run examples/roundtrip --release -- "$PWD/pages.pdf"
scoop run examples/viewer --release -- "$PWD/pages.pdf"
```

从源码构建时先取得 [scoop-ui-support](https://github.com/scoop-lang/scoop-ui-support) 的静态 SDK 归档。使用本地构建时，传入归档目录并在更新整组构建后重新生成版本锁。工作区检查会核对原生头文件、编译全部库，并用临时证书与回环 HTTP 服务验证实际行为。

```sh
python3.13 .github/scripts/workspace.py test --target aarch64-apple-darwin --archive-dir ../scoop-ui-support/dist/pdfium
python3.13 scripts/run_example.py preview --archive-dir ../scoop-ui-support/dist/pdfium
```

[读写联合示例](examples/roundtrip/README.md)从固定字体生成两页，检查页尺寸、文字、轮廓和像素。[阅读器示例](examples/viewer/README.md)展示滚轮、拖选与键盘操作。库清单覆盖 scoop.ui 的 12 个目标，详见[交付与平台边界](docs/09-editing-and-delivery.md)。预览应用面向桌面。

## 在源码上运行测试

使用 Python 3.13、curl、zstd 和官方 Scoop 工具链。图形头文件通过已发布的 `scoop.graphics` 获取。Linux 上的联合测试还需要 [CI 清单](.github/workflows/ci.yml)中的 GTK、Xvfb、D-Bus、Mesa 和 PyMuPDF。使用已发布依赖的应用无需克隆相邻仓库。

工作区脚本会为本仓库的成员临时设置覆盖路径。默认从发行页下载并校验当前目标的静态 SDK，第三方依赖从 registry 读取。

```sh
python3 .github/scripts/workspace.py test --target aarch64-apple-darwin
```

### Android ARM64

要求 API 30 或更高版本。安装目标组件，将 `ANDROID_NDK_HOME` 指向 NDK 30，并让 `adb` 和 `openssl` 在 PATH 中可用。下面的第二条命令会交叉编译、链接并在指定设备上运行全部库测试。串号按 `adb devices` 的输出替换。省略 `--device` 时只在宿主机检查和链接。

```sh
scoopup target add aarch64-linux-android
python3.13 .github/scripts/workspace.py test --target aarch64-linux-android --device emulator-5554
```

测试通过 `adb reverse` 连接本机的 HTTP 分段响应服务，使用临时生成的测试证书和密钥验证签署与回读，结束后清理本次转发和临时设备目录。Android 应用读取远程文件时另见[网络与系统信任](src/scoop.pdf.remote/README.md#android-宿主)。

如果使用 Scoop 0.1.12 和支持 Android 之前的旧缓存，可能会在 `scoop.pdf 0.1.1` 上遇到 E2004。包含 [Scoop #439](https://github.com/scoop-lang/scoop/pull/439) 修复的工具链可以直接复用旧缓存。保留 0.1.12 时，可先设置 `export SCOOP_PACKAGE_CACHE_DIR="$HOME/.cache/scoop-android-packages"`，再执行上面的工作区命令。直接构建应用也可用 `scoop build --package-cache <新目录>`。

[双页读写示例](examples/roundtrip/README.md#android-arm64)可在同一进程用 SkPDF 生成图文、用 PDFium 回读，再用独立的 MuPDF 检查导出的文件。

### 持续集成与发布

[CI](https://github.com/scoop-lang/scoop-pdf/actions/workflows/ci.yml) 在 Linux x64、Linux ARM64 与 Windows x64 编译和测试本地工作区，在 Node 运行 WebAssembly 测试，在 Ubuntu 交叉链接 Android 测试程序，逐包构建候选并验证 registry 发布与重试。手动触发 [Release](https://github.com/scoop-lang/scoop-pdf/actions/workflows/release.yml) 只生成候选包。`scoop/<包名>/v<版本>` 标签指向的提交必须先通过主线 CI 才能正式发布。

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
| [05 · 生成与排版接入](docs/05-writer.md) | 如何复用现有行布局，以及如何接入 `scoop-text` 的片段与源映射 |
| [06 · 视图与运行时](docs/06-viewer.md) | 如何与 `scoop.ui` 的输入、帧提交、剪贴板和无障碍协议协作 |
| [07 · 实测与验收](docs/07-validation.md) | 已经验证了什么，哪些文件仍有差异，如何判断实现达标 |
| [08 · 实施与发布](docs/08-roadmap.md) | 两条开发路径如何独立推进、会合和按目标发版 |

[编辑、签名与交付](docs/09-editing-and-delivery.md) · [阅读顺序与可见性](docs/reading-order.md) · [预览验收](docs/preview.md) · [静态 SDK 与交互功能复核](docs/review-static.md)

[读写审查](docs/review-io.md)、[视图审查](docs/review-viewer.md)和[排版导出审查](docs/review-layout.md)记录各条调用路径、发现的问题与修正。

## 能力边界

- 读取固定版式文档。保留页面原有位置与阅读顺序的证据，扫描页在没有文字层时仍可显示。不执行文档脚本。[打印绘制](docs/03-reader.md#打印输出)提供打印权限检查、位图和 Windows 设备绘制。打印队列管理、OCR 和合规认证由上层处理。
- 生成新文件。基本单位为已确定尺寸的页，默认保留可表达的矢量内容。同宽栏支持按整行分页和首尾行数回退。高级分栏、脚注与表格由文档布局确定，适配器只消费已确认的片段。
- 使用不同 PDF 阅读器时，分色连字、组合重音、多栏和双向文字的提取结果可能不同。应用需要分开验证外观、可复制文字和文档语义。

先读[双页样例的实测结果](docs/07-validation.md#observed)。同一份分色连字文件在三个阅读器里显示出不同的复制行为，这是本设计把绘制、逻辑文字和最终文件验证分开的直接原因。

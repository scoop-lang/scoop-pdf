# 阅读、编辑、签名与发布

## 依赖和生命周期

静态 PDFium 由 scoop-ui-support 按版本编一次。reader 的目标归档携带一个完整的 scoop_pdfium 静态库和编译桥所用的匹配头文件，所有读写 PDFium 对象共用初始化和调用锁。writer 继续只依赖 SkPDF。联合链接时 PDFium 使用 AGG，内部依赖隔离。宿主程序不装载 PDFium 动态库，不寻找系统目录或环境变量。每次更换内部桥或公共头版本都要重新构建、核验并锁定整组原生产物。

阅读器保持固定的原文和页号。编辑器拥有独立副本，保存成功才生成可展示的新版本。预览窗口以一次完整保存为撤销单位，切换版本废弃旧的选区、文字、瓦片和导航结果。先结束临时页与对象借用，再保存、关闭文档和释放输入。页面重排移动的是页内容和页面属性，文档级书签和目的地必须核对有效性。表单只解释数据和控件状态，不执行嵌入脚本。

## 导航

`PdfDocument.bookmarks()` 返回前序排列的只读书签和层级。`links(index)` 返回页面链接、PDF 用户坐标矩形与目标。目标的页内点经过目标页自己的裁剪和固有旋转，视图只需应用用户旋转与视口变换。链接对象保留可用的显式缩放与视图模式。遇到远端文件、启动程序或其他未支持的动作只返回描述，不自动执行。URI 必须交给宿主确定是否接受。

## 远程阅读

阅读端提供按文档和页请求的区间数据入口。下载器负责 HTTP 状态、响应长度、内容编码、稳定版本、超时和取消。原生读取只访问已交付的字节，不在 PDFium 锁中发网络请求或进入托管代码。所有位置基于同一版本的原始文件。缺少可靠的强校验器或服务器忽略 Range 时只接受一份有上限且完整的响应。越界、提前结束、版本变化或超限必须失败。关闭或替换文档后不再接受旧请求。

## 签名

签名与页面绘制独立。签名前创建增量修订，保留被签输入字节。签名域和签名字典由 PDF 解析器处理，最终预留区间只允许容纳一个确定边界的十六进制 Contents。固定 ByteRange 后，签名者接收两段实际覆盖数据，生成分离式 CMS。回填不得再改变长度。验证按实际 ByteRange 检查内容、证书信任与修订覆盖程度，分别报告。证书链需要签署者之外的信任锚。签署、验签复用已有密码库或宿主提供的 CMS 实现，宿主决定密钥来源和信任策略。

## 预览验收

从有文字、图像、书签和表单的文档开始。浏览、导航、拖选和检索后做批注、填表、改页和另存，关闭后重开核对。用两份文档验证合并与拆分。对签名副本分别核对完整版本与后加修订。对远端源观察首屏实际下载量和文档变更处理。所有操作使用公开库 API，单独核对桌面窗口、空缓存安装、各 ABI 链接及运行证据。移动端与 Web 共用包和数据模型，各自的宿主、事件调度、字体与原生运行时按目标验证。

## 支持的目标

声明平台清单的包均与 `scoop.ui` 使用相同的 12 个目标。纯值包 `scoop.pdf` 无平台限制。[发布计划](../.github/scripts/workspace.py)核对每份清单和[SDK 锁](../scripts/pdfium.lock.json)的集合相等。

| 平台 | 目标 | 运行时边界 |
| --- | --- | --- |
| macOS | `aarch64-apple-darwin`、`x86_64-apple-darwin` | 原生工作线程、系统文件路径。Intel SDK 也在同一台 Apple Silicon 机器上构建 |
| iOS | `aarch64-apple-ios`、`aarch64-apple-ios-sim` | 设备、模拟器各用自己的归档。宿主提供文档选择和沙箱访问 |
| Linux | `aarch64-unknown-linux-gnu`、`x86_64-unknown-linux-gnu` | 阅读与生成可无窗口运行。桌面示例使用 GTK |
| Windows | `x86_64-pc-windows-msvc-ucrt`、`x86_64-w64-windows-llvm-mingw-msvcrt`、`x86_64-w64-windows-llvm-mingw-ucrt` | 不同工具链与 CRT 的静态包分别锁定。文件使用宽字符路径 |
| Android | `aarch64-linux-android` | ARM64、API 30 及以上。使用应用有权读取的文件或传入文档字节。网络权限和 HTTPS 信任见[远程阅读](../src/scoop.pdf.remote/README.md#android-宿主) |
| HarmonyOS | `aarch64-unknown-linux-ohos` | 使用 HarmonyOS SDK 的原生 ABI，由应用适配窗口和权限。HTTPS 需提供[含系统证书链校验接口的原生 SDK](../src/scoop.pdf.remote/README.md#harmonyos-构建) |
| Web | `wasm32-unknown-wasmgc` | 同步读取内存或已准备的区间。宿主对接网络和 CMS 服务。UI 在事件循环逐个执行任务 |

跨目标编译、在目标平台启动和交互验收是三种不同的证据。普通 PR 在 Linux x64、Linux ARM64 和 Windows MSVC 运行原生测试，在两个 Linux 目标启动桌面示例，另用 Ubuntu 上的 Emscripten 和 Node 运行 WebAssembly 测试。Ubuntu 上同时交叉链接 Android ARM64 的全部库测试。用[本地设备命令](../README.md#android-arm64)可验证签署、分段读取、页面渲染及导出。使用已装好 Wasm SDK 的 Scoop 工具链、Emscripten 7.0.5 和 Node 26 可通过 `python3.13 .github/scripts/workspace.py test --target wasm32-unknown-wasmgc` 在本机复现。Linux 测试分为 `--suite libraries` 与 `--suite desktop`。后者在临时工作区一次构建全部示例，用 MuPDF 回读生成结果，随后在 Xvfb 上分别启动阅读器与预览应用。窗口的超时从实际启动进程时计算。CI 的无头显示服务器不覆盖设备触控、浏览器调度延迟或系统文件面板。

使用 Scoop 0.1.12、NDK 30 和 PDFium v0.3.2，在 ARM64 模拟器的 API 30、API 35（16 KiB 内存页）与 API 36 上分别运行了八个包的 108 项测试。远程阅读首屏传输 4096 / 44625 字节，双签名文件可回读。API 36 的双页读写示例另用 MuPDF 核对了文字、尺寸、图像与矢量绘制结果。

## 已有项目的图形依赖

单独的阅读器不引入 Skia。多个原生库进入同一应用时，还要核对应用当前目标的 `Cone.lock`。

- 在鸿蒙上同时使用图形和 HTTP，或在 Web 上同时使用图形和 `scoop.compression`，选用 `scoop.graphics` 0.1.9 或更新的兼容版本。旧归档内的字体解码器和独立压缩库会同时提供 Brotli 的全局符号。新归档隔离内部符号，保留 WOFF2 解码能力。
- 带有程序控制的搜索框时，使用 `scoop.ui` 0.1.6 或更新的兼容版本。已排队的绘制可能早于组件重建，未聚焦的输入框也需要在模型修改时同步使旧测量失效。
- 在两种 MinGW CRT 上编译预览应用时，选用 `scoop.graphics.svg` 0.1.5 或更新的兼容版本。这个版本在 Skia 头文件之前引入 MinGW 对 `__forceinline` 的定义。

例如，已锁定旧图形包的鸿蒙项目可以在应用目录单独更新该目标的依赖。

```sh
scoop pm update --target aarch64-unknown-linux-ohos --package scoop:scoop.graphics
```

## 更新静态 SDK

1. 在 [scoop-ui-support](https://github.com/scoop-lang/scoop-ui-support) 固定上游源码和依赖，构建并发布全部目标归档。阅读器直接使用 PDFium 公共 C API 和少量由同一版 SDK 提供的桥函数。桥函数负责访问 PDFium 才能解析的间接引用和字段树。它们的实现与后端版本一起更新。
2. 升级时同时核对 [归档校验](../scripts/prepare_pdfium.py)中的 ABI、库名、功能和头文件，以及[锁生成器](../scripts/lock_pdfium.py)里的上游版本和修订。把完整发行归档下载到一个新目录，与发行页列出的摘要核对，执行下方命令。缺任一目标、平台名不匹配或许可缺失都会失败。省略 `--release` 生成的本地锁仅供开发，不可发布。
3. 候选包使用已锁定的 PDFium 归档，以及与 `scoop.graphics` 和 `scoop.crypto` 版本一致的头文件。reader 的目标包提供静态库，remote、signature 和 ui 通过 reader 使用它。writer 和 layout 单独使用时不会带入阅读后端。
4. 主线 CI 通过后，先发 reader 和 writer，再发其余依赖包。取空包缓存，在工作区外分别运行生成示例和桌面预览，确认应用没有 PDFium 动态装载依赖。

```sh
python3.13 scripts/lock_pdfium.py "$ARCHIVES" --release "$TAG"
python3.13 .github/scripts/workspace.py tags
python3.13 scripts/prepare_pdfium.py --target "$TARGET" --output "$STAGING" --archive-dir "$ARCHIVES" --offline
```

`ARCHIVES` 中每个文件名为 `pdfium-<target>.tar.xz`。使用本地归档时，锁与文件必须来自同一次构建。若摘要不同，离线模式会直接报错。调试桥代码时可从项目根目录执行 `python3.13 scripts/run_example.py preview --archive-dir "$ARCHIVES" -- --self-test`。脚本只为该次运行设置工作区依赖。

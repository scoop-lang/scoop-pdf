# Scoop PDF 网页阅读器

[打开阅读器](https://registry.scoop-lang.org/artifacts/pdf-viewer/index.html)。使用支持 WebAssembly GC、模块 Worker 和 Popover 的现代浏览器。首屏打开桌面示例同一份《潮汐手记》。选择或拖入本地文件即可切换文稿。PDF 和打开密码只在浏览器内处理。下载保留原始文件。

可通过缩略图、目录、页码、方向键和文稿内链接跳转。支持旋转、缩放、整页或宽度适配。拖动选择文字，双击或长按选词。用 ⌘/Ctrl + F 查找，按 Enter 前进或 Shift + Enter 后退，Esc 关闭查找。⌘/Ctrl + A 选择当前页，⌘/Ctrl + C 复制。阅读器遵循 PDF 的文字提取和复制权限。

## 运行

使用仓库指定的 Scoop 版本、`wasm32-unknown-wasmgc` 目标、Emscripten 7.0.5、Python 3.13 和 Node 26。在这个目录执行下列命令，打开 http://127.0.0.1:8000/index.html 。

```sh
site=$(mktemp -d)
python3 build.py "$site"
python3 publish.py "$site"
node check.mjs "$site"
python3 -m http.server --bind 127.0.0.1 --directory "$site" 8000
```

构建脚本在工作区之外解析 registry 发行包，按同一份锁文件取得 reader 的 PDFium 头文件和静态库，冻结依赖后编译。默认从固定的 scoop-ui 提交下载 Noto Sans CJK SC 和字体许可，分别核对 SHA-256。可用 `--fonts-dir` 指向 scoop-ui 中的 `src/scoop.ui.component/examples/shadcn/web/fonts`。设置 `SCOOP_PACKAGE_CACHE_DIR` 可复用包缓存，缓存齐全后加 `--offline`。构建结果包括第三方许可和实际的 Cone.lock。

## 实现与复核

- [Scoop 入口](src/reader.scoop)在 Worker 内拥有文档和最近一个文字页。先验证候选文档的首页，成功后才替换原文档。拒绝文件或取消密码输入保留原文稿。切换成功时主线程一次清理搜索、选区、页缓存和未完成请求。
- [传输层](native/transport.c)在回调有效期内复制输入和像素。位图转换成 RGBA 后转移给主线程。文稿句柄和 Wasm 指针不跨线程。[字体适配](native/fonts.c)只处理缺少嵌入字形的中日韩字体请求，字形可能与原始字体不同。
- [请求队列](web/queue.mjs)只允许一个在途命令。打开文件、拖选和可见页优先。移出窗口或缩放时取消排队任务，已在执行的旧结果失效。[页面视图](web/pages.mjs)先按首页估算占位，单独量取可见页，在位图到达后绘制。仅视口附近的页面与缩略图持有画布。
- [选区](web/selection.mjs)通过 SVG 的逆变换把指针位置还原到 PDF 坐标。高亮和[查找](web/search.mjs)使用文字四边形，旋转或缩放不改变原文位置。外部链接不会自动打开。
- [成品检查](check.mjs)从 HTML 引用的发布目录加载真实引擎。既核对中文选择和查找，也检查标题像素，避免文字可提取但字体未绘制。浏览器验收时还应检查窄屏、拖选、滚动中缩放、旋转、切换文件和失败恢复。

这是只读示例。单个文件上限 64 MiB，最多 10,000 页，每页最多解析 150,000 个字符。单张位图最长边 4,095 像素，最多约 560 万像素。搜索最多展示 500 项和 30,000 个四边形，选择最多连续 33 页和 25,000 个四边形。扫描图像没有可选文字时不会生成文字层。

## 发布

[Publish PDF Viewer](../../.github/workflows/publish-viewer.yml) 独立于 Cone 的发布。修改此示例的 PR 在 Ubuntu 上构建、验证并保存一个可下载站点。合并后在 Actions 手动选择 main 运行，或执行以下命令。

```sh
gh workflow run publish-viewer.yml --repo scoop-lang/scoop-pdf --ref main
```

只有主线的手动工作流会进入发布任务。该步骤复用仓库的 R2 凭据、端点和 bucket 配置。它先检查文件清单和摘要，再上传到 `artifacts/pdf-viewer/releases/<内容摘要>/`。从公网逐个核对字节和媒体类型后，才写入不缓存的 `artifacts/pdf-viewer/index.html` 和目录入口。已打开的标签页仍可读取旧版本资源。

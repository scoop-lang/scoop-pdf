# 静态 PDFium 与交互功能复核

本页列出沿公开入口走到资源释放处的代码阅读结果。初版的读写、坐标、视口和生成检查分别见[读写](review-io.md)、[视图](review-viewer.md)与[排版导出](review-layout.md)。

## 后端和所有权

- [reader 清单](../src/scoop.pdf.reader/Cone.toml)只链接目标对应的 `scoop_pdfium` 静态库。[backend.cpp](../src/scoop.pdf.reader/native/backend.cpp)在进程级调用锁内初始化 PDFium，阅读、编辑、签名准备共用该锁。原先按路径装载和逐符号解析的入口均已去掉。SkPDF 由写入器持有，不要求 reader 装入第二份 Skia。
- 联合链接还需核对两个后端内部的强符号。v0.3.0 的 Chromium zlib 与 ICU 有同名实现，MSVC 上同时引入 Skia 和 PDFium 会导致 `Cr_z_deflate` 有多个来源。[支持库的修正](https://github.com/scoop-lang/scoop-ui-support/pull/3)统一隔离内部定义与引用，并把正式 Skia 归档加入发行检查。可合并的弱定义和 COFF COMDAT 按各自格式处理。
- [原生文档](../src/scoop.pdf.reader/native/reader_state.h)先释放文档，再释放可用性接口，最后释放内存、文件或分段缓存。页与文字句柄的生存期嵌在文档内。Scoop 侧只向外返回独立快照。[打开与关闭](../src/scoop.pdf.reader/src/document.scoop)先检查线程、状态、权限和限额，打开后校验失败时释放已经创建的原生文档。
- [发布工具](../scripts/prepare_pdfium.py)先验归档摘要，再检查目标、版本、特性和静态库名。解压目录隔离，拒绝绝对路径、上级目录、链接和重复文件。MSVC 库在打包时复制为 registry 的标准归档名，链接仍使用原始 COFF 内容。两个不同构建的同名库不能混用。

## 页面与选择

- [用户操作与目标](../src/scoop.pdf.reader/src/destinations.scoop)和[导航采集](../src/scoop.pdf.reader/native/navigation.cpp)分离。大纲遍历用待访问栈、已访问集合、深度和总量上限。只读出本地目的地和 URI 数据。跨行链接原先按整块外接矩形响应，现先检查隐藏标记，再逐个检查四边形，避免点击两行间的空白也跳转。命中点先撤销视图变换，再撤销源页裁剪和旋转。落点采用目标页自己的变换。
- 选字、移动、检索和复制共用一份[投影](../src/scoop.pdf.reader/src/projection.scoop)。可选的多栏、竖排和明确不绘制文字筛选只改变投影，保留原生来源。几何推断和证据不足时的回退见[阅读顺序复核](reading-order.md)。
- [视图](../src/scoop.pdf.ui/src/view.scoop)在替换文档时撤销旧工作，用会话与请求标记拒绝迟到的文字或瓦片。区间来源不因准备全选而提前读末页。原生队列由所属工作线程使用文档，[Web 队列](../src/scoop.pdf.ui/platform/wasm/worker.scoop)每次接受一个任务，交互可排在后续低优先级任务之前。单个原生调用不能被抢占。

## 预览窗口刷新

- [页面绘制](../src/scoop.pdf.ui/src/view.scoop)只使用驻留瓦片，缺页时先画纸张。渲染在[原生工作线程](../src/scoop.pdf.ui/platform/native/worker.scoop)出队后执行，执行期间不持有任务队列锁。[预览侧栏](../examples/preview/src/sidebar.scoop)在换页或卸载时取消自己的缩略图请求。[窗口任务](../examples/preview/src/worker.scoop)投递到主线程后再检查挂载状态和取消标记。
- 后台读取选区的回调可能在已请求的刷新之前修改搜索框。旧版未聚焦的文本框会在组件重建前复用空文本布局，再把新光标偏移 4 映射到空字符串。[上游修复](https://github.com/scoop-lang/scoop-ui/pull/34)让每个显示该模型的编辑器在修改时同步使旧测量失效。示例要求 `scoop.ui` 0.1.6，保留 UTF-8 边界检查和异步交付。
- [窗口自检](../examples/preview/src/acceptance.scoop)按帧推进并记录所处阶段，捕获诊断后继续抛出错误。Linux 桌面验收在同一作业中运行三次独立进程，每次都要通过。

## 远程输入

[读取协议](../src/scoop.pdf.reader/src/range.scoop)与[区间缓存](../src/scoop.pdf.reader/native/range.cpp)交替工作。PDFium 先给出缺少的块，退出原生调用后才让宿主取数。读到准确长度后才提交，传输期间禁止重入或关闭同一文档。审核时将密码的字节借用移到实际打开调用，避免借用跨越网络等待。取消检查同时覆盖文档和单次操作，已取消操作不提交在途块。

[HTTP 适配](../src/scoop.pdf.remote/platform/native/http.scoop)核对响应范围、实体编码、总长度和强 ETag。后续请求固定地址并发送 If-Match。首个分段无可靠版本时丢弃它，改取一次完整响应。原先正文和缩略图各自探测可能打开不同修订，现由同一工厂固定首个响应，各线程独立创建文档。超时、完整下载和宿主传输边界见[远程输入说明](../src/scoop.pdf.remote/README.md)。

## 编辑、签署与保存

- [编辑复核](edit.md#静态复核记录)分别跟踪内容对象、页引用、批注和控件的生命周期。失败后可能已部分写入的会话不得继续。编辑在私有副本上运行，回读新修订成功后才进入[预览的历史记录](../examples/preview/src/document.scoop)。磁盘原件在另存前按已知基线检查。此检查能发现外部改动，不能保证与并发写入者互斥。
- [签名准备](../src/scoop.pdf.reader/native/signature.cpp)只允许在新追加对象内修正预留区，先核对旧字节前缀。回填只写固定大小的十六进制 Contents。读取时核对 ByteRange 的开头、间隙、实际字节和值域以及修订终止标记。签名域是否存在直接在已解锁的文档中判断。字段树无法完整遍历时，预览保留原修订或拒绝修改。
- [CMS 适配](../src/scoop.pdf.signature/native/cms.cpp)在调用期间持有证书、密钥、输入和错误状态。验签分开检查内容完整性和信任链。只有验证成功才展示签署者，[结果模型](../src/scoop.pdf.signature/src/signature.scoop)另报是否覆盖当前文件。旧签名仍有效不能证明后续追加内容可信。证书吊销、可信时间和合规认证不在这个判定内。
- [预览验收](preview.md)从已提交场景映射点击和笔迹。链接只在没有发生拖选时响应。文件替换、签名、表单和缩略图使用工作队列。文件以同目录临时副本写入，保存点与撤销游标分离。普通对象删除和增量更新不适合用作保密涂黑。

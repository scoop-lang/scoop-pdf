# scoop.pdf.ui

使用 Scoop UI 现有的输入区域、焦点、文字选择控制器和只读语义节点显示 PDF。一个 `PdfView` 管理一份打开会话，可跨页拖选，将未驻留的页重新读取后再复制。窗口、文件选择器和工具栏由应用提供。

## 挂载与绘制

在 `Element` 的挂载范围中创建，`area` 和 `focus` 必须属于同一个元素。reader 自带静态 PDFium。输入 `bytes` 是不可变的 `Array<Byte>`。

```scoop
val area = scope.createArea(focusable = true)
val focus = scope.focusTarget(area)
val view = scope.pdfView(area, focus) { error -> throw error }
view.open(bytes)
```

每次构建 scene 时先放置输入区域，再提交视图。`box` 使用该元素的局部逻辑坐标。缺失的文字、页面尺寸和瓦片会通过工作线程取得。新帧由视图请求。

```scoop
val box = Rect(0.0, 0.0, context.size.width, context.size.height)
context.place(area, box)
view.present(context, box)
```

完整代码见[桌面阅读器](https://github.com/scoop-lang/scoop-pdf/tree/main/examples/viewer)。

## 控制与所有权

| 入口 | 行为 |
| --- | --- |
| `state`、`isLoading` | `Empty / Opening / Ready(info) / Failed(error) / Closed`。就绪后仍可有后台取页任务。 |
| `goTo(index)`、`scrollBy(delta)` | 页索引从 0 开始，滚动返回实际消费的逻辑位移。滚轮保留未消费量供外层处理。 |
| `zoomAt(factor, point)`、`fitWidth()`、`rotate(turn)` | 以当前倍数为基数缩放，范围 0.05 至 32。适宽使用视口顶端页。旋转为相对文件方向的绝对附加旋转，保留选区位置。 |
| `textPage(index)`、`selection`、`setSelection(value)` | 返回常驻页快照或 None。端点来自同一次打开的快照，使用页内 UTF-8 字素边界。 |
| `selectAll()`、`copy()` | 使用现有选择控制器和系统剪贴板。返回值只表示命令是否被受理。首尾页端点未就绪时不能全选。 |
| `retry()`、`clear()`、`close()` | 重试失败页、清空会话或释放资源。scope 自动关闭视图。提前关闭可重复，等待已进入的原生调用结束。 |

所有视图操作均在所属 UI 线程执行。原生目标每个视图有一个串行读取线程，只有这个线程触碰所属 PDF 文档。Web 在所属事件循环逐项处理任务，耗时的单次调用仍可能阻塞一帧。替换会话、销毁组件或改变选择后，过期任务不得覆盖当前画面或剪贴板。`PdfPagePlacement` 可单独用于坐标计算与可见瓦片划分。

用 `openSource(options) { ... }` 在阅读线程中创建远端或自定义来源的文档，关闭时由视图释放它。自绘叠层可在 `present` 后取 `visiblePages()`。页面位置与该次绘制配套，只有在场景被接受后才替换输入命中使用的快照。

## 阅读、检索与选择

- `openFile(path)` 交给读取线程按需读文件。`open(bytes)` 可直接使用不可变字节。`currentPage` 为视口顶端页，`setDisplayMode(PdfViewMode.SinglePage)` 切为单页，`Continuous` 恢复连续浏览。切换模式保留当前页内位置及跨页选区。
- `goTo(index, anchor, alignment)` 将未缩放的页内点定位到视口的相对位置，默认居中，卷动范围限制优先。滚轮与单指横向、纵向拖动可滚动，捏合和原生缩放手势以局部点为锚。宿主已有手势时可设置 `gestures = false`。
- `search(query, options)` 在后台逐页检索，`searchProgress` 报告进度、命中数和是否触及上限。`searchMatch(i)` 可查页内字节及轮廓。`showMatch(i)` 和 `nextMatch(reverse = true)` 只定位，传入 `select = true` 才改变选区。新查询或 `clearSearch()` 撤销旧高亮。查询不会跨页拼词。
- `readSelection { result -> ... }` 按文档顺序返回文字，保持原选区方向，不写入系统剪贴板。常驻单页可同步完成。关闭返回的票据、改选或切换文档后，未交付的旧结果失效。确认选区只含合成的跨页分隔符时禁用该范围的复制，保留剪贴板内容。全文端点与常驻页分开保留。
- 可见文字未就绪时，已捕获的拖动等待新几何帧。首次按下没有捕获时需重新点击。视觉方向键在页内按实际插入边移动，逻辑移动按字素和词界，硬换行界定段落。按键目标未就绪时优先载入，下一次操作再移动。无几何的内部位置不会误触发翻页。移动成功后尽量滚动到可见的光标边。

## 资源和权限

`PdfViewOptions` 默认 512 像素核心瓦片，96 MiB 用于常驻图像和在途像素预留。按采样档复用瓦片，预算允许时先显示低分辨率预览。打开视图至少需要 4 字节的单次像素缓冲限额。单片预算不足时先缩小瓦片，整页精度或可见片数超限时再降低采样密度。文字快照按页数和估算字节共同淘汰，默认 8 页和 24 MiB。可见页和等待键盘导航的起止页优先，两个预算不包括后端内部内存、已提交场景引用和系统语义副本。`prefetch` 和 `previews` 可分别关闭。

只把提取权限和辅助访问权限均允许、映射完整的文字页交给只读语义系统。`semanticBlockBytes` 控制按整行分块的目标字节数，单行过长时仍完整保留。没有文字层的扫描件仍可浏览。视图不执行文档脚本。需要编辑批注或表单时，由宿主用 reader 的编辑会话生成新版本，再替换视图的文稿，见[预览示例](https://github.com/scoop-lang/scoop-pdf/tree/main/examples/preview)。

# scoop.pdf.ui

使用 Scoop UI 现有的输入区域、焦点、文字选择控制器和只读语义节点显示 PDF。一个 `PdfView` 管理一份打开会话，可跨页拖选，将未驻留的页重新读取后再复制。窗口、文件选择器和工具栏由应用提供。

## 挂载与绘制

在 `Element` 的挂载范围中创建，`area` 和 `focus` 必须属于同一个元素。调用前按 [reader 的说明](https://github.com/scoop-lang/scoop-pdf/blob/main/src/scoop.pdf.reader/README.md)准备 PDFium。输入 `bytes` 是不可变的 `Array<Byte>`。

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

所有视图操作均在所属 UI 线程执行。每个视图有一个串行读取线程，只有这个线程触碰所属 PDF 文档。替换会话、销毁组件或改变选择后，过期任务不得覆盖当前画面或剪贴板。`PdfPagePlacement` 可单独用于坐标计算与可见瓦片划分。

## 首版边界

- 支持纵向连续浏览。`PdfViewOptions` 控制页间距、像素密度、瓦片大小、像素预算、常驻文字页数、静态批注与辅助访问。默认 512 像素瓦片和 96 MiB 常驻图像预算，不含工作线程的在途像素、活动帧和后端内部内存。可见页优先保留，文字预算按页计。
- 全选预取首尾页。拖选跨过未加载页时，已捕获的拖动会等待新几何帧。首次点击尚未就绪的页需要在加载完成后重试。键盘支持逻辑字素、词、行首尾与文档首尾。复杂双向视觉导航和竖排方向键仍有局限。
- 只把提取权限与辅助访问权限均允许、映射完整的文字页交给只读语义系统。扫描件没有 OCR 时仍可查看。没有表单交互、批注编辑或文档脚本。

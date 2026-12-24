# 06 · 视图与运行时

[← 生成与排版](05-writer.md) · [总览](../README.md) · [实测与验收 →](07-validation.md)

## 视图实现

[阅读视图](../src/scoop.pdf.ui/README.md)与[桌面示例](../examples/viewer/README.md)使用同一个选择控制器。已接入单页和连续浏览、懒加载几何、滚轮和触摸手势、分档瓦片、跨页选择、检索与分块语义。详见[逐功能静态审查](review-viewer.md)。

`goTo(index)` 跳到页顶，另一重载接受页内锚点和视口比例。`open` 保留不可变输入，`openFile` 在工作线程打开文件。`close` 等待已进入的原生调用结束。以下合同中，权限变更由重新打开会话实现。

## 一个视口，一个选择控制器

多页视图可以只保留几页的位图，文档选择必须跨过已经卸载的页。`scoop.pdf.ui` 在同一个 `InputArea` 和配套的 `FocusTarget` 上调用一次 `ComponentScope.textSelection`。所有可见页共用一个 `TextSelectionController<PdfPosition>`。页面格子只提供内容与几何，不能分别竞争焦点和剪贴板命令。

| 提议的入口 | 使用者和所有权 |
| --- | --- |
| `ComponentScope.pdfView(area, focus, options, onError): PdfView` | 复用宿主已有的交互区域与焦点，将视图作为组件资源登记。视图关闭时不关闭外借的 area 与 focus。 |
| `PdfView.open(bytes: Array<Byte>, options: PdfOpenOptions)` / `clear()` | 在返回前取得独立输入副本。UI 线程切换会话，立即结束旧交互，后台打开或释放文件。不得把 UI 线程已打开的原生文档传给工作线程。 |
| `PdfView.state` | `Empty / Opening / Ready(info) / Failed(error) / Closed`。Ready 包含身份、页数、可用操作。单页失败单独显示与重试，不清空已加载页。 |
| `goTo(pageIndex, anchor)`、`zoomAt(factor, point)`、`rotate(turn)`、`fitWidth()` | 只改变视口。缩放以交互区逻辑点为锚。未知页尺寸先调入页信息。 |
| `selection: TextSelection<PdfPosition>?`、`setSelection(value)`、`copy()`、`selectAll()` | 走控制器选择与命令通道。复制返回是否受理，通过 `controller.execute(TextEditCommand.Copy)` 或 `controller.execute(TextEditCommand.SelectAll)` 发起。 |
| `present(context: SceneContext, viewport: Rect)` | 渲染已准备的页和占位，提交一份独立的选择帧并登记语义节点。场景构建不执行 PDF I/O。 |
| `close()` | 立即拒绝新操作并撤销会话。后台按所属线程清理，在宿主关闭工作队列前等待释放完成。 |

首个视图提供单页与纵向连续滚动。工具栏、缩略图栏、书签面板、全屏、窗口标题与文件对话框属于宿主。页面用实际尺寸加间距做前缀和，通过二分定位可见区。未知尺寸以估计值占位，真实尺寸到达时保持当前页内锚点的屏幕位置，避免前面新增的高度把视口顶走。

## 三种变化

| 标识 | 何时变化 | 哪些结果还能用 |
| --- | --- | --- |
| 文档会话与 `contentRevision` | 切换内容、提取策略或位置含义 | 旧文档的任务、选择、全文端点、语义和缓存均不能进入新会话 |
| 视口版本 | 滚动、缩放、附加旋转、设备比例、页占位修正 | 页内位置与文字快照仍有效。按精确键决定是否复用像素，绝不复用旧视口逆矩阵 |
| 交互请求序号 | 新的复制、查找、待命中请求或取消 | 只允许当前请求完成副作用。选区变化本身不改变内容版本 |

每次开始打开文件就分配新会话，避免 A 打开慢、B 先完成、A 后覆盖 B。权限变化即刻禁用对应命令，取消读取，撤销已发布的主选择和语义暴露，并调用控制器 `refresh()`。如果同时改变了正文投影，还要更新内容修订。

## 和 scoop.ui 的具体接口

依照[已发布的选择协议](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/src/text/selection/model.scoop)，将文档长期持有的数据与单帧数据分开。

下面是适配层的接线示意。`target` 实现现有选择协议，`host` 是视图内部的调度器。第一段仅在挂载时执行，第二段每帧执行。先画页面再交付选择帧，让控制器将高亮叠在像素上。

```scoop
val controller = scope.textSelection(
    area, focus, target,
    TextSelectionOptions(
        onGeometryNeeded = { point -> host.requestGeometry(point) },
        scrollBy = { delta -> host.scrollBy(delta) }
    )
) { error -> host.report(error) }
```

```scoop
val snapshot = host.visiblePages(viewport)
host.paintPages(context, snapshot)
controller.present(context, viewport, host.selectionFrame(snapshot))
```

`paintPages` 与 `selectionFrame` 必须读取同一批已放置的页面。即使新瓦片此时到达，也只能参与下一帧。选择帧持有独立的几何引用，场景单独持有图像。

<a id="copy"></a>
### `TextSelectionTarget<PdfPosition>`

- `compare` 先验证身份，再按页号和字节偏移比较，忽略亲和性。按关系分支返回 −1、0 或 1，不能把两个 Long 相减再截断。`setSelection` 保留方向及视觉亲和性，切换文档时清空。
- `fullRange()` 必须同步。普通文档打开后后台预取首尾页文本的实际边界，独立保存轻量端点。按区间读取的文档延迟末页请求到用户发起全选时，避免打开就访问远端文件的末尾。首尾未就绪、禁止提取、零页或已确认整份为空时返回 None。尚未加载的中间页不影响全选，不能仅凭首尾均空推断中间页也为空。端点就绪后调用 `refresh()` 更新命令，注意它同时会取消未完成的读取。
- `canCopy` 要求允许提取和复制，且当前范围未被确认为无正文。全文被选中时不为判断空页提前解析所有页。复制过程中按页记录所选片段是否非空，页间分隔符不计入正文。若最终只会发布插入的分隔符，完成为 `Unavailable` 并更新命令。不得通过删除全部换行来判断，页内原有换行属于正文。
- `readText(range, complete): Closeable` 捕获会话、权限和端点。命中缓存可在 UI 线程同步回调，其他情况在后台与 [doc.copy](04-text.md) 共用逐页读取逻辑，内部一并返回是否读到正文，完成时切回 UI。每个未取消请求只完成一次，关闭返回值取消交付，不能在队列中遗留失效回调。
- 无权限或无可用内容用 `Unavailable`，真实失败用 `Failed(error)`，合法空串才用 `Ready("")`。由[选择读取器](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/src/text/selection/read.scoop)对活动状态、文档修订、权限和端点再检查后写剪贴板。PDF 视图不自行写第二次。

### `TextSelectionFrame<PdfPosition>`

一份帧只含当前视口的页放置、正逆变换、页裁剪、已获取的文字快照和显式的待加载状态。`present(context, viewport, frame)` 转交独立引用。即使提交失败也不能再由调用方关闭同一份引用。新帧只有在场景被接受后才参与输入，旧帧和被丢弃的候选由[帧管理器](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/src/text/selection/frames.scoop)释放。

| 方法 | 实现 |
| --- | --- |
| `hitTest(point, nearest)` | 在 V 中定位候选页，使用**该帧**的逆矩阵进入 P。初次点击页缝或无字处为 Miss。页面未解析且可调入时为 Pending。已确认无文字的页永不持续 Pending。 |
| `rangeAt(position, unit)` | 直接使用快照的字素、词段或行边界。结果保留文档身份。缺页或无相应文字单元时返回 None。查询逻辑边界无需先得到物理几何。 |
| `quads(range, visible)` | 只遍历范围与视口相交的页面，获取 P 中的局部轮廓，再变换到 V。先按页边裁剪，再交给控制器画高亮。裁成多边形时可分解成相邻三角形，用重复末点的退化 Quad 表达并验证填充。 |
| `caret(position)` | 把主插入边两端映到 V，按至少一个设备像素的厚度生成轴对齐矩形，供触摸手柄和 reveal 使用。不可见或无可靠信息时为 None。 |

`TextSelectionOptions.onGeometryNeeded` 将相应页的文字任务提到队首并请求新帧。根据[现有手势处理](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/src/text/selection/events.scoop)，已经取得指针的拖动在新帧接受后会重试。初次按下返回 Pending 时尚未建立拖动，不能假设控制器会自动重放。优先预读可见页文字，未就绪时保留载入提示，等待新操作。触控手柄同样不能假造已经接受的坐标。

`scrollBy` 返回实际消费的局部位移，滚动后必须提交新场景。`TextSelectionNavigation` 为可选接口，按字素进行逻辑移动，视觉移动依赖可信方向与行数据。跨页目标未加载时先调入，返回 None，不能把未处理的按键假报为已移动。只有结果属于同一个会话和原选区时才允许延迟操作生效。

### 一个反向拖选的时序

1. 第 4 页已显示，用户从该页字素边界开始向上拖动，控制器取得指针。第 3 页滑出缓存。
2. 指针进入第 2 页。画面只有预览，`hitTest` 返回 Pending，锚点保留。随后一份几何帧被丢弃，当前交互仍使用旧帧。
3. 第 2 页文字准备完成并提交新帧。用原窗口位置重新换算局部点，移动 cursor，anchor 仍在第 4 页。只在可见页画高亮。
4. 用户复制。后台依次读取第 2 页尾段、第 3 页全文及第 4 页首段。若用户此时改选、关闭或换文档，旧请求不能写剪贴板。此行为对应 [UI 现有跨区域测试](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/tests-cones/press-drag/tests/selection.scoop)。

## 缓存、调度和释放

**缓存分开计量。** 页信息与前缀和按页数计。文字与空间索引按记录数和字节数计。像素缓存键包含文档身份、页号、附加旋转、采样档、整数缓冲区、注释开关与绘制配置。显示缩放的小数变化可以复用同一档。选择颜色、拖动方向和菜单不进入位图键。

- 桌面初始测试配置为 512 px 核心瓦片，像素与图像合计 96 MiB，文字最多 8 页且不超过 24 MiB，最多同时请求 4 个瓦片。reader 在每次操作结束时关闭原生页。以 4 字节像素计算，不带边框的一块为 1 MiB。`Image.fromPixels` 会复制，上传时要同时计算原始块与图像。预算是待测值，不能由此推断原生进程总内存。
- 工作线程优先处理当前交互所需的文字与复制，再处理可见低分辨率画面、可见清晰瓦片、相邻页和全篇检索。相同键合并请求，可见任务分批让出队列。过期结果只有在相同文档和完整缓存键仍有效时才能进入缓存，不能直接改变当前帧。
- 在 UI 所属线程创建和关闭 Image。读取端输出的像素按 `Image.fromPixels(width, height, pixels, PixelFormat.Bgra8, PixelAlpha.Opaque, Some(rowBytes))` 转换。像素块与图像互不借用。使用 `Image.region(PixelRect(...))` 限定瓦片核心，或保留完整外扩采样并以精确核心矩形裁剪目标，按接缝测试选择策略。
- 当前展示帧、候选帧和正在提交的场景各自持有引用。回收先淘汰未被引用的预取项，仍超预算就降低采样率或停止预取。不能关闭仍在绘制或参与输入的资源。Wasm 在事件循环每轮处理一个任务。单次原生调用仍可能阻塞这一帧。

## 只读无障碍

按可见页建立稳定的 `SemanticRole.Text` 节点，超长页可按完整行分块。用 [readOnlyTextSnapshot](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.ui/src/text/selection/semantics.scoop) 提交连续覆盖文本的 `ReadOnlyTextLine`、可见范围内的 `ReadOnlyTextFragment` 和分亲和性的 `ReadOnlyTextCaret`。所有本地偏移要减去分片起点，行、片段和选区端点须符合该串重新分段后的字素边界。

使用 `SemanticsHandle.updateReadOnlyText` 更新本节点的 `Utf8Selection`。在正确的页变换与裁剪下调用 `SceneContext.presentReadOnlyText`，不能提前转到 V 后再套页面变换。纯选区变化复用快照。替换节点后，须等旧帧和系统查询不再持有引用再按所属线程释放。对映射不明、无法满足分段合同或受保护的部分，不伪造几何和可复制正文。语义几何和视觉高亮分开提交。

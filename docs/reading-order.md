# PDF 文字阅读顺序与可见性

## 打开时选择策略

默认 `PdfReadingOrder.Native` 和 `PdfTextVisibility.All` 保留 PDFium 的提取顺序、可提取的隐藏文字层及原有 UTF-8 位置。扫描件即使有现存的隐藏文字层，也可以按默认方式检索。只有图像且没有文字层的页面仍然没有可选文字。

```scoop
import scoop.pdf.reader.*

public fun columns(bytes: Array<Byte>): String {
    val options = PdfOpenOptions(
        readingOrder = PdfReadingOrder.ColumnsLeftToRight,
        textVisibility = PdfTextVisibility.PaintedOnly
    )
    return openPdf(bytes, options).use { doc -> doc.textPage(0L).text }
}
```

策略在同一份 `PdfDocument` 的生命周期内固定。切换策略时重新打开源文件或字节，随之更换文档身份。旧的搜索结果、选区和插入点保留在旧投影中，不能混用。每页的 `requestedReadingOrder` 保存原始请求，`readingOrder` 表示该页实际采用的顺序。证据不足时返回 `Native`，已经生效的可见性过滤仍然保留。

| 顺序 | 每个阅读单元 | 阅读单元之间的顺序 |
| --- | --- | --- |
| `Native` | PDFium 的文字投影 | 保持提取顺序 |
| `ColumnsLeftToRight` | 每个横排栏内自上而下读行 | 先左栏后右栏 |
| `ColumnsRightToLeft` | 每个横排栏内自上而下读行 | 先右栏后左栏 |
| `VerticalRightToLeft` | 每列中文字自上而下 | 由右向左换列 |
| `VerticalLeftToRight` | 每列中文字自上而下 | 由左向右换列 |

横排的左右栏选择只控制栏顺序，行内仍保留原始双向文字次序。竖排的上下键沿当前列移动，左右键移动到物理上的相邻列，优先选择高度最接近的插入边。逻辑字素移动和行首行尾遵守同一投影的字节顺序。页面方向按文件固有旋转、裁剪后的坐标判断，缩放和窗口临时旋转不改变文字顺序。

## 证据与边界

1. [原生字符采集](../src/scoop.pdf.reader/native/reader.cpp) 从文字对象读取绘制模式。纯隐形模式、仅裁剪模式、所有有效绘制通道的透明度均为零时，记录 `PdfCharacter.hidden`。未知模式、取色失败或缺少对象时保留文字。该判断不能识别遮挡、同色背景、完整裁剪路径或所有可选内容层的最终像素效果。
2. [投影](../src/scoop.pdf.reader/src/projection.scoop) 先合并 CRLF 和成对代理编码，再由 [阅读策略](../src/scoop.pdf.reader/src/reading_order.scoop) 以扩展字素为单位处理。只有整个字素明确不绘制时才过滤。过滤后，原生自动生成的相邻空白仅在两侧有保留内容时留下一个，优先保留原始换行。显式书写的可见空格保持内容身份。
3. [几何分组](../src/scoop.pdf.reader/src/reading_order_geometry.scoop) 在水平方向按分离的基线和显著空白切分行片段，再扫描横向区间寻找持续存在的栏间距。需要至少两栏，每栏至少两条可区分的行，并有共同的垂直覆盖范围。跨栏标题与页脚在主体上方或下方时独立保留。竖排按接近的横向中心归列，每列至少有两个可区分的纵向位置。缺少必要几何、强烈倾斜、行列重叠、跨栏内容穿过主体等情形保留原顺序。仅靠几何无法可靠区分所有表格、侧栏、混排段落与正文，调用方应根据文档用途显式选用。
4. 形成新行时，优先沿用原本跟在行尾的换行。必要时插入一个没有来源记录的 LF。被替换的布局分隔符与过滤掉的字符都有独立的来源元数据。内容提取和重排产出的 UTF-8 字节分别受 `maxTextBytesPerPage` 限制。

## 位置与来源

[PdfTextPage](../src/scoop.pdf.reader/src/text.scoop) 的 `characters` 按当前投影的 UTF-8 位置排列，每个元素的 `nativeIndex` 始终指向原生记录。用 `sourceRecords(range)` 查覆盖选区的原生记录，用 `projectedRange(nativeIndex)` 反查当前字素范围。被移除的记录返回 `None`。已确定来源存在时可用 `rangeForCharacter`。越界索引会被拒绝。合并的 CRLF 或代理对仍可从任意一条来源定位。

`omittedCharacters` 包含未进入当前字节序列的记录编号、隐藏与生成标志、映射错误及几何。`nativeCharacterCount` 包括这些记录。新增的换行没有虚构的原生索引、轮廓或命中区。检索、复制、按词选取、命中和光标均使用同一份 `TextIndex` 及投影后的轮廓。过滤只影响文字接口，不能用于保密、删除原内容或安全涂销。

## 静态复核

| 检查位置 | 逐项确认 |
| --- | --- |
| 打开和提取 | [打开入口](../src/scoop.pdf.reader/src/document.scoop) 将两个选项传给同一文档的所有文字提取请求。默认路径跳过字素重排和来源反向表构造。 |
| 文字状态 | PDFium 页面对象只在持锁的文字页生命周期内借用，绘制状态按相邻对象缓存。保留未知状态和混合状态的字素，避免将不确定结果当作隐藏。 |
| 读取顺序 | 几何计划只记录原始字素及必要的分隔。序列生成器按连续源片段复制文字，原生索引不随重排改写。检查原始投影、输出投影两次预算和取消点。 |
| 位置反查 | 原先直接用原生编号下标查 `characters`，重排后会误定位。现在通过反向表解析，未改序且未筛选的页面仍可直接按索引查找。 |
| 竖排行和命中 | [行投影](../src/scoop.pdf.reader/src/lines.scoop) 对已确定的竖排列关闭横排软换行推断。只轮换片段角点编号，使行内轴向下，原记录四边形不变。[物理导航](../src/scoop.pdf.reader/src/navigation.scoop) 和 [轮廓树](../src/scoop.pdf.reader/src/contours.scoop) 在选取插入点与剪枝时使用相同的距离轴。 |

[回归样例](../src/scoop.pdf.reader/tests/reading_order.scoop) 使用含横向分栏和不同文字绘制模式的真实 PDF，另用明确的原生记录覆盖组合附加符、成对换行、隐藏映射错误、合成换行预算与空投影。

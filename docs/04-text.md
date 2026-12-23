# 04 · 文字、命中与选择

[← 阅读与渲染](03-reader.md) · [总览](../README.md) · [生成与排版 →](05-writer.md)

## 0.1.0 接口与限制

[实现](../src/scoop.pdf.reader/README.md)通过 `scoop.text.TextIndex` 共用 Unicode 边界、UTF-8 与 UTF-16 偏移。公开 `characters` 保留原生序号、字节区间、映射标志和可用轮廓。`lines` 提供 `start / end / visibleEnd`。`fragments` 提供 `start / end / lineIndex / quad / rtl / approximate`。当前按原生换行分行，用相邻位置推断方向，字符框标记为近似。精确倾斜轮廓、双向次插入点和全文搜索属于后续扩展。

### 首版几何与复杂度

`FPDFText_GetCharBox` 给出用户空间外包框。用 `FPDFText_GetMatrix` 的线性部分恢复两个轴，从外包框宽高反推边长。接近 45° 时方程可能不唯一。此时仅在相邻字符原点共线且投影误差足够小时借用步进估计，否则回退到外包框。所有结果仍标为近似。按四边形局部坐标判定命中。RTL 方向由相邻位置在行内轴上的投影推断，双向交界与竖排规则需额外验证。

每页快照保存分层包围框，每个叶子最多 24 个轮廓。优先访问距离较近的子树，行、插入点和选区首片段用二分定位。所有字符完全重叠时查询仍可能退化。[密集页测试](../src/scoop.pdf.reader/tests/projection.scoop)逐一命中 36,000 个字符，核对 caret、选区轮廓和行起点。

## 先规定什么是原文

阅读端可提供的是**从当前 PDF 得到的逻辑文本投影**。源文档里的软换行、分栏、样式或公式可能已在输出时丢失。首版按 PDFium 文本页顺序提取，保留其对空格与行分隔的判断，记录生成字符和映射问题。禁止按屏幕上的 x、y 排序重建逻辑串。多栏、叠印、隐藏 OCR 层和复杂双向内容有歧义时保留证据并报告限制。

同一投影用于复制、搜索、命中、语义节点和辅助访问。更换提取策略、重新打开文件、合入 OCR 结果或替换页内容，都要产生新的位置身份。只改变缩放、缓存、颜色或视口时旧端点继续有效。

## 位置与快照

| 拟议类型或成员 | 不变量 |
| --- | --- |
| `PdfPosition` | 只读 `documentId: PdfDocumentId`、`pageIndex: Long`、`byteOffset: Long`、`affinity: PdfAffinity`。通过页快照构造，调用方不能伪造任意 UTF-8 端点。 |
| `PdfAffinity` | `Upstream / Downstream` 表示边界的前一段末侧或后一段始侧，与物理左右无关。 |
| `PdfRange(start, end)` | 同一文档内按页号、页内 UTF-8 偏移排序的半开区间。相同逻辑位置即使亲和性不同也相等。方向由 UI 的 anchor 与 cursor 单独保留。 |
| `PdfTextPage` | 文档身份、页号、`text: String`、字素边界、词段、行、几何片段、字符来源、诊断。完成复制后为不可变快照，脱离原生句柄。 |
| `PdfTextLine` | 页内 `[start,end)` 覆盖完整逻辑行，`visible` 不含终止分隔符，另记硬换行和局部书写方向。行顺序连续覆盖全串。 |
| `PdfTextFragment` | 一组相邻字素的页内范围、行号、四点轮廓、方向、几何精度。一个范围可有多个轮廓，一个轮廓也可由几个字素共享。 |
| `PdfTextStatus` | `Available / Empty / Partial`。无可见文字不一定没有可提取文字。部分映射附带诊断及相关区间。权限拒绝和原生失败不冒充 Empty。 |

`PdfTextPage` 的公开查询均只访问快照，绝不触发 I/O。

| 签名 | 行为 |
| --- | --- |
| `position(byteOffset: Long, affinity: PdfAffinity = PdfAffinity.Downstream): PdfPosition` | 要求扩展字素边界，包括页首、页尾。 |
| `hitTest(point: PdfPoint, mode: PdfHitMode = PdfHitMode.Strict): PdfPosition?` | Strict 在空洞、行间和无字页返回 None。Nearest 供已开始的拖选使用。 |
| `rangeAt(position: PdfPosition, unit: PdfTextUnit): PdfRange?` | `Grapheme / Word / Line`。词段包含标点和空白，行范围包含硬换行。空页返回 None。 |
| `caret(position: PdfPosition): PdfCaret?` | 0.1.0 返回主插入边 `start, end`，均为 P 点。缺几何时返回 None。 |
| `quads(range: PdfRange): Array<PdfQuad>` | 与本页取交，按行和视觉方向拆分。可用于跨页范围。无交集和折叠选区返回空数组。 |
| `slice(range: PdfRange): String` | 限本页的有序区间，按原始 UTF-8 截取。跨页使用 `PdfDocument.copy`。 |

## 从原生字符到字节边界

[PDFium 文本页接口](https://pdfium.googlesource.com/pdfium/+/refs/heads/main/public/fpdf_text.h)中，字符记录可能含生成的换行。`FPDFText_GetText` 的拷贝单位和缺失映射行为不能直接当作逐字符数组。另有[文本索引与字符索引换算](https://pdfium.googlesource.com/pdfium/+/refs/heads/main/public/fpdf_searchex.h)。所有原生索引止于 reader 的绑定层。

1. 调用 `FPDFText_CountChars` 并校验错误和预算。按记录采集 `GetUnicode`、生成标记、映射错误、字符框、可用的基线原点与矩阵。保留记录序号。实验接口按锁定版头文件和能力位选择，不以存在某个函数名作为质量保证。
2. 逐记录建立 `NativeSpan → UTF-8 字节区间`。一个合法非 BMP 标量可占 4 个字节。若后端路径提供的是 UTF-16 单元，先严格组合代理对并保留两个来源。无法映射的可见字符保留 U+FFFD 与诊断。原生换行 CRLF 合为单个 LF，孤立 CR 转 LF。生成的空格与换行保留来源。默认不做 NFC、去重、合并空格或跨行去连字符。
3. 写入每个逻辑标量前记录字节起点和 UTF-16 累计长度，末尾补终点。`scoop.charset.graphemeBoundaries` 和 `wordBoundaries` 返回**标量下标**，必须通过此表转换成字节。使用与 UI 相同版本的[字素](https://github.com/scoop-lang/scoop-base-cones/blob/151c2248196a7ef5790cd40433bb9788330a51d84f6126f37c95fb919e4df7b3/src/scoop.charset/src/graphics.scoop)和[词段实现](https://github.com/scoop-lang/scoop-base-cones/blob/151c2248196a7ef5790cd40433bb9788330a51d84f6126f37c95fb919e4df7b3/src/scoop.charset/src/unicode.scoop)，用 [Unicode 分段测试](https://www.unicode.org/reports/tr29/)验收。
4. 建立双向表。一个原生序号能定位它贡献的全部字节和几何。一个逻辑范围能找回所有原生记录、合成分隔符及不确定项。字符顺序、绘制顺序、UTF-16 偏移和 UTF-8 字节四者永不互换。
5. 从行分隔和局部几何构建行表。仅有视觉换行时可产生相邻范围共享端点的两行，无需改写复制文本。某处既无可靠分隔也无足够几何时保留逻辑行，降低行导航能力。无字页不得靠重排空格制造可命中区域。

**算例。** 首行 `A中é` 的 e 是 U+0065，后接 U+0301。随后两条原生 CR、LF，再接 `B`。投影为 `A中é\nB`。UTF-8 标量边界为 `0,1,4,5,7,8,9`，可选择的字素边界为 `0,1,4,7,8,9`。两条换行记录都指向 `[7,8)`，`[4,7)` 一次选中完整组合字素。偏移 5 只能作为内部标量位置。

## 从轮廓到命中

- 先将字符框从 U 变换至 P。PDFium 的轴对齐包围盒不能反推出任意倾斜字形的精确四角。只在具备可信的局部度量、方向和变换时生成定向轮廓。首版回退为外包框时同样保留 `approximate = true`，不得将已经变换过的框再乘文字矩阵。
- 按基线、书写方向与字符所属行建立空间索引。先用包围盒过滤，再测试四点轮廓。严格命中不跨列、不吸附到邻页。在候选重叠处依次比较覆盖、到基线的距离、逻辑记录顺序，确保同一次投影稳定。
- 命中后将点投影到局部行内轴，按视觉方向取近侧插入点。RTL 逻辑前端可能在右侧，竖排可能在上方。双向交界、换行和重叠边可保留两种亲和性。不能确证方向时标记为近似，键盘移动优先保证逻辑前后字素。
- 若 `ffi` 的三个字符共用一个框，仍保留三个逻辑字素。没有可信内部停靠点时，指针只停在整组两端。键盘和搜索可定位内部字素，缺少精确 caret 时报告近似或 None。选中任意一部分只绘制一次整组轮廓，复制严格取所选字节。不能依据相同坐标删除字符。
- 若一个字素含多个不同框，如 e 和组合重音，保留每个实际轮廓，首尾只产生一对逻辑停靠点。相邻高亮仅在同一行、同方向、无明显间隙时合并。两栏之间和图片空洞处必须断开。

## 跨页复制与检索

`PdfCopyOptions.pageSeparator: String` 默认是一个 LF，可显式设为空串。范围跨页时先截起页尾段，再按顺序读完整中间页，最后截终页首段。每越过一次页边界插入一次分隔符，空页和页内原有换行均不省略。前页末和后页首是两个不同位置。举例，三页为 `甲乙`、空串和 `丙丁`，从第 0 页偏移 3 到第 2 页偏移 3 得到 `乙\n\n丙`。反向拖动得到相同复制结果。三个空页从首页起点到末页终点的 `doc.copy` 结果仍为 `\n\n`。UI 另行判断实际选择范围内是否有正文，见[视图的复制策略](06-viewer.md#copy)。

同步 reader 在读取前检查固定权限，UI 在异步交付前另行检查取消和权限。reader 累加长度前检查剩余预算。任何一页失败均丢弃本次累积内容。UI 中 `Ready("")` 与 `Unavailable` 的后果不同，后者必须保留剪贴板。

后续搜索先支持逐页精确字面匹配，返回命中的页内字节范围、扩至完整字素的显示范围和轮廓。支持大小写折叠、兼容分解或合并断行时，额外建立搜索串到原投影的映射。命中高亮经映射回到原页，复制始终取原投影。跨页查询、词典断词、OCR 和按结构树重建阅读顺序各自独立启用和验收。

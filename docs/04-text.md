# 04 · 文字、命中与选择

[← 阅读与渲染](03-reader.md) · [总览](../README.md) · [生成与排版 →](05-writer.md)

## 快照与查询

[阅读器](../src/scoop.pdf.reader/README.md)通过 `scoop.text.TextIndex` 共用字素、词段、UTF-8 与 UTF-16 边界。每页的 `characters` 保留原生序号、字节区间、映射标志和可用轮廓。`lines` 保留实际换行和由基线识别的软换行。`fragments` 提供几何和方向。命中、双向插入边、导航和检索共享这份快照，关闭文档后仍可查询。

### 几何与复杂度

`FPDFText_GetCharBox` 给出用户空间外包框。用 `FPDFText_GetMatrix` 的线性部分恢复两个轴，从外包框宽高反推边长。接近 45° 时方程可能不唯一。此时仅在相邻字符原点共线且投影误差足够小时借用步进估计，否则回退到外包框。所有结果仍标为近似。按四边形局部坐标判定命中。[字符投影](../src/scoop.pdf.reader/src/projection.scoop)先按 Unicode 强方向和数字类别定向，中性项才参考同一行相邻位置在行内轴上的投影。局部顺序不能还原任意双向或竖排原稿。

每页快照保存分层包围框，每个叶子最多 24 个轮廓。优先访问距离较近的子树，行、插入点和选区首片段用二分定位。所有字符完全重叠时查询仍可能退化。[密集页测试](../src/scoop.pdf.reader/tests/projection.scoop)逐一命中 36,000 个字符，核对 caret、选区轮廓和行起点。

## 先规定什么是原文

阅读端可提供的是**从当前 PDF 得到的逻辑文本投影**。源文档里的软换行、分栏、样式或公式可能已在输出时丢失。默认按 PDFium 文本页顺序提取，保留其对空格与行分隔的判断，记录生成字符和映射问题。可在打开时选择[多栏、竖排和可见性策略](reading-order.md)。顺序推断依据源页几何，视图缩放、滚动和附加旋转不改变逻辑顺序。多栏、叠印、隐藏 OCR 层和复杂双向内容有歧义时保留证据并报告限制。

同一投影用于复制、搜索、命中、语义节点和辅助访问。更换提取策略、重新打开文件、合入 OCR 结果或替换页内容，都要产生新的位置身份。只改变缩放、缓存、颜色或视口时旧端点继续有效。

## 位置与快照

| 公开类型或成员 | 不变量 |
| --- | --- |
| `PdfPosition` | 只读 `documentId: PdfDocumentId`、`pageIndex: Long`、`byteOffset: Long`、`affinity: PdfAffinity`。通过页快照构造，调用方不能伪造任意 UTF-8 端点。 |
| `PdfAffinity` | `Upstream / Downstream` 表示边界的前一段末侧或后一段始侧，与物理左右无关。 |
| `PdfRange(start, end)` | 同一文档内按页号、页内 UTF-8 偏移排序的半开区间。`PdfPosition.sameBoundary` 和 `PdfRange` 相等比较忽略亲和性，单独比较 `PdfPosition` 保留亲和性。`pdfRangeBetween(a, b)` 验证身份后排序，`isCollapsed` 表示两端处于同一逻辑边界。方向由 UI 的 anchor 与 cursor 保留。 |
| `PdfTextPage` | 文档身份、页号、`text: String`、字素边界、词段、行、几何片段、字符来源、诊断。完成复制后为不可变快照，脱离原生句柄。 |
| `PdfTextLine` | 页内 `[start,end)` 覆盖完整逻辑行，`[start,visibleEnd)` 不含终止分隔符。`hardBreak` 与 `direction` 标明硬换行和局部书写方向。行顺序连续覆盖全串。 |
| `PdfCharacter` | `nativeIndex / start / end / generated / mappingError / quad / origin / direction`。原生记录可以没有可用几何。 |
| `PdfTextFragment` | `start / end / lineIndex / quad / rtl / approximate / origin`。一个范围可有多个轮廓，一个轮廓也可由几个字素共享。 |
| `PdfTextStatus` | `Available / Empty / Partial`。无可见文字不一定没有可提取文字。部分映射附带诊断及相关区间。权限拒绝和原生失败不冒充 Empty。 |

`PdfTextPage` 的公开查询均只访问快照，绝不触发 I/O。

| 签名 | 行为 |
| --- | --- |
| `position(byteOffset: Long, affinity: PdfAffinity = PdfAffinity.Downstream): PdfPosition` | 要求扩展字素边界，包括页首、页尾。 |
| `hitTest(point: PdfPoint, mode: PdfHitMode = PdfHitMode.Strict): PdfPosition?` | Strict 在空洞、行间和无字页返回 None。Nearest 供已开始的拖选使用。 |
| `rangeAt(position: PdfPosition, unit: PdfTextUnit): PdfRange?` | `Grapheme / Word / Line`。词段包含标点和空白，行范围包含硬换行。空页返回 None。 |
| `lineIndex(p: PdfPosition): Long?` | 按字节边界与亲和性定位行，允许没有可绘制的插入边。无行时返回 None。 |
| `caret(position: PdfPosition): PdfCaret?`、`carets(position: PdfPosition): Array<PdfCaret>` | `start, end` 均为 P 点。单数入口返回主边或 None。双向交界或软换行两侧有不同位置时，复数入口按亲和性依次返回主边和次边。 |
| `move(position: PdfPosition, movement: PdfMovement, preferredX: Double? = None): PdfPosition?` | 逻辑移动支持字素、词段、行首尾和页首尾。物理左右按同行的插入边定位，上下在相邻行保持目标横坐标。跨页交给宿主。 |
| `quads(range: PdfRange): Array<PdfQuad>` | 与本页取交，返回选中的可见片段轮廓，共框片段只返回一次。可用于跨页范围。无交集和折叠选区返回空数组。 |
| `slice(range: PdfRange): String` | 限本页的有序区间，按原始 UTF-8 截取。跨页使用 `PdfDocument.copy`。 |
| `sourceRecords(range: PdfRange): Array<PdfCharacter>`、`rangeForCharacter(nativeIndex: Long): PdfRange` | 前者取回本页与范围相交的所有记录，后者把单条记录映射到完整字素。`diagnostics` 返回标记映射错误的记录。 |
| `search(query: String, options: PdfSearchOptions = PdfSearchOptions()): Array<PdfMatch>` | 在此快照内检索。结果同时保留精确来源与按字素对齐的显示范围。 |

## 从原生字符到字节边界

[PDFium 文本页接口](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdf_text.h)中，字符记录可能含生成的换行。`FPDFText_GetText` 的拷贝单位和缺失映射行为不能直接当作逐字符数组。另有[文本索引与字符索引换算](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdf_searchex.h)。原生索引仅用于来源查询和诊断，不能作为选区偏移直接传给上层。

1. 调用 `FPDFText_CountChars` 并校验错误和预算。按记录采集 `GetUnicode`、生成标记、映射错误、字符框、可用的基线原点与矩阵。保留记录序号。实验接口按锁定版头文件和能力位选择，不以存在某个函数名作为质量保证。
2. 逐记录建立 `NativeSpan → UTF-8 字节区间`。一个合法非 BMP 标量可占 4 个字节。若后端路径提供的是 UTF-16 单元，先严格组合代理对并保留两个来源。零值、非法标量和孤立代理单元转为 U+FFFD 并保留诊断。原生映射错误仍给出合法候选标量时，保留候选值并标记 `Partial`。读取字符属性失败则报 `TextFailure`。原生换行 CRLF 合为单个 LF，孤立 CR 转 LF。生成的空格与换行保留来源。默认不做 NFC、去重、合并空格或跨行去连字符。
3. 写入每个逻辑标量前检查字节预算并记录起点。完成后由 `TextIndex` 建立含终点的 UTF-8 和 UTF-16 边界表。`scoop.charset.graphemeBoundaries` 和 `wordBoundaries` 返回**标量下标**，必须通过此表转换成字节。使用与 UI 相同版本的[字素](https://github.com/scoop-lang/scoop-base-cones/blob/151c2248196a7ef5790cd40433bb9788330a51d84f6126f37c95fb919e4df7b3/src/scoop.charset/src/graphics.scoop)和[词段实现](https://github.com/scoop-lang/scoop-base-cones/blob/151c2248196a7ef5790cd40433bb9788330a51d84f6126f37c95fb919e4df7b3/src/scoop.charset/src/unicode.scoop)，用 [Unicode 分段测试](https://www.unicode.org/reports/tr29/)验收。
4. 建立双向表。一个原生序号能定位它贡献的全部字节和几何。一个逻辑范围能找回所有原生记录、合成分隔符及不确定项。字符顺序、绘制顺序、UTF-16 偏移和 UTF-8 字节四者永不互换。
5. 从行分隔和局部几何构建行表。仅有视觉换行时可产生相邻范围共享端点的两行，无需改写复制文本。某处既无可靠分隔也无足够几何时保留逻辑行，降低行导航能力。无字页不得靠重排空格制造可命中区域。

**算例。** 首行 `A中é` 的 e 是 U+0065，后接 U+0301。随后两条原生 CR、LF，再接 `B`。投影为 `A中é\nB`。UTF-8 标量边界为 `0,1,4,5,7,8,9`，可选择的字素边界为 `0,1,4,7,8,9`。两条换行记录都指向 `[7,8)`，`[4,7)` 一次选中完整组合字素。偏移 5 只能作为内部标量位置。

## 从轮廓到命中

- 先将字符框从 U 变换至 P。PDFium 的轴对齐包围盒不能反推出任意倾斜字形的精确四角。只在具备可信的局部度量、方向和变换时生成定向轮廓。首版回退为外包框时同样保留 `approximate = true`，不得将已经变换过的框再乘文字矩阵。
- 按基线、书写方向与字符所属行建立空间索引。先用包围盒过滤，再测试四点轮廓。严格命中不跨列、不吸附到邻页。在候选重叠处依次比较覆盖、到基线的距离、逻辑记录顺序，确保同一次投影稳定。
- 命中后将点投影到局部行内轴，按视觉方向取近侧插入点。RTL 逻辑前端可能在右侧，竖排可能在上方。双向交界、换行和重叠边可保留两种亲和性。不能确证方向时标记为近似，键盘移动优先保证逻辑前后字素。
- 若 `ffi` 的三个字符共用一个框，仍保留三个逻辑字素。没有可信内部停靠点时，指针只停在整组两端。键盘和搜索可定位内部字素，缺少精确 caret 时报告近似或 None。选中任意一部分只绘制一次整组轮廓，复制严格取所选字节。不能依据相同坐标删除字符。
- 若一个字素含多个不同框，如 e 和组合重音，保留每个实际轮廓，首尾只产生一对逻辑停靠点。当前按实际片段返回高亮。需要合并相邻高亮时，仅可合并同一行、同方向、无明显间隙的片段。两栏之间和图片空洞处必须断开。

## 跨页复制与检索

`PdfCopyOptions.pageSeparator: String` 默认是一个 LF，可显式设为空串。范围跨页时先截起页尾段，再按顺序读完整中间页，最后截终页首段。每越过一次页边界插入一次分隔符，空页和页内原有换行均不省略。前页末和后页首是两个不同位置。举例，三页为 `甲乙`、空串和 `丙丁`，从第 0 页偏移 3 到第 2 页偏移 3 得到 `乙\n\n丙`。反向拖动得到相同复制结果。三个空页从首页起点到末页终点的 `doc.copy` 结果仍为 `\n\n`。UI 另行判断实际选择范围内是否有正文，见[视图的复制策略](06-viewer.md#copy)。

同步 reader 在读取前检查固定权限，UI 在异步交付前另行检查取消和权限。reader 累加长度前检查剩余预算。任何一页失败均丢弃本次累积内容。UI 中 `Ready("")` 与 `Unavailable` 的后果不同，后者必须保留剪贴板。

<a id="search"></a>
### 原文、查询流和命中范围

[检索实现](../src/scoop.pdf.reader/src/search.scoop)默认精确区分大小写。可以在独立快照上执行 `page.search`，也可以调用 `doc.search` 逐页检索。文档检索复用 KMP 前缀表，换页时清空匹配进度。视图按页调度搜索，允许新输入、复制和可见页面任务先执行。

`PdfMatch.pageIndex` 标明页号。`start / end` 属于原投影，字面查询可命中字素内部的标量。`range` 向外对齐完整字素，`quads` 只覆盖该范围的可见几何。例如搜索上面的 U+0301 得到来源 `[5,7)`，显示范围为 `[4,7)`。复制始终读取原投影。

| `PdfSearchOptions` | 对临时查询流或结果的影响 |
| --- | --- |
| `ignoreCase`、`wholeWord` | Unicode 大小写折叠。整词要求原页首尾均为词段边界，不能只命中一次折叠展开的内部。 |
| `canonicalEquivalence`、`compatibility` | 按字素做 NFC，可先展开兼容字符。一次转换得到的多个标量都指向同一来源字素。相同来源区间只返回一次。 |
| `ignoreLineBreaks`、`joinHyphenatedWords` | 前者略去 LF，后者略去紧接 LF 的短横或软连字符及该 LF。后者支持 U+002D、U+2010、U+00AD，可能跨过语义断点。 |
| `allowOverlap` | 允许来源区间重叠。以上布尔选项默认关闭。 |
| `maxMatches`、`maxQuads`、`cancellation` | 默认 10,000 个结果和 1,000,000 个轮廓。命中达到上限后停止，轮廓超限时报错。可单独取消。 |

查询串最多 65,536 字节，展开后至多 65,536 个标量，单个需规范化的字素至多 65,536 字节。原查询为空或变换后为空都属于参数错误。跨页拼接查询、词典断词、OCR 和按结构树重建阅读顺序保留为独立的扩展与验收目标。

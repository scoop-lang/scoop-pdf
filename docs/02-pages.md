# 02 · 页面与坐标

[← 架构](01-architecture.md) · [总览](../README.md) · [阅读与渲染 →](03-reader.md)

## 当前实现

[页变换实现](../src/scoop.pdf.reader/src/geometry.scoop)覆盖固有旋转、非零裁剪框、用户附加旋转和单块像素区域。全页像素宽高各自最多 16,777,216，即使只请求一小块也先检查全页坐标能否由单精度变换区分。缓冲区按请求块计量。超限由上层选择较低采样档重试，reader 不会自行降低质量。`PdfPageSize.rasterBounds(scale, turn)` 可在枚举瓦片前探测该档。视图通过[整页网格](../src/scoop.pdf.ui/src/grid.scoop)和[采样规划](../src/scoop.pdf.ui/src/sampling.scoop)先核对单片与可见区预算，再请求 `renderTile`。

[原生回归用例](../src/scoop.pdf.reader/tests/geometry.scoop)在内存中构造带非零 CropBox 的 PDF，同时组合四种固有旋转与四种用户旋转，逐一回读红色标记。轮廓按各自文件的提取结果测试。不同文件方位可能改变 PDFium 的原生提取顺序。

## 公共值与页身份

签名采用 Scoop 类型记法。`T?` 表示 `Option<T>`，缺省为 `None`，值存在时用 `Some(value)`。页索引从 0 开始，使用 `Long`，显示页码和页标签另行处理。所有坐标为有限 `Double`，像素框为整数半开区间。输入验证发生在任何原生窄化和分配之前。

| 值 | 定义 |
| --- | --- |
| `PdfPageSize(width: Double, height: Double)` | 两个正值。生成页按 pt 计，72 pt 为一英寸。读取页按后端实际显示单位计，普通页采用相同的点尺度。 |
| `PdfMetadata` | `title / author / subject / keywords / creator` 均为 `String?`。值类型保留缺失和空串的区别，PDFium 读入时两者均为 None。只承诺这些描述字段，不承诺原样移植 XMP。 |
| `PdfDocumentId` | reader 每次打开分配的不透明身份。关闭后再打开相同字节也不相等。文件名、内存地址和缓存摘要都不能用作公开身份。 |
| `PdfPageInfo` | `documentId, index, mediaBox?, cropBox?, effectiveBox, intrinsicRotation, size`。原始框用 PDF 坐标，size 已反映有效框及固有旋转。通过 `pagePoint(x,y)` 与 `userPoint(point)` 互换坐标，`pixelBounds(request)` 求整页像素框。`diagnostics` 区分缺失、无效、部分裁剪及完全不相交的页框。 |
| `PdfBox(left, bottom, right, top)` | PDF 默认用户空间中的规范化框。缺失原始框返回 None。有效框取后端实际采用的结果。 |
| `PdfPoint(x,y) / PdfQuad(p0,p1,p2,p3)` | reader 页内显示位置和按轮廓相邻排列的四点。对外均在下文 P 空间。退化轮廓不得伪造宽度。 |
| `PdfTurn` | `R0 / R90 / R180 / R270`，顺时针四分之一转。文件固有方向与用户额外旋转分别保存。 |

PDF 中的比例声明可能改变物理单位。首版只保证文字与渲染同坐标，不对未识别的 `UserUnit` 做物理测量或打印尺寸保证。优先用后端报告的显示宽高校准几何，不把非零页框原点当作零点，也不擅自二次应用倍率。

## 一页只有一份坐标约定

| 空间 | 原点与单位 | 用途 |
| --- | --- | --- |
| U · PDF 用户空间 | 横轴向右、纵轴向上，框左下可能为负 | 原生字符几何、页框、将来的链接和批注 |
| P · 页内显示空间 | 有效页框的显示左上，向右向下，已计入文件旋转 | 文字快照、命中、轮廓、页内锚点 |
| V · 交互区域 | `InputArea` 的本地逻辑单位，向右向下 | 指针、选区帧、滚动与可访问几何 |
| D · 整页像素格 | 额外旋转后的显示左上，整数为像素边界 | 渲染尺度、瓦片分割和裁边 |
| T · 瓦片缓冲区 | 当前瓦片含外扩部分的左上角像素 | 原生输出、行距和纹理上传 |

生成器的页画布直接以左上为原点、向下为正，调用方用 pt 放置内容。SkPDF 处理 PDF 文件内部的纵轴变换。阅读端的 U 到 P 变换不能插入生成端。

<a id="mapping"></a>
## 从 PDF 坐标到显示坐标

设有效框为 `[L,B,R,T]`，令 `w = R-L`、`h = T-B`、`u = x-L`、`v = T-y`。先将四角按下表旋转。若后端报告尺寸与结果不同，再按两个方向的报告尺寸与计算尺寸之比校准。有效框或尺寸非有限、非正以及变换不可逆时报告页错误。

| 固有旋转 | 未校准的 P 坐标 | 输出尺寸 |
| --- | --- | --- |
| 0° | `(u, v)` | `(w,h)` |
| 90° | `(h-v, u)` | `(h,w)` |
| 180° | `(w-u, h-v)` | `(w,h)` |
| 270° | `(v, w-u)` | `(h,w)` |

原生框可用 [FPDF_GetPageBoundingBox](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdfview.h)、[媒体框与裁剪框查询](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdf_transformpage.h)和 [FPDFPage_GetRotation](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/public/fpdf_edit.h)交叉检查。框缺省、越界、完全不相交时，记录后端采用的有效框与诊断。仅有原始字典值不足以自行裁剪第二次。

对额外旋转 `Q`，以 P 的尺寸为输入再用同一旋转表，跳过纵轴翻转。令页面在交互区域的左上角为 `origin`，可用 `页面布局原点 − 滚动偏移` 得到。设 `z` 是每页单位的逻辑长度，`s` 是每页单位的物理像素数。

```text
V = translate(origin) · scale(z) · Q · P
D = scale(s) · Q · P
T = D - tileOrigin
P = inverse(pageToView) · V
```

式中列向量从右向左应用。在 [scoop.graphics.Transform](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics/src/geometry/values.scoop) 中写成 `turn.then(scale).then(translation)`，`then` 先应用接收者。滚动已由父场景应用时，传入同一局部坐标内的实际原点，不能再次扣减。缩放锚定用旧逆矩阵取得指针下的 P，再求新原点使该 P 仍落在同一 V。

无窗口宿主用 `page.placement(scale, turn, origin)` 取得 `PdfPageTransform`，调用 `map`、`inverse` 转换点。视图的 `PdfPagePlacement` 使用 `scoop.graphics.Transform` 表达同一变换。`page.pagePoint` 只在从 U 进入 P 时调用。

通常 `s = z × deviceScale`。缓存可以把 s 量化到邻近档位，V 仍使用精确的 z。命中从 V 直接逆变换到 P，不能通过取整后的像素或低分辨率预览反推。四边形逐点变换，包围盒只用于粗筛和只接受矩形的接口。

## 瓦片的矩阵与边界

PDFium 当前 [FPDF_RenderPageBitmapWithMatrix 实现](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/fpdfsdk/fpdf_view.cpp) 先取页面的 [GetDisplayMatrix](https://pdfium.googlesource.com/pdfium/+/2be387ab2df44893ceeafda0a692c20c48bad941/core/fpdfapi/page/cpdf_page.cpp)，再拼接调用方矩阵。传入 **P 到 T** 的部分。不能再把 U 到 P 的翻转和文件旋转拼进去。字符几何来自 U，须在 reader 内转换一次。这一行为在每次变更 PDFium 版本时用下方样例锁定。

1. 在 D 中量化一次整页范围 `[0,ceil(width×s)) × [0,ceil(height×s))`。宽高已经过 Q。以同一全局网格切分瓦片，先按半开范围求交。不要分别舍入每块逻辑宽度。
2. 可见核心为 `core`，为滤波和边缘抗锯齿按需扩到 `buffer`，并和整页格相交。矩阵平移用 **buffer** 原点，裁剪框是瓦片本地 `[0,width) × [0,height)`。
3. 回贴时源矩形为 `core − buffer.origin`。用 `z/s` 还原目标矩形，最终裁到准确页框。外扩部分不能重复叠色。整页与分片路径共用同一尺度和原点。
4. 同一页面高倍率下，若原生浮点矩阵已无法分辨所需像素精度，拒绝该档并报告限制。优先降低采样尺度，保持 V 和逻辑选区不变。内容依赖超出外扩范围时，增加合并区域或在预算内回退整页，不能承诺固定外扩适用于所有 PDF。

`doc.render(index, request)` 只返回请求区。`doc.renderTile(index, request, outset = 2)` 先计算含边缘像素的矩形，`tile.core` 和 `tile.raster.region` 都使用 D 坐标，`tile.source` 使用 T 坐标。视图以 `Image.region` 只回贴核心。当前没有根据滤镜类型自动合并瓦片的检测机制，宿主可以显式请求更大的 `outset` 或整页。

<a id="example"></a>
## 手算一例

原页 `300 × 180`，有效框 `[10,20,290,170]`，文件顺时针 90°。红色图片内的 U 点 `(60,60)` 换算为 `u=50, v=110`，故 P 为 `(40,50)`，显示页尺寸 `150 × 280`。

- 附加旋转为零，`origin=(20,30)`，`z=1.25`，则 V 为 `(70,92.5)`。逆变换恢复 `(40,50)`。
- 按 `s=2` 渲染，整页 `300 × 560`，红点在 D 的 `(80,100)`。取左上角 `(64,64)` 的 `64 × 64` 瓦片，无外扩时 T 为 `(16,36)`。
- 若向四周外扩 2 像素且未碰边，缓冲区原点变为 `(62,62)`，T 变为 `(18,38)`。源矩形从 `(2,2)` 开始取，最终高亮与点击位置不变。

[四种方向的真实回读记录](07-validation.md#tiles)使用同一个红点。

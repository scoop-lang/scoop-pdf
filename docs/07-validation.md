# 07 · 实测与验收

[← 视图与运行时](06-viewer.md) · [总览](../README.md) · [实施与发布 →](08-roadmap.md)

## 阅读、生成与视图的原始验收基线

以下版本号和实验数据对应首次交付。后续新增的静态 SDK、远程阅读、编辑和签名见[静态复核](review-static.md)。[预览应用验收](preview.md)覆盖实际桌面操作。

[公共值](../src/scoop.pdf/tests)、[阅读器](../src/scoop.pdf.reader/tests)、[写入器](../src/scoop.pdf.writer/tests)、[视图](../src/scoop.pdf.ui/tests)和[排版导出](../src/scoop.pdf.layout/tests)分别验证公开接口。下表将静态审查、可复跑的用例和仍需单独举证的目标分开。编号对应下方[验收矩阵](#matrix)。

| 编号 | 当前实现与核验路径 | 仍须独立确认 |
| --- | --- | --- |
| P01–05 | [输入与权限](../src/scoop.pdf.reader/tests/input.scoop)、[所有权](review-io.md)、[旋转裁剪](../src/scoop.pdf.reader/tests/geometry.scoop)、[瓦片与限额](../src/scoop.pdf.reader/tests/resources.scoop)覆盖口令、权限、短读、线程、16 种旋转组合、行距与外扩。 | 原生调用中的取消只能在返回后生效。透明组、复杂滤镜与跨瓦片字形仍需逐文件对比。 |
| P06–09 | [文字投影](../src/scoop.pdf.reader/tests/projection.scoop)、[导航](../src/scoop.pdf.reader/tests/nav.scoop)、[检索](../src/scoop.pdf.reader/tests/search.scoop)以及[选区](../src/scoop.pdf.ui/tests/selection.scoop)核对来源、共享连字、空文字区间、组合字素、方向、折叠和检索预算。 | 复杂多栏、竖排和隐藏 OCR 层的原始阅读顺序不能单凭几何确定。 |
| P10–12、P19 | [视图审查](review-viewer.md)沿帧、选择、异步读取、键盘、手势和语义节点检查。另有[桌面窗口自检](../examples/viewer)，在接受场景后切换选区和页面变换。 | 丢帧和长时间延迟、真实触摸、系统剪贴板与辅助技术、长文档的原生句柄和内存回收要按目标实测。 |
| P13–17 | [写入审查](review-io.md)覆盖借用、失败、元数据、图像压缩、结构与来源。[高级排版审查](review-layout.md)和[片段导出测试](../src/scoop.pdf.layout/tests/layout.scoop)覆盖跨栏回退、分色连字、注音及公式。 | 通用输出流失败可能留下已写出的前缀。不同提取器对结构和来源解释各异，仍需按产物独立验证。 |
| P18、P20 | [联合示例](../examples/roundtrip)从公开接口导出再读入，另有 [MuPDF 验证脚本](../examples/roundtrip/verify.py)。[读写审查](review-io.md)记录运行库、版本锁和构建产物。 | 每个目标需独立的消费、联合链接和运行证据。registry 空缓存与离线复跑以实际发布的版本为准。 |

本机核验使用 macOS ARM64、Scoop 0.1.9 与固定 PDFium 162.0.8230.0。对应源码修订 `08c6b19` 的三组 release 测试均通过，包括阅读器 32 项、写入器 21 项、视图 22 项。另行生成的双页输出用 PDFium 与系统 PDFKit 分别回读，核对页尺寸、文字、路径和图像色块。运行方法见[仓库首页](../README.md)。

<a id="observed"></a>
## 已运行的外部实验

本节数据来自两个已有的 Skia 输出文件，验证后端和设计假设。这些实验早于原生桥和控件，作为回归基线保留。

在 macOS 27.3 ARM64 上用 `pypdfium2 5.16.0` 携带的 PDFium `161.0.8216.0@sourcebuild-toolchained`、系统 PDFKit 和 PyMuPDF 1.28.0 分别回读。另用 Poppler 26.11.0 在 96 dpi 渲染并查看四页。PDFium 来自临时测试依赖，与 `scoop-ui-support v0.2.0` 实际交付的 162.0.8230.0 分开验证。

| 文件与页 | PDFium | PDFKit | MuPDF |
| --- | --- | --- | --- |
| [普通双页](fixtures/registry-text-output.pdf) · 1 | `First office 是` | `First office 是` | `First office 是` |
| 普通双页 · 2 | `Second e\u0301` | `Second \u00E9` | `Second e\u0301` |
| [分色连字](fixtures/office-split-color.pdf) · 1 | `office` | `office` | `office` |
| 分色连字 · 2 | `office` | `offiffice` | `offi\nffice` |

表中 `\u0301` 是组合重音，`\u00E9` 是预组合字符，`\n` 为换行。MuPDF 列去掉页尾空白，保留内部换行。普通双页第二页在 NFC 下相等，原始字节不同。只对“显示文本等价”指标使用 NFC，不得把 NFC 后的索引用回原文。分色第二页在三个提取器上不一致，归一化不能修正重复文字。

- 普通双页从 [UI 双页样例](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics.text/tests-cones/output/tests/output.scoop) 验证工程导出，使用官方 `scoop.graphics 0.1.7` 和 `scoop.graphics.text 0.1.7`。两页分别为 `300 × 180` 和 `350 × 180`。文字仅含对应行，第三行 `Hidden` 不出现。每页有一条黑色路径和一张红色图片。MuPDF 在 72 dpi 的 `(25,96)` 读到黑色，`(60,120)` 读到红色。
- PDFium 第一页返回 14 条字符记录。`office` 中的 `ffi` 对应序号 7、8、9，三次 `GetCharBox` 都得到同一 U 框，约为 `[70.74,138.94,84.15,152.81]`。第二页 `e` 和重音符号各有不同的字符框，却只能作为一个可选字素。这两组事实排除了“一框一个字符”的数据模型。
- 分色样例用同一双页输出桥和固定 Roboto 字体，字号 32，布局宽 250，在 `(15,15)` 使用 `WithSource` 绘制。第一页统一黑色，第二页先追加 `of`，再用蓝色样式追加 `fice`，分界落在连字内。Poppler 显示两页均为一个完整的 `office`。只测试 PDFium 会漏掉另一部分阅读器的重复文本。

### 复测文字与边界

在仓库根目录使用隔离的 Python 环境。此命令只读随附样本，不创建新 PDF。PDFKit 可参照[现有双页检查](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/.github/scripts/check_text_output.swift)读取 `page.string` 和 `unicodeScalars`，分色页需单独记录字符串，不要套用普通双页的预期断言。

```sh
uv run --no-project --with pypdfium2==5.16.0 --with pymupdf==1.28.0 python - <<'PY'
from pathlib import Path
import pymupdf
import pypdfium2 as pdf

for file in sorted(Path("docs/fixtures").glob("*.pdf")):
    with pdf.PdfDocument(file) as doc, pymupdf.open(file) as other:
        for i in range(len(doc)):
            page = doc[i]
            text = page.get_textpage()
            try:
                count = text.count_chars()
                print(file.name, i, count, ascii(text.get_text_range(0, count)),
                      ascii(other[i].get_text().strip()))
                if file.stem == "registry-text-output" and i == 0:
                    boxes = [text.get_charbox(j) for j in (7, 8, 9)]
                    print(boxes)
                    assert boxes[0] == boxes[1] == boxes[2]
            finally:
                text.close()
                page.close()
PY
```

<a id="tiles"></a>
## 已运行的裁剪与瓦片实验

每个方向从普通双页的第 0 页重新打开，仅在内存里设 `CropBox = (10,20,290,170)` 和文件旋转。按 `2 px/单位` 绘制，白底，`FPDFBitmap_BGRA`，每行多留 16 字节。比较红点所在 `64 × 64` 瓦片与整页对应行的有效像素。测试未使用额外视图旋转。

| 文件旋转 | 整页像素 | 红点 D | 瓦片原点 | 瓦片内 T | BGRA | 与整页切片比较 |
| --- | --- | --- | --- | --- | --- | --- |
| 0° | 560 × 300 | (100,220) | (64,192) | (36,28) | 00 00 FF FF | 相等 |
| 90° | 300 × 560 | (80,100) | (64,64) | (16,36) | 00 00 FF FF | 相等 |
| 180° | 560 × 300 | (460,80) | (448,64) | (12,16) | 00 00 FF FF | 相等 |
| 270° | 300 × 560 | (220,460) | (192,448) | (28,12) | 00 00 FF FF | 相等 |

[复测脚本](fixtures/README.md)使用 `FPDF_RenderPageBitmapWithMatrix`，整页参数为 `FS_MATRIX(2,0,0,2,0,0)`，瓦片将最后两项改为负的瓦片原点，裁剪用本地 `FS_RECTF(0,0,64,64)`。抽取每行开头的 `width × 4` 字节拼接比较。此样例只覆盖该区域，复杂透明组、跨瓦片文字边缘和滤镜需另测。

**特别观察。** 对同一页在内存改变文件旋转属性后，180° 时 PDFium 提取到 `是 First office `，共 15 条记录，其中序号 1 是生成的空格。其他三个方向取到 `First office 是`，共 14 条。取消裁剪后仍能复现。四次字母 F 的 U 框一致。用户旋转必须通过附加变换完成，不能修改文档的旋转属性再提取文字。此处记录的是本样本、本版本的行为。

<a id="matrix"></a>
## 验收矩阵

下表是长期验收目标，单个测试通过不能推断该行所有场景均已覆盖。

| 编号 | 输入或操作 | 必须观察到的结果 |
| --- | --- | --- |
| P01 | 空输入、截断文件、密码缺失、页号越界、合法无字扫描页 | 打开错误、参数错误和 Empty 可区分。无字页能渲染，不循环请求几何。 |
| P02 | 多文档交错打开、错线程调用、重复关闭、页加载中取消 | 没有并发 PDFium 调用，子句柄先于文档释放，输入释放最晚。脱离的值仍可使用。 |
| P03 | 负原点、不等宽高、四种固有与附加旋转的 16 种组合 | 页面角点与内部点用正逆变换往返，常规尺度误差 ≤ 0.01 页单位。两次翻转或两次旋转必被检测。 |
| P04 | 带行距的位图、右下不足一瓦片、外扩和非整数缩放 | 不读取填充，红蓝通道正确，边缘无漏列或叠色。固定后端简单色块逐像素相等。 |
| P05 | 渲染限额恰达边界、超一字节、整数乘法溢出、不可逆矩阵 | 恰好达到限额可成功。超限、溢出或无效变换在分配或调用前被拒绝。小瓦片不分配整页。 |
| P06 | `A中é`、CRLF、B，以及非 BMP 字符、ZWJ 序列 | 通过[手算索引](04-text.md)及 UTF-16 往返。不能在组合字素中停靠，代理对无截断。 |
| P07 | 共享同一框的 `ffi`，用字素位置选第二个 f，启用搜索后再检索 | 只复制一个 f，只高亮一次共享轮廓。命中位置稳定。 |
| P08 | 两栏、RTL 混排、竖排、斜文字与空白 | 严格点击空洞无命中。局部方向与高亮正确，不能精确定位时有精度标记。 |
| P09 | 三页 `甲乙`、空页、`丙丁`，中间页被淘汰，另测三个空页 | 从第 0 页字节 3 到第 2 页字节 3，两向选择均复制 `乙\n\n丙`。未加载不能视为空。全空时 reader 保留分隔符，视图不改剪贴板。 |
| P10 | 拖动遇到 Pending，下一帧丢弃，再接受新帧 | 首次不移动端点，只有接受的新帧驱动重试。每份帧引用恰释放一次。 |
| P11 | 异步复制期间改选、关闭、权限变化，另测同步回调 | 迟到结果不覆盖用户剪贴板。正常请求只发布一次。失败与不可用不清空原内容。 |
| P12 | 语义分片、屏幕旋转、跨页选区、禁止提取 | 语义边界合法，变换只应用一次，受限节点无正文与动作泄露。 |
| P13 | 页回调抛错、嵌套页、保存过期 Canvas、输出流写满 | 不交付半成品，过期借用被拒绝。原异常不被清理异常掩盖。 |
| P14 | 重制普通双页，回读页尺寸、文字、路径和图片 | 只含预期两行。独立引擎能提取和渲染。图像相似不能替代文字断言。 |
| P15 | 分色连字、合成省略、注音、缺失映射、行内公式 | 外观与逻辑文本分别记录差异。严谨语义输出不可重复发射同一来源。 |
| P16 | 同宽换页、超高行、绕图回退与换栏 | 不无限生成空页。`scoop-text` 贯穿样例回退到偏移 24，下一行到 36，消费区间无遗漏或重复。 |
| P17 | 透明位图与不透明照片分别选择默认和 JPEG 质量 85 | 检查颜色、透明度和图像过滤方式。适用照片可见 DCT 编码。分别核对文字可提取、路径仍是矢量对象。 |
| P18 | 同时链接阅读、生成、UI 和字体库，另建两个单向消费工程 | 联合调用成功。只生成时无 PDFium，纯 reader 无 UI 的 Skia。每个目标核对组件、ABI 与许可。 |
| P19 | 长文档连续翻页、缩放和换文档，人工延迟旧任务 | 活动帧不引用已释放资源，旧画面不能覆盖新文档。任务停止后原生句柄数回到基线。 |
| P20 | 从空缓存拉取 registry 包，离线再跑已缓存用例 | 清单与目标匹配，普通应用无需 GN、Ninja 或 PDFium 源码。 |

## 基准与结果保留

使用 1 页矢量图、100 页中英混排、1000 页不同尺寸、单页高分辨率扫描图四组固定输入。记录硬件、目标、字体摘要、PDFium 与 Skia 版本、有效限额、冷启动与热缓存。分别测首次可见像素、首个可命中字素、单页文本提取、连续滚动帧耗时、复制等待、峰值内存、缓存回收和输出大小。至少 30 次，报告 P50 与 P95。先建立每个目标的基线，再制定性能阈值。

正确性优先。每次差异保留源文件摘要、页面参数、渲染图、字节范围、原生记录和诊断。公开回归集只用可分发样本，用户文档默认不写入日志或测试夹具。

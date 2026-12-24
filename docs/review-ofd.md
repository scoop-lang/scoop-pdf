# OFD 首版实现复核

目标是让现有 PDF 阅读器显示 OFD 的可见页面。格式参考 [GB/T 33190-2016 电子文件存储与交换格式 版式文档](https://openstd.samr.gov.cn/bzgk/std/newGbInfo?hcno=3AF6682D939116B6F5EED53D01A9DB5D)。首版只覆盖[列明的外观子集](../src/scoop.office.ofd/README.md)。

## 代码路径

1. [输入与输出](../src/scoop.office.ofd/src/document.scoop)让 `ZipArchive` 处理压缩方法、长度和校验。默认不设额外的字节上限。三个输入重载向 ZIP 读取器传递同一组调用方选项，三个输出入口复用同一份 PDF 写入选项。完整读完归档后才解析入口，条目的存放顺序不影响文档顺序。归档读取器和内部打开的文件在当前调用结束时释放。输出复用 writer 的三个事务入口。只把 `scoop.pdf.reader` 用作测试依赖。
2. [部件查找](../src/scoop.office.ofd/src/parts.scoop)按引用文件的目录解析相对路径，绝对路径从包根起算。拒绝越过包根的路径，不访问外部文件或网络。精确键优先。对大小写有出入的生成器，只接受唯一的 ASCII 大小写候选。XML 按局部名匹配，签名、附件等入口不参与渲染。
3. [文档与资源](../src/scoop.office.ofd/src/render.scoop)按文档体建立字体副本和公共资源表，每次绘制页面或模板都建立局部资源表。页面声明可以遮盖公共 ID，模板和相邻页面互不覆盖。模板不递归展开，绘制参数的相对引用至多回溯 16 层。
4. [绘制](../src/scoop.office.ofd/src/paint.scoop)先将毫米换算为 PDF 点并减去物理框原点。对象先在父坐标下按边界裁剪，再平移、应用 CTM。图像有变换时从单位正方形映射，避免重复乘上宽高。每个对象和文字基线变换均配对保存和恢复画布，即使中途抛出异常，后续对象的状态也不受影响。
5. [文字](../src/scoop.office.ofd/src/text.scoop)将 OFD 的基线绘制点减去布局的 alphabeticBaseline，调用 `PdfPageWriter.drawText` 保留源文字信息。重复间距按消费量展开，声明很大的重复次数不会预先分配相同长度的数组。字体注册失败可以退回系统或调用方提供的字体。
6. 未知对象、损坏路径和图像解码失败在单个对象内处理。路径完整解析后才绘制，避免部分轮廓盖住后面的内容。没有可读页面时不输出空白占位文件。PDF writer 的文档错误、调用方回调异常和输出端 I/O 错误继续传递。

## 验收

[包内样例](../src/scoop.office.ofd/tests/conversion.scoop)用 ZIP 组装具有非零原点、不同页宽、背景模板、局部同名图片和嵌入字体的两页文档。未知对象、损坏图片和截断路径排在文字前面，验证后续内容可读。检查最终 PDF 的页面大小、像素、文字和输出字节数。[文件路径检查](../src/scoop.office.ofd/platform/test/files.scoop)还覆盖拒绝覆盖时保留已有目标。

另外用 [OFDRW 的 reader 样例](https://github.com/ofdrw/ofdrw/tree/master/ofdrw-reader/src/test/resources)中的 helloworld、helloworld_with_pageblock、multiKeywordInTextCode、template_case_mismatch、path_unstd 和 [converter 样例](https://github.com/ofdrw/ofdrw/tree/master/ofdrw-converter/src/test/resources)中的 draw_param_ref、testPathFillOpacity 做兼容性抽查。第三方样例只用于本地验证。

# 编辑已有 PDF

## 会话和提交

[PdfEditor](../src/scoop.pdf.reader/src/edit.scoop) 管理一份独立的可编辑文档。调用 `editPdf(bytes, options)` 会私有复制输入。`newPdfEditor()` 创建空白文档，保存前至少插入一页。原生桌面和移动目标还提供 [editPdfFile 和 saveFile](../src/scoop.pdf.reader/platform/native/edit_file.scoop)。文件读取在打开函数返回前结束，允许随后替换原路径。

```scoop
import scoop.pdf.*
import scoop.pdf.reader.*

public fun revise(bytes: Array<Byte>): Array<Byte> = editPdf(bytes).use { editor ->
    editor.rotatePage(0L, PdfTurn.R90)
    editor.addNote(0L, PdfBox(40.0, 80.0, 60.0, 100.0), "请看此处")
    editor.save(PdfSaveMode.Incremental)
}
```

会话只允许创建线程访问，`close` 幂等且不保存。多个文档可以独立存在，所有 PDFium 调用共用一把锁。页、内容对象、表单与批注的查询结果独立于文档生命周期。页号和对象号从零开始，页面内容流对象按绘制顺序编号，批注和控件共用当前页面的原始批注编号。修改后重新查询编号。返回的 `PdfFormField.index` 可以直接传给填表函数，不能用它在过滤后的字段数组里取元素。

所有编辑坐标采用**未旋转的 PDF 用户空间**，单位为点。要从窗口位置反推批注位置，先逆掉滚动、缩放和用户旋转，再调用 `PdfPageInfo.userPoint` 逆掉裁剪和固有旋转。文本四边形的四个角都要单独换算。

## 页面组织与引用

[页面操作](../src/scoop.pdf.reader/src/edit_pages.scoop)的 `movePages(indices, destination)` 先抽出互异的页面，再按给定顺序插到剩余列表的指定位置。`reorderPages` 要求完整排列。`rotatePage` 相对已有方向顺时针旋转。`insertBlankPage`、`removePage` 可用于插页和删页。

```scoop
public fun assemble(source: Array<Byte>, cover: Array<Byte>): Array<Byte> =
    newPdfEditor().use { editor ->
        editor.merge(cover)
        editor.importPages(source, [2L, 0L, 2L], editor.pageCount)
        editor.save()
    }
```

- `importPages` 接受另一个编辑器或字节数组。`copyPages` 复制当前文档的页面。`extractPages` 生成独立文件，`split(at)` 返回切分点两边的 `before` 和 `after`，原文均保持不变。加密输入的密码只用于解锁该输入。提取或新建的结果没有源文档的加密，调用者必须有提取权限。
- 导入提前分配选中页面，将本地链接和书签中的页号、命名目的地解析为新文档里的显式页面引用。对重复选取的页面，自引用指向当前副本，其他页指向首个副本。原文档内重排保留页面身份，删除目标页时清除失效跳转。导入时裁掉没有可达目标或子节点的书签，保留书签层级、标题和缩放位置。
- 有控件的页面会携带相应 AcroForm 字段和外观资源。跨页分组仅保留导入的控件。同名根字段自动加序号，重复复制后能各自独立填写。不会迁移原签名、脚本、文档级打开动作、提交动作或任意目录扩展。合并不会将多份原文的标记结构树合成一个新的无障碍阅读顺序。
- 页面和字段引用的处理位于静态 PDFium 包内的 `vendor/pdfium/extensions/import.cpp`。该扩展使用固定版本 PDFium 自己的对象解析器，公开到 reader 的只有 `scoop_pdfium_prepare_page_change` 和 `scoop_pdfium_import_pages` 两个 C 入口。

## 可编辑内容与批注

[内容对象](../src/scoop.pdf.reader/src/edit_objects.scoop)可以用 `objects(page)` 查看。每条记录包含对象种类、可用的包围框与矩阵。文字包含内容和字号，路径包含局部几何和样式，图像包含像素尺寸。`imageData` 读取原始或已过 PDF 过滤器的图像流，独立的蒙版和页面变换仍由渲染器处理。

- `addText` 以基线原点放置文字。默认字体为 Helvetica，其他字符应传入覆盖所需字形的 TrueType 字节。`replaceText` 默认沿用原字体，允许提供替换字体。原字体子集可能缺字。提交前回读同一对象，若后端省略字符或无法精确还原，返回 `Unsupported`。单个内容对象的文字编辑不会重新排版相邻对象或整段文本。
- `addImage` 与 `replaceImage` 使用非预乘 BGRA8 行数据，可以有额外行尾填充。替换创建独立图像资源，避免连带改写引用同一图像的其他页面。`addPath` 与 `replacePath` 接受移动、直线、三次曲线和闭合指令，支持填充、描边、宽度及奇偶填充。
- `transformObject` 叠加变换，`setObjectMatrix` 更换矩阵。`setObjectColor` 改变已有文字或路径的填充色或描边色。`removeObject` 删除内容对象。共享 Form XObject 以整体对象变换。PDFium 的流生成器无法保留着色对象时，拒绝重写含此类对象的页面。删除内容不能替代安全涂销，尤其是增量文件仍然保存完整旧版本。
- [批注](../src/scoop.pdf.reader/src/edit_annotations.scoop)支持便笺、自由文本、矩形、椭圆、高亮、下划线、波浪线、删除线与多笔墨迹。使用 `annotations(page)` 读回文字、作者、可用颜色、标记四边形和笔迹。`setAnnotationText`、`setAnnotationAuthor`、`setAnnotationColor`、`setAnnotationBox` 和 `removeAnnotation` 分别处理文字、作者、颜色、移动缩放及删除。文字标记沿轮廓依次传入左上、右上、右下、左下四点。批注本体保存标准 QuadPoints 或 InkList，正常外观流由同一几何生成，避免斜向高亮变成矩形。

## 填写表单

[字段 API](../src/scoop.pdf.reader/src/edit_forms.scoop) 把同一字段上的多个控件分别返回。单选组各按钮的 `name` 相同，`index` 不同。`options` 用于显示，`selected` 为选中项的零基索引。下拉框的 `value` 可能是与可见标签不同的导出值。

```scoop
public fun fill(bytes: Array<Byte>): Array<Byte> = editPdf(bytes).use { editor ->
    for (field in editor.fields(0L)) {
        if (field.name == "name" && !field.readOnly) {
            editor.setFieldText(0L, field.index, "Sam")
        }
    }
    editor.save()
}
```

文本域和可编辑下拉框使用 `setFieldText`，PDFium 将多行值的换行规范成 CRLF。使用 `setFieldChecked` 勾选复选框或选择单选按钮。切换单选组选中项时直接选中另一个控制项。`selectOptions` 一次替换整个选项集合，只有多选列表接受空选或多项。修改通过 PDFium 的控件焦点和提交路径完成，保存后仍是可继续填写的表单。打开和修改不会执行文档脚本。XFA、运行按钮脚本和自动计算公式不属于该无脚本 AcroForm 会话。签名域交给签名模块处理。渲染时设置 `PdfRenderRequest(1.0, annotations = true)` 可以看到控件和批注。

## 权限、限额和保存方式

文件权限、已有认证签名的修改约束和 `PdfEditPermissions` 共同限制内容修改、页面组织、批注、填表和提取。原始输入、页数、图像像素与内存、文字、集合和输出分别受限。限制针对公开输入和结果，PDFium 自身解析复杂文档时仍会有中间分配。

`save()` 默认完整重写。对已签文档需要保留原字节时，应选择 `PdfSaveMode.Incremental`。只有当保存结果以全部输入字节为严格前缀，才返回增量输出。前缀不变不能保证后续修改符合特定签名策略。每次保存都相对于打开会话时的原输入。要保留多次独立修订的完整链条，应以最近一次输出重新打开会话。文件保存通过同目录临时文件写入和同步，再移到目标路径。

无效参数和权限错误在修改前报告。后端开始写入后若失败且无法确定回滚，会话拒绝其余操作，包括保存。调用方应关闭并从最后一次成功的快照重新打开。预览应用可以把一次成功保存作为撤销边界。

## 静态复核记录

| 检查路径 | 审查结论与修正 |
| --- | --- |
| [会话与保存](../src/scoop.pdf.reader/native/edit.cpp) | 输入内存在文档关闭后释放。打开失败清理已创建的对象。新文档没有 parser，直接读取 PDFium 权限会得到零，已为新文档单独初始化权限。保存回调不传播 C++ 异常，按剩余预算检查块大小。 |
| [页组织](../src/scoop.pdf.reader/native/edit_pages.cpp)与原生导入扩展 | 缩窄索引前校验范围与重复项，导入前分配所有目标页。审查发现通用引用更新会忽略深层 Parent、First、Prev 键，扩展现按对象号追踪资源，先登记再递归改写。单选组的 Kids 与 Opt 按来源顺序裁剪。 |
| [内容流](../src/scoop.pdf.reader/native/edit_objects.cpp) | PDFium 插入接口即便失败也会取得对象所有权，移除只有成功才交出所有权。新对象插到旧对象之前再删除旧对象，保留层次位置。重新生成内容流前校验文字，失败时丢弃临时页面。 |
| [批注](../src/scoop.pdf.reader/native/edit_annotations.cpp) | 受锁或只读的批注拒绝相应修改。控件不走普通批注删除路径。修改几何同步更新底层点集和正常外观。外观流只写入已验证的数值和固定图形指令。 |
| [表单](../src/scoop.pdf.reader/native/edit_forms.cpp) | 表单回调表和页面均比表单环境存活更久。先提交焦点再回读，防止字段长度限制静默截断。四级旋转下控件绘制共用渲染器的瓦片偏移。 |

[回归样本](../src/scoop.pdf.reader/tests/edit-fields.pdf) 是一份手工构造的单页 AcroForm，包含文本、只读域、多行域、复选框、单选组、多选和显示标签不同于导出值的下拉框。[操作回归](../src/scoop.pdf.reader/tests/edit.scoop)在保存后重开核对数据、页面引用及几何。[文件回归](../src/scoop.pdf.reader/tests/edit_file.scoop)额外核对源文件变化、替换和写入失败。

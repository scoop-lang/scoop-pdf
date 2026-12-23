# 验收样本

这两份文件由 Scoop UI 的测试内容和 Skia PDF 后端产生。用于复核[阅读与生成的兼容性](../07-validation.md)，不含用户文档。初次实现时先固定输入文件，另将新生成文件放在测试输出目录。生成器版本、字体子集顺序或元数据变化都可能改变文件摘要，回归验收比较页面、几何、文字与像素。

| 固定输入 | 内容 | SHA-256 |
| --- | --- | --- |
| [registry-text-output.pdf](registry-text-output.pdf) | 两种页宽、带连字的英文、中文、组合重音、路径和位图 | `3b680a66d02cfdde7f40f745d1e39954058dd38a737e3249c5f087e2fa10ecc8` |
| [office-split-color.pdf](office-split-color.pdf) | 两页相同单词，第二页在连字内部改变颜色 | `08cf588e2e0a963a4c48916a101a62998501470ac0e72a574ac0bbddaa2bac6d` |

字形来自 [Scoop UI 的固定测试字体](https://github.com/scoop-lang/scoop-ui/blob/20fc32d0308aa1712f0c02f1ba4d0209e999c3f1f49632b0663537511a7a9ddc/src/scoop.graphics.text/tests/data/FONTS.md)。Roboto Regular 为 Copyright 2011 Google Inc. All Rights Reserved.，参见 [Apache License 2.0](Roboto-LICENSE.txt)。Noto Sans CJK 测试子集为 Copyright 2014–2021 Adobe，保留字名 Source，参见 [SIL Open Font License 1.1](Noto-LICENSE.txt)。文件中包含生成 PDF 时由后端嵌入的子集或字形，未另附可安装字体包。

## 复测旋转与瓦片

在仓库根目录执行。只在内存中更改样页属性。具体坐标见[实验表](../07-validation.md#tiles)，原点和矩阵见[坐标推导](../02-pages.md#mapping)。脚本同时打印每个方向的实际文字与记录数，供升级 PDFium 时比较。新版本改变文字顺序时先对照原生字符记录，不将旧版本的排序当作 PDF 标准要求。

```sh
uv run --no-project --with pypdfium2==5.16.0 python - <<'PY'
import ctypes as ct
import pypdfium2 as pdf
import pypdfium2.raw as f

def render(page, width, height, left=0, top=0):
    stride = width * 4 + 16
    data = (ct.c_ubyte * (stride * height))()
    bitmap = f.FPDFBitmap_CreateEx(width, height, f.FPDFBitmap_BGRA, data, stride)
    assert bitmap
    try:
        f.FPDFBitmap_FillRect(bitmap, 0, 0, width, height, 0xffffffff)
        matrix = f.FS_MATRIX(2, 0, 0, 2, -left, -top)
        clip = f.FS_RECTF(0, 0, width, height)
        f.FPDF_RenderPageBitmapWithMatrix(bitmap, page, matrix, clip, 0)
        return b"".join(bytes(data[y:y + width * 4]) for y in range(0, len(data), stride))
    finally:
        f.FPDFBitmap_Destroy(bitmap)

for turn, x, y in [(0, 100, 220), (90, 80, 100), (180, 460, 80), (270, 220, 460)]:
    with pdf.PdfDocument("docs/fixtures/registry-text-output.pdf") as doc:
        page = doc[0]
        page.set_cropbox(10, 20, 290, 170)
        page.set_rotation(turn)
        w, h = (int(2 * n) for n in page.get_size())
        assert (w, h) == ((300, 560) if turn % 180 else (560, 300))
        full = render(page, w, h)
        left, top = x // 64 * 64, y // 64 * 64
        tile = render(page, 64, 64, left, top)
        offsets = [4 * (w * row + left) for row in range(top, top + 64)]
        assert tile == b"".join(full[i:i + 256] for i in offsets)
        k = 4 * (64 * (y - top) + x - left)
        assert tile[k:k + 4].hex() == "0000ffff"
        text = page.get_textpage()
        try:
            n = text.count_chars()
            print(turn, w, h, left, top, n, ascii(text.get_text_range(0, n)))
        finally:
            text.close()
            page.close()
PY
```

# 一次写入，两次回读

这个无窗口示例在同一进程里用 `scoop.pdf.writer` 生成两页 PDF，再用 `scoop.pdf.reader` 从磁盘打开它。运行时不需要检出图形库或排版库。示例的 `Cone.toml` 只声明公开的 registry 依赖，公共值为 `0.1.1`，reader 和 writer 为 `0.1.3`。

- 两页分别为 300 × 180 pt 和 350 × 180 pt，各绘制一行文字、一条黑色矢量路径和一张红色位图。同一段落中的第三行不应写入任一页。
- Reader 校验标题、页数和尺寸，渲染 BGRA 像素，检查连字处的命中与整词选择，再从第一页中间复制到第二页中间。默认结果为 `office 是\nSecond`，自定义分隔符得到 `office 是 / Second`。
- [独立回读](verify.py) 使用 MuPDF 检查两个页面、实际文本、字体、矢量与位图资源和绘制位置。只在独立阅读器的等价文本比较中使用 NFC。Scoop 侧的字节位置基于未经归一化的页文字。

## 运行

从 `scoop-pdf` 根目录运行。使用 Scoop 0.1.12，Linux 需具备图形库的系统链接依赖。静态 PDFium 由 reader 包提供。

```sh
work=$(mktemp -d)
cp -R examples/roundtrip "$work/app"
scoop run "$work/app" --release --package-cache "$work/cache" -- "$work/output.pdf"
scoop run "$work/app" --release --package-cache "$work/cache" --frozen -- "$work/offline.pdf"
```

程序会写入指定的输出路径，已有同名文件会被覆盖。临时目录中的第一次运行从空包缓存解析依赖。第二次使用已有的锁文件和缓存离线运行。Windows x64 使用 `sco`。

独立验证可通过 uv 在隔离环境中执行。若当前 Python 环境已有 PyMuPDF 1.28.0，直接运行 `python examples/roundtrip/verify.py "$work/output.pdf"` 即可。

```sh
uv run --no-project --with pymupdf==1.28.0 python examples/roundtrip/verify.py "$work/output.pdf"
```

## Android ARM64

使用 Scoop 0.1.12、`aarch64-linux-android` 目标和 NDK 30。以下命令使用一个临时目录和独立的包缓存，在 API 30 及以上的模拟器或设备上运行，随后把文件取回并独立验证。请将 `ANDROID_SERIAL` 设为 `adb devices` 中的目标串号。

```sh
export ANDROID_SERIAL=emulator-5554
work=$(mktemp -d)
cp -R examples/roundtrip "$work/app"
scoop build "$work/app" --target aarch64-linux-android --release --package-cache "$work/cache" -o "$work/pdf-roundtrip"
remote=$(adb shell mktemp -d /data/local/tmp/roundtrip.XXXXXXXX)
adb push "$work/pdf-roundtrip" "$remote/"
adb shell "cd $remote && chmod 700 pdf-roundtrip && ./pdf-roundtrip sample.pdf"
adb pull "$remote/sample.pdf" "$work/output.pdf"
adb shell "cd $remote && rm sample.pdf pdf-roundtrip && rmdir $remote"
uv run --no-project --with pymupdf==1.28.0 python examples/roundtrip/verify.py "$work/output.pdf"
```

## 测试字体

示例从 [src/data](src/data) 读入与排版测试相同的固定字体字节，关闭系统字体回退。Roboto Regular 为 Copyright 2011 Google Inc. All Rights Reserved.，见 [Apache License 2.0](licenses/Roboto-LICENSE.txt)。Noto Sans CJK 测试子集仅提供“是”，Copyright 2014–2021 Adobe，保留字名 Source，见 [SIL Open Font License 1.1](licenses/Noto-LICENSE.txt)。分发示例程序时一并保留许可。

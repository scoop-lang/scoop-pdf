# PDF 桌面阅读器

使用应用自己的窗口和输入区域挂载 `PdfView`。滚轮滚动，拖动选择文字，系统全选和复制命令由 `scoop.ui` 处理。按 S 切换单页与连续模式，R 顺时针旋转，F 适宽，等号和减号缩放。

从仓库根目录运行。以下目标为 macOS ARM64，Linux x86_64 使用 `x86_64-unknown-linux-gnu`。Windows PowerShell 中把脚本输出赋给 `$env:SCOOP_PDFIUM_LIBRARY`，并用 `sco` 执行。

```sh
export SCOOP_PDFIUM_LIBRARY=$(python3 scripts/prepare_pdfium.py --target aarch64-apple-darwin --output target/viewer-pdfium)
scoop run examples/viewer --release -- docs/fixtures/registry-text-output.pdf
```

在带窗口系统的环境中可追加 `--self-test`，该模式仅用于仓库的双页样本或 roundtrip 生成的测试文档。先切换会话，再等待文字和图像就绪，在已接受的帧上全选、旋转、缩放、反向跨页读取选区、搜索定位、切换单页并跳页，清空视图后自动退出。该操作不写入系统剪贴板。

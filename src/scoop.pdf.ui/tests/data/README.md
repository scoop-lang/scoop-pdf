# 固定读取样本

`registry-text-output.pdf` 与仓库 `docs/fixtures/registry-text-output.pdf` 字节相同。Scoop 的 `includeBytes` 要求文件位于定义它的 Cone 内，独立发布测试需要此副本。样本由 Skia 以及固定的 Roboto 与 Noto Sans CJK 测试子集生成。两个字体的许可与此样本同目录。回归预期来自生成样例的两行正文、路径和红色像素位置。

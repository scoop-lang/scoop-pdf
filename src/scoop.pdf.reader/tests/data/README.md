# 固定读取样本

`registry-text-output.pdf` 与仓库 `docs/fixtures/registry-text-output.pdf` 字节相同。Scoop 的 `includeBytes` 要求文件位于定义它的 Cone 内，独立发布测试需要此副本。样本由 Skia 以及固定的 Roboto 与 Noto Sans CJK 测试子集生成。两个字体的许可与此样本同目录。回归预期来自生成样例的两行正文、路径和红色像素位置。

`permissions.pdf` 由本机 Core Graphics 生成，内容是 72 × 72 pt 单页上的红色矩形，不含用户数据或外部字体。创建时使用 `kCGPDFContextUserPassword` 为 `reader`、`kCGPDFContextOwnerPassword` 为 `creator`，并将 `kCGPDFContextAllowsCopying` 和 `kCGPDFContextAllowsPrinting` 均设为 false。两个口令仅属于公开测试夹具，用于确认文档以当前打开身份读取权限。

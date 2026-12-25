# scoop.pdf.signature

`signPdf` 在原文件末尾追加不可见的 AcroForm 签名域，使用分离式 CMS。输入证书 PEM 可以包含叶证书及中间证书，私钥可带口令。密钥数据留在调用方和本次 OpenSSL 操作中。适用于可增量保存、无加密、无文档认证限制的普通 PDF。使用 PDFium 当前版本的对象写入器，写入前后校验原始前缀和预留区。原件不受失败影响。

`verifyPdfSignatures` 检查签名域，包括嵌套域。读取两个连续覆盖区间，缺口必须只含与签名域一致的十六进制 Contents，且被签修订以 PDF 结束标记收尾。支持单签名者的 adbe.pkcs7.detached 和 ETSI.CAdES.detached 的 CMS 完整性检查。每个结果都有三个独立标志。

- `valid` 表明该修订覆盖的字节通过了 CMS 完整性校验。
- `trusted` 还要求证书链在当前时间通过 OpenSSL 的 CMS 信任校验。传入 `Some(trustPem)` 只使用指定锚点，默认从 OpenSSL 默认信任路径加载。不同系统可用的根证书可能不同。
- `coversDocument` 表明该签名覆盖当前文件直到末尾。先前有效的签名不能证明后续修订安全。

Android ARM64（API 30+）使用同一 OpenSSL 适配器。PDF 签名验证与远程阅读的 HTTPS 系统信任分开处理。应用需要指定可信签发机构时，可向 `verifyPdfSignatures` 传入 `Some(trustPem)`，也可通过 `verifyPdfSignaturesWith` 接入宿主 CMS 服务。

只有验证成功才提供 signer。reason 来自文件，展示时视为非可信输入。这里不承诺时间戳、吊销状态、合规等级、文档语义无变化或对后续改动的授权判定。签署前应先审阅文档。

所有目标都可以通过 `signPdfWith`、`verifyPdfSignaturesWith` 对接宿主 CMS 服务，异步服务可分开调用 `preparePdfSignature`、`payload` 和 `finish`。Web 不内嵌私钥解析器，通过宿主提供 CMS 能力。原生目标额外提供 PEM 与 OpenSSL 适配器。

参阅 [CMS_sign](https://docs.openssl.org/3.0/man3/CMS_sign/) 与 [CMS_verify](https://docs.openssl.org/3.0/man3/CMS_verify/)。

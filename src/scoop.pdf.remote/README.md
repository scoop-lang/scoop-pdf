# scoop.pdf.remote

按页读取同一版本的远程 PDF。适合先看第一页、随后滚动或跳页的场景。原生目标使用 `scoop.http.client`，Web 可通过 `PdfTransport` 提供宿主传输。

## 原生目标

```scoop
import scoop.pdf.*
import scoop.pdf.reader.*
import scoop.pdf.remote.*

openRemotePdf(url).use { doc ->
    if (doc.pageCount > 0L) {
        val preview = doc.render(0L, PdfRenderRequest(0.5))
        println(preview.width)
    }
}
```

- 在文档所属的工作线程调用同步入口。不要在界面线程或已运行的事件循环里执行网络读取。需要一份可编辑的副本时，使用 `downloadPdf(url)`，再将结果交给 `editPdf`。
- 窗口正文和缩略图要看到同一版本时，先在工作线程上调用一次 `remotePdfSource(url, options)`。返回的工厂共享首个响应的只读字节、最终地址和强 ETag。每次调用都在当前线程创建独立文档，分别关闭。详见[预览示例](https://github.com/scoop-lang/scoop-pdf/tree/main/examples/preview)。
- 默认块大小为 64 KiB，可选 4 KiB 至 1 MiB。总输入默认不超过 128 MiB。元数据、书签、全文检索、缺少线性化信息或引用分散的文件都可能需要读取完整内容。块由各文档缓存至关闭。
- 打开时传入的取消标记管理整份分段来源，单独的文字、搜索、复制和渲染请求可再传入操作标记。在读块前后检查取消，正在进行的 HTTP 请求受 60 秒总超时和 15 秒读取空闲超时约束。

## Android 宿主

在清单声明 `android.permission.INTERNET`。HTTPS 连接使用系统证书时，先在宿主 JNI 入口按 [scoop.tls 的 Android 说明](https://github.com/scoop-lang/scoop-base-cones/tree/main/src/scoop.tls#android-的系统信任)注册 Java VM。应用需直接依赖 `scoop.tls` 和 `scoop.jni` 才能调用注册接口。网络读取仍在工作线程中完成。

## HarmonyOS 构建

远程入口通过 `scoop.http.client` 和 `scoop.tls` 使用系统证书校验。已用 Native SDK 26.0.1.120 链接包含 HTTPS、签名、阅读器和生成器的程序。Scoop 0.1.10 的鸿蒙组件中，26.0.0.105 的头文件声明了 `OH_NetStack_CreateAndVerifySortedCertChain` 和 `OH_NetStack_FreeCertChain`，但配套的 `libnet_ssl.so` 缺少这两个导出。若使用该组件，请指定完整的配套 SDK。在应用目录中运行下列命令，`OHOS_NATIVE` 指向 SDK 的 `openharmony/native` 目录。

```sh
scoop build --target aarch64-unknown-linux-ohos --release \
  --native-sysroot "$OHOS_NATIVE/sysroot"
```

单独使用 `scoop.pdf.reader` 打开本地文档不引入 HTTP 或 TLS。远程应用还需在宿主工程声明联网权限。

## 响应和失败处理

只接收未编码的文件字节。首次请求从零开始，若收到 200 响应则只接受长度在限额内的完整文件。206 响应必须具有准确的范围、已知总长和足量的字节。需要后续请求时，缺少可用的强 ETag 会丢弃当前分段，重新请求完整副本。首个有效响应后固定最终地址。后续每次发送 `If-Match`，检查范围、总长、强 ETag 和实际长度。版本变化、重定向、短读或服务器改为返回完整文件会中断当前读取。重新打开可选择新版本。

自定义 `PdfTransport.fetch(offset, count, validator, limit)` 中，`count == 0` 表示取完整文件。传输层负责遵守 `limit`、校验 HTTP 字段、限制可访问的地址和跳转，并在送出分段前检查其版本。返回 `Complete(data)` 或 `Partial(offset, totalLength, etag, data)`。传给读取函数后，资源由文档或失败路径关闭。Web 的回调为同步接口，适合从宿主已准备好的缓存读取。异步下载器也可收齐文件后交给 `openPdf`。

协议依据见 [RFC 9110 的范围请求](https://www.rfc-editor.org/rfc/rfc9110.html#name-range-requests)和 [If-Match](https://www.rfc-editor.org/rfc/rfc9110.html#name-if-match)。

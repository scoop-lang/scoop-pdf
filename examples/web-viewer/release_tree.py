"""Canonical contents and public identity of a PDF viewer release."""

import hashlib

ASSETS = {
    "convert.mjs",
    "documents.mjs",
    "engine.mjs",
    "ofd-worker.mjs",
    "ofd.svg",
    "coast.ofd",
    "icons.mjs",
    "pages.mjs",
    "queue.mjs",
    "search.mjs",
    "selection.mjs",
    "viewer.mjs",
    "worker.mjs",
    "mark.svg",
    "viewer.css",
    "guide.pdf",
    "engine.web/app.mjs",
    "engine.web/app.wasm",
    "engine.web/native.mjs",
    "engine.web/native.wasm",
    "engine.web/resources.json",
    "engine.web/NotoSansCJKsc-Regular.otf",
    "ofd.web/app.mjs",
    "ofd.web/app.wasm",
    "ofd.web/native.mjs",
    "ofd.web/native.wasm",
    "ofd.web/resources.json",
    "licenses/index.html",
    "licenses/notices.zip",
    "licenses/Noto-LICENSE.txt",
}


def release_id(bundle):
    digest = hashlib.sha256()
    for name in sorted(ASSETS):
        digest.update(name.encode() + b"\0")
        digest.update(hashlib.sha256((bundle / name).read_bytes()).digest())
    return digest.hexdigest()[:24]

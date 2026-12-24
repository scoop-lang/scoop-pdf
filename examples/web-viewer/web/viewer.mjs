import { installIcons } from "./icons.mjs";
import { PdfQueue } from "./queue.mjs";
import { Pages } from "./pages.mjs";
import { Selection } from "./selection.mjs";
import { Find } from "./search.mjs";
import { isOfd, prepareOfd, sample } from "./documents.mjs";

const $ = id => document.getElementById(id);
const maxFileBytes = 100 * 1024 * 1024;
installIcons();

let toast, failed = false, loading = false, file, epoch = 0;
const narrow = matchMedia("(max-width: 820px)");
const engine = new PdfQueue(() => {
  failed = true;
  $("loading").hidden = false;
  $("loading").replaceChildren("阅读器加载失败，请使用支持 WebAssembly GC 的浏览器并刷新页面。");
  $("open").disabled = $("tools").disabled = true;
});
const view = new Pages(engine, sync, navigate);
const selection = new Selection(engine, view, notice);
const find = new Find(engine, view, notice);

function notice(text) {
  clearTimeout(toast);
  $("notice").textContent = text;
  $("notice").hidden = false;
  toast = setTimeout(() => { $("notice").hidden = true; }, 2600);
}

function sidebar(visible) {
  document.body.classList.toggle("sidebar", visible);
  $("sidebar-toggle").ariaExpanded = String(visible);
  if (visible && view.sizes) view.reveal(view.index);
}

function navigate(page) {
  if (narrow.matches) sidebar(false);
  view.jump(page);
  view.reader.focus({ preventScroll: true });
}

function tab(outline) {
  $("rail").hidden = outline;
  $("outline").hidden = !outline;
  $("thumbnails").ariaPressed = String(!outline);
  $("bookmarks").ariaPressed = String(outline);
  if (!outline && view.sizes) view.reveal(view.index);
}

function sync() {
  if (document.activeElement !== $("number")) $("number").value = view.index + 1;
  $("prev").disabled = view.index <= 0;
  $("next").disabled = view.index >= view.sizes.length - 1;
  $("out").disabled = view.scale <= .01;
  $("in").disabled = view.scale >= 6;
  $("percent").textContent = Math.round(view.scale * 100) + "%";
  $("fit").ariaPressed = String(view.mode === "width");
  for (const item of $("outline").querySelectorAll("[aria-current]")) item.removeAttribute("aria-current");
  $("outline").querySelector(`[data-page="${view.index}"]`)?.setAttribute("aria-current", "page");
}

async function loadOutline(ticket) {
  const result = await engine.request("outline", 3, { kind: "outline" });
  if (!result || epoch !== ticket) return;
  const nav = $("outline");
  nav.replaceChildren();
  if (!result.outline.length) {
    const empty = document.createElement("p");
    empty.textContent = result.value < 0 ? "无法加载目录" : "这份文稿没有目录";
    nav.append(empty);
  }
  for (const { title, page, depth } of result.outline) {
    const item = document.createElement("button");
    item.textContent = title || "未命名章节";
    item.style.paddingLeft = (10 + Math.min(depth, 5) * 12) + "px";
    item.dataset.page = page;
    const number = document.createElement("span");
    number.textContent = page + 1;
    item.append(number);
    item.onclick = () => navigate(page);
    nav.append(item);
  }
  sync();
}

async function password(retry) {
  const dialog = $("password");
  dialog.querySelector("label").textContent = retry ? "密码不正确，请重试" : "输入密码以打开这份 PDF";
  dialog.returnValue = "cancel";
  dialog.showModal();
  await new Promise(resolve => dialog.addEventListener("close", resolve, { once: true }));
  const key = $("key").value;
  $("key").value = "";
  return dialog.returnValue === "ok" ? key : null;
}

async function openPdf(input, data, converted) {
  let key = "", retry = false;
  while (true) {
    const result = await engine.request("open", 0, { kind: "open", data, text: key });
    if (!result || result.value !== -3 || converted) return result;
    key = await password(retry);
    if (key === null) return null;
    retry = true;
    // The previous buffer was transferred to the worker.
    data = new Uint8Array(await input.arrayBuffer());
  }
}

async function open(input, example = "pdf") {
  if (loading || failed) return;
  loading = true;
  clearTimeout(toast);
  $("notice").hidden = true;
  $("notice").textContent = "";
  const label = $("loading").querySelector("span");
  label.textContent = file ? "正在读取文稿…" : "正在加载阅读器…";
  $("open").disabled = true;
  $("loading").hidden = false;
  try {
    if (!input) input = await sample(example);
    if (!input.size || input.size > maxFileBytes)
      return notice("请选择 100 MiB 以内的非空 PDF 或 OFD 文件");
    let data = new Uint8Array(await input.arrayBuffer());
    if (failed) return;
    const ofd = isOfd(input, data);
    let partial = false;
    if (ofd) {
      label.textContent = "正在转换 OFD…";
      const result = await prepareOfd(data, $("stop-ofd"));
      if (failed || result.error === "cancelled") return;
      if (result.error === "limit") return notice("OFD 解压内容或转换结果超出阅读器限制");
      if (result.error === "runtime") return notice("无法加载 OFD 转换器，请稍后重试");
      if (!result.data) return notice("无法预览，请检查 OFD 文件");
      partial = result.warnings > 0 || result.diagnostics > 0;
      data = result.data;
    }
    label.textContent = "正在打开文稿…";
    const result = await openPdf(input, data, ofd);
    if (!result) return;
    if (result.value < 0) {
      notice(result.value === -4 ? "文稿超出阅读器的处理限制" : "无法打开文稿，请检查文件");
      return;
    }

    // Replace all document-scoped state in the same task, after open succeeded.
    epoch++;
    engine.clear();
    selection.clear();
    find.close();
    file = input;
    $("format").src = new URL(ofd ? "./ofd.svg" : "./mark.svg", import.meta.url);
    $("format").alt = ofd ? "OFD" : "PDF";
    $("ofd-info").hidden = !ofd;
    $("ofd-info").textContent = partial
      ? "部分内容未能还原。OFD 仅预览页面外观，不显示签章和附件。"
      : "OFD 仅预览页面外观，不显示签章和附件。";
    $("name").textContent = input.name;
    document.title = input.name + " · Scoop PDF";
    $("count").textContent = result.pages;
    $("number").value = "1";
    $("number").style.width = (Math.max(2, String(result.pages).length) + 2.1) + "ch";
    $("tools").disabled = $("download").disabled = $("save").disabled = false;
    $("find").disabled = !result.extract;
    $("outline").replaceChildren();
    view.reset(result);
    tab(false);
    if (narrow.matches) sidebar(false);
    const ticket = epoch;
    requestAnimationFrame(() => { if (ticket === epoch) loadOutline(ticket); });
    view.reader.focus({ preventScroll: true });
    if (partial) notice("部分 OFD 内容未能还原");
    else if (!result.extract) notice("此文稿限制提取文字");
  } catch {
    notice("无法读取文稿，请重新打开");
  } finally {
    loading = false;
    if (!failed) {
      $("loading").hidden = true;
      $("open").disabled = false;
    }
  }
}

function download() {
  if (!file) return;
  const link = document.createElement("a");
  link.download = file.name;
  link.href = URL.createObjectURL(file);
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 30000);
}

function zoomBy(factor) {
  if (view.sizes) view.zoom(Math.min(6, Math.max(.01, view.scale * factor)));
}

function placeMenu(menu, button) {
  menu.addEventListener("toggle", e => {
    if (e.newState !== "open") return;
    const box = button.getBoundingClientRect();
    menu.style.left = Math.max(8, Math.min(box.left, innerWidth - menu.offsetWidth - 8)) + "px";
    menu.style.top = box.bottom + 6 + "px";
  });
  menu.addEventListener("click", () => menu.hidePopover());
}

sidebar(!narrow.matches);
narrow.addEventListener("change", () => sidebar(!narrow.matches));
$("sidebar-toggle").onclick = () => sidebar(!document.body.classList.contains("sidebar"));
$("shade").onclick = () => sidebar(false);
$("bookmarks").onclick = () => tab(true);
$("thumbnails").onclick = () => tab(false);
$("prev").onclick = () => navigate(view.index - 1);
$("next").onclick = () => navigate(view.index + 1);
$("number").onfocus = () => $("number").select();
$("number").onkeydown = e => {
  if (e.key === "Enter") e.target.blur();
  if (e.key === "Escape") { e.target.value = view.index + 1; e.target.blur(); }
};
$("number").onblur = e => {
  const n = Number(e.target.value);
  if (Number.isInteger(n) && n >= 1 && n <= view.sizes.length) view.jump(n - 1);
  e.target.value = view.index + 1;
};
$("in").onclick = () => zoomBy(1.25);
$("out").onclick = () => zoomBy(.8);
$("fit").onclick = () => view.zoom(view.mode === "width" ? "page" : "width");
$("rotate").onclick = () => view.rotate();
placeMenu($("zoom-menu"), $("zoom"));
placeMenu($("file-menu"), $("doc"));
for (const el of document.querySelectorAll("[data-scale]")) {
  el.onclick = () => view.zoom(Number(el.dataset.scale) || el.dataset.scale);
}
$("dismiss").onclick = () => $("password").close("cancel");
$("open").onclick = () => $("file").click();
$("file").onchange = e => {
  const input = e.target.files[0];
  if (input) open(input);
  e.target.value = "";
};
$("sample").onclick = () => open();
$("sample-ofd").onclick = () => open(null, "ofd");
$("save").onclick = $("download").onclick = download;
$("save").disabled = true;

document.addEventListener("dragover", e => {
  if (e.dataTransfer.types.includes("Files")) {
    e.preventDefault();
    $("drop").hidden = false;
  }
});
document.addEventListener("dragleave", e => { if (!e.relatedTarget) $("drop").hidden = true; });
document.addEventListener("drop", e => {
  e.preventDefault();
  $("drop").hidden = true;
  const input = e.dataTransfer.files[0];
  if (input) open(input);
});

document.addEventListener("keydown", e => {
  if (e.isComposing || $("password").open || !file) return;
  if (e.key === "Escape") {
    if (!find.panel.hidden) find.close();
    else if (narrow.matches && document.body.classList.contains("sidebar")) sidebar(false);
    else selection.clear();
    return;
  }
  if (e.metaKey || e.ctrlKey) {
    const key = e.key.toLowerCase();
    if (key === "f") find.show();
    else if (key === "o") $("file").click();
    else if (key === "a" && !(e.target instanceof HTMLInputElement)) selection.page();
    else if (key === "+" || key === "=") zoomBy(1.25);
    else if (key === "-") zoomBy(.8);
    else if (key === "0") view.zoom(1);
    else return;
    e.preventDefault();
  } else if (!(e.target instanceof HTMLInputElement) && !e.altKey) {
    if (["PageDown", "ArrowRight"].includes(e.key)) navigate(view.index + 1);
    else if (["PageUp", "ArrowLeft"].includes(e.key)) navigate(view.index - 1);
    else if (e.key === "Home") navigate(0);
    else if (e.key === "End") navigate(view.sizes.length - 1);
    else return;
    e.preventDefault();
  }
});
window.addEventListener("pagehide", e => { if (!e.persisted) engine.stop(); });
open();

// Selection endpoints stay in PDF coordinates; the worker normalizes direction
// and resolves grapheme boundaries. Only copy-permitted text reaches the page.
export class Selection {
  constructor(engine, view, notice) {
    this.engine = engine;
    this.view = view;
    this.notice = notice;
    this.text = "";
    this.serial = 0;
    this.copy = document.querySelector("#copy");
    this.copy.onclick = async () => {
      try {
        await navigator.clipboard.writeText(this.text);
        this.notice("已复制文字");
      } catch {
        this.notice("请使用系统复制快捷键");
      }
    };
    const reader = view.reader;
    reader.addEventListener("pointerdown", e => this.start(e));
    reader.addEventListener("pointermove", e => this.move(e));
    reader.addEventListener("pointerup", e => this.end(e));
    reader.addEventListener("lostpointercapture", () => this.cancelDrag());
    reader.addEventListener("pointercancel", () => this.cancelDrag());
    reader.addEventListener("dblclick", e => {
      const hit = document.elementFromPoint(e.clientX, e.clientY);
      if (hit?.closest(".page") && !hit.closest("button") && e.pointerType !== "touch") this.single(e, 1);
    });
    document.addEventListener("copy", e => {
      if (!this.text || e.target instanceof HTMLInputElement || !e.clipboardData) return;
      e.preventDefault();
      e.clipboardData.setData("text/plain", this.text);
    });
  }

  clear() {
    this.cancelDrag();
    ++this.serial;
    this.engine.cancel("selection");
    this.engine.cancel("link");
    this.text = "";
    this.copy.hidden = true;
    this.view.selection?.clear();
    this.view.redrawMarks();
  }

  cancelDrag() {
    clearTimeout(this.touchTimer);
    cancelAnimationFrame(this.autoScroll);
    this.drag = null;
  }

  start(e) {
    if (!e.isPrimary || e.button !== 0 || e.target.closest("button")) return;
    this.clear();
    const page = e.target.closest(".page");
    if (!page) return;
    this.view.reader.focus({ preventScroll: true });
    const point = this.view.point(e.clientX, e.clientY);
    if (!point) return;
    this.drag = { id: e.pointerId, point, x: e.clientX, y: e.clientY,
      touch: e.pointerType === "touch", moved: false };
    // A virtualized page can disappear during cross-page auto-scroll.
    this.view.reader.setPointerCapture(e.pointerId);
    if (this.drag.touch) {
      this.touchTimer = setTimeout(() => {
        if (this.drag && !this.drag.moved) {
          this.drag.pressed = true;
          this.select(point, point, 1, true);
        }
      }, 480);
    }
  }

  move(e) {
    const drag = this.drag;
    if (drag?.id !== e.pointerId || !this.view.reader.classList.contains("selectable")) return;
    if (!drag.moved && Math.hypot(e.clientX - drag.x, e.clientY - drag.y) < 4) return;
    drag.moved = true;
    if (drag.touch && !drag.pressed) return;
    drag.x = e.clientX;
    drag.y = e.clientY;
    this.extend();
  }

  extend() {
    cancelAnimationFrame(this.autoScroll);
    const drag = this.drag;
    if (!drag) return;
    const r = this.view.reader;
    const rect = r.getBoundingClientRect();
    const y = Math.max(rect.top + 1, Math.min(rect.bottom - 1, drag.y));
    const point = this.view.point(drag.x, y);
    if (point) this.select(drag.point, point, 0, false);
    if (drag.y !== y) {
      const top = r.scrollTop;
      r.scrollBy(0, Math.sign(drag.y - y) * Math.min(28, 3 + Math.abs(drag.y - y) * .35));
      if (r.scrollTop !== top) this.autoScroll = requestAnimationFrame(() => this.extend());
    }
  }

  async end(e) {
    const drag = this.drag;
    if (drag?.id !== e.pointerId) return;
    this.cancelDrag();
    if (drag.pressed && !drag.moved) return;
    if (drag.moved) {
      if (drag.touch && !drag.pressed) return;
      const point = this.view.point(drag.x, drag.y);
      if (point) this.select(drag.point, point, 0, true);
      return;
    }
    const result = await this.engine.request("link", 1, { kind: "link", args: drag.point });
    if (result && result.value >= 0) this.view.jump(result.value);
  }

  single(event, unit) {
    const p = this.view.point(event.clientX, event.clientY);
    if (p) this.select(p, p, unit, true);
  }

  page() {
    const p = [this.view.index, 0, 0];
    this.select(p, p, 3, true);
  }

  async select(a, b, unit, final) {
    const serial = ++this.serial;
    const data = await this.engine.request("selection", 1, { kind: "select", args: [...a, ...b, unit] });
    if (!data || serial !== this.serial) return;
    const selection = this.view.selection;
    selection.clear();
    if (data.value < 0) {
      if (final) this.notice("无法读取选区，请缩小选择范围");
    } else {
      for (const q of data.quads) {
        if (!selection.has(q.page)) selection.set(q.page, []);
        selection.get(q.page).push(q);
      }
    }
    this.text = data.value < 0 ? "" : data.text;
    this.copy.hidden = !this.text || !final;
    if (final && selection.size && !this.text) this.notice("文稿限制复制文字");
    this.view.redrawMarks();
  }
}

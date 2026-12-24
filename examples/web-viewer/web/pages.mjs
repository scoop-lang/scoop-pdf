const gap = 22;
const thumbStep = 180;
const svgNS = "http://www.w3.org/2000/svg";
const clamp = (v, a, b) => Math.max(a, Math.min(v, b));
const px = x => x + "px";

function surface(parent) {
  const area = document.createElement("div");
  area.className = "surface";
  const canvas = document.createElement("canvas");
  const overlay = document.createElementNS(svgNS, "svg");
  overlay.setAttribute("aria-hidden", "true");
  area.append(canvas, overlay);
  parent.append(area);
  return { parent, area, canvas, overlay };
}

function place(item, size, scale, turn) {
  const w = size.width * scale;
  const h = size.height * scale;
  const [width, height] = turn % 2 ? [h, w] : [w, h];
  Object.assign(item.parent.style, { width: px(width), height: px(height) });
  Object.assign(item.area.style, {
    width: px(w), height: px(h), left: px((width - w) / 2), top: px((height - h) / 2),
    transform: "rotate(" + turn * 90 + "deg)",
  });
  item.overlay.setAttribute("viewBox", `0 0 ${size.width} ${size.height}`);
}

function paint(canvas, result) {
  const { pixels, columns, rows } = result;
  canvas.width = columns;
  canvas.height = rows;
  canvas.getContext("2d", { alpha: false }).putImageData(new ImageData(pixels, columns, rows), 0, 0);
}

function release(item) {
  item.canvas.width = item.canvas.height = 0;
  item.root.remove();
}

function highlight(overlay, quads, style) {
  if (!quads?.length) return;
  const path = document.createElementNS(svgNS, "path");
  path.setAttribute("d", quads.map(q => "M" + q.points.join(" ") + "Z").join(""));
  path.setAttribute("fill-rule", "nonzero");
  path.setAttribute("class", style);
  overlay.append(path);
}

/** Only the visible pages and a small prefetch margin own backing stores.
 * Geometry is in PDF units. CSS handles rotation independently of the raster. */
export class Pages {
  constructor(engine, changed, navigate) {
    this.engine = engine;
    this.changed = changed;
    this.navigate = navigate;
    this.reader = document.querySelector("#reader");
    this.stack = document.querySelector("#stack");
    this.rail = document.querySelector("#rail");
    this.strip = document.querySelector("#strip");
    this.paper = new Map();
    this.mini = new Map();
    this.reader.addEventListener("scroll", () => this.request());
    this.rail.addEventListener("scroll", () => this.thumbnails());
    this.observer = new ResizeObserver(() => {
      if (this.sizes) this.layout(this.anchor());
    });
    this.observer.observe(this.reader);
    this.observer.observe(this.rail);
  }

  reset(info) {
    for (const item of [...this.paper.values(), ...this.mini.values()]) release(item);
    this.paper.clear();
    this.mini.clear();
    this.index = 0;
    this.turn = 0;
    this.mode = "page";
    this.sizes = Array(info.pages).fill(null);
    this.sizes[0] = { width: info.width, height: info.height };
    this.selection = new Map();
    this.matches = new Map();
    this.current = null;
    this.strip.style.height = px(thumbStep * info.pages + 16);
    this.rail.scrollTop = 0;
    this.reader.classList.toggle("selectable", !!info.extract);
    this.layout();
    this.jump(0);
  }

  size(i) { return this.sizes[i] || this.sizes[0]; }

  // Anchor the page under the viewport center across late page measurements and zoom.
  anchor() {
    const r = this.reader;
    // ResizeObserver fires after clientHeight has changed. Read the center
    // from the viewport that produced the old page boxes.
    const y = r.scrollTop + this.viewportHeight / 2;
    const page = this.at(y);
    const box = this.boxes[page];
    return { page, y: (y - box.y) / box.h, top: r.scrollTop === 0,
      x: (r.scrollLeft + this.viewportWidth / 2 - box.x) / box.w };
  }

  layout(anchor) {
    const r = this.reader;
    this.viewportWidth = r.clientWidth;
    this.viewportHeight = r.clientHeight;
    const first = this.size(0);
    const side = this.turn % 2;
    const margin = r.clientWidth < 600 ? 12 : 26;
    const fit = (r.clientWidth - 2 * margin) / (side ? first.height : first.width);
    const full = (r.clientHeight - 2 * gap) / (side ? first.width : first.height);
    const zoom = this.mode === "page" ? Math.min(fit, full) : this.mode === "width" ? fit : this.mode;
    this.scale = clamp(zoom, 0.01, 6);
    let width = r.clientWidth;
    let y = gap;
    this.boxes = this.sizes.map((_, i) => {
      const size = this.size(i);
      const w = this.scale * (side ? size.height : size.width);
      const h = this.scale * (side ? size.width : size.height);
      const box = { y, w, h };
      width = Math.max(width, w + margin * 2);
      y += h + gap;
      return box;
    });
    for (const box of this.boxes) box.x = (width - box.w) / 2;
    this.stack.style.width = px(width);
    this.stack.style.height = px(y);
    if (anchor) {
      const box = this.boxes[anchor.page];
      r.scrollTo(box.x + box.w * anchor.x - r.clientWidth / 2,
        anchor.top ? 0 : box.y + box.h * anchor.y - r.clientHeight / 2);
    }
    this.request();
  }

  zoom(mode) {
    if (!this.sizes) return;
    this.mode = mode;
    this.layout(this.anchor());
    if (mode === "page") this.jump(this.index);
  }

  rotate() {
    const anchor = this.anchor();
    this.turn = (this.turn + 1) % 4;
    this.layout({ page: anchor.page, x: 1 - anchor.y, y: anchor.x });
  }

  at(y) {
    let low = 0, high = this.boxes.length;
    while (low + 1 < high) {
      const mid = (low + high) >> 1;
      if (this.boxes[mid].y - gap / 2 <= y) low = mid;
      else high = mid;
    }
    return low;
  }

  jump(i, position = null) {
    if (!this.boxes || i < 0 || i >= this.boxes.length) return;
    const box = this.boxes[i];
    const r = this.reader;
    if (position) {
      const size = this.size(i);
      let [u, v] = [position[0] / size.width, position[1] / size.height];
      for (let t = 0; t < this.turn; t++) [u, v] = [1 - v, u];
      r.scrollTo(box.x + box.w * u - r.clientWidth / 2, box.y + box.h * v - r.clientHeight / 2);
    } else {
      r.scrollTo(box.x + (box.w - r.clientWidth) / 2, box.y - gap);
    }
    this.index = i;
    this.preferred = { page: i, top: r.scrollTop };
    this.reveal(i);
    this.request();
  }

  reveal(i) {
    const top = i * thumbStep + 8;
    if (top < this.rail.scrollTop) this.rail.scrollTop = top;
    else if (top + thumbStep > this.rail.scrollTop + this.rail.clientHeight)
      this.rail.scrollTop = top + thumbStep - this.rail.clientHeight;
  }

  request() {
    if (this.pending || !this.boxes) return;
    this.pending = requestAnimationFrame(() => {
      this.pending = 0;
      this.update();
    });
  }

  update() {
    const r = this.reader;
    const y = r.scrollTop, height = r.clientHeight;
    if (this.preferred?.top !== y) this.preferred = null;
    const current = this.preferred?.page ?? this.at(y + height / 2);
    if (current !== this.index) this.reveal(current);
    this.index = current;
    const first = this.at(y - 120), last = this.at(y + height + 120);
    for (const [i, item] of this.paper) {
      if (i >= first && i <= last) continue;
      this.engine.cancel("size" + i);
      this.engine.cancel("page" + i);
      this.paper.delete(i);
      release(item);
    }
    for (let i = first; i <= last; i++) {
      const box = this.boxes[i];
      let item = this.paper.get(i);
      if (!item) {
        const page = document.createElement("article");
        page.className = "page";
        page.dataset.page = i;
        page.setAttribute("aria-label", `第 ${i + 1} 页`);
        item = { ...surface(page), root: page };
        this.paper.set(i, item);
        this.stack.append(page);
        this.drawMarks(i);
      }
      item.root.style.top = px(box.y);
      item.root.style.left = px(box.x);
      place(item, this.size(i), this.scale, this.turn);
      const onscreen = box.y + box.h > y && box.y < y + height;
      if (!this.sizes[i] && !item.measuring && !item.scale) this.measure(i, item, onscreen ? 1 : 4);
      if (!item.measuring) this.raster(i, item, false, onscreen ? 2 : 4);
    }
    this.thumbnails();
    this.changed();
  }

  // Size and bitmap are separate jobs. A slow page can resize its placeholder
  // first, and scrolling it out of view can cancel the expensive job entirely.
  async measure(i, item, priority) {
    item.measuring = true;
    const info = await this.engine.request("size" + i, priority, { kind: "measure", args: [i] });
    if (!info || this.paper.get(i) !== item) return;
    item.measuring = false;
    if (info.value < 0) this.raster(i, item, false, priority);
    else {
      this.measured(i, info);
      this.request();
    }
  }

  measured(i, { width, height }) {
    if (this.sizes[i]) return;
    const before = this.size(i);
    this.sizes[i] = { width, height };
    if (before.width !== width || before.height !== height) this.layout(this.anchor());
  }

  async raster(i, item, mini, priority) {
    const scale = mini ? 270 / Math.max(this.size(i).width, this.size(i).height)
      : this.scale * Math.min(window.devicePixelRatio || 1, 2.5);
    if (item.scale === scale) return;
    item.scale = scale;
    const key = (mini ? "thumb" : "page") + i;
    const result = await this.engine.request(key, priority, { kind: "render", args: [i, scale] });
    if (!result || item.scale !== scale || (mini ? this.mini : this.paper).get(i) !== item) return;
    if (!result.pixels) {
      if (!mini && !item.root.querySelector("button")) {
        const retry = document.createElement("button");
        retry.className = "retry";
        retry.textContent = "页面加载失败，点击重试";
        retry.onclick = () => { retry.remove(); item.scale = 0; this.request(); };
        item.root.append(retry);
      }
      return;
    }
    item.root.querySelector(".retry")?.remove();
    paint(item.canvas, result);
    this.measured(i, result);
  }

  thumbnails() {
    const rail = this.rail;
    if (!this.sizes) return;
    const first = Math.max(0, Math.floor(rail.scrollTop / thumbStep) - 1);
    const last = rail.clientHeight ? Math.min(this.sizes.length - 1,
      Math.ceil((rail.scrollTop + rail.clientHeight) / thumbStep)) : -1;
    for (const [i, item] of this.mini) {
      if (i >= first && i <= last) continue;
      this.engine.cancel("thumb" + i);
      this.mini.delete(i);
      release(item);
    }
    for (let i = first; i <= last; i++) {
      let item = this.mini.get(i);
      if (!item) {
        const root = document.createElement("button");
        root.className = "thumb";
        root.style.top = px(8 + i * thumbStep);
        root.title = `第 ${i + 1} 页`;
        root.onclick = () => this.navigate(i);
        const mini = document.createElement("div");
        mini.className = "mini";
        root.append(mini, String(i + 1));
        item = { ...surface(mini), root };
        this.strip.append(root);
        this.mini.set(i, item);
      }
      if (i === this.index) item.root.setAttribute("aria-current", "page");
      else item.root.removeAttribute("aria-current");
      const size = this.size(i);
      place(item, size, 131 / Math.max(size.width, size.height), this.turn);
      this.raster(i, item, true, 5);
    }
  }

  point(x, y) {
    const stack = this.stack.getBoundingClientRect();
    const i = this.at(y - stack.top);
    const item = this.paper.get(i);
    const matrix = item?.overlay.getScreenCTM();
    if (!matrix) return null;
    const p = new DOMPoint(x, y).matrixTransform(matrix.inverse());
    return [i, p.x, p.y];
  }

  drawMarks(i) {
    const overlay = this.paper.get(i)?.overlay;
    if (!overlay) return;
    overlay.replaceChildren();
    const found = this.matches.get(i);
    if (found) {
      for (const quads of found)
        highlight(overlay, quads, this.current === quads ? "current" : "match");
    }
    highlight(overlay, this.selection.get(i), "selection");
  }

  redrawMarks() {
    for (const i of this.paper.keys()) this.drawMarks(i);
  }
}

export class Find {
  constructor(engine, view, notice) {
    this.engine = engine;
    this.view = view;
    this.notice = notice;
    this.panel = document.querySelector("#search");
    this.input = document.querySelector("#query");
    this.label = document.querySelector("#matches");
    this.button = document.querySelector("#find");
    this.before = document.querySelector("#before");
    this.after = document.querySelector("#after");
    this.sequence = 0;
    this.before.onclick = () => this.move(-1);
    this.after.onclick = () => this.move(1);
    document.querySelector("#cancel").onclick = () => this.close();
    this.button.onclick = () => this.panel.hidden ? this.show() : this.close();
    this.input.oninput = () => {
      this.reset();
      const term = this.input.value.trim();
      if (term) this.timer = setTimeout(() => this.scan(term, this.sequence), 160);
    };
    this.input.onkeydown = e => {
      if (e.key === "Enter" && !e.isComposing) this.move(e.shiftKey ? -1 : 1);
    };
  }

  show() {
    if (this.button.disabled) return;
    this.panel.hidden = false;
    this.button.ariaExpanded = "true";
    this.input.focus();
    this.input.select();
  }

  close() {
    this.panel.hidden = true;
    this.button.ariaExpanded = "false";
    this.input.value = "";
    this.reset();
  }

  reset() {
    clearTimeout(this.timer);
    this.sequence++;
    this.engine.cancel("find");
    this.results = [];
    this.index = -1;
    this.view.current = null;
    this.view.matches?.clear();
    this.view.redrawMarks();
    this.before.disabled = this.after.disabled = true;
    this.label.value = "";
  }

  move(delta) {
    if (!this.results.length) return;
    this.index = (this.index + this.results.length + delta) % this.results.length;
    const { i, quads } = this.results[this.index];
    this.view.current = quads;
    this.view.jump(i, quads[0].points);
    this.view.redrawMarks();
    this.update();
  }

  update() {
    this.before.disabled = this.after.disabled = this.results.length < 2;
    this.label.value = this.results.length
      ? `${this.index + 1} / ${this.results.length}${this.limited ? "+" : ""}`
      : (this.scanning ? "查找中…" : "无结果");
  }

  async scan(text, sequence) {
    this.scanning = true;
    this.limited = false;
    this.update();
    let missed = 0;
    let count = 0;
    for (let i = 0; i < this.view.sizes.length; i++) {
      const result = await this.engine.request("find", 3, { kind: "find", args: [i], text });
      if (sequence !== this.sequence || !result) return;
      if (result.value < 0) { missed++; continue; }
      if (!result.quads.length) continue;
      const groups = new Map();
      for (const q of result.quads) {
        if (!groups.has(q.group)) groups.set(q.group, []);
        groups.get(q.group).push(q);
      }
      const visible = [];
      for (const quads of groups.values()) {
        if (this.results.length >= 500 || count + quads.length > 30000) {
          this.limited = true;
          break;
        }
        this.results.push({ i, quads });
        visible.push(quads);
        count += quads.length;
      }
      this.view.matches.set(i, visible);
      if (this.index < 0) this.move(1);
      else this.view.drawMarks(i);
      this.update();
      if (result.value === 500) this.limited = true;
      if (this.limited) break;
    }
    if (missed) this.notice(`${missed} 页无法查找文字`);
    this.scanning = false;
    this.update();
  }
}

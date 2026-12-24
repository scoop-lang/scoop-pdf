// Only one command crosses the worker boundary at a time. The browser can still
// discard queued work or replace pointer moves while PDFium renders a page.
export class PdfQueue {
  #worker = new Worker(new URL("./worker.mjs", import.meta.url), { type: "module" });
  #ready = false;
  #closed = false;
  #pending = new Map();
  #active;
  #fail;

  constructor(onFailure) {
    this.#fail = onFailure;
    this.#worker.onerror = () => this.stop(true);
    this.#worker.onmessageerror = () => this.stop(true);
    this.#worker.onmessage = ({ data }) => {
      if (data.fatal) return this.stop(true);
      if (data.ready) this.#ready = true;
      else {
        this.#active.resolve(data);
        this.#active = null;
      }
      queueMicrotask(() => this.#pump());
    };
  }

  #pump() {
    if (!this.#ready || this.#closed || this.#active) return;
    let job;
    for (const next of this.#pending.values()) {
      if (!job || next.priority < job.priority) job = next;
    }
    if (!job) return;
    this.#pending.delete(job.key);
    this.#active = job;
    const input = job.input;
    this.#worker.postMessage(input, input.data ? [input.data.buffer] : []);
    job.input = null;
  }

  request(key, priority, input) {
    if (this.#closed) return Promise.resolve(null);
    this.cancel(key);
    return new Promise(resolve => {
      this.#pending.set(key, { key, priority, input, resolve });
      this.#pump();
    });
  }

  cancel(key) {
    this.#pending.get(key)?.resolve(null);
    this.#pending.delete(key);
    // Invalidation is synchronous even when the native operation cannot be interrupted.
    if (this.#active?.key === key) this.#active.resolve(null);
  }

  clear() {
    for (const job of this.#pending.values()) job.resolve(null);
    this.#pending.clear();
    this.#active?.resolve(null);
  }

  stop(failed = false) {
    if (this.#closed) return;
    this.#closed = true;
    this.clear();
    if (failed) {
      this.#worker.terminate();
      this.#fail();
    } else this.#worker.postMessage({ kind: "close" });
  }
}

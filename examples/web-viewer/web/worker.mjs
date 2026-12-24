import { startEngine } from "./engine.mjs";

function stop(error) {
  self.postMessage({ fatal: error?.message || "PDF engine stopped" });
  self.close();
}

try {
  const engine = await startEngine();
  engine.done.catch(stop);
  self.onmessage = ({ data }) => {
    if (data.kind === "close") {
      engine.close();
      self.close();
      return;
    }
    try {
      const result = engine.run(data);
      self.postMessage(result, result.pixels ? [result.pixels.buffer] : []);
    } catch (error) {
      stop(error);
    }
  };
  self.postMessage({ ready: true });
} catch (error) {
  stop(error);
}

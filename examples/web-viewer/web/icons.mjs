const paths = {
  sidebar: "M4 3.5h16a1 1 0 0 1 1 1v15a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1v-15a1 1 0 0 1 1-1ZM9 4v16",
  folder: "M2 18V6a2 2 0 0 1 2-2h5l2 2h8a2 2 0 0 1 2 2v1M2 19l3-9h17l-3 10H3z",
  download: "M12 3v12m-5-5 5 5 5-5M4 15v5h16v-5",
  search: "M17 10a7 7 0 1 1-14 0 7 7 0 0 1 14 0Zm-2 5 6 6",
  up: "m6 15 6-6 6 6", down: "m6 9 6 6 6-6", left: "m15 6-6 6 6 6", right: "m9 6 6 6-6 6",
  minus: "M5 12h14", plus: "M5 12h14M12 5v14", x: "m6 6 12 12m0-12L6 18",
  width: "M3 4v16M21 4v16M6 12h12M9 9l-3 3 3 3m6-6 3 3-3 3",
  rotate: "M20 10a8 8 0 1 0-1 7m1-13v6h-6M9 9h5v7H9z",
  grid: "M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z",
  list: "M3 5h2M3 12h2M3 19h2M9 5h12M9 12h12M9 19h12",
  sample: "M5 2h9l5 5v15H5zM14 2v6h5M8 13h8M8 17h5",
  copy: "M9 9h12v12H9zM15 6V3H3v12h3",
  info: "M22 12a10 10 0 1 1-20 0 10 10 0 0 1 20 0Zm-10 0v5m0-10v.5",
};

export function installIcons() {
  for (const el of document.querySelectorAll("[data-icon]")) {
    const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    svg.setAttribute("viewBox", "0 0 24 24");
    svg.setAttribute("aria-hidden", "true");
    const path = document.createElementNS(svg.namespaceURI, "path");
    path.setAttribute("d", paths[el.dataset.icon]);
    svg.append(path);
    el.append(svg);
    if (el.ariaLabel) el.title = el.ariaLabel;
  }
}

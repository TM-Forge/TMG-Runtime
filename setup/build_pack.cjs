#!/usr/bin/env node
// Build the embedded TMR setup UI pack (TSL/TME app) using TMG's TSL compiler.
// Usage: TMG_SRC=/path/to/TMG-Linux node setup/build_pack.cjs [output.tmpk]
'use strict';
const fs = require('node:fs');
const path = require('node:path');

const root = path.resolve(__dirname, '..');
const tmg = path.resolve(process.env.TMG_SRC || process.argv[2] || path.join(root, '..', 'TMG-Linux'));
const out = path.resolve(process.env.TMR_SETUP_PACK_OUT || path.join(root, 'setup', 'setup.tmpk'));
const tslb = require(path.join(tmg, 'server', 'native', 'tslb.js'));
const tmpk = require(path.join(tmg, 'server', 'native', 'tmpk.js'));

const source = fs.readFileSync(path.join(__dirname, 'setup.tsl'), 'utf8');
const compiled = tslb.compileSources({ 'game.tsl': source });
const fontDir = path.join(tmg, 'TME', 'tme', 'templates', 'web', '_font');
const atlas = tmpk.decodePng(fs.readFileSync(path.join(fontDir, 'kanit.png')));
const fontTable = tmpk.parseFontJs(fs.readFileSync(path.join(fontDir, 'kanit.js'), 'utf8'));
function makeIcon(width, height, coverage) {
  const data = Buffer.alloc(width * height * 4);
  const color = [232, 234, 237];
  const ss = 8;
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      let cov = 0;
      if (coverage.int) {
        cov = coverage.cov(x + 0.5, y + 0.5) ? 1 : 0;
      } else {
        let hits = 0;
        for (let sy = 0; sy < ss; sy++) {
          for (let sx = 0; sx < ss; sx++) {
            if (coverage.cov(x + (sx + 0.5) / ss, y + (sy + 0.5) / ss)) hits++;
          }
        }
        cov = hits / (ss * ss);
      }
      const o = (y * width + x) * 4;
      data[o] = color[0]; data[o + 1] = color[1]; data[o + 2] = color[2];
      data[o + 3] = Math.round(cov * 255);
    }
  }
  return data;
}

const W = 34, H = 28;
const outline = (x0, y0, sz, t) => (x, y) => {
  const x1 = x0 + sz, y1 = y0 + sz;
  if (x < x0 || x >= x1 || y < y0 || y >= y1) return false;
  const l = x < x0 + t, r = x >= x1 - t, top = y < y0 + t, bot = y >= y1 - t;
  return l || r || top || bot;
};
const minCov = (x, y) => x >= 12 && x < 22 && y >= 13 && y < 15;
const maxCov = outline(12, 9, 10, 2);
const frontOutline = outline(12, 9, 10, 2);
const backOutline = outline(15, 6, 10, 2);
const restoreCov = (x, y) => {
  if (frontOutline(x, y)) return true;
  if (backOutline(x, y) && !(x >= 12 && x < 22 && y >= 9 && y < 19)) return true;
  return false;
};
function closeCov(px, py) {
  const segs = [[12, 9, 22, 19], [22, 9, 12, 19]];
  for (const [ax, ay, bx, by] of segs) {
    const dx = bx - ax, dy = by - ay;
    const len2 = dx * dx + dy * dy;
    const t = ((px - ax) * dx + (py - ay) * dy) / len2;
    if (t < 0 || t > 1) continue;
    const dist = Math.abs((px - ax) * dy - (py - ay) * dx) / Math.sqrt(len2);
    if (dist <= 1.0) return true;
  }
  return false;
}
function strokePolygon(points, half) {
  const normals = [], offsets = [];
  for (let i = 0; i < points.length - 1; i++) {
    const [ax, ay] = points[i], [bx, by] = points[i + 1];
    const dx = bx - ax, dy = by - ay, len = Math.hypot(dx, dy);
    const nx = -dy / len, ny = dx / len;
    normals.push([nx, ny]);
    offsets.push([ax + nx * half, ay + ny * half, bx + nx * half, by + ny * half]);
    offsets.push([ax - nx * half, ay - ny * half, bx - nx * half, by - ny * half]);
  }
  const intersect = (a, b) => {
    const [x1, y1, x2, y2] = a, [x3, y3, x4, y4] = b;
    const da = x2 - x1, db = y2 - y1, dc = x4 - x3, dd = y4 - y3;
    const den = da * dd - db * dc;
    if (Math.abs(den) < 1e-9) return [x2, y2];
    const t = ((x3 - x1) * dd - (y3 - y1) * dc) / den;
    return [x1 + t * da, y1 + t * db];
  };
  const n0 = normals[0], n1 = normals[1];
  const [p0, p1, p2] = points;
  const plusJoin = intersect(
    [p0[0] + n0[0] * half, p0[1] + n0[1] * half, p1[0] + n0[0] * half, p1[1] + n0[1] * half],
    [p1[0] + n1[0] * half, p1[1] + n1[1] * half, p2[0] + n1[0] * half, p2[1] + n1[1] * half]);
  const minusJoin = intersect(
    [p0[0] - n0[0] * half, p0[1] - n0[1] * half, p1[0] - n0[0] * half, p1[1] - n0[1] * half],
    [p1[0] - n1[0] * half, p1[1] - n1[1] * half, p2[0] - n1[0] * half, p2[1] - n1[1] * half]);
  return [
    [p0[0] + n0[0] * half, p0[1] + n0[1] * half],
    plusJoin,
    [p2[0] + n1[0] * half, p2[1] + n1[1] * half],
    [p2[0] - n1[0] * half, p2[1] - n1[1] * half],
    minusJoin,
    [p0[0] - n0[0] * half, p0[1] - n0[1] * half],
  ];
}
const checkPoly = strokePolygon([[11, 23.5], [19, 31.5], [33, 13]], 2.25);
function checkCov(px, py) {
  let inside = false;
  for (let i = 0, j = checkPoly.length - 1; i < checkPoly.length; j = i++) {
    const [xi, yi] = checkPoly[i], [xj, yj] = checkPoly[j];
    if (((yi > py) !== (yj > py)) && (px < (xj - xi) * (py - yi) / (yj - yi) + xi)) inside = !inside;
  }
  return inside;
}
const iconEntries = [
  { path: '_icons/minimize.png', type: tmpk.TYPE.PNG, width: W, height: H, data: makeIcon(W, H, { int: true, cov: minCov }), compressed: true },
  { path: '_icons/maximize.png', type: tmpk.TYPE.PNG, width: W, height: H, data: makeIcon(W, H, { int: true, cov: maxCov }), compressed: true },
  { path: '_icons/restore.png', type: tmpk.TYPE.PNG, width: W, height: H, data: makeIcon(W, H, { int: true, cov: restoreCov }), compressed: true },
  { path: '_icons/close.png', type: tmpk.TYPE.PNG, width: W, height: H, data: makeIcon(W, H, { int: false, cov: closeCov }), compressed: true },
  { path: '_icons/check.png', type: tmpk.TYPE.PNG, width: 44, height: 44, data: makeIcon(44, 44, { int: false, cov: checkCov }), compressed: true },
];

const config = [
  'title=Setup',
  'width=720',
  'height=520',
  'orientation=landscape',
  'appId=tmg.setup',
  '',
].join('\n');
const pack = tmpk.packEntries([
  { path: 'game.tslb', type: tmpk.TYPE.TSLB, data: compiled.buffer },
  { path: 'runtime.cfg', type: tmpk.TYPE.CFG, data: Buffer.from(config, 'utf8') },
  { path: '_font/kanit.png', type: tmpk.TYPE.PNG, width: atlas.width, height: atlas.height, data: atlas.data, compressed: true },
  { path: '_font/kanit.bin', type: tmpk.TYPE.FONT, data: tmpk.encodeFontTable(fontTable), compressed: true },
  ...iconEntries,
]);
fs.mkdirSync(path.dirname(out), { recursive: true });
fs.writeFileSync(out, pack);
console.log(`setup pack: ${out} (${pack.length} bytes, ${compiled.functions.length} functions)`);

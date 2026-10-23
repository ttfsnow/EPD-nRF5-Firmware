/* 功能扩展：待办/课程表、价签模板、图片轮播
 * 依赖 main.js 里的 write / EpdCmd / writeImage / sendProcessed / canvas / ctx
 */

function sleep(ms) { return new Promise(r => setTimeout(r, ms)); }

/* ================= 待办 / 课程表（结构化编辑） ================= */

function escapeHtmlAttr(s) {
  return String(s).replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;');
}

function listAddRow(time = '', text = '', done = false) {
  const box = document.getElementById('listRows');
  if (!box) return;
  if (box.children.length >= 10) { alert('最多 10 行（屏幕显示前 6 行）'); return; }
  const row = document.createElement('div');
  row.className = 'list-row' + (done ? ' done' : '');
  row.innerHTML = `
    <input class="lr-time" type="text" placeholder="09:00 / 周一" value="${escapeHtmlAttr(time)}" maxlength="10">
    <input class="lr-text" type="text" placeholder="内容" value="${escapeHtmlAttr(text)}" maxlength="30">
    <label class="mini" title="已完成"><input type="checkbox" class="lr-done" ${done ? 'checked' : ''}>完</label>
    <button type="button" class="tool-btn" title="删除此行" onclick="this.parentNode.remove()">✕</button>`;
  box.appendChild(row);
}

function listClearRows() {
  const box = document.getElementById('listRows');
  if (box) box.innerHTML = '';
}

function listCollectLines() {
  const lines = [];
  document.querySelectorAll('#listRows .list-row').forEach(row => {
    const t = row.querySelector('.lr-time').value.trim();
    const c = row.querySelector('.lr-text').value.trim();
    const done = row.querySelector('.lr-done').checked;
    if (!t && !c) return;
    let line = (t ? t + ' ' : '') + c;
    if (done) line = 'x ' + line;
    lines.push(line);
  });
  return lines;
}

function listInsertTemplate(type) {
  const data = {
    todo: [
      ['08:30', '晨会', true],
      ['09:00', '交房租', false],
      ['12:30', '买菜 · 牛奶', false],
      ['15:00', '和供应商对账', false],
      ['18:30', '健身', false],
      ['21:00', '给孩子读绘本', false]
    ],
    timetable: [
      ['周一', '08:00 数学 / 10:00 英语', false],
      ['周二', '08:00 语文 / 10:00 物理', false],
      ['周三', '08:00 英语 / 14:00 体育', false],
      ['周四', '08:00 数学 / 10:00 化学', false],
      ['周五', '08:00 语文 / 15:00 班会', false]
    ]
  };
  listClearRows();
  document.getElementById('listType').value = type;
  (data[type] || data.todo).forEach(r => listAddRow(r[0], r[1], r[2]));
  if (!document.getElementById('listRows').children.length) listAddRow();
}

async function sendList() {
  const lines = listCollectLines();
  if (!lines.length) { alert('清单为空，先添加几行再发送'); return; }
  const type = document.getElementById('listType').value;  // todo / timetable
  const mode = type === 'timetable' ? 4 : 3;

  const text = lines.join('\n');
  const bytes = new TextEncoder().encode(text);
  const max = 500;
  const payload = bytes.length > max ? bytes.slice(0, max) : bytes;
  if (bytes.length > max) addLog(`内容超过 ${max} 字节，已截断`);

  const mtu = parseInt(document.getElementById('mtusize').value) || 20;
  const chunk = Math.max(8, mtu - 6);

  addLog(`发送${type === 'timetable' ? '课程表' : '待办'}：${payload.length} 字节，分 ${Math.ceil(payload.length / chunk)} 包`);
  for (let off = 0; off < payload.length; off += chunk) {
    const part = Array.from(payload.slice(off, off + chunk));
    if (!await write(EpdCmd.SET_LIST, [off >> 8, off & 0xFF, ...part], true)) {
      addLog('发送失败，已中止');
      return;
    }
    setStatus(`清单: ${off + part.length}/${payload.length}`);
  }
  await write(EpdCmd.SET_LIST, [0xFF, 0xFF]);
  addLog('清单已保存到设备并开始刷新');

  // 切到对应显示模式（内部会带时间戳重绘）
  await syncTime(mode);
}

/* ================= 价签模板 ================= */

const CODE39 = {
  '0': 'nnnwwnwnn', '1': 'wnnwnnnnw', '2': 'nnwwnnnnw', '3': 'wnwwnnnnn', '4': 'nnnwwnnnw',
  '5': 'wnnwwnnnn', '6': 'nnwwwnnnn', '7': 'nnnwnnwnw', '8': 'wnnwnnwnn', '9': 'nnwwnnwnn',
  'A': 'wnnnnwnnw', 'B': 'nnwnnwnnw', 'C': 'wnwnnwnnn', 'D': 'nnnnwwnnw', 'E': 'wnnnwwnnn',
  'F': 'nnwnwwnnn', 'G': 'nnnnnwwnw', 'H': 'wnnnnwwnn', 'I': 'nnwnnwwnn', 'J': 'nnnnwwwnn',
  'K': 'wnnnnnnww', 'L': 'nnwnnnnww', 'M': 'wnwnnnnwn', 'N': 'nnnnwnnww', 'O': 'wnnnwnnwn',
  'P': 'nnwnwnnwn', 'Q': 'nnnnnnwww', 'R': 'wnnnnnwwn', 'S': 'nnwnnnwwn', 'T': 'nnnnwnwwn',
  'U': 'wwnnnnnnw', 'V': 'nwwnnnnnw', 'W': 'wwwnnnnnn', 'X': 'nwnnwnnnw', 'Y': 'wwnnwnnnn',
  'Z': 'nwwnwnnnn', '-': 'nwnnnnwnw', '.': 'wwnnnnwnn', ' ': 'nwwnnnwnn',
  '*': 'nwnnwnwnn', '$': 'nwnwnwnnn', '/': 'nwnwnnnwn', '+': 'nwnnnwnwn', '%': 'nnnwnwnnw'
};

function drawCode39(g, x, y, maxW, h, text) {
  const chars = ('*' + text.toUpperCase().replace(/[^0-9A-Z\-. $/+%]/g, '') + '*').split('');
  const elems = [];
  chars.forEach((c, i) => {
    const pat = CODE39[c] || CODE39['-'];
    for (let k = 0; k < 9; k++) elems.push({ bar: k % 2 === 0, wide: pat[k] === 'w' });
    if (i < chars.length - 1) elems.push({ bar: false, wide: false });
  });
  const modules = elems.reduce((s, e) => s + (e.wide ? 3 : 1), 0);
  const m = maxW / modules;
  if (m < 0.6) return false;

  let cx = x;
  g.fillStyle = '#000';
  elems.forEach(e => {
    const w = (e.wide ? 3 : 1) * m;
    if (e.bar) g.fillRect(cx, y, Math.max(1, w), h);
    cx += w;
  });
  return true;
}

function priceTagGetValues() {
  const v = id => (document.getElementById(id)?.value || '').trim();
  return {
    name: v('ptName') || '商品名称',
    spec: v('ptSpec'),
    price: v('ptPrice') || '0.0',
    orig: v('ptOrig'),
    unit: v('ptUnit'),
    sku: v('ptSku'),
    note: v('ptNote')
  };
}

/* 文本按最大宽度折行 */
function wrapLines(g, text, maxW) {
  const out = [];
  let line = '';
  for (const ch of text) {
    const test = line + ch;
    if (g.measureText(test).width > maxW && line) { out.push(line); line = ch; }
    else line = test;
  }
  if (line) out.push(line);
  return out;
}

/* 从 startSize 往下试字号，直到行数满足 maxLines */
function fitLines(g, text, maxW, maxLines, startSize, minSize, weight) {
  for (let size = startSize; size >= minSize; size--) {
    g.font = `${weight} ${size}px "Microsoft YaHei", "PingFang SC", sans-serif`;
    const lines = wrapLines(g, text, maxW);
    if (lines.length <= maxLines) return { size, lines };
  }
  g.font = `${weight} ${minSize}px "Microsoft YaHei", "PingFang SC", sans-serif`;
  return { size: minSize, lines: wrapLines(g, text, maxW).slice(0, maxLines) };
}

/* 价签固定版式：按 250x122 设计，等比缩放到任意画布，保证不会错乱 */
const PT_DESIGN = { W: 250, H: 122 };

function renderPriceTag() {
  const o = priceTagGetValues();
  const W = canvas.width, H = canvas.height;
  const DW = PT_DESIGN.W, DH = PT_DESIGN.H;
  const scale = Math.min(W / DW, H / DH);

  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.fillStyle = '#fff';
  ctx.fillRect(0, 0, W, H);

  ctx.save();
  ctx.translate((W - DW * scale) / 2, (H - DH * scale) / 2);
  ctx.scale(scale, scale);
  drawPriceTagDesign(ctx, o, DW, DH);
  ctx.restore();
  ctx.setTransform(1, 0, 0, 1, 0, 0);

  // 外框按整块画布画，避免非 250x122 画布留白显得杂乱
  ctx.strokeStyle = '#000';
  ctx.lineWidth = Math.max(1, Math.round(scale));
  ctx.strokeRect(1, 1, W - 2, H - 2);

  // 切到图片页，直接就能看到画布并发送
  document.querySelector('.seg[data-sub="picture"]')?.click();

  if (window.UI) UI.syncCanvasInfo();
  addLog('价签已生成到画布，可直接「发送到设备」');
}

function drawPriceTagDesign(g, o, W, H) {
  g.fillStyle = '#fff';
  g.fillRect(0, 0, W, H);
  g.textBaseline = 'top';

  const pad = 6;
  const priceW = 74;                 // 右侧价格栏
  const textX = pad + 3;
  const textW = W - priceW - textX - 11;
  const dividerX = W - priceW - 6;

  /* ---- 左侧：商品名（优先一行，放不下再折两行） ---- */
  let nameFit;
  g.font = `bold 19px "Microsoft YaHei", "PingFang SC", sans-serif`;
  if (g.measureText(o.name).width <= textW) {
    nameFit = { size: 19, lines: [o.name] };
  } else {
    nameFit = fitLines(g, o.name, textW, 2, 17, 12, 'bold');
  }
  g.fillStyle = '#000';
  g.textBaseline = 'top';
  let y = pad + 1;
  nameFit.lines.forEach(l => { g.fillText(l, textX, y); y += nameFit.size + 3; });

  /* 规格 / 备注 */
  g.font = `10px "Microsoft YaHei", "PingFang SC", sans-serif`;
  g.fillStyle = '#444';
  if (o.spec) { g.fillText(o.spec, textX, y + 1); y += 13; }
  if (o.note) { g.fillStyle = '#c02626'; g.fillText(o.note, textX, y + 1); y += 13; }

  /* ---- 左下：条码 + 编号 ---- */
  if (o.sku) {
    const barH = 20;
    const barY = H - pad - barH - 11;
    const ok = drawCode39(g, textX, barY, textW, barH, o.sku);
    g.font = `8px monospace`;
    g.fillStyle = '#000';
    g.fillText(o.sku, textX, barY + barH + 2);
    if (!ok) addLog('条码内容过长，未生成条码（建议 6 位以内）');
  }

  /* ---- 右侧价格栏 ---- */
  const panelX = W - priceW - pad;
  const panelW = priceW;

  g.strokeStyle = '#000';
  g.lineWidth = 1;
  g.beginPath();
  g.moveTo(dividerX, pad);
  g.lineTo(dividerX, H - pad);
  g.stroke();

  // 原价（划线）
  let py = pad + 3;
  if (o.orig) {
    g.font = `9px Arial, sans-serif`;
    g.fillStyle = '#888';
    const t = '原价 ' + o.orig;
    const tw = g.measureText(t).width;
    const tx = panelX + (panelW - tw) / 2;
    g.fillText(t, tx, py);
    g.strokeStyle = '#888';
    g.lineWidth = 0.8;
    g.beginPath();
    g.moveTo(tx, py + 7);
    g.lineTo(tx + tw, py + 7);
    g.stroke();
    g.strokeStyle = '#000';
    py += 15;
  }

  // 大字价格：¥ + 数字，超宽自动缩小
  let priceSize = 30;
  let yw, pw;
  for (;;) {
    g.font = `bold 11px Arial, sans-serif`;
    yw = g.measureText('¥').width;
    g.font = `bold ${priceSize}px Arial, sans-serif`;
    pw = g.measureText(o.price).width;
    if (yw + pw <= panelW - 8 || priceSize <= 14) break;
    priceSize -= 2;
  }
  const totalW = yw + pw;
  const px0 = panelX + (panelW - totalW) / 2;
  g.fillStyle = '#000';
  g.font = `bold 11px Arial, sans-serif`;
  g.fillText('¥', px0, py + priceSize * 0.3);
  g.font = `bold ${priceSize}px Arial, sans-serif`;
  g.fillText(o.price, px0 + yw, py);
  py += priceSize + 5;

  // 单位
  if (o.unit) {
    g.font = `9px "Microsoft YaHei", "PingFang SC", sans-serif`;
    const uw = g.measureText(o.unit).width;
    g.fillText(o.unit, panelX + (panelW - uw) / 2, py);
  }

  // 底部小字：日期
  const d = new Date();
  g.font = `7px monospace`;
  g.fillStyle = '#555';
  const ds = `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`;
  g.fillText(ds, panelX + (panelW - g.measureText(ds).width) / 2, H - pad - 8);
}

/* ================= 图片轮播（主机在线驱动） ================= */

const Slides = {
  files: [],
  running: false,
  idx: 0,
  pick(ev) {
    this.files = Array.from(ev.target.files || []);
    const box = document.getElementById('slideList');
    if (box) {
      box.innerHTML = this.files.map((f, i) => `<span class="chip">${i + 1}. ${f.name}</span>`).join(' ') || '未选择图片';
    }
  },
  async start() {
    if (this.running) return;
    if (!this.files.length) { alert('请先选择要轮播的图片（可多选）'); return; }
    const sec = Math.max(5, parseInt(document.getElementById('slideInterval').value) || 30);
    this.running = true;
    this.idx = 0;
    addLog(`轮播开始：${this.files.length} 张，间隔 ${sec}s（需保持蓝牙连接）`);
    document.getElementById('slideStart').disabled = true;
    document.getElementById('slideStop').disabled = false;

    while (this.running) {
      const f = this.files[this.idx % this.files.length];
      await drawFileToCanvas(f);
      const mode = document.getElementById('ditherMode').value;
      const driver = document.getElementById('epddriver').value;
      const data = processImageData(ctx.getImageData(0, 0, canvas.width, canvas.height), mode);
      setStatus(`轮播 ${this.idx % this.files.length + 1}/${this.files.length}: ${f.name}`);
      await sendProcessed(data, mode, driver);
      addLog(`已推送：${f.name}`);
      this.idx++;
      if (!this.running) break;
      await sleep(sec * 1000);
    }
    document.getElementById('slideStart').disabled = false;
    document.getElementById('slideStop').disabled = true;
  },
  stop() {
    if (!this.running) return;
    this.running = false;
    addLog('轮播已停止');
  }
};

function drawFileToCanvas(file) {
  return new Promise((resolve) => {
    const img = new Image();
    img.onload = () => {
      const cw = canvas.width, ch = canvas.height;
      ctx.fillStyle = '#fff';
      ctx.fillRect(0, 0, cw, ch);
      const s = Math.max(cw / img.width, ch / img.height);
      const w = img.width * s, h = img.height * s;
      ctx.drawImage(img, (cw - w) / 2, (ch - h) / 2, w, h);
      URL.revokeObjectURL(img.src);
      resolve();
    };
    img.onerror = () => resolve();
    img.src = URL.createObjectURL(file);
  });
}

/* 初始化清单编辑器：默认 3 行 */
document.addEventListener('DOMContentLoaded', () => {
  listAddRow();
  listAddRow();
  listAddRow();
});

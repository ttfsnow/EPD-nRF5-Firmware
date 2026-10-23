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
    note: v('ptNote'),
    promo: v('ptPromo') || '今日特价',
    member: v('ptMember')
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

/* 价签版式：按画布实际尺寸自适应（横竖屏、任意分辨率均满幅排版） */
const PT_RED = '#ff0000';
const PT_YELLOW = '#ffff00';
const PT_FONT = '"Microsoft YaHei", "PingFang SC", sans-serif';

/* ---- 公共绘制块 ---- */

/* 色带横幅：bg 底色 + 居中反白字 */
function ptBanner(g, x, y, w, h, text, bg, fg, size = 12, weight = 'bold') {
  g.fillStyle = bg;
  g.fillRect(x, y, w, h);
  if (!text) return;
  g.font = `${weight} ${size}px "Microsoft YaHei", "PingFang SC", sans-serif`;
  const tw = g.measureText(text).width;
  g.fillStyle = fg;
  g.textBaseline = 'middle';
  g.fillText(text, x + (w - tw) / 2, y + h / 2 + 1);
  g.textBaseline = 'top';
}

/* 大字价格：¥ 前缀 + 数字，超宽自动缩小；cx 为中心 x，返回占用高度 */
function ptBigPrice(g, price, cx, y, maxW, startSize, minSize, color, prefixSize = 12) {
  let size = startSize, yw, pw;
  for (;;) {
    g.font = `bold ${prefixSize}px Arial, sans-serif`;
    yw = g.measureText('¥').width;
    g.font = `bold ${size}px Arial, sans-serif`;
    pw = g.measureText(price).width;
    if (yw + pw <= maxW || size <= minSize) break;
    size -= 2;
  }
  const totalW = yw + pw;
  const x0 = cx - totalW / 2;
  g.fillStyle = color;
  g.font = `bold ${prefixSize}px Arial, sans-serif`;
  g.fillText('¥', x0, y + size * 0.32);
  g.font = `bold ${size}px Arial, sans-serif`;
  g.fillText(price, x0 + yw, y);
  return size + 4;
}

/* 划线价（原价 / 非会员价），cx 为中心 x；未画返回 0 */
function ptStrikethrough(g, label, price, cx, y, color = '#888', size = 9) {
  if (!price) return 0;
  g.font = `${size}px Arial, sans-serif`;
  const t = `${label} ${price}`;
  const tw = g.measureText(t).width;
  const x = cx - tw / 2;
  g.fillStyle = color;
  g.fillText(t, x, y);
  g.strokeStyle = color;
  g.lineWidth = 0.8;
  g.beginPath();
  g.moveTo(x, y + size * 0.7);
  g.lineTo(x + tw, y + size * 0.7);
  g.stroke();
  return size + 5;
}

/* Code39 条码 + 编号文字，返回占用高度 */
let PT_QUIET = false;   // 缩略图渲染时静默，不写日志
function ptBarcode(g, o, x, y, maxW, h) {
  if (!o.sku) return 0;
  const ok = drawCode39(g, x, y, maxW, h, o.sku);
  const fs = Math.max(7, Math.min(16, Math.round(h * 0.4)));
  g.font = `${fs}px monospace`;
  g.fillStyle = '#000';
  g.fillText(o.sku, x, y + h + 2);
  if (!ok && !PT_QUIET) addLog('条码内容过长，未生成条码（建议 6 位以内）');
  return h + 10;
}

function ptTodayStr() {
  const d = new Date();
  return `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`;
}

/* ---- 版面工具 ---- */

/* 内边距随画布缩放 */
function ptPad(W, H) { return Math.max(3, Math.round(Math.min(W, H) * 0.03)); }

/* 圆角矩形路径（兼容无 roundRect 的环境） */
function ptRoundRect(g, x, y, w, h, r) {
  r = Math.max(0, Math.min(r, w / 2, h / 2));
  g.beginPath();
  if (g.roundRect) { g.roundRect(x, y, w, h, r); return; }
  g.moveTo(x + r, y);
  g.arcTo(x + w, y, x + w, y + h, r);
  g.arcTo(x + w, y + h, x, y + h, r);
  g.arcTo(x, y + h, x, y, r);
  g.arcTo(x, y, x + w, y, r);
  g.closePath();
}

/* 字号取整（下限 7px） */
function ptFont(px, weight) {
  const s = Math.max(7, Math.round(px));
  return weight ? `${weight} ${s}px ${PT_FONT}` : `${s}px ${PT_FONT}`;
}

/* ---- 示例数据：空表单时缩略图用它预览，「填入示例」按钮也用它 ---- */
const PT_SAMPLE = {
  name: '云南褚橙',
  spec: '5kg / 云南玉溪',
  price: '29.9',
  orig: '39.9',
  unit: '元/箱',
  sku: 'HM299',
  note: '限时特惠',
  promo: '今日特价',
  member: '25.9'
};

/* 预览取值：用户填了的字段优先，空字段回落到示例数据 */
function ptPreviewValues() {
  const raw = id => (document.getElementById(id)?.value || '').trim();
  return {
    name: raw('ptName') || PT_SAMPLE.name,
    spec: raw('ptSpec') || PT_SAMPLE.spec,
    price: raw('ptPrice') || PT_SAMPLE.price,
    orig: raw('ptOrig') || PT_SAMPLE.orig,
    unit: raw('ptUnit') || PT_SAMPLE.unit,
    sku: raw('ptSku') || PT_SAMPLE.sku,
    note: raw('ptNote') || PT_SAMPLE.note,
    promo: raw('ptPromo') || PT_SAMPLE.promo,
    member: raw('ptMember') || PT_SAMPLE.member
  };
}

/* 「填入示例」按钮：把示例数据写进表单，方便在此基础上修改 */
function priceTagFillSample() {
  const set = (id, v) => { const el = document.getElementById(id); if (el) el.value = v; };
  set('ptName', PT_SAMPLE.name);
  set('ptSpec', PT_SAMPLE.spec);
  set('ptPrice', PT_SAMPLE.price);
  set('ptOrig', PT_SAMPLE.orig);
  set('ptUnit', PT_SAMPLE.unit);
  set('ptSku', PT_SAMPLE.sku);
  set('ptNote', PT_SAMPLE.note);
  set('ptPromo', PT_SAMPLE.promo);
  set('ptMember', PT_SAMPLE.member);
  ptRenderThumbs();
  addLog('价签：已填入示例数据，可在此基础上修改');
}

/* ---- 模板 1：经典白底（横屏左右分栏 / 竖屏上下堆叠，自适应尺寸） ---- */
function ptDrawClassic(g, o, W, H) {
  g.fillStyle = '#fff';
  g.fillRect(0, 0, W, H);
  g.textBaseline = 'top';

  const pad = ptPad(W, H);
  const portrait = H > W;
  const barH = o.sku ? Math.round(H * 0.16) : 0;
  const skuH = o.sku ? Math.round(H * 0.06) : 0;
  const barY = H - pad - barH - skuH;

  if (portrait) {
    /* 竖屏：名称 / 规格 / 备注 → 居中价格 → 底部条码 */
    let y = pad;
    const nameFit = fitLines(g, o.name, W - pad * 2, 2, W * 0.12, 10, 'bold');
    g.fillStyle = '#000';
    nameFit.lines.forEach(l => { g.fillText(l, pad, y); y += nameFit.size + 3; });
    g.font = ptFont(H * 0.06);
    g.fillStyle = '#444';
    if (o.spec) { g.fillText(o.spec, pad, y); y += H * 0.07; }
    if (o.note) { g.fillStyle = '#c02626'; g.fillText(o.note, pad, y); y += H * 0.07; }

    const pcx = W / 2;
    let py = Math.max(y + H * 0.02, H * 0.42);
    py += ptStrikethrough(g, '原价', o.orig, pcx, py, '#888', Math.max(8, H * 0.06));
    py += ptBigPrice(g, o.price, pcx, py, W - pad * 2, H * 0.22, 16, '#000', Math.max(9, H * 0.08)) + Math.round(H * 0.03);
    if (o.unit) {
      g.font = ptFont(H * 0.07);
      const uw = g.measureText(o.unit).width;
      g.fillStyle = '#000';
      g.fillText(o.unit, pcx - uw / 2, py);
    }
  } else {
    /* 横屏：左信息 + 右价格栏 */
    const priceW = Math.round(W * 0.30);
    const textX = pad + Math.round(W * 0.012);
    const textW = W - priceW - textX - Math.round(W * 0.045);
    const dividerX = W - priceW - Math.round(W * 0.024);

    let nameFit;
    const startName = Math.max(12, Math.round(H * 0.156));
    g.font = ptFont(startName, 'bold');
    if (g.measureText(o.name).width <= textW) {
      nameFit = { size: startName, lines: [o.name] };
    } else {
      nameFit = fitLines(g, o.name, textW, 2, startName - 2, 10, 'bold');
    }
    g.fillStyle = '#000';
    let y = pad + 1;
    nameFit.lines.forEach(l => { g.fillText(l, textX, y); y += nameFit.size + 3; });

    g.font = ptFont(H * 0.082);
    g.fillStyle = '#444';
    if (o.spec) { g.fillText(o.spec, textX, y + 1); y += Math.round(H * 0.107); }
    if (o.note) { g.fillStyle = '#c02626'; g.fillText(o.note, textX, y + 1); }

    const panelX = W - priceW - pad;
    const panelW = priceW;
    const pcx = panelX + panelW / 2;

    g.strokeStyle = '#000';
    g.lineWidth = Math.max(1, Math.round(Math.min(W, H) / 120));
    g.beginPath();
    g.moveTo(dividerX, pad);
    g.lineTo(dividerX, H - pad);
    g.stroke();

    let py = pad + Math.round(H * 0.025);
    py += ptStrikethrough(g, '原价', o.orig, pcx, py, '#888', Math.max(8, H * 0.074));
    py += ptBigPrice(g, o.price, pcx, py, panelW - Math.round(W * 0.032), H * 0.246, 14, '#000', Math.max(9, H * 0.09)) + Math.round(H * 0.04);
    if (o.unit) {
      g.font = ptFont(H * 0.074);
      const uw = g.measureText(o.unit).width;
      g.fillText(o.unit, pcx - uw / 2, py);
    }

    g.font = `${Math.max(6, Math.round(H * 0.057))}px monospace`;
    g.fillStyle = '#555';
    const ds = ptTodayStr();
    g.fillText(ds, pcx - g.measureText(ds).width / 2, H - pad - Math.round(H * 0.066));
  }

  if (o.sku) ptBarcode(g, o, portrait ? pad : pad + Math.round(W * 0.012), barY, portrait ? W - pad * 2 : W - Math.round(W * 0.30) - pad * 2 - Math.round(W * 0.05), barH);
}

/* ---- 模板 2：促销红标（盒马 / 永辉特价签风格） ---- */
function ptDrawPromo(g, o, W, H) {
  g.fillStyle = '#fff';
  g.fillRect(0, 0, W, H);
  g.textBaseline = 'top';

  const pad = ptPad(W, H);
  const portrait = H > W;
  const bannerH = Math.max(14, Math.round(H * 0.155));
  const barH = o.sku ? Math.round(H * 0.15) : 0;
  const skuH = o.sku ? Math.round(H * 0.055) : 0;
  const bodyTop = bannerH + Math.round(H * 0.035);

  /* 顶部红色促销横幅（右角日期） */
  ptBanner(g, 0, 0, W, bannerH, o.promo, PT_RED, '#fff', bannerH * 0.62);
  g.font = `${Math.max(6, Math.round(H * 0.05))}px monospace`;
  g.fillStyle = '#fff';
  const ds = ptTodayStr();
  g.fillText(ds, W - pad - g.measureText(ds).width, bannerH * 0.32);

  /* 名称 + 规格 */
  const infoW = portrait ? W - pad * 2 : Math.round(W * 0.5) - pad;
  const nameFit = fitLines(g, o.name, infoW, 2, H * 0.13, 9, 'bold');
  g.fillStyle = '#000';
  let y = bodyTop;
  nameFit.lines.forEach(l => { g.fillText(l, pad, y); y += nameFit.size + 2; });
  if (o.spec) { g.font = ptFont(H * 0.07); g.fillStyle = '#444'; g.fillText(o.spec, pad, y + 1); }

  /* 价格面板 */
  if (portrait) {
    const pcx = W / 2;
    let py = Math.max(y + H * 0.02, H * 0.42);
    py += ptStrikethrough(g, '原价', o.orig, pcx, py, '#000', Math.max(8, H * 0.065));
    py += ptBigPrice(g, o.price, pcx, py, W - pad * 2, H * 0.21, 14, PT_RED, Math.max(9, H * 0.08)) + 2;
    if (o.unit) { g.font = ptFont(H * 0.07); const uw = g.measureText(o.unit).width; g.fillStyle = '#000'; g.fillText(o.unit, pcx - uw / 2, py); }
  } else {
    const panelX = Math.round(W * 0.56);
    const panelW = W - panelX - pad;
    const pcx = panelX + panelW / 2;
    let py = bodyTop + 2;
    py += ptStrikethrough(g, '原价', o.orig, pcx, py, '#000', Math.max(8, H * 0.07));
    py += ptBigPrice(g, o.price, pcx, py, panelW - 4, H * 0.213, 14, PT_RED, Math.max(9, H * 0.085)) + 2;
    if (o.unit) { g.font = ptFont(H * 0.07); const uw = g.measureText(o.unit).width; g.fillStyle = '#000'; g.fillText(o.unit, pcx - uw / 2, py); }
    /* 浅分隔线 */
    g.strokeStyle = '#000';
    g.lineWidth = Math.max(1, Math.round(Math.min(W, H) / 200));
    g.beginPath();
    g.moveTo(Math.round(W * 0.545), bodyTop);
    g.lineTo(Math.round(W * 0.545), H - pad - barH - skuH - Math.round(H * 0.02));
    g.stroke();
  }

  if (o.sku) ptBarcode(g, o, pad, H - pad - barH - skuH, W - pad * 2, barH);
}

/* ---- 模板 3：会员专享（山姆 / 七鲜会员签风格） ---- */
function ptDrawMember(g, o, W, H) {
  g.fillStyle = '#fff';
  g.fillRect(0, 0, W, H);
  g.textBaseline = 'top';

  const pad = ptPad(W, H);
  const portrait = H > W;
  const bannerH = Math.max(13, Math.round(H * 0.145));
  const barH = o.sku ? Math.round(H * 0.15) : 0;
  const skuH = o.sku ? Math.round(H * 0.055) : 0;
  const bodyTop = bannerH + Math.round(H * 0.03);

  /* 顶部黑色横带：会员价标识 */
  g.fillStyle = '#000';
  g.fillRect(0, 0, W, bannerH);
  g.font = ptFont(bannerH * 0.6, 'bold');
  g.fillStyle = '#fff';
  g.fillText('会员价', pad, bannerH * 0.2);
  g.font = `${Math.max(6, Math.round(H * 0.05))}px monospace`;
  g.fillText('MEMBER PRICE', W - pad - g.measureText('MEMBER PRICE').width, bannerH * 0.32);

  const featured = o.member || o.price;          // 有会员价时主推会员价
  const nonMember = o.member ? o.price : o.orig; // 另一侧价

  /* 名称 + 规格 */
  const infoW = portrait ? W - pad * 2 : Math.round(W * 0.48) - pad;
  const nameFit = fitLines(g, o.name, infoW, 2, H * 0.13, 9, 'bold');
  g.fillStyle = '#000';
  let y = bodyTop;
  nameFit.lines.forEach(l => { g.fillText(l, pad, y); y += nameFit.size + 2; });
  if (o.spec) { g.font = ptFont(H * 0.07); g.fillStyle = '#444'; g.fillText(o.spec, pad, y + 1); }

  /* 价格区 */
  if (portrait) {
    const pcx = W / 2;
    let py = Math.max(y + H * 0.02, H * 0.4);
    py += ptBigPrice(g, featured, pcx, py, W - pad * 2, H * 0.23, 16, PT_RED, Math.max(9, H * 0.08)) + 1;
    if (o.unit) { g.font = ptFont(H * 0.07); const uw = g.measureText(o.unit).width; g.fillStyle = '#000'; g.fillText(o.unit, pcx - uw / 2, py); py += Math.round(H * 0.09); }
    ptStrikethrough(g, '非会员', nonMember, pcx, py, '#000', Math.max(8, H * 0.06));
  } else {
    const panelX = Math.round(W * 0.53);
    const panelW = W - panelX - pad;
    const pcx = panelX + panelW / 2;
    let py = bodyTop + 1;
    py += ptBigPrice(g, featured, pcx, py, panelW - 4, H * 0.23, 16, PT_RED, Math.max(9, H * 0.09)) + 1;
    if (o.unit) { g.font = ptFont(H * 0.07); const uw = g.measureText(o.unit).width; g.fillStyle = '#000'; g.fillText(o.unit, pcx - uw / 2, py); py += Math.round(H * 0.09); }
    ptStrikethrough(g, '非会员', nonMember, pcx, py, '#000', Math.max(8, H * 0.065));
  }

  if (o.sku) ptBarcode(g, o, pad, H - pad - barH - skuH, W - pad * 2, barH);
}

/* ---- 模板 4：大字特价（沃尔玛 Rollback 风格，黄底大价格） ---- */
function ptDrawRollback(g, o, W, H) {
  g.fillStyle = '#fff';
  g.fillRect(0, 0, W, H);
  g.textBaseline = 'top';

  const pad = ptPad(W, H);
  const portrait = H > W;
  const barH = o.sku ? Math.round(H * 0.13) : 0;
  const skuH = o.sku ? Math.round(H * 0.05) : 0;

  /* 顶部：名称（左，一行）+ 划线原价（右） */
  const nameMaxW = portrait ? W - pad * 2 : Math.round(W * 0.68);
  const nameFit = fitLines(g, o.name, nameMaxW, 1, H * 0.12, 8, 'bold');
  g.fillStyle = '#000';
  g.fillText(nameFit.lines[0], pad, pad);
  if (o.orig) {
    const fs = Math.max(8, H * 0.07);
    g.font = `${fs}px Arial, sans-serif`;
    const t = '原价 ' + o.orig;
    const tw = g.measureText(t).width;
    const ty = portrait ? pad : pad + 1;
    const tx = W - pad - tw;
    g.fillStyle = '#888';
    g.fillText(t, tx, ty);
    g.strokeStyle = '#888';
    g.lineWidth = 0.8;
    g.beginPath();
    g.moveTo(tx, ty + fs * 0.65);
    g.lineTo(tx + tw, ty + fs * 0.65);
    g.stroke();
  }

  /* 红色促销语 */
  const promoY = pad + (portrait ? H * 0.14 : H * 0.11);
  g.font = ptFont(H * 0.085, 'bold');
  g.fillStyle = PT_RED;
  g.fillText(o.promo, pad, promoY);

  /* 黄色圆角大色块 + 黑字大价格 + 规格 / 单位小字 */
  const blockTop = promoY + H * 0.12;
  const blockBottom = H - pad - barH - skuH - Math.round(H * 0.015);
  const bh = Math.max(20, blockBottom - blockTop);
  const r = Math.max(3, Math.round(Math.min(W, H) * 0.03));
  g.fillStyle = PT_YELLOW;
  ptRoundRect(g, pad, blockTop, W - pad * 2, bh, r);
  g.fill();
  ptBigPrice(g, o.price, W / 2, blockTop + bh * 0.1, W - pad * 2 - Math.round(W * 0.04), bh * 0.55, 16, '#000', Math.max(10, H * 0.1));
  const sub = [o.spec, o.unit].filter(Boolean).join(' · ');
  if (sub) {
    g.font = ptFont(H * 0.065);
    const sw = g.measureText(sub).width;
    g.fillStyle = '#000';
    g.fillText(sub, W / 2 - sw / 2, blockBottom - H * 0.09);
  }

  if (o.sku) ptBarcode(g, o, pad, H - pad - barH - skuH, W - pad * 2, barH);
}

/* ---- 模板 5：极简黑白（双色屏安全） ---- */
function ptDrawMono(g, o, W, H) {
  g.fillStyle = '#fff';
  g.fillRect(0, 0, W, H);
  g.textBaseline = 'top';

  const pad = ptPad(W, H);
  const barH = o.sku ? Math.round(H * 0.14) : 0;
  const skuH = o.sku ? Math.round(H * 0.055) : 0;

  /* 名称一行 + 规格 */
  const nameFit = fitLines(g, o.name, W - pad * 2, 1, H * 0.13, 8, 'bold');
  g.fillStyle = '#000';
  let y = pad;
  g.fillText(nameFit.lines[0], pad, y);
  y += nameFit.size + Math.round(H * 0.025);
  if (o.spec) {
    g.font = ptFont(H * 0.07);
    g.fillStyle = '#444';
    g.fillText(o.spec, pad, y);
    y += Math.round(H * 0.085);
  }

  /* 居中大字价格（黑） */
  const pcx = W / 2;
  let py = Math.max(y + H * 0.03, H * 0.3);
  py += ptBigPrice(g, o.price, pcx, py, W - pad * 2 - Math.round(W * 0.08), H * 0.28, 18, '#000', Math.max(10, H * 0.1));

  /* 单位 + 原价小字居中 */
  if (o.unit) {
    g.font = ptFont(H * 0.075);
    const uw = g.measureText(o.unit).width;
    g.fillStyle = '#000';
    g.fillText(o.unit, pcx - uw / 2, py);
    py += Math.round(H * 0.09);
  }
  ptStrikethrough(g, '原价', o.orig, pcx, py, '#000', Math.max(8, H * 0.065));

  if (o.sku) ptBarcode(g, o, pad, H - pad - barH - skuH, W - pad * 2, barH);
}

/* ---- 模板 6：惊爆价（红色圆角大块 + 白字超大价格） ---- */
function ptDrawHot(g, o, W, H) {
  g.fillStyle = '#fff';
  g.fillRect(0, 0, W, H);
  g.textBaseline = 'top';

  const pad = ptPad(W, H);
  const portrait = H > W;
  const barH = o.sku ? Math.round(H * 0.13) : 0;
  const skuH = o.sku ? Math.round(H * 0.05) : 0;

  /* 顶部：名称（左，一行）+ 划线原价（右） */
  const nameMaxW = Math.round(W * 0.66);
  const nameFit = fitLines(g, o.name, nameMaxW, 1, H * 0.12, 8, 'bold');
  g.fillStyle = '#000';
  g.fillText(nameFit.lines[0], pad, pad);
  if (o.orig) {
    const fs = Math.max(8, H * 0.07);
    g.font = `${fs}px Arial, sans-serif`;
    const t = '原价 ' + o.orig;
    const tw = g.measureText(t).width;
    const tx = W - pad - tw;
    g.fillStyle = '#888';
    g.fillText(t, tx, pad + 1);
    g.strokeStyle = '#888';
    g.lineWidth = 0.8;
    g.beginPath();
    g.moveTo(tx, pad + 1 + fs * 0.65);
    g.lineTo(tx + tw, pad + 1 + fs * 0.65);
    g.stroke();
  }

  /* 红色圆角大块：白字角标 + 超大价格 + 白字规格 / 单位 */
  const blockTop = pad + H * 0.16;
  const blockBottom = H - pad - barH - skuH - Math.round(H * 0.015);
  const bh = Math.max(20, blockBottom - blockTop);
  const r = Math.max(3, Math.round(Math.min(W, H) * 0.035));
  g.fillStyle = PT_RED;
  ptRoundRect(g, pad, blockTop, W - pad * 2, bh, r);
  g.fill();

  const ht = o.promo && o.promo !== '今日特价' ? o.promo : '惊爆价';
  g.font = ptFont(bh * 0.16, 'bold');
  g.fillStyle = '#fff';
  g.fillText(ht, pad + Math.round(W * 0.03), blockTop + bh * 0.08);

  ptBigPrice(g, o.price, W / 2, blockTop + bh * 0.28, W - pad * 2 - Math.round(W * 0.06), bh * 0.45, 16, '#fff', Math.max(10, H * 0.09));

  const sub = [o.spec, o.unit].filter(Boolean).join(' · ');
  if (sub) {
    g.font = ptFont(H * 0.06);
    const sw = g.measureText(sub).width;
    g.fillStyle = '#fff';
    g.fillText(sub, W / 2 - sw / 2, blockBottom - H * 0.085);
  }

  if (o.sku) ptBarcode(g, o, pad, H - pad - barH - skuH, W - pad * 2, barH);
}

/* ---- 模板 7：新品上市（黄色横幅 + 黑色大字价格） ---- */
function ptDrawFresh(g, o, W, H) {
  g.fillStyle = '#fff';
  g.fillRect(0, 0, W, H);
  g.textBaseline = 'top';

  const pad = ptPad(W, H);
  const portrait = H > W;
  const bannerH = Math.max(14, Math.round(H * 0.15));
  const barH = o.sku ? Math.round(H * 0.15) : 0;
  const skuH = o.sku ? Math.round(H * 0.055) : 0;
  const bodyTop = bannerH + Math.round(H * 0.035);

  /* 顶部黄色横幅：黑字「新品上市 · NEW」 */
  ptBanner(g, 0, 0, W, bannerH, '新品上市 · NEW', PT_YELLOW, '#000', bannerH * 0.62);

  /* 名称 + 规格 */
  const infoW = portrait ? W - pad * 2 : Math.round(W * 0.5) - pad;
  const nameFit = fitLines(g, o.name, infoW, 2, H * 0.13, 9, 'bold');
  g.fillStyle = '#000';
  let y = bodyTop;
  nameFit.lines.forEach(l => { g.fillText(l, pad, y); y += nameFit.size + 2; });
  if (o.spec) { g.font = ptFont(H * 0.07); g.fillStyle = '#444'; g.fillText(o.spec, pad, y + 1); }

  /* 价格区：黑色大字 + 划线原价 + 单位 */
  if (portrait) {
    const pcx = W / 2;
    let py = Math.max(y + H * 0.02, H * 0.42);
    py += ptStrikethrough(g, '原价', o.orig, pcx, py, '#000', Math.max(8, H * 0.065));
    py += ptBigPrice(g, o.price, pcx, py, W - pad * 2, H * 0.2, 14, '#000', Math.max(9, H * 0.08)) + 2;
    if (o.unit) { g.font = ptFont(H * 0.07); const uw = g.measureText(o.unit).width; g.fillStyle = '#000'; g.fillText(o.unit, pcx - uw / 2, py); }
  } else {
    const panelX = Math.round(W * 0.54);
    const panelW = W - panelX - pad;
    const pcx = panelX + panelW / 2;
    let py = bodyTop + 2;
    py += ptStrikethrough(g, '原价', o.orig, pcx, py, '#000', Math.max(8, H * 0.07));
    py += ptBigPrice(g, o.price, pcx, py, panelW - 4, H * 0.19, 14, '#000', Math.max(9, H * 0.085)) + 2;
    if (o.unit) { g.font = ptFont(H * 0.07); const uw = g.measureText(o.unit).width; g.fillStyle = '#000'; g.fillText(o.unit, pcx - uw / 2, py); }
  }

  if (o.sku) ptBarcode(g, o, pad, H - pad - barH - skuH, W - pad * 2, barH);
}

/* ---- 模板注册表 ---- */
const PT_TEMPLATES = [
  { id: 'classic',  label: '经典白底', needs: [],                fields: ['name', 'spec', 'price', 'orig', 'unit', 'sku', 'note'],   draw: ptDrawClassic },
  { id: 'promo',    label: '促销红标', needs: ['red'],           fields: ['name', 'spec', 'promo', 'price', 'orig', 'unit', 'sku'],  draw: ptDrawPromo },
  { id: 'hot',      label: '惊爆价',   needs: ['red'],           fields: ['name', 'spec', 'promo', 'price', 'orig', 'unit', 'sku'],  draw: ptDrawHot },
  { id: 'member',   label: '会员专享', needs: ['red'],           fields: ['name', 'spec', 'member', 'price', 'orig', 'unit', 'sku'], draw: ptDrawMember },
  { id: 'rollback', label: '大字特价', needs: ['red', 'yellow'], fields: ['name', 'spec', 'promo', 'price', 'orig', 'unit', 'sku'],  draw: ptDrawRollback },
  { id: 'fresh',    label: '新品上市', needs: ['yellow'],        fields: ['name', 'spec', 'price', 'orig', 'unit', 'sku'],          draw: ptDrawFresh },
  { id: 'mono',     label: '极简黑白', needs: [],                fields: ['name', 'spec', 'price', 'orig', 'unit', 'sku'],          draw: ptDrawMono },
];

let PT_CURRENT = 'classic';

function ptCurrentTemplate() {
  return PT_TEMPLATES.find(t => t.id === PT_CURRENT) || PT_TEMPLATES[0];
}

/* 当前颜色模式支持的价签用色 */
function ptColorSupport(mode) {
  if (mode === 'threeColor' || mode === 'threeColor2bpp') return ['red'];
  if (mode === 'fourColor' || mode === 'sixColor') return ['red', 'yellow'];
  return [];
}

function ptNeedsLabel(needs) {
  if (needs.includes('yellow')) return '需四色屏';
  if (needs.includes('red')) return '需三色屏';
  return '黑白屏可用';
}

function renderPriceTag() {
  const o = priceTagGetValues();
  const tpl = ptCurrentTemplate();
  const W = canvas.width, H = canvas.height;

  /* 颜色模式检查：模板需要的色当前模式没有时，询问是否自动切换 */
  const modeSel = document.getElementById('ditherMode');
  const mode = modeSel?.value || 'blackWhiteColor';
  const modeNames = { blackWhiteColor: '双色黑白', threeColor: '三色', threeColor2bpp: '三色(2bpp)', fourColor: '四色', sixColor: '六色' };
  const missing = tpl.needs.filter(c => !ptColorSupport(mode).includes(c));
  if (missing.length) {
    const target = missing.includes('yellow') ? 'fourColor' : 'threeColor';
    if (confirm(`模板「${tpl.label}」需要${missing.join('、')}色，当前颜色模式为「${modeNames[mode] || mode}」。\n\n是否自动切换到「${modeNames[target]}」？\n（点「取消」将按当前模式生成，彩色区域会被抖成灰点）`)) {
      modeSel.value = target;
      addLog(`价签：颜色模式已切换为「${modeNames[target]}」，发送前注意与屏幕型号匹配`);
    }
  }

  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.fillStyle = '#fff';
  ctx.fillRect(0, 0, W, H);

  /* 版式按画布实际尺寸满幅绘制（横竖屏自适应） */
  tpl.draw(ctx, o, W, H);

  // 切到图片页，直接就能看到画布并发送
  document.querySelector('.seg[data-sub="picture"]')?.click();

  if (window.UI) UI.syncCanvasInfo();
  addLog(`价签（${tpl.label}）已生成到画布，可直接「发送到设备」`);
}

/* ---- 模板选择缩略图（空表单时用示例数据预览） ---- */
function ptRenderThumb(cnv, tpl) {
  const g = cnv.getContext('2d');
  g.setTransform(1, 0, 0, 1, 0, 0);
  g.fillStyle = '#fff';
  g.fillRect(0, 0, cnv.width, cnv.height);
  const quiet = PT_QUIET;
  PT_QUIET = true;
  try { tpl.draw(g, ptPreviewValues(), cnv.width, cnv.height); }
  finally { PT_QUIET = quiet; }
}

function ptRenderThumbs() {
  PT_TEMPLATES.forEach(t => {
    const cnv = document.querySelector(`#ptTplGrid canvas[data-tpl="${t.id}"]`);
    if (cnv) ptRenderThumb(cnv, t);
  });
}

function ptSelectTemplate(id, silent) {
  PT_CURRENT = id;
  const tpl = ptCurrentTemplate();
  document.querySelectorAll('#ptTplGrid .pt-tpl').forEach(b => {
    b.classList.toggle('active', b.dataset.tpl === id);
  });
  /* 按模板显示 / 隐藏字段 */
  document.querySelectorAll('[data-subpane="price"] [data-field]').forEach(el => {
    el.style.display = tpl.fields.includes(el.dataset.field) ? '' : 'none';
  });
  if (!silent) {
    const mode = document.getElementById('ditherMode')?.value || 'blackWhiteColor';
    const missing = tpl.needs.filter(c => !ptColorSupport(mode).includes(c));
    if (missing.length) addLog(`模板「${tpl.label}」需要${missing.join('、')}色（${ptNeedsLabel(tpl.needs)}），生成时会提示切换颜色模式`);
  }
}

let ptThumbTimer = null;
function ptInitTemplates() {
  const grid = document.getElementById('ptTplGrid');
  if (!grid) return;
  grid.innerHTML = '';
  PT_TEMPLATES.forEach(t => {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'pt-tpl';
    btn.dataset.tpl = t.id;
    btn.title = t.label;
    const cnv = document.createElement('canvas');
    cnv.width = 250;
    cnv.height = 122;
    cnv.dataset.tpl = t.id;
    const lab = document.createElement('span');
    lab.className = 'pt-tpl-label';
    lab.textContent = t.label;
    const chip = document.createElement('span');
    chip.className = 'pt-tpl-chip';
    chip.textContent = ptNeedsLabel(t.needs);
    btn.appendChild(cnv);
    btn.appendChild(lab);
    btn.appendChild(chip);
    btn.addEventListener('click', () => ptSelectTemplate(t.id));
    grid.appendChild(btn);
  });
  /* 表单内容变化时刷新缩略图（防抖） */
  ['ptName', 'ptSpec', 'ptPrice', 'ptOrig', 'ptUnit', 'ptSku', 'ptNote', 'ptPromo', 'ptMember'].forEach(id => {
    document.getElementById(id)?.addEventListener('input', () => {
      clearTimeout(ptThumbTimer);
      ptThumbTimer = setTimeout(ptRenderThumbs, 200);
    });
  });
  ptSelectTemplate('classic', true);
  ptRenderThumbs();
}

/* 脚本在 body 末尾加载，DOM 已就绪 */
ptInitTemplates();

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

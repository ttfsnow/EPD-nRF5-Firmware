/* 界面层：主题、标签页、设备卡片、进度与提示
 * 只做展示与交互，不改动 BLE 协议（协议部分仍在 main.js）
 */
const UI = {
  el(id) { return document.getElementById(id); },

  init() {
    this.initTheme();
    this.initTabs();
    this.initModelLabel();
    this.initStatusObserver();
    this.el('themeToggle')?.addEventListener('click', () => this.toggleTheme());
    this.applyModelLabel();
  },

  /* ---------- 主题 ---------- */
  initTheme() {
    const saved = localStorage.getItem('epd-theme');
    const prefersDark = window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches;
    const theme = saved || (prefersDark ? 'dark' : 'light');
    this.setTheme(theme);
  },

  setTheme(theme) {
    document.documentElement.setAttribute('data-theme', theme);
    localStorage.setItem('epd-theme', theme);
    const btn = this.el('themeToggle');
    if (btn) btn.textContent = theme === 'dark' ? '☀️' : '🌙';
  },

  toggleTheme() {
    const cur = document.documentElement.getAttribute('data-theme') === 'dark' ? 'light' : 'dark';
    this.setTheme(cur);
  },

  /* ---------- 标签页 ---------- */
  initTabs() {
    // 一级：内容 / 显示 / 设备
    const tabs = Array.from(document.querySelectorAll('.tab'));
    const panes = Array.from(document.querySelectorAll('.tabpane'));
    const activate = (name) => {
      tabs.forEach(t => t.classList.toggle('active', t.dataset.tab === name));
      panes.forEach(p => p.classList.toggle('active', p.dataset.pane === name));
      localStorage.setItem('epd-tab', name);
    };
    tabs.forEach(t => t.addEventListener('click', () => activate(t.dataset.tab)));
    const saved = localStorage.getItem('epd-tab');
    if (saved && panes.some(p => p.dataset.pane === saved)) activate(saved);

    // 二级：图片 / 待办课表 / 价签
    const segs = Array.from(document.querySelectorAll('.seg'));
    const subs = Array.from(document.querySelectorAll('.subpane'));
    const activateSub = (name) => {
      segs.forEach(s => s.classList.toggle('active', s.dataset.sub === name));
      subs.forEach(p => p.classList.toggle('active', p.dataset.subpane === name));
      localStorage.setItem('epd-sub', name);
    };
    segs.forEach(s => s.addEventListener('click', () => activateSub(s.dataset.sub)));
    const savedSub = localStorage.getItem('epd-sub');
    if (savedSub && subs.some(p => p.dataset.subpane === savedSub)) activateSub(savedSub);
  },

  /* ---------- 设备卡片 ---------- */
  onConnected(info) {
    this.connected = true;
    const chip = this.el('connChip');
    if (chip) {
      chip.textContent = '已连接';
      chip.classList.add('on');
    }
    if (this.el('devName')) this.el('devName').textContent = info.name || '—';
    if (this.el('devVersion')) this.el('devVersion').textContent = '0x' + (info.version || 0).toString(16);
    if (this.el('fwVersionTag')) this.el('fwVersionTag').textContent = '固件 0x' + (info.version || 0).toString(16);
    this.applyModelLabel();
  },

  onDisconnected() {
    this.connected = false;
    const chip = this.el('connChip');
    if (chip) {
      chip.textContent = '未连接';
      chip.classList.remove('on');
    }
    ['devName', 'devVersion', 'devMtu', 'devBattery'].forEach(id => {
      const el = this.el(id);
      if (el) el.textContent = '—';
    });
    if (this.el('fwVersionTag')) this.el('fwVersionTag').textContent = '未连接';
  },

  /* 型号下拉变化时更新卡片 */
  initModelLabel() {
    this.el('epddriver')?.addEventListener('change', () => this.applyModelLabel());
  },

  applyModelLabel() {
    const sel = this.el('epddriver');
    const dd = this.el('devModel');
    if (!sel || !dd) return;
    const opt = sel.options[sel.selectedIndex];
    dd.textContent = opt ? opt.textContent.replace('★ 推荐', '').trim() : '—';
  },

  /* 配置通知：型号/引脚/星期起始日 */
  onConfig(data) {
    if (data && data.length > 12 && this.el('weekStart')) {
      this.el('weekStart').value = String(data[12]);
    }
    this.applyModelLabel();
    this.syncCanvasInfo();
  },

  /* 文本通知：mtu=... / v=2.9 / t=... */
  onNotify(msg) {
    if (!msg) return;
    if (msg.startsWith('mtu=')) {
      const mtu = parseInt(msg.substring(4));
      if (!isNaN(mtu) && this.el('devMtu')) this.el('devMtu').textContent = String(mtu);
    }
    if (msg.startsWith('v=')) {
      const v = parseFloat(msg.substring(2));
      if (!isNaN(v)) this.showBattery(v);
    }
    this.syncCanvasInfo();
  },

  showBattery(volt) {
    const dd = this.el('devBattery');
    if (!dd) return;
    // 2.4V ~ 3.3V 线性估算
    const pct = Math.max(0, Math.min(100, Math.round((volt - 2.4) / 0.9 * 100)));
    dd.textContent = `${volt.toFixed(1)} V · ${pct}%`;
  },

  /* 画布尺寸提示 */
  syncCanvasInfo() {
    const canvas = this.el('canvas');
    const info = this.el('canvasInfo');
    if (canvas && info) info.textContent = `${canvas.width} × ${canvas.height}`;
  },

  /* 发送进度：解析状态栏 “数据块: 12/345, ...” */
  initStatusObserver() {
    const status = this.el('status');
    const bar = this.el('sendProgress');
    if (!status || !bar) return;
    new MutationObserver(() => {
      const text = status.textContent || '';
      const m = text.match(/(\d+)\s*\/\s*(\d+)/);
      if (m) {
        const pct = Math.round(parseInt(m[1]) / Math.max(1, parseInt(m[2])) * 100);
        bar.style.width = pct + '%';
        if (pct >= 100) setTimeout(() => { bar.style.width = '0'; }, 1500);
      } else if (text.includes('完成')) {
        bar.style.width = '100%';
        setTimeout(() => { bar.style.width = '0'; }, 1500);
      }
    }).observe(status, { childList: true, characterData: true, subtree: true });
  },

  toast(text) {
    addLog(text);
  }
};

/* ============ 全局动作（inline onclick 使用） ============ */

async function setWeekStart(v) {
  const day = parseInt(v);
  if (await write(EpdCmd.SET_WEEK_START, [day])) {
    const names = ['周日', '周一', '周二', '周三', '周四', '周五', '周六'];
    addLog(`每周起始日已设为 ${names[day] || day}`);
  }
}

function applyRecommended() {
  const sel = document.getElementById('epddriver');
  if (!sel) return;
  sel.value = '18';
  updateDitcherOptions();   // 同步画布与颜色模式（main.js）
  applyDither();
  setDriver();              // 写入板子（main.js）
  addLog('已应用推荐配置：2.13 寸三色 · SSD1680 横屏逆时针');
}

async function sysReset() {
  if (!confirm('确认重启设备？')) return;
  await write(EpdCmd.SYS_RESET);
}

async function sysSleep() {
  if (!confirm('确认让设备进入休眠？唤醒需要按下唤醒脚触发的按钮。')) return;
  await write(EpdCmd.SYS_SLEEP);
}

async function cfgErase() {
  if (!confirm('清除配置会还原为出厂引脚/型号并重启设备，确认继续？')) return;
  await write(EpdCmd.CFG_ERASE);
}

window.UI = UI;

/* ============ 供 main.js 调用 ============ */
window.uiOnConnected = (info) => UI.onConnected(info);
window.uiOnDisconnected = () => UI.onDisconnected();
window.uiOnConfig = (data) => UI.onConfig(data);
window.uiOnNotify = (msg) => UI.onNotify(msg);

document.addEventListener('DOMContentLoaded', () => UI.init());

let bleDevice, gattServer;
let epdService, epdCharacteristic;
let startTime, msgIndex, appVersion;
let canvas, ctx, textDecoder;
let paintManager, cropManager;
let rleSupport;
let flashReady = false;
let slotCommitResult = null;

const EpdCmd = {
  SET_PINS: 0x00,
  INIT: 0x01,
  CLEAR: 0x02,
  SEND_CMD: 0x03,
  SEND_DATA: 0x04,
  REFRESH: 0x05,
  SLEEP: 0x06,

  SET_TIME: 0x20,
  SET_WEEK_START: 0x21,

  WRITE_IMG: 0x30, // v1.6

  SET_LIST: 0xA0, // 待办/课程表文本
  SLOT: 0xA1,     // 外置 Flash 槽位

  SET_CONFIG: 0x90,
  SYS_RESET: 0x91,
  SYS_SLEEP: 0x92,
  CFG_ERASE: 0x99,
};

// 画布尺寸与「设备 → 屏幕型号」中的 data-size 一一对应，仅保留固件实际支持的型号尺寸
const canvasSizes = [
  { name: '2.9_296_128', width: 296, height: 128 },
  { name: '2.13_250_122', width: 250, height: 122 },
  { name: '2.13_128_250', width: 128, height: 250 },
  { name: 'small_240_360', width: 240, height: 360 },
  { name: '4.2_400_300', width: 400, height: 300 },
  { name: '5.83_600_448', width: 600, height: 448 },
  { name: '5.83_648_480', width: 648, height: 480 },
  { name: '7.5_640_384', width: 640, height: 384 },
  { name: '7.5_800_480', width: 800, height: 480 },
  { name: '7.5_880_528', width: 880, height: 528 },
];

function hex2bytes(hex) {
  for (var bytes = [], c = 0; c < hex.length; c += 2)
    bytes.push(parseInt(hex.substr(c, 2), 16));
  return new Uint8Array(bytes);
}

function bytes2hex(data) {
  return new Uint8Array(data).reduce(
    function (memo, i) {
      return memo + ("0" + i.toString(16)).slice(-2);
    }, "");
}

function intToHex(intIn) {
  let stringOut = ("0000" + intIn.toString(16)).substr(-4)
  return stringOut.substring(2, 4) + stringOut.substring(0, 2);
}

function resetVariables() {
  gattServer = null;
  epdService = null;
  epdCharacteristic = null;
  msgIndex = 0;
  rleSupport = false;
  flashReady = false;
  document.getElementById("log").value = '';
}

async function write(cmd, data, withResponse = true) {
  if (!epdCharacteristic) {
    addLog("服务不可用，请检查蓝牙连接");
    return false;
  }
  let payload = [cmd];
  if (data) {
    if (typeof data == 'string') data = hex2bytes(data);
    if (data instanceof Uint8Array) data = Array.from(data);
    payload.push(...data)
  }
  addLog(bytes2hex(payload), '⇑');
  try {
    if (withResponse)
      await epdCharacteristic.writeValueWithResponse(Uint8Array.from(payload));
    else
      await epdCharacteristic.writeValueWithoutResponse(Uint8Array.from(payload));
  } catch (e) {
    console.error(e);
    if (e.message) addLog("write: " + e.message);
    return false;
  }
  return true;
}

async function writeImage(data, step = 'bw') {
  const chunkSize = document.getElementById('mtusize').value - 2;
  const interleavedCount = parseInt(document.getElementById('interleavedcount').value) || 0;
  let noReplyCount = interleavedCount;
  let totalRleLength = 0;
  const stepText = step === 'bw' ? '数据块' : '红色块';

  // Use RLE only when its complete encoded stream is smaller than the
  // original data. Each RLE chunk contains complete codes.
  const rleChunks = rleSupport ? rleCompressMTU(data, chunkSize) : null;
  const rleLength = rleChunks ? rleChunks.reduce((total, chunk) => total + chunk.length, 0) : data.length;
  const useRle = rleSupport && rleLength < data.length;
  const totalChunks = useRle ? rleChunks.length : Math.ceil(data.length / chunkSize);

  for (let i = 0; i < totalChunks; i++) {
    let chunk;
    if (useRle) {
      chunk = rleChunks[i];
      totalRleLength += chunk.length;
    } else {
      const off = i * chunkSize;
      chunk = data.slice(off, off + chunkSize);
    }

    const currentTime = (new Date().getTime() - startTime) / 1000.0;
    setStatus(`${stepText}: ${i + 1}/${totalChunks}, 总用时: ${currentTime}s`);

    // 始终使用当前固件协议: BIT0=黑/红, BIT1=首块, BIT2=RLE。
    // 旧的 0x0F/0xF0 编码是给更老固件用的, 在 1bpp 双 RAM 固件上会把
    // 黑白数据写进红色 RAM, 屏幕看起来"没刷新"。
    const payload = [
      (step === 'bw' ? 0x00 : 0x01) | (i === 0 ? 0x02 : 0x00) | (useRle ? 0x04 : 0x00),
      ...chunk,
    ];
    // 最后一块必须带应答: RLE 压缩后总块数可能少于应答间隔, 否则整包都走
    // writeValueWithoutResponse, Windows/Chrome 连发时丢包不会被发现,
    // 设备数据不完整(甚至首块丢失)后仍会执行刷新, 屏幕看起来"没刷新"。
    const isLast = i === totalChunks - 1;
    if (noReplyCount > 0 && !isLast) {
      if (!(await write(EpdCmd.WRITE_IMG, payload, false))) return false;
      noReplyCount--;
    } else {
      if (!(await write(EpdCmd.WRITE_IMG, payload, true))) return false;
      noReplyCount = interleavedCount;
    }
  }
  return true;
}

async function setDriver() {
  await write(EpdCmd.SET_PINS, document.getElementById("epdpins").value);
  await write(EpdCmd.INIT, document.getElementById("epddriver").value);
}

// 时间值转秒级时间戳: 空串 = 当前时间; 'YYYY-MM-DDTHH:mm[:ss]' = 按本地时区解析
function localTimestamp(value) {
  if (!value) return Math.floor(new Date().getTime() / 1000);
  const t = new Date(value).getTime();
  return isNaN(t) ? null : Math.floor(t / 1000);
}

// 4.2 寸四种屏（UC8176/SSD1619 黑白/三色）支持日历时钟合并模式
const COMBINED_MODE_MODELS = ['01', '02', '03', '04'];

async function syncTime(mode, customValue) {
  const timestamp = localTimestamp(customValue);
  if (timestamp === null) {
    addLog("自定义时间格式无效！");
    return;
  }
  if (mode === 5) {
    const drv = document.getElementById("epddriver")?.value;
    if (!COMBINED_MODE_MODELS.includes(drv)) {
      alert('日历时钟模式仅支持 4.2 寸屏幕（UC8176 / SSD1619 黑白/三色）');
      return;
    }
    if (!customValue &&
        !confirm('日历时钟模式：整月日历与大号时间合并显示，每分钟只局部刷新变化内容（不闪屏），整点自动全刷清残影。是否继续？')) return;
  }
  if (mode === 2 && !customValue) {
    if (!confirm('时钟模式：每分钟只局部刷新分钟数字（不闪屏），整点自动全刷清残影，可长期开启。是否继续？')) return;
  }
  const data = new Uint8Array([
    (timestamp >> 24) & 0xFF,
    (timestamp >> 16) & 0xFF,
    (timestamp >> 8) & 0xFF,
    timestamp & 0xFF,
    -(new Date().getTimezoneOffset() / 60),
    mode
  ]);
  if (await write(EpdCmd.SET_TIME, data)) {
    addLog(customValue ? "自定义时间已同步！" : "时间已同步！");
    addLog("屏幕刷新完成前请不要操作。");
  }
}

// 「显示」页时间设置: 按输入框时间同步(留空 = 当前时间), 模式取右侧下拉
async function syncCustomTime() {
  await syncTime(parseInt(document.getElementById("customTimeMode").value),
                 document.getElementById("customTime").value);
}

// 把自定义时间输入框默认填成当前本地时间(精确到秒), 方便在其基础上微调
function fillCustomTimeNow() {
  const el = document.getElementById("customTime");
  if (!el || el.value) return;
  const d = new Date();
  const p = (n) => String(n).padStart(2, "0");
  el.value = `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}T${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}`;
}

async function clearScreen() {
  if (confirm('确认清除屏幕内容?')) {
    await write(EpdCmd.CLEAR);
    addLog("清屏指令已发送！");
    addLog("屏幕刷新完成前请不要操作。");
  }
}

async function sendcmd() {
  const cmdTXT = document.getElementById('cmdTXT').value;
  if (cmdTXT == '') return;
  const bytes = hex2bytes(cmdTXT);
  await write(bytes[0], bytes.length > 1 ? bytes.slice(1) : null);
}

function convertUC8159(blackWhiteData, redWhiteData) {
  const halfLength = blackWhiteData.length;
  let payloadData = new Uint8Array(halfLength * 4);
  let payloadIdx = 0;
  let black_data, color_data, data;
  for (let i = 0; i < halfLength; i++) {
    black_data = blackWhiteData[i];
    color_data = redWhiteData[i];
    for (let j = 0; j < 8; j++) {
      if ((color_data & 0x80) == 0x00) data = 0x04;  // red
      else if ((black_data & 0x80) == 0x00) data = 0x00;  // black
      else data = 0x03;  // white
      data = (data << 4) & 0xFF;
      black_data = (black_data << 1) & 0xFF;
      color_data = (color_data << 1) & 0xFF;
      j++;
      if ((color_data & 0x80) == 0x00) data |= 0x04;  // red
      else if ((black_data & 0x80) == 0x00) data |= 0x00;  // black
      else data |= 0x03;  // white
      black_data = (black_data << 1) & 0xFF;
      color_data = (color_data << 1) & 0xFF;
      payloadData[payloadIdx++] = data;
    }
  }
  return payloadData;
}

// 把 width x height 的 1bpp 位图转 90° 成 height x width 的面板数据
// (与固件 GFX_ROTATE_270 / GFX_ROTATE_90 的映射一致)
function rotatePlane90(data, width, height, counterClockwise, colOffset = 0) {
  const outWidth = height, outHeight = width;
  const inStride = Math.ceil(width / 8), outStride = Math.ceil(outWidth / 8);
  const out = new Uint8Array(outStride * outHeight);
  // 128 列 RAM 只有 122 列可见, 横屏后不可见列在画面顶部: 预留偏移, 填充为白(黑/红平面 1 表示无墨)
  if (colOffset) out.fill(0xFF);
  const outCols = outStride * 8;
  for (let yo = 0; yo < outHeight; yo++) {
    for (let xo = 0; xo < outWidth; xo++) {
      const targetCol = xo + colOffset;
      if (targetCol >= outCols) continue;
      const ix = counterClockwise ? (width - 1 - yo) : yo;
      const iy = counterClockwise ? xo : (height - 1 - xo);
      const bit = (data[iy * inStride + (ix >> 3)] >> (7 - (ix & 7))) & 1;
      // 必须同时写 0 和 1: 预填的 0xFF 只是给偏移区留白, 图片黑像素要清位,
      // 否则整屏会刷成纯白。
      const idx = yo * outStride + (targetCol >> 3);
      const mask = 0x80 >> (targetCol & 7);
      if (bit)
        out[idx] |= mask;
      else
        out[idx] &= ~mask;
    }
  }
  return out;
}

// 把处理好的位图送到设备并刷新（传图 / 轮播 / 价签共用）
// 返回 true 表示所有指令与数据块均已成功写入, 任意一步失败返回 false
async function sendProcessed(processedData, ditherMode, driverValue) {
  if (!(await write(EpdCmd.INIT))) return false;

  // 面板横装方案(2.13 的 17/18 与 2.9 寸 0x40-0x46): 画布是横屏, 送屏前转 90° 成面板竖屏数据
  const rotDriver = ['17', '18', '40', '41', '42', '43', '44', '45', '46'].includes(driverValue);
  const rotCCW = driverValue !== '17';  // 0x18 与 2.9 寸均为逆时针(GFX_ROTATE_270)
  // 0x18: 固件已把 RAM 窗口起点 +8(可见列 8..129), 数据按位密排即可满幅, 与东山固件一致
  const rotInset = 0;

  if (ditherMode === 'threeColor') {
    const halfLength = Math.floor(processedData.length / 2);
    let blackWhiteData = processedData.slice(0, halfLength);
    let redWhiteData = processedData.slice(halfLength);
    if (['08', '09', '0e', '0f'].includes(driverValue)) {
      if (!(await writeImage(convertUC8159(blackWhiteData, redWhiteData), 'bw'))) return false;
    } else {
      if (rotDriver) {
        blackWhiteData = rotatePlane90(blackWhiteData, canvas.width, canvas.height, rotCCW, rotInset);
        redWhiteData = rotatePlane90(redWhiteData, canvas.width, canvas.height, rotCCW, rotInset);
      }
      if (!(await writeImage(blackWhiteData, 'bw'))) return false;
      if (!(await writeImage(redWhiteData, 'red'))) return false;
    }
  } else if (ditherMode === 'blackWhiteColor') {
    if (['08', '09', '0e', '0f'].includes(driverValue)) {
      const emptyData = new Uint8Array(processedData.length).fill(0xFF);
      if (!(await writeImage(convertUC8159(processedData, emptyData), 'bw'))) return false;
    } else {
      const bwData = rotDriver ? rotatePlane90(processedData, canvas.width, canvas.height, rotCCW, rotInset) : processedData;
      if (!(await writeImage(bwData, 'bw'))) return false;
    }
  } else if (ditherMode === 'fourColor' || ditherMode === 'sixColor' || ditherMode === 'threeColor2bpp') {
    if (!(await writeImage(processedData, 'bw'))) return false;
  } else {
    addLog("当前固件不支持此颜色模式。");
    return false;
  }

  return await write(EpdCmd.REFRESH);
}

async function sendimg() {
  if (cropManager.isCropMode()) {
    alert("请先完成图片裁剪！发送已取消。");
    return;
  }

  const canvasModel = document.getElementById('canvasSize').value;
  const ditherMode = document.getElementById('ditherMode').value;
  const epdDriverSelect = document.getElementById('epddriver');
  const selectedOption = epdDriverSelect.options[epdDriverSelect.selectedIndex];

  if (epdDriverSelect.value !== canvasModel) {
    if (!confirm("警告：画布型号和驱动不匹配，是否继续？")) return;
  }
  if (selectedOption.getAttribute('data-color') !== ditherMode) {
    if (!confirm("警告：颜色模式和驱动不匹配，是否继续？")) return;
  }

  startTime = new Date().getTime();
  const status = document.getElementById("status");
  status.parentElement.style.display = "";

  const imageData = ctx.getImageData(0, 0, canvas.width, canvas.height);
  const processedData = processImageData(imageData, ditherMode);

  updateButtonStatus(true);

  let ok = false;
  try {
    ok = await sendProcessed(processedData, ditherMode, epdDriverSelect.value);
  } finally {
    updateButtonStatus();
  }

  const sendTime = (new Date().getTime() - startTime) / 1000.0;
  if (!ok) {
    addLog(`发送失败！耗时: ${sendTime}s（请查看通信日志）`);
    setStatus(`发送失败！耗时: ${sendTime}s`);
    setTimeout(() => {
      status.textContent = '';
    }, 5000);
    return;
  }
  addLog(`发送完成！耗时: ${sendTime}s`);
  setStatus(`发送完成！耗时: ${sendTime}s`);
  addLog("屏幕刷新完成前请不要操作。");
  setTimeout(() => {
    status.textContent = '';
  }, 5000);
}

/* ------------------ 外置 Flash 槽位(设备存储) ------------------ */
function crc16Bytes(data, crc = 0xFFFF) {
  for (let i = 0; i < data.length; i++) {
    crc ^= data[i] << 8;
    for (let b = 0; b < 8; b++) {
      crc = (crc & 0x8000) ? ((crc << 1) ^ 0x1021) & 0xFFFF : (crc << 1) & 0xFFFF;
    }
  }
  return crc;
}

function slotChecksInit() {
  const box = document.getElementById('slotChecks');
  if (!box) return;
  box.innerHTML = '';
  for (let i = 1; i <= 8; i++) {
    const label = document.createElement('label');
    label.className = 'mini';
    label.innerHTML = `<input type="checkbox" class="slot-check" value="${i}"> 槽位 ${i}`;
    box.appendChild(label);
  }
}

function slotMarkUsed(idx) {
  const cb = document.querySelector(`.slot-check[value="${idx + 1}"]`);
  if (cb && !cb.checked) cb.checked = true;
}

async function slotScan() {
  if (!epdCharacteristic) { addLog('请先连接设备'); return; }
  flashReady = false;
  document.getElementById('flashState').textContent = '扫描中…（约需几秒）';
  addLog('开始扫描外置 Flash 引脚…');
  updateButtonStatus(true);
  await write(EpdCmd.SLOT, [0], true);
  setTimeout(updateButtonStatus, 9000);
}

async function slotUpload() {
  if (!flashReady) { alert('请先点「检测 Flash」识别引脚'); return; }
  if (cropManager.isCropMode()) { alert('请先完成图片裁剪！'); return; }

  const mode = document.getElementById('ditherMode').value;
  const drv = document.getElementById('epddriver').value;
  if (mode !== 'threeColor' || !['17', '18'].includes(drv)) {
    alert('槽位功能仅支持 SSD1680 三色横屏型号（0x17/0x18）');
    return;
  }

  const idx = parseInt(document.getElementById('slotIndex').value) - 1;
  const processed = processImageData(ctx.getImageData(0, 0, canvas.width, canvas.height), mode);
  const half = Math.floor(processed.length / 2);
  const inset = drv === '18' ? 9 : 0;
  const ccw = drv === '18';

  const padPlane = (arr) => {
    const p = new Uint8Array(4096).fill(0xFF);
    p.set(arr.subarray(0, Math.min(arr.length, 4096)));
    return p;
  };
  const planes = [
    padPlane(rotatePlane90(processed.slice(0, half), canvas.width, canvas.height, ccw, inset)),
    padPlane(rotatePlane90(processed.slice(half), canvas.width, canvas.height, ccw, inset)),
  ];
  const crc = crc16Bytes(planes[1], crc16Bytes(planes[0]));

  const mtu = parseInt(document.getElementById('mtusize').value) || 20;
  const chunkSize = Math.max(8, mtu - 4);
  startTime = new Date().getTime();

  if (!(await write(EpdCmd.SLOT, [2, idx], true))) { addLog('写入槽位失败（擦除阶段）'); return; }

  let sent = 0;
  for (let plane = 0; plane < 2; plane++) {
    const data = planes[plane];
    for (let off = 0; off < data.length; off += chunkSize) {
      const chunk = Array.from(data.slice(off, off + chunkSize));
      if (!(await write(EpdCmd.SLOT, [3, idx, plane, ...chunk], true))) {
        addLog('写入槽位失败（数据阶段）');
        return;
      }
      sent += chunk.length;
      if ((sent & 0x3FF) < chunkSize) {
        setStatus(`槽位 ${idx + 1} 写入: ${sent}/${data.length * 2}`);
      }
    }
  }

  slotCommitResult = null;
  const sentOk = await write(EpdCmd.SLOT, [4, idx, (crc >> 8) & 0xFF, crc & 0xFF], true);
  await new Promise((r) => setTimeout(r, 250));
  const ok = slotCommitResult === null ? sentOk : slotCommitResult;
  const sec = ((new Date().getTime() - startTime) / 1000).toFixed(1);
  addLog(ok ? `槽位 ${idx + 1} 写入完成 (${sec}s)，CRC=${crc.toString(16)}` : '槽位校验失败，请重新写入');
  if (ok) slotMarkUsed(idx);
}

async function slotShow() {
  if (!flashReady) { alert('请先点「检测 Flash」'); return; }
  const idx = parseInt(document.getElementById('slotIndex').value) - 1;
  await write(EpdCmd.SLOT, [5, idx], true);
  addLog(`已请求显示槽位 ${idx + 1}`);
}

async function slotCarousel(enabled) {
  if (!flashReady) { alert('请先点「检测 Flash」'); return; }
  let mask = 0;
  document.querySelectorAll('.slot-check').forEach((cb) => {
    if (cb.checked) mask |= 1 << (parseInt(cb.value) - 1);
  });
  if (enabled && mask === 0) { alert('请至少勾选一个参与轮播的槽位'); return; }
  let sec = parseInt(document.getElementById('slotInterval').value) || 600;
  sec = Math.max(10, Math.min(86400, sec));
  await write(EpdCmd.SLOT, [6, enabled ? 1 : 0, (sec >> 8) & 0xFF, sec & 0xFF, mask], true);
  addLog(enabled ? `已启动设备端轮播：间隔 ${sec}s，掩码 ${mask.toString(16)}（断开蓝牙后运行）` : '已停止设备端轮播');
}

function downloadDataArray() {
  if (cropManager.isCropMode()) {
    alert("请先完成图片裁剪！下载已取消。");
    return;
  }

  const mode = document.getElementById('ditherMode').value;
  const imageData = ctx.getImageData(0, 0, canvas.width, canvas.height);
  const processedData = processImageData(imageData, mode);

  if (mode === 'sixColor' && processedData.length !== canvas.width * canvas.height) {
    console.log(`错误：预期${canvas.width * canvas.height}字节，但得到${processedData.length}字节`);
    addLog('数组大小不匹配。请检查图像尺寸和模式。');
    return;
  }

  const dataLines = [];
  for (let i = 0; i < processedData.length; i++) {
    const hexValue = (processedData[i] & 0xff).toString(16).padStart(2, '0');
    dataLines.push(`0x${hexValue}`);
  }

  const formattedData = [];
  for (let i = 0; i < dataLines.length; i += 16) {
    formattedData.push(dataLines.slice(i, i + 16).join(', '));
  }

  const colorModeValue = mode === 'sixColor' ? 0 : mode === 'fourColor' || mode === 'threeColor2bpp' ? 1 : mode === 'blackWhiteColor' ? 2 : 3;
  const arrayContent = [
    'const uint8_t imageData[] PROGMEM = {',
    formattedData.join(',\n'),
    '};',
    `const uint16_t imageWidth = ${canvas.width};`,
    `const uint16_t imageHeight = ${canvas.height};`,
    `const uint8_t colorMode = ${colorModeValue};`
  ].join('\n');

  const blob = new Blob([arrayContent], { type: 'text/plain' });
  const link = document.createElement('a');
  link.download = 'imagedata.h';
  link.href = URL.createObjectURL(blob);
  link.click();
  URL.revokeObjectURL(link.href);
}

function updateButtonStatus(forceDisabled = false) {
  const connected = gattServer != null && gattServer.connected;
  const status = forceDisabled ? 'disabled' : (connected ? null : 'disabled');
  document.getElementById("reconnectbutton").disabled = (gattServer == null || gattServer.connected) ? 'disabled' : null;
  document.getElementById("sendcmdbutton").disabled = status;
  document.getElementById("calendarmodebutton").disabled = status;
  document.getElementById("clockmodebutton").disabled = status;
  document.getElementById("combinedmodebutton").disabled = status;
  document.getElementById("clearscreenbutton").disabled = status;
  document.getElementById("sendimgbutton").disabled = status;
  document.getElementById("setDriverbutton").disabled = status;
}

function disconnect() {
  updateButtonStatus();
  resetVariables();
  addLog('已断开连接.');
  document.getElementById("connectbutton").innerHTML = '连接设备';
  if (window.uiOnDisconnected) uiOnDisconnected();
}

async function preConnect() {
  if (gattServer != null && gattServer.connected) {
    if (bleDevice != null && bleDevice.gatt.connected) {
      bleDevice.gatt.disconnect();
    }
  }
  else {
    resetVariables();
    try {
      bleDevice = await navigator.bluetooth.requestDevice({
        optionalServices: ['62750001-d828-918d-fb46-b6c11c675aec', '0000fe59-0000-1000-8000-00805f9b34fb'],
        acceptAllDevices: true
      });
    } catch (e) {
      console.error(e);
      if (e.message) addLog("requestDevice: " + e.message);
      addLog("请检查蓝牙是否已开启，且使用的浏览器支持蓝牙！建议使用以下浏览器：");
      addLog("• 电脑: Chrome/Edge");
      addLog("• Android: Chrome/Edge");
      addLog("• iOS: Bluefy 浏览器");
      return;
    }

    await bleDevice.addEventListener('gattserverdisconnected', disconnect);
    setTimeout(async function () { await connect(); }, 300);
  }
}

async function reConnect() {
  if (bleDevice != null && bleDevice.gatt.connected)
    bleDevice.gatt.disconnect();
  resetVariables();
  addLog("正在重连");
  setTimeout(async function () { await connect(); }, 300);
}

function handleNotify(value, idx) {
  const data = new Uint8Array(value.buffer, value.byteOffset, value.byteLength);
  if (textDecoder == null) textDecoder = new TextDecoder();
  const msg = textDecoder.decode(data);

  // 先按字符串通知识别, 避免第一条通知(配置/MTU)顺序错位时把 mtu 当配置解析,
  // 导致 rleSupport 未开启、驱动下拉框为空, 发图被写进错误的 RAM。
  if (msg.startsWith('mtu=') && msg.length > 4) {
    const mtuSize = parseInt(msg.substring(4));
    document.getElementById('mtusize').value = mtuSize;
    addLog(msg, '⇓');
    addLog(`MTU 已更新为: ${mtuSize}`);
    if (msg.includes('rle=1')) {
      rleSupport = true;
      addLog('已开启 RLE 压缩传输支持');
    }
    if (window.uiOnNotify) uiOnNotify(msg);
  } else if (msg.startsWith('t=') && msg.length > 2) {
    addLog(msg, '⇓');
    const t = parseInt(msg.substring(2)) + new Date().getTimezoneOffset() * 60;
    addLog(`远端时间: ${new Date(t * 1000).toLocaleString()}`);
    addLog(`本地时间: ${new Date().toLocaleString()}`);
    if (window.uiOnNotify) uiOnNotify(msg);
  } else if (msg.startsWith('v=') && msg.length > 2) {
    addLog(msg, '⇓');
    if (window.uiOnNotify) uiOnNotify(msg);
  } else if (msg.startsWith('fscan=')) {
    addLog(msg, '⇓');
    flashReady = msg.startsWith('fscan=1');
    const st = document.getElementById('flashState');
    if (st) {
      st.textContent = flashReady
        ? `已识别 Flash（CS/CLK/MOSI/MISO = ${msg.substring(8)}）`
        : '未检测到 Flash，请确认板上有 U2 芯片或换一块板';
    }
    if (window.uiOnNotify) uiOnNotify(msg);
  } else if (msg.startsWith('fid=')) {
    addLog(msg, '⇓');
    const fidHex = msg.substring(4).split(' ')[0];
    if (fidHex !== '0') {
      flashReady = true;
      const st = document.getElementById('flashState');
      if (st) st.textContent = `已识别 Flash（ID ${fidHex}）`;
    }
    if (window.uiOnNotify) uiOnNotify(msg);
  } else if (msg.startsWith('slot=')) {
    addLog(msg, '⇓');
    slotCommitResult = msg.endsWith(' ok');
    if (window.uiOnNotify) uiOnNotify(msg);
  } else if (msg.startsWith('car=')) {
    addLog(msg, '⇓');
    if (window.uiOnNotify) uiOnNotify(msg);
  } else if (idx == 0 || data.length >= 12) {
    addLog(`收到配置：${bytes2hex(data)}`);
    const epdpins = document.getElementById("epdpins");
    const epddriver = document.getElementById("epddriver");
    epdpins.value = bytes2hex(data.slice(0, 7));
    if (data.length > 10) epdpins.value += bytes2hex(data.slice(10, 11));
    epddriver.value = bytes2hex(data.slice(7, 8));
    updateDitcherOptions();
    if (window.uiOnConfig) uiOnConfig(data);
  } else {
    addLog(msg, '⇓');
    if (window.uiOnNotify) uiOnNotify(msg);
  }
}

async function connect() {
  if (bleDevice == null || epdCharacteristic != null) return;

  try {
    addLog("正在连接: " + bleDevice.name);
    gattServer = await bleDevice.gatt.connect();
    addLog('  找到 GATT Server');
    epdService = await gattServer.getPrimaryService('62750001-d828-918d-fb46-b6c11c675aec');
    addLog('  找到 EPD Service');
    epdCharacteristic = await epdService.getCharacteristic('62750002-d828-918d-fb46-b6c11c675aec');
    addLog('  找到 Characteristic');
  } catch (e) {
    console.error(e);
    if (e.message) addLog("connect: " + e.message);
    disconnect();
    return;
  }

  try {
    const versionCharacteristic = await epdService.getCharacteristic('62750003-d828-918d-fb46-b6c11c675aec');
    const versionData = await versionCharacteristic.readValue();
    appVersion = versionData.getUint8(0);
    addLog(`固件版本: 0x${appVersion.toString(16)}`);
  } catch (e) {
    console.error(e);
    appVersion = 0x15;
  }

  if (window.uiOnConnected) uiOnConnected({ name: bleDevice.name, version: appVersion });

  if (appVersion < 0x16) {
    alert("注意：当前固件版本过低，部分功能可能无法正常使用，建议升级到最新固件。");
    addLog(`固件版本 0x${appVersion.toString(16)} 偏低，建议升级`);
  }

  try {
    // 必须先挂监听再开启通知: 固件在 CCCD 写入后立刻发配置通知,
    // 晚挂监听会丢掉这条配置, 后续 mtu 通知被误当配置, 发图因此失效。
    epdCharacteristic.addEventListener('characteristicvaluechanged', (event) => {
      handleNotify(event.target.value, msgIndex++);
    });
    await epdCharacteristic.startNotifications();
  } catch (e) {
    console.error(e);
    if (e.message) addLog("startNotifications: " + e.message);
  }

  await write(EpdCmd.INIT);
  if (appVersion >= 0x1f) await write(EpdCmd.SLOT, [1], true);  // 查询外置 Flash 状态

  document.getElementById("connectbutton").innerHTML = '断开连接';
  updateButtonStatus();
}

function setStatus(statusText) {
  document.getElementById("status").innerHTML = statusText;
}

function addLog(logTXT, action = '') {
  const log = document.getElementById("log");
  const now = new Date();
  const time = String(now.getHours()).padStart(2, '0') + ":" +
    String(now.getMinutes()).padStart(2, '0') + ":" +
    String(now.getSeconds()).padStart(2, '0') + " ";

  const logEntry = document.createElement('div');
  const timeSpan = document.createElement('span');
  logEntry.className = 'log-line';
  timeSpan.className = 'time';
  timeSpan.textContent = time;
  logEntry.appendChild(timeSpan);

  if (action !== '') {
    const actionSpan = document.createElement('span');
    actionSpan.className = 'action';
    actionSpan.innerHTML = action;
    logEntry.appendChild(actionSpan);
  }
  logEntry.appendChild(document.createTextNode(logTXT));

  log.appendChild(logEntry);
  log.scrollTop = log.scrollHeight;

  while (log.childNodes.length > 20) {
    log.removeChild(log.firstChild);
  }
}

function clearLog() {
  document.getElementById("log").innerHTML = '';
}

function fillCanvas(style) {
  ctx.fillStyle = style;
  ctx.fillRect(0, 0, canvas.width, canvas.height);
}

function setCanvasTitle(title) {
  const canvasTitle = document.querySelector('.canvas-title');
  if (canvasTitle) {
    canvasTitle.innerText = title;
    canvasTitle.style.display = title && title !== '' ? 'block' : 'none';
  }
}

function updateImage() {
  const imageFile = document.getElementById('imageFile');
  if (imageFile.files.length == 0) {
    fillCanvas('white');
    return;
  }

  const image = new Image();
  image.onload = function () {
    URL.revokeObjectURL(this.src);
    if (image.width / image.height == canvas.width / canvas.height) {
      if (cropManager.isCropMode()) cropManager.exitCropMode();
      ctx.drawImage(image, 0, 0, image.width, image.height, 0, 0, canvas.width, canvas.height);
      convertDithering();
    } else {
      alert(`图片宽高比例与画布不匹配，将进入裁剪模式。\n请放大图片后移动图片使其充满画布, 再点击"完成"按钮。`);
      paintManager.setActiveTool(null, '');
      cropManager.initializeCrop();
    }
  };
  image.src = URL.createObjectURL(imageFile.files[0]);
}

// 用「设备 → 屏幕型号」构建画布尺寸选项：每个型号一个选项，不再把同尺寸屏幕合并
function initCanvasSizeOptions() {
  const drvSel = document.getElementById('epddriver');
  const sizeSel = document.getElementById('canvasSize');
  if (!drvSel || !sizeSel) return;
  sizeSel.innerHTML = '';
  Array.from(drvSel.options).forEach(opt => {
    const size = canvasSizes.find(s => s.name === opt.getAttribute('data-size'));
    const el = document.createElement('option');
    el.value = opt.value;
    el.textContent = `${opt.textContent.replace('★推荐', '★ 推荐').trim()}${size ? ` (${size.width}×${size.height})` : ''}`;
    el.dataset.size = opt.getAttribute('data-size');
    el.dataset.color = opt.getAttribute('data-color');
    sizeSel.appendChild(el);
  });
}

function updateCanvasSize() {
  const sizeSel = document.getElementById('canvasSize');
  const opt = sizeSel && sizeSel.options[sizeSel.selectedIndex];
  if (!opt || !canvas) return;
  const selectedSize = canvasSizes.find(size => size.name === opt.dataset.size);
  if (!selectedSize) return;

  // 画布尺寸选项与设备型号一一对应：切换画布即同步设备型号 + 颜色模式
  const drvSel = document.getElementById('epddriver');
  if (drvSel && drvSel.value !== opt.value) {
    drvSel.value = opt.value;
    if (window.UI) UI.applyModelLabel();
    addLog(`已切换屏幕型号：${opt.textContent}`);
  }
  const color = opt.dataset.color;
  if (color) document.getElementById('ditherMode').value = color;

  canvas.width = selectedSize.width;
  canvas.height = selectedSize.height;

  try {
    updateImage();
  } catch (e) {
    console.warn('updateImage:', e);
  }
  if (window.UI) UI.syncCanvasInfo();
  if (window.tplOnCanvasResize) window.tplOnCanvasResize();
}

function updateDitcherOptions() {
  const epdDriverSelect = document.getElementById('epddriver');
  const selectedOption = epdDriverSelect.options[epdDriverSelect.selectedIndex];
  if (!selectedOption) return;
  const colorMode = selectedOption.getAttribute('data-color');

  if (colorMode) document.getElementById('ditherMode').value = colorMode;
  const sizeSel = document.getElementById('canvasSize');
  if (sizeSel) sizeSel.value = epdDriverSelect.value;

  updateCanvasSize(); // always update image
}

function rotateCanvas() {
  const currentWidth = canvas.width;
  const currentHeight = canvas.height;

  // Capture current canvas content
  const imageData = ctx.getImageData(0, 0, currentWidth, currentHeight);

  // Swap canvas dimensions
  canvas.width = currentHeight;
  canvas.height = currentWidth;

  // Create temporary canvas for rotation
  const tempCanvas = document.createElement('canvas');
  tempCanvas.width = currentWidth;
  tempCanvas.height = currentHeight;
  const tempCtx = tempCanvas.getContext('2d');
  tempCtx.putImageData(imageData, 0, 0);

  // Draw rotated image on the resized canvas
  ctx.translate(canvas.width / 2, canvas.height / 2);
  ctx.rotate(90 * Math.PI / 180);
  ctx.drawImage(tempCanvas, -currentWidth / 2, -currentHeight / 2);
  ctx.setTransform(1, 0, 0, 1, 0, 0); // Reset transform

  paintManager.clearHistory(); // Clear history as canvas size changed
  paintManager.clearElements(); // Clear stored text positions and line segments
  paintManager.saveToHistory(); // Save rotated canvas to history
}

function clearCanvas() {
  if (confirm('清除画布内容?')) {
    fillCanvas('white');
    paintManager.clearElements(); // Clear stored text positions and line segments
    if (cropManager.isCropMode()) cropManager.exitCropMode();
    paintManager.saveToHistory(); // Save cleared canvas to history
    return true;
  }
  return false;
}

function convertDithering() {
  paintManager.redrawTextElements();
  paintManager.redrawLineSegments();

  const contrast = parseFloat(document.getElementById('ditherContrast').value);
  const currentImageData = ctx.getImageData(0, 0, canvas.width, canvas.height);
  const imageData = new ImageData(
    new Uint8ClampedArray(currentImageData.data),
    currentImageData.width,
    currentImageData.height
  );

  adjustContrast(imageData, contrast);

  const alg = document.getElementById('ditherAlg').value;
  const strength = parseFloat(document.getElementById('ditherStrength').value);
  const mode = document.getElementById('ditherMode').value;
  const processedData = processImageData(ditherImage(imageData, alg, strength, mode), mode);
  const finalImageData = decodeProcessedData(processedData, canvas.width, canvas.height, mode);
  ctx.putImageData(finalImageData, 0, 0);

  paintManager.saveToHistory(); // Save dithered image to history
}

function applyDither() {
  cropManager.finishCrop(() => convertDithering());
}

function initEventHandlers() {
  document.getElementById("ditherStrength").addEventListener("input", (e) => {
    document.getElementById("ditherStrengthValue").innerText = parseFloat(e.target.value).toFixed(1);
    applyDither();
  });
  document.getElementById("ditherContrast").addEventListener("input", (e) => {
    document.getElementById("ditherContrastValue").innerText = parseFloat(e.target.value).toFixed(1);
    applyDither();
  });
}

// 开发模式已取消：所有设置项默认可见，原始命令放在「设备 → 高级」里
function checkDebugMode() {}

document.body.onload = () => {
  textDecoder = null;
  canvas = document.getElementById('canvas');
  ctx = canvas.getContext("2d");

  ctx.fillStyle = 'white';
  ctx.fillRect(0, 0, canvas.width, canvas.height);

  paintManager = new PaintManager(canvas, ctx);
  cropManager = new CropManager(canvas, ctx, paintManager);

  paintManager.initPaintTools();
  cropManager.initCropTools();
  slotChecksInit();
  initEventHandlers();
  updateButtonStatus();
  checkDebugMode();
  fillCustomTimeNow();
  initCanvasSizeOptions();
  updateDitcherOptions();  // 页面加载时即让画布尺寸/颜色与默认型号一致
}
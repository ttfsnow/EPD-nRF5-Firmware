/* 蓝牙 OTA：Nordic Buttonless Secure DFU over Web Bluetooth
 * 流程：解析 -ota.zip(.dat + .bin) -> 按钮无绑定 DFU 进 bootloader -> 连接 DFU 服务 -> 传输并校验
 */
const OTA_DFU_SERVICE_UUID = '0000fe59-0000-1000-8000-00805f9b34fb';
const OTA_DFU_BUTTONLESS_UUID = '8ec90003-f315-4f60-9fb8-838830daea50';
const OTA_DFU_CTRL_POINT_UUID = '8ec90001-f315-4f60-9fb8-838830daea50';
const OTA_DFU_PACKET_UUID = '8ec90002-f315-4f60-9fb8-838830daea50';

let otaBusy = false;
let otaPendingPackage = null;
let otaWaitBootloaderConnect = false;

function otaSleep(ms) {
  return new Promise(resolve => setTimeout(resolve, ms));
}

function otaLog(msg) {
  if (typeof addLog === 'function') addLog(msg);
}

function otaSetStatus(text) {
  const el = document.getElementById('otaStatus');
  if (el) el.textContent = text || '';
}

function otaSetProgress(pct) {
  const bar = document.getElementById('otaProgress');
  if (!bar) return;
  bar.style.display = 'block';
  bar.value = Math.max(0, Math.min(100, pct));
}

function otaSetBusy(busy) {
  otaBusy = busy;
  const btn = document.getElementById('otaButton');
  const file = document.getElementById('otaFile');
  if (btn) {
    btn.disabled = busy;
    btn.textContent = busy ? '升级中…' : (otaWaitBootloaderConnect ? '连接 DFU 并升级' : '开始升级');
  }
  if (file) file.disabled = busy;
}

function otaReadU32(view, off) {
  return (view.getUint32(off, true)) >>> 0;
}

function otaU32Bytes(v) {
  v = v >>> 0;
  return [v & 0xFF, (v >>> 8) & 0xFF, (v >>> 16) & 0xFF, (v >>> 24) & 0xFF];
}

function otaCrc32(prev, data) {
  let crc = (prev ^ 0xFFFFFFFF) >>> 0;
  for (let i = 0; i < data.length; i++) {
    crc ^= data[i];
    for (let j = 0; j < 8; j++) {
      crc = ((crc >>> 1) ^ ((crc & 1) ? 0xEDB88320 : 0)) >>> 0;
    }
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

function otaHex(data) {
  return Array.from(data).map(x => x.toString(16).padStart(2, '0')).join('');
}

async function otaParseZip(arrayBuffer) {
  const buf = new Uint8Array(arrayBuffer);
  const view = new DataView(buf.buffer);
  const decoder = new TextDecoder('utf-8');
  const entries = {};
  let pos = 0;
  while (pos + 30 <= buf.length && view.getUint32(pos, true) === 0x04034B50) {
    const flags = view.getUint16(pos + 6, true);
    const method = view.getUint16(pos + 8, true);
    const compSize = view.getUint32(pos + 18, true);
    const uncompSize = view.getUint32(pos + 22, true);
    const nameLen = view.getUint16(pos + 26, true);
    const extraLen = view.getUint16(pos + 28, true);
    if (pos + 30 + nameLen + extraLen > buf.length) throw new Error('升级包 ZIP 已损坏');
    const name = decoder.decode(buf.subarray(pos + 30, pos + 30 + nameLen)).replace(/\\/g, '/');
    const dataStart = pos + 30 + nameLen + extraLen;
    if (flags & 0x08) throw new Error('暂不支持带 Data Descriptor 的 ZIP 升级包');
    if (dataStart + compSize > buf.length) throw new Error('升级包 ZIP 已损坏');
    let data = buf.subarray(dataStart, dataStart + compSize);
    if (method === 8) {
      if (typeof DecompressionStream === 'undefined') throw new Error('当前浏览器不支持解压该 ZIP，请使用新版 Chrome / Edge');
      const stream = new Blob([data]).stream().pipeThrough(new DecompressionStream('deflate-raw'));
      data = new Uint8Array(await new Response(stream).arrayBuffer());
    } else if (method !== 0) {
      throw new Error(`不支持的 ZIP 压缩方式: ${method}`);
    }
    entries[name] = data;
    pos = dataStart + compSize;
  }

  const keys = Object.keys(entries);
  if (!keys.length) throw new Error('升级包 ZIP 为空或格式不受支持');

  let manifest = null;
  const manifestKey = keys.find(k => /(^|\/)manifest\.json$/i.test(k));
  if (manifestKey) {
    try { manifest = JSON.parse(decoder.decode(entries[manifestKey])); } catch (e) { manifest = null; }
  }
  const app = (manifest && manifest.manifest && manifest.manifest.application) ||
              (manifest && manifest.application) || {};
  const findEntry = (wanted, ext) => {
    const base = wanted ? String(wanted).replace(/\\/g, '/').split('/').pop().toLowerCase() : '';
    if (base) {
      const k = keys.find(k => k.split('/').pop().toLowerCase() === base);
      if (k) return entries[k];
    }
    const k2 = keys.find(k => k.toLowerCase().endsWith(ext));
    return k2 ? entries[k2] : null;
  };
  const dat = findEntry(app.dat_file, '.dat');
  const bin = findEntry(app.bin_file, '.bin');
  if (!dat) throw new Error('升级包中未找到 .dat 初始化包');
  if (!bin) throw new Error('升级包中未找到 .bin 固件');
  if (dat.length === 0 || dat.length > 512) throw new Error('初始化包 .dat 大小异常');
  if (bin.length === 0 || bin.length > 0x20000) throw new Error('固件 .bin 大小异常');
  return { dat: dat.slice(), bin: bin.slice(), datName: app.dat_file || '.dat', binName: app.bin_file || '.bin' };
}

function otaOnceDisconnect(device, timeoutMs) {
  return new Promise(resolve => {
    let done = false;
    const handler = () => {
      if (done) return;
      done = true;
      device.removeEventListener('gattserverdisconnected', handler);
      resolve(true);
    };
    device.addEventListener('gattserverdisconnected', handler);
    setTimeout(() => {
      if (done) return;
      done = true;
      device.removeEventListener('gattserverdisconnected', handler);
      resolve(!device.gatt.connected);
    }, timeoutMs);
  });
}

async function otaTriggerButtonless() {
  if (!bleDevice || !bleDevice.gatt.connected || !gattServer) {
    throw new Error('请先连接设备并保持蓝牙连接');
  }
  let service;
  try {
    service = await gattServer.getPrimaryService(OTA_DFU_SERVICE_UUID);
  } catch (e) {
    throw new Error('当前固件不支持蓝牙 OTA（未找到 DFU 服务）');
  }
  const char = await service.getCharacteristic(OTA_DFU_BUTTONLESS_UUID);
  char.addEventListener('characteristicvaluechanged', (event) => {
    const dv = event.target.value;
    const data = new Uint8Array(dv.buffer, dv.byteOffset, dv.byteLength);
    otaLog('DFU 进入应答: ' + otaHex(data));
  });
  await char.startNotifications();
  const disconnected = otaOnceDisconnect(bleDevice, 8000);
  try {
    await char.writeValueWithResponse(Uint8Array.from([0x01]));
  } catch (e) {
    if (bleDevice.gatt.connected) throw e;
  }
  const ok = await disconnected;
  if (!ok) throw new Error('设备未进入 DFU 模式');
  await otaSleep(600);
}

async function otaConnectBootloader() {
  // Nordic 无绑定 Secure DFU bootloader 会把广播地址 +1（nrf_dfu_ble.c 的 gap_address_change），
  // 无法用旧设备地址重连；断开后 bootloader 以 DfuTarg 广播，立即唤起选择框以保留用户手势。
  await otaSleep(300);
  let device;
  try {
    device = await navigator.bluetooth.requestDevice({
      filters: [{ services: [OTA_DFU_SERVICE_UUID] }],
      optionalServices: [OTA_DFU_SERVICE_UUID]
    });
  } catch (e) {
    const err = new Error('设备已进入 DFU，请再次点击按钮选择 DFU 设备');
    err.otaNeedClick = true;
    throw err;
  }
  const server = await device.gatt.connect();
  await otaSleep(300);
  // 确认选中的是 bootloader 而不是仍广播 FE59（按钮无绑定 DFU 服务）的应用设备
  const svc = await server.getPrimaryService(OTA_DFU_SERVICE_UUID);
  await svc.getCharacteristic(OTA_DFU_CTRL_POINT_UUID);
  return { device, server };
}

class OtaDfuSession {
  constructor(ctrl, packet) {
    this.ctrl = ctrl;
    this.packet = packet;
    this.queue = [];
    this.waiters = [];
    // PRN=1: 每个 20 字节包都等 bootloader 回一次 CRC/PRN 通知再发下一个。
    // Chrome/Windows 的 writeValueWithoutResponse 不保证底层发送节奏，一次连发多包可能被丢，
    // 导致 PRN 计数永远凑不满而出现“等待 DFU 响应超时”；逐包应答可彻底避免。
    this.prn = 1;
    this.prnCount = 0;
    this.closed = false;
    this._onNotify = this._onNotify.bind(this);
  }

  _onNotify(event) {
    if (this.closed) return;
    const dv = event.target.value;
    const data = new Uint8Array(dv.buffer, dv.byteOffset, dv.byteLength).slice();
    if (this.waiters.length) {
      const w = this.waiters.shift();
      clearTimeout(w.timer);
      w.resolve(data);
    } else {
      this.queue.push(data);
    }
  }

  failAll(msg) {
    if (this.closed) return;
    this.closed = true;
    const err = new Error(msg);
    while (this.waiters.length) {
      const w = this.waiters.shift();
      clearTimeout(w.timer);
      w.reject(err);
    }
    this.queue.length = 0;
  }

  async start() {
    this.ctrl.addEventListener('characteristicvaluechanged', this._onNotify);
    await this.ctrl.startNotifications();
    let lastErr = null;
    for (let attempt = 1; attempt <= 3; attempt++) {
      try {
        await this.control([0x02, this.prn & 0xFF, (this.prn >> 8) & 0xFF], 0x02, 8000, 'SET_PRN');
        otaLog(`DFU 握手完成（PRN=${this.prn}）`);
        return;
      } catch (e) {
        lastErr = e;
        if (!/超时/.test(e.message)) throw e;
        otaLog(`DFU 握手超时，重试 ${attempt}/3`);
        await otaSleep(300);
      }
    }
    throw lastErr;
  }

  waitNote(timeoutMs = 15000, label = '') {
    if (this.closed) return Promise.reject(new Error('DFU 会话已结束'));
    if (this.queue.length) return Promise.resolve(this.queue.shift());
    return new Promise((resolve, reject) => {
      const waiter = { resolve, reject, timer: null };
      waiter.timer = setTimeout(() => {
        const idx = this.waiters.indexOf(waiter);
        if (idx >= 0) this.waiters.splice(idx, 1);
        reject(new Error(label ? `等待 DFU 响应超时 (${label})` : '等待 DFU 响应超时'));
      }, timeoutMs);
      this.waiters.push(waiter);
    });
  }

  async control(bytes, expectOp, timeoutMs = 15000, label = '') {
    const tag = label || `op=0x${expectOp.toString(16)}`;
    const deadline = Date.now() + timeoutMs;
    const notePromise = this.waitNote(timeoutMs, tag);
    try {
      await this.ctrl.writeValueWithResponse(Uint8Array.from(bytes));
    } catch (e) {
      notePromise.catch(() => { });
      throw e;
    }
    let resp = await notePromise;
    // 控制命令等待期间可能收到上一包迟到的 PRN/CRC 通知（op 也是 0x03），先跳过继续等真正的响应
    while (expectOp !== 0x03 && resp && resp.length >= 11 && resp[0] === 0x60 && resp[1] === 0x03 &&
           resp[2] === 0x01) {
      const remain = deadline - Date.now();
      if (remain <= 0) throw new Error(`等待 DFU 响应超时 (${tag})`);
      resp = await this.waitNote(remain, tag);
    }
    if (!resp || resp.length < 3 || resp[0] !== 0x60) throw new Error('DFU 响应格式异常');
    if (resp[1] !== expectOp) {
      throw new Error(`DFU 响应操作码不匹配: 期望 0x${expectOp.toString(16)}, 实际 0x${resp[1].toString(16)}`);
    }
    if (resp[2] !== 0x01) {
      let msg = `DFU 操作失败: op=0x${resp[1].toString(16)}, status=0x${resp[2].toString(16)}`;
      if (resp[2] === 0x0B && resp.length > 3) msg += `, ext=0x${resp[3].toString(16)}`;
      throw new Error(msg);
    }
    return resp;
  }

  async queryDataProgress() {
    const sel = await this.control([0x06, 0x02], 0x06, 5000, 'SELECT data (recover)');
    if (sel.length < 15) throw new Error('DFU 数据对象响应异常');
    return {
      offset: otaReadU32(new DataView(sel.buffer, sel.byteOffset + 7, 4), 0),
      crc: otaReadU32(new DataView(sel.buffer, sel.byteOffset + 11, 4), 0)
    };
  }

  async writePacket(data, progressLabel = '', baseOffset = null) {
    const chunkSize = 20;
    for (let off = 0; off < data.length; off += chunkSize) {
      const chunk = data.slice(off, Math.min(off + chunkSize, data.length));
      const label = `${progressLabel}${off + chunk.length}/${data.length}`;
      const expectedOffset = baseOffset === null ? null : baseOffset + off + chunk.length;
      let accepted = false;

      for (let attempt = 1; attempt <= 5 && !accepted; attempt++) {
        // 给上一包/上一事件留出一个连接间隔，避免 Windows 蓝牙栈刚处理完通知就立即写导致丢包
        if (baseOffset !== null) await otaSleep(15);
        await this.packet.writeValueWithoutResponse(chunk);
        this.prnCount = 0;
        let note;
        try {
          note = await this.waitNote(8000, `数据包 ${label}`);
        } catch (e) {
          if (baseOffset === null || !/超时/.test(e.message)) {
            throw new Error(`${e.message}，已发送 ${off + chunk.length}/${data.length} 字节`);
          }
          if (this.closed) throw new Error('DFU 会话已结束');
          // 没有收到这一包的应答：先查 Bootloader 当前固件偏移，区分“包没收到”和“应答丢失”
          let prog = null;
          let lastErr = e;
          for (let r = 0; r < 6; r++) {
            await otaSleep(120);
            try {
              prog = await this.queryDataProgress();
              break;
            } catch (qe) {
              lastErr = qe;
              if (this.closed) throw new Error('DFU 设备连接已断开');
            }
          }
          if (!prog) {
            throw new Error(`等待 DFU 响应超时 (数据包 ${label})，查询 Bootloader 进度失败: ${lastErr.message}`);
          }
          if (prog.offset === expectedOffset) {
            otaLog(`数据包 ${label} 已接收（应答丢失），继续`);
            accepted = true;
            break;
          }
          if (prog.offset === baseOffset + off) {
            otaLog(`数据包 ${label} 未被接收，重发 (${attempt}/5)`);
            continue;
          }
          throw new Error(`DFU 固件偏移异常: Bootloader=${prog.offset}，期望 ${expectedOffset}`);
        }
        if (!note || note.length < 3 || note[0] !== 0x60 || note[1] !== 0x03 || note[2] !== 0x01) {
          throw new Error('DFU 数据接收通知异常');
        }
        if (expectedOffset !== null && note.length >= 7) {
          const gotOffset = otaReadU32(new DataView(note.buffer, note.byteOffset + 3, 4), 0);
          if (gotOffset !== expectedOffset) {
            throw new Error(`DFU 数据应答偏移异常: ${gotOffset}/${expectedOffset}`);
          }
        }
        accepted = true;
      }
      if (!accepted) {
        throw new Error(`数据包 ${label} 重发 5 次仍未收到应答`);
      }
    }
  }
}

async function otaUploadData(session, dat, bin, onProgress) {
  // 1. 命令对象（.dat 初始化包 / 签名）
  otaLog(`发送初始化包 ${dat.length} 字节`);
  await session.control([0x06, 0x01], 0x06, 15000, 'SELECT command');
  await session.control([0x01, 0x01, ...otaU32Bytes(dat.length)], 0x01, 20000, 'CREATE command');
  session.prnCount = 0;
  await session.writePacket(dat, '初始化包 ');
  await session.control([0x04], 0x04, 20000, 'EXECUTE command');
  otaLog('初始化包校验通过');

  // 2. 固件数据对象（按 bootloader 返回的 max_size 分块）
  const sel = await session.control([0x06, 0x02], 0x06, 15000, 'SELECT data');
  if (sel.length < 15) throw new Error('DFU 数据对象响应异常');
  const maxSize = otaReadU32(new DataView(sel.buffer, sel.byteOffset + 3, 4), 0) || 4096;
  const offsetSel = otaReadU32(new DataView(sel.buffer, sel.byteOffset + 7, 4), 0);
  const crcSel = otaReadU32(new DataView(sel.buffer, sel.byteOffset + 11, 4), 0);
  let offset = offsetSel;
  let currentCrc = crcSel;
  if (offset > bin.length) throw new Error('DFU 固件偏移异常');
  if (offset > 0) otaLog(`检测到已传输进度 ${offset}/${bin.length}，继续传输`);
  const objMax = maxSize || 4096;

  while (offset < bin.length) {
    const size = Math.min(objMax, bin.length - offset);
    await session.control([0x01, 0x02, ...otaU32Bytes(size)], 0x01, 20000, `CREATE data ${offset}/${bin.length}`);
    session.prnCount = 0;
    const chunk = bin.slice(offset, offset + size);
    await session.writePacket(chunk, '固件 ', offset);
    const expectedCrc = otaCrc32(currentCrc, chunk);
    // 用 SELECT data 取偏移/CRC：操作码 0x06 与数据包 PRN(0x03) 可区分，避免迟到 PRN 被误当 CRC 响应
    const prog = await session.queryDataProgress();
    const gotOff = prog.offset;
    const gotCrc = prog.crc;
    if (gotOff !== offset + size || gotCrc !== expectedCrc) {
      throw new Error(`固件 CRC 校验失败: offset ${gotOff}/${offset + size}, crc 0x${gotCrc.toString(16)}/0x${expectedCrc.toString(16)}`);
    }
    await session.control([0x04], 0x04, 30000, `EXECUTE data ${offset + size}/${bin.length}`);
    offset += size;
    currentCrc = expectedCrc;
    if (onProgress) onProgress(offset, bin.length);
  }
}

async function otaRunDfu(device, server, pkg) {
  const service = await server.getPrimaryService(OTA_DFU_SERVICE_UUID);
  const ctrl = await service.getCharacteristic(OTA_DFU_CTRL_POINT_UUID);
  const packet = await service.getCharacteristic(OTA_DFU_PACKET_UUID);
  if (!packet.properties.writeWithoutResponse) throw new Error('DFU 数据特征不支持无响应写入');
  const session = new OtaDfuSession(ctrl, packet);
  const onDisconnect = () => session.failAll('DFU 设备连接已断开（可能供电不足或设备已重启）');
  device.addEventListener('gattserverdisconnected', onDisconnect);
  try {
    await session.start();
    otaLog('DFU 通道已建立，开始传输固件');
    await otaUploadData(session, pkg.dat, pkg.bin, (pos, total) => {
      const pct = Math.round((pos / total) * 100);
      otaSetProgress(pct);
      otaSetStatus(`升级中 ${pct}% (${pos}/${total})`);
    });
    otaSetProgress(100);
    otaSetStatus('升级完成，设备正在重启…');
    otaLog('OTA 升级成功，等待设备重启后重新连接');
  } finally {
    try { device.removeEventListener('gattserverdisconnected', onDisconnect); } catch (_) { }
  }
}

async function startOta() {
  if (otaBusy) return;
  const fileInput = document.getElementById('otaFile');

  const file = fileInput && fileInput.files && fileInput.files[0];

  // 上一步设备已进 bootloader，但浏览器要求用户手势才能弹窗选设备
  if (otaWaitBootloaderConnect) {
    try {
      otaSetBusy(true);
      otaSetProgress(0);
      otaSetStatus('请选择 DFU 设备…');
      // 先弹选择框，保留本次点击的用户手势；升级包稍后再解析
      const device = await navigator.bluetooth.requestDevice({
        filters: [{ services: [OTA_DFU_SERVICE_UUID] }],
        optionalServices: [OTA_DFU_SERVICE_UUID]
      });
      const server = await device.gatt.connect();
      await otaSleep(300);
      const svc = await server.getPrimaryService(OTA_DFU_SERVICE_UUID);
      await svc.getCharacteristic(OTA_DFU_CTRL_POINT_UUID);

      let pkg = otaPendingPackage;
      if (file) {
        try {
          pkg = await otaParseZip(await file.arrayBuffer());
          otaPendingPackage = pkg;
        } catch (parseErr) {
          if (!pkg) throw parseErr;
          otaLog('解析新升级包失败，使用上次升级包: ' + parseErr.message);
        }
      }
      if (!pkg) throw new Error('请先选择 -ota.zip 升级包');
      await otaRunDfu(device, server, pkg);
      otaWaitBootloaderConnect = false;
      otaPendingPackage = null;
      otaLog('升级包：' + pkg.binName + ' / ' + pkg.datName);
    } catch (e) {
      console.error(e);
      otaSetStatus('升级失败: ' + e.message);
      otaLog('OTA 失败: ' + e.message);
    } finally {
      otaSetBusy(false);
    }
    return;
  }

  if (!file) {
    alert('请先选择 -ota.zip 升级包');
    return;
  }
  if (!bleDevice || !bleDevice.gatt.connected || !gattServer) {
    alert('请先连接设备并保持蓝牙连接');
    return;
  }

  try {
    otaSetBusy(true);
    otaSetProgress(0);
    otaSetStatus('解析升级包…');
    const pkg = await otaParseZip(await file.arrayBuffer());
    otaLog(`升级包: ${file.name}，固件 ${pkg.bin.length} 字节，初始化包 ${pkg.dat.length} 字节`);

    otaSetStatus('设备正在进入 DFU 模式…');
    await otaTriggerButtonless();

    otaSetStatus('正在切换 DFU 设备…');
    let target;
    try {
      target = await otaConnectBootloader();
    } catch (e) {
      otaPendingPackage = pkg;
      otaWaitBootloaderConnect = true;
      const msg = e.otaNeedClick ? e.message : `设备已进入 DFU，请再次点击按钮连接 DFU 设备（${e.message}）`;
      otaSetStatus(msg);
      otaLog(msg);
      return;
    }
    otaSetStatus('已连接 DFU 设备');
    try {
      await otaRunDfu(target.device, target.server, pkg);
      otaPendingPackage = null;
    } catch (e) {
      otaPendingPackage = pkg;
      otaWaitBootloaderConnect = true;
      throw e;
    }
  } catch (e) {
    console.error(e);
    otaSetStatus('升级失败: ' + e.message);
    otaLog('OTA 失败: ' + e.message);
  } finally {
    otaSetBusy(false);
  }
}

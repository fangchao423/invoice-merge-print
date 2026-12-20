/* Electron 主进程 —— 真实打印机 / 打印 / PDF 合并 / 按版式导出 A4 */
const { app, BrowserWindow, ipcMain, dialog, shell, screen } = require('electron');
const { spawn } = require('child_process');
const fs = require('fs');
const path = require('path');
const { PDFDocument, rgb, pushGraphicsState, popGraphicsState, rectangle, clip } = require('pdf-lib');

let win = null;

function createWindow() {
  // 尺寸按工作区可用区限幅，绝不超过屏幕；去掉会撑爆屏幕的硬下限
  const wa = screen.getPrimaryDisplay().workArea;
  const margin = 32;
  const availW = Math.max(480, wa.width - margin * 2);
  const availH = Math.max(360, wa.height - margin * 2);
  // 默认约占可用区 78% 宽 / 82% 高
  const w = Math.min(availW, Math.max(560, Math.round(availW * 0.78)));
  const h = Math.min(availH, Math.max(400, Math.round(availH * 0.82)));
  win = new BrowserWindow({
    width: w, height: h,
    minWidth: Math.min(w, 560), minHeight: Math.min(h, 400),
    show: false,
    frame: false, backgroundColor: '#EEF2F7', title: '发票合并打印工具',
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'),
      contextIsolation: true, nodeIntegration: false, sandbox: false, webSecurity: true
    }
  });
  // 用 Electron 内置 center() 居中：自带 DPI 缩放/多屏坐标换算，避免手动算坐标偏移
  win.once('ready-to-show', () => {
    win.center();
    win.show();
  });
  win.loadFile(path.join(__dirname, 'index.html'));
  ['maximize', 'unmaximize'].forEach(ev => win.on(ev, () => {
    win.webContents.send('win-max-changed', win.isMaximized());
  }));
}
app.whenReady().then(() => {
  createWindow();
  app.on('activate', () => { if (BrowserWindow.getAllWindows().length === 0) createWindow(); });
});
app.on('window-all-closed', () => { if (process.platform !== 'darwin') app.quit(); });

/* ---------- 窗口控制 ---------- */
ipcMain.on('win-min', () => win && win.minimize());
ipcMain.on('win-max', () => { if (!win) return; win.isMaximized() ? win.unmaximize() : win.maximize(); });
ipcMain.on('win-close', () => win && win.close());
ipcMain.handle('win-is-max', () => !!(win && win.isMaximized()));

/* ---------- 真实打印机 ---------- */
ipcMain.handle('get-printers', async () => {
  try {
    const list = await win.webContents.getPrintersAsync();
    return (list || []).map(p => ({ name: p.name, isDefault: !!p.isDefault, status: p.status || '' }));
  } catch (e) {
    try {
      const list = win.webContents.getPrinters();
      return (list || []).map(p => ({ name: p.name, isDefault: !!p.isDefault, status: p.status || '' }));
    } catch (e2) { return []; }
  }
});

/* ---------- 打开打印机设置（驱动首选项对话框，非系统端口页） ---------- */
ipcMain.handle('printer-properties', async (event, name) => {
  if (!name) return { ok: false, msg: '请先选择打印机' };
  try {
    // /e=打印首选项（驱动自己的设置页：纸张/质量/效果…）；/p=Windows 系统属性（端口页）
    const sys = process.env.WINDIR || 'C:\\Windows';
    const exe = path.join(sys, 'System32', 'rundll32.exe');
    const child = spawn(exe, ['printui.dll,PrintUIEntry', '/e', '/n', name], {
      detached: true, windowsHide: false, stdio: 'ignore'
    });
    child.on('error', () => {});
    child.unref();
    return { ok: true };
  } catch (e) { return { ok: false, msg: '打开属性失败：' + e.message }; }
});

/* ---------- 打印（打印渲染进程生成的 #printRoot） ---------- */
ipcMain.handle('do-print', async (event, opts) => {
  if (!win) return { ok: false, msg: '窗口未就绪' };
  const duplexMap = { '单面': 'none', '双面（长边翻转）': 'long', '双面（短边翻转）': 'short' };
  const settings = {
    deviceName: opts.printer || undefined, silent: opts.silent === true,
    printBackground: true, copies: Math.max(1, Number(opts.copies) || 1),
    color: opts.color !== '灰度', pageSize: 'A4',
    landscape: !!opts.landscape,
    margins: { marginType: 'none' }, duplexMode: duplexMap[opts.duplex] || 'none'
  };
  return new Promise(resolve => {
    win.webContents.print(settings, (ok, reason) =>
      resolve({ ok, msg: ok ? '已发送到打印机' : (reason || '打印失败') }));
  });
});

function extOf(n) { return (n.split('.').pop() || '').toLowerCase(); }
function toBytes(a) { return Uint8Array.from(a || []); }
const DASH = [3, 3];
const CROP_COLOR = rgb(0.58, 0.64, 0.72);

function cropLines(page, r) {
  page.drawLine({ start: { x: r.x, y: r.y }, end: { x: r.x + r.w, y: r.y }, thickness: .6, color: CROP_COLOR, dashArray: DASH });
  page.drawLine({ start: { x: r.x + r.w, y: r.y }, end: { x: r.x + r.w, y: r.y + r.h }, thickness: .6, color: CROP_COLOR, dashArray: DASH });
  page.drawLine({ start: { x: r.x + r.w, y: r.y + r.h }, end: { x: r.x, y: r.y + r.h }, thickness: .6, color: CROP_COLOR, dashArray: DASH });
  page.drawLine({ start: { x: r.x, y: r.y + r.h }, end: { x: r.x, y: r.y }, thickness: .6, color: CROP_COLOR, dashArray: DASH });
}

/* 画一张图片到槽位：contain 基准 + 缩放 + 位移 + 旋转，界面所见即所得 */
async function drawImageSlot(doc, page, bytes, rect, opt) {
  const { rot = 0, zoom = 1, dx = 0, dy = 0, ext = 'png' } = opt || {};
  const img = ['png', 'bmp', 'gif', 'tiff'].includes(ext) ? await doc.embedPng(bytes) : await doc.embedJpg(bytes);
  const r90 = rot % 180 !== 0;
  const iw = r90 ? img.height : img.width;
  const ih = r90 ? img.width : img.height;
  // 默认完整显示（contain），与界面 object-fit:contain 一致
  const base = Math.min(rect.w / iw, rect.h / ih);
  const s = base * (zoom > 0 ? zoom : 1);
  const bw = iw * s, bh = ih * s;
  // 槽中心 + 位移（渲染层 dy 向下为正；PDF y 向上为正）
  const cx = rect.x + rect.w / 2 + dx * rect.w;
  const cy = rect.y + rect.h / 2 - dy * rect.h;
  // pdf-lib rotate 围绕图片左下角，旋转后校正中心
  const rad = (-rot * Math.PI) / 180;
  let x = cx - bw / 2, y = cy - bh / 2;
  if (rot % 360 !== 0) {
    const c = Math.cos(rad), sn = Math.sin(rad);
    const ox = bw / 2, oy = bh / 2;
    x = cx - (ox * c - oy * sn);
    y = cy - (ox * sn + oy * c);
  }
  // 裁剪到槽位矩形，超出部分不串格
  page.pushOperators(pushGraphicsState());
  page.pushOperators(rectangle({ x: rect.x, y: rect.y, width: rect.w, height: rect.h }));
  page.pushOperators(clip());
  page.drawImage(img, rot % 360 === 0
    ? { x, y, width: bw, height: bh }
    : { x, y, width: bw, height: bh, rotate: { angle: rad } });
  page.pushOperators(popGraphicsState());
}

/* ---------- 按版式导出 A4 PDF（与界面所见一致） ---------- */
ipcMain.handle('export-sheet', async (event, p) => {
  try {
    const slots = p.slots || [];
    const cols = Math.max(1, Number(p.cols) || 1);
    const rows = Math.max(1, Number(p.rows) || 1);
    const landscape = !!p.landscape, crop = !!p.crop;
    const cells = Array.isArray(p.cells) && p.cells.length ? p.cells
      : Array.from({ length: cols * rows }, (_, k) => ({ c: k % cols, r: Math.floor(k / cols), cs: 1, rs: 1 }));
    const W = landscape ? 841.89 : 595.28;
    const H = landscape ? 595.28 : 841.89;
    const per = cells.length;
    const doc = await PDFDocument.create();
    const pad = 16, gap = 10;
    const slotW = (W - pad * 2 - gap * (cols - 1)) / cols;
    const slotH = (H - pad * 2 - gap * (rows - 1)) / rows;
    let page = null, idx = 0;
    const newPage = () => { page = doc.addPage([W, H]); idx = 0; };
    const rectOf = i => {
      const cell = cells[i] || { c: i % cols, r: Math.floor(i / cols), cs: 1, rs: 1 };
      const cs = Math.max(1, Number(cell.cs) || 1), rs = Math.max(1, Number(cell.rs) || 1);
      return {
        x: pad + cell.c * (slotW + gap),
        y: H - pad - (cell.r + rs) * slotH - cell.r * gap,
        w: slotW * cs + gap * (cs - 1),
        h: slotH * rs + gap * (rs - 1)
      };
    };
    for (const s of slots) {
      if (!page || idx >= per) newPage();
      const rect = rectOf(idx++);
      if (crop) cropLines(page, rect);
      if (!s) continue;
      const ext = (s.ext || extOf(s.name)).toLowerCase(), bytes = toBytes(s.bytes);
      if (!['png', 'jpg', 'jpeg'].includes(ext)) continue;
      await drawImageSlot(doc, page, bytes, rect, s);
    }
    if (!page) newPage();
    if (doc.getPageCount() === 0) return { ok: false, msg: '没有可导出的页面' };
    const out = await doc.save();
    const { canceled, filePath } = await dialog.showSaveDialog(win, {
      title: '保存打印版 PDF', defaultPath: path.join(app.getPath('documents'), '发票打印版.pdf'),
      filters: [{ name: 'PDF 文件', extensions: ['pdf'] }]
    });
    if (canceled) return { ok: false, canceled: true, msg: '已取消保存' };
    fs.writeFileSync(filePath, Buffer.from(out));
    shell.showItemInFolder(filePath);
    return { ok: true, path: filePath, pages: doc.getPageCount() };
  } catch (e) { return { ok: false, msg: '导出失败：' + e.message }; }
});

/* ---------- 合并为一个 PDF（按池内顺序拼接） ---------- */
ipcMain.handle('merge-pdf', async (event, payload) => {
  try {
    const doc = await PDFDocument.create();
    for (const item of payload.files || []) {
      const ext = extOf(item.name), bytes = toBytes(item.bytes);
      if (ext === 'pdf') {
        const src = await PDFDocument.load(bytes);
        (await doc.copyPages(src, src.getPageIndices())).forEach(p => doc.addPage(p));
      } else if (['png', 'jpg', 'jpeg'].includes(ext)) {
        const img = ext === 'png' ? await doc.embedPng(bytes) : await doc.embedJpg(bytes);
        const page = doc.addPage([595.28, 841.89]);
        const s = Math.min(595.28 / img.width, 841.89 / img.height) * .96;
        page.drawImage(img, { x: (595.28 - img.width * s) / 2, y: (841.89 - img.height * s) / 2, width: img.width * s, height: img.height * s });
      }
    }
    if (!doc.getPageCount()) return { ok: false, msg: '没有可合并的页面（支持 PDF / PNG / JPG）' };
    const out = await doc.save();
    const { canceled, filePath } = await dialog.showSaveDialog(win, {
      title: '保存合并后的 PDF', defaultPath: path.join(app.getPath('documents'), '合并发票.pdf'),
      filters: [{ name: 'PDF 文件', extensions: ['pdf'] }]
    });
    if (canceled) return { ok: false, canceled: true, msg: '已取消保存' };
    fs.writeFileSync(filePath, Buffer.from(out));
    shell.showItemInFolder(filePath);
    return { ok: true, path: filePath, pages: doc.getPageCount() };
  } catch (e) { return { ok: false, msg: '合并失败：' + e.message }; }
});

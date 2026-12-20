/* 预加载桥接层 —— 仅暴露必要 API */
const { contextBridge, ipcRenderer } = require('electron');
const fs = require('fs');
const path = require('path');

contextBridge.exposeInMainWorld('desktop', {
  isElectron: true,
  min: () => ipcRenderer.send('win-min'),
  max: () => ipcRenderer.send('win-max'),
  close: () => ipcRenderer.send('win-close'),
  isMax: () => ipcRenderer.invoke('win-is-max'),
  onMaxChanged: (cb) => ipcRenderer.on('win-max-changed', (e, v) => cb(v)),
  readFile: (rel) => fs.readFileSync(path.join(__dirname, rel), 'utf8'),
  getPrinters: () => ipcRenderer.invoke('get-printers'),
  printerProperties: (name) => ipcRenderer.invoke('printer-properties', name),
  doPrint: (opts) => ipcRenderer.invoke('do-print', opts),
  mergePdf: (files) => ipcRenderer.invoke('merge-pdf', { files }),
  exportSheet: (payload) => ipcRenderer.invoke('export-sheet', payload)
});

const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('c2', {
  win: {
    minimize: () => ipcRenderer.send('win:minimize'),
    maximize: () => ipcRenderer.send('win:maximize'),
    close:    () => ipcRenderer.send('win:close')
  },
  serial: {
    list:       () => ipcRenderer.invoke('serial:list'),
    connect:    (portPath, baudRate) => ipcRenderer.invoke('serial:connect', { portPath, baudRate }),
    disconnect: () => ipcRenderer.invoke('serial:disconnect'),
    send:       (cmd) => ipcRenderer.invoke('serial:send', cmd),
    onLine:     (cb) => ipcRenderer.on('serial:line', (_e, line) => cb(line)),
    onStatus:   (cb) => ipcRenderer.on('serial:status', (_e, st) => cb(st))
  },
  file: {
    save: (defaultName, filters, content) => ipcRenderer.invoke('file:save', { defaultName, filters, content }),
    open: (filters) => ipcRenderer.invoke('file:open', { filters })
  },
  fw: {
    scan:         () => ipcRenderer.invoke('fw:scan'),
    openBuildDir: () => ipcRenderer.invoke('fw:openBuildDir'),
    build:        (toolchainDir) => ipcRenderer.invoke('fw:build', { toolchainDir }),
    onLog:        (cb) => ipcRenderer.on('fw:log', (_e, chunk) => cb(chunk))
  }
});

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
  },
  wlink: {
    probe:      (opts) => ipcRenderer.invoke('wlink:probe', opts),
    status:     (opts) => ipcRenderer.invoke('wlink:status', opts),
    flash:      (opts) => ipcRenderer.invoke('wlink:flash', opts),
    erase:      (opts) => ipcRenderer.invoke('wlink:erase', opts),
    reset:      (opts) => ipcRenderer.invoke('wlink:reset', opts),
    modeSwitch: (opts) => ipcRenderer.invoke('wlink:modeSwitch', opts),
    setPower:   (opts) => ipcRenderer.invoke('wlink:setPower', opts),
    cancel:        ()     => ipcRenderer.invoke('wlink:cancel'),
    pickFile:      ()     => ipcRenderer.invoke('wlink:pickFile'),
    pickTool:      ()     => ipcRenderer.invoke('wlink:pickTool'),
    installDriver: ()     => ipcRenderer.invoke('wlink:installDriver'),
    onLog:         (cb)   => ipcRenderer.on('wlink:log', (_e, chunk) => cb(chunk)),
    onProgress: (cb)   => ipcRenderer.on('wlink:progress', (_e, info) => cb(info))
  }
});

'use strict';

const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('antsBridge', {
  getPlatformInfo: () => ipcRenderer.invoke('platform:info'),
  listMaps: () => ipcRenderer.invoke('maps:list'),
  listReplays: () => ipcRenderer.invoke('replays:list'),
  loadSettings: () => ipcRenderer.invoke('settings:load'),
  saveSettings: (patch) => ipcRenderer.invoke('settings:save', patch),
  fetchHubState: (options) => ipcRenderer.invoke('hub:fetchState', options),
  launchGame: (options) => ipcRenderer.invoke('game:launch', options),
  pickBinary: () => ipcRenderer.invoke('dialog:pickBinary'),
  onGameStatus: (callback) => {
    if (typeof callback !== 'function') return () => {};
    const listener = (_event, payload) => callback(payload);
    ipcRenderer.on('game:status', listener);
    return () => ipcRenderer.removeListener('game:status', listener);
  },
  windowControl: (action) => ipcRenderer.send('window:control', action),
});

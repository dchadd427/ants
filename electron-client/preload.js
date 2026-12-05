'use strict';

const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('antsBridge', {
  getPlatformInfo: () => ipcRenderer.invoke('platform:info'),
  listMaps: () => ipcRenderer.invoke('maps:list'),
  listReplays: () => ipcRenderer.invoke('replays:list'),
  loadSettings: () => ipcRenderer.invoke('settings:load'),
  saveSettings: (patch) => ipcRenderer.invoke('settings:save', patch),
  fetchHubState: (options) => ipcRenderer.invoke('hub:fetchState', options),
  loginDiscord: (options) => ipcRenderer.invoke('auth:loginDiscord', options),
  logoutDiscord: (options) => ipcRenderer.invoke('auth:logoutDiscord', options),
  checkForUpdates: () => ipcRenderer.invoke('updater:check'),
  installUpdate: () => ipcRenderer.invoke('updater:install'),
  onUpdaterStatus: (callback) => {
    if (typeof callback !== 'function') return () => {};
    const listener = (_event, payload) => callback(payload);
    ipcRenderer.on('updater:status', listener);
    return () => ipcRenderer.removeListener('updater:status', listener);
  },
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

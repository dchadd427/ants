'use strict';

const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('antsBridge', {
  getPlatformInfo: () => ipcRenderer.invoke('platform:info'),
  listMaps: () => ipcRenderer.invoke('maps:list'),
  cacheMapThumb: (mapName, hash) => ipcRenderer.invoke('maps:cacheThumb', mapName, hash),
  onMapsUpdated: (callback) => {
    if (typeof callback !== 'function') return () => {};
    const listener = (_event, payload) => callback(payload);
    ipcRenderer.on('maps:updated', listener);
    return () => ipcRenderer.removeListener('maps:updated', listener);
  },
  fetchMatchHistory: (options) => ipcRenderer.invoke('history:fetch', options),
  fetchMatchDetail: (id) => ipcRenderer.invoke('history:detail', id),
  fetchDeathMap: (mapName) => ipcRenderer.invoke('history:deaths', mapName),
  onDeeplinkJoin: (callback) => {
    if (typeof callback !== 'function') return () => {};
    const listener = (_event, payload) => callback(payload);
    ipcRenderer.on('deeplink:join', listener);
    return () => ipcRenderer.removeListener('deeplink:join', listener);
  },
  loadSettings: () => ipcRenderer.invoke('settings:load'),
  saveSettings: (patch) => ipcRenderer.invoke('settings:save', patch),
  loadGameSettings: () => ipcRenderer.invoke('gameSettings:load'),
  saveGameSettings: (patch) => ipcRenderer.invoke('gameSettings:save', patch),
  resetAllSettings: () => ipcRenderer.invoke('settings:resetAll'),
  getLoginItemSettings: () => ipcRenderer.invoke('system:getLoginItemSettings'),
  setLoginItemSettings: (enabled) => ipcRenderer.invoke('system:setLoginItemSettings', Boolean(enabled)),
  fetchHubState: () => ipcRenderer.invoke('hub:fetchState'),
  assignShard: () => ipcRenderer.invoke('hub:assignShard'),
  fetchHubPlayIdentity: () => ipcRenderer.invoke('hub:fetchPlayIdentity'),
  checkActiveMatch: (options) => ipcRenderer.invoke('rejoin:checkActiveMatch', options),
  takeLobbyReturnKey: (room) => ipcRenderer.invoke('rejoin:takeLobbyReturnKey', room),
  forgetRejoinOffer: (room) => ipcRenderer.invoke('rejoin:forgetRejoinOffer', room),
  saveActiveMatch: (payload) => ipcRenderer.invoke('rejoin:saveActiveMatch', payload),
  clearActiveMatch: (payload) => ipcRenderer.invoke('rejoin:clearActiveMatch', payload),
  rejoinActiveMatch: (options) => ipcRenderer.invoke('rejoin:launchActiveMatch', options),
  loadCloudSettings: () => ipcRenderer.invoke('hub:loadCloudSettings'),
  saveCloudSettings: (patch) => ipcRenderer.invoke('hub:saveCloudSettings', patch),
  requestAttention: () => ipcRenderer.invoke('window:requestAttention'),
  startVoiceDictation: () => ipcRenderer.invoke('ants:start-voice-dictation'),
  uploadChatImage: (bytes) => ipcRenderer.invoke('hub:uploadImage', bytes),
  saveChatImage: (imgPath, suggestedName) => ipcRenderer.invoke('hub:saveChatImage', imgPath, suggestedName),
  openAdminWindow: () => ipcRenderer.invoke('hub:openAdminWindow'),
  loginLocal: (register, username, password) => ipcRenderer.invoke('auth:loginLocal', register, username, password),
  loginDiscord: () => ipcRenderer.invoke('auth:loginDiscord'),
  logoutDiscord: () => ipcRenderer.invoke('auth:logoutDiscord'),
  checkForUpdates: () => ipcRenderer.invoke('updater:check'),
  installUpdate: () => ipcRenderer.invoke('updater:install'),
  onUpdaterStatus: (callback) => {
    if (typeof callback !== 'function') return () => {};
    const listener = (_event, payload) => callback(payload);
    ipcRenderer.on('updater:status', listener);
    return () => ipcRenderer.removeListener('updater:status', listener);
  },
  leaveOnlineGame: () => ipcRenderer.invoke('game:leaveOnline'),
  launchGame: (options) => ipcRenderer.invoke('game:launch', options),
  onGameStatus: (callback) => {
    if (typeof callback !== 'function') return () => {};
    const listener = (_event, payload) => callback(payload);
    ipcRenderer.on('game:status', listener);
    return () => ipcRenderer.removeListener('game:status', listener);
  },
  onSystemWake: (callback) => {
    if (typeof callback !== 'function') return () => {};
    const listener = (_event, payload) => callback(payload);
    ipcRenderer.on('system:wake', listener);
    return () => ipcRenderer.removeListener('system:wake', listener);
  },
  onCloseRequested: (callback) => {
    if (typeof callback !== 'function') return () => {};
    const listener = (_event, payload) => callback(payload);
    ipcRenderer.on('window:close-requested', listener);
    return () => ipcRenderer.removeListener('window:close-requested', listener);
  },
  resolveWindowClose: (payload) => ipcRenderer.invoke('window:resolveClose', payload),
  setDiscordPresence: (presence) => ipcRenderer.invoke('discord:setPresence', presence),
  openExternal: (url) => ipcRenderer.invoke('shell:openExternal', url),
});

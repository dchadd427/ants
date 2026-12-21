'use strict';

window.createMobileNavigation = function createMobileNavigation({
    state, platform, $, updateChatDockVisibility,
}) {
  function isMobileTabMode() {
    if (typeof window === 'undefined') return false;
    return window.innerWidth <= 768 || window.innerHeight <= 500;
  }

  function updateMobileTabLabels() {
    const lbl = $('mobileTabGamesLabel');
    if (!lbl) return;
    if (state.activeView === 'lobby') lbl.textContent = 'Room';
    else if (state.activeView === 'history' || state.activeView === 'watch') lbl.textContent = 'History';
    else if (state.activeView === 'mapmaker') lbl.textContent = 'Maps';
    else lbl.textContent = 'Games';
  }

  function updateMobileTabBadges() {
    const chatBadge = $('mobileTabChatBadge');
    if (chatBadge) {
      const count = state.mobileTab === 'chat' ? 0 : Math.max(0, state.mobileChatUnread + state.mobileRoomUnread);
      if (count > 0) {
        chatBadge.textContent = count > 99 ? '99+' : String(count);
        chatBadge.classList.remove('hidden');
      } else {
        chatBadge.textContent = '0';
        chatBadge.classList.add('hidden');
      }
    }
    const gamesBadge = $('mobileTabGamesBadge');
    if (gamesBadge) {
      const lobbiesCount = Array.isArray(state.hub && state.hub.lobbies) ? state.hub.lobbies.length : 0;
      const liveCount = Array.isArray(state.hub && state.hub.live) ? state.hub.live.length : 0;
      const activeGames = lobbiesCount + liveCount;
      if (activeGames > 0) {
        gamesBadge.textContent = activeGames > 99 ? '99+' : String(activeGames);
        gamesBadge.classList.remove('hidden');
      } else {
        gamesBadge.textContent = '0';
        gamesBadge.classList.add('hidden');
      }
    }
    const playersBadge = $('mobileTabPlayersBadge');
    if (playersBadge) {
      const statsOnline = state.hub && state.hub.stats && typeof state.hub.stats.online === 'number' ? state.hub.stats.online : 0;
      const displayOnline = state.onlineCount > 0 ? state.onlineCount : statsOnline;
      playersBadge.textContent = displayOnline > 99 ? '99+' : String(displayOnline);
    }
  }

  function setMobileTab(tab) {
    const next = tab === 'chat' || tab === 'players' ? tab : 'games';
    state.mobileTab = next;
    if (document.body) {
      document.body.dataset.mobileTab = next;
    }
    const nav = $('mobileBottomTabs');
    if (nav) {
      nav.querySelectorAll('[data-mobile-tab]').forEach((btn) => {
        const active = btn.dataset.mobileTab === next;
        btn.classList.toggle('active', active);
        btn.setAttribute('aria-selected', active ? 'true' : 'false');
      });
    }
    if (next === 'chat') {
      state.mobileChatUnread = 0;
      state.mobileRoomUnread = 0;
      state.chatExpanded = true;
      if (state.activeChatTab === 'room') state.roomChatUnread = 0;
      else state.chatUnread = 0;
      updateChatDockVisibility();
      const feed = state.activeChatTab === 'room' ? $('roomChatFeed') : $('globalChatFeed');
      if (feed) {
        requestAnimationFrame(() => {
          feed.scrollTop = feed.scrollHeight;
        });
      }
    }
    if (next !== 'players' && state.mobilePlayersDrawerOpen) {
      state.mobilePlayersDrawerOpen = false;
      const sidebar = $('rightSidebar');
      const backdrop = $('mobileDrawerBackdrop');
      const toggleBtn = $('btnMobilePlayers');
      if (sidebar) sidebar.classList.remove('drawer-open');
      if (backdrop) backdrop.classList.add('hidden');
      if (toggleBtn) toggleBtn.setAttribute('aria-expanded', 'false');
    }
    updateMobileTabBadges();
  }

  const mobileNavRestoreStack = [];

  function setMobileNavDrawer(open) {
    const topnav = document.querySelector('header.topnav');
    const toggleBtn = $('btnMobileNavToggle');
    const drawer = $('mobileNavDrawer');
    if (!topnav || !drawer) return;
    const next = Boolean(open);
    if (next === state.mobileNavDrawerOpen) return;
    state.mobileNavDrawerOpen = next;

    if (next) {
      mobileNavRestoreStack.length = 0;
      const profileRow = drawer.querySelector('.mobile-nav-profile-row');
      const authRow = drawer.querySelector('.mobile-nav-auth-row');
      const linksSlot = drawer.querySelector('.mobile-nav-links');
      const footerSlot = drawer.querySelector('.mobile-nav-footer');
      const moveInto = (el, slot) => {
        if (!el || !slot || el.parentNode === slot) return;
        mobileNavRestoreStack.push({ el, parent: el.parentNode, next: el.nextSibling });
        slot.appendChild(el);
      };
      moveInto($('profilePill'), profileRow);
      moveInto($('btnOpenSettings'), profileRow);
      moveInto($('btnDiscordLogin'), authRow);
      moveInto($('btnDiscordLogout'), authRow);
      moveInto(topnav.querySelector('.nav-tabs'), linksSlot);
      moveInto($('tutorialNavPill'), linksSlot);
      moveInto($('btnAdminPanel'), linksSlot);
      moveInto($('btnUpdateReady'), linksSlot);
      moveInto($('navStatsChip'), footerSlot);
      if (!(typeof platform !== 'undefined' && platform && platform.isElectron)) {
        moveInto($('webDesktopAppCta'), footerSlot);
      }
      moveInto($('devServerBadge'), footerSlot);
      topnav.classList.add('is-mobile-menu-open');
      if (toggleBtn) {
        toggleBtn.setAttribute('aria-expanded', 'true');
        toggleBtn.setAttribute('aria-label', 'Close menu');
      }
    } else {
      topnav.classList.remove('is-mobile-menu-open');
      if (toggleBtn) {
        toggleBtn.setAttribute('aria-expanded', 'false');
        toggleBtn.setAttribute('aria-label', 'Open menu');
      }
      for (let i = mobileNavRestoreStack.length - 1; i >= 0; i--) {
        const rec = mobileNavRestoreStack[i];
        if (!rec.el || !rec.parent) continue;
        if (rec.next && rec.next.parentNode === rec.parent) {
          rec.parent.insertBefore(rec.el, rec.next);
        } else {
          rec.parent.appendChild(rec.el);
        }
      }
      mobileNavRestoreStack.length = 0;
    }
  }

  function setMobilePlayersDrawer(open) {
    const next = Boolean(open);
    if (isMobileTabMode()) {
      if (next) setMobileTab('players');
      else if (state.mobileTab === 'players') setMobileTab('games');
      state.mobilePlayersDrawerOpen = false;
      return;
    }
    state.mobilePlayersDrawerOpen = next;
    const sidebar = $('rightSidebar');
    const backdrop = $('mobileDrawerBackdrop');
    const toggleBtn = $('btnMobilePlayers');
    if (sidebar) sidebar.classList.toggle('drawer-open', next);
    if (backdrop) backdrop.classList.toggle('hidden', !next);
    if (toggleBtn) toggleBtn.setAttribute('aria-expanded', next ? 'true' : 'false');
  }

  function loadChatChimePref() {
    try {
      state.chatChimeMuted = localStorage.getItem('ants_chat_chime_muted_v1') === '1';
    } catch (_err) {
      state.chatChimeMuted = false;
    }
    syncChatChimeButton();
  }

  function syncChatChimeButton() {
    const btn = $('btnToggleChatChime');
    if (!btn) return;
    const muted = Boolean(state.chatChimeMuted);
    btn.classList.toggle('is-muted', muted);
    btn.setAttribute('aria-pressed', muted ? 'false' : 'true');
    btn.title = muted ? 'Mention & whisper chime: Muted (click to enable)' : 'Mention & whisper chime: On (click to mute)';
  }

  return {
    isMobileTabMode, updateMobileTabLabels, updateMobileTabBadges, setMobileTab,
    setMobileNavDrawer, setMobilePlayersDrawer, loadChatChimePref, syncChatChimeButton,
  };
};

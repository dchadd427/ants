(function (root, factory) {
  'use strict';
  const api = factory(root);
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else {
    root.AntsChatPlus = api;
  }
})(typeof self !== 'undefined' ? self : globalThis, function (root) {
  'use strict';

  // All 61 Nano Banana Golden-Glass Pack icons (ordered: 6 Ant Class Heads + Cylindrical Bomb + Anthill + Pretzel + Lunchbox first).
  // Only this local table supplies image filenames. Reaction payloads stay Unicode (shortcode-only entries map to '').
  const pack = new Map([
    // Ants & Game (18) — ALL 6 Ant Class Heads + Cylindrical Bomb + Anthill + Pretzel + Lunchbox right at the top
    ['ant', '🐜'], ['soldierant', ''], ['bomberant', ''], ['fireant', ''], ['swimmerant', ''], ['thiefant', ''],
    ['bomb', '💣'], ['anthill', ''], ['pretzel', '🥨'], ['lunchbox', ''],
    ['pizza', '🍕'], ['explosion', '💥'], ['fight', '⚔️'], ['shield', '🛡️'],
    ['splash', '💧'], ['hourglass', '⏳'], ['players', '👥'], ['unlocked', '🔓'],
    // Reactions (26)
    ['thumbsup', '👍'], ['thumbsdown', '👎'], ['lol', '😂'], ['rofl', '🤣'],
    ['wink', '😉'], ['hearteyes', '😍'], ['cool', '😎'], ['smirk', '😏'],
    ['sweat', '😅'], ['think', '🤔'], ['eyes', '👀'], ['shush', '🤫'],
    ['salute', '🫡'], ['plead', '🥺'], ['cry', '😢'], ['angry', '😡'],
    ['devil', '😈'], ['wow', '🤯'], ['dizzy', '😵'], ['sleep', '😴'],
    ['clap', '👏'], ['wave', '👋'], ['flex', '💪'], ['heart', '❤️'],
    ['brokenheart', '💔'], ['popcorn', '🍿'],
    // Hype & Callouts (17)
    ['gg', ''], ['gl', ''], ['wp', ''], ['ez', ''], ['rip', '🪦'],
    ['fire', '🔥'], ['hundred', '💯'], ['trophy', '🏆'], ['crown', '👑'],
    ['star', '⭐'], ['rocket', '🚀'], ['bolt', '⚡'], ['target', '🎯'],
    ['party', '🎉'], ['salt', '🧂'], ['skull', '💀'], ['ghost', '👻'],
  ]);
  const ALLOWED_REACTIONS = Object.freeze(['thumbsup', 'fire', 'lol', 'ant', 'trophy', 'skull'].map(name => pack.get(name)));
  const emojiNames = Object.freeze([...pack.keys()]);
  const aliases = new Map([
    [':+1:', 'thumbsup'], [':-1:', 'thumbsdown'], [':100:', 'hundred'],
    [':)', 'lol'], [':-)', 'lol'], [':D', 'lol'], [':-D', 'lol'],
    ['<3', 'heart'], [':(', 'cry'], [':-(', 'cry'], ['B)', 'cool'], ['>:(', 'angry'],
    [':O', 'wow'], [';)', 'wink'], [';-)', 'wink'],
    [':worker:', 'ant'], [':workerant:', 'ant'],
    [':bomber:', 'bomberant'], [':soldier:', 'soldierant'], [':combatant:', 'soldierant'],
    [':swimmer:', 'swimmerant'], [':firefighter:', 'fireant'], [':thief:', 'thiefant'], [':bandit:', 'thiefant'],
    [':hill:', 'anthill'], [':colony:', 'anthill'], [':lunch:', 'lunchbox'],
    [':boom:', 'explosion'], [':blast:', 'explosion'], [':swords:', 'fight'],
    [':water:', 'splash'], [':drop:', 'splash'], [':timer:', 'hourglass'], ['⌛', 'hourglass'],
    [':squad:', 'players'], [':open:', 'unlocked'],
    [':joy:', 'lol'], [':lmao:', 'rofl'], [':love:', 'hearteyes'], [':sunglasses:', 'cool'],
    [':phew:', 'sweat'], [':hmm:', 'think'], [':look:', 'eyes'], [':shh:', 'shush'], [':quiet:', 'shush'],
    [':o7:', 'salute'], [':pls:', 'plead'], [':please:', 'plead'], [':sad:', 'cry'], [':rage:', 'angry'],
    [':evil:', 'devil'], [':mindblown:', 'wow'], [':ko:', 'dizzy'], [':zzz:', 'sleep'],
    [':hi:', 'wave'], [':bye:', 'wave'], [':strong:', 'flex'], [':muscle:', 'flex'], [':heartbreak:', 'brokenheart'],
    [':glhf:', 'gl'], [':tombstone:', 'rip'], [':grave:', 'rip'], [':lit:', 'fire'],
    [':win:', 'trophy'], [':king:', 'crown'], [':zap:', 'bolt'], [':lightning:', 'bolt'],
    [':bullseye:', 'target'], [':tada:', 'party'], [':celebrate:', 'party'], [':salty:', 'salt'],
    [':dead:', 'skull'], [':boo:', 'ghost'],
  ]);
  for (const [name, ch] of pack) {
    aliases.set(':' + name + ':', name);
    if (ch) aliases.set(ch.replace('\ufe0f', ''), name);
  }
  const shortcodeNames = Object.freeze([
    ...emojiNames,
    ...[...aliases.keys()]
      .filter(k => /^:[a-z0-9+-]+:$/.test(k))
      .map(k => k.slice(1, -1))
      .filter(k => !pack.has(k)),
  ]);

  // Extra search words per Ants Pack entry (the unified picker also searches shortcode names and aliases).
  const packWords = Object.freeze({
    ant: ['ants', 'worker', 'colony', 'bug', 'class'],
    soldierant: ['ant', 'ants', 'soldier', 'combat', 'combatant', 'helmet', 'army', 'class'],
    bomberant: ['ant', 'ants', 'bomber', 'bomb', 'goggles', 'pilot', 'class'],
    fireant: ['ant', 'ants', 'fire', 'firefighter', 'helmet', 'hat', 'class'],
    swimmerant: ['ant', 'ants', 'swimmer', 'swim', 'snorkel', 'mask', 'goggles', 'class'],
    thiefant: ['ant', 'ants', 'thief', 'bandit', 'steal', 'robber', 'bandana', 'class'],
    bomb: ['boom', 'explode', 'fuse', 'cylindrical', 'dynamite'],
    anthill: ['ant', 'ants', 'hill', 'mound', 'base', 'home', 'bottlecap', 'colony'],
    pretzel: ['food', 'snack', 'twist', 'bread'],
    lunchbox: ['food', 'lunch', 'box', 'picnic', 'treasure', 'case'],
    pizza: ['food', 'slice', 'cheese'],
    explosion: ['boom', 'blast', 'kaboom', 'detonate', 'bang'],
    fight: ['battle', 'swords', 'attack', 'duel', 'combat'],
    shield: ['defend', 'guard', 'armor', 'block'],
    splash: ['water', 'drop', 'droplet', 'pond', 'wet'],
    hourglass: ['time', 'timer', 'wait', 'clock', 'sand'],
    players: ['people', 'squad', 'team', 'lobby', 'group'],
    unlocked: ['open', 'lock', 'padlock', 'public', 'room'],
    thumbsup: ['thumbs', 'like', 'yes', 'good', 'ok', 'approve'],
    thumbsdown: ['thumbs', 'dislike', 'no', 'bad', 'boo'],
    lol: ['laugh', 'funny', 'tears', 'joy', 'haha'],
    rofl: ['laugh', 'rolling', 'lmao', 'hilarious', 'haha'],
    wink: ['flirt', 'blink', 'playful'],
    hearteyes: ['love', 'adore', 'crush', 'amazing'],
    cool: ['sunglasses', 'shades', 'chill', 'swag'],
    smirk: ['smug', 'sly', 'grin', 'clever'],
    sweat: ['phew', 'nervous', 'relief', 'close'],
    think: ['thinking', 'hmm', 'wonder', 'ponder'],
    eyes: ['look', 'watch', 'see', 'peeking', 'stare'],
    shush: ['shh', 'quiet', 'secret', 'silence'],
    salute: ['respect', 'o7', 'honor', 'yes', 'sir'],
    plead: ['please', 'beg', 'puppy', 'cute', 'mercy'],
    cry: ['sad', 'tear', 'unhappy', 'sob'],
    angry: ['mad', 'rage', 'furious', 'upset'],
    devil: ['evil', 'horns', 'demon', 'mischief'],
    wow: ['shock', 'mindblown', 'amazed', 'whoa'],
    dizzy: ['ko', 'knocked', 'dazed', 'stunned', 'spiral'],
    sleep: ['zzz', 'tired', 'snooze', 'afk', 'nap'],
    clap: ['applause', 'bravo', 'praise'],
    wave: ['hello', 'hi', 'bye', 'welcome'],
    flex: ['strong', 'muscle', 'biceps', 'power', 'carry'],
    heart: ['love', 'like', 'red'],
    brokenheart: ['heartbreak', 'sad', 'ouch', 'betrayal'],
    popcorn: ['watch', 'spectate', 'drama', 'snack', 'movie'],
    gg: ['good', 'game', 'match'],
    gl: ['good', 'luck', 'have', 'fun', 'glhf'],
    wp: ['well', 'played', 'nice'],
    ez: ['easy', 'win', 'sweep'],
    rip: ['rest', 'peace', 'tombstone', 'grave', 'dead', 'rekt'],
    fire: ['flame', 'hot', 'lit', 'streak'],
    hundred: ['100', 'perfect', 'score', 'max', 'facts'],
    trophy: ['win', 'winner', 'champion', 'cup', 'first'],
    crown: ['king', 'queen', 'royal', 'leader', 'mvp'],
    star: ['gold', 'favorite', 'mvp', 'shine'],
    rocket: ['launch', 'fast', 'space', 'moon', 'boost'],
    bolt: ['lightning', 'zap', 'fast', 'speed', 'shock', 'electric'],
    target: ['bullseye', 'aim', 'snipe', 'direct', 'hit'],
    party: ['celebrate', 'tada', 'confetti', 'congrats', 'hooray'],
    salt: ['salty', 'mad', 'tilt', 'shaker'],
    skull: ['dead', 'death', 'bones', 'rekt'],
    ghost: ['spooky', 'boo', 'phantom', 'vanish'],
  });
  const emojiLabels = Object.freeze({
    ant: 'Ant',
    soldierant: 'Soldier Ant',
    bomberant: 'Bomber Ant',
    fireant: 'Fire Ant',
    swimmerant: 'Swimmer Ant',
    thiefant: 'Thief Ant',
    bomb: 'Ants Bomb',
    anthill: 'Anthill',
    pretzel: 'Pretzel',
    lunchbox: 'Lunchbox',
    pizza: 'Pizza',
    explosion: 'Explosion',
    fight: 'Fight',
    shield: 'Shield',
    splash: 'Splash',
    hourglass: 'Hourglass',
    players: 'Players',
    unlocked: 'Unlocked',
    thumbsup: 'Thumbs Up',
    thumbsdown: 'Thumbs Down',
    lol: 'Laugh',
    rofl: 'ROFL',
    wink: 'Wink',
    hearteyes: 'Heart Eyes',
    cool: 'Cool',
    smirk: 'Smirk',
    sweat: 'Sweat Smile',
    think: 'Thinking',
    eyes: 'Eyes',
    shush: 'Shush',
    salute: 'Salute',
    plead: 'Pleading',
    cry: 'Crying',
    angry: 'Angry',
    devil: 'Devil',
    wow: 'Mind Blown',
    dizzy: 'Dizzy',
    sleep: 'Sleeping',
    clap: 'Clap',
    wave: 'Wave',
    flex: 'Flex',
    heart: 'Heart',
    brokenheart: 'Broken Heart',
    popcorn: 'Popcorn',
    gg: 'GG',
    gl: 'GL',
    wp: 'WP',
    ez: 'EZ',
    rip: 'RIP',
    fire: 'Fire',
    hundred: '100',
    trophy: 'Trophy',
    crown: 'Crown',
    star: 'Star',
    rocket: 'Rocket',
    bolt: 'Bolt',
    target: 'Target',
    party: 'Party',
    salt: 'Salt',
    skull: 'Skull',
    ghost: 'Ghost',
  });
  function emojiUnicode(name) { return pack.get(name) || ''; }
  function emojiName(tokenOrName) {
    const raw = String(tokenOrName || '').trim();
    if (!raw) return '';
    if (pack.has(raw)) return raw;
    const stripped = raw.replace(/\ufe0f/g, '');
    return aliases.get(raw) || aliases.get(stripped) || '';
  }
  function emojiLabel(tokenOrName) {
    const resolved = emojiName(tokenOrName);
    if (resolved && emojiLabels[resolved]) return emojiLabels[resolved];
    return 'Reaction';
  }
  function emojiKeywords(name) {
    const out = [name];
    for (const [token, target] of aliases) {
      if (target === name && /^:[a-z0-9+-]+:$/.test(token)) out.push(token.slice(1, -1));
    }
    for (const word of packWords[name] || []) out.push(word);
    return [...new Set(out)];
  }

  // Skip URLs and leave compound emoji (skin tones, joined sequences) intact.
  const emojiPattern = /\b[a-zA-Z][a-zA-Z0-9+.-]*:\/\/[^\s]+|:[a-z0-9+-]+:|(?<![\p{L}\p{N}_/])(?:>:\(|:-?[()D]|<3|B\)|:O|;-?\))(?=$|[\s.,!?;)\]])|(?<!\u200d)\p{Extended_Pictographic}\ufe0f?(?![\ufe0f\u200d\p{Emoji_Modifier}])/gu;
  // Composer live pattern: matches completed :shortcodes: and mapped Unicode emojis while leaving partial :ant and ASCII faces untouched during typing.
  const composerEmojiPattern = /\b[a-zA-Z][a-zA-Z0-9+.-]*:\/\/[^\s]+|:[a-z0-9+-]+:|(?<!\u200d)\p{Extended_Pictographic}\ufe0f?(?![\ufe0f\u200d\p{Emoji_Modifier}])/gu;

  function isJumboEmojiMessage(text) {
    const str = String(text || '').trim();
    if (!str) return false;
    let count = 0;
    let cursor = 0;
    for (const match of str.matchAll(emojiPattern)) {
      const token = match[0];
      const name = aliases.get(token.replace(/\ufe0f/g, ''));
      if (!name) return false;
      if (str.slice(cursor, match.index).trim() !== '') return false;
      count++;
      if (count > 3) return false;
      cursor = match.index + token.length;
    }
    if (str.slice(cursor).trim() !== '') return false;
    return count >= 1 && count <= 3;
  }

  function appendEmojiText(container, text, opts) {
    const doc = container.ownerDocument || document;
    const omitTitle = Boolean(opts && opts.omitTitle);
    let start = 0;
    for (const match of text.matchAll(emojiPattern)) {
      const token = match[0];
      const name = aliases.get(token.replace('\ufe0f', ''));
      if (!name) continue;
      if (match.index > start) container.appendChild(doc.createTextNode(text.slice(start, match.index)));
      const img = doc.createElement('img');
      img.className = 'ants-emoji emoji-' + name;
      img.src = '../../assets/ui_3d/emojis/' + name + '.png';
      img.alt = token;
      if (!omitTitle) img.title = ':' + name + ':';
      container.appendChild(img);
      start = match.index + token.length;
    }
    if (start < text.length) container.appendChild(doc.createTextNode(text.slice(start)));
  }

  function replaceUnicodeEmojisWithShortcodes(text) {
    const str = String(text || '');
    if (!str) return '';
    let out = '';
    let start = 0;
    for (const match of str.matchAll(emojiPattern)) {
      const token = match[0];
      if (/^[\x20-\x7e]+$/.test(token)) continue;
      const name = aliases.get(token.replace('\ufe0f', ''));
      if (!name) continue;
      if (match.index > start) out += str.slice(start, match.index);
      out += ':' + name + ':';
      start = match.index + token.length;
    }
    if (start === 0) return str;
    if (start < str.length) out += str.slice(start);
    return out;
  }

  function bindEmojiMotion(win) {
    const key = 'ants_animated_emojis';
    const doc = win.document;
    let enabled = true;
    try { enabled = win.localStorage.getItem(key) !== '0'; } catch (_) {}
    function sync() {
      doc.documentElement.classList.toggle('no-emoji-anim', !enabled);
      for (const input of doc.querySelectorAll('.emoji-setting input')) input.checked = enabled;
    }
    sync();
    doc.addEventListener('change', (event) => {
      if (!event.target.matches('.emoji-setting input')) return;
      enabled = event.target.checked;
      try { win.localStorage.setItem(key, enabled ? '1' : '0'); } catch (_) {}
      sync();
    });
    // Browsers can omit image alt text when copying a selection.
    doc.addEventListener('copy', (event) => {
      const selection = win.getSelection();
      if (!event.clipboardData || !selection || selection.isCollapsed || !selection.rangeCount) return;
      const fragment = selection.getRangeAt(0).cloneContents();
      if (!fragment.querySelector('img.ants-emoji')) return;
      for (const img of fragment.querySelectorAll('img')) img.replaceWith(img.alt);
      for (const row of fragment.querySelectorAll('.chat-line, br')) row.after('\n');
      event.clipboardData.setData('text/plain', fragment.textContent);
      event.preventDefault();
    });
  }
  if (root.document?.getElementById?.('animatedEmojis')) bindEmojiMotion(root);

  const IGNORED_STORAGE_KEY = 'ants_chat_ignored_v1';
  const MAX_INPUT_HISTORY = 50;
  const GROUP_WINDOW_MS = 2 * 60 * 1000;

  function isAdminRole(role) {
    const r = String(role || '').toLowerCase();
    return r === 'admin' || r === 'owner';
  }

  function isModRole(role) {
    const r = String(role || '').toLowerCase();
    return r === 'mod' || r === 'moderator' || isAdminRole(r);
  }

  function roleRank(role) {
    const r = String(role || '').toLowerCase();
    if (r === 'owner') return 4;
    if (r === 'admin') return 3;
    if (r === 'mod' || r === 'moderator') return 2;
    return 0;
  }

  function canDeleteChatMessage(line, selfInfo) {
    if (!line || typeof line !== 'object' || !selfInfo || typeof selfInfo !== 'object') return false;
    if (!selfInfo.authenticated) return false;
    if (!Number.isInteger(line.id) || line.id <= 0) return false;
    if (line.sys === true || line.kind === 'sys' || line.whisper || line.kind === 'whisper') return false;
    if (!isModRole(selfInfo.role)) return false;

    const selfK = typeof selfInfo.k === 'string' ? selfInfo.k : '';
    const lineK = typeof line.k === 'string' ? line.k : '';
    const selfName = String(selfInfo.name || '').trim().toLowerCase();
    const lineAuthor = String(line.author || line.who || line.name || '').trim().toLowerCase();
    const isOwn = Boolean(
      (selfK && lineK && selfK === lineK) ||
      (!lineK && selfName && lineAuthor && selfName === lineAuthor)
    );
    if (isOwn) return true;

    const viewerRank = roleRank(selfInfo.role);
    const targetRole = line.role || (line.mod ? 'mod' : 'none');
    const targetRank = roleRank(targetRole);
    return viewerRank > targetRank;
  }

  const COMMANDS = Object.freeze([
    Object.freeze({ name: 'help', usage: '/help [cmd]', desc: 'Show available slash commands', category: 'chat', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'me', usage: '/me <action>', desc: 'Send an emote action line', category: 'chat', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'w', usage: '/w <player> <msg>', desc: 'Send a private whisper to a player', category: 'social', minRole: 'none', argType: 'player' }),
    Object.freeze({ name: 'msg', usage: '/msg <player> <msg>', desc: 'Send a private direct message', category: 'social', minRole: 'none', argType: 'player' }),
    Object.freeze({ name: 'r', usage: '/r <msg>', desc: 'Reply to the last player who whispered you', category: 'social', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'history', usage: '/history <player>', desc: 'Open match history filtered to a player', category: 'social', minRole: 'none', argType: 'player' }),
    Object.freeze({ name: 'who', usage: '/who', desc: 'List online players in chat', category: 'social', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'online', usage: '/online', desc: 'Show online count and active lobbies', category: 'social', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'invite', usage: '/invite <player>', desc: 'Invite a player to your current lobby', category: 'lobby', minRole: 'none', argType: 'player' }),
    Object.freeze({ name: 'host', usage: '/host [public|private]', desc: 'Host a new game lobby', category: 'lobby', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'join', usage: '/join <code>', desc: 'Join a game lobby by room code', category: 'lobby', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'roll', usage: '/roll [sides|NdM]', desc: 'Roll dice (default d100, e.g. 20 or 2d6)', category: 'fun', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'flip', usage: '/flip', desc: 'Flip a coin (Heads or Tails)', category: 'fun', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'shrug', usage: '/shrug [msg]', desc: 'Send a message with a shrug emoticon', category: 'fun', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'ignore', usage: '/ignore <player>', desc: 'Hide chat messages from a player locally', category: 'social', minRole: 'none', argType: 'player' }),
    Object.freeze({ name: 'unignore', usage: '/unignore <player>', desc: 'Restore chat messages from an ignored player', category: 'social', minRole: 'none', argType: 'player' }),
    Object.freeze({ name: 'ignored', usage: '/ignored', desc: 'List players you are currently ignoring', category: 'social', minRole: 'none', argType: '' }),
    Object.freeze({ name: 'theme', usage: '/theme <id>', desc: 'Switch interface theme instantly', category: 'ui', minRole: 'none', argType: 'theme' }),
    Object.freeze({ name: 'clear', usage: '/clear', desc: 'Clear your local chat view', category: 'chat', minRole: 'none', argType: '' }),

    // Mod commands
    Object.freeze({ name: 'mute', usage: '/mute <player> [mins]', desc: 'Mute a player in global chat (default 10m)', category: 'mod', minRole: 'mod', argType: 'player' }),
    Object.freeze({ name: 'unmute', usage: '/unmute <player>', desc: 'Remove a chat mute from a player', category: 'mod', minRole: 'mod', argType: 'player' }),
    Object.freeze({ name: 'kick', usage: '/kick <player>', desc: 'Disconnect a player from hub chat', category: 'mod', minRole: 'mod', argType: 'player' }),
    Object.freeze({ name: 'announce', usage: '/announce <msg>', desc: 'Broadcast and pin an announcement', category: 'mod', minRole: 'mod', argType: '' }),
    Object.freeze({ name: 'pin', usage: '/pin <msg>', desc: 'Pin an announcement banner in chat', category: 'mod', minRole: 'mod', argType: '' }),
    Object.freeze({ name: 'unpin', usage: '/unpin', desc: 'Clear the pinned chat announcement', category: 'mod', minRole: 'mod', argType: '' }),
    Object.freeze({ name: 'mutes', usage: '/mutes', desc: 'List currently muted players', category: 'mod', minRole: 'mod', argType: '' }),
    Object.freeze({ name: 'rename', usage: '/rename <player> [new]', desc: 'Reset or rename a player', category: 'mod', minRole: 'mod', argType: 'player' }),
    Object.freeze({ name: 'inspect', usage: '/inspect <player>', desc: 'Inspect player status, ping, and role', category: 'mod', minRole: 'mod', argType: 'player' }),
    Object.freeze({ name: 'del', usage: '/del <id>', desc: 'Delete a chat message by ID', category: 'mod', minRole: 'mod', argType: '' }),

    // Admin commands
    Object.freeze({ name: 'ban', usage: '/ban <player>', desc: 'Ban a player from the server', category: 'admin', minRole: 'admin', argType: 'player' }),
    Object.freeze({ name: 'unban', usage: '/unban <player>', desc: 'Lift a hub ban from a player', category: 'admin', minRole: 'admin', argType: 'player' }),
    Object.freeze({ name: 'bans', usage: '/bans', desc: 'List currently banned players', category: 'admin', minRole: 'admin', argType: '' }),
    Object.freeze({ name: 'noimages', usage: '/noimages <player>', desc: 'Revoke chat image posting for a player', category: 'admin', minRole: 'admin', argType: 'player' }),
    Object.freeze({ name: 'images', usage: '/images <player>', desc: 'Restore chat image posting for a player', category: 'admin', minRole: 'admin', argType: 'player' }),
    Object.freeze({ name: 'bots', usage: '/bots <count|status|stop> [opts]', desc: 'Start, check, or stop server bot matches', category: 'admin', minRole: 'admin', argType: '' }),
  ]);

  function getVisibleCommands(role) {
    const rank = roleRank(role);
    return COMMANDS.filter((c) => {
      if (c.minRole === 'admin') return rank >= 3;
      if (c.minRole === 'mod') return rank >= 2;
      return true;
    });
  }

  function filterCommands(query, role) {
    const visible = getVisibleCommands(role);
    const q = String(query || '').trim().toLowerCase().replace(/^\/+/, '');
    if (!q) return visible.slice();
    const starts = [];
    const includes = [];
    for (const cmd of visible) {
      if (cmd.name.startsWith(q)) {
        starts.push(cmd);
      } else if (
        cmd.name.includes(q) ||
        cmd.desc.toLowerCase().includes(q) ||
        cmd.category.toLowerCase().includes(q)
      ) {
        includes.push(cmd);
      }
    }
    return starts.concat(includes);
  }

  function parseSlashCommand(rawText) {
    const text = String(rawText || '').trim();
    if (!text.startsWith('/') || text.startsWith('//')) return null;
    const body = text.slice(1).trim();
    if (!body) return null;
    const match = /^([a-zA-Z0-9_-]+)(?:\s+([\s\S]*))?$/.exec(body);
    if (!match) return null;
    return {
      cmd: match[1].toLowerCase(),
      args: (match[2] || '').trim(),
      raw: text,
    };
  }

  function splitTargetAndRest(rawArgs) {
    const s = String(rawArgs || '').trim();
    if (!s) return { target: '', rest: '' };
    if (s.startsWith('"')) {
      const end = s.indexOf('"', 1);
      if (end > 1) {
        return {
          target: s.slice(1, end).trim().replace(/^@+/, ''),
          rest: s.slice(end + 1).trim(),
        };
      }
    }
    const idx = s.search(/\s/);
    if (idx === -1) {
      return { target: s.replace(/^@+/, ''), rest: '' };
    }
    return {
      target: s.slice(0, idx).trim().replace(/^@+/, ''),
      rest: s.slice(idx + 1).trim(),
    };
  }

  function formatPlayerTarget(name) {
    const clean = String(name || '').trim();
    if (!clean) return '';
    return /\s/.test(clean) ? `"${clean}"` : clean;
  }

  function rollDiceSpec(spec, rng) {
    const rand = typeof rng === 'function' ? rng : Math.random;
    const raw = String(spec || '').trim().toLowerCase();
    let count = 1;
    let sides = 100;

    if (!raw) {
      count = 1;
      sides = 100;
    } else if (/^\d+$/.test(raw)) {
      sides = Number(raw);
    } else {
      const m = /^(\d*)d(\d+)$/.exec(raw);
      if (!m) {
        return { error: 'Usage: /roll [sides|NdM] (e.g. /roll 20 or /roll 2d6)' };
      }
      count = m[1] ? Number(m[1]) : 1;
      sides = Number(m[2]);
    }

    if (!Number.isInteger(count) || count < 1 || count > 20 || !Number.isInteger(sides) || sides < 2 || sides > 10000) {
      return { error: 'Roll limits: 1-20 dice, 2-10000 sides.' };
    }

    const rolls = [];
    let total = 0;
    for (let i = 0; i < count; i++) {
      const v = Math.floor(rand() * sides) + 1;
      const clamped = Math.max(1, Math.min(sides, v));
      rolls.push(clamped);
      total += clamped;
    }
    const label = count === 1 ? `d${sides}` : `${count}d${sides}`;
    const detail = count > 1 ? ` (${label}: ${rolls.join(' + ')})` : ` (${label})`;
    return {
      count,
      sides,
      label,
      rolls,
      total,
      text: `rolled ${total}${detail}`,
    };
  }

  function flipCoin(rng) {
    const rand = typeof rng === 'function' ? rng : Math.random;
    const result = rand() < 0.5 ? 'Heads' : 'Tails';
    return {
      result,
      text: `flipped a coin: ${result}!`,
    };
  }

  function detectAutocompleteContext(value, caretPos, role) {
    const text = String(value || '');
    const pos = typeof caretPos === 'number' && caretPos >= 0 && caretPos <= text.length ? caretPos : text.length;
    const before = text.slice(0, pos);

    // 1. Slash command name completion at start of input
    if (before.startsWith('/') && !before.startsWith('//')) {
      const cmdOnly = /^\/([a-zA-Z0-9_-]*)$/.exec(before);
      if (cmdOnly) {
        return {
          kind: 'command',
          query: cmdOnly[1].toLowerCase(),
          replaceStart: 0,
          replaceEnd: pos,
        };
      }

      // 2. First-argument completion for player or theme commands
      const argMatch = /^\/([a-zA-Z0-9_-]+)\s+([^\s"]*)$/.exec(before);
      if (argMatch) {
        const cmdName = argMatch[1].toLowerCase();
        const visible = getVisibleCommands(role);
        const cmdDef = visible.find((c) => c.name === cmdName);
        if (cmdDef && cmdDef.argType === 'player') {
          const rawArg = argMatch[2];
          return {
            kind: 'cmd-player',
            cmd: cmdName,
            query: rawArg.replace(/^@/, ''),
            replaceStart: pos - rawArg.length,
            replaceEnd: pos,
          };
        }
        if (cmdDef && cmdDef.argType === 'theme') {
          const rawArg = argMatch[2];
          return {
            kind: 'cmd-theme',
            cmd: cmdName,
            query: rawArg.toLowerCase(),
            replaceStart: pos - rawArg.length,
            replaceEnd: pos,
          };
        }
      }
    }

    const shortcode = /(?:^|\s):([a-z0-9+-]{1,16})$/.exec(before);
    if (shortcode) {
      return { kind: 'emoji', query: shortcode[1], replaceStart: pos - shortcode[1].length - 1, replaceEnd: pos };
    }

    // 3. Inline @mention completion
    const mentionMatch = /(^|\s)@([^\s@]{0,32})$/.exec(before);
    if (mentionMatch) {
      const q = mentionMatch[2];
      return {
        kind: 'mention',
        query: q,
        replaceStart: pos - q.length - 1,
        replaceEnd: pos,
      };
    }

    // 4. Inline #channel completion for official allowlisted Discord channels
    const channelMatch = /(^|\s)#([a-zA-Z0-9_-]{0,40})$/.exec(before);
    if (channelMatch) {
      const q = channelMatch[2].toLowerCase();
      return {
        kind: 'channel',
        query: q,
        replaceStart: pos - channelMatch[2].length - 1,
        replaceEnd: pos,
      };
    }

    return null;
  }

  function matchMentionCandidates(query, candidates, selfName) {
    const q = String(query || '').trim().toLowerCase();
    const selfLower = String(selfName || '').trim().toLowerCase();
    const dedup = new Map();

    for (const raw of Array.isArray(candidates) ? candidates : []) {
      const entry = typeof raw === 'string'
        ? { name: raw, state: 'recent', role: 'none', detail: 'Recent in chat', isOnline: false }
        : raw;
      if (!entry || typeof entry.name !== 'string') continue;
      const cleanName = entry.name.trim();
      if (!cleanName || cleanName.toLowerCase() === 'system') continue;
      const key = cleanName.toLowerCase();
      const existing = dedup.get(key);
      if (!existing || (entry.isOnline && !existing.isOnline)) {
        dedup.set(key, {
          name: cleanName,
          state: entry.state || (entry.isOnline ? 'look' : 'recent'),
          role: entry.role || 'none',
          detail: entry.detail || (entry.isOnline ? 'Online' : 'Recent in chat'),
          isOnline: Boolean(entry.isOnline),
        });
      }
    }

    const stateOrder = { play: 0, wait: 1, look: 2, recent: 3 };
    const scored = [];
    for (const item of dedup.values()) {
      const lower = item.name.toLowerCase();
      if (q && !lower.includes(q)) continue;
      let matchRank = 2;
      if (!q) matchRank = 1;
      else if (lower === q) matchRank = 0;
      else if (lower.startsWith(q)) matchRank = 0;
      else matchRank = 1;
      const selfPenalty = selfLower && lower === selfLower ? 1 : 0;
      const stRank = Object.prototype.hasOwnProperty.call(stateOrder, item.state) ? stateOrder[item.state] : 3;
      scored.push({ item, matchRank, selfPenalty, stRank });
    }

    scored.sort((a, b) => {
      if (a.matchRank !== b.matchRank) return a.matchRank - b.matchRank;
      if (a.selfPenalty !== b.selfPenalty) return a.selfPenalty - b.selfPenalty;
      if (a.stRank !== b.stRank) return a.stRank - b.stRank;
      return a.item.name.localeCompare(b.item.name, undefined, { sensitivity: 'base' });
    });

    return scored.slice(0, 8).map((s) => s.item);
  }

  function cleanSafeHttpUrl(raw) {
    let url = String(raw || '');
    let trailing = '';
    while (url.length > 0 && /[.,!?;:'"]$/.test(url)) {
      trailing = url.slice(-1) + trailing;
      url = url.slice(0, -1);
    }
    while (url.endsWith(')')) {
      const opens = (url.match(/\(/g) || []).length;
      const closes = (url.match(/\)/g) || []).length;
      if (closes > opens) {
        trailing = ')' + trailing;
        url = url.slice(0, -1);
      } else {
        break;
      }
    }
    try {
      const parsed = new URL(url);
      if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') return null;
      if (parsed.username || parsed.password) return null;
      return { href: parsed.href, display: url, trailing };
    } catch (_err) {
      return null;
    }
  }

  function parseLobbyRoomCode(raw) {
    const code = String(raw || '').trim().toLowerCase();
    if (!/^[a-z0-9_-]{1,32}$/.test(code)) return null;
    let slot = 0;
    const mPub = /^(?:room|bot)-([1-9][0-9]{0,5})$/.exec(code);
    const mPriv = /^p([1-9][0-9]{0,5})-[a-z0-9_-]+$/.exec(code);
    if (mPub) slot = parseInt(mPub[1], 10) || 0;
    else if (mPriv) slot = parseInt(mPriv[1], 10) || 0;
    return { code, slot, isPrivate: Boolean(mPriv) };
  }

  const DISCORD_SNOWFLAKE_RE = /^[1-9][0-9]{4,19}$/;
  const DISCORD_CHANNEL_SLUG_RE = /^[a-z0-9][a-z0-9_-]{0,99}$/i;
  const CLIENT_VERSION_RE = /^[0-9A-Za-z._-]{1,24}$/;

  function formatClientPlatform(platform, version) {
    const plat = typeof platform === 'string' ? platform.trim().toLowerCase() : '';
    const ver = typeof version === 'string' && CLIENT_VERSION_RE.test(version.trim()) ? version.trim() : '';
    const verSuffix = ver ? ` v${ver}` : '';
    if (plat === 'electron-windows') return `Desktop (Windows${verSuffix})`;
    if (plat === 'electron-macos') return `Desktop (macOS${verSuffix})`;
    if (plat === 'electron-linux') return `Desktop (Linux${verSuffix})`;
    if (plat === 'web-mobile') return 'Web (Mobile)';
    if (plat === 'web') return 'Web';
    return '';
  }

  function normalizeDiscordChannels(raw) {
    const empty = { guild: '', list: [], byName: new Map(), byId: new Map() };
    if (!raw || typeof raw !== 'object') return empty;
    const guild = typeof raw.guild === 'string' ? raw.guild.trim() : '';
    if (!DISCORD_SNOWFLAKE_RE.test(guild)) return empty;
    const arr = Array.isArray(raw.list) ? raw.list : [];
    const list = [];
    const byName = new Map();
    const byId = new Map();
    for (const item of arr) {
      if (!item || typeof item !== 'object') continue;
      const slug = typeof item.name === 'string' ? item.name.trim().toLowerCase() : '';
      const id = typeof item.id === 'string' ? item.id.trim() : '';
      if (!DISCORD_CHANNEL_SLUG_RE.test(slug) || !DISCORD_SNOWFLAKE_RE.test(id)) continue;
      if (byName.has(slug)) continue;
      const entry = { name: slug, id, href: `https://discord.com/channels/${guild}/${id}` };
      list.push(entry);
      byName.set(slug, entry);
      byId.set(id, entry);
      if (list.length >= 100) break;
    }
    return { guild, list, byName, byId };
  }

  function matchChannelCandidates(query, discordChannels) {
    const norm = normalizeDiscordChannels(discordChannels);
    if (!norm.list.length) return [];
    const q = String(query || '').trim().toLowerCase().replace(/^#+/, '');
    const starts = [];
    const includes = [];
    for (const ch of norm.list) {
      if (!q || ch.name.startsWith(q)) starts.push(ch);
      else if (ch.name.includes(q)) includes.push(ch);
    }
    starts.sort((a, b) => a.name.localeCompare(b.name));
    includes.sort((a, b) => a.name.localeCompare(b.name));
    return starts.concat(includes).slice(0, 8);
  }

  function tokenizeMessageText(text, knownNames, selfName, discordChannels) {
    const str = String(text || '');
    if (!str) return [];

    const dc = normalizeDiscordChannels(discordChannels);
    const selfLower = String(selfName || '').trim().toLowerCase();
    const knownList = Array.from(
      new Set(
        (Array.isArray(knownNames) ? knownNames : [])
          .concat(selfName ? [selfName] : [])
          .map((n) => String(n || '').trim())
          .filter(Boolean)
      )
    ).sort((a, b) => b.length - a.length);

    const tokenRe = /(https?:\/\/[^\s<>]+)|(\/match\?id=([A-Za-z0-9_-]{3,80}))|(\/(?:lobby\.html)?\?room=([A-Za-z0-9_-]{1,32}))|\b((?:room|bot)-[1-9][0-9]{0,4})\b|(^|[\s([{<])@([A-Za-z0-9_.-]{1,32})|(^|[\s([{<])#([a-zA-Z0-9][a-zA-Z0-9_-]{0,99})(?=$|[\s.,!?;:)\]}])/gi;
    const segments = [];
    let cursor = 0;

    function pushText(t) {
      if (!t) return;
      if (segments.length && segments[segments.length - 1].type === 'text') {
        segments[segments.length - 1].text += t;
      } else {
        segments.push({ type: 'text', text: t });
      }
    }

    let m;
    while ((m = tokenRe.exec(str)) !== null) {
      const matchStart = m.index;
      if (matchStart > cursor) {
        pushText(str.slice(cursor, matchStart));
      }

      if (m[1]) {
        // HTTP/HTTPS URL (may also be a /match?id=..., /?room=..., or allowlisted Discord channel link)
        const cleaned = cleanSafeHttpUrl(m[1]);
        if (cleaned) {
          let matchId = '';
          let lobbyInfo = null;
          let discordCh = null;
          try {
            const u = new URL(cleaned.href);
            const hostLower = u.hostname.toLowerCase();
            if (dc.guild && (hostLower === 'discord.com' || hostLower === 'discordapp.com')) {
              const cm = /^\/channels\/([1-9][0-9]{4,19})\/([1-9][0-9]{4,19})\/?$/.exec(u.pathname);
              if (cm && cm[1] === dc.guild && dc.byId.has(cm[2])) {
                discordCh = dc.byId.get(cm[2]);
              }
            }
            if (!discordCh && u.pathname === '/match') {
              const idParam = u.searchParams.get('id') || '';
              if (/^[A-Za-z0-9_-]{3,80}$/.test(idParam)) matchId = idParam;
            } else if (!discordCh && (u.pathname === '/' || u.pathname === '/lobby.html')) {
              const roomParam = u.searchParams.get('room') || '';
              lobbyInfo = parseLobbyRoomCode(roomParam);
            }
          } catch (_err) {}
          if (discordCh) {
            segments.push({
              type: 'discord-channel',
              name: discordCh.name,
              id: discordCh.id,
              href: discordCh.href,
              text: `#${discordCh.name}`,
            });
          } else if (matchId) {
            segments.push({ type: 'match', matchId, text: `/match?id=${matchId}`, href: cleaned.href });
          } else if (lobbyInfo) {
            segments.push({
              type: 'lobby',
              code: lobbyInfo.code,
              slot: lobbyInfo.slot,
              isPrivate: lobbyInfo.isPrivate,
              href: cleaned.href,
              text: cleaned.display,
            });
          } else {
            segments.push({ type: 'url', href: cleaned.href, text: cleaned.display });
          }
          if (cleaned.trailing) pushText(cleaned.trailing);
        } else {
          pushText(m[1]);
        }
        cursor = tokenRe.lastIndex;
      } else if (m[2] && m[3]) {
        segments.push({ type: 'match', matchId: m[3], text: m[2] });
        cursor = tokenRe.lastIndex;
      } else if (m[4] && m[5]) {
        const lobbyInfo = parseLobbyRoomCode(m[5]);
        if (lobbyInfo) {
          segments.push({
            type: 'lobby',
            code: lobbyInfo.code,
            slot: lobbyInfo.slot,
            isPrivate: lobbyInfo.isPrivate,
            href: m[4],
            text: m[4],
          });
        } else {
          pushText(m[4]);
        }
        cursor = tokenRe.lastIndex;
      } else if (m[6]) {
        segments.push({ type: 'room', code: m[6].toLowerCase(), text: m[6] });
        cursor = tokenRe.lastIndex;
      } else if (m[8]) {
        const lead = m[7] || '';
        if (lead) pushText(lead);
        const atPos = matchStart + lead.length;
        const afterAt = str.slice(atPos + 1);

        // Check longer multi-word known names first (e.g. @John Doe)
        let matchedName = m[8];
        for (const kn of knownList) {
          if (afterAt.length >= kn.length && afterAt.slice(0, kn.length).toLowerCase() === kn.toLowerCase()) {
            const boundary = afterAt.charAt(kn.length);
            if (!boundary || /[\s.,!?;:)\]}]/.test(boundary)) {
              matchedName = afterAt.slice(0, kn.length);
              break;
            }
          }
        }
        const isSelf = Boolean(selfLower && matchedName.toLowerCase() === selfLower);
        segments.push({
          type: 'mention',
          name: matchedName,
          isSelf,
          text: `@${matchedName}`,
        });
        cursor = atPos + 1 + matchedName.length;
        tokenRe.lastIndex = cursor;
      } else if (m[10]) {
        const lead = m[9] || '';
        if (lead) pushText(lead);
        const slug = m[10].toLowerCase();
        const ch = dc.byName.get(slug);
        if (ch) {
          segments.push({
            type: 'discord-channel',
            name: ch.name,
            id: ch.id,
            href: ch.href,
            text: `#${ch.name}`,
          });
        } else {
          pushText(`#${m[10]}`);
        }
        cursor = tokenRe.lastIndex;
      }
    }

    if (cursor < str.length) {
      pushText(str.slice(cursor));
    }
    return segments;
  }

  function textMentionsUser(text, myName) {
    const clean = String(myName || '').trim();
    if (!clean) return false;
    const segs = tokenizeMessageText(text, [clean], clean);
    return segs.some((s) => s.type === 'mention' && s.isSelf);
  }

  function loadIgnoredPlayers(storage) {
    const out = new Set();
    try {
      const store = storage || (typeof localStorage !== 'undefined' ? localStorage : null);
      if (!store) return out;
      const raw = store.getItem(IGNORED_STORAGE_KEY);
      if (!raw) return out;
      const parsed = JSON.parse(raw);
      if (Array.isArray(parsed)) {
        for (const item of parsed) {
          if (typeof item === 'string' && item.trim()) {
            out.add(item.trim().toLowerCase());
          }
        }
      }
    } catch (_err) {}
    return out;
  }

  function saveIgnoredPlayers(ignoredSet, storage) {
    try {
      const store = storage || (typeof localStorage !== 'undefined' ? localStorage : null);
      if (!store) return;
      const arr = Array.from(ignoredSet || []).filter((s) => typeof s === 'string' && s.trim()).slice(0, 200);
      store.setItem(IGNORED_STORAGE_KEY, JSON.stringify(arr));
    } catch (_err) {}
  }

  function isPlayerIgnored(name, ignoredSet) {
    const clean = String(name || '').trim().toLowerCase();
    if (!clean || !ignoredSet) return false;
    return ignoredSet.has(clean);
  }

  function muteActions() {
    return [
      { id: 'mute-5', label: 'Mute 5m', icon: '\ud83d\udd07' },
      { id: 'mute-15', label: 'Mute 15m', icon: '\ud83d\udd07' },
      { id: 'mute-60', label: 'Mute 1h', icon: '\ud83d\udd07' },
      { id: 'unmute', label: 'Unmute', icon: '\ud83d\udd0a' },
    ];
  }

  function buildPlayerContextActions(player, viewerCtx) {
    const p = player && typeof player === 'object' ? player : {};
    const v = viewerCtx && typeof viewerCtx === 'object' ? viewerCtx : {};
    const targetName = String(p.name || '').trim();
    if (!targetName || p.isBot) return [];

    const selfLower = String(v.selfName || '').trim().toLowerCase();
    const isGuest = Boolean(p.guest === true || p.isGuest === true);
    const isSelf = Boolean(
      (p.isSelf === true) ||
      (isGuest && v.selfGuestHandle && p.guestHandle && p.guestHandle === v.selfGuestHandle) ||
      (selfLower && targetName.toLowerCase() === selfLower)
    );
    const sections = [];

    function addHostActions() {
      if (isSelf || !p.isLobbySeat || !Number.isInteger(p.seatIndex) || !v.inLobby || !v.lobbyIsLeader) return;
      sections.push({
        id: 'lobby',
        label: 'Lobby Host',
        items: [
          { id: 'lobby-swap', label: 'Swap Seat', icon: '\u21c4' },
          { id: 'lobby-host', label: 'Make Host', icon: '\u2605' },
          { id: 'lobby-kick', label: 'Kick from Lobby', icon: '\u2715', danger: true },
        ],
      });
    }

    if (isGuest) {
      const primary = [];
      if (!isSelf && v.inLobby && v.lobbyRoomCode) {
        primary.push({
          id: 'invite',
          label: 'Invite to Lobby',
          icon: '\ud83d\udce8',
          accent: true,
        });
      }
      if (!isSelf && p.liveMatch) {
        primary.push({
          id: 'spectate',
          label: 'Spectate Match',
          icon: '\ud83d\udc41',
          accent: true,
        });
      }
      if (primary.length) {
        sections.push({ id: 'primary', items: primary });
      }
      sections.push({ id: 'utility', items: [{ id: 'copy', label: 'Copy Name', icon: '\ud83d\udccb' }] });
      addHostActions();
      if (!isSelf && v.authenticated && roleRank(v.selfRole) >= 2 && resolveModerationTargetToken(p)) {
        const items = muteActions();
        items.push({ id: 'kick', label: 'Kick from Lobby / Hub', icon: '\u23cf', danger: true });
        if (isAdminRole(v.selfRole)) {
          items.push({ id: 'ban', label: 'Ban Guest (1h)', icon: '\u26d4', danger: true });
          items.push({ id: 'ban-custom', label: 'Ban Guest (Custom...)', icon: '\u26d4', danger: true });
        }
        sections.push({ id: 'moderation', label: 'Moderation', items });
      }
      return sections;
    }

    // 1. Primary social / match actions
    const primary = [];
    primary.push({ id: 'history', label: 'View Match History', icon: '\ud83d\udcca' });
    if (!isSelf) {
      primary.push({ id: 'mention', label: '@Mention in Chat', icon: '@' });
      primary.push({ id: 'whisper', label: 'Whisper / DM', icon: '\u2709' });
    }
    if (!isSelf && v.inLobby && v.lobbyRoomCode) {
      primary.push({ id: 'invite', label: 'Invite to Lobby', icon: '\ud83d\udce8' });
    }
    if (!isSelf && p.joinCode && !(v.inLobby && v.lobbyRoomCode === p.joinCode)) {
      primary.push({
        id: 'join',
        label: p.slot ? `Join Lobby #${p.slot}` : 'Join Lobby',
        icon: '\u25b6',
        accent: true,
      });
    }
    if (!isSelf && p.liveMatch) {
      primary.push({
        id: 'spectate',
        label: 'Spectate Match',
        icon: '\ud83d\udc41',
        accent: true,
      });
    }
    sections.push({ id: 'primary', items: primary });

    // 2. Utility actions
    const utility = [{ id: 'copy', label: 'Copy Name', icon: '\ud83d\udccb' }];
    if (!isSelf) {
      utility.push({
        id: v.isIgnored ? 'unignore' : 'ignore',
        label: v.isIgnored ? 'Unignore Player' : 'Ignore Player',
        icon: v.isIgnored ? '\ud83d\udd0a' : '\ud83d\udeab',
      });
    }
    sections.push({ id: 'utility', items: utility });

    // 3. Lobby host controls (when right-clicking another player in your lobby)
    addHostActions();

    // 4. Staff moderation actions (respecting role hierarchy)
    const viewerRank = roleRank(v.selfRole);
    const targetRank = roleRank(p.role);
    const canModerateTarget =
      !isSelf &&
      viewerRank >= 2 &&
      (viewerRank > targetRank || (v.devMode && viewerRank >= 3));
    const canDeleteLine =
      Number.isInteger(p.lineId) &&
      p.lineId > 0 &&
      canDeleteChatMessage(
        { id: p.lineId, role: p.role, mod: p.mod, k: p.k, author: targetName, sys: false },
        { authenticated: v.authenticated !== false, role: v.selfRole, k: v.selfK, name: v.selfName }
      );

    if (canModerateTarget) {
      const modItems = [];
      if (canDeleteLine) {
        modItems.push({ id: 'delete-message', label: 'Delete Message', icon: '\u2715', danger: true });
      }
      modItems.push(
        ...muteActions(),
        { id: 'kick', label: 'Kick from Chat', icon: '\u23cf' },
        { id: 'rename', label: 'Reset Name', icon: '\u270e' },
        { id: 'inspect', label: 'Inspect', icon: '\ud83d\udd0d' }
      );
      if (isAdminRole(v.selfRole)) {
        modItems.push({ id: 'noimages', label: 'Revoke Image Posting', icon: '\ud83d\uddbc', danger: true });
        modItems.push({ id: 'images', label: 'Restore Image Posting', icon: '\ud83d\uddbc' });
        modItems.push({ id: 'ban', label: 'Ban Player', icon: '\u26d4', danger: true });
      }
      sections.push({ id: 'moderation', label: 'Moderation', items: modItems });
    } else if (canDeleteLine) {
      sections.push({
        id: 'moderation',
        label: 'Moderation',
        items: [{ id: 'delete-message', label: 'Delete Message', icon: '\u2715', danger: true }],
      });
    }

    return sections;
  }

  function resolveModerationTargetToken(player) {
    if (!player || typeof player !== 'object') return '';
    if (player.guest || player.isGuest) {
      return /^g[1-9][0-9]{0,15}$/.test(player.guestHandle || '') ? 'guest:' + player.guestHandle : '';
    }
    if (Number.isInteger(player.lineId) && player.lineId > 0) {
      return `#${player.lineId}`;
    }
    if (Number.isInteger(player.rowId) && player.rowId > 0) {
      return `row:${player.rowId}`;
    }
    if (typeof player.username === 'string' && player.username.trim()) {
      return formatPlayerTarget(player.username.trim());
    }
    return formatPlayerTarget(String(player.name || '').trim());
  }

  function buildMessageContextActions(line, viewerCtx) {
    const l = line && typeof line === 'object' ? line : {};
    const v = viewerCtx && typeof viewerCtx === 'object' ? viewerCtx : {};
    const channel = v.channel || 'global';
    const isSys = l.kind === 'sys' || l.sys === true;
    const isWhisper = Boolean(l.whisper);
    const authorName = String(l.author || '').trim();
    const selfLower = String(v.selfName || '').trim().toLowerCase();
    const targetName = isWhisper
      ? (selfLower && String(l.from || '').toLowerCase() === selfLower ? String(l.to || '') : String(l.from || '')).trim() || authorName
      : authorName;
    const isSelf = Boolean(!isSys && selfLower && targetName.toLowerCase() === selfLower);
    const selectedText = typeof v.selectedText === 'string' ? v.selectedText.trim() : '';
    const msgText = typeof l.text === 'string' ? l.text.trim() : '';
    const hasLineId = Number.isInteger(l.id) && l.id > 0;
    const sections = [];

    // 1. Message actions (all users)
    const msgItems = [];
    if (selectedText) {
      msgItems.push({ id: 'copy-selection', label: 'Copy Selected Text', icon: '\u2702' });
    }
    if (msgText) {
      msgItems.push({ id: 'copy-message', label: 'Copy Message', icon: '\ud83d\udccb' });
    }
    if (!isSys && channel === 'global' && !isWhisper && hasLineId) {
      msgItems.push({ id: 'reply', label: 'Quote / Reply', icon: '\u21a9' });
      msgItems.push({ id: 'react', label: 'Add Reaction', icon: '\u263a' });
    }
    if (msgItems.length > 0) {
      sections.push({ id: 'message', items: msgItems });
    }

    // 2. Sender shortcuts (non-system messages)
    if (!isSys && targetName) {
      const senderItems = [];
      if (!isSelf) {
        senderItems.push({ id: 'mention', label: `@Mention ${stripNameDecorations(targetName) || targetName}`, icon: '@' });
        senderItems.push({ id: 'whisper', label: 'Whisper / DM', icon: '\u2709' });
      }
      senderItems.push({ id: 'history', label: 'View Match History', icon: '\ud83d\udcca' });
      senderItems.push({ id: 'player-menu', label: 'More Player Options\u2026', icon: '\u22ef' });
      sections.push({ id: 'sender', label: 'Sender', items: senderItems });
    }

    // 3. Admin / Mod message & sender actions
    const viewerRank = roleRank(v.selfRole);
    const targetRank = roleRank(l.role);
    const isMod = viewerRank >= 2;
    const canDeleteMessage =
      channel === 'global' &&
      !isSys &&
      !isWhisper &&
      hasLineId &&
      (isMod && (isSelf || viewerRank > targetRank || (v.devMode && viewerRank >= 3)));
    const canPinMessage = isMod && channel === 'global' && !isWhisper && msgText.length > 0;
    const canModerateSender =
      !isSys &&
      !isSelf &&
      Boolean(targetName) &&
      isMod &&
      (viewerRank > targetRank || (v.devMode && viewerRank >= 3));

    const modItems = [];
    if (canDeleteMessage) {
      modItems.push({ id: 'delete-message', label: 'Delete Message', icon: '\ud83d\uddd1', danger: true });
    }
    if (canPinMessage) {
      modItems.push({ id: 'pin-message', label: 'Pin Message', icon: '\ud83d\udccc' });
    }
    if (canModerateSender) {
      modItems.push(
        { id: 'mute-5', label: 'Mute Sender (5m)', icon: '\ud83d\udd07' },
        { id: 'mute-15', label: 'Mute Sender (15m)', icon: '\ud83d\udd07' },
        { id: 'mute-60', label: 'Mute Sender (1h)', icon: '\ud83d\udd07' },
        { id: 'kick', label: 'Kick Sender', icon: '\u23cf' }
      );
      if (isAdminRole(v.selfRole)) {
        modItems.push({ id: 'ban', label: 'Ban Sender', icon: '\u26d4', danger: true });
      }
    }
    if (modItems.length > 0) {
      sections.push({ id: 'moderation', label: 'Moderation', items: modItems });
    }

    return sections;
  }

  // ==================== DOM UI CONTROLLER ====================

  function createEl(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function clearEl(node) {
    while (node && node.firstChild) node.removeChild(node.firstChild);
  }

  function stripNameDecorations(raw) {
    const str = String(raw || '').trim();
    if (!str) return '';
    if (root.AntsNameLetters && typeof root.AntsNameLetters.split === 'function') {
      const parts = root.AntsNameLetters.split(str);
      if (parts && parts.name) return parts.name;
    }
    return str.replace(/^\[[^\]\s]{2,5}\]\s+/, '').replace(/ \(Guest\)$/, '').trim();
  }

  function getInitialForName(raw) {
    if (root.AntsNameSheet && typeof root.AntsNameSheet.getAvatarInitial === 'function') {
      return root.AntsNameSheet.getAvatarInitial(raw);
    }
    if (root.AntsNameLetters && typeof root.AntsNameLetters.initial === 'function') {
      return root.AntsNameLetters.initial(raw);
    }
    const bare = stripNameDecorations(raw);
    return bare ? bare.charAt(0).toUpperCase() : '?';
  }

  function appendFormattedAuthor(container, rawName, explicitTag) {
    if (root.AntsNameSheet && typeof root.AntsNameSheet.appendFormattedName === 'function') {
      root.AntsNameSheet.appendFormattedName(document, container, rawName, explicitTag);
      return;
    }
    const cleanTag = typeof explicitTag === 'string' ? explicitTag.trim() : '';
    if (cleanTag) {
      container.appendChild(createEl('span', 'nm-tag', `[${cleanTag}]`));
      container.appendChild(document.createTextNode(' '));
    }
    if (root.AntsNameLetters && typeof root.AntsNameLetters.paint === 'function' && !cleanTag) {
      const tmp = document.createElement('span');
      root.AntsNameLetters.paint(document, tmp, String(rawName || ''));
      while (tmp.firstChild) container.appendChild(tmp.firstChild);
      return;
    }
    container.appendChild(document.createTextNode(String(rawName || '')));
  }

  const DEFAULT_UI_AUDIO_VOLUME = 70;
  const SOUND_COOLDOWN_MS = Object.freeze({
    join: 250,
    leave: 250,
    lobby_chat: 1200,
    all_ready: 1500,
    invite: 500,
    whisper: 0,
    mention: 0,
  });

  function normalizeUiAudioVolume(raw, fallback = DEFAULT_UI_AUDIO_VOLUME) {
    const n = Number(raw);
    if (!Number.isFinite(n)) return fallback;
    return Math.max(0, Math.min(100, Math.round(n)));
  }

  const lobbyAudio = root.AntsLobbyAudio || (typeof require === 'function' && require('./lobby_audio'));
  function resolveSoundProfile(kind, volumePercent, pack) {
    return lobbyAudio.profile(kind, volumePercent, pack);
  }

  const ATTENTION_LABELS = Object.freeze({
    all_ready: 'All Ready!',
    whisper: 'New Whisper',
    mention: '@Mention',
    invite: 'Lobby Invite',
    join: 'Player Joined',
    lobby_chat: 'New Lobby Chat',
  });

  function createAttentionNotifier(env) {
    const e = env && typeof env === 'object' ? env : {};
    const doc = e.doc !== undefined ? e.doc : (typeof document !== 'undefined' ? document : null);
    const win = e.win !== undefined ? e.win : (typeof window !== 'undefined' ? window : null);
    const isElectron = Boolean(e.isElectron);
    const requestDesktopAttention = typeof e.requestDesktopAttention === 'function' ? e.requestDesktopAttention : null;
    const setIntervalFn = typeof e.setInterval === 'function' ? e.setInterval : (typeof setInterval === 'function' ? setInterval : null);
    const clearIntervalFn = typeof e.clearInterval === 'function' ? e.clearInterval : (typeof clearInterval === 'function' ? clearInterval : null);
    const flashMs = Number.isFinite(e.flashMs) && e.flashMs >= 200 ? e.flashMs : 1200;

    let baseTitle = (doc && typeof doc.title === 'string' && doc.title.trim()) || 'Ants & Uncles';
    let originalFaviconHref = '';
    let faviconBadgeActive = false;
    let count = 0;
    let currentLabel = '';
    let showAlertTitle = false;
    let flashTimer = null;
    let wired = false;

    function isUnfocused() {
      if (typeof e.isUnfocused === 'function') return Boolean(e.isUnfocused());
      if (!doc) return false;
      if (doc.hidden === true || doc.visibilityState === 'hidden') return true;
      if (typeof doc.hasFocus === 'function') {
        try {
          return !doc.hasFocus();
        } catch (_err) {}
      }
      return false;
    }

    function applyFaviconBadge(active) {
      if (isElectron || !doc || typeof doc.querySelector !== 'function') return;
      if (active === faviconBadgeActive) return;
      try {
        const link = doc.querySelector('link[rel~="icon"]');
        if (!link) return;
        if (active) {
          if (!originalFaviconHref) originalFaviconHref = link.getAttribute('href') || '';
          const svg = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32"><rect width="32" height="32" rx="7" fill="#0d141d"/><circle cx="16" cy="17" r="9" fill="#f0bc56"/><circle cx="24" cy="8" r="6" fill="#ef4444" stroke="#0d141d" stroke-width="2"/></svg>';
          link.setAttribute('href', `data:image/svg+xml,${encodeURIComponent(svg)}`);
          faviconBadgeActive = true;
        } else if (originalFaviconHref) {
          link.setAttribute('href', originalFaviconHref);
          faviconBadgeActive = false;
        }
      } catch (_err) {}
    }

    function renderTitle() {
      if (isElectron || !doc) return;
      if (count <= 0) {
        doc.title = baseTitle;
        return;
      }
      const prefix = `(${count}) ${currentLabel || 'Alert'}`;
      doc.title = showAlertTitle ? `${prefix} \u2014 ${baseTitle}` : `(${count}) ${baseTitle}`;
    }

    function clear() {
      count = 0;
      currentLabel = '';
      showAlertTitle = false;
      if (flashTimer && clearIntervalFn) {
        clearIntervalFn(flashTimer);
        flashTimer = null;
      }
      if (!isElectron && doc && baseTitle) {
        doc.title = baseTitle;
      }
      applyFaviconBadge(false);
    }

    function notify(kind, customLabel) {
      if (!isUnfocused()) return false;
      const label = (typeof customLabel === 'string' && customLabel.trim()) || ATTENTION_LABELS[kind] || 'Attention';
      count += 1;
      currentLabel = label;

      if (isElectron && requestDesktopAttention) {
        try {
          requestDesktopAttention({ kind: String(kind || 'alert'), label, count });
        } catch (_err) {}
        return true;
      }

      if (!doc) return false;
      if (count === 1 && typeof doc.title === 'string' && doc.title.trim()) {
        baseTitle = doc.title.trim();
      }
      showAlertTitle = true;
      renderTitle();
      applyFaviconBadge(true);
      if (!flashTimer && setIntervalFn) {
        flashTimer = setIntervalFn(() => {
          if (!isUnfocused()) {
            clear();
            return;
          }
          showAlertTitle = !showAlertTitle;
          renderTitle();
        }, flashMs);
      }
      return true;
    }

    function wireFocusReset() {
      if (wired) return;
      wired = true;
      const onFocus = () => clear();
      const onVisibility = () => {
        if (doc && doc.hidden === false && !isUnfocused()) clear();
      };
      if (win && typeof win.addEventListener === 'function') {
        win.addEventListener('focus', onFocus);
      }
      if (doc && typeof doc.addEventListener === 'function') {
        doc.addEventListener('visibilitychange', onVisibility);
      }
    }
    wireFocusReset();

    return {
      notify,
      clear,
      isUnfocused,
      getState: () => ({ count, label: currentLabel, flashing: Boolean(flashTimer), baseTitle }),
    };
  }

  function shouldPlayLobbySound(kind, opts) {
    const o = opts && typeof opts === 'object' ? opts : {};
    const vol = normalizeUiAudioVolume(
      o.volumeOverride !== undefined ? o.volumeOverride : o.uiAudioVolume,
      DEFAULT_UI_AUDIO_VOLUME
    );
    if (vol <= 0) return false;
    if (o.preview) return true;
    if (o.uiAudioMuted) return false;
    if ((kind === 'mention' || kind === 'whisper' || kind === 'dm') && o.chatChimeMuted) return false;
    if (kind === 'join' && o.notifyJoinSound === false) return false;
    if (kind === 'leave' && o.notifyLeaveSound === false) return false;
    if (kind === 'lobby_chat') {
      if (o.notifyLobbyChatSound === false) return false;
      if (o.isSelf) return false;
      if (o.chatInputFocused && !o.pageHidden) return false;
    }
    const cooldown = Object.prototype.hasOwnProperty.call(SOUND_COOLDOWN_MS, kind)
      ? SOUND_COOLDOWN_MS[kind]
      : 0;
    if (cooldown > 0 && typeof o.nowMs === 'number' && typeof o.lastPlayedMs === 'number' && o.lastPlayedMs > 0) {
      if (o.nowMs - o.lastPlayedMs < cooldown) return false;
    }
    return true;
  }

  function createChatPlusController(ctx) {
    const ignored = loadIgnoredPlayers();
    const inputHistories = { global: [], room: [] };
    const feedScrollState = new WeakMap();
    const messageElementsById = new Map();
    let lastWhisperFrom = '';
    let activeReply = null; // { id, author, text, channel }
    let activeMenuEl = null;
    let activeMenuCleanup = null;
    let activeReactPickerEl = null;
    let activeReactTipEl = null;
    let activeReactTipAnchor = null;
    let unifiedReactOpen = false; // the one emoji picker (chat_talk.js) is open in reaction mode
    let activeLongPressRow = null;
    let armedDelete = null; // { msgId, btn, row, timer }
    let suppressClickUntil = 0;
    let longPressGlobalWired = false;
    let audioCtx = null;
    let audioUnlockWired = false;
    const lastSoundPlayedAt = Object.create(null);

    function unlockAudioOnGesture() {
      try {
        const AudioCtor = root.AudioContext || root.webkitAudioContext;
        if (!AudioCtor) return;
        if (!audioCtx) audioCtx = new AudioCtor();
        if (audioCtx.state === 'suspended' && typeof audioCtx.resume === 'function') {
          audioCtx.resume().catch(() => {});
        }
      } catch (_err) {}
      if (typeof document !== 'undefined' && typeof document.removeEventListener === 'function') {
        document.removeEventListener('pointerdown', unlockAudioOnGesture, true);
        document.removeEventListener('keydown', unlockAudioOnGesture, true);
      }
    }

    function wireAudioAutoplayUnlock() {
      if (audioUnlockWired || typeof document === 'undefined' || typeof document.addEventListener !== 'function') return;
      audioUnlockWired = true;
      document.addEventListener('pointerdown', unlockAudioOnGesture, { capture: true, passive: true });
      document.addEventListener('keydown', unlockAudioOnGesture, { capture: true, passive: true });
    }
    wireAudioAutoplayUnlock();

    function disarmDeleteConfirm() {
      if (!armedDelete) return;
      const cur = armedDelete;
      armedDelete = null;
      if (cur.timer) clearTimeout(cur.timer);
      if (cur.row && cur.row.classList) {
        cur.row.classList.remove('is-delete-confirming');
      }
      if (cur.btn) {
        cur.btn.disabled = false;
        cur.btn.dataset.deleteState = 'idle';
        cur.btn.textContent = '\u2715';
        cur.btn.title = 'Delete message';
        cur.btn.setAttribute('aria-label', 'Delete message');
        if (cur.btn.classList) cur.btn.classList.remove('is-confirming');
      }
    }

    function armDeleteConfirm(msgId, btn, row) {
      disarmDeleteConfirm();
      wireLongPressGlobalDismiss();
      btn.dataset.deleteState = 'confirm';
      btn.textContent = 'Delete?';
      btn.title = 'Click again to confirm deletion';
      btn.setAttribute('aria-label', 'Confirm delete message');
      if (btn.classList) btn.classList.add('is-confirming');
      if (row && row.classList) row.classList.add('is-delete-confirming');
      const timer = setTimeout(() => {
        if (armedDelete && armedDelete.btn === btn) {
          disarmDeleteConfirm();
        }
      }, 4000);
      armedDelete = { msgId, btn, row, timer };
    }

    function closeOpenActionsRow() {
      disarmDeleteConfirm();
      if (!activeLongPressRow) return;
      activeLongPressRow.classList.remove('is-actions-open');
      activeLongPressRow.classList.remove('is-long-pressing');
      activeLongPressRow = null;
    }

    function wireLongPressGlobalDismiss() {
      if (longPressGlobalWired || typeof document === 'undefined' || typeof document.addEventListener !== 'function') return;
      longPressGlobalWired = true;
      document.addEventListener('pointerdown', (ev) => {
        if (armedDelete && ev && ev.target && armedDelete.btn && ev.target !== armedDelete.btn && !(typeof armedDelete.btn.contains === 'function' && armedDelete.btn.contains(ev.target))) {
          disarmDeleteConfirm();
        }
        if (!activeLongPressRow) return;
        if (ev && ev.target && typeof activeLongPressRow.contains === 'function' && activeLongPressRow.contains(ev.target)) {
          return;
        }
        closeOpenActionsRow();
      }, true);
      document.addEventListener('keydown', (ev) => {
        if (ev && ev.key === 'Escape') {
          if (armedDelete) disarmDeleteConfirm();
          if (activeLongPressRow) closeOpenActionsRow();
        }
      });
    }

    function openActionsRow(row) {
      wireLongPressGlobalDismiss();
      if (activeLongPressRow && activeLongPressRow !== row) {
        activeLongPressRow.classList.remove('is-actions-open');
        activeLongPressRow.classList.remove('is-long-pressing');
      }
      activeLongPressRow = row;
      row.classList.remove('is-long-pressing');
      row.classList.add('is-actions-open');
      suppressClickUntil = Date.now() + 350;
      try {
        if (typeof navigator !== 'undefined' && typeof navigator.vibrate === 'function') {
          navigator.vibrate(12);
        }
      } catch (_err) {}
    }

    function attachLongPressActions(row) {
      const LONG_PRESS_MS = 400;
      const FEEDBACK_MS = 120;
      const MOVE_TOLERANCE_PX = 10;
      let pressTimer = null;
      let feedbackTimer = null;
      let startX = 0;
      let startY = 0;
      let tracking = false;

      const cancelPress = () => {
        if (pressTimer) {
          clearTimeout(pressTimer);
          pressTimer = null;
        }
        if (feedbackTimer) {
          clearTimeout(feedbackTimer);
          feedbackTimer = null;
        }
        tracking = false;
        row.classList.remove('is-long-pressing');
      };

      const isInteractiveTarget = (target) => {
        if (!target || typeof target.closest !== 'function') return false;
        return Boolean(target.closest('a, button, input, .chat-msg-actions'));
      };

      const startPress = (x, y, target) => {
        if (tracking || isInteractiveTarget(target)) return;
        tracking = true;
        startX = Number(x) || 0;
        startY = Number(y) || 0;
        feedbackTimer = setTimeout(() => {
          feedbackTimer = null;
          if (tracking) row.classList.add('is-long-pressing');
        }, FEEDBACK_MS);
        pressTimer = setTimeout(() => {
          pressTimer = null;
          tracking = false;
          openActionsRow(row);
        }, LONG_PRESS_MS);
      };

      const checkMove = (x, y) => {
        if (!tracking) return;
        const dx = (Number(x) || 0) - startX;
        const dy = (Number(y) || 0) - startY;
        if (Math.hypot(dx, dy) > MOVE_TOLERANCE_PX) cancelPress();
      };

      row.addEventListener('pointerdown', (ev) => {
        if (ev && ev.isPrimary === false) {
          cancelPress();
          return;
        }
        if (ev && typeof ev.button === 'number' && ev.button !== 0) return;
        startPress(ev ? ev.clientX : 0, ev ? ev.clientY : 0, ev ? ev.target : null);
      });
      row.addEventListener('pointermove', (ev) => {
        checkMove(ev ? ev.clientX : 0, ev ? ev.clientY : 0);
      });
      row.addEventListener('pointerup', cancelPress);
      row.addEventListener('pointercancel', cancelPress);

      row.addEventListener('touchstart', (ev) => {
        const touches = ev && ev.touches;
        if (touches && touches.length > 1) {
          cancelPress();
          return;
        }
        const t = touches && touches[0];
        startPress(t ? t.clientX : 0, t ? t.clientY : 0, ev ? ev.target : null);
      }, { passive: true });
      row.addEventListener('touchmove', (ev) => {
        const touches = ev && ev.touches;
        if (touches && touches.length > 1) {
          cancelPress();
          return;
        }
        const t = touches && touches[0];
        if (t) checkMove(t.clientX, t.clientY);
      }, { passive: true });
      row.addEventListener('touchend', cancelPress, { passive: true });
      row.addEventListener('touchcancel', cancelPress, { passive: true });

      row.addEventListener('click', (ev) => {
        if (Date.now() < suppressClickUntil) {
          if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
          if (ev && typeof ev.stopPropagation === 'function') ev.stopPropagation();
        }
      }, true);
    }

    function getSelfInfo() {
      return (ctx && typeof ctx.getSelfInfo === 'function' ? ctx.getSelfInfo() : null) || {
        name: 'Player',
        role: 'none',
        authenticated: false,
        devMode: false,
      };
    }

    function getLobbyInfo() {
      return (ctx && typeof ctx.getLobbyInfo === 'function' ? ctx.getLobbyInfo() : null) || {
        inLobby: false,
        roomCode: '',
        visibility: 'invite',
        isLeader: false,
      };
    }

    function playNotificationChime(kind, opts) {
      const o = opts && typeof opts === 'object' ? opts : {};
      const uiAudio =
        ctx && typeof ctx.getUiAudioSettings === 'function'
          ? (ctx.getUiAudioSettings() || {})
          : {};
      const chatChimeMuted = Boolean(ctx && typeof ctx.isSoundMuted === 'function' && ctx.isSoundMuted());
      const chatInputFocused = Boolean(
        o.chatInputFocused !== undefined
          ? o.chatInputFocused
          : (ctx && typeof ctx.isLobbyChatInputFocused === 'function' && ctx.isLobbyChatInputFocused())
      );
      const pageHidden = Boolean(
        o.pageHidden !== undefined
          ? o.pageHidden
          : (typeof document !== 'undefined' && document.visibilityState === 'hidden')
      );
      const nowMs = Date.now();
      const volumePercent =
        o.volumeOverride !== undefined
          ? normalizeUiAudioVolume(o.volumeOverride, DEFAULT_UI_AUDIO_VOLUME)
          : normalizeUiAudioVolume(uiAudio.uiAudioVolume, DEFAULT_UI_AUDIO_VOLUME);

      const allowed = shouldPlayLobbySound(kind, {
        uiAudioVolume: volumePercent,
        uiAudioMuted: Boolean(uiAudio.uiAudioMuted),
        chatChimeMuted,
        notifyJoinSound: uiAudio.notifyJoinSound !== false,
        notifyLeaveSound: uiAudio.notifyLeaveSound !== false,
        notifyLobbyChatSound: uiAudio.notifyLobbyChatSound !== false,
        isSelf: Boolean(o.isSelf),
        chatInputFocused,
        pageHidden,
        nowMs,
        lastPlayedMs: lastSoundPlayedAt[kind] || 0,
        preview: Boolean(o.preview),
      });
      if (!allowed) return false;

      const profile = resolveSoundProfile(kind, volumePercent, o.packOverride ?? uiAudio.lobbySoundPack);
      if (!profile) return false;

      try {
        const AudioCtor = root.AudioContext || root.webkitAudioContext;
        if (!AudioCtor) return false;
        if (!audioCtx) audioCtx = new AudioCtor();
        if (audioCtx.state === 'suspended' && typeof audioCtx.resume === 'function') {
          audioCtx.resume().catch(() => {});
        }
        lobbyAudio.play(audioCtx, profile);
        if (!o.preview) {
          lastSoundPlayedAt[kind] = nowMs;
        }
        return true;
      } catch (_err) {
        return false;
      }
    }

    function gatherPlayerCandidates() {
      const candidates = [];
      const online = ctx && typeof ctx.getOnlinePlayers === 'function' ? ctx.getOnlinePlayers() : [];
      for (const p of Array.isArray(online) ? online : []) {
        if (!p || !p.name) continue;
        candidates.push({
          name: p.name,
          state: p.state || p.status || 'look',
          role: p.role || 'none',
          detail: p.detail || 'Online',
          joinCode: p.pub === false ? '' : (p.code || ''),
          slot: p.slot || 0,
          isOnline: true,
        });
      }
      const lobbyPlayers = ctx && typeof ctx.getLobbyPlayers === 'function' ? ctx.getLobbyPlayers() : [];
      for (const p of Array.isArray(lobbyPlayers) ? lobbyPlayers : []) {
        if (!p || !p.name) continue;
        candidates.push({
          name: p.name,
          state: 'wait',
          role: p.role || 'none',
          detail: 'In your lobby',
          isOnline: true,
        });
      }
      const recent = ctx && typeof ctx.getRecentChatAuthors === 'function' ? ctx.getRecentChatAuthors() : [];
      for (const name of Array.isArray(recent) ? recent : []) {
        if (!name) continue;
        candidates.push({
          name,
          state: 'recent',
          role: 'none',
          detail: 'Recent in chat',
          isOnline: false,
        });
      }
      return candidates;
    }

    function findLiveMatchForPlayer(playerName) {
      const lower = String(playerName || '').trim().toLowerCase();
      if (!lower || !ctx || typeof ctx.getLiveMatches !== 'function') return null;
      const matches = ctx.getLiveMatches();
      for (const match of Array.isArray(matches) ? matches : []) {
        if (!match || !Array.isArray(match.players)) continue;
        for (const raw of match.players) {
          const s = String(raw || '');
          const m = /^(?:Green|Red|Blue|Black)\s*\((.*)\)$/i.exec(s);
          const extracted = (m ? m[1] : s).trim().toLowerCase();
          if (extracted === lower) return match;
        }
      }
      return null;
    }

    function normalizeMenuPingMs(val) {
      if (typeof val !== 'number' || !Number.isFinite(val) || val < 0 || val > 9999) return null;
      return Math.round(val);
    }

    function formatMenuPing(pingMs) {
      const rounded = normalizeMenuPingMs(pingMs);
      if (rounded === null) return { text: 'Ping: unavailable', tier: 'ping-unknown' };
      const msLabel = rounded === 0 ? '<1 ms' : `${rounded} ms`;
      if (rounded <= 50) return { text: `Ping: ${msLabel} \u00b7 Good`, tier: 'ping-good' };
      if (rounded <= 100) return { text: `Ping: ${msLabel} \u00b7 OK`, tier: 'ping-ok' };
      if (rounded <= 180) return { text: `Ping: ${msLabel} \u00b7 Fair`, tier: 'ping-fair' };
      return { text: `Ping: ${msLabel} \u00b7 Poor`, tier: 'ping-poor' };
    }

    function enrichPlayer(playerInfo) {
      const base = typeof playerInfo === 'string' ? { name: playerInfo } : { ...(playerInfo || {}) };
      const name = String(base.name || '').trim();
      const bareName = stripNameDecorations(name);
      const lower = (bareName || name).toLowerCase();
      const online = ctx && typeof ctx.getOnlinePlayers === 'function' ? ctx.getOnlinePlayers() : [];
      // Lobby snapshots have names only. Never pick the first of two matching guests.
      if (base.isLobbySeat && !base.guestHandle && (/^Guest \d{6}$/i.test(name) || / \(Guest\)$/i.test(name))) {
        base.isGuest = true;
        const matches = (Array.isArray(online) ? online : []).filter(
          (p) => p && p.guest && stripNameDecorations(p.name).toLowerCase() === lower
        );
        if (matches.length === 1 && matches[0].rowId > 0) base.guestHandle = 'g' + matches[0].rowId;
      }
      const foundOnline = (Array.isArray(online) ? online : []).find(
        (p) => p && typeof p.name === 'string' && stripNameDecorations(p.name).toLowerCase() === lower
      );

      if (foundOnline) {
        if (!base.tag && typeof foundOnline.tag === 'string' && foundOnline.tag) base.tag = foundOnline.tag;
        if (!base.role || base.role === 'none') base.role = foundOnline.role || 'none';
        if (!base.state) base.state = foundOnline.state || foundOnline.status || 'look';
        if (!base.detail) base.detail = foundOnline.detail || '';
        if (!base.joinCode && foundOnline.pub !== false && foundOnline.code) {
          base.joinCode = foundOnline.code;
        }
        if (!base.slot && foundOnline.slot) base.slot = foundOnline.slot;
        if (!Number.isInteger(base.rowId) && Number.isInteger(foundOnline.rowId) && foundOnline.rowId > 0) {
          base.rowId = foundOnline.rowId;
        }
        if (!base.clientPlatform && typeof foundOnline.client === 'string' && foundOnline.client) {
          base.clientPlatform = foundOnline.client;
        }
        if (!base.clientVersion && typeof foundOnline.client_ver === 'string' && foundOnline.client_ver) {
          base.clientVersion = foundOnline.client_ver;
        }
        if (normalizeMenuPingMs(base.pingMs) === null && normalizeMenuPingMs(foundOnline.ping) !== null) {
          base.pingMs = normalizeMenuPingMs(foundOnline.ping);
        }
        base.isOnline = true;
      } else if (base.isGuest && !base.isLobbySeat && ctx && typeof ctx.getOnlineGuests === 'function') {
        const guests = ctx.getOnlineGuests();
        const foundGuest = (Array.isArray(guests) ? guests : []).find(
          (g) => g && ((base.guestHandle && g.h === base.guestHandle) || (typeof g.name === 'string' && g.name.toLowerCase() === lower))
        );
        if (foundGuest) {
          if (!base.guestHandle && foundGuest.h) base.guestHandle = foundGuest.h;
          if (!base.clientPlatform && typeof foundGuest.client === 'string' && foundGuest.client) {
            base.clientPlatform = foundGuest.client;
          }
          if (!base.clientVersion && typeof foundGuest.client_ver === 'string' && foundGuest.client_ver) {
            base.clientVersion = foundGuest.client_ver;
          }
          if (normalizeMenuPingMs(base.pingMs) === null && normalizeMenuPingMs(foundGuest.ping) !== null) {
            base.pingMs = normalizeMenuPingMs(foundGuest.ping);
          }
          base.isOnline = true;
        }
      }

      if (!base.liveMatch) {
        const live = findLiveMatchForPlayer(name);
        if (live) base.liveMatch = live;
      }
      return base;
    }

    function hideReactTooltip() {
      if (activeReactTipEl && activeReactTipEl.parentNode) {
        activeReactTipEl.parentNode.removeChild(activeReactTipEl);
      }
      activeReactTipEl = null;
      activeReactTipAnchor = null;
    }

    function showReactTooltip(anchorEl, iconName, text) {
      if (!anchorEl || !text || typeof document === 'undefined' || !document.body) return;
      if (activeReactTipAnchor === anchorEl && activeReactTipEl) return;
      hideReactTooltip();

      const tip = createEl('div', 'chat-react-tip');
      tip.setAttribute('role', 'tooltip');
      if (iconName && pack.has(iconName)) {
        const img = createEl('img', `ants-emoji emoji-${iconName} chat-react-tip-icon`);
        img.src = `../../assets/ui_3d/emojis/${iconName}.png`;
        img.alt = '';
        tip.appendChild(img);
      }
      tip.appendChild(createEl('span', 'chat-react-tip-text', text));
      document.body.appendChild(tip);
      activeReactTipEl = tip;
      activeReactTipAnchor = anchorEl;

      const aRect = typeof anchorEl.getBoundingClientRect === 'function'
        ? anchorEl.getBoundingClientRect()
        : { left: 16, right: 44, top: 100, bottom: 128, width: 28, height: 28 };
      const tRect = typeof tip.getBoundingClientRect === 'function'
        ? tip.getBoundingClientRect()
        : { width: 150, height: 28 };
      const vw = (typeof window !== 'undefined' && window.innerWidth) || 1280;
      const tw = tRect.width || 150;
      const th = tRect.height || 28;
      const aw = aRect.width || (aRect.right - aRect.left) || 28;
      const centerX = (aRect.left || 0) + aw / 2;
      const left = Math.max(8, Math.min(vw - tw - 8, Math.round(centerX - tw / 2)));
      let top = Math.round((aRect.top || 0) - th - 8);
      if (top < 8) {
        top = Math.round((aRect.bottom || ((aRect.top || 0) + 28)) + 8);
      }
      tip.style.left = `${left}px`;
      tip.style.top = `${top}px`;
    }

    function bindReactTooltip(targetEl, iconName, labelText) {
      if (!targetEl || typeof targetEl.addEventListener !== 'function') return;
      const openTip = () => showReactTooltip(targetEl, iconName, labelText);
      const closeTip = () => {
        if (activeReactTipAnchor === targetEl) hideReactTooltip();
      };
      targetEl.addEventListener('mouseenter', openTip);
      targetEl.addEventListener('mouseover', openTip);
      targetEl.addEventListener('focus', openTip);
      targetEl.addEventListener('mouseleave', closeTip);
      targetEl.addEventListener('mouseout', closeTip);
      targetEl.addEventListener('blur', closeTip);
    }

    function closeReactPicker() {
      hideReactTooltip();
      if (activeReactPickerEl && activeReactPickerEl.parentNode) {
        activeReactPickerEl.parentNode.removeChild(activeReactPickerEl);
      }
      activeReactPickerEl = null;
      if (unifiedReactOpen) {
        unifiedReactOpen = false;
        const talk = root.AntsChatTalk;
        if (talk && typeof talk.closeReaction === 'function') talk.closeReaction();
      }
    }

    function closePlayerMenu() {
      if (typeof activeMenuCleanup === 'function') {
        activeMenuCleanup();
        activeMenuCleanup = null;
      }
      if (activeMenuEl && activeMenuEl.parentNode) {
        activeMenuEl.parentNode.removeChild(activeMenuEl);
      }
      activeMenuEl = null;
    }

    function getActiveComposerInput() {
      const roomInput = document.getElementById('roomChatInput');
      const globalInput = document.getElementById('globalChatInput');
      if (ctx && typeof ctx.getActiveChatTab === 'function' && ctx.getActiveChatTab() === 'room' && roomInput && !roomInput.closest('.hidden')) {
        return roomInput;
      }
      return globalInput || roomInput;
    }

    function focusComposerWithText(prefix, replaceExisting) {
      if (ctx && typeof ctx.ensureChatExpanded === 'function') {
        ctx.ensureChatExpanded('global');
      }
      const input = document.getElementById('globalChatInput') || getActiveComposerInput();
      if (!input) return;
      if (replaceExisting) {
        input.value = prefix;
      } else {
        const cur = input.value;
        const spacer = cur && !/\s$/.test(cur) ? ' ' : '';
        input.value = `${cur}${spacer}${prefix}`;
      }
      const focusTarget = input._antsRichInput || input;
      if (typeof focusTarget.focus === 'function') focusTarget.focus();
      try {
        input.setSelectionRange(input.value.length, input.value.length);
      } catch (_err) {}
      input.dispatchEvent(new Event('input', { bubbles: true }));
    }

    function sendHubSlash(cmdText) {
      if (ctx && typeof ctx.sendWsFrame === 'function') {
        const ok = ctx.sendWsFrame({ t: 'say', text: cmdText });
        if (!ok && ctx.showToast) {
          ctx.showToast('Sign in to global chat to run hub commands.', true);
        }
        return ok;
      }
      return false;
    }

    function invitePlayerToLobby(targetOrPlayer) {
      const lobby = getLobbyInfo();
      const targetObj = targetOrPlayer && typeof targetOrPlayer === 'object' ? targetOrPlayer : null;
      const target = String(targetObj ? targetObj.name : targetOrPlayer || '').trim();
      const guestHandle = targetObj && typeof targetObj.guestHandle === 'string' ? targetObj.guestHandle.trim() : '';
      if (!target && !guestHandle) return;
      if (!lobby.inLobby || !lobby.roomCode) {
        if (ctx && ctx.showToast) ctx.showToast('Open or join a lobby first to invite players.', true);
        return;
      }
      const self = getSelfInfo();
      if (self.authenticated && ctx && typeof ctx.sendWsFrame === 'function') {
        const frame = {
          t: 'whisper',
          to: target || guestHandle,
          text: `Invited you to join their lobby (${lobby.visibility === 'public' ? 'Public' : 'Private'}).`,
          inviteCode: lobby.roomCode,
        };
        if (guestHandle) frame.toGuest = guestHandle;
        const ok = ctx.sendWsFrame(frame);
        if (ok) {
          if (ctx.showToast) ctx.showToast(`Sent private lobby invite to ${target || guestHandle}.`);
          return;
        }
      }
      // Safe fallback: copy invite link to clipboard without leaking to public chat
      const serverUrl = ctx && typeof ctx.getServerUrl === 'function' ? ctx.getServerUrl() : '';
      const inviteUrl = serverUrl ? `${serverUrl}/?room=${encodeURIComponent(lobby.roomCode)}` : lobby.roomCode;
      if (navigator.clipboard && navigator.clipboard.writeText) {
        navigator.clipboard.writeText(inviteUrl).then(
          () => ctx && ctx.showToast && ctx.showToast(`Copied invite link for ${target}.`),
          () => ctx && ctx.showToast && ctx.showToast(`Room code for ${target}: ${lobby.roomCode}`)
        );
      } else if (ctx && ctx.showToast) {
        ctx.showToast(`Room code for ${target}: ${lobby.roomCode}`);
      }
    }

    function toggleIgnorePlayer(name, forceState) {
      const clean = String(name || '').trim();
      if (!clean) return false;
      const lower = clean.toLowerCase();
      const self = getSelfInfo();
      if (self.name && lower === self.name.toLowerCase()) {
        if (ctx && ctx.showToast) ctx.showToast('You cannot ignore yourself.', true);
        return false;
      }
      const next = typeof forceState === 'boolean' ? forceState : !ignored.has(lower);
      if (next) ignored.add(lower);
      else ignored.delete(lower);
      saveIgnoredPlayers(ignored);
      if (ctx && typeof ctx.onIgnoreListChanged === 'function') ctx.onIgnoreListChanged();
      if (ctx && ctx.showToast) {
        ctx.showToast(next ? `Ignoring ${clean} in chat.` : `Unignored ${clean}.`);
      }
      return next;
    }

    function customGuestBan(name, token) {
      const dialog = createEl('dialog', 'moderation-dialog');
      dialog.setAttribute('aria-label', 'Ban Guest');
      const form = createEl('form');
      const title = createEl('h2', '', 'Ban Guest');
      const note = createEl('p', '', 'This blocks ' + name + ' and may affect other guests.');
      const amount = createEl('input');
      amount.type = 'number';
      amount.required = true;
      amount.min = '1';
      amount.value = '30';
      amount.setAttribute('aria-label', 'Duration');
      const units = createEl('select');
      units.setAttribute('aria-label', 'Time unit');
      for (const label of ['Minutes', 'Hours', 'Permanent']) {
        units.appendChild(createEl('option', '', label));
      }
      const sync = () => {
        amount.disabled = units.value === 'Permanent';
        amount.max = units.value === 'Hours' ? '8760' : '525600';
      };
      sync();
      units.addEventListener('change', sync);
      const duration = createEl('div', 'moderation-controls');
      duration.append(amount, units);
      const cancel = createEl('button', 'btn-sm btn-ghost', 'Cancel');
      cancel.type = 'button';
      cancel.addEventListener('click', () => dialog.close());
      const confirm = createEl('button', 'btn-sm btn-danger', 'Ban Guest');
      const actions = createEl('div', 'moderation-controls');
      actions.append(cancel, confirm);
      form.append(title, note, duration, actions);
      form.addEventListener('submit', (event) => {
        event.preventDefault();
        if (!form.reportValidity()) return;
        const durationToken = units.value === 'Permanent' ? 'permanent' : Number(amount.value) * (units.value === 'Hours' ? 60 : 1);
        sendHubSlash('/ban ' + token + ' ' + durationToken);
        dialog.close();
      });
      dialog.appendChild(form);
      dialog.addEventListener('close', () => dialog.remove(), { once: true });
      document.body.appendChild(dialog);
      dialog.showModal();
      amount.select();
    }

    function executePlayerAction(actionId, player) {
      const name = String(player && player.name ? player.name : '').trim();
      if (!name) return;
      const targetToken = player.guest || player.isGuest ? resolveModerationTargetToken(player) : formatPlayerTarget(name);

      if (actionId === 'history') {
        if (ctx && typeof ctx.openPlayerHistory === 'function') ctx.openPlayerHistory(name);
      } else if (actionId === 'mention') {
        focusComposerWithText(`@${name} `, false);
      } else if (actionId === 'whisper') {
        focusComposerWithText(`/w ${targetToken} `, true);
      } else if (actionId === 'invite') {
        invitePlayerToLobby(player && player.guestHandle ? player : name);
      } else if (actionId === 'join') {
        if (player.joinCode && ctx && typeof ctx.joinRoom === 'function') {
          ctx.joinRoom(player.joinCode, player.slot || null);
        }
      } else if (actionId === 'spectate') {
        if (player.liveMatch && ctx && typeof ctx.spectateLiveMatch === 'function') {
          ctx.spectateLiveMatch(player.liveMatch);
        }
      } else if (actionId === 'copy') {
        if (navigator.clipboard && navigator.clipboard.writeText) {
          navigator.clipboard.writeText(name).then(
            () => ctx && ctx.showToast && ctx.showToast(`Copied "${name}"`),
            () => ctx && ctx.showToast && ctx.showToast(`Player: ${name}`)
          );
        } else if (ctx && ctx.showToast) {
          ctx.showToast(`Player: ${name}`);
        }
      } else if (actionId === 'ignore') {
        toggleIgnorePlayer(name, true);
      } else if (actionId === 'unignore') {
        toggleIgnorePlayer(name, false);
      } else if (actionId === 'lobby-swap' || actionId === 'lobby-host' || actionId === 'lobby-kick') {
        if (typeof player.onSeatAction === 'function') player.onSeatAction(actionId);
      } else if (actionId === 'delete-message') {
        if (Number.isInteger(player.lineId) && player.lineId > 0) {
          if (ctx && typeof ctx.requestDeleteMessage === 'function') {
            ctx.requestDeleteMessage({ id: player.lineId, author: name });
          } else {
            sendHubSlash(`/del ${player.lineId}`);
          }
        }
      } else if (actionId === 'mute-5') {
        sendHubSlash(`/mute ${targetToken} 5`);
      } else if (actionId === 'mute-15') {
        sendHubSlash(`/mute ${targetToken} 15`);
      } else if (actionId === 'mute-60') {
        sendHubSlash(`/mute ${targetToken} 60`);
      } else if (actionId === 'unmute') {
        sendHubSlash(`/unmute ${targetToken}`);
      } else if (actionId === 'kick') {
        sendHubSlash(`/kick ${targetToken}`);
      } else if (actionId === 'rename') {
        sendHubSlash(`/rename ${targetToken}`);
      } else if (actionId === 'inspect') {
        sendHubSlash(`/inspect ${targetToken}`);
      } else if (actionId === 'noimages') {
        const modTarget = resolveModerationTargetToken(player) || targetToken;
        sendHubSlash(`/noimages ${modTarget}`);
      } else if (actionId === 'images') {
        const modTarget = resolveModerationTargetToken(player) || targetToken;
        sendHubSlash(`/images ${modTarget}`);
      } else if (actionId === 'ban-custom' && targetToken.startsWith('guest:')) {
        customGuestBan(name, targetToken);
      } else if (actionId === 'ban') {
        sendHubSlash(`/ban ${targetToken}`);
      }
    }

    function copyTextToClipboard(text, successMsg, fallbackMsg) {
      const clean = String(text || '');
      if (!clean) return;
      if (typeof navigator !== 'undefined' && navigator.clipboard && typeof navigator.clipboard.writeText === 'function') {
        navigator.clipboard.writeText(clean).then(
          () => ctx && ctx.showToast && ctx.showToast(successMsg || 'Copied to clipboard.'),
          () => ctx && ctx.showToast && ctx.showToast(fallbackMsg || clean)
        );
      } else if (ctx && ctx.showToast) {
        ctx.showToast(fallbackMsg || clean);
      }
    }

    function openMessageMenu(line, opts, eventOrAnchor) {
      if (!line || typeof line !== 'object') return;
      closePlayerMenu();
      closeReactPicker();

      const channel = (opts && opts.channel) || 'global';
      const self = getSelfInfo();
      const isSys = line.kind === 'sys' || line.sys === true;
      const isWhisper = Boolean(line.whisper);
      const authorName = String(line.author || 'System').trim();
      const targetName = isWhisper
        ? (self.name && String(line.from || '').toLowerCase() === self.name.toLowerCase() ? line.to : line.from) || authorName
        : authorName;

      let selectedText = '';
      try {
        if (typeof window !== 'undefined' && typeof window.getSelection === 'function') {
          selectedText = String(window.getSelection() || '').trim();
        }
      } catch (_err) {}

      const sections = buildMessageContextActions(line, {
        channel,
        selfName: self.name,
        selfRole: self.role,
        devMode: self.devMode,
        selectedText,
      });
      if (!sections.length) return;

      const enriched = !isSys && targetName
        ? enrichPlayer({
            name: targetName,
            tag: line.tag || '',
            role: line.role,
            ...(isWhisper ? {} : { lineId: line.id, username: line.u || '' }),
            ...(line.platform ? { platform: line.platform } : {}),
          })
        : null;

      const menu = createEl('div', 'player-ctx-menu chat-msg-ctx-menu');
      menu.setAttribute('role', 'menu');
      menu.setAttribute('aria-label', isSys ? 'Message actions' : `Message actions for ${targetName}`);

      // Header
      const header = createEl('div', 'player-ctx-head');
      header.appendChild(createEl('div', 'player-ctx-av', isSys ? '\u2699' : getInitialForName(targetName)));
      const meta = createEl('div', 'player-ctx-meta');
      const nameRow = createEl('div', 'player-ctx-name');
      if (isSys) {
        nameRow.textContent = authorName || 'System';
      } else {
        appendFormattedAuthor(nameRow, targetName, line.tag || (enriched && enriched.tag) || '');
        if (isModRole(line.role) && !isAdminRole(line.role)) {
          nameRow.appendChild(createEl('span', 'role-badge mod', 'MOD'));
        }
      }
      meta.appendChild(nameRow);
      const platformInfo = (line.platform || (enriched && enriched.platform) || '').trim();
      const subParts = [];
      if (line.ts) subParts.push(line.ts);
      if (Number.isInteger(line.id) && line.id > 0 && isModRole(self.role)) subParts.push(`#${line.id}`);
      if (platformInfo && isModRole(self.role)) subParts.push(platformInfo);
      if (!subParts.length) subParts.push(channel === 'room' ? 'Room message' : 'Lobby message');
      meta.appendChild(createEl('div', 'player-ctx-sub', subParts.join(' \u00b7 ')));
      header.appendChild(meta);
      menu.appendChild(header);

      const executeMsgAction = (actionId) => {
        if (actionId === 'copy-selection') {
          copyTextToClipboard(selectedText, 'Copied selected text.');
        } else if (actionId === 'copy-message') {
          copyTextToClipboard(line.text || '', 'Copied message text.');
        } else if (actionId === 'reply') {
          setActiveReply(line, channel);
        } else if (actionId === 'react') {
          if (Number.isInteger(line.id) && line.id > 0) {
            const rowEl = messageElementsById.get(line.id) || (eventOrAnchor && eventOrAnchor.currentTarget) || null;
            if (rowEl) openReactPicker(line.id, rowEl);
          }
        } else if (actionId === 'delete-message') {
          if (Number.isInteger(line.id) && line.id > 0) {
            sendHubSlash(`/del ${line.id}`);
          }
        } else if (actionId === 'pin-message') {
          const pinText = String(line.text || '').replace(/[\r\n]+/g, ' ').trim().slice(0, 220);
          if (pinText) sendHubSlash(`/pin ${pinText}`);
        } else if (actionId === 'player-menu') {
          if (enriched) openPlayerMenu(enriched, eventOrAnchor);
        } else if (actionId === 'mute-5' || actionId === 'mute-15' || actionId === 'mute-60' || actionId === 'kick' || actionId === 'ban') {
          const modTarget = resolveModerationTargetToken(enriched || { name: targetName, lineId: line.id, username: line.u || '' });
          if (!modTarget) return;
          if (actionId === 'mute-5') sendHubSlash(`/mute ${modTarget} 5`);
          else if (actionId === 'mute-15') sendHubSlash(`/mute ${modTarget} 15`);
          else if (actionId === 'mute-60') sendHubSlash(`/mute ${modTarget} 60`);
          else if (actionId === 'kick') sendHubSlash(`/kick ${modTarget}`);
          else if (actionId === 'ban') sendHubSlash(`/ban ${modTarget}`);
        } else if (enriched) {
          executePlayerAction(actionId, enriched);
        }
      };

      const actionButtons = [];
      sections.forEach((sec, secIdx) => {
        if (secIdx > 0) menu.appendChild(createEl('div', 'player-ctx-sep'));
        if (sec.label) menu.appendChild(createEl('div', 'player-ctx-sec-label', sec.label));
        for (const item of sec.items) {
          const btn = createEl(
            'button',
            `player-ctx-item${item.danger ? ' is-danger' : ''}${item.accent ? ' is-accent' : ''}`
          );
          btn.type = 'button';
          btn.setAttribute('role', 'menuitem');
          btn.dataset.actionId = item.id;
          const iconSpan = createEl('span', 'player-ctx-icon', item.icon || '');
          iconSpan.setAttribute('aria-hidden', 'true');
          btn.appendChild(iconSpan);
          btn.appendChild(createEl('span', 'player-ctx-label', item.label));
          btn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            closePlayerMenu();
            executeMsgAction(item.id);
          });
          actionButtons.push(btn);
          menu.appendChild(btn);
        }
      });

      document.body.appendChild(menu);
      activeMenuEl = menu;

      let x = 16;
      let y = 16;
      if (eventOrAnchor && typeof eventOrAnchor.clientX === 'number' && typeof eventOrAnchor.clientY === 'number' && (eventOrAnchor.clientX > 0 || eventOrAnchor.clientY > 0)) {
        x = eventOrAnchor.clientX;
        y = eventOrAnchor.clientY;
      } else if (eventOrAnchor && typeof eventOrAnchor.getBoundingClientRect === 'function') {
        const r = eventOrAnchor.getBoundingClientRect();
        x = r.left;
        y = r.bottom + 4;
      }

      const rect = menu.getBoundingClientRect();
      const pad = 10;
      const clampedX = Math.max(pad, Math.min(window.innerWidth - rect.width - pad, x));
      const clampedY = Math.max(pad, Math.min(window.innerHeight - rect.height - pad, y));
      menu.style.left = `${Math.round(clampedX)}px`;
      menu.style.top = `${Math.round(clampedY)}px`;

      let focusIdx = 0;
      if (actionButtons[0]) actionButtons[0].focus({ preventScroll: true });

      const onDocMouseDown = (ev) => {
        if (activeMenuEl && !activeMenuEl.contains(ev.target)) closePlayerMenu();
      };
      const onDocKeyDown = (ev) => {
        if (!activeMenuEl) return;
        if (ev.key === 'Escape') {
          ev.preventDefault();
          ev.stopPropagation();
          closePlayerMenu();
        } else if (ev.key === 'ArrowDown') {
          ev.preventDefault();
          focusIdx = (focusIdx + 1) % actionButtons.length;
          if (actionButtons[focusIdx]) actionButtons[focusIdx].focus();
        } else if (ev.key === 'ArrowUp') {
          ev.preventDefault();
          focusIdx = (focusIdx - 1 + actionButtons.length) % actionButtons.length;
          if (actionButtons[focusIdx]) actionButtons[focusIdx].focus();
        } else if (ev.key === 'Home') {
          ev.preventDefault();
          focusIdx = 0;
          if (actionButtons[0]) actionButtons[0].focus();
        } else if (ev.key === 'End') {
          ev.preventDefault();
          focusIdx = actionButtons.length - 1;
          if (actionButtons[focusIdx]) actionButtons[focusIdx].focus();
        }
      };
      const onDismiss = () => closePlayerMenu();

      document.addEventListener('mousedown', onDocMouseDown, true);
      document.addEventListener('keydown', onDocKeyDown, true);
      window.addEventListener('resize', onDismiss);
      window.addEventListener('scroll', onDismiss, true);
      window.addEventListener('blur', onDismiss);

      activeMenuCleanup = () => {
        document.removeEventListener('mousedown', onDocMouseDown, true);
        document.removeEventListener('keydown', onDocKeyDown, true);
        window.removeEventListener('resize', onDismiss);
        window.removeEventListener('scroll', onDismiss, true);
        window.removeEventListener('blur', onDismiss);
      };
    }

    function openPlayerMenu(playerInfo, eventOrAnchor) {
      closePlayerMenu();
      closeReactPicker();

      const enriched = enrichPlayer(playerInfo);
      const self = getSelfInfo();
      const lobby = getLobbyInfo();
      const sections = buildPlayerContextActions(enriched, {
        selfName: self.name,
        selfRole: self.role,
        selfK: self.k || '',
        authenticated: Boolean(self.authenticated),
        selfGuestHandle: self.guestHandle || '',
        devMode: self.devMode,
        inLobby: lobby.inLobby,
        lobbyRoomCode: lobby.roomCode,
        lobbyVisibility: lobby.visibility,
        lobbyIsLeader: lobby.isLeader,
        isIgnored: isPlayerIgnored(enriched.name, ignored),
      });
      if (!sections.length) return;

      const menu = createEl('div', 'player-ctx-menu');
      menu.setAttribute('role', 'menu');
      menu.setAttribute('aria-label', `Actions for ${enriched.name}`);

      // Header
      const header = createEl('div', 'player-ctx-head');
      const av = createEl('div', 'player-ctx-av', getInitialForName(enriched.name));
      header.appendChild(av);
      const meta = createEl('div', 'player-ctx-meta');
      const nameRow = createEl('div', 'player-ctx-name');
      appendFormattedAuthor(nameRow, enriched.name, enriched.tag || '');
      if (enriched.guest === true) {
        nameRow.appendChild(createEl('span', 'p-guest-badge', 'Guest'));
      } else if (isModRole(enriched.role) && !isAdminRole(enriched.role)) {
        nameRow.appendChild(createEl('span', 'role-badge mod', 'MOD'));
      }
      meta.appendChild(nameRow);
      meta.appendChild(createEl('div', 'player-ctx-sub', enriched.detail || (enriched.isGuest ? 'Guest · Not signed in' : enriched.state === 'play' ? 'In Match' : enriched.state === 'wait' ? 'In Lobby' : 'Player')));
      const resolvedPing = normalizeMenuPingMs(enriched.pingMs);
      if (resolvedPing !== null || enriched.isOnline || enriched.isLobbySeat || enriched.rowId > 0) {
        const pingMeta = formatMenuPing(resolvedPing);
        const pingRow = createEl('div', `player-ctx-ping ${pingMeta.tier}`);
        const pingDot = createEl('span', 'player-ctx-ping-dot');
        pingDot.setAttribute('aria-hidden', 'true');
        pingRow.appendChild(pingDot);
        pingRow.appendChild(createEl('span', 'player-ctx-ping-text', pingMeta.text));
        meta.appendChild(pingRow);
      }
      if (isModRole(self.role) && enriched.clientPlatform) {
        const clientLabel = formatClientPlatform(enriched.clientPlatform, enriched.clientVersion || '');
        if (clientLabel) {
          meta.appendChild(createEl('div', 'player-ctx-client', `Client: ${clientLabel}`));
        }
      }
      header.appendChild(meta);
      menu.appendChild(header);

      const actionButtons = [];
      sections.forEach((sec, secIdx) => {
        if (secIdx > 0) menu.appendChild(createEl('div', 'player-ctx-sep'));
        if (sec.label) menu.appendChild(createEl('div', 'player-ctx-sec-label', sec.label));
        for (const item of sec.items) {
          const btn = createEl(
            'button',
            `player-ctx-item${item.danger ? ' is-danger' : ''}${item.accent ? ' is-accent' : ''}`
          );
          btn.type = 'button';
          btn.setAttribute('role', 'menuitem');
          btn.dataset.actionId = item.id;
          const iconSpan = createEl('span', 'player-ctx-icon', item.icon || '');
          iconSpan.setAttribute('aria-hidden', 'true');
          btn.appendChild(iconSpan);
          btn.appendChild(createEl('span', 'player-ctx-label', item.label));
          btn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            closePlayerMenu();
            executePlayerAction(item.id, enriched);
          });
          actionButtons.push(btn);
          menu.appendChild(btn);
        }
      });

      document.body.appendChild(menu);
      activeMenuEl = menu;

      // Compute anchor position & clamp strictly within viewport
      let x = 16;
      let y = 16;
      if (eventOrAnchor && typeof eventOrAnchor.clientX === 'number' && typeof eventOrAnchor.clientY === 'number' && (eventOrAnchor.clientX > 0 || eventOrAnchor.clientY > 0)) {
        x = eventOrAnchor.clientX;
        y = eventOrAnchor.clientY;
      } else if (eventOrAnchor && typeof eventOrAnchor.getBoundingClientRect === 'function') {
        const r = eventOrAnchor.getBoundingClientRect();
        x = r.left;
        y = r.bottom + 4;
      } else if (eventOrAnchor && eventOrAnchor.currentTarget && typeof eventOrAnchor.currentTarget.getBoundingClientRect === 'function') {
        const r = eventOrAnchor.currentTarget.getBoundingClientRect();
        x = r.left;
        y = r.bottom + 4;
      }

      const rect = menu.getBoundingClientRect();
      const pad = 10;
      const clampedX = Math.max(pad, Math.min(window.innerWidth - rect.width - pad, x));
      const clampedY = Math.max(pad, Math.min(window.innerHeight - rect.height - pad, y));
      menu.style.left = `${Math.round(clampedX)}px`;
      menu.style.top = `${Math.round(clampedY)}px`;

      let focusIdx = 0;
      if (actionButtons[0]) actionButtons[0].focus({ preventScroll: true });

      const onDocMouseDown = (ev) => {
        if (activeMenuEl && !activeMenuEl.contains(ev.target)) {
          closePlayerMenu();
        }
      };
      const onDocKeyDown = (ev) => {
        if (!activeMenuEl) return;
        if (ev.key === 'Escape') {
          ev.preventDefault();
          ev.stopPropagation();
          closePlayerMenu();
        } else if (ev.key === 'ArrowDown') {
          ev.preventDefault();
          focusIdx = (focusIdx + 1) % actionButtons.length;
          if (actionButtons[focusIdx]) actionButtons[focusIdx].focus();
        } else if (ev.key === 'ArrowUp') {
          ev.preventDefault();
          focusIdx = (focusIdx - 1 + actionButtons.length) % actionButtons.length;
          if (actionButtons[focusIdx]) actionButtons[focusIdx].focus();
        } else if (ev.key === 'Home') {
          ev.preventDefault();
          focusIdx = 0;
          if (actionButtons[0]) actionButtons[0].focus();
        } else if (ev.key === 'End') {
          ev.preventDefault();
          focusIdx = actionButtons.length - 1;
          if (actionButtons[focusIdx]) actionButtons[focusIdx].focus();
        }
      };
      const onDismiss = () => closePlayerMenu();

      document.addEventListener('mousedown', onDocMouseDown, true);
      document.addEventListener('keydown', onDocKeyDown, true);
      window.addEventListener('resize', onDismiss);
      window.addEventListener('scroll', onDismiss, true);
      window.addEventListener('blur', onDismiss);

      activeMenuCleanup = () => {
        document.removeEventListener('mousedown', onDocMouseDown, true);
        document.removeEventListener('keydown', onDocKeyDown, true);
        window.removeEventListener('resize', onDismiss);
        window.removeEventListener('scroll', onDismiss, true);
        window.removeEventListener('blur', onDismiss);
      };
    }

    // ==================== REPLY QUOTE BAR ====================
    function renderReplyBar() {
      const bar = document.getElementById('chatReplyBar');
      if (!bar) return;
      clearEl(bar);
      const activeTab = ctx && typeof ctx.getActiveChatTab === 'function' ? ctx.getActiveChatTab() : '';
      const self = ctx && typeof ctx.getSelfInfo === 'function' ? getSelfInfo() : null;
      if (
        !activeReply ||
        (activeTab && activeReply.channel !== activeTab) ||
        (self && !self.authenticated)
      ) {
        bar.classList.add('hidden');
        return;
      }
      bar.classList.remove('hidden');
      const left = createEl('div', 'chat-reply-bar-info');
      left.appendChild(createEl('span', 'chat-reply-bar-label', 'Replying to'));
      left.appendChild(createEl('span', 'chat-reply-bar-author', activeReply.author));
      if (activeReply.text) {
        const snippet = activeReply.text.length > 90 ? `${activeReply.text.slice(0, 90)}\u2026` : activeReply.text;
        const snippetEl = createEl('span', 'chat-reply-bar-snippet');
        appendEmojiText(snippetEl, snippet, { omitTitle: true });
        left.appendChild(snippetEl);
      }
      bar.appendChild(left);
      const cancelBtn = createEl('button', 'chat-reply-bar-close', '\u00d7');
      cancelBtn.type = 'button';
      cancelBtn.title = 'Cancel reply (Esc)';
      cancelBtn.setAttribute('aria-label', 'Cancel reply');
      cancelBtn.addEventListener('click', () => clearActiveReply());
      bar.appendChild(cancelBtn);
    }

    function setActiveReply(line, channel) {
      const targetChannel = channel || 'global';
      if (!line || !line.author || targetChannel !== 'global') return;
      if (!Number.isInteger(line.id) || line.id <= 0) return;
      if (ctx && typeof ctx.getSelfInfo === 'function') {
        const self = getSelfInfo();
        if (!self.authenticated) {
          if (ctx.showToast) ctx.showToast('Sign in with Discord to reply in chat.', true);
          return;
        }
      }
      if (ctx && typeof ctx.ensureChatExpanded === 'function') {
        ctx.ensureChatExpanded('global');
      }
      const rawSnippet = line.text ? String(line.text) : (line.img ? '[image]' : '');
      activeReply = {
        id: line.id,
        author: String(line.author).slice(0, 32),
        text: rawSnippet.slice(0, 140),
        channel: 'global',
      };
      renderReplyBar();
      const input = document.getElementById('globalChatInput');
      if (input) {
        const focusTarget = input._antsRichInput || input;
        if (typeof focusTarget.focus === 'function') focusTarget.focus();
      }
    }

    function peekActiveReply(channel) {
      const targetChannel = channel || 'global';
      if (!activeReply || activeReply.channel !== targetChannel || !Number.isInteger(activeReply.id) || activeReply.id <= 0) {
        return null;
      }
      return {
        id: activeReply.id,
        author: activeReply.author,
        text: activeReply.text,
      };
    }

    function clearActiveReply() {
      if (!activeReply) return;
      activeReply = null;
      renderReplyBar();
    }

    // ==================== SLASH & @MENTION AUTOCOMPLETE + COMPOSER ====================
    function mountRichEmojiComposer(input, form) {
      if (!input || !form || input._antsRichInput) return input && input._antsRichInput ? input._antsRichInput : null;
      const doc = input.ownerDocument || (typeof document !== 'undefined' ? document : null);
      if (!doc || typeof doc.createElement !== 'function') return null;
      const win = doc.defaultView || (typeof window !== 'undefined' ? window : root);

      let currentVal = String(input.value || '');
      let disabledState = Boolean(input.disabled);
      let placeholderState = String((input.getAttribute && input.getAttribute('placeholder')) || input.placeholder || '');
      let caretStart = currentVal.length;
      let caretEnd = currentVal.length;

      const richEl = doc.createElement('div');
      richEl.className = 'chat-input-field chat-rich-input';
      richEl.setAttribute('role', 'textbox');
      richEl.setAttribute('aria-multiline', 'false');
      richEl.setAttribute('spellcheck', 'true');
      richEl.setAttribute('contenteditable', disabledState ? 'false' : 'true');
      richEl.setAttribute('aria-disabled', disabledState ? 'true' : 'false');
      richEl.setAttribute('tabindex', disabledState ? '-1' : '0');
      richEl.setAttribute('data-placeholder', placeholderState);
      if (disabledState) richEl.classList.add('is-disabled');
      if (input.id) richEl.setAttribute('data-backing-for', input.id);
      const ariaLabel = input.getAttribute && input.getAttribute('aria-label');
      if (ariaLabel) richEl.setAttribute('aria-label', ariaLabel);

      input.classList.add('chat-input-backing');
      input.setAttribute('tabindex', '-1');
      input.setAttribute('aria-hidden', 'true');
      if (typeof form.insertBefore === 'function') {
        form.insertBefore(richEl, input.nextSibling || null);
      } else if (typeof form.appendChild === 'function') {
        form.appendChild(richEl);
      }
      input._antsRichInput = richEl;

      function getMaxLen() {
        const raw = input.getAttribute && input.getAttribute('maxlength');
        const n = Number(raw);
        return Number.isFinite(n) && n > 0 ? n : 0;
      }

      function parseComposerSegments(text) {
        const str = String(text || '');
        if (!str) return [];
        const segs = [];
        let start = 0;
        for (const match of str.matchAll(composerEmojiPattern)) {
          const token = match[0];
          const name = aliases.get(token.replace(/\ufe0f/g, ''));
          if (!name) continue;
          if (match.index > start) {
            segs.push({ type: 'text', value: str.slice(start, match.index) });
          }
          segs.push({ type: 'emoji', name, code: ':' + name + ':' });
          start = match.index + token.length;
        }
        if (start < str.length) {
          segs.push({ type: 'text', value: str.slice(start) });
        }
        return segs;
      }

      function clampComposerSegments(segs, maxLen) {
        if (!(maxLen > 0)) return segs;
        const out = [];
        let used = 0;
        for (const seg of segs) {
          if (used >= maxLen) break;
          if (seg.type === 'emoji') {
            if (used + seg.code.length <= maxLen) {
              out.push(seg);
              used += seg.code.length;
            } else {
              break;
            }
          } else {
            const rem = maxLen - used;
            if (seg.value.length <= rem) {
              out.push(seg);
              used += seg.value.length;
            } else {
              let slice = seg.value.slice(0, rem);
              const lastCode = slice.charCodeAt(slice.length - 1);
              if (lastCode >= 0xd800 && lastCode <= 0xdbff) {
                slice = slice.slice(0, -1);
              }
              if (slice) {
                out.push({ type: 'text', value: slice });
                used += slice.length;
              }
              break;
            }
          }
        }
        return out;
      }

      function segmentsToString(segs) {
        let out = '';
        for (const seg of segs) {
          out += seg.type === 'emoji' ? seg.code : seg.value;
        }
        return out;
      }

      function normalizeSerialized(raw) {
        return segmentsToString(parseComposerSegments(raw));
      }

      function clearRichChildren() {
        richEl.textContent = '';
      }

      function createComposerEmojiNode(name, code) {
        const img = doc.createElement('img');
        img.className = 'ants-emoji emoji-' + name + ' chat-composer-emoji';
        img.src = '../../assets/ui_3d/emojis/' + name + '.png';
        img.alt = code;
        img.title = code;
        img.setAttribute('data-code', code);
        img.setAttribute('draggable', 'false');
        return img;
      }

      function renderSegmentsToDom(segs) {
        clearRichChildren();
        for (const seg of segs) {
          if (seg.type === 'emoji') {
            richEl.appendChild(createComposerEmojiNode(seg.name, seg.code));
          } else if (seg.value) {
            richEl.appendChild(doc.createTextNode(seg.value));
          }
        }
        currentVal = segmentsToString(segs);
        richEl.classList.toggle('is-empty', currentVal.length === 0);
      }

      function getChildList(node) {
        return (node && (node.childNodes || node.children)) || [];
      }

      function isEffectivelyEmptyDom() {
        const kids = getChildList(richEl);
        if (!kids.length) {
          return !richEl._text;
        }
        let brCount = 0;
        for (let i = 0; i < kids.length; i++) {
          const k = kids[i];
          if (k.nodeType === 3) {
            const t = String(k.nodeValue !== undefined ? k.nodeValue : k.textContent || '');
            if (t.length > 0) return false;
          } else if (k.nodeType === 1) {
            const tag = String(k.tagName || '').toUpperCase();
            if (tag === 'BR') {
              brCount++;
              if (brCount > 1) return false;
            } else {
              return false;
            }
          }
        }
        return true;
      }

      function serializeRichSubtree(stopNode, stopOffset) {
        if (!stopNode && isEffectivelyEmptyDom()) return '';
        let out = '';
        let stopped = false;
        function visit(node) {
          if (stopped || !node) return;
          if (node === stopNode && node.nodeType === 3) {
            const txt = String(node.nodeValue !== undefined ? node.nodeValue : node.textContent || '');
            out += txt.slice(0, Math.max(0, Math.min(txt.length, stopOffset || 0)));
            stopped = true;
            return;
          }
          if (node.nodeType === 3) {
            out += String(node.nodeValue !== undefined ? node.nodeValue : node.textContent || '');
            return;
          }
          if (node.nodeType !== 1) return;
          const tag = String(node.tagName || '').toUpperCase();
          if (tag === 'IMG') {
            out += String((node.getAttribute && node.getAttribute('data-code')) || node.alt || '');
            return;
          }
          if (tag === 'BR') {
            out += '\n';
            return;
          }
          const kids = getChildList(node);
          if (!kids.length && node._text) {
            const txt = String(node._text);
            if (node === stopNode) {
              out += txt.slice(0, Math.max(0, Math.min(txt.length, stopOffset || 0)));
              stopped = true;
            } else {
              out += txt;
            }
            return;
          }
          const limit = node === stopNode ? Math.max(0, Math.min(kids.length, stopOffset || 0)) : kids.length;
          for (let i = 0; i < limit; i++) {
            visit(kids[i]);
            if (stopped) return;
          }
          if (node === stopNode) {
            stopped = true;
          }
        }
        visit(richEl);
        return out.replace(/\u00a0/g, ' ');
      }

      function textHasConvertibleEmoji(str) {
        if (!str) return false;
        for (const match of str.matchAll(composerEmojiPattern)) {
          const token = match[0];
          if (aliases.get(token.replace(/\ufe0f/g, ''))) return true;
        }
        return false;
      }

      function domNeedsRebuild(rawSerialized) {
        const maxLen = getMaxLen();
        if (maxLen > 0 && rawSerialized.length > maxLen) return true;
        const kids = getChildList(richEl);
        if (!kids.length && richEl._text) {
          return true;
        }
        for (let i = 0; i < kids.length; i++) {
          const child = kids[i];
          if (child.nodeType === 3) {
            const txt = String(child.nodeValue !== undefined ? child.nodeValue : child.textContent || '');
            if (textHasConvertibleEmoji(txt)) return true;
          } else if (child.nodeType === 1) {
            const tag = String(child.tagName || '').toUpperCase();
            const isComposerImg = tag === 'IMG' && child.classList && child.classList.contains('chat-composer-emoji');
            if (!isComposerImg) return true;
          } else {
            return true;
          }
        }
        return false;
      }

      function resolveDomPoint(targetOffset) {
        const kids = getChildList(richEl);
        let rem = Math.max(0, targetOffset);
        for (let i = 0; i < kids.length; i++) {
          const child = kids[i];
          if (child.nodeType === 3) {
            const len = String(child.nodeValue !== undefined ? child.nodeValue : child.textContent || '').length;
            if (rem <= len) {
              return { node: child, offset: rem };
            }
            rem -= len;
          } else if (child.nodeType === 1) {
            const code = String((child.getAttribute && child.getAttribute('data-code')) || child.alt || '');
            const len = code.length;
            if (rem === 0) {
              return { node: richEl, offset: i };
            }
            if (rem <= len) {
              return { node: richEl, offset: i + 1 };
            }
            rem -= len;
          }
        }
        return { node: richEl, offset: kids.length };
      }

      function applyDomSelectionOffsets(start, end) {
        if (!doc || typeof doc.createRange !== 'function' || !win || typeof win.getSelection !== 'function') return;
        try {
          const sel = win.getSelection();
          if (!sel) return;
          const pStart = resolveDomPoint(start);
          const pEnd = end === start ? pStart : resolveDomPoint(end);
          const range = doc.createRange();
          range.setStart(pStart.node, pStart.offset);
          range.setEnd(pEnd.node, pEnd.offset);
          sel.removeAllRanges();
          sel.addRange(range);
        } catch (_err) {}
      }

      function readDomSelectionOffsets(fallbackToEnd) {
        if (win && typeof win.getSelection === 'function') {
          try {
            const sel = win.getSelection();
            if (sel && sel.rangeCount > 0) {
              const range = sel.getRangeAt(0);
              if (richEl.contains(range.startContainer) && richEl.contains(range.endContainer)) {
                const rawStart = serializeRichSubtree(range.startContainer, range.startOffset);
                const normStart = normalizeSerialized(rawStart).length;
                if (range.collapsed) {
                  return { start: normStart, end: normStart };
                }
                const rawEnd = serializeRichSubtree(range.endContainer, range.endOffset);
                const normEnd = normalizeSerialized(rawEnd).length;
                return normStart <= normEnd
                  ? { start: normStart, end: normEnd }
                  : { start: normEnd, end: normStart };
              }
            }
          } catch (_err) {}
        }
        if (fallbackToEnd) {
          const endLen = normalizeSerialized(serializeRichSubtree(null, 0)).length;
          return { start: endLen, end: endLen };
        }
        return { start: caretStart, end: caretEnd };
      }

      function syncCaretFromDom() {
        const off = readDomSelectionOffsets(false);
        caretStart = Math.max(0, Math.min(off.start, currentVal.length));
        caretEnd = Math.max(caretStart, Math.min(off.end, currentVal.length));
      }

      function dispatchInputOnBacking() {
        if (typeof input.dispatchEvent === 'function') {
          const EvCtor = (win && typeof win.Event === 'function') ? win.Event : (typeof Event === 'function' ? Event : null);
          if (EvCtor) {
            input.dispatchEvent(new EvCtor('input', { bubbles: true }));
            return;
          }
        }
        if (input.listeners && Array.isArray(input.listeners.input)) {
          input.listeners.input.forEach((fn) => fn({ target: input, preventDefault() {}, stopPropagation() {} }));
        }
      }

      function dispatchSimpleOnBacking(type) {
        if (typeof input.dispatchEvent === 'function') {
          const EvCtor = (win && typeof win.Event === 'function') ? win.Event : (typeof Event === 'function' ? Event : null);
          if (EvCtor) {
            input.dispatchEvent(new EvCtor(type, { bubbles: false }));
            return;
          }
        }
        if (input.listeners && Array.isArray(input.listeners[type])) {
          input.listeners[type].forEach((fn) => fn({ target: input, preventDefault() {}, stopPropagation() {} }));
        }
      }

      function insertTextAtCaret(insertedText) {
        const a = Math.max(0, Math.min(caretStart, currentVal.length));
        const b = Math.max(a, Math.min(caretEnd, currentVal.length));
        const before = currentVal.slice(0, a);
        const after = currentVal.slice(b);
        const normInserted = normalizeSerialized(insertedText);
        const nextSegs = clampComposerSegments(parseComposerSegments(before + insertedText + after), getMaxLen());
        renderSegmentsToDom(nextSegs);
        const nextCaret = Math.min(before.length + normInserted.length, currentVal.length);
        caretStart = nextCaret;
        caretEnd = nextCaret;
        if (doc.activeElement === richEl) {
          applyDomSelectionOffsets(caretStart, caretEnd);
        }
        dispatchInputOnBacking();
      }

      function reconcileRichDomAfterEdit() {
        if (isEffectivelyEmptyDom()) {
          clearRichChildren();
          currentVal = '';
          caretStart = 0;
          caretEnd = 0;
          richEl.classList.add('is-empty');
          return;
        }
        const rawAll = serializeRichSubtree(null, 0);
        const hasSelApi = Boolean(win && typeof win.getSelection === 'function');
        const nextOffsets = readDomSelectionOffsets(!hasSelApi);
        if (domNeedsRebuild(rawAll)) {
          const segs = clampComposerSegments(parseComposerSegments(rawAll), getMaxLen());
          renderSegmentsToDom(segs);
          caretStart = Math.max(0, Math.min(nextOffsets.start, currentVal.length));
          caretEnd = Math.max(caretStart, Math.min(nextOffsets.end, currentVal.length));
          if (doc.activeElement === richEl) {
            applyDomSelectionOffsets(caretStart, caretEnd);
          }
        } else {
          currentVal = rawAll;
          caretStart = Math.max(0, Math.min(nextOffsets.start, currentVal.length));
          caretEnd = Math.max(caretStart, Math.min(nextOffsets.end, currentVal.length));
          richEl.classList.toggle('is-empty', currentVal.length === 0);
        }
      }

      Object.defineProperty(input, 'value', {
        configurable: true,
        enumerable: true,
        get() {
          return currentVal;
        },
        set(v) {
          const segs = clampComposerSegments(parseComposerSegments(String(v === null || v === undefined ? '' : v)), getMaxLen());
          renderSegmentsToDom(segs);
          caretStart = currentVal.length;
          caretEnd = currentVal.length;
          if (doc.activeElement === richEl) {
            applyDomSelectionOffsets(caretStart, caretEnd);
          }
        },
      });

      Object.defineProperty(input, 'selectionStart', {
        configurable: true,
        enumerable: true,
        get() {
          if (doc.activeElement === richEl) syncCaretFromDom();
          return caretStart;
        },
        set(v) {
          const n = Math.max(0, Math.min(Number(v) || 0, currentVal.length));
          caretStart = n;
          if (caretEnd < caretStart) caretEnd = caretStart;
          if (doc.activeElement === richEl) applyDomSelectionOffsets(caretStart, caretEnd);
        },
      });

      Object.defineProperty(input, 'selectionEnd', {
        configurable: true,
        enumerable: true,
        get() {
          if (doc.activeElement === richEl) syncCaretFromDom();
          return caretEnd;
        },
        set(v) {
          const n = Math.max(caretStart, Math.min(Number(v) || 0, currentVal.length));
          caretEnd = n;
          if (doc.activeElement === richEl) applyDomSelectionOffsets(caretStart, caretEnd);
        },
      });

      Object.defineProperty(input, 'disabled', {
        configurable: true,
        enumerable: true,
        get() {
          return disabledState;
        },
        set(v) {
          disabledState = Boolean(v);
          richEl.setAttribute('contenteditable', disabledState ? 'false' : 'true');
          richEl.setAttribute('aria-disabled', disabledState ? 'true' : 'false');
          richEl.setAttribute('tabindex', disabledState ? '-1' : '0');
          richEl.classList.toggle('is-disabled', disabledState);
          if (disabledState) {
            if (typeof input.setAttribute === 'function') input.setAttribute('disabled', '');
          } else if (typeof input.removeAttribute === 'function') {
            input.removeAttribute('disabled');
          }
        },
      });

      Object.defineProperty(input, 'placeholder', {
        configurable: true,
        enumerable: true,
        get() {
          return placeholderState;
        },
        set(v) {
          placeholderState = String(v === null || v === undefined ? '' : v);
          richEl.setAttribute('data-placeholder', placeholderState);
          if (typeof input.setAttribute === 'function') input.setAttribute('placeholder', placeholderState);
        },
      });

      Object.defineProperty(input, 'scrollHeight', {
        configurable: true,
        get() {
          return richEl.scrollHeight || 30;
        },
      });

      input.setSelectionRange = (start, end) => {
        const a = Math.max(0, Math.min(Number(start) || 0, currentVal.length));
        const b = Math.max(a, Math.min(end === undefined ? a : (Number(end) || 0), currentVal.length));
        caretStart = a;
        caretEnd = b;
        if (doc.activeElement === richEl) {
          applyDomSelectionOffsets(caretStart, caretEnd);
        }
      };

      input.focus = (focusOpts) => {
        if (disabledState) return;
        if (typeof richEl.focus === 'function') {
          richEl.focus(focusOpts);
        } else {
          doc.activeElement = richEl;
        }
        applyDomSelectionOffsets(caretStart, caretEnd);
      };

      input.blur = () => {
        if (typeof richEl.blur === 'function') {
          richEl.blur();
        } else if (doc.activeElement === richEl) {
          doc.activeElement = null;
        }
      };

      // Seed initial visual contents cleanly
      renderSegmentsToDom(clampComposerSegments(parseComposerSegments(currentVal), getMaxLen()));

      richEl.addEventListener('input', (ev) => {
        if (disabledState) return;
        if (ev && ev.isComposing) {
          currentVal = serializeRichSubtree(null, 0);
          richEl.classList.toggle('is-empty', currentVal.length === 0);
          dispatchInputOnBacking();
          return;
        }
        reconcileRichDomAfterEdit();
        dispatchInputOnBacking();
      });

      richEl.addEventListener('compositionend', () => {
        if (disabledState) return;
        reconcileRichDomAfterEdit();
        dispatchInputOnBacking();
      });

      richEl.addEventListener('keydown', (ev) => {
        if (disabledState) {
          if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
          return;
        }
        syncCaretFromDom();

        let forwardedPrevented = false;
        if (typeof input.dispatchEvent === 'function' && win && typeof win.KeyboardEvent === 'function') {
          const proxyEv = new win.KeyboardEvent('keydown', {
            key: ev.key,
            code: ev.code || '',
            shiftKey: Boolean(ev.shiftKey),
            ctrlKey: Boolean(ev.ctrlKey),
            altKey: Boolean(ev.altKey),
            metaKey: Boolean(ev.metaKey),
            isComposing: Boolean(ev.isComposing),
            bubbles: false,
            cancelable: true,
          });
          input.dispatchEvent(proxyEv);
          forwardedPrevented = proxyEv.defaultPrevented;
        } else if (input.listeners && Array.isArray(input.listeners.keydown)) {
          const proxyEv = {
            key: ev && ev.key,
            shiftKey: Boolean(ev && ev.shiftKey),
            isComposing: Boolean(ev && ev.isComposing),
            defaultPrevented: false,
            preventDefault() { this.defaultPrevented = true; },
            stopPropagation() {},
          };
          input.listeners.keydown.forEach((fn) => fn(proxyEv));
          forwardedPrevented = proxyEv.defaultPrevented;
        }

        if (forwardedPrevented) {
          if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
          if (ev && ev.key === 'Escape' && typeof ev.stopPropagation === 'function') ev.stopPropagation();
          return;
        }

        // Clean flat-DOM Shift+Enter handling without browser block-wrapper quirks
        if (ev && ev.key === 'Enter' && ev.shiftKey && !ev.isComposing) {
          if (typeof ev.preventDefault === 'function') ev.preventDefault();
          insertTextAtCaret('\n');
        }
      });

      richEl.addEventListener('paste', (ev) => {
        if (disabledState) {
          if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
          return;
        }
        syncCaretFromDom();
        const cd = ev && ev.clipboardData;

        // Allow backing input paste handlers (such as chat_images.js screenshot staging) to intercept image files
        let intercepted = false;
        if (typeof input.dispatchEvent === 'function' && win && typeof win.Event === 'function') {
          const proxyPaste = new win.Event('paste', { bubbles: false, cancelable: true });
          Object.defineProperty(proxyPaste, 'clipboardData', { value: cd, configurable: true });
          input.dispatchEvent(proxyPaste);
          intercepted = proxyPaste.defaultPrevented;
        } else if (input.listeners && Array.isArray(input.listeners.paste)) {
          const proxyPaste = {
            clipboardData: cd,
            defaultPrevented: false,
            preventDefault() { this.defaultPrevented = true; },
            stopPropagation() {},
          };
          input.listeners.paste.forEach((fn) => fn(proxyPaste));
          intercepted = proxyPaste.defaultPrevented;
        }
        if (intercepted) {
          if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
          return;
        }

        if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
        if (!cd || typeof cd.getData !== 'function') return;
        const pasted = String(cd.getData('text/plain') || '').replace(/[\r\n]+/g, ' ');
        if (!pasted) return;
        insertTextAtCaret(pasted);
      });

      richEl.addEventListener('copy', (ev) => {
        syncCaretFromDom();
        if (caretEnd <= caretStart || !ev || !ev.clipboardData || typeof ev.clipboardData.setData !== 'function') return;
        ev.clipboardData.setData('text/plain', currentVal.slice(caretStart, caretEnd));
        if (typeof ev.preventDefault === 'function') ev.preventDefault();
        if (typeof ev.stopPropagation === 'function') ev.stopPropagation();
      });

      richEl.addEventListener('cut', (ev) => {
        if (disabledState) {
          if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
          return;
        }
        syncCaretFromDom();
        if (caretEnd <= caretStart || !ev || !ev.clipboardData || typeof ev.clipboardData.setData !== 'function') return;
        ev.clipboardData.setData('text/plain', currentVal.slice(caretStart, caretEnd));
        if (typeof ev.preventDefault === 'function') ev.preventDefault();
        if (typeof ev.stopPropagation === 'function') ev.stopPropagation();
        insertTextAtCaret('');
      });

      richEl.addEventListener('keyup', () => syncCaretFromDom());
      richEl.addEventListener('mouseup', () => syncCaretFromDom());
      richEl.addEventListener('click', () => {
        syncCaretFromDom();
        dispatchSimpleOnBacking('click');
      });
      richEl.addEventListener('focus', () => {
        syncCaretFromDom();
        dispatchSimpleOnBacking('focus');
      });
      richEl.addEventListener('blur', () => {
        syncCaretFromDom();
        dispatchSimpleOnBacking('blur');
      });

      return richEl;
    }

    function attachComposer(opts) {
      const input = opts && opts.input;
      const form = opts && opts.form;
      const channel = (opts && opts.channel) || 'global';
      const charCountEl = opts && opts.charCountEl;
      if (!input || !form) return null;

      const enableRich = opts && typeof opts.richEmoji === 'boolean'
        ? opts.richEmoji
        : Boolean(
            !input._antsRichInput &&
            typeof document !== 'undefined' &&
            typeof document.createRange === 'function' &&
            typeof window !== 'undefined' &&
            typeof window.getSelection === 'function'
          );
      if (enableRich) {
        mountRichEmojiComposer(input, form);
      }

      let popupEl = null;
      let acItems = [];
      let acContext = null;
      let acSelectedIdx = 0;
      let historyCursor = -1;
      let historyDraft = '';

      function ensurePopup() {
        if (popupEl) return popupEl;
        const dock = document.getElementById('chatFull') || form.parentElement || document.body;
        popupEl = createEl('div', 'chat-ac-popup hidden');
        popupEl.setAttribute('role', 'listbox');
        dock.appendChild(popupEl);
        return popupEl;
      }

      function closePopup() {
        acItems = [];
        acContext = null;
        acSelectedIdx = 0;
        if (popupEl) {
          popupEl.classList.add('hidden');
          clearEl(popupEl);
        }
      }

      function updateCharCount() {
        if (!charCountEl) return;
        const max = Number(input.getAttribute('maxlength')) || 300;
        const len = input.value.length;
        const pct = max > 0 ? len / max : 0;
        if (pct < 0.7) {
          charCountEl.classList.add('hidden');
          charCountEl.textContent = '';
          return;
        }
        charCountEl.classList.remove('hidden');
        charCountEl.textContent = `${len}/${max}`;
        charCountEl.classList.toggle('is-warn', pct >= 0.9 && pct < 1);
        charCountEl.classList.toggle('is-max', len >= max);
      }

      function applyAcSelection(item) {
        if (!item || !acContext) return;
        const val = input.value;
        const before = val.slice(0, acContext.replaceStart);
        const after = val.slice(acContext.replaceEnd);
        let insertion = '';
        if (acContext.kind === 'command') {
          insertion = `/${item.name} `;
        } else if (acContext.kind === 'cmd-player') {
          insertion = `${formatPlayerTarget(item.name)} `;
        } else if (acContext.kind === 'cmd-theme') {
          insertion = `${item.id}`;
        } else if (acContext.kind === 'emoji') {
          insertion = ':' + item.name + ': ';
        } else if (acContext.kind === 'mention') {
          insertion = `@${item.name} `;
        } else if (acContext.kind === 'channel') {
          insertion = `#${item.name} `;
        }
        const nextVal = `${before}${insertion}${after}`;
        const nextPos = before.length + insertion.length;
        input.value = nextVal;
        const focusTarget = input._antsRichInput || input;
        if (typeof focusTarget.focus === 'function') focusTarget.focus();
        try {
          input.setSelectionRange(nextPos, nextPos);
        } catch (_err) {}
        closePopup();
        updateCharCount();
        // Re-evaluate so e.g. `/w ` immediately offers player completion!
        refreshPopup();
      }

      function renderPopup() {
        const pop = ensurePopup();
        clearEl(pop);
        if (!acContext || !acItems.length) {
          pop.classList.add('hidden');
          return;
        }

        const headerLabel =
          acContext.kind === 'command'
            ? 'Slash Commands'
            : acContext.kind === 'cmd-theme'
            ? 'Themes'
            : acContext.kind === 'cmd-player'
            ? `Select Player for /${acContext.cmd}`
            : acContext.kind === 'channel'
            ? 'Discord Channels'
            : acContext.kind === 'emoji' ? 'Ants Pack' : 'Mention Player';

        const head = createEl('div', 'chat-ac-head');
        head.appendChild(createEl('span', 'chat-ac-title', headerLabel));
        head.appendChild(createEl('span', 'chat-ac-hint', '\u2191\u2193 Navigate \u00b7 Tab/Enter Select \u00b7 Esc Close'));
        pop.appendChild(head);

        const list = createEl('div', 'chat-ac-list');
        acItems.forEach((item, idx) => {
          const row = createEl('button', `chat-ac-row${idx === acSelectedIdx ? ' is-active' : ''}`);
          row.type = 'button';
          row.setAttribute('role', 'option');
          row.setAttribute('aria-selected', idx === acSelectedIdx ? 'true' : 'false');

          if (acContext.kind === 'command') {
            const left = createEl('div', 'chat-ac-main');
            const cmdLine = createEl('div', 'chat-ac-cmd-line');
            cmdLine.appendChild(createEl('span', 'chat-ac-cmd', `/${item.name}`));
            const argPart = item.usage.slice(item.name.length + 1).trim();
            if (argPart) cmdLine.appendChild(createEl('span', 'chat-ac-usage', argPart));
            left.appendChild(cmdLine);
            left.appendChild(createEl('div', 'chat-ac-desc', item.desc));
            row.appendChild(left);
            row.appendChild(createEl('span', `chat-ac-cat cat-${item.category}`, item.category));
          } else if (acContext.kind === 'cmd-theme') {
            const left = createEl('div', 'chat-ac-main');
            const top = createEl('div', 'chat-ac-cmd-line');
            top.appendChild(createEl('span', 'chat-ac-cmd', item.id));
            top.appendChild(createEl('span', 'chat-ac-usage', item.name));
            left.appendChild(top);
            if (item.tagline) left.appendChild(createEl('div', 'chat-ac-desc', item.tagline));
            row.appendChild(left);
            const swWrap = createEl('span', 'chat-ac-swatches');
            for (const sw of (item.swatches || []).slice(0, 4)) {
              const dot = createEl('span', 'chat-ac-swatch');
              dot.style.background = sw;
              swWrap.appendChild(dot);
            }
            row.appendChild(swWrap);
          } else if (acContext.kind === 'emoji') {
            const code = ':' + item.name + ':';
            appendEmojiText(row, code);
            row.appendChild(createEl('span', 'chat-ac-cmd', code));
          } else if (acContext.kind === 'channel') {
            row.appendChild(createEl('span', 'chat-ac-ch-hash', '#'));
            const left = createEl('div', 'chat-ac-main');
            const chLine = createEl('div', 'chat-ac-cmd-line');
            chLine.appendChild(createEl('span', 'chat-ac-cmd', `#${item.name}`));
            left.appendChild(chLine);
            left.appendChild(createEl('div', 'chat-ac-desc', 'Official Discord channel'));
            row.appendChild(left);
          } else {
            const dotCls = item.state === 'play' ? 'play' : item.state === 'wait' ? 'wait' : item.isOnline ? 'look' : 'recent';
            row.appendChild(createEl('span', `chat-ac-dot ${dotCls}`));
            const left = createEl('div', 'chat-ac-main');
            const nameLine = createEl('div', 'chat-ac-cmd-line');
            nameLine.appendChild(createEl('span', 'chat-ac-cmd', item.name));
            if (isModRole(item.role) && !isAdminRole(item.role)) nameLine.appendChild(createEl('span', 'role-badge mod', 'MOD'));
            left.appendChild(nameLine);
            left.appendChild(createEl('div', 'chat-ac-desc', item.detail || 'Online'));
            row.appendChild(left);
          }

          row.addEventListener('pointerdown', (ev) => {
            ev.preventDefault();
            applyAcSelection(item);
          });
          row.addEventListener('mouseenter', () => {
            acSelectedIdx = idx;
            list.querySelectorAll('.chat-ac-row').forEach((n, i) => {
              n.classList.toggle('is-active', i === idx);
              n.setAttribute('aria-selected', i === idx ? 'true' : 'false');
            });
          });
          list.appendChild(row);
        });

        pop.appendChild(list);
        pop.classList.remove('hidden');

        // Keep active row visible inside scrollable list
        const activeRow = list.children[acSelectedIdx];
        if (activeRow && typeof activeRow.scrollIntoView === 'function') {
          activeRow.scrollIntoView({ block: 'nearest' });
        }
      }

      function refreshPopup() {
        if (input.disabled) {
          closePopup();
          return;
        }
        const self = getSelfInfo();
        const caret = typeof input.selectionStart === 'number' ? input.selectionStart : input.value.length;
        const detected = detectAutocompleteContext(input.value, caret, self.role);
        if (!detected) {
          closePopup();
          return;
        }

        let items = [];
        if (detected.kind === 'command') {
          items = filterCommands(detected.query, self.role).slice(0, 12);
        } else if (detected.kind === 'cmd-player' || detected.kind === 'mention') {
          items = matchMentionCandidates(detected.query, gatherPlayerCandidates(), self.name);
        } else if (detected.kind === 'cmd-theme') {
          const allThemes = (root.AntsThemes && Array.isArray(root.AntsThemes.THEMES)) ? root.AntsThemes.THEMES : [];
          const q = detected.query;
          items = allThemes
            .filter((t) => !q || t.id.toLowerCase().includes(q) || t.name.toLowerCase().includes(q))
            .slice(0, 10);
        } else if (detected.kind === 'emoji') {
          items = shortcodeNames.filter(name => name.startsWith(detected.query)).slice(0, 12).map(name => ({ name }));
        } else if (detected.kind === 'channel') {
          const dc = ctx && typeof ctx.getDiscordChannels === 'function' ? ctx.getDiscordChannels() : null;
          items = matchChannelCandidates(detected.query, dc);
        }

        if (!items.length) {
          closePopup();
          return;
        }
        acContext = detected;
        acItems = items;
        if (acSelectedIdx >= acItems.length) acSelectedIdx = 0;
        renderPopup();
      }

      input.addEventListener('input', () => {
        historyCursor = -1;
        updateCharCount();
        refreshPopup();
      });

      input.addEventListener('click', () => refreshPopup());

      input.addEventListener('blur', () => {
        setTimeout(() => closePopup(), 120);
      });

      input.addEventListener('keydown', (ev) => {
        if (acItems.length > 0 && acContext) {
          if (ev.key === 'ArrowDown') {
            ev.preventDefault();
            acSelectedIdx = (acSelectedIdx + 1) % acItems.length;
            renderPopup();
            return;
          }
          if (ev.key === 'ArrowUp') {
            ev.preventDefault();
            acSelectedIdx = (acSelectedIdx - 1 + acItems.length) % acItems.length;
            renderPopup();
            return;
          }
          if (ev.key === 'Tab' || (ev.key === 'Enter' && !ev.shiftKey)) {
            // If user typed a full exact slash command without args (like `/flip`, `/who`, `/clear`, `/unpin`), allow Enter to execute directly instead of adding a trailing space!
            if (ev.key === 'Enter' && acContext.kind === 'command') {
              const selected = acItems[acSelectedIdx];
              const exactTyped = input.value.trim().toLowerCase();
              const noArgCmds = new Set(['help', 'who', 'online', 'flip', 'shrug', 'roll', 'clear', 'ignored', 'host', 'unpin', 'mutes', 'bans']);
              if (selected && exactTyped === `/${selected.name}` && noArgCmds.has(selected.name)) {
                closePopup();
                if ((input.tagName === 'TEXTAREA' || input._antsRichInput) && form) {
                  ev.preventDefault();
                  if (typeof form.requestSubmit === 'function') form.requestSubmit();
                  else form.dispatchEvent(new Event('submit', { cancelable: true }));
                }
                return; // let form submit execute
              }
            }
            ev.preventDefault();
            applyAcSelection(acItems[acSelectedIdx]);
            return;
          }
          if (ev.key === 'Escape') {
            ev.preventDefault();
            closePopup();
            return;
          }
        }

        // Submit multi-line textarea or rich composer on Enter (Shift+Enter inserts newline)
        if (ev.key === 'Enter' && !ev.shiftKey && !ev.isComposing && (input.tagName === 'TEXTAREA' || input._antsRichInput) && form) {
          ev.preventDefault();
          if (typeof form.requestSubmit === 'function') form.requestSubmit();
          else form.dispatchEvent(new Event('submit', { cancelable: true }));
          return;
        }

        // Escape cancels active reply quote bar
        if (ev.key === 'Escape' && activeReply && activeReply.channel === channel) {
          ev.preventDefault();
          clearActiveReply();
          return;
        }

        // Input history recall with ArrowUp / ArrowDown
        const hist = inputHistories[channel] || [];
        if (ev.key === 'ArrowUp' && hist.length > 0 && (input.selectionStart === 0 || historyCursor !== -1)) {
          if (historyCursor === -1) {
            if (input.value && input.selectionStart !== 0) return;
            historyDraft = input.value;
            historyCursor = hist.length - 1;
          } else if (historyCursor > 0) {
            historyCursor--;
          }
          ev.preventDefault();
          input.value = hist[historyCursor] || '';
          try { input.setSelectionRange(input.value.length, input.value.length); } catch (_err) {}
          updateCharCount();
        } else if (ev.key === 'ArrowDown' && historyCursor !== -1) {
          ev.preventDefault();
          if (historyCursor < hist.length - 1) {
            historyCursor++;
            input.value = hist[historyCursor] || '';
          } else {
            historyCursor = -1;
            input.value = historyDraft;
          }
          try { input.setSelectionRange(input.value.length, input.value.length); } catch (_err) {}
          updateCharCount();
        }
      });

      return {
        recordHistory(text) {
          const hist = inputHistories[channel];
          if (!hist || !text) return;
          if (hist[hist.length - 1] !== text) {
            hist.push(text);
            if (hist.length > MAX_INPUT_HISTORY) hist.shift();
          }
          historyCursor = -1;
          historyDraft = '';
          closePopup();
          updateCharCount();
        },
        closePopup,
        updateCharCount,
      };
    }

    // ==================== SLASH COMMAND DISPATCHER ====================
    function postLocalSystem(channel, text) {
      if (channel === 'room' && ctx && typeof ctx.appendRoomSystemLine === 'function') {
        ctx.appendRoomSystemLine(text);
      } else if (ctx && typeof ctx.appendGlobalSystemLine === 'function') {
        ctx.appendGlobalSystemLine(text);
      }
    }

    function sendOrDisplayText(channel, text, extraPayload) {
      if (channel === 'room') {
        if (ctx && typeof ctx.sendRoomChatText === 'function') {
          ctx.sendRoomChatText(text);
        }
        return;
      }
      const self = getSelfInfo();
      if (self.authenticated && ctx && typeof ctx.sendWsFrame === 'function') {
        const payload = { t: 'say', text, ...(extraPayload || {}) };
        const pendingReply = !payload.emote ? peekActiveReply('global') : null;
        if (pendingReply) {
          payload.replyTo = pendingReply;
        }
        const ok = ctx.sendWsFrame(payload);
        if (ok) {
          if (pendingReply) clearActiveReply();
        } else {
          postLocalSystem('global', 'Chat is offline right now.');
        }
      } else if (ctx && typeof ctx.isWsConnected === 'function' && ctx.isWsConnected()) {
        postLocalSystem('global', 'Sign in with Discord to send messages.');
      } else {
        postLocalSystem('global', 'Chat is offline right now.');
      }
    }

    function handleComposerSubmit(channel, rawText) {
      const trimmed = String(rawText || '').trim();
      if (!trimmed) return true;

      const parsed = parseSlashCommand(trimmed);
      if (!parsed) {
        const cleanText = trimmed.startsWith('//') ? trimmed.slice(1) : trimmed;
        sendOrDisplayText(channel, cleanText);
        return true;
      }

      const self = getSelfInfo();
      const { cmd, args } = parsed;

      if (cmd === 'help') {
        const visible = getVisibleCommands(self.role);
        if (args) {
          const found = visible.find((c) => c.name === args.toLowerCase().replace(/^\/+/, ''));
          if (found) {
            postLocalSystem(channel, `${found.usage} \u2014 ${found.desc}`);
            return true;
          }
        }
        const list = visible.map((c) => `/${c.name}`).join(', ');
        postLocalSystem(channel, `Commands (${visible.length}): ${list}. Type / to browse with autocomplete.`);
        return true;
      }

      if (cmd === 'clear') {
        if (ctx && typeof ctx.clearChatFeed === 'function') ctx.clearChatFeed(channel);
        return true;
      }

      if (cmd === 'history') {
        const { target } = splitTargetAndRest(args);
        const name = target || self.name;
        if (!name) {
          postLocalSystem(channel, 'Usage: /history <player>');
          return true;
        }
        if (ctx && typeof ctx.openPlayerHistory === 'function') {
          ctx.openPlayerHistory(name);
        }
        return true;
      }

      if (cmd === 'who') {
        const players = ctx && typeof ctx.getOnlinePlayers === 'function' ? ctx.getOnlinePlayers() : [];
        if (!players.length) {
          postLocalSystem(channel, 'No online players listed right now.');
        } else {
          const names = players.slice(0, 25).map((p) => p.name).join(', ');
          const extra = players.length > 25 ? ` (+${players.length - 25} more)` : '';
          postLocalSystem(channel, `Online (${players.length}): ${names}${extra}`);
        }
        return true;
      }

      if (cmd === 'online') {
        const players = ctx && typeof ctx.getOnlinePlayers === 'function' ? ctx.getOnlinePlayers() : [];
        const live = ctx && typeof ctx.getLiveMatches === 'function' ? ctx.getLiveMatches() : [];
        const lobbies = ctx && typeof ctx.getPublicLobbies === 'function' ? ctx.getPublicLobbies() : [];
        postLocalSystem(
          channel,
          `Hub status: ${players.length} online \u00b7 ${lobbies.length} open lobbies \u00b7 ${live.length} live matches.`
        );
        return true;
      }

      if (cmd === 'roll') {
        const res = rollDiceSpec(args);
        if (res.error) {
          postLocalSystem(channel, res.error);
          return true;
        }
        if (channel === 'global' && self.authenticated && ctx && typeof ctx.sendWsFrame === 'function') {
          ctx.sendWsFrame({ t: 'say', text: res.text, emote: true });
        } else if (channel === 'room') {
          sendOrDisplayText('room', `* ${self.name} ${res.text}`);
        } else {
          postLocalSystem(channel, `${self.name} ${res.text}`);
        }
        return true;
      }

      if (cmd === 'flip') {
        const res = flipCoin();
        if (channel === 'global' && self.authenticated && ctx && typeof ctx.sendWsFrame === 'function') {
          ctx.sendWsFrame({ t: 'say', text: res.text, emote: true });
        } else if (channel === 'room') {
          sendOrDisplayText('room', `* ${self.name} ${res.text}`);
        } else {
          postLocalSystem(channel, `${self.name} ${res.text}`);
        }
        return true;
      }

      if (cmd === 'shrug') {
        const shrug = '\u00af\\_(\u30c4)_/\u00af';
        const out = args ? `${args} ${shrug}` : shrug;
        sendOrDisplayText(channel, out);
        return true;
      }

      if (cmd === 'me') {
        if (!args) {
          postLocalSystem(channel, 'Usage: /me <action>');
          return true;
        }
        if (channel === 'room') {
          sendOrDisplayText('room', `* ${args}`);
        } else {
          sendOrDisplayText('global', args, { emote: true });
        }
        return true;
      }

      if (cmd === 'w' || cmd === 'msg') {
        const { target, rest } = splitTargetAndRest(args);
        if (!target || !rest) {
          postLocalSystem(channel, `Usage: /${cmd} <player> <message>`);
          return true;
        }
        if (!self.authenticated) {
          postLocalSystem(channel, 'Sign in with Discord to send private whispers.');
          return true;
        }
        if (ctx && typeof ctx.sendWsFrame === 'function') {
          const ok = ctx.sendWsFrame({ t: 'whisper', to: target, text: rest });
          if (!ok) postLocalSystem(channel, 'Chat is offline right now.');
        }
        return true;
      }

      if (cmd === 'r') {
        if (!lastWhisperFrom) {
          postLocalSystem(channel, 'No recent whisper to reply to.');
          return true;
        }
        if (!args) {
          postLocalSystem(channel, `Usage: /r <message> (replying to ${lastWhisperFrom})`);
          return true;
        }
        if (!self.authenticated) {
          postLocalSystem(channel, 'Sign in with Discord to send private whispers.');
          return true;
        }
        if (ctx && typeof ctx.sendWsFrame === 'function') {
          ctx.sendWsFrame({ t: 'whisper', to: lastWhisperFrom, text: args });
        }
        return true;
      }

      if (cmd === 'ignore') {
        const { target } = splitTargetAndRest(args);
        if (!target) {
          postLocalSystem(channel, 'Usage: /ignore <player>');
          return true;
        }
        toggleIgnorePlayer(target, true);
        return true;
      }

      if (cmd === 'unignore') {
        const { target } = splitTargetAndRest(args);
        if (!target) {
          postLocalSystem(channel, 'Usage: /unignore <player>');
          return true;
        }
        toggleIgnorePlayer(target, false);
        return true;
      }

      if (cmd === 'ignored') {
        const list = Array.from(ignored);
        postLocalSystem(channel, list.length ? `Ignored players (${list.length}): ${list.join(', ')}` : 'You are not ignoring anyone.');
        return true;
      }

      if (cmd === 'invite') {
        const { target } = splitTargetAndRest(args);
        if (!target) {
          postLocalSystem(channel, 'Usage: /invite <player>');
          return true;
        }
        invitePlayerToLobby(target);
        return true;
      }

      if (cmd === 'host') {
        const mode = args.toLowerCase();
        const vis = mode === 'private' || mode === 'invite' ? 'invite' : 'public';
        if (ctx && typeof ctx.hostLobby === 'function') {
          ctx.hostLobby(vis);
        }
        return true;
      }

      if (cmd === 'join') {
        const code = args.split(/\s+/)[0] || '';
        if (!code) {
          postLocalSystem(channel, 'Usage: /join <room-code>');
          return true;
        }
        if (ctx && typeof ctx.joinRoom === 'function') {
          ctx.joinRoom(code, null);
        }
        return true;
      }

      if (cmd === 'theme') {
        const themes = (root.AntsThemes && Array.isArray(root.AntsThemes.THEMES)) ? root.AntsThemes.THEMES : [];
        const q = args.toLowerCase();
        if (!q || q === 'list') {
          postLocalSystem(channel, `Themes: ${themes.map((t) => t.id).join(', ')}`);
          return true;
        }
        const exact = themes.find((t) => t.id.toLowerCase() === q || t.name.toLowerCase() === q);
        const partial = exact || themes.find((t) => t.id.toLowerCase().includes(q) || t.name.toLowerCase().includes(q));
        if (!partial) {
          postLocalSystem(channel, `Theme "${args}" not found. Try /theme list.`);
          return true;
        }
        if (ctx && typeof ctx.switchTheme === 'function') {
          ctx.switchTheme(partial.id);
        }
        postLocalSystem(channel, `Switched theme to ${partial.name} (${partial.id}).`);
        return true;
      }

      // Mod/Admin commands — forward to hub WS (authorized server-side as well)
      const modSet = new Set(['mute', 'unmute', 'kick', 'announce', 'pin', 'unpin', 'mutes', 'rename', 'inspect', 'del']);
      const adminSet = new Set(['ban', 'unban', 'bans', 'noimages', 'images', 'bots']);
      if (modSet.has(cmd) || adminSet.has(cmd)) {
        const needed = adminSet.has(cmd) ? 3 : 2;
        if (roleRank(self.role) < needed) {
          postLocalSystem(channel, `/${cmd} requires ${adminSet.has(cmd) ? 'Admin' : 'Moderator'} permissions.`);
          return true;
        }
        sendHubSlash(trimmed);
        return true;
      }

      // Forward unknown slash commands to hub in global chat (or show helpful hint)
      if (channel === 'global' && self.authenticated) {
        sendHubSlash(trimmed);
      } else {
        postLocalSystem(channel, `Unknown command: /${cmd}. Type /help for available commands.`);
      }
      return true;
    }

    // ==================== RICH MESSAGE RENDERING ====================
    function openReactPicker(msgId, anchorBtn) {
      closeReactPicker();
      if (!Number.isInteger(msgId) || msgId <= 0) return;

      const picker = createEl('div', 'chat-react-picker');
      picker.setAttribute('role', 'toolbar');
      picker.setAttribute('aria-label', 'Add reaction');
      for (const emoji of ALLOWED_REACTIONS) {
        const iconName = emojiName(emoji);
        const label = `React with ${emojiLabel(emoji)}`;
        const btn = createEl('button', 'chat-react-opt');
        appendEmojiText(btn, emoji, { omitTitle: true });
        btn.type = 'button';
        btn.setAttribute('aria-label', label);
        bindReactTooltip(btn, iconName, label);
        btn.addEventListener('click', (ev) => {
          ev.stopPropagation();
          closeReactPicker();
          if (ctx && typeof ctx.toggleReaction === 'function') {
            ctx.toggleReaction(msgId, emoji);
          }
        });
        picker.appendChild(btn);
      }
      const talk = root.AntsChatTalk;
      if (talk && typeof talk.canReact === 'function' && talk.canReact()) {
        const moreBtn = createEl('button', 'chat-react-opt chat-react-more-btn', '+');
        moreBtn.type = 'button';
        moreBtn.setAttribute('aria-label', 'More emoji');
        bindReactTooltip(moreBtn, '', 'More emoji');
        moreBtn.addEventListener('click', (ev) => {
          ev.stopPropagation();
          closeReactPicker();
          // The one unified picker, in reaction mode: Unicode entries only (shortcode-only Ants Pack art is filtered out).
          unifiedReactOpen = talk.openReaction({
            anchor: anchorBtn,
            label: 'Add reaction',
            onPick: (ch) => {
              unifiedReactOpen = false;
              if (ctx && typeof ctx.toggleReaction === 'function') ctx.toggleReaction(msgId, ch);
            },
            onClose: () => { unifiedReactOpen = false; },
          });
        });
        picker.appendChild(moreBtn);
      }
      document.body.appendChild(picker);
      activeReactPickerEl = picker;

      const aRect = anchorBtn.getBoundingClientRect();
      const pRect = picker.getBoundingClientRect();
      const left = Math.max(8, Math.min(window.innerWidth - pRect.width - 8, aRect.right - pRect.width));
      const top = Math.max(8, aRect.top - pRect.height - 6);
      picker.style.left = `${Math.round(left)}px`;
      picker.style.top = `${Math.round(top)}px`;

      const onDocDown = (ev) => {
        if (activeReactPickerEl && !activeReactPickerEl.contains(ev.target)) {
          closeReactPicker();
          document.removeEventListener('mousedown', onDocDown, true);
        }
      };
      document.addEventListener('mousedown', onDocDown, true);
    }

    function decorateLobbyTile(tile, code, slot, isPrivate) {
      const snap = ctx && typeof ctx.getLobbySnapshot === 'function' ? ctx.getLobbySnapshot(code) : null;
      const titleEl = tile.querySelector('.chat-lobby-tile-title');
      const metaEl = tile.querySelector('.chat-lobby-tile-meta');
      const badgeEl = tile.querySelector('.chat-lobby-tile-badge');
      const labelNum = slot > 0 ? ` #${slot}` : '';
      const isMine = Boolean(snap && snap.isYourRoom);
      if (titleEl) {
        titleEl.textContent = isMine
          ? `Open Your Game${labelNum}`
          : (isPrivate ? `Join Private Game${labelNum}` : `Join Game${labelNum}`);
      }
      if (metaEl) {
        if (snap && snap.found) {
          const parts = [];
          if (snap.mapLabel) parts.push(snap.mapLabel);
          if (snap.size > 0) parts.push(`${snap.filled}/${snap.size} players`);
          if (snap.modeLabel) parts.push(snap.modeLabel);
          metaEl.textContent = parts.join(' \u00b7 ') || code;
        } else {
          metaEl.textContent = isPrivate ? 'Private invite link \u00b7 click to join' : `Lobby ${code} \u00b7 click to join`;
        }
      }
      if (badgeEl) {
        let bText = isPrivate ? 'PRIVATE' : 'JOIN';
        let bCls = 'chat-lobby-tile-badge';
        if (isMine) { bText = 'YOUR ROOM'; bCls += ' is-mine'; }
        else if (snap && snap.found) {
          bText = snap.badgeText || (snap.joinable ? 'OPEN' : 'FULL');
          if (snap.isStarting) bCls += ' is-starting';
          else if (snap.isFull) bCls += ' is-full';
          else if (snap.joinable) bCls += ' is-open';
        }
        badgeEl.className = bCls;
        badgeEl.textContent = bText;
      }
      tile.title = `Join ${code} in this window`;
    }

    function refreshLobbyTiles() {
      const tiles = document.querySelectorAll('.chat-lobby-tile[data-room-code]');
      tiles.forEach((tile) => {
        const code = tile.dataset.roomCode || '';
        const slot = parseInt(tile.dataset.roomSlot || '0', 10) || 0;
        const isPriv = tile.dataset.roomPrivate === '1';
        if (code) decorateLobbyTile(tile, code, slot, isPriv);
      });
    }

    function appendTokenizedText(container, text, knownNames, selfName) {
      const dc = ctx && typeof ctx.getDiscordChannels === 'function' ? ctx.getDiscordChannels() : null;
      const segs = tokenizeMessageText(text, knownNames, selfName, dc);
      for (const seg of segs) {
        if (seg.type === 'text') {
          appendEmojiText(container, seg.text);
        } else if (seg.type === 'discord-channel') {
          const pill = createEl('a', 'chat-channel-pill', seg.text);
          pill.href = seg.href;
          pill.target = '_blank';
          pill.rel = 'noopener noreferrer';
          pill.title = `Open #${seg.name} on Discord`;
          pill.addEventListener('click', (ev) => {
            if (ctx && typeof ctx.openExternalUrl === 'function') {
              ev.preventDefault();
              ev.stopPropagation();
              ctx.openExternalUrl(seg.href);
            }
          });
          container.appendChild(pill);
        } else if (seg.type === 'mention') {
          const pill = createEl('button', `chat-mention-pill${seg.isSelf ? ' is-self' : ''}`, seg.text);
          pill.type = 'button';
          pill.title = `Right-click for ${seg.name} options, click to mention`;
          pill.addEventListener('click', (ev) => {
            ev.stopPropagation();
            focusComposerWithText(`@${seg.name} `, false);
          });
          pill.addEventListener('contextmenu', (ev) => {
            ev.preventDefault();
            ev.stopPropagation();
            openPlayerMenu({ name: seg.name }, ev);
          });
          container.appendChild(pill);
        } else if (seg.type === 'lobby') {
          const tile = createEl('button', 'chat-lobby-tile');
          tile.type = 'button';
          tile.dataset.roomCode = seg.code;
          tile.dataset.roomSlot = String(seg.slot || 0);
          tile.dataset.roomPrivate = seg.isPrivate ? '1' : '0';
          const left = createEl('span', 'chat-lobby-tile-main');
          left.appendChild(createEl('span', 'chat-lobby-tile-title', seg.slot > 0 ? `Join Game #${seg.slot}` : 'Join Game Lobby'));
          left.appendChild(createEl('span', 'chat-lobby-tile-meta', seg.code));
          tile.appendChild(left);
          tile.appendChild(createEl('span', 'chat-lobby-tile-badge is-open', 'JOIN'));
          decorateLobbyTile(tile, seg.code, seg.slot || 0, seg.isPrivate);
          tile.addEventListener('click', (ev) => {
            ev.preventDefault();
            ev.stopPropagation();
            if (ctx && typeof ctx.joinRoom === 'function') ctx.joinRoom(seg.code, seg.slot || null);
          });
          container.appendChild(tile);
        } else if (seg.type === 'room') {
          const link = createEl('button', 'chat-room-link', seg.text);
          link.type = 'button';
          link.title = `Join public lobby ${seg.code}`;
          link.addEventListener('click', (ev) => {
            ev.stopPropagation();
            if (ctx && typeof ctx.joinRoom === 'function') ctx.joinRoom(seg.code, null);
          });
          container.appendChild(link);
        } else if (seg.type === 'match') {
          const link = createEl('button', 'chat-match-link', `Match #${seg.matchId.slice(0, 12)}`);
          link.type = 'button';
          link.title = `Open Match Stats (${seg.matchId})`;
          link.addEventListener('click', (ev) => {
            ev.stopPropagation();
            if (ctx && typeof ctx.openMatchById === 'function') ctx.openMatchById(seg.matchId);
          });
          container.appendChild(link);
        } else if (seg.type === 'url') {
          const a = createEl('a', 'chat-ext-link', seg.text);
          a.href = seg.href;
          a.target = '_blank';
          a.rel = 'noopener noreferrer';
          container.appendChild(a);
        }
      }
    }

    function flashMessageById(msgId) {
      const elNode = messageElementsById.get(msgId);
      const inDom = Boolean(
        elNode && (typeof document.contains === 'function' ? document.contains(elNode) : elNode.parentNode)
      );
      if (!inDom) {
        if (ctx && typeof ctx.showToast === 'function') {
          ctx.showToast('Original message is outside recent chat history.');
        }
        return false;
      }
      if (typeof elNode.scrollIntoView === 'function') {
        elNode.scrollIntoView({ behavior: 'smooth', block: 'center' });
      }
      elNode.classList.add('is-flash');
      if (elNode._antsFlashTimer) clearTimeout(elNode._antsFlashTimer);
      elNode._antsFlashTimer = setTimeout(() => {
        elNode._antsFlashTimer = null;
        elNode.classList.remove('is-flash');
      }, 1100);
      return true;
    }

    function renderMessageRow(line, prevLine, opts) {
      const channel = (opts && opts.channel) || 'global';
      const self = getSelfInfo();
      const selfName = self.name || '';
      const isSys = line.kind === 'sys' || line.sys === true;
      const isWhisper = Boolean(line.whisper);
      const isEmote = Boolean(line.emote);
      const authorName = String(line.author || 'System');

      // Filter ignored players (never hide system lines or own messages)
      if (!isSys && authorName.toLowerCase() !== selfName.toLowerCase() && isPlayerIgnored(authorName, ignored)) {
        return null;
      }

      const readyNotice = isSys && channel === 'room' && /^@.+, click Ready Up, please\.$/.test(line.text);
      const names = (opts && opts.knownNames) || [];
      // Ready notices omit guest decorations, including on multi-word names.
      const knownNames = readyNotice ? names.map(stripNameDecorations) : names;
      const mentionName = readyNotice ? stripNameDecorations(selfName) : selfName;
      const mentionsSelf = readyNotice
        ? tokenizeMessageText(line.text, knownNames, mentionName).some((seg) => seg.isSelf)
        : !isSys && textMentionsUser(line.text, selfName);

      // Consecutive same-author grouping
      const prevSameAuthor = Boolean(
        prevLine &&
        !isSys &&
        !isWhisper &&
        !isEmote &&
        !line.replyTo &&
        !prevLine.sys &&
        prevLine.kind !== 'sys' &&
        !prevLine.whisper &&
        !prevLine.emote &&
        String(prevLine.author || '').toLowerCase() === authorName.toLowerCase() &&
        String(prevLine.tag || '') === String(line.tag || '') &&
        typeof line.tsMs === 'number' &&
        typeof prevLine.tsMs === 'number' &&
        line.tsMs - prevLine.tsMs <= GROUP_WINDOW_MS
      );

      const classes = ['chat-line', 'chat-line-rich'];
      if (prevSameAuthor) classes.push('is-grouped');
      if (mentionsSelf) classes.push('is-mention');
      if (isWhisper) classes.push('is-whisper');
      if (isEmote) classes.push('is-emote');
      if (isSys) classes.push('is-sys');

      const row = createEl('div', classes.join(' '));
      if (Number.isInteger(line.id) && line.id > 0) {
        row.dataset.msgId = String(line.id);
        messageElementsById.set(line.id, row);
      }

      row.addEventListener('contextmenu', (ev) => {
        if (ev && ev.target && typeof ev.target.closest === 'function' && ev.target.closest('input, textarea, [contenteditable="true"]')) {
          return;
        }
        ev.preventDefault();
        ev.stopPropagation();
        openMessageMenu(line, { channel }, ev);
      });

      const bodyWrap = createEl('div', 'chat-line-content');

      // Reply quote header
      if (line.replyTo && line.replyTo.author) {
        const quote = createEl('button', 'chat-reply-quote');
        quote.type = 'button';
        quote.appendChild(createEl('span', 'chat-reply-quote-arrow', '\u21b3'));
        quote.appendChild(createEl('span', 'chat-reply-quote-author', line.replyTo.author));
        if (line.replyTo.text) {
          const quoteText = createEl('span', 'chat-reply-quote-text');
          appendEmojiText(quoteText, line.replyTo.text, { omitTitle: true });
          quote.appendChild(quoteText);
        }
        quote.addEventListener('click', (ev) => {
          ev.stopPropagation();
          if (line.replyTo.id) flashMessageById(line.replyTo.id);
        });
        bodyWrap.appendChild(quote);
      }

      // Main line row
      const mainLine = createEl('div', 'chat-line-main');
      const tsEl = createEl('span', 'chat-ts', line.ts || '');
      mainLine.appendChild(tsEl);

      if (isWhisper) {
        const isOutgoing = Boolean(selfName && String(line.from || '').toLowerCase() === selfName.toLowerCase());
        const peerName = isOutgoing ? (line.to || 'Player') : (line.from || authorName);
        const badge = createEl('span', 'chat-whisper-tag', isOutgoing ? `To ${peerName}` : `From ${peerName}`);
        badge.title = 'Private whisper (right-click for player options)';
        badge.addEventListener('click', (ev) => {
          ev.stopPropagation();
          focusComposerWithText(`/w ${formatPlayerTarget(peerName)} `, true);
        });
        badge.addEventListener('contextmenu', (ev) => {
          ev.preventDefault();
          ev.stopPropagation();
          openPlayerMenu({ name: peerName }, ev);
        });
        mainLine.appendChild(badge);

        const msgText = createEl('span', 'chat-text');
        appendTokenizedText(msgText, line.text, knownNames, selfName);
        if (!line.inviteCode && isJumboEmojiMessage(line.text)) {
          msgText.classList.add('is-jumbo-emoji');
          mainLine.classList.add('has-jumbo-emoji');
        }
        if (line.inviteCode && !isOutgoing) {
          const joinBtn = createEl('button', 'chat-invite-join-btn', 'Join Lobby');
          joinBtn.type = 'button';
          joinBtn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            if (ctx && typeof ctx.joinRoom === 'function') ctx.joinRoom(line.inviteCode, null);
          });
          msgText.appendChild(document.createTextNode(' '));
          msgText.appendChild(joinBtn);
        }
        mainLine.appendChild(msgText);
      } else if (isEmote) {
        const mentionAuthor = stripNameDecorations(authorName) || authorName;
        const emoteText = createEl('span', 'chat-text chat-emote-body');
        const actorBtn = createEl('button', `chat-author-btn ${line.kind || ''}`.trim());
        actorBtn.appendChild(document.createTextNode('* '));
        appendFormattedAuthor(actorBtn, authorName, line.tag || '');
        actorBtn.type = 'button';
        actorBtn.addEventListener('contextmenu', (ev) => {
          ev.preventDefault();
          ev.stopPropagation();
          openPlayerMenu({ name: authorName, tag: line.tag || '', role: line.role, mod: Boolean(line.mod), k: line.k || '', lineId: line.id, username: line.u || '' }, ev);
        });
        actorBtn.addEventListener('click', (ev) => {
          ev.stopPropagation();
          focusComposerWithText(`@${mentionAuthor} `, false);
        });
        emoteText.appendChild(actorBtn);
        emoteText.appendChild(document.createTextNode(' '));
        appendTokenizedText(emoteText, line.text, knownNames, selfName);
        mainLine.appendChild(emoteText);
      } else {
        if (isSys) {
          mainLine.appendChild(createEl('span', `chat-author ${line.kind || 'sys'}`.trim(), authorName));
        } else {
          const mentionAuthor = stripNameDecorations(authorName) || authorName;
          const authorBtn = createEl('button', `chat-author chat-author-btn ${line.kind || ''}`.trim());
          appendFormattedAuthor(authorBtn, authorName, line.tag || '');
          authorBtn.type = 'button';
          authorBtn.title = `Click to @mention ${mentionAuthor} \u00b7 Right-click for options`;
          authorBtn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            focusComposerWithText(`@${mentionAuthor} `, false);
          });
          authorBtn.addEventListener('contextmenu', (ev) => {
            ev.preventDefault();
            ev.stopPropagation();
            openPlayerMenu({ name: authorName, tag: line.tag || '', role: line.role, mod: Boolean(line.mod), k: line.k || '', lineId: line.id, username: line.u || '' }, ev);
          });
          authorBtn.addEventListener('keydown', (ev) => {
            if ((ev.shiftKey && ev.key === 'F10') || ev.key === 'ContextMenu') {
              ev.preventDefault();
              openPlayerMenu({ name: authorName, tag: line.tag || '', role: line.role, mod: Boolean(line.mod), k: line.k || '', lineId: line.id, username: line.u || '' }, authorBtn);
            }
          });
          mainLine.appendChild(authorBtn);

          if (!isAdminRole(line.role) && (isModRole(line.role) || line.mod)) {
            mainLine.appendChild(createEl('span', 'role-badge mod', 'MOD'));
          }
        }
        if (line.text) {
          const msgText = createEl('span', 'chat-text');
          appendTokenizedText(msgText, line.text, knownNames, mentionName);
          if (!isSys && isJumboEmojiMessage(line.text)) {
            msgText.classList.add('is-jumbo-emoji');
            mainLine.classList.add('has-jumbo-emoji');
          }
          mainLine.appendChild(msgText);
        }
      }

      bodyWrap.appendChild(mainLine);

      // Attached chat image thumbnail (strictly validated in chat_images.js)
      if (channel === 'global' && line.img && ctx && typeof ctx.renderMessageImage === 'function') {
        const imgNode = ctx.renderMessageImage(line, { channel });
        if (imgNode) bodyWrap.appendChild(imgNode);
      }

      // Reactions row
      const reactionsObj = line.reactions && typeof line.reactions === 'object' ? line.reactions : null;
      if (reactionsObj && Object.keys(reactionsObj).length > 0 && Number.isInteger(line.id) && line.id > 0) {
        const reactRow = createEl('div', 'chat-reactions-row');
        for (const [emoji, users] of Object.entries(reactionsObj)) {
          if (!Array.isArray(users) || users.length === 0) continue;
          const isMine = Boolean(selfName && users.some((u) => String(u).toLowerCase() === selfName.toLowerCase()));
          const iconName = emojiName(emoji);
          const pillLabel = `${users.join(', ')} reacted with ${emojiLabel(emoji)}`;
          const pill = createEl('button', `chat-react-pill${isMine ? ' is-mine' : ''}`);
          pill.type = 'button';
          pill.setAttribute('aria-label', pillLabel);
          bindReactTooltip(pill, iconName, pillLabel);
          const icon = createEl('span', 'chat-react-emoji');
          appendEmojiText(icon, emoji, { omitTitle: true });
          pill.appendChild(icon);
          pill.appendChild(createEl('span', 'chat-react-count', String(users.length)));
          pill.addEventListener('click', (ev) => {
            ev.stopPropagation();
            hideReactTooltip();
            if (ctx && typeof ctx.toggleReaction === 'function') {
              ctx.toggleReaction(line.id, emoji);
            }
          });
          reactRow.appendChild(pill);
        }
        if (reactRow.firstChild) bodyWrap.appendChild(reactRow);
      }

      row.appendChild(bodyWrap);

      // Hover action bar for non-system lines
      if (!isSys) {
        const actions = createEl('div', 'chat-msg-actions');
        if (channel === 'global' && !isWhisper && Number.isInteger(line.id) && line.id > 0) {
          const replyBtn = createEl('button', 'chat-msg-act-btn', '\u21a9');
          replyBtn.type = 'button';
          replyBtn.title = `Reply to ${authorName}`;
          replyBtn.setAttribute('aria-label', `Reply to ${authorName}`);
          replyBtn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            closeOpenActionsRow();
            setActiveReply(line, channel);
          });
          actions.appendChild(replyBtn);

          const reactBtn = createEl('button', 'chat-msg-act-btn', '\u263a');
          reactBtn.type = 'button';
          reactBtn.title = 'Add reaction';
          reactBtn.setAttribute('aria-label', 'Add reaction');
          reactBtn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            closeOpenActionsRow();
            openReactPicker(line.id, reactBtn);
          });
          actions.appendChild(reactBtn);

          if (line.img && ctx && typeof ctx.getImageDeleteMode === 'function' && ctx.getImageDeleteMode(line)) {
            const delImgBtn = createEl('button', 'chat-msg-act-btn is-danger', '\u2715');
            delImgBtn.type = 'button';
            delImgBtn.title = 'Delete image';
            delImgBtn.setAttribute('aria-label', 'Delete image');
            delImgBtn.addEventListener('click', (ev) => {
              ev.stopPropagation();
              closeOpenActionsRow();
              if (typeof ctx.requestDeleteImage === 'function') {
                ctx.requestDeleteImage(line, delImgBtn);
              }
            });
            actions.appendChild(delImgBtn);
          } else if (canDeleteChatMessage(line, self)) {
            const delMsgBtn = createEl('button', 'chat-msg-act-btn chat-msg-del-btn is-danger', '\u2715');
            delMsgBtn.type = 'button';
            delMsgBtn.title = 'Delete message';
            delMsgBtn.setAttribute('aria-label', 'Delete message');
            delMsgBtn.dataset.action = 'delete-message';
            delMsgBtn.dataset.msgId = String(line.id);
            delMsgBtn.dataset.deleteState = 'idle';
            delMsgBtn.addEventListener('click', (ev) => {
              ev.stopPropagation();
              if (delMsgBtn.disabled) return;
              if (delMsgBtn.dataset.deleteState !== 'confirm') {
                armDeleteConfirm(line.id, delMsgBtn, row);
                return;
              }
              disarmDeleteConfirm();
              delMsgBtn.disabled = true;
              delMsgBtn.dataset.deleteState = 'pending';
              delMsgBtn.textContent = '\u2026';
              closeOpenActionsRow();
              const sent = ctx && typeof ctx.requestDeleteMessage === 'function'
                ? ctx.requestDeleteMessage(line, delMsgBtn)
                : sendHubSlash(`/del ${line.id}`);
              if (sent === false) {
                delMsgBtn.disabled = false;
                delMsgBtn.dataset.deleteState = 'idle';
                delMsgBtn.textContent = '\u2715';
              }
            });
            actions.appendChild(delMsgBtn);
          }
        }

        const targetForMenu = isWhisper
          ? (selfName && String(line.from || '').toLowerCase() === selfName.toLowerCase() ? line.to : line.from) || authorName
          : authorName;
        const moreBtn = createEl('button', 'chat-msg-act-btn', '\u22ef');
        moreBtn.type = 'button';
        moreBtn.title = `Player options for ${targetForMenu}`;
        moreBtn.setAttribute('aria-label', `Player options for ${targetForMenu}`);
        moreBtn.addEventListener('click', (ev) => {
          ev.stopPropagation();
          closeOpenActionsRow();
          openPlayerMenu(
            {
              name: targetForMenu,
              role: line.role,
              ...(isWhisper ? {} : { mod: Boolean(line.mod), k: line.k || '', lineId: line.id, username: line.u || '' }),
            },
            moreBtn
          );
        });
        actions.appendChild(moreBtn);
        row.appendChild(actions);
        attachLongPressActions(row);
      }

      return row;
    }

    // ==================== SCROLL-UP JUMP BUTTON ====================
    function isFeedNearBottom(feed) {
      if (!feed) return true;
      return feed.scrollHeight - feed.scrollTop - feed.clientHeight <= 42;
    }

    function bindFeedScroll(feed, jumpBtn) {
      if (!feed) return;
      const st = { pinned: true, unseen: 0, jumpBtn: jumpBtn || null };
      feedScrollState.set(feed, st);

      const updateBtn = () => {
        if (!st.jumpBtn) return;
        if (st.pinned) {
          st.jumpBtn.classList.add('hidden');
        } else if (st.unseen > 0) {
          st.jumpBtn.textContent = st.unseen === 1 ? '\u2193 1 new message' : `\u2193 ${st.unseen} new messages`;
          st.jumpBtn.classList.remove('hidden');
        } else {
          st.jumpBtn.textContent = '\u2193 Jump to latest';
          st.jumpBtn.classList.remove('hidden');
        }
      };

      feed.addEventListener('scroll', () => {
        hideReactTooltip();
        closeOpenActionsRow();
        const near = isFeedNearBottom(feed);
        st.pinned = near;
        if (near) st.unseen = 0;
        updateBtn();
      });

      if (jumpBtn) {
        jumpBtn.addEventListener('click', () => {
          st.pinned = true;
          st.unseen = 0;
          feed.scrollTop = feed.scrollHeight;
          updateBtn();
        });
      }
    }

    function scrollFeedToBottom(feed) {
      if (!feed) return;
      const st = feedScrollState.get(feed);
      if (st) {
        st.pinned = true;
        st.unseen = 0;
        if (st.jumpBtn) st.jumpBtn.classList.add('hidden');
      }
      feed.scrollTop = feed.scrollHeight;
    }

    function afterFeedRendered(feed, hadNewMessage) {
      hideReactTooltip();
      if (!feed) return;
      const st = feedScrollState.get(feed);
      if (!st) {
        feed.scrollTop = feed.scrollHeight;
        return;
      }
      if (st.pinned) {
        feed.scrollTop = feed.scrollHeight;
        st.unseen = 0;
        if (st.jumpBtn) st.jumpBtn.classList.add('hidden');
      } else {
        if (hadNewMessage) st.unseen++;
        if (st.jumpBtn) {
          st.jumpBtn.textContent = st.unseen > 0
            ? (st.unseen === 1 ? '\u2193 1 new message' : `\u2193 ${st.unseen} new messages`)
            : '\u2193 Jump to latest';
          st.jumpBtn.classList.remove('hidden');
        }
      }
    }

    const attentionNotifier = createAttentionNotifier({
      isElectron: Boolean(ctx && ctx.isElectron),
      requestDesktopAttention: ctx && typeof ctx.requestDesktopAttention === 'function' ? ctx.requestDesktopAttention : null,
    });

    function notifyAttention(kind, customLabel) {
      return attentionNotifier.notify(kind, customLabel);
    }

    function noteIncomingWhisper(fromName, opts) {
      const self = getSelfInfo();
      if (fromName && (!self.name || fromName.toLowerCase() !== self.name.toLowerCase())) {
        lastWhisperFrom = fromName;
        const isInvite = Boolean(opts && opts.inviteCode);
        playNotificationChime(isInvite ? 'invite' : 'whisper');
        notifyAttention(isInvite ? 'invite' : 'whisper', isInvite ? `Lobby Invite from ${fromName}` : `Whisper from ${fromName}`);
      }
    }

    function noteIncomingLine(line) {
      const self = getSelfInfo();
      if (!line || line.sys || line.kind === 'sys') return;
      if (self.name && String(line.author || '').toLowerCase() === self.name.toLowerCase()) return;
      if (isPlayerIgnored(line.author, ignored)) return;
      if (textMentionsUser(line.text, self.name)) {
        playNotificationChime('mention');
        notifyAttention('mention', `@Mention from ${line.author || 'Player'}`);
      } else {
        notifyAttention('lobby_chat', `Lobby Chat · ${line.author || 'Player'}`);
      }
    }

    function onLineDeleted(msgId) {
      if (Number.isInteger(msgId) && msgId > 0) {
        messageElementsById.delete(msgId);
        if (activeReply && activeReply.id === msgId) {
          clearActiveReply();
        }
        if (armedDelete && armedDelete.msgId === msgId) {
          disarmDeleteConfirm();
        }
      }
    }

    function getKnownNamesSnapshot() {
      return gatherPlayerCandidates().map((c) => c.name);
    }

    return {
      openPlayerMenu,
      openMessageMenu,
      closePlayerMenu,
      attachComposer,
      handleComposerSubmit,
      renderMessageRow,
      bindFeedScroll,
      afterFeedRendered,
      scrollFeedToBottom,
      refreshLobbyTiles,
      playJoinChime: () => playNotificationChime('join'),
      playLeaveChime: () => playNotificationChime('leave'),
      playLobbyChatChime: (opts) => playNotificationChime('lobby_chat', opts),
      playAllReadyChime: () => playNotificationChime('all_ready'),
      playInviteChime: () => playNotificationChime('invite'),
      notifyAttention,
      clearAttention: () => attentionNotifier.clear(),
      playStartChime: () => playNotificationChime('start'),
      previewUiAudio: (volumePercent, packOverride) => playNotificationChime('join', { preview: true, volumeOverride: volumePercent, packOverride }),
      setActiveReply,
      peekActiveReply,
      clearActiveReply,
      syncReplyBar: renderReplyBar,
      flashMessageById,
      onLineDeleted,
      noteIncomingWhisper,
      noteIncomingLine,
      getKnownNamesSnapshot,
      isPlayerIgnored: (name) => isPlayerIgnored(name, ignored),
      getIgnoredList: () => Array.from(ignored),
      getLastWhisperFrom: () => lastWhisperFrom,
    };
  }

  return {
    ALLOWED_REACTIONS,
    emojiNames, emojiUnicode, emojiName, emojiLabel, emojiKeywords, appendEmojiText, replaceUnicodeEmojisWithShortcodes, isJumboEmojiMessage, bindEmojiMotion,
    COMMANDS,
    IGNORED_STORAGE_KEY,
    isAdminRole,
    isModRole,
    roleRank,
    canDeleteChatMessage,
    getVisibleCommands,
    filterCommands,
    parseSlashCommand,
    splitTargetAndRest,
    formatPlayerTarget,
    rollDiceSpec,
    flipCoin,
    detectAutocompleteContext,
    matchMentionCandidates,
    formatClientPlatform,
    normalizeDiscordChannels,
    matchChannelCandidates,
    tokenizeMessageText,
    textMentionsUser,
    loadIgnoredPlayers,
    saveIgnoredPlayers,
    isPlayerIgnored,
    buildPlayerContextActions,
    buildMessageContextActions,
    resolveModerationTargetToken,
    DEFAULT_UI_AUDIO_VOLUME,
    SOUND_COOLDOWN_MS,
    ATTENTION_LABELS,
    normalizeUiAudioVolume,
    resolveSoundProfile,
    shouldPlayLobbySound,
    createAttentionNotifier,
    createChatPlusController,
  };
});

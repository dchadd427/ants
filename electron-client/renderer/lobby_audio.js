(function (root) {
  'use strict';

  const storageKey = 'ants_chat_sound_pack_v1';
  const packs = {
    classic: { wave: 'sine', pitch: 1, partial: 2.01, mix: 0.24, attack: 0.012, hold: 0.105, gain: 1 },
    tactical: { wave: 'triangle', pitch: 1.22, partial: 2, mix: 0.16, attack: 0.005, hold: 0.075, gain: 1 },
    retro: { wave: 'sine', pitch: 0.8, partial: 4, mix: 0.35, attack: 0.004, hold: 0.065, gain: 0.95 },
    soft: { wave: 'sine', pitch: 0.75, partial: 1.5, mix: 0.14, attack: 0.035, hold: 0.14, gain: 0.62 },
    muted: null,
  };
  const cues = {
    join:      { notes: [523.25, 659.25], duration: 0.53, gain: 0.4 },
    leave:     { notes: [493.88, 392], duration: 0.48, gain: 0.35 },
    lobby_chat: { notes: [620], duration: 0.32, gain: 0.3 },
    all_ready: { notes: [523.25, 659.25, 784], duration: 0.65, gain: 0.46 },
    start:     { notes: [392, 587.33, 784], duration: 0.65, gain: 0.46 },
    invite:    { notes: [587.33, 880], duration: 0.56, gain: 0.43 },
    mention:   { notes: [740, 988], duration: 0.47, gain: 0.4 },
    whisper:   { notes: [659.25, 554.37], duration: 0.46, gain: 0.4 },
  };

  function normalizePack(id) {
    return typeof id === 'string' && Object.hasOwn(packs, id) ? id : 'classic';
  }

  function profile(kind, volume, pack) {
    const voice = packs[normalizePack(pack)];
    const level = Number.isFinite(Number(volume)) ? Math.min(100, Math.round(Number(volume))) : 70;
    if (!voice || level <= 0) return null;
    // Direct messages use the whisper voice.
    const cue = Object.hasOwn(cues, kind) ? cues[kind] : cues.whisper;
    const notes = cue.notes.map(hz => hz * voice.pitch);
    return { ...voice, notes, f1: notes[0], f2: notes[1] || notes[0],
      duration: cue.duration, peakGain: cue.gain * voice.gain * level / 100 };
  }

  // Speaker calibration: 70% now drives the limiter like the old 12.6%.
  const MASTER_GAIN = 0.18;
  // Scale the mix down before shaping so overlapping cues have 8x input headroom.
  // Restore unity gain near zero and smoothly limit the summed signal below full scale.
  const outputs = new WeakMap();
  function output(ctx) {
    if (outputs.has(ctx)) return outputs.get(ctx);
    const bus = ctx.createGain();
    bus.gain.value = MASTER_GAIN / 8;
    const limiter = ctx.createWaveShaper();
    limiter.curve = Float32Array.from({ length: 4097 }, (_, i) =>
      0.94 * Math.tanh((i / 2048 - 1) * 8 / 0.94));
    bus.connect(limiter);
    limiter.connect(ctx.destination);
    outputs.set(ctx, bus);
    return bus;
  }

  function play(ctx, sound) {
    const bus = output(ctx);
    const now = ctx.currentTime;
    sound.notes.forEach((hz, index) => {
      const start = now + index * 0.115;
      const end = now + sound.duration - (sound.notes.length - 1 - index) * 0.07;
      function tone(frequency, wave, peak, stop) {
        const osc = ctx.createOscillator();
        const amp = ctx.createGain();
        osc.type = wave;
        osc.frequency.setValueAtTime(frequency, start);
        amp.gain.setValueAtTime(0.0001, start);
        amp.gain.exponentialRampToValueAtTime(peak, start + sound.attack);
        amp.gain.exponentialRampToValueAtTime(peak * 0.8, start + sound.hold);
        amp.gain.exponentialRampToValueAtTime(peak * 0.18, start + (stop - start) * 0.78);
        amp.gain.exponentialRampToValueAtTime(0.0001, stop);
        osc.connect(amp);
        amp.connect(bus);
        osc.start(start);
        osc.stop(stop);
      }
      tone(hz, sound.wave, sound.peakGain, end);
      tone(hz * sound.partial, 'sine', sound.peakGain * sound.mix, end - 0.06);
    });
  }

  const api = { storageKey, normalizePack, profile, play };
  if (typeof module === 'object' && module.exports) module.exports = api;
  else root.AntsLobbyAudio = api;
})(globalThis);

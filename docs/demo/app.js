'use strict';
/* Demo UI: control octave C2-B2 (36-47) selects the scale, trigger zone
 * C3-B5 (48-83) stacks the chord. The chord engine is ported from
 * src/chord_engine.cpp via engine.js; synth presets, velocity, strum and
 * the arpeggiator are presentation-layer only. The demo pre-selects
 * C major 6th (6dim) and offers a scale picker as demo-only conveniences
 * — the real plugin has neither a default scale nor a picker. */
(function () {
  const E = window.BhlEngine, Arp = window.BhlArp;
  const CONTROL_ROOT = 36;      // C2, plugin default
  const TRIGGER_START = 48;     // C3, plugin default
  const FIRST = CONTROL_ROOT, LAST = 83; // B5
  const WHITE = [0, 2, 4, 5, 7, 9, 11];
  const KEYMAP = {}; // computer key -> midi
  'awsedftgyhuj'.split('').forEach((k, i) => { KEYMAP[k] = CONTROL_ROOT + i; });
  // Number row: white keys C D E F G A B C of the trigger zone.
  [48, 50, 52, 53, 55, 57, 59, 60].forEach((m, i) => { KEYMAP['12345678'[i]] = m; });

  const $ = (s) => document.querySelector(s);
  const kb = $('#keyboard'), scrollEl = $('#keyboard-scroll'), statusEl = $('#status'), scaleNotesEl = $('#scale-notes'),
        chordEl = $('#chord'), hintEl = $('#hint'), zoneLegend = $('#zone-legend');

  let voicing = E.Voicing.Close;
  // Borrow per voice, labelled from the top (BorrowSettings in chord_engine.h).
  // Applied at trigger time, before the trigger check — like the plugin.
  // Borrow revert-on-release (buildOverrideChord) is NOT ported: releasing
  // the trigger just stops the chord; a borrowed chord is never reverted
  // by pressing an un-borrowed note.
  let borrow = { top: E.BorrowDir.None, second: E.BorrowDir.None, third: E.BorrowDir.None, fourth: E.BorrowDir.None };
  let preset = 'pluck'; // pluck | pad | bell | keys
  let arpOn = false, arpBpm = 96, arpPattern = 'up';
  let baseSelection = { family: E.ScaleFamily.Major6, keyPc: 0 }; // demo default: C 6dim
  let selection = baseSelection;
  let heldControl = new Set(); // midi numbers held in the control octave
  let lastAction = 'Just hit the trigger zone — C major 6th (6dim) is pre-selected.';

  /* ---- audio: shared bus -> dry + generated-impulse reverb + feedback delay ---- */
  let ctx = null, master = null, bus = null;
  function makeImpulse(seconds, decay) {
    const rate = ctx.sampleRate, len = Math.floor(rate * seconds);
    const impulse = ctx.createBuffer(2, len, rate);
    for (let ch = 0; ch < 2; ch++) {
      const d = impulse.getChannelData(ch);
      for (let i = 0; i < len; i++) d[i] = (Math.random() * 2 - 1) * Math.pow(1 - i / len, decay);
    }
    return impulse;
  }
  function audio() {
    if (!ctx) {
      ctx = new (window.AudioContext || window.webkitAudioContext)();
      master = ctx.createGain(); master.gain.value = 0.5; master.connect(ctx.destination);
      bus = ctx.createGain(); bus.connect(master);
      // Feedback delay (shared by all presets, Bell in particular).
      const delay = ctx.createDelay(1.5); delay.delayTime.value = 0.375;
      const fb = ctx.createGain(); fb.gain.value = 0.35;
      const wet = ctx.createGain(); wet.gain.value = 0.18;
      bus.connect(delay); delay.connect(fb); fb.connect(delay); delay.connect(wet); wet.connect(master);
      // Lightweight generated-impulse reverb.
      const verb = ctx.createConvolver(); verb.buffer = makeImpulse(1.8, 2.6);
      const vwet = ctx.createGain(); vwet.gain.value = 0.15;
      bus.connect(verb); verb.connect(vwet); vwet.connect(master);
    }
    if (ctx.state === 'suspended') ctx.resume();
    return ctx;
  }
  const freq = (midi) => 440 * Math.pow(2, (midi - 69) / 12);

  // One voice: returns { oscs, gain, stop(releaseSec) }.
  function startVoice(midi, velocity = 0.8, delaySec = 0) {
    const c = audio(), t = c.currentTime + delaySec, f = freq(midi);
    const oscs = [], gain = c.createGain();
    const mk = (type, ratio, amp) => {
      const o = c.createOscillator(); o.type = type; o.frequency.value = f * ratio;
      const g = c.createGain(); g.gain.value = amp; o.connect(g); g.connect(gain);
      oscs.push(o); return o;
    };
    const peak = Math.max(0.05, Math.min(1, velocity));
    if (preset === 'pad') {
      gain.connect(bus);
      mk('sine', 1, 0.6); mk('triangle', 1, 0.35); mk('sine', 2, 0.12);
      gain.gain.setValueAtTime(0, t);
      gain.gain.linearRampToValueAtTime(peak * 0.45, t + 0.25); // slow attack, sustained
      oscs.forEach((o) => o.start(t));
      return { oscs, gain, releaseSec: 0.6, startedAt: t };
    }
    if (preset === 'bell') {
      gain.connect(bus);
      mk('sine', 1, 1); mk('sine', 2.76, 0.4); mk('sine', 5.4, 0.15);
      gain.gain.setValueAtTime(0, t);
      gain.gain.linearRampToValueAtTime(peak, t + 0.005);
      gain.gain.exponentialRampToValueAtTime(0.001, t + 1.2);
      oscs.forEach((o) => o.start(t)); oscs.forEach((o) => o.stop(t + 1.35));
      return { oscs, gain, releaseSec: 0.05, startedAt: t };
    }
    const filter = c.createBiquadFilter(); filter.type = 'lowpass'; filter.Q.value = 0.7;
    gain.connect(filter); filter.connect(bus);
    if (preset === 'keys') {
      mk('triangle', 1, 0.9);
      filter.frequency.setValueAtTime(2000 + velocity * 3000, t);
      filter.frequency.exponentialRampToValueAtTime(900, t + 0.15);
      gain.gain.setValueAtTime(0, t);
      gain.gain.linearRampToValueAtTime(peak * 0.85, t + 0.01);
      gain.gain.setTargetAtTime(peak * 0.45, t + 0.01, 0.06); // gentle envelope
      oscs.forEach((o) => o.start(t));
      return { oscs, gain, releaseSec: 0.12, startedAt: t };
    }
    // pluck (default): fast decay, short filter envelope.
    mk('triangle', 1, 1); mk('sine', 2, 0.3);
    filter.frequency.setValueAtTime(1200 + velocity * 5200, t);
    filter.frequency.exponentialRampToValueAtTime(400, t + 0.18);
    gain.gain.setValueAtTime(0, t);
    gain.gain.linearRampToValueAtTime(peak * 0.9, t + 0.004);
    gain.gain.exponentialRampToValueAtTime(0.001, t + 0.45);
    oscs.forEach((o) => o.start(t)); oscs.forEach((o) => o.stop(t + 0.55));
    return { oscs, gain, releaseSec: 0.04, startedAt: t };
  }

  // Non-arp triggers, keyed by the pressed key: held voices that release
  // stops. Arpeggiate passes do NOT live here — see `passes` below.
  const triggers = new Map();
  function triggerState(triggerKey) {
    let s = triggers.get(triggerKey);
    if (!s) { s = { voices: new Set() }; triggers.set(triggerKey, s); }
    return s;
  }
  // Independent one-shot arpeggiate passes. Every press starts a new pass
  // with its own timer chain and current voice, so passes overlap freely
  // (same key or different keys) and finishing one never touches another.
  // Release never cancels a pass; passes remove themselves when done.
  const passes = new Set();
  function stopVoice(v) {
    if (!ctx) return;
    const t = ctx.currentTime;
    v.gain.gain.cancelScheduledValues(t);
    v.gain.gain.setTargetAtTime(0, t, Math.max(0.01, (v.releaseSec || 0.05) / 3));
    v.oscs.forEach((o) => { try { o.stop(t + Math.max(0.15, v.releaseSec || 0.05)); } catch (_) {} });
  }
  function stopTrigger(triggerKey) {
    const s = triggers.get(triggerKey); if (!s) return;
    s.voices.forEach(stopVoice); s.voices.clear();
    triggers.delete(triggerKey);
  }
  function stopAllPasses() {
    passes.forEach((p) => { if (p.timer) clearTimeout(p.timer); if (p.voice) stopVoice(p.voice); });
    passes.clear();
  }
  // startVoice connects every voice into `bus` (pad/bell directly,
  // pluck/keys through their filter); registerVoice only tracks it.
  function registerVoice(v, triggerKey) { triggerState(triggerKey).voices.add(v); }

  /* ---- keyboard ----
     Keys are absolutely positioned by white-key index (see layoutKeyboard),
     so the track can be wider than the viewport on mobile and scroll
     horizontally instead of shrinking keys below usable size. */
  const keyEls = new Map();
  const pointerMidi = new Map(); // pointerId -> midi currently held by that pointer
  const pointerVelocity = new Map(); // pointerId -> velocity captured at pointerdown
  let whiteW = 48;
  const whiteCount = (() => { let n = 0; for (let m = FIRST; m <= LAST; m++) if (WHITE.includes(m % 12)) n++; return n; })();

  // Velocity: touch pressure when available, else mouse Y (top = louder).
  function velocityFromEvent(ev, el) {
    if (ev.pointerType === 'touch' && typeof ev.pressure === 'number' && ev.pressure > 0)
      return Math.min(1, Math.max(0.35, ev.pressure));
    const r = el.getBoundingClientRect();
    const frac = Math.min(1, Math.max(0, (ev.clientY - r.top) / r.height));
    return 1 - frac * 0.6; // 1.0 at the top, 0.4 at the bottom
  }

  function buildKeyboard() {
    let whiteIndex = -1;
    for (let midi = FIRST; midi <= LAST; midi++) {
      const pc = midi % 12, white = WHITE.includes(pc);
      if (white) whiteIndex++;
      const el = document.createElement('div');
      el.className = 'key ' + (white ? 'white' : 'black') +
        (midi < TRIGGER_START ? ' control' : ' trigger') +
        (midi === TRIGGER_START ? ' zone-start' : '');
      el.dataset.midi = midi;
      el.dataset.whiteIndex = whiteIndex; // preceding white key for black keys
      el.setAttribute('role', 'button');
      el.setAttribute('aria-label', E.noteName(midi) + (midi < TRIGGER_START ? ' (control)' : ' (trigger)'));
      const label = document.createElement('span');
      label.className = 'note-label'; label.textContent = E.noteName(midi);
      const kbd = document.createElement('span');
      const keyName = Object.keys(KEYMAP).find((k) => KEYMAP[k] === midi);
      kbd.className = 'kbd-label'; kbd.textContent = keyName ? keyName.toUpperCase() : '';
      el.append(label, kbd);
      el.addEventListener('pointerdown', (ev) => {
        ev.preventDefault();
        el.setPointerCapture?.(ev.pointerId);
        pointerMidi.set(ev.pointerId, midi);
        pointerVelocity.set(ev.pointerId, velocityFromEvent(ev, el));
        press(midi, el, pointerVelocity.get(ev.pointerId));
      });
      const off = (ev) => {
        const held = pointerMidi.get(ev.pointerId);
        pointerMidi.delete(ev.pointerId); pointerVelocity.delete(ev.pointerId);
        if (held !== undefined) releaseNote(held, keyEls.get(held));
      };
      el.addEventListener('pointerup', off);
      el.addEventListener('pointercancel', off);
      el.addEventListener('lostpointercapture', off);
      el.addEventListener('contextmenu', (ev) => ev.preventDefault());
      kb.appendChild(el); keyEls.set(midi, el);
    }
    // Glide across keys while holding: pointermove reports the key under the
    // pointer even though the original key holds pointer capture.
    kb.addEventListener('pointermove', (ev) => {
      const held = pointerMidi.get(ev.pointerId);
      if (held === undefined || !ev.buttons) return;
      const under = document.elementFromPoint(ev.clientX, ev.clientY);
      const midi = under && under.classList.contains('key') ? Number(under.dataset.midi) : NaN;
      if (!Number.isNaN(midi) && midi !== held) {
        pointerMidi.set(ev.pointerId, midi);
        releaseNote(held, keyEls.get(held));
        press(midi, keyEls.get(midi), pointerVelocity.get(ev.pointerId) ?? 0.8);
      }
    });
    // Prevent double-tap zoom / page scroll while playing keys.
    kb.addEventListener('touchstart', (ev) => ev.preventDefault(), { passive: false });
  }

  function layoutKeyboard() {
    const avail = scrollEl.clientWidth;
    // Desktop: fill the viewport. Mobile: never shrink below a 48px white
    // key (44px minimum tap target) — the track scrolls instead.
    whiteW = avail >= whiteCount * 48 ? Math.floor(avail / whiteCount) : 48;
    const blackW = Math.round(whiteW * 0.6);
    kb.style.width = whiteCount * whiteW + 'px';
    keyEls.forEach((el, midi) => {
      const idx = Number(el.dataset.whiteIndex);
      if (el.classList.contains('white')) {
        el.style.left = idx * whiteW + 'px'; el.style.width = whiteW + 'px';
      } else {
        el.style.left = (idx + 1) * whiteW - blackW / 2 + 'px'; el.style.width = blackW + 'px';
      }
    });
    updateKbPosition();
  }

  function updateKbPosition() {
    const posEl = $('#kb-position'); if (!posEl) return;
    let firstVisible = FIRST;
    keyEls.forEach((el, midi) => {
      const right = parseFloat(el.style.left) + parseFloat(el.style.width);
      if (right > scrollEl.scrollLeft && midi < firstVisible) firstVisible = midi;
    });
    posEl.textContent = firstVisible < TRIGGER_START
      ? `Control octave · from ${E.noteName(firstVisible)}`
      : `Trigger zone · from ${E.noteName(firstVisible)}`;
  }
  scrollEl.addEventListener('scroll', updateKbPosition, { passive: true });
  const scrollKb = (dir) => scrollEl.scrollBy({ left: dir * Math.max(200, scrollEl.clientWidth * 0.8), behavior: 'smooth' });
  $('#kb-left').addEventListener('click', () => scrollKb(-1));
  $('#kb-right').addEventListener('click', () => scrollKb(1));
  let resizeRaf = 0;
  window.addEventListener('resize', () => { cancelAnimationFrame(resizeRaf); resizeRaf = requestAnimationFrame(layoutKeyboard); });

  function highlightInScale() {
    const mask = selection ? E.absolutePitchClasses(selection) : 0;
    keyEls.forEach((el, midi) => {
      el.classList.toggle('in-scale', midi >= TRIGGER_START && !!mask && ((mask >> (midi % 12)) & 1));
    });
  }

  function describeSelection(sel, note) {
    const offs = E.scaleOffsets(sel.family);
    const notes = offs.map((o) => E.noteName(((sel.keyPc + o) % 12) + 48)).join(' ');
    statusEl.innerHTML = sel.family === E.ScaleFamily.DimComb
      ? `<strong>${E.scaleFamilyName(sel.family)}</strong> — ${E.dimCombPairName(sel.keyPc)} (key ${E.PC_NAMES[sel.keyPc]})${note ? ` <span class="muted">(${note})</span>` : ''}`
      : `<strong>${E.scaleFamilyName(sel.family)}</strong> — key ${E.PC_NAMES[sel.keyPc]}${note ? ` <span class="muted">(${note})</span>` : ''}`;
    scaleNotesEl.textContent = notes;
  }

  function refreshSelection() {
    let mask = 0; heldControl.forEach((m) => { mask |= 1 << (m % 12); });
    if (!mask) {
      // Nothing held: fall back to the demo's base scale (default C 6dim or
      // the picker choice). The real plugin passes through here instead.
      selection = baseSelection;
      describeSelection(selection, 'default');
      highlightInScale(); return;
    }
    const found = E.selectScale(mask);
    if (found) {
      selection = found;
      describeSelection(selection);
    } else if (selection) {
      statusEl.textContent = 'No scale matches those notes — keeping the last valid selection';
      scaleNotesEl.textContent = '—';
    }
    highlightInScale();
  }

  function playSingle(midi, velocity, triggerKey) {
    const v = startVoice(midi, velocity, 0);
    registerVoice(v, triggerKey);
  }

  function startArpPass(chord, velocity, triggerKey) {
    // One pass only: exactly one full pass, to completion, even if the key
    // is released early. Each press creates its own pass object, so a
    // re-press (same or different key) starts an overlapping pass and
    // never cancels or corrupts a running one.
    const pass = {
      triggerKey, notes: chord.notes.slice(), velocity,
      seq: Arp.createSequence(chord.count, arpPattern, Math.random),
      stepMs: Arp.stepIntervalMs(arpBpm), stepIdx: 0, timer: null, voice: null,
    };
    passes.add(pass);
    const step = () => {
      if (!passes.has(pass)) return;
      if (pass.voice) stopVoice(pass.voice); // one note at a time within this pass
      pass.voice = startVoice(pass.notes[pass.seq[pass.stepIdx]], pass.velocity, 0);
      pass.stepIdx++;
      if (pass.stepIdx < pass.seq.length) pass.timer = setTimeout(step, pass.stepMs);
      else { pass.timer = null; passes.delete(pass); } // only this pass finishes
    };
    pass.timer = setTimeout(step, 0); // first note immediately
  }

  function playStackedChord(chord, velocity, triggerKey) {
    if (arpOn) { startArpPass(chord, velocity, triggerKey); return; }
    // Strum: ascending 10–30 ms humanize spread, lowest note first.
    chord.notes.forEach((n, i) => registerVoice(startVoice(n, velocity, Arp.strumDelayMs(i, chord.count)), triggerKey));
  }

  function press(midi, el, velocity = 0.8) {
    // Repeat guard for held (non-arp) triggers only. Arpeggiate presses
    // deliberately bypass it: every press starts a new overlapping pass.
    if (!arpOn && triggers.has(midi)) return;
    el?.classList.add('pressed');
    if (midi < TRIGGER_START) {
      heldControl.add(midi);
      playSingle(midi, velocity, midi);
      refreshSelection();
      lastAction = `Control note ${E.noteName(midi)} held.`;
      return;
    }
    // Trigger zone: always a scale is in effect (demo default / picker /
    // held control notes). Borrowing is applied before the trigger check,
    // so a borrowed top can trigger a chord that the un-borrowed scale
    // would not. Out-of-borrowed-tops keys pass through as single notes.
    const chord = E.buildBorrowedChord(selection, midi, voicing, borrow);
    if (chord.count === 0) {
      playSingle(midi, velocity, midi);
      chordEl.textContent = E.noteName(midi) + ' (pass-through)';
      hintEl.textContent = `${E.noteName(midi)} is not in the ${E.scaleFamilyName(selection.family)} scale, so it passes through.`;
    } else {
      playStackedChord(chord, velocity, midi);
      chordEl.textContent = chord.notes.map(E.noteName).join(' ');
      const borrowed = Object.values(borrow).some((d) => d !== E.BorrowDir.None);
      hintEl.textContent = arpOn
        ? `Arpeggiating one full pass (${arpPattern}, ${arpBpm} BPM) — completes even if released early; re-pressing starts another overlapping pass — ${E.voicingTypeName(voicing)}${borrowed ? ' borrowed' : ''} stack, ${E.noteName(midi)} on top.`
        : `Stacked chord (${E.voicingTypeName(voicing)}${borrowed ? ', borrowed' : ''}), ${E.noteName(midi)} on top.`;
    }
  }
  function releaseNote(midi, el) {
    el?.classList.remove('pressed');
    // Arpeggiate passes are independent of key release and are never
    // cancelled here; only held non-arp voices stop on release.
    stopTrigger(midi);
    if (midi < TRIGGER_START && heldControl.delete(midi)) refreshSelection();
  }

  /* ---- controls ---- */
  document.querySelectorAll('[data-voicing]').forEach((btn) => {
    btn.addEventListener('click', () => {
      voicing = Number(btn.dataset.voicing);
      document.querySelectorAll('[data-voicing]').forEach((b) => b.classList.toggle('active', b === btn));
      hintEl.textContent = `Voicing: ${E.voicingTypeName(voicing)}.`;
    });
  });
  // Borrow segmented controls: Prev / None / Next per voice, from the top.
  document.querySelectorAll('[data-borrow-voice]').forEach((btn) => {
    btn.addEventListener('click', () => {
      borrow[btn.dataset.borrowVoice] = Number(btn.dataset.borrowDir);
      document.querySelectorAll(`[data-borrow-voice="${btn.dataset.borrowVoice}"]`)
        .forEach((b) => b.classList.toggle('active', b === btn));
      hintEl.textContent = `Borrow ${btn.dataset.borrowVoice}: ${E.borrowDirName(Number(btn.dataset.borrowDir))} (applies to the next trigger).`;
    });
  });
  document.querySelectorAll('[data-preset]').forEach((btn) => {
    btn.addEventListener('click', () => {
      preset = btn.dataset.preset;
      document.querySelectorAll('[data-preset]').forEach((b) => b.classList.toggle('active', b === btn));
      hintEl.textContent = `Preset: ${btn.textContent.trim()} (applies to new notes).`;
    });
  });
  const arpToggle = $('#arp-toggle');
  arpToggle.addEventListener('click', () => {
    arpOn = !arpOn;
    arpToggle.classList.toggle('active', arpOn);
    arpToggle.setAttribute('aria-pressed', String(arpOn));
    hintEl.textContent = `Arpeggiate ${arpOn ? 'on' : 'off'}.`;
  });
  $('#arp-tempo').addEventListener('input', (ev) => {
    arpBpm = Number(ev.target.value);
    $('#arp-tempo-out').textContent = arpBpm + ' BPM';
  });
  $('#arp-pattern').addEventListener('change', (ev) => { arpPattern = ev.target.value; });

  // Demo-only scale picker (the real plugin has no picker).
  const famSel = $('#picker-family'), keySel = $('#picker-key');
  function fillKeyOptions() {
    keySel.innerHTML = '';
    const pcs = famSel.value === String(E.ScaleFamily.DimComb) ? [0, 1, 2] : E.PC_NAMES.map((_, i) => i);
    pcs.forEach((pc) => {
      const o = document.createElement('option');
      o.value = String(pc);
      o.textContent = famSel.value === String(E.ScaleFamily.DimComb) ? `${E.PC_NAMES[pc]} (${E.dimCombPairName(pc)})` : E.PC_NAMES[pc];
      keySel.appendChild(o);
    });
    keySel.value = String(baseSelection.keyPc);
    if (![...keySel.options].some((o) => o.value === keySel.value)) keySel.selectedIndex = 0;
  }
  famSel.addEventListener('change', () => {
    baseSelection = { family: Number(famSel.value), keyPc: Number(keySel.value) };
    fillKeyOptions();
    baseSelection = { family: Number(famSel.value), keyPc: Number(keySel.value) };
    if (!heldControl.size) refreshSelection();
  });
  keySel.addEventListener('change', () => {
    baseSelection = { family: Number(famSel.value), keyPc: Number(keySel.value) };
    if (!heldControl.size) refreshSelection();
  });

  // Worked example: hold C2 E2 G2 A2, then play E4.
  $('#try-example').addEventListener('click', () => {
    audio();
    [36, 40, 43, 45].forEach((m) => { heldControl.add(m); playSingle(m, 0.8, m); keyEls.get(m)?.classList.add('pressed'); });
    refreshSelection();
    setTimeout(() => {
      press(64, keyEls.get(64), 0.9);
      setTimeout(() => releaseNote(64, keyEls.get(64)), 900);
      setTimeout(() => {
        [36, 40, 43, 45].forEach((m) => { stopTrigger(m); heldControl.delete(m); keyEls.get(m)?.classList.remove('pressed'); });
        refreshSelection();
      }, 1300);
    }, 350);
  });

  window.addEventListener('keydown', (ev) => {
    if (ev.repeat || ev.metaKey || ev.ctrlKey || ev.altKey) return;
    if (ev.target && (ev.target.tagName === 'SELECT' || ev.target.tagName === 'INPUT')) return;
    const midi = KEYMAP[ev.key.toLowerCase()];
    if (midi !== undefined) { ev.preventDefault(); press(midi, keyEls.get(midi), 0.8); }
  });
  window.addEventListener('keyup', (ev) => {
    const midi = KEYMAP[ev.key.toLowerCase()];
    if (midi !== undefined) releaseNote(midi, keyEls.get(midi));
  });
  window.addEventListener('blur', () => {
    [...keyEls.values()].forEach((el) => el.classList.remove('pressed'));
    [...triggers.keys()].forEach(stopTrigger);
    stopAllPasses(); // window lost focus: abandon running passes
    heldControl.clear(); refreshSelection();
  });

  buildKeyboard();
  layoutKeyboard();
  fillKeyOptions();
  refreshSelection();
  chordEl.textContent = '—';
  hintEl.textContent = lastAction;
  zoneLegend.textContent = `Control octave C2–B2 (${CONTROL_ROOT}–${TRIGGER_START - 1}) · Trigger zone from C3 (${TRIGGER_START})`;
})();

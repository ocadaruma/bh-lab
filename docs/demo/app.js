'use strict';
/* Demo UI: control octave C2-B2 (36-47) selects the scale, trigger zone
 * C3-B5 (48-83) stacks the chord. Ported from src/chord_engine.cpp via
 * engine.js; borrow / inversion / contrary motion / custom scales are
 * intentionally out of scope for this MVP (see index.html). */
(function () {
  const E = window.BhlEngine;
  const CONTROL_ROOT = 36;      // C2, plugin default
  const TRIGGER_START = 48;     // C3, plugin default
  const FIRST = CONTROL_ROOT, LAST = 83; // B5
  const WHITE = [0, 2, 4, 5, 7, 9, 11];
  const KEYMAP = {}; // computer key -> midi
  'awsedftgyhuj'.split('').forEach((k, i) => { KEYMAP[k] = CONTROL_ROOT + i; });
  // Number row: white keys C D E F G A B C of the trigger zone.
  [48, 50, 52, 53, 55, 57, 59, 60].forEach((m, i) => { KEYMAP['12345678'[i]] = m; });

  const $ = (s) => document.querySelector(s);
  const kb = $('#keyboard'), statusEl = $('#status'), scaleNotesEl = $('#scale-notes'),
        chordEl = $('#chord'), hintEl = $('#hint'), zoneLegend = $('#zone-legend');

  let voicing = E.Voicing.Close;
  let selection = null;        // last valid selection (kept on no-match, like the engine)
  let heldControl = new Set(); // midi numbers held in the control octave
  let active = new Map();      // midi -> array of voice nodes
  let lastAction = 'Press keys in the control octave (C2–B2) to choose a scale.';
  let autoReleaseTimers = new Set();

  /* ---- audio ---- */
  let ctx = null, master = null;
  function audio() {
    if (!ctx) {
      ctx = new (window.AudioContext || window.webkitAudioContext)();
      master = ctx.createGain(); master.gain.value = 0.45; master.connect(ctx.destination);
    }
    if (ctx.state === 'suspended') ctx.resume();
    return ctx;
  }
  function startVoice(midi) {
    const c = audio(), t = c.currentTime;
    const osc = c.createOscillator(); osc.type = 'triangle';
    osc.frequency.value = 440 * Math.pow(2, (midi - 69) / 12);
    const osc2 = c.createOscillator(); osc2.type = 'sine';
    osc2.frequency.value = osc.frequency.value * 2;
    const g2 = c.createGain(); g2.gain.value = 0.35;
    const g = c.createGain();
    g.gain.setValueAtTime(0, t);
    g.gain.linearRampToValueAtTime(0.9, t + 0.008);
    g.gain.setTargetAtTime(0.55, t + 0.008, 0.06);
    osc.connect(g); osc2.connect(g2); g2.connect(g); g.connect(master);
    osc.start(t); osc2.start(t);
    return { osc, osc2, g };
  }
  function stopVoice(v) {
    const t = ctx.currentTime;
    v.g.gain.cancelScheduledValues(t);
    v.g.gain.setTargetAtTime(0, t, 0.05);
    v.osc.stop(t + 0.25); v.osc2.stop(t + 0.25);
  }
  function play(midi, { releaseAfter } = {}) {
    const v = startVoice(midi);
    const list = active.get(midi) || []; list.push(v); active.set(midi, list);
    if (releaseAfter) {
      const timer = setTimeout(() => { release(midi); autoReleaseTimers.delete(timer); }, releaseAfter);
      autoReleaseTimers.add(timer);
    }
    return v;
  }
  function release(midi) {
    const list = active.get(midi); if (!list) return;
    active.delete(midi); list.forEach(stopVoice);
  }

  /* ---- keyboard ---- */
  const keyEls = new Map();
  function buildKeyboard() {
    for (let midi = FIRST; midi <= LAST; midi++) {
      const pc = midi % 12, white = WHITE.includes(pc);
      const el = document.createElement('div');
      el.className = 'key ' + (white ? 'white' : 'black') +
        (midi < TRIGGER_START ? ' control' : ' trigger');
      el.dataset.midi = midi;
      el.setAttribute('role', 'button');
      el.setAttribute('aria-label', E.noteName(midi) + (midi < TRIGGER_START ? ' (control)' : ' (trigger)'));
      const label = document.createElement('span');
      label.className = 'note-label'; label.textContent = E.noteName(midi);
      const kbd = document.createElement('span');
      const keyName = Object.keys(KEYMAP).find((k) => KEYMAP[k] === midi);
      kbd.className = 'kbd-label'; kbd.textContent = keyName ? keyName.toUpperCase() : '';
      el.append(label, kbd);
      const on = (ev) => { ev.preventDefault(); press(midi, el); };
      const off = () => releaseNote(midi, el);
      el.addEventListener('pointerdown', (ev) => { el.setPointerCapture?.(ev.pointerId); on(ev); });
      el.addEventListener('pointerup', off);
      el.addEventListener('pointercancel', off);
      el.addEventListener('lostpointercapture', off);
      el.addEventListener('contextmenu', (ev) => ev.preventDefault());
      kb.appendChild(el); keyEls.set(midi, el);
    }
  }
  function highlightInScale() {
    const mask = selection ? E.absolutePitchClasses(selection) : 0;
    keyEls.forEach((el, midi) => {
      el.classList.toggle('in-scale', midi >= TRIGGER_START && !!mask && ((mask >> (midi % 12)) & 1));
    });
  }

  function refreshSelection() {
    let mask = 0; heldControl.forEach((m) => { mask |= 1 << (m % 12); });
    if (!mask) {
      // Nothing held -> pass-through, per design.md.
      selection = null;
      statusEl.textContent = 'Pass-through — nothing held in the control octave';
      scaleNotesEl.textContent = '—';
      highlightInScale(); return;
    }
    const found = E.selectScale(mask);
    if (found) {
      selection = found;
      const offs = E.scaleOffsets(found.family);
      const notes = offs.map((o) => E.noteName((found.keyPc + o) % 12 + 48)).join(' ');
      statusEl.innerHTML = found.family === E.ScaleFamily.DimComb
        ? `<strong>${E.scaleFamilyName(found.family)}</strong> — ${E.dimCombPairName(found.keyPc)} (key ${E.PC_NAMES[found.keyPc]})`
        : `<strong>${E.scaleFamilyName(found.family)}</strong> — key ${E.PC_NAMES[found.keyPc]}`;
      scaleNotesEl.textContent = notes;
    } else {
      statusEl.textContent = selection
        ? 'No scale matches those notes — keeping the last valid selection'
        : 'No scale matches those notes yet';
      scaleNotesEl.textContent = '—';
    }
    highlightInScale();
  }

  function press(midi, el) {
    if (active.has(midi)) return; // ignore repeats
    el?.classList.add('pressed');
    if (midi < TRIGGER_START) {
      heldControl.add(midi); play(midi); refreshSelection();
      lastAction = `Control note ${E.noteName(midi)} held.`;
      return;
    }
    if (!selection) {
      play(midi);
      chordEl.textContent = E.noteName(midi) + ' (pass-through)';
      hintEl.textContent = 'No scale selected — the note passes through untouched.';
      return;
    }
    const chord = E.buildStackedChord(selection, midi, voicing);
    if (chord.count === 0) {
      play(midi);
      chordEl.textContent = E.noteName(midi) + ' (pass-through)';
      hintEl.textContent = `${E.noteName(midi)} is not in the ${E.scaleFamilyName(selection.family)} scale, so it passes through.`;
    } else {
      chord.notes.forEach((n) => play(n)); // all voices together
      chordEl.textContent = chord.notes.map(E.noteName).join(' ');
      hintEl.textContent = `Stacked chord (${E.voicingTypeName(voicing)}), ${E.noteName(midi)} on top.`;
    }
  }
  function releaseNote(midi, el) {
    el?.classList.remove('pressed');
    release(midi);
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
  // Worked example: hold C2 E2 G2 A2, then play E4.
  $('#try-example').addEventListener('click', () => {
    audio();
    [36, 40, 43, 45].forEach((m) => { heldControl.add(m); play(m); keyEls.get(m)?.classList.add('pressed'); });
    refreshSelection();
    setTimeout(() => {
      press(64, keyEls.get(64));
      setTimeout(() => { releaseNote(64, keyEls.get(64)); }, 900);
      setTimeout(() => {
        [36, 40, 43, 45].forEach((m) => { release(m); heldControl.delete(m); keyEls.get(m)?.classList.remove('pressed'); });
        refreshSelection();
      }, 1300);
    }, 350);
  });

  window.addEventListener('keydown', (ev) => {
    if (ev.repeat || ev.metaKey || ev.ctrlKey || ev.altKey) return;
    const midi = KEYMAP[ev.key.toLowerCase()];
    if (midi !== undefined) { ev.preventDefault(); press(midi, keyEls.get(midi)); }
  });
  window.addEventListener('keyup', (ev) => {
    const midi = KEYMAP[ev.key.toLowerCase()];
    if (midi !== undefined) releaseNote(midi, keyEls.get(midi));
  });
  window.addEventListener('blur', () => {
    [...keyEls.values()].forEach((el) => el.classList.remove('pressed'));
    [...active.keys()].forEach(release);
    heldControl.clear(); refreshSelection();
  });

  buildKeyboard();
  refreshSelection();
  chordEl.textContent = '—';
  hintEl.textContent = lastAction;
  zoneLegend.textContent = `Control octave C2–B2 (${CONTROL_ROOT}–${TRIGGER_START - 1}) · Trigger zone from C3 (${TRIGGER_START})`;
})();

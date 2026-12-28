#!/usr/bin/env node
/* panel_mock.js MODE : tools for the mock of the control panel (spec tcp_control_panel, P0).
 * It uses the model in panel_mock.html. It does not connect to a board.
 *
 *   screens       write each screen to mock_screens.txt and check its size (80 x 24)
 *   bytes         count the bytes of a full picture and of the changes at 4 pictures each second
 *   serve [PORT]  the mock as a telnet server on 127.0.0.1 (default 2030); each received key goes to stderr
 */
'use strict';
const fs = require('fs'), path = require('path'), net = require('net');
const html = fs.readFileSync(path.join(__dirname, 'panel_mock.html'), 'utf8');
const createPanel = new Function(html.match(/<script id="core">([\s\S]*?)<\/script>/)[1] + '\nreturn createPanel;')();

const SGR = { b: 1, d: 2, r: 7, g: 32, y: 33, e: 31 };
const sgr = (a) => '\x1b[0' + a.split(' ').filter(Boolean).map(x => ';' + SGR[x]).join('') + 'm';

/* The bytes that change the terminal from picture `old` to picture `g` (old = null: all). */
function diff(old, g) {
  let out = old ? '' : '\x1b[0m\x1b[2J', attr = old ? null : '', at = null, set = false;
  g.forEach((row, r) => row.forEach(([ch, a], c) => {
    const was = old ? old[r][c] : [' ', ''];
    if (was[0] === ch && was[1] === a) return;
    if (!at || at[0] !== r || at[1] !== c) out += `\x1b[${r + 1};${c + 1}H`;
    const line = '\u250c\u2510\u2514\u2518\u2500\u2502'.indexOf(ch);
    if ((line >= 0) !== set) { set = line >= 0; out += set ? '\x1b(0' : '\x1b(B'; }   /* the line set of the terminal */
    if (a !== attr) { out += sgr(a); attr = a; }
    out += line >= 0 ? 'lkmjqx'[line] : ch; at = [r, c + 1];
  }));
  return set ? out + '\x1b(B' : out;   /* always back to normal characters */
}

function screens() {
  const p = createPanel(); let text = '', bad = 0;
  for (const name of Object.keys(p.SCENES)) {
    const note = p.scene(name), g = p.render(), rows = g.map(r => r.map(x => x[0]).join(''));
    /* The last cell stays empty: a character there scrolls some terminals. */
    const ok = rows.length === 24 && rows.every(r => r.length === 80 && /^[\x20-\x7e\u250c\u2510\u2514\u2518\u2500\u2502]*$/.test(r)) && rows[23][79] === ' '
      /* Each line of the boxes must end with its frame: a text that is too long cuts it. */
      && (p.link() === 'ended' || rows.slice(1, 21).every(r => '\u2510\u2518\u2502'.includes(r[79]) && '\u250c\u2514\u2502'.includes(r[0])));
    if (!ok) bad++;
    console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}: ${rows.length} lines, widths ${[...new Set(rows.map(r => r.length))]}`);
    text += `=== ${name} ===\n${note}\n\n${rows.map(r => r.trimEnd()).join('\n')}\n\n`;
  }
  fs.writeFileSync(path.join(__dirname, 'mock_screens.txt'), text);
  process.exit(bad ? 1 : 0);
}

function bytes() {
  const p = createPanel();
  for (const name of ['View only', 'Normal operation', 'Waveform', 'Limits']) {
    p.scene(name); let old = p.render(), sum = 0, max = 0;
    const full = diff(null, old).length;
    for (let i = 0; i < 400; i++) { p.tick(250); const g = p.render(), n = diff(old, g).length; sum += n; max = Math.max(max, n); old = g; }
    console.log(`${name}: full picture ${full} B; change mean ${(sum / 400).toFixed(0)} B, max ${max} B; at 4 Hz ${(sum / 100).toFixed(0)} B/s`);
  }
}

/* Bytes from the terminal -> keys. A sequence that is not complete or not known gives no key. */
function parser(onKey) {
  let st = 'n', seq = '', timer = null, cr = false, sb = [];
  const CSI = { A: 'Up', B: 'Down', C: 'Right', D: 'Left' };
  return (buf) => { for (const b of buf) {
    clearTimeout(timer);
    if (st === 'iac') { st = b === 250 ? 'sb' : b >= 251 ? 'opt' : 'n'; sb = []; continue; }
    if (st === 'opt') { st = 'n'; continue; }
    if (st === 'sb') { sb.push(b); if (b === 240 && sb[sb.length - 2] === 255) { st = 'n'; if (sb[0] === 31) onKey(`(size ${sb[1] * 256 + sb[2]}x${sb[3] * 256 + sb[4]})`); } continue; }
    if (b === 255) { st = 'iac'; continue; }
    if (cr && (b === 10 || b === 0)) { cr = false; continue; }     /* CR LF and CR NUL are one Enter */
    cr = false;
    if (st === 'esc') { if (b === 0x5b || b === 0x4f) { st = 'csi'; seq = ''; } else st = 'n'; continue; }
    if (st === 'csi') { if (b >= 0x40 && b <= 0x7e) { st = 'n'; const k = seq === '' && CSI[String.fromCharCode(b)]; if (k) onKey(k); } else { seq += String.fromCharCode(b); if (seq.length > 8) st = 'n'; } continue; }
    if (b === 27) { st = 'esc'; timer = setTimeout(() => { if (st === 'esc') { st = 'n'; onKey('Esc'); } }, 100); continue; }
    if (b === 13) { cr = true; onKey('Enter'); } else if (b === 10) onKey('Enter');
    else if (b === 9) onKey('Tab'); else if (b === 8 || b === 127) onKey('Backspace');
    else if (b >= 32 && b < 127) onKey(String.fromCharCode(b));
  } };
}

function serve(port) {
  net.createServer((c) => {
    const p = createPanel(); p.scene('View only'); let old = null;
    const draw = () => { const g = p.render(); c.write(diff(old, g)); old = g; };
    const end = () => { clearInterval(t); c.end('\x1b[0m\x1b[?25h\x1b[?1049l' + p.render().slice(0, 2).map(r => r.map(x => x[0]).join('').trimEnd()).join('\r\n') + '\r\n'); };
    /* WILL ECHO, WILL SUPPRESS-GO-AHEAD: the client sends each key at once. DO NAWS: the client tells its size. */
    c.write(Buffer.from([255, 251, 1, 255, 251, 3, 255, 253, 31])); c.write('\x1b[?1049h\x1b[?25l'); draw();
    const t = setInterval(() => { p.tick(250); draw(); }, 250);
    const feed = parser((k) => { process.stderr.write('key ' + k + '\n'); p.key(k); if (p.link() === 'ended') end(); else draw(); });
    c.on('data', feed); c.on('close', () => clearInterval(t)); c.on('error', () => clearInterval(t));
  }).listen(port, '127.0.0.1', () => console.log(`mock on 127.0.0.1 ${port}`));
}

const mode = process.argv[2];
if (mode === 'screens') screens(); else if (mode === 'bytes') bytes(); else if (mode === 'serve') serve(Number(process.argv[3] || 2030));
else { console.log('use: panel_mock.js screens | bytes | serve [PORT]'); process.exit(2); }

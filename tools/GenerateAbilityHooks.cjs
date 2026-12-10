// Rebuild only the ability hooks; the selector tables and stubs stay intact.
const fs = require('fs'), path = require('path');
const file = path.resolve(__dirname, '../data/selector-patch.json');
const plan = JSON.parse(fs.readFileSync(file, 'utf8'));
const hookRvas = [0x1b5625, 0x1b5e7f, 0x1df500, 0x144d66];
plan.patches = plan.patches.filter(p => !hookRvas.includes(p.rva));
plan.relocations = plan.relocations.filter(r =>
  !(r.at >= 0x1400 && r.at < 0x1800) && !hookRvas.some(at => r.at === at + 1));
const image = Buffer.from(plan.image, 'base64');
image.fill(0, 0x1400, 0x1800);
let cursor = 0x1400;
const emit = hex => { const bytes = Buffer.from(hex.replace(/\s/g, ''), 'hex'); bytes.copy(image, cursor); cursor += bytes.length; };
function address(op, target, kind = 'module64') {
  emit(op); plan.relocations.push({ at: cursor, target, kind }); cursor += 8;
}
function jump(target, op = 'e9') {
  emit(op); plan.relocations.push({ at: cursor, target, kind: 'moduleRel32' }); cursor += 4;
}
function patch(rva, target, expected) {
  const bytes = Buffer.alloc(expected.length / 2, 0x90); bytes[0] = 0xe9;
  plan.patches.push({ rva, expected, bytes: bytes.toString('hex') });
  plan.relocations.push({ at: rva + 1, target, kind: 'patchRel32' });
}
// Native feat initialization has finished. Its stack is aligned and its shadow
// space is free. Nonvolatile registers are preserved by the C++ callback.
address('48b9', 0); // RCX = module
address('48b8', 0, 'native64'); emit('ffd0');
emit('488b8da0520000 4833cc'); // Replay cookie load and XOR.
jump(0x1b562f);
patch(0x1b5625, 0x1400, '488b8da05200004833cc');
// Only legacy heroes bypass Dorn's starter feats and inventory. The callback
// returns their cloth boots/gloves and opening-quest dagger in the native layout.
// Retain native item creation/equipping and all vanilla/special-hero branches.
cursor = 0x1500;
emit('83f902 0f87'); const vanillaBranch = cursor; cursor += 4;
address('48b9', 0); emit('89fa'); // RCX = module, EDX = EDI player index.
address('48b8', 1, 'native64'); emit('ffd0');
emit('4889c3'); // RBX = returned legacy starting inventory.
jump(0x1b5f49); // Skip the vanilla starter-feat loop, then initialize gear.
image.writeInt32LE(cursor - vanillaBranch - 4, vanillaBranch);
emit('83e905'); jump(0x1b5ed3, '0f84'); jump(0x1b5e84);
patch(0x1b5e7f, 0x1500, '83e905744f');
if (cursor >= 0x1600) throw Error('Starter hook exceeds its reserved code area');
// Only four imported text keys are handled here. The original lookup, including
// its cache and localization, handles every other key through the replay path.
cursor = 0x1600;
emit('51 4883ec20'); // Preserve RCX and align RSP with shadow space for the call.
emit('4889ca'); address('48b9', 0); // RDX = original key, RCX = module.
address('48b8', 2, 'native64'); emit('ffd0 4883c420 59 4885c0 0f84');
const originalBranch = cursor; cursor += 4;
emit('c3');
image.writeInt32LE(cursor - originalBranch - 4, originalBranch);
emit('4889742410 57 4c8bd1'); // Replay the full original prologue.
jump(0x1df509);
patch(0x1df500, 0x1600, '4889742410574c8bd1');
if (cursor >= 0x1700) throw Error('Text hook exceeds its reserved code area');
// The native carousel has counted enabled spells in R12D. With none, Up can
// select -1 and read the preceding inventory record as a spell. Clear only UI
// state, then take the epilogue before input, audio, text or icon rendering.
cursor = 0x1700;
emit('4585e4 0f85'); const nonemptyBranch = cursor; cursor += 4;
function store32(prefix, displacement, value) {
  emit(prefix); image.writeUInt32LE(displacement, cursor); cursor += 4;
  image.writeInt32LE(value, cursor); cursor += 4;
}
for (const offset of [0x5ccf68, 0x5ccf6c, 0x5ccf70, 0x5ccf74, 0x5ccf7c])
  store32('43c7841f', offset, 0); // [R15 + R11 + offset], player carousel state.
emit('43c6841f7bcf5c0000'); // Selected carousel index = 0.
store32('43c7841f', 0x5ccf80, -1); // No fade animation.
for (const offset of [0x8ee5d8, 0x8ee5e0])
  store32('43c784b3', offset, 0); // [R11 + R14*4 + offset], per-player UI globals.
jump(0x146dd2); // Epilogue before the optional XMM6/7/9/11 saves are reached.
image.writeInt32LE(cursor - nonemptyBranch - 4, nonemptyBranch);
emit('438b8c1f68cf5c00'); // Replay the original scroll-command load.
jump(0x144d6e);
patch(0x144d66, 0x1700, '438b8c1f68cf5c00');
if (cursor >= 0x1800) throw Error('Empty carousel hook exceeds its reserved code area');
plan.version = 9; plan.marker = 'BGDA2LEGACYv9';
plan.image = image.toString('base64');
fs.writeFileSync(file, JSON.stringify(plan, null, 2) + '\n');
console.log('Rebuilt legacy starter equipment, ability, imported-text and empty-carousel hooks.');

#!/usr/bin/env node
// Regenerate the static SP/MP source-list comparison used by the parity audit.
// This deliberately extracts literal ${SRC_DIR}/ paths; it is not a CMake
// evaluator and does not claim to model preprocessor/link behavior.
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { execFileSync } from 'node:child_process';

const root = process.cwd();
const evidenceDir = path.join(root, 'docs/reports/runtime_consolidation_20261122/evidence');
const inputs = [
  'scripts/common_files.cmake',
  'scripts/sp/sp_files.cmake',
  'scripts/mp/mp_files.cmake',
  'scripts/unified/CMakeLists.txt',
];
const read = (relative) => fs.readFileSync(path.join(root, relative), 'utf8');
const extract = (source) => [...source.matchAll(/"\$\{SRC_DIR\}\/([^"\r\n]+)"/g)].map((m) => m[1]);
const unique = (items) => [...new Set(items)].sort((a, b) => a.localeCompare(b));
const common = unique(extract(read(inputs[0])));
const spMode = unique(extract(read(inputs[1])));
const mpMode = unique(extract(read(inputs[2])));
const sp = new Set([...common, ...spMode]);
const mp = new Set([...common, ...mpMode]);

// The unified target adds these explicit sources to the MP-derived runtime.
// T4 path data is declared in mp_files.cmake and is counted in mpMode above.
const unifiedBody = read(inputs[3]);
const baseStart = unifiedBody.indexOf('    set(_sources');
const baseEnd = unifiedBody.indexOf('    add_library(${_target}', baseStart);
if (baseStart < 0 || baseEnd < 0) throw new Error('Could not locate unified target source block');
const baseExtras = extract(unifiedBody.slice(baseStart, baseEnd));
const extras = unique(baseExtras.filter((p) => p.startsWith('unified/') ||
  p.startsWith('database/') || p.startsWith('gfx_d3d/') || p.startsWith('sound/')));
const all = unique([...sp, ...mp, ...extras]);

const rows = all.map((relative) => {
  const inSp = sp.has(relative);
  const inMp = mp.has(relative);
  const explicitExtra = extras.includes(relative);
  let classification = 'shared path in SP/MP source manifests';
  if (explicitExtra && !inSp && !inMp) classification = 'unified MP extra or conditional source';
  else if (!inMp) classification = 'SP-only path';
  else if (!inSp) classification = 'MP-only path';
  return {
    path: relative,
    sp: inSp ? 1 : 0,
    mp: inMp ? 1 : 0,
    classification,
    exists: fs.existsSync(path.join(root, 'src', relative)),
  };
});

const revision = execFileSync('git', ['rev-parse', 'HEAD'], { cwd: root, encoding: 'utf8' }).trim();
const porcelain = execFileSync('git', ['status', '--porcelain'], { cwd: root, encoding: 'utf8' }).trim();
const result = {
  generated: new Date().toISOString().slice(0, 10),
  sourceRevision: revision,
  workingTreeDirty: Boolean(porcelain),
  method: 'Extracted literal ${SRC_DIR}/ paths from common_files.cmake plus sp_files.cmake and mp_files.cmake. Unified target additions are listed separately. This is a static manifest comparison, not CMake evaluation, post-preprocessor object/link proof, or behavioral parity proof.',
  inputSha256: Object.fromEntries(inputs.map((p) => [p, crypto.createHash('sha256').update(read(p)).digest('hex')])),
  counts: {
    commonUnique: common.length,
    spModeSpecific: unique([...sp].filter((p) => !common.includes(p))).length,
    mpModeSpecific: unique([...mp].filter((p) => !common.includes(p))).length,
    spAll: sp.size,
    mpAll: mp.size,
    shared: [...sp].filter((p) => mp.has(p)).length,
    spOnly: [...sp].filter((p) => !mp.has(p)).length,
    mpOnly: [...mp].filter((p) => !sp.has(p)).length,
    unifiedExplicitExtras: extras.length,
  },
  translationUnits: rows,
};
fs.writeFileSync(path.join(evidenceDir, 'sp_mp_source_manifest_comparison_2026-11-23.json'), `${JSON.stringify(result, null, 2)}\n`);
console.log(JSON.stringify({ sourceRevision: revision, counts: result.counts, inputSha256: result.inputSha256 }, null, 2));

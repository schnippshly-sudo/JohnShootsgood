#!/usr/bin/env node
// Report the CoD4 SP/MP player-client script field declarations while
// respecting the KISAK_MP/KISAK_SP branches in the shared source file.

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const sourcePath = 'src/game/g_client_fields.cpp';
const absoluteSource = path.join(root, sourcePath);
const source = fs.readFileSync(absoluteSource, 'utf8').replace(/^\uFEFF/, '');
const mpBranch = source.match(/#ifdef KISAK_MP([\s\S]*?)#elif KISAK_SP/);
const spBranch = source.match(/#elif KISAK_SP([\s\S]*?)#endif/);
if (!mpBranch || !spBranch) throw new Error(`Could not locate profile branches in ${sourcePath}`);

function extractEntries(branch, expectedSize, profile) {
  const pattern = new RegExp(`(?:const\\s+)?client_fields_s\\s+fields\\[${expectedSize}\\]\\s*=\\s*\\{([\\s\\S]*?)\\};`);
  const match = branch.match(pattern);
  if (!match) throw new Error(`Could not locate ${profile} client field table`);
  const body = match[1];
  const entries = [...body.matchAll(/^\s*\{\s*"([^"]+)"\s*,/gm)];
  const branchOffset = source.indexOf(branch);
  const tableOffset = branchOffset + match.index;
  const bodyOffset = tableOffset + match[0].indexOf(body);
  const lineStart = source.slice(0, bodyOffset).split(/\r?\n/).length - 1;
  return entries.map((entry, index) => {
    const start = entry.index;
    const end = index + 1 < entries.length ? entries[index + 1].index : body.length;
    return {
      name: entry[1],
      initializer: body.slice(start, end).trim().replace(/\s+/g, ' '),
      line: lineStart + body.slice(0, start).split(/\r?\n/).length + 1,
    };
  });
}

const mpEntries = extractEntries(mpBranch[1], 18, 'MP');
const spEntries = extractEntries(spBranch[1], 1, 'SP');
if (spEntries.length !== 0) throw new Error(`Expected an empty SP client table, got ${spEntries.length} fields`);

const mpRegistration = 'KISAK_MP branch; GScr_AddFieldsForClient registers table fields, called by src/game_mp/g_spawn_mp.cpp:522.';
const spRegistration = 'KISAK_SP branch contains only an empty sentinel table; GScr_AddFieldsForClient does not register client fields for SP.';
const rows = mpEntries.map((entry) => ({
  name: entry.name,
  receiver: 'player/client',
  sourceStatus: 'MP table only',
  spInitializer: '',
  spSource: `${sourcePath}:396`,
  spRegistration,
  mpInitializer: entry.initializer,
  mpSource: `${sourcePath}:${entry.line}`,
  mpRegistration,
}));

function csv(value) {
  return `"${String(value ?? '').replaceAll('"', '""')}"`;
}
const headers = ['Name', 'Receiver', 'SourceStatus', 'SPInitializer', 'SPSource', 'SPRegistration', 'MPInitializer', 'MPSource', 'MPRegistration'];
const output = [headers.map(csv).join(','), ...rows.map((row) => [
  row.name, row.receiver, row.sourceStatus, row.spInitializer, row.spSource, row.spRegistration,
  row.mpInitializer, row.mpSource, row.mpRegistration,
].map(csv).join(','))].join('\r\n') + '\r\n';
const outPath = path.join(root, 'docs/reports/runtime_consolidation_20261122/evidence/sp_mp_client_field_comparison_2026-11-23.csv');
fs.writeFileSync(outPath, output, 'utf8');
process.stdout.write(`${JSON.stringify({ output: outPath, mpFields: mpEntries.length, spFields: spEntries.length }, null, 2)}\n`);

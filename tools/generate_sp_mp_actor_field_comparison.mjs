#!/usr/bin/env node
// Compare the literal CoD4 SP and MP actor/sentient script field tables.
// This intentionally reports declarations and registration gates only; it
// does not infer semantic equivalence from a matching field name.

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const outPath = path.join(
  root,
  'docs/reports/runtime_consolidation_20261122/evidence/sp_mp_actor_field_comparison_2026-11-23.csv',
);

const sources = {
  spActor: 'src/game/actor_fields.cpp',
  mpActor: 'src/game_mp/actor_runtime/game/actor_fields.cpp',
  spSentient: 'src/game/sentient_fields.cpp',
  mpSentient: 'src/game_mp/actor_runtime/game/sentient_fields.cpp',
};

function extractTable(relativePath, tableName) {
  const absolutePath = path.join(root, relativePath);
  const source = fs.readFileSync(absolutePath, 'utf8').replace(/^\uFEFF/, '');
  const tablePattern = new RegExp(
    `(?:const\\s+)?[\\w:]+\\s+${tableName}\\s*\\[[^\\]]+\\]\\s*=\\s*\\{([\\s\\S]*?)\\n\\};`,
  );
  const match = source.match(tablePattern);
  if (!match) throw new Error(`Could not locate ${tableName} in ${relativePath}`);

  const body = match[1];
  const starts = [...body.matchAll(/^\s*\{\s*"([^"]+)"\s*,/gm)];
  const linesBefore = source.slice(0, match.index).split(/\r?\n/).length - 1;
  return starts.map((entry, index) => {
    const start = entry.index;
    const end = index + 1 < starts.length ? starts[index + 1].index : body.length;
    const initializer = body.slice(start, end).trim().replace(/\s+/g, ' ');
    return {
      name: entry[1],
      initializer,
      line: linesBefore + body.slice(0, start).split(/\r?\n/).length,
      source: relativePath,
    };
  });
}

const actorAliases = [
  { name: 'weapon', mapsTo: 'aiweapon', note: 'MP GScr_AddFieldsForActor registers this alias to the aiweapon slot.' },
  { name: 'damageTaken', mapsTo: 'damagetaken', note: 'MP GScr_AddFieldsForActor registers this alias to the damagetaken slot.' },
  { name: 'damageLocation', mapsTo: 'damagelocation', note: 'MP GScr_AddFieldsForActor registers this alias to the damagelocation slot.' },
  { name: 'damageYaw', mapsTo: 'damageyaw', note: 'MP GScr_AddFieldsForActor registers this alias to the damageyaw slot.' },
  { name: 'damageWeapon', mapsTo: 'damageweapon', note: 'MP GScr_AddFieldsForActor registers this alias to the damageweapon slot.' },
  { name: 'damageMod', mapsTo: 'damagemod', note: 'MP GScr_AddFieldsForActor registers this alias to the damagemod slot.' },
  { name: 'maxHealth', mapsTo: 'maxhealth', note: 'MP GScr_AddFieldsForActor registers this alias to the maxhealth slot.' },
];

function asMap(entries) {
  return new Map(entries.map((entry) => [entry.name, entry]));
}

const spActor = asMap(extractTable(sources.spActor, 'aifields'));
const mpActor = asMap(extractTable(sources.mpActor, 'aifields'));
for (const alias of actorAliases) {
  const target = mpActor.get(alias.mapsTo);
  if (target) {
    mpActor.set(alias.name, { ...target, initializer: `alias(${alias.mapsTo})`, alias: true, aliasNote: alias.note });
  }
}

const spSentient = asMap(extractTable(sources.spSentient, 'fields_2'));
const mpSentient = asMap(extractTable(sources.mpSentient, 'fields_2'));
// MP exposes the same script-facing `team` name through its reserved T4
// sentient field slot in GScr_AddFieldsForEntity rather than fields_2.
mpSentient.set('team', {
  name: 'team',
  initializer: 'alias(T4_COOP_SENTIENT_TEAM_FIELD)',
  source: 'src/game_mp/g_spawn_mp.cpp',
  line: 513,
  alias: true,
  aliasNote: 'Registered on entity class from the reserved sentient slot for T4 and human-actor profiles.',
});

const rows = [];
function addComparison(receiver, sp, mp, spRegistration, mpRegistration) {
  const names = [...new Set([...sp.keys(), ...mp.keys()])].sort((a, b) => a.localeCompare(b));
  for (const name of names) {
    const left = sp.get(name);
    const right = mp.get(name);
    const status = left && right ? (right.alias ? 'same name through MP alias' : 'present in both tables') : left ? 'SP table only' : 'MP table/alias only';
    rows.push({
      name,
      receiver,
      status,
      spInitializer: left?.initializer ?? '',
      spSource: left ? `${left.source}:${left.line}` : '',
      spRegistration,
      mpInitializer: right?.initializer ?? '',
      mpSource: right ? `${right.source}:${right.line}` : '',
      mpRegistration,
      notes: right?.aliasNote ?? '',
    });
  }
}

addComparison(
  'actor', spActor, mpActor,
  'GScr_AddFieldsForActor registers the CoD4 SP aifields table.',
  'Unified target compiles KISAK_T4_ACTOR_RUNTIME; GScr_AddFieldsForEntity registers actor fields for T4 co-op and MAP_CAPABILITY_HUMAN_ACTORS profiles.',
);
addComparison(
  'sentient', spSentient, mpSentient,
  'GScr_AddFieldsForSentient registers the CoD4 SP fields_2 table.',
  'Unified target compiles KISAK_T4_ACTOR_RUNTIME; GScr_AddFieldsForEntity registers sentient fields for T4 co-op and MAP_CAPABILITY_HUMAN_ACTORS profiles; team uses a reserved slot.',
);

function csv(value) {
  const text = String(value ?? '');
  return `"${text.replaceAll('"', '""')}"`;
}

const headers = [
  'Name', 'Receiver', 'SourceTableStatus', 'SPInitializer', 'SPSource', 'SPRegistration',
  'MPInitializer', 'MPSource', 'MPRegistration', 'Notes',
];
const output = [headers.map(csv).join(','), ...rows.map((row) => [
  row.name, row.receiver, row.status, row.spInitializer, row.spSource, row.spRegistration,
  row.mpInitializer, row.mpSource, row.mpRegistration, row.notes,
].map(csv).join(','))].join('\r\n') + '\r\n';
fs.writeFileSync(outPath, output, 'utf8');

const summary = {};
for (const row of rows) {
  const key = `${row.receiver}: ${row.status}`;
  summary[key] = (summary[key] ?? 0) + 1;
}
process.stdout.write(`${JSON.stringify({ output: outPath, rows: rows.length, summary }, null, 2)}\n`);

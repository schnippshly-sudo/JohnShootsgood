#!/usr/bin/env node
import fs from 'node:fs';
import path from 'node:path';

const repo = path.resolve(import.meta.dirname, '..');
const evidenceDir = path.join(repo, 'docs', 'reports', 'runtime_consolidation_20261122', 'evidence');
const cod4Path = process.argv[2] ?? 'D:\\SteamLibrary\\steamapps\\common\\Call of Duty 4\\raw\\radiant\\keys.txt';
const wawReferencePath = process.argv[3] ?? 'D:\\SteamLibrary\\steamapps\\common\\Call of Duty World at War MOD TOOLS\\raw\\radiant\\keys.txt';

function parseDefinitions(file) {
  const text = fs.readFileSync(file, 'utf8');
  const entries = new Map();
  for (const [lineIndex, raw] of text.split(/\r?\n/).entries()) {
    const line = raw.replace(/\/\/.*$/, '').trim();
    if (!line) continue;
    const match = line.match(/^(float|int|string|vector)\s+([A-Za-z_][A-Za-z0-9_]*)$/i);
    if (!match) throw new Error(`Unparsed Radiant key syntax at ${file}:${lineIndex + 1}: ${raw}`);
    const name = match[2].toLowerCase();
    if (entries.has(name)) throw new Error(`Duplicate field '${name}' in ${file}:${lineIndex + 1}`);
    entries.set(name, match[1].toLowerCase());
  }
  return entries;
}

function csv(value) {
  const text = String(value ?? '');
  return /[",\r\n]/.test(text) ? `"${text.replaceAll('"', '""')}"` : text;
}

const cod4 = parseDefinitions(cod4Path);
const wawRef = parseDefinitions(wawReferencePath);
const names = [...new Set([...cod4.keys(), ...wawRef.keys()])].sort();
const rows = names.map((name) => {
  const cod4Type = cod4.get(name) ?? '';
  const wawType = wawRef.get(name) ?? '';
  const status = !cod4Type ? 'waw-modtools-reference-only'
    : !wawType ? 'cod4-installed-raw-only'
      : cod4Type === wawType ? 'shared-same-type-in-references' : 'shared-type-difference-in-references';
  return { name, cod4Type, wawModtoolsReferenceType: wawType, status };
});

const csvPath = path.join(evidenceDir, 'radiant_key_definition_reference_comparison_2026-11-23.csv');
const jsonPath = path.join(evidenceDir, 'radiant_key_definition_reference_comparison_2026-11-23.json');
const headers = ['name', 'cod4InstalledRawType', 'wawModtoolsReferenceType', 'status'];
const csvText = [headers.join(','), ...rows.map((row) => headers.map((key) => csv(row[
  key === 'cod4InstalledRawType' ? 'cod4Type' : key === 'status' ? 'status' : key === 'name' ? 'name' : 'wawModtoolsReferenceType'
])).join(','))].join('\n') + '\n';
const output = {
  generatedAt: '2026-11-23',
  cod4Source: path.resolve(cod4Path),
  wawModtoolsReferenceSource: path.resolve(wawReferencePath),
  comparisonLimit: 'The WaW source is a mod-tools reference, not a direct extraction from the retail WaW fastfile consumed at runtime.',
  cod4DeclarationCount: cod4.size,
  wawModtoolsReferenceDeclarationCount: wawRef.size,
  sharedNameCount: [...cod4.keys()].filter((name) => wawRef.has(name)).length,
  cod4OnlyCount: [...cod4.keys()].filter((name) => !wawRef.has(name)).length,
  wawModtoolsReferenceOnlyCount: [...wawRef.keys()].filter((name) => !cod4.has(name)).length,
  sharedTypeDifferenceCount: [...cod4.keys()].filter((name) => wawRef.has(name) && cod4.get(name) !== wawRef.get(name)).length,
  rows,
};
fs.writeFileSync(csvPath, csvText, 'utf8');
fs.writeFileSync(jsonPath, `${JSON.stringify(output, null, 2)}\n`, 'utf8');
process.stdout.write(`Wrote ${rows.length} union rows; CoD4=${cod4.size}, WaW reference=${wawRef.size}, shared=${output.sharedNameCount}, CoD4-only=${output.cod4OnlyCount}, WaW-reference-only=${output.wawModtoolsReferenceOnlyCount}, shared type differences=${output.sharedTypeDifferenceCount}\n`);

// Generate db_t4_schema.h from COD4-Rewrite's crates/t4/zone/schema.json.
// Usage: node scripts/generate_t4_schema.js <schema.json> <output.h>
const fs = require('fs');
const [inputPath, outputPath] = process.argv.slice(2);
if (!inputPath || !outputPath) throw new Error('expected input schema.json and output header paths');
const schema = JSON.parse(fs.readFileSync(inputPath, 'utf8'));
const q = (value) => value == null ? 'nullptr' : JSON.stringify(String(value));
const b = (value) => value ? 'true' : 'false';
const arr2 = (values) => {
  const a = values || [];
  if (a.length > 2) throw new Error(`array rank ${a.length} is unsupported`);
  return `{${a[0] || 0}, ${a[1] || 0}}`;
};
const types = Object.entries(schema.types);
const members = [];
const typeRows = [];
const ruleRows = [];
const enumRows = Object.entries(schema.enums);
const assetRows = Object.entries(schema.assets);

for (const [name, t] of types) {
  const start = members.length;
  for (const m of (t.members || [])) {
    const bits = m.bits == null ? -1 : m.bits;
    members.push(`  {${q(m.name || '')}, ${q(m.type)}, ${m.offset || 0}u, ${m.size || 0}u, ${m.ptr || 0}u, ${arr2(m.arr)}, ${arr2(m.pointee_arr)}, ${bits}, ${m.bit_offset || 0}u, ${b(m.anon)}}`);
  }
  const tr = schema.rules[name] && schema.rules[name].type || {};
  typeRows.push(`  {${q(name)}, ${q(t.kind)}, ${q(t.of)}, ${q(tr.block)}, ${q(tr.reorder ? tr.reorder.join('|') : null)}, ${t.size || 0}u, ${t.align || 0}u, ${t.ptr || 0}u, ${arr2(t.arr)}, ${t.force_align || 0}u, ${start}u, ${(t.members || []).length}u}`);
  for (const [memberName, rule] of Object.entries((schema.rules[name] || {}).members || {})) {
    const flags = (rule.string ? 1 : 0) | (rule.reusable ? 2 : 0) | (rule.scriptstring ? 4 : 0);
    ruleRows.push(`  {${q(name)}, ${q(memberName)}, ${q(rule.count)}, ${q(rule.condition)}, ${q(rule.arraysize)}, ${q(rule.block)}, ${q(rule.allocalign)}, ${q(rule.assetref)}, ${flags}u}`);
  }
}

const lines = [
  '// Generated from COD4-Rewrite crates/t4/src/zone/schema.json. Do not edit by hand.',
  '#pragma once',
  '#include <cstdint>',
  'namespace t4schema {',
  'struct Type { const char* name; const char* kind; const char* of; const char* block; const char* reorder; uint32_t size, align, ptr, arr[2], forceAlign, memberStart, memberCount; };',
  'struct Member { const char* name; const char* type; uint32_t offset, size, ptr, arr[2], pointeeArr[2]; int32_t bits; uint32_t bitOffset; bool anon; };',
  'struct Rule { const char* type; const char* member; const char* count; const char* condition; const char* arraySize; const char* block; const char* allocAlign; const char* assetRef; uint8_t flags; };',
  'struct Enum { const char* name; int64_t value; };',
  'struct Asset { const char* type; const char* asset; };',
  `inline constexpr Type types[] = {\n${typeRows.join(',\n')}\n};`,
  `inline constexpr Member members[] = {\n${members.join(',\n')}\n};`,
  `inline constexpr Rule rules[] = {\n${ruleRows.join(',\n')}\n};`,
  `inline constexpr Enum enums[] = {\n${enumRows.map(([n, v]) => `  {${q(n)}, ${v}}`).join(',\n')}\n};`,
  `inline constexpr Asset assets[] = {\n${assetRows.map(([n, v]) => `  {${q(n)}, ${q(v)}}`).join(',\n')}\n};`,
  `inline constexpr uint32_t typeCount = ${types.length}u;`,
  `inline constexpr uint32_t memberCount = ${members.length}u;`,
  `inline constexpr uint32_t ruleCount = ${ruleRows.length}u;`,
  `inline constexpr uint32_t enumCount = ${enumRows.length}u;`,
  `inline constexpr uint32_t assetCount = ${assetRows.length}u;`,
  '}',
];
fs.writeFileSync(outputPath, lines.join('\n') + '\n');
console.log(`Wrote ${outputPath}: ${types.length} types, ${members.length} members, ${ruleRows.length} member rules, ${enumRows.length} enums`);

#!/usr/bin/env node
// Best-effort, source-derived native handler contract index. This is deliberately
// lexical: it records direct Scr_Get/Scr_Add use and nearby subsystem calls but
// does not claim AST, data-flow, reachability, or semantic-equivalence proof.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const sourceRoot = path.join(repo, 'src');
const input = path.join(repo, 'docs/reports/runtime_consolidation_20261122/evidence/final_source_native_audit_2026-11-23.json');
const outJson = path.join(repo, 'docs/reports/runtime_consolidation_20261122/evidence/sp_mp_native_handler_contracts_2026-11-23.json');
const outCsv = path.join(repo, 'docs/reports/runtime_consolidation_20261122/evidence/sp_mp_native_handler_contracts_2026-11-23.csv');
const audit = JSON.parse(fs.readFileSync(input, 'utf8'));

function maskCommentsAndStrings(text) {
  const chars = [...text];
  let i = 0;
  while (i < chars.length) {
    if (chars[i] === '/' && chars[i + 1] === '/') {
      while (i < chars.length && chars[i] !== '\n') chars[i++] = ' ';
    } else if (chars[i] === '/' && chars[i + 1] === '*') {
      chars[i++] = ' '; chars[i++] = ' ';
      while (i < chars.length && !(chars[i] === '*' && chars[i + 1] === '/')) {
        if (chars[i] !== '\n' && chars[i] !== '\r') chars[i] = ' ';
        i++;
      }
      if (i < chars.length) { chars[i++] = ' '; chars[i++] = ' '; }
    } else if (chars[i] === '"' || chars[i] === "'") {
      const quote = chars[i]; chars[i++] = ' ';
      while (i < chars.length) {
        if (chars[i] === '\\') { chars[i++] = ' '; if (i < chars.length) chars[i++] = ' '; continue; }
        if (chars[i] === quote) { chars[i++] = ' '; break; }
        if (chars[i] !== '\n' && chars[i] !== '\r') chars[i] = ' ';
        i++;
      }
    } else i++;
  }
  return chars.join('');
}

const fileCache = new Map();
function readSource(relative) {
  if (!relative) return null;
  const key = relative.replaceAll('\\', '/').replace(/^src\//, '');
  const full = path.join(sourceRoot, key);
  if (!fileCache.has(full)) fileCache.set(full, fs.existsSync(full) ? fs.readFileSync(full, 'utf8') : null);
  const source = fileCache.get(full);
  return source === null ? null : { source, relative: `src/${key}` };
}

function extractHandler(handler, relative) {
  const loaded = readSource(relative);
  if (!loaded) return { handler, source: relative || null, found: false, reason: 'translation unit unavailable' };
  const { source } = loaded;
  const masked = maskCommentsAndStrings(source);
  const escaped = handler.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const rx = new RegExp(`\\b${escaped}\\s*\\(([^;{}]*)\\)\\s*(?:const\\s*)?\\{`, 'g');
  const match = rx.exec(masked);
  if (!match) return { handler, source: loaded.relative, found: false, reason: 'definition not lexically located in provider translation unit' };
  const open = match.index + match[0].lastIndexOf('{');
  let depth = 0, close = -1;
  for (let i = open; i < masked.length; i++) {
    if (masked[i] === '{') depth++;
    else if (masked[i] === '}' && --depth === 0) { close = i; break; }
  }
  if (close < 0) return { handler, source: loaded.relative, found: false, reason: 'unbalanced body; lexical extraction stopped' };
  const body = source.slice(open + 1, close);
  const code = maskCommentsAndStrings(body);
  const line = source.slice(0, match.index).split('\n').length;
  const parameterAccesses = [];
  const getRx = /\b(Scr_Get(?:NumParam|Int|Float|String|ConstString|Vector|Entity|Object|IString|Pointer|Array|Function|Type|Anim|Script|ConstStringIncludeNull))\s*\(\s*(\d+)\s*\)/g;
  for (const m of code.matchAll(getRx)) parameterAccesses.push({ accessor: m[1], index: Number(m[2]) });
  const variableArityChecks = [...new Set([...code.matchAll(/\bScr_GetNumParam\s*\(/g)].map(() => 'Scr_GetNumParam'))];
  const returnPushes = [...new Set([...code.matchAll(/\b(Scr_Add[A-Za-z0-9_]+|Scr_MakeArray|Scr_AddArray|Scr_AddUndefined)\s*\(/g)].map(m => m[1]))];
  const errorCalls = [...new Set([...code.matchAll(/\b(Scr_Error|Scr_ParamError|Com_Error|Com_PrintWarning)\s*\(/g)].map(m => m[1]))];
  const likelySubsystemCalls = [...new Set([...code.matchAll(/\b((?:G|SV|Scr|Actor|Sentient|HudElem|XAnim|Dvar|DB|CM|Path|Vehicle|Turret|Client|Player|Com)_[A-Za-z0-9_]+)\s*\(/g)].map(m => m[1]))].slice(0, 40);
  const fieldsTouched = [...new Set([...code.matchAll(/\b(?:ent|self|player|actor|sentient|level|client)->([A-Za-z_][A-Za-z0-9_]*)/g)].map(m => m[1]))].slice(0, 60);
  return {
    handler, source: loaded.relative, definitionLine: line, found: true,
    cppParameterList: match[1].replace(/\s+/g, ' ').trim(),
    scriptArgumentAccesses: parameterAccesses,
    variableArityChecks,
    returnPushes,
    errorCalls,
    subsystemCalls: likelySubsystemCalls,
    receiverOrStateFieldsTouched: fieldsTouched,
    bodyLineCount: body.split('\n').length,
    extractionLimit: 'Lexical callsite summary only; overloads, helper semantics, control flow and transitive side effects need manual review.'
  };
}

const interfaceRows = [];
for (const item of audit.interfaces) {
  const providers = [];
  for (const registration of item.registrationEvidence.sp || []) {
    if (registration.handler) providers.push({ side: 'SP', provider: registration.provider, source: registration.source, handler: registration.handler });
  }
  for (const registration of item.registrationEvidence.mp || []) {
    if (registration.handler) providers.push({ side: 'MP', provider: registration.provider, source: registration.source, handler: registration.handler });
  }
  for (const handler of item.mp?.campaignHandlers || []) {
    if (handler && !providers.some(p => p.side === 'MP' && p.handler === handler)) {
      providers.push({ side: 'MP', provider: 'campaign resolver', source: 'game_mp/g_scr_main_mp.cpp', handler });
    }
  }
  const contracts = providers.map(p => ({ ...p, ...extractHandler(p.handler, p.source) }));
  interfaceRows.push({ name: item.name, category: item.category, receiverType: item.receiverType,
    sourceAuditClass: item.classification, sourceAuditRationale: item.classificationRationale,
    mpCampaignResolverStatus: item.mp?.campaignResolverStatus || 'missing/unresolved', providers: contracts,
    contractComparison: 'not automatically classified; compare each located handler and its helper call graph manually' });
}

function csvCell(value) {
  const text = typeof value === 'string' ? value : JSON.stringify(value);
  return `"${String(text ?? '').replaceAll('"', '""')}"`;
}
const flat = [];
for (const item of interfaceRows) {
  if (!item.providers.length) flat.push({ name: item.name, category: item.category, receiver: item.receiverType, side: 'none', provider: '', handler: '', source: '', definitionLine: '', found: false, cppParameters: '', scriptArgumentAccesses: '', returnPushes: '', errorCalls: '', subsystemCalls: '', stateFields: '', sourceAuditClass: item.sourceAuditClass, mpResolver: item.mpCampaignResolverStatus });
  for (const p of item.providers) flat.push({ name: item.name, category: item.category, receiver: item.receiverType, side: p.side, provider: p.provider, handler: p.handler, source: p.source, definitionLine: p.definitionLine ?? '', found: p.found, cppParameters: p.cppParameterList ?? '', scriptArgumentAccesses: p.scriptArgumentAccesses ?? [], returnPushes: p.returnPushes ?? [], errorCalls: p.errorCalls ?? [], subsystemCalls: p.subsystemCalls ?? [], stateFields: p.receiverOrStateFieldsTouched ?? [], sourceAuditClass: item.sourceAuditClass, mpResolver: item.mpCampaignResolverStatus });
}
const headers = Object.keys(flat[0] || {});
const csv = [headers.map(csvCell).join(','), ...flat.map(row => headers.map(key => csvCell(row[key])).join(','))].join('\r\n') + '\r\n';
const summary = {
  generatedFrom: input,
  sourceRevision: audit.sourceRevision,
  interfaces: interfaceRows.length,
  providerImplementations: flat.length,
  locatedProviderBodies: flat.filter(r => r.found).length,
  unlocatedProviderBodies: flat.filter(r => !r.found && r.handler).length,
  limitation: 'Lexical contract extraction is not an AST or semantic-equivalence audit. Direct Scr_Get/Scr_Add calls, selected error calls, state-field names and likely subsystem calls are evidence for manual review only.'
};
fs.writeFileSync(outJson, JSON.stringify({ summary, interfaces: interfaceRows }, null, 2) + '\n');
fs.writeFileSync(outCsv, csv);
process.stdout.write(`${JSON.stringify(summary, null, 2)}\n${outJson}\n${outCsv}\n`);

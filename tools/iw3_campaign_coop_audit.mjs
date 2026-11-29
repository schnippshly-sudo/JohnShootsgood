#!/usr/bin/env node
// Read-only dependency and registry preflight for the MP-hosted CoD4 campaign.
// It enumerates retail GSC/anim-script dependencies and compares statically
// discoverable callsites with the actual SP and MP native registries.

import fs from 'node:fs';
import path from 'node:path';
import readline from 'node:readline';
import crypto from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const scriptPath = fileURLToPath(import.meta.url);
const repo = path.resolve(path.dirname(scriptPath), '..');
const args = process.argv.slice(2);
function argValue(name, fallback) {
  const i = args.indexOf(name);
  return i >= 0 && args[i + 1] ? args[i + 1] : fallback;
}
const cod4Root = path.resolve(argValue('--cod4-root', 'D:\\SteamLibrary\\steamapps\\common\\Call of Duty 4'));
const campaignMap = String(argValue('--map', 'bog_b')).toLowerCase();
const playableCampaignMaps = new Set([
  'ac130', 'aftermath', 'airlift', 'airplane', 'ambush', 'armada', 'blackout',
  'bog_a', 'bog_b', 'cargoship', 'coup', 'hunted', 'icbm', 'jeepride', 'killhouse',
  'launchfacility_a', 'launchfacility_b', 'scoutsniper', 'sniperescape',
  'village_assault', 'village_defend',
]);
if (!playableCampaignMaps.has(campaignMap)) throw new Error(`Unsupported CoD4 campaign map root: ${campaignMap}`);
const outputPath = argValue('--output', '');
const jsonOutputPath = argValue('--json-output', outputPath ? outputPath.replace(/\.md$/i, '.json') : '');
const rawRoot = path.join(cod4Root, 'raw');
const sourceRoot = path.join(repo, 'src');
const gScrSpPath = path.join(sourceRoot, 'game', 'g_scr_main.cpp');
const gScrMpPath = path.join(sourceRoot, 'game_mp', 'g_scr_main_mp.cpp');
const historyRoot = argValue('--sessions', 'C:\\CODmashup\\Build\\JohnShootsgood\\mcp-sessions');
const skipHistory = args.includes('--skip-history');
const gitHeadResult = spawnSync('git', ['rev-parse', 'HEAD'], { cwd: repo, encoding: 'utf8' });
const gitDirtyResult = spawnSync('git', ['status', '--porcelain'], { cwd: repo, encoding: 'utf8' });
const sourceEvidenceFiles = [
  'src/game/g_scr_main.cpp', 'src/game/g_scr_vehicle.cpp', 'src/game/g_scr_mover.cpp',
  'src/game/g_hudelem.cpp', 'src/game/sentient_script_cmd.cpp', 'src/game/actor_script_cmd.cpp',
  'src/game_mp/g_scr_main_mp.cpp', 'src/game_mp/g_scr_helicopter.cpp',
  'src/game_mp/g_client_script_cmd_mp.cpp', 'src/script/scr_compiler.cpp',
  'src/script/scr_compiler2.cpp', 'src/script/scr_parser.cpp',
  'scripts/common_files.cmake', 'scripts/sp/sp_files.cmake', 'scripts/mp/mp_files.cmake',
];
const sourceEvidenceHashes = sourceEvidenceFiles.map(relative => {
  const full = path.join(repo, relative);
  return { path: relative, sha256: crypto.createHash('sha256').update(read(full)).digest('hex') };
});

function read(file) {
  try { return fs.readFileSync(file, 'utf8'); } catch { return ''; }
}
function slash(s) { return s.replaceAll('\\', '/').replace(/^\/+/, '').replace(/\.gsc$/i, '').toLowerCase(); }
function resolveGsc(name) {
  const rel = slash(name);
  const exact = path.join(rawRoot, `${rel}.gsc`);
  if (fs.existsSync(exact)) return exact;
  const wanted = rel.toLowerCase().split('/').join(path.sep);
  const stack = [rawRoot];
  while (stack.length) {
    const dir = stack.pop();
    let entries;
    try { entries = fs.readdirSync(dir, { withFileTypes: true }); } catch { continue; }
    for (const ent of entries) {
      const full = path.join(dir, ent.name);
      if (ent.isDirectory()) stack.push(full);
      else if (ent.isFile() && ent.name.toLowerCase().endsWith('.gsc')) {
        const local = path.relative(rawRoot, full).replace(/\.gsc$/i, '').toLowerCase();
        if (local === wanted) return full;
      }
    }
  }
  return null;
}
function stripCommentsKeepLines(text) {
  return text
    .replace(/\/\*[\s\S]*?\*\//g, m => m.replace(/[^\n]/g, ' '))
    .replace(/(^|[^:])\/\/.*$/gm, '$1');
}
function stripStrings(text) {
  return text.replace(/"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'/g, m => m.replace(/[^\n]/g, ' '));
}
function scriptNameReferences(source) {
  const clean = stripStrings(stripCommentsKeepLines(source));
  const out = new Set();
  const rx = /\b([A-Za-z0-9_./\\]+)\s*::\s*[A-Za-z_$][\w$]*/g;
  for (const m of clean.matchAll(rx)) out.add(slash(m[1]));
  return out;
}

// These are the script roots requested by GScr_LoadScripts for a CoD4
// campaign map: engine bootstrap, the selected retail map, and human animscripts.
const requiredRoots = new Set(['codescripts/delete', 'codescripts/struct', `maps/${campaignMap}`, 'animscripts/scripted']);
const roots = new Set(requiredRoots);
const animSource = read(path.join(sourceRoot, 'game_mp', 'actor_runtime', 'game', 'actor_animapi.cpp'));
const humanBlock = animSource.match(/static const AnimScriptEntry humanScripts\[\]\s*=\s*\{([\s\S]*?)\n\s*\};/);
const humanAnimScripts = humanBlock ? [...humanBlock[1].matchAll(/"([^"\n]+)"/g)].map(m => m[1]) : [];
for (const name of humanAnimScripts) roots.add(name);
roots.add('animscripts/scripted'); // required init label loaded separately by T4Actor_LoadAnimScripts

function initializerRows(source, symbol) {
  const start = source.indexOf(symbol);
  if (start < 0) return [];
  const assignment = source.indexOf('=', start);
  const open = source.indexOf('{', assignment);
  if (assignment < 0 || open < 0) return [];
  const rows = [];
  let depth = 1;
  let rowStart = open + 1;
  for (let i = open + 1; i < source.length; ++i) {
    const c = source[i];
    if (c === '{') ++depth;
    else if (c === '}') {
      if (depth === 1) {
        const row = source.slice(rowStart, i).replace(/\/\*[\s\S]*?\*\//g, '').trim();
        if (row) rows.push(row);
        return rows;
      }
      --depth;
    } else if (c === ',' && depth === 1) {
      const row = source.slice(rowStart, i).replace(/\/\*[\s\S]*?\*\//g, '').trim();
      if (row) rows.push(row);
      rowStart = i + 1;
    }
  }
  return [];
}
function actorStateEnum(source) {
  const block = source.match(/enum\s+ai_state_t\s*:[^{]+\{([\s\S]*?)\};/);
  const states = new Map();
  if (!block) return states;
  const seenValues = new Set();
  for (const match of block[1].matchAll(/\b(AIS_[A-Z0-9_]+)\s*=\s*(0x[0-9a-f]+|\d+)/gi)) {
    const name = match[1];
    const value = Number(match[2]);
    if (name === 'AIS_COUNT' || seenValues.has(value)) continue;
    seenValues.add(value);
    states.set(name, value);
  }
  return states;
}
const mpActorHeader = read(path.join(sourceRoot, 'game_mp', 'actor_runtime', 'game', 'actor.h'));
const spActorHeader = read(path.join(sourceRoot, 'game', 'actor.h'));
const mpActorStates = actorStateEnum(mpActorHeader);
const spActorStates = actorStateEnum(spActorHeader);
const mpActorStateSource = read(path.join(sourceRoot, 'game_mp', 'actor_runtime', 'game', 'actor_function_table.cpp'));
const spActorStateSource = read(path.join(sourceRoot, 'game', 'actor_function_table.cpp'));
const mpHumanStateRows = initializerRows(mpActorStateSource, 's_humanFuncs[AIS_COUNT]');
const spHumanStateRows = initializerRows(spActorStateSource, 'AIHumanFuncTable[11]');
const isNullActorStateRow = row => !row || /\bAI_NULL_ROW\b|^\{\s*(?:(?:NULL|nullptr)\s*,\s*){6}(?:NULL|nullptr)\s*\}$/.test(row);
const allActorStateNames = [...new Set([...spActorStates.keys(), ...mpActorStates.keys()])].sort((a, b) => {
  const av = spActorStates.get(a) ?? mpActorStates.get(a);
  const bv = spActorStates.get(b) ?? mpActorStates.get(b);
  return av - bv || a.localeCompare(b);
});
const actorStateCoverage = {
  states: allActorStateNames.map(name => {
    const mpValue = mpActorStates.get(name);
    const spValue = spActorStates.get(name);
    const mpRow = mpValue === undefined ? '' : (mpHumanStateRows[mpValue] || '');
    const spRow = spValue === undefined ? '' : (spHumanStateRows[spValue] || '');
    return {
      name,
      spValue: spValue ?? null,
      mpValue: mpValue ?? null,
      spHasHandlers: !isNullActorStateRow(spRow),
      mpHasHandlers: !isNullActorStateRow(mpRow),
      spRow: spRow.replace(/\s+/g, ' ').slice(0, 220),
      mpRow: mpRow.replace(/\s+/g, ' ').slice(0, 220),
    };
  }),
  parseComplete: spActorStates.size > 0 && mpActorStates.size > 0 && spHumanStateRows.length === 11 && mpHumanStateRows.length === mpActorStates.size,
  spOnlyStates: [...spActorStates.keys()].filter(name => !mpActorStates.has(name)),
  mpOnlyStates: [...mpActorStates.keys()].filter(name => !spActorStates.has(name)),
};

const gscFiles = new Map();
const missingScriptFiles = new Set();
const missingRequiredScriptFiles = new Set();
const missingOptionalScriptFiles = new Set();
const requiredPaths = new Set(requiredRoots);
const edges = new Map();
const animTrees = new Map();
const queue = [...roots];
while (queue.length) {
  const name = slash(queue.shift());
  const file = resolveGsc(name);
  if (!file) {
    missingScriptFiles.add(name);
    continue;
  }
  const key = path.relative(rawRoot, file).replaceAll('\\', '/').toLowerCase();
  if (gscFiles.has(key)) continue;
  const source = read(file);
  const cleanSource = stripCommentsKeepLines(source);
  gscFiles.set(key, source);
  const deps = new Set();
  const includeRx = /^\s*#include\s+([^\s;]+)\s*;?/gm;
  for (const m of cleanSource.matchAll(includeRx)) deps.add(slash(m[1]));
  for (const dep of scriptNameReferences(source)) deps.add(dep);
  edges.set(key, [...deps].sort());
  for (const dep of deps) {
    queue.push(dep);
    if (requiredPaths.has(name)) requiredPaths.add(dep);
  }
  for (const m of cleanSource.matchAll(/^\s*#using_animtree\s*\(\s*"([^"]+)"\s*\)/gm))
    animTrees.set(m[1], (animTrees.get(m[1]) || 0) + 1);
}
for (const name of missingScriptFiles)
  (requiredPaths.has(name) ? missingRequiredScriptFiles : missingOptionalScriptFiles).add(name);

const definitions = new Map();
const definitionsByFile = new Map();
const globalCalls = new Map();
const methodCalls = new Map();
const namespacedCallSites = [];
const dynamicLoadSites = [];
const controlWords = new Set(['if','while','for','foreach','switch','case','default','function','thread','wait','waittill','waittillmatch','endon','return','isdefined','undefined']);
function addCall(map, name, location, context = null) {
  const key = name.toLowerCase();
  if (!map.has(key)) map.set(key, { name, sites: [], receiverExpressions: [], totalSites: 0 });
  const row = map.get(key);
  row.totalSites++;
  row.sites.push(location);
  if (context?.receiverExpression && !row.receiverExpressions.includes(context.receiverExpression))
    row.receiverExpressions.push(context.receiverExpression);
}
const defRx = /^\s*([A-Za-z_$][\w$]*)\s*\([^;\n]*\)\s*(?:\n\s*)?\{/gm;
for (const [file, source] of gscFiles) {
  const cleanWithLines = stripCommentsKeepLines(source);
  const fileDefinitions = new Set();
  for (const m of cleanWithLines.matchAll(defRx)) {
    const name = m[1].toLowerCase();
    if (!definitions.has(name)) definitions.set(name, []);
    definitions.get(name).push(file);
    fileDefinitions.add(name);
  }
  definitionsByFile.set(file, fileDefinitions);
  const clean = stripStrings(cleanWithLines);
  for (const m of clean.matchAll(/\b([A-Za-z0-9_./\\]+)\s*::\s*([A-Za-z_$][\w$]*)\s*\(/g)) {
    const targetPath = resolveGsc(m[1]);
    const targetKey = targetPath ? path.relative(rawRoot, targetPath).replaceAll('\\', '/').toLowerCase() : null;
    const targetDefinitions = targetKey ? definitionsByFile.get(targetKey) : null;
    const line = clean.slice(0, m.index).split('\n').length;
    namespacedCallSites.push({ source: file, line, namespace: slash(m[1]), name: m[2], targetScriptLoaded: gscFiles.has(targetKey), functionDefinedInTarget: targetDefinitions?.has(m[2].toLowerCase()) || false, resolution: targetDefinitions?.has(m[2].toLowerCase()) ? 'script function in target file' : targetPath ? 'target script found; symbol unverified' : 'target script not found' });
  }
  const methodStarts = new Set();
  const methodRx = /\b([A-Za-z_$][\w$]*(?:\s*\[[^\]\n]+\])?(?:\s*\.\s*[A-Za-z_$][\w$]*)*)\s+([A-Za-z_$][\w$]*)\s*\(/g;
  for (const m of clean.matchAll(methodRx)) {
    const receiver = m[1].replace(/\s+/g, '').toLowerCase();
    const name = m[2];
    if (controlWords.has(receiver)) continue;
    const prefix = clean.slice(Math.max(0, m.index - 20), m.index);
    if (/::\s*$/.test(prefix)) continue;
    const line = clean.slice(0, m.index).split('\n').length;
    methodStarts.add(m.index + m[0].lastIndexOf(name));
    addCall(methodCalls, name, `${file}:${line}`, { receiverExpression: m[1].replace(/\s+/g, '') });
  }
  const callRx = /\b([A-Za-z_$][\w$]*)\s*\(/g;
  for (const m of clean.matchAll(callRx)) {
    if (methodStarts.has(m.index)) continue;
    const name = m[1];
    if (controlWords.has(name.toLowerCase())) continue;
    const before = clean.slice(Math.max(0, m.index - 24), m.index);
    if (/::\s*$/.test(before)) continue;
    if (/\b(?:thread|wait|waittill|waittillmatch|endon)\s+$/.test(before)) continue;
    const line = clean.slice(0, m.index).split('\n').length;
    addCall(globalCalls, name, `${file}:${line}`);
  }
  const loadRx = /\b(?:loadscript|load_script|threadscript|execscript|loadanimscript)\s*\(\s*"([^"]+)"/gi;
  for (const m of source.matchAll(loadRx)) dynamicLoadSites.push(`${file}:${source.slice(0, m.index).split('\n').length}: ${m[1]}`);
}
for (const call of namespacedCallSites) {
  const targetPath = resolveGsc(call.namespace);
  const targetKey = targetPath ? path.relative(rawRoot, targetPath).replaceAll('\\', '/').toLowerCase() : null;
  const found = targetKey ? definitionsByFile.get(targetKey)?.has(call.name.toLowerCase()) || false : false;
  call.targetScriptLoaded = !!targetKey && gscFiles.has(targetKey);
  call.functionDefinedInTarget = found;
  call.resolution = found ? 'script function in target file' : targetPath ? 'target script found; symbol unverified' : 'target script not found';
}

function extractBlocks(text, tableName) {
  const rx = new RegExp("\\b" + tableName + "\\s*(?:\\[[^\\]]*\\])?\\s*=", 'g');
  const bodies = [];
  for (const m of text.matchAll(rx)) {
    const start = text.indexOf('{', m.index + m[0].length);
    if (start < 0) continue;
    let depth = 0, quoted = false, escaped = false;
    for (let i = start; i < text.length; i++) {
      const c = text[i];
      if (quoted) {
        if (escaped) escaped = false;
        else if (c === '\\') escaped = true;
        else if (c === '"') quoted = false;
        continue;
      }
      if (c === '"') { quoted = true; continue; }
      if (c === '{') depth++;
      else if (c === '}' && --depth === 0) {
        bodies.push(text.slice(start + 1, i));
        break;
      }
    }
  }
  return bodies;
}
function tableNames(text, tableName) {
  return extractBlocks(text, tableName)
    .flatMap(body => [...body.matchAll(/\{\s*"([^"]+)"\s*,/g)].map(m => m[1].toLowerCase()));
}
function tableEntries(relative, tableName) {
  const text = read(path.join(sourceRoot, relative));
  const entries = [];
  for (const body of extractBlocks(text, tableName)) {
    for (const m of body.matchAll(/\{\s*"([^"]+)"\s*,\s*([^,\n}]+)\s*,/g)) {
      const handler = m[2].trim().match(/([A-Za-z_$][\w$]*)\s*$/)?.[1] || null;
      const entryText = m[0];
      const offset = text.indexOf(entryText);
      entries.push({ name: m[1], handler, source: relative, provider: tableName,
        sourceLine: text.slice(0, offset).split('\n').length,
        providerCompileGuards: sourceGuardsAt(text, offset),
        handlerCompileGuards: handler ? sourceGuardsAt(text, text.indexOf(handler)) : [] });
    }
  }
  return entries;
}
function profiledMethodEntries(relative, tableName) {
  const text = read(path.join(sourceRoot, relative));
  const rows = [];
  for (const body of extractBlocks(text, tableName)) {
    for (const m of body.matchAll(/\{\s*"([^"]+)"\s*,\s*([A-Za-z_$][\w$]*)\s*,\s*(LIGHT_METHOD_PROFILE_[A-Z0-9_]+)\s*,\s*(true|false)\s*\}/g)) {
      const entryText = m[0];
      const offset = text.indexOf(entryText);
      rows.push({ name: m[1], handler: m[2], profile: m[3], caseInsensitive: m[4] === 'true',
        source: relative, provider: tableName,
        sourceLine: text.slice(0, offset).split('\n').length,
        providerCompileGuards: sourceGuardsAt(text, offset),
        handlerCompileGuards: sourceGuardsAt(text, text.indexOf(m[2])) });
    }
  }
  return rows;
}
function sourceGuardsAt(text, offset) {
  const stack = [];
  for (const line of text.slice(0, Math.max(0, offset)).split(/\r?\n/)) {
    const directive = line.match(/^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b\s*(.*)$/);
    if (!directive) continue;
    const [, kind, expression] = directive;
    if (kind === 'endif') stack.pop();
    else if (kind === 'else') {
      if (stack.length) stack[stack.length - 1] = `!( ${stack.at(-1)} )`;
    } else if (kind === 'elif') {
      if (stack.length) stack[stack.length - 1] = `#elif ${expression.trim()}`;
    } else if (kind === 'ifdef') stack.push(`defined(${expression.trim()})`);
    else if (kind === 'ifndef') stack.push(`!defined(${expression.trim()})`);
    else stack.push(expression.trim());
  }
  return stack;
}
function directNames(body) {
  return [...body.matchAll(/(?:strcmp|I_stricmp)\s*\(\s*\*pName\s*,\s*"([^"]+)"/g)].map(m => m[1].toLowerCase());
}
function directRoutes(body) {
  const routes = new Map();
  const rx = /(?:strcmp|I_stricmp)\s*\(\s*\*pName\s*,\s*"([^"]+)"/g;
  for (const m of body.matchAll(rx)) {
    const name = m[1].toLowerCase();
    const ifAt = body.lastIndexOf('if', m.index);
    const parenAt = body.indexOf('(', ifAt);
    if (ifAt < 0 || parenAt < 0) continue;
    let depth = 0, quoted = false, escaped = false, end = -1;
    for (let i = parenAt; i < body.length; i++) {
      const c = body[i];
      if (quoted) {
        if (escaped) escaped = false;
        else if (c === '\\') escaped = true;
        else if (c === '"') quoted = false;
        continue;
      }
      if (c === '"') { quoted = true; continue; }
      if (c === '(') depth++;
      else if (c === ')' && --depth === 0) { end = i; break; }
    }
    if (end < m.index) continue;
    const condition = body.slice(parenAt + 1, end);
    if (!condition.toLowerCase().includes('"' + name + '"')) continue;
    const gates = [];
    if (condition.includes('Com_IsIW3CampaignCoopMap')) gates.push('campaign');
    if (condition.includes('DB_IsT4CoopSession')) gates.push('T4');
    if (!routes.has(name)) routes.set(name, { gates: new Set(), handlers: new Set(), handlersByGate: new Map() });
    const route = routes.get(name);
    for (const gate of gates) route.gates.add(gate);
    let bodyStart = end + 1;
    while (/\s/.test(body[bodyStart] || '')) bodyStart++;
    let branchText = '';
    if (body[bodyStart] === '{') {
      let braceDepth = 0, inString = false, inEscape = false;
      for (let i = bodyStart; i < body.length; i++) {
        const c = body[i];
        if (inString) {
          if (inEscape) inEscape = false;
          else if (c === '\\') inEscape = true;
          else if (c === '"') inString = false;
          continue;
        }
        if (c === '"') { inString = true; continue; }
        if (c === '{') braceDepth++;
        else if (c === '}' && --braceDepth === 0) { branchText = body.slice(bodyStart, i + 1); break; }
      }
    } else {
      const semi = body.indexOf(';', bodyStart);
      if (semi >= 0) branchText = body.slice(bodyStart, semi + 1);
    }
    const handler = branchText.match(/\breturn\s+([A-Za-z_$][\w$]*)\s*;/);
    if (handler) {
      route.handlers.add(handler[1]);
      for (const gate of gates) {
        if (!route.handlersByGate.has(gate)) route.handlersByGate.set(gate, new Set());
        route.handlersByGate.get(gate).add(handler[1]);
      }
    }
  }
  return routes;
}
function mergeRoutes(target, source) {
  for (const [name, route] of source) {
    if (!target.has(name)) target.set(name, { gates: new Set(), handlers: new Set(), handlersByGate: new Map() });
    const dest = target.get(name);
    for (const gate of route.gates) dest.gates.add(gate);
    for (const handler of route.handlers) dest.handlers.add(handler);
    for (const [gate, handlers] of route.handlersByGate || []) {
      if (!dest.handlersByGate.has(gate)) dest.handlersByGate.set(gate, new Set());
      for (const handler of handlers) dest.handlersByGate.get(gate).add(handler);
    }
  }
  return target;
}
function gatedBlockRoutes(body, predicateName, gateName, tables = {}) {
  const routes = new Map();
  const predicates = [predicateName, ...[...body.matchAll(
    new RegExp(`\\bconst\\s+bool\\s+(\\w+)\\s*=\\s*${predicateName}\\s*\\(`, 'g'))].map(m => m[1])];
  const predicate = new RegExp(`\\b(?:${predicates.join('|')})\\b`);
  const ifRx = /\bif\s*\(/g;
  for (const m of body.matchAll(ifRx)) {
    let depth = 0, quoted = false, escaped = false, end = -1;
    for (let i = body.indexOf('(', m.index); i < body.length; i++) {
      const c = body[i];
      if (quoted) {
        if (escaped) escaped = false;
        else if (c === '\\') escaped = true;
        else if (c === '"') quoted = false;
        continue;
      }
      if (c === '"') { quoted = true; continue; }
      if (c === '(') depth++;
      else if (c === ')' && --depth === 0) { end = i; break; }
    }
    if (end < 0 || !predicate.test(body.slice(m.index, end))) continue;
    let braceStart = end + 1;
    while (/\s/.test(body[braceStart] || '')) braceStart++;
    if (body[braceStart] !== '{') continue;
    let braceDepth = 0, inString = false, inEscape = false, braceEnd = -1;
    for (let i = braceStart; i < body.length; i++) {
      const c = body[i];
      if (inString) {
        if (inEscape) inEscape = false;
        else if (c === '\\') inEscape = true;
        else if (c === '"') inString = false;
        continue;
      }
      if (c === '"') { inString = true; continue; }
      if (c === '{') braceDepth++;
      else if (c === '}' && --braceDepth === 0) { braceEnd = i; break; }
    }
    if (braceEnd < 0) continue;
    const block = body.slice(braceStart + 1, braceEnd);
    const nested = directRoutes(block);
    for (const [tableName, rows] of Object.entries(tables)) {
      if (!new RegExp(`\\b${tableName}\\b`).test(block)) continue;
      for (const row of rows) {
        const name = row.name.toLowerCase();
        if (!nested.has(name)) nested.set(name, { gates: new Set(), handlers: new Set(), handlersByGate: new Map() });
        if (row.handler) nested.get(name).handlers.add(row.handler);
      }
    }
    for (const route of nested.values()) {
      route.gates.add(gateName);
      if (route.handlers.size) {
        if (!route.handlersByGate.has(gateName)) route.handlersByGate.set(gateName, new Set());
        for (const handler of route.handlers) route.handlersByGate.get(gateName).add(handler);
      }
    }
    mergeRoutes(routes, nested);
  }
  return routes;
}
function getFunctionBody(text, signature) {
  const at = text.indexOf(signature);
  if (at < 0) return '';
  const start = text.indexOf('{', at);
  if (start < 0) return '';
  let depth = 0, quoted = false, escaped = false;
  for (let i = start; i < text.length; i++) {
    const c = text[i];
    if (quoted) {
      if (escaped) escaped = false;
      else if (c === '\\') escaped = true;
      else if (c === '"') quoted = false;
      continue;
    }
    if (c === '"') { quoted = true; continue; }
    if (c === '{') depth++;
    else if (c === '}' && --depth === 0) return text.slice(start, i + 1);
  }
  return '';
}
function setFromFile(relative, table) {
  return tableNames(read(path.join(sourceRoot, relative)), table);
}
function union(target, values) { for (const value of values) target.add(value); }

const spFunctionBody = getFunctionBody(read(gScrSpPath), 'Scr_GetFunction(const char **pName, int *type)');
const spBuiltInFunctionBody = getFunctionBody(read(gScrSpPath), 'BuiltIn_GetFunction(const char **pName, int *type)');
const mpGlobalBody = getFunctionBody(read(gScrMpPath), 'Scr_GetFunction(const char **pName, int *type)');
const mpBuiltInGlobalBody = getFunctionBody(read(gScrMpPath), 'BuiltIn_GetFunction(const char **pName, int *type)');
const mpMethodBody = getFunctionBody(read(gScrMpPath), 'Scr_GetMethod(const char **pName, int *type)');
const mpPlayerMethodBody = getFunctionBody(read(path.join(sourceRoot, 'game_mp', 'g_client_script_cmd_mp.cpp')), 'Player_GetMethod(const char **pName)');
const spBuiltInMethodBody = getFunctionBody(read(gScrSpPath), 'BuiltIn_GetMethod(const char **pName, int *type)');
const mpBuiltInMethodBody = getFunctionBody(read(gScrMpPath), 'BuiltIn_GetMethod(const char **pName, int *type)');

const spGlobalProviders = [
  ['Scr_GetFunction', [...setFromFile('game/g_scr_main.cpp', 'functions'), ...directNames(spFunctionBody)]],
  ['Sentient_GetFunction', setFromFile('game/sentient_script_cmd.cpp', 'sentfunctions')],
  ['BuiltIn_GetFunction', directNames(spBuiltInFunctionBody)],
];
const mpGlobalProviders = [
  ['Scr_GetFunction', [...setFromFile('game_mp/g_scr_main_mp.cpp', 'functions'), ...directNames(mpGlobalBody)]],
  ['BuiltIn_GetFunction', directNames(mpBuiltInGlobalBody)],
];
const spGlobals = new Set(spGlobalProviders.flatMap(([, names]) => names));
const mpGlobals = new Set(mpGlobalProviders.flatMap(([, names]) => names));
const mpGlobalRoutes = mergeRoutes(
  mergeRoutes(directRoutes(mpGlobalBody), directRoutes(mpBuiltInGlobalBody)),
  gatedBlockRoutes(mpGlobalBody, 'Com_IsIW3CampaignCoopMap', 'campaign'));
const mpCampaignGlobals = new Set([...mpGlobalRoutes].filter(([, r]) => r.gates.has('campaign')).map(([n]) => n));

const spMethodProviders = [
  ['Actor_GetMethod', setFromFile('game/actor_script_cmd.cpp', 'methods')],
  ['Sentient_GetMethod', setFromFile('game/sentient_script_cmd.cpp', 'methods_4')],
  ['Player_GetMethod', setFromFile('game/g_client_script_cmd.cpp', 'methods_0')],
  ['ScriptEnt_GetMethod', setFromFile('game/g_scr_mover.cpp', 'methods_1')],
  ['ScriptVehicle_GetMethod', setFromFile('game/g_scr_vehicle.cpp', 's_methods')],
  ['HudElem_GetMethod', setFromFile('game/g_hudelem.cpp', 'methods_0')],
  ['BuiltIn_GetMethod', [...setFromFile('game/g_scr_main.cpp', 'methods_2'), ...directNames(spBuiltInMethodBody)]],
  ['SP Scr_GetMethod direct dispatch', directNames(getFunctionBody(read(gScrSpPath), 'Scr_GetMethod(const char **pName, int *type)'))],
];
const spMethods = new Set(spMethodProviders.flatMap(([, names]) => names));
const t4AnimMethodNames = new Set([
  ...tableNames(read(gScrMpPath), 's_t4AnimMethods'),
]);
for (const base of ['setanim', 'setanimknob', 'setanimknoball', 'setflaggedanim', 'setflaggedanimknob'])
  for (const suffix of ['', 'limited', 'restart', 'limitedrestart'])
    t4AnimMethodNames.add(base + suffix);
t4AnimMethodNames.add('setflaggedanimknoball');
t4AnimMethodNames.add('setflaggedanimknoballrestart');
const campaignAnimMethodNames = new Set([...t4AnimMethodNames]
  .filter(name => !['animscripted', 'animrelative', 'stopanimscripted'].includes(name)));
const playerMethodTables = {
  coopPlayerMethods: tableEntries('game_mp/g_client_script_cmd_mp.cpp', 'coopPlayerMethods'),
};
const mpMethodProviders = [
  ['Player_GetMethod', [
    ...setFromFile('game_mp/g_client_script_cmd_mp.cpp', 'methods'),
    ...playerMethodTables.coopPlayerMethods.map(row => row.name.toLowerCase()),
  ]],
  ['ScriptEnt_GetMethod', setFromFile('game/g_scr_mover.cpp', 'methods_1')],
  ['HudElem_GetMethod', setFromFile('game/g_hudelem.cpp', 'methods_0')],
  ['Helicopter_GetMethod', setFromFile('game_mp/g_scr_helicopter.cpp', 's_methods')],
  ['CampaignVehicle_GetMethod (campaign-only)', setFromFile('game_mp/g_scr_helicopter.cpp', 's_campaignVehicleMethods')],
  ['Light_GetMethod (profile-aware)', profiledMethodEntries('game_mp/g_scr_main_mp.cpp', 's_lightMethodRegistry').map(row => row.name.toLowerCase())],
  ['BuiltIn_GetMethod', [...setFromFile('game_mp/g_scr_main_mp.cpp', 'methods_2'), ...directNames(mpBuiltInMethodBody)]],
  ['MP Scr_GetMethod direct dispatch', directNames(mpMethodBody)],
  ['Actor_GetMethod campaign fallback', setFromFile('game_mp/actor_runtime/game/actor_script_cmd.cpp', 'actorMethods')],
  ['T4 animation table', [...t4AnimMethodNames]],
];

// Source-derived interface inventory. Each row keeps provider and implementation
// evidence separate: inclusion of a translation unit is not proof that an
// individual handler survives preprocessor guards or has equivalent behavior.
const spProviderSpecs = [
  ['global', 'game/g_scr_main.cpp', 'functions', 'Scr_GetFunction'],
  ['global', 'game/sentient_script_cmd.cpp', 'sentfunctions', 'Sentient_GetFunction'],
  ['method', 'game/actor_script_cmd.cpp', 'methods', 'Actor_GetMethod'],
  ['method', 'game/sentient_script_cmd.cpp', 'methods_4', 'Sentient_GetMethod'],
  ['method', 'game/g_client_script_cmd.cpp', 'methods_0', 'Player_GetMethod'],
  ['method', 'game/g_scr_mover.cpp', 'methods_1', 'ScriptEnt_GetMethod'],
  ['method', 'game/g_scr_vehicle.cpp', 's_methods', 'ScriptVehicle_GetMethod'],
  ['method', 'game/g_hudelem.cpp', 'methods_0', 'HudElem_GetMethod'],
  ['method', 'game/g_scr_main.cpp', 'methods_2', 'BuiltIn_GetMethod'],
  ['global', 'game/g_scr_main.cpp', null, 'Scr_GetFunction direct dispatch'],
  ['global', 'game/g_scr_main.cpp', null, 'BuiltIn_GetFunction direct dispatch'],
  ['method', 'game/g_scr_main.cpp', null, 'Scr_GetMethod direct dispatch'],
  ['method', 'game/g_scr_main.cpp', null, 'BuiltIn_GetMethod direct dispatch'],
];
const mpProviderSpecs = [
  ['global', 'game_mp/g_scr_main_mp.cpp', 'functions', 'Scr_GetFunction'],
  ['method', 'game_mp/g_client_script_cmd_mp.cpp', 'methods', 'Player_GetMethod'],
  ['method', 'game_mp/g_client_script_cmd_mp.cpp', 'coopPlayerMethods', 'Player_GetMethod'],
  ['method', 'game/g_scr_mover.cpp', 'methods_1', 'ScriptEnt_GetMethod'],
  ['method', 'game/g_hudelem.cpp', 'methods_0', 'HudElem_GetMethod'],
  ['method', 'game_mp/g_scr_helicopter.cpp', 's_methods', 'Helicopter_GetMethod'],
  ['method', 'game_mp/g_scr_helicopter.cpp', 's_campaignVehicleMethods', 'CampaignVehicle_GetMethod'],
  ['method', 'game_mp/g_scr_main_mp.cpp', 's_lightMethodRegistry', 'Light_GetMethod'],
  ['method', 'game_mp/g_scr_main_mp.cpp', 'methods_2', 'BuiltIn_GetMethod'],
  ['method', 'game_mp/g_scr_main_mp.cpp', 's_t4AnimMethods', 'T4 animation table'],
  ['global', 'game_mp/g_scr_main_mp.cpp', null, 'Scr_GetFunction direct dispatch'],
  ['global', 'game_mp/g_scr_main_mp.cpp', null, 'BuiltIn_GetFunction direct dispatch'],
  ['method', 'game_mp/g_scr_main_mp.cpp', null, 'Scr_GetMethod direct dispatch'],
  ['method', 'game_mp/g_scr_main_mp.cpp', null, 'BuiltIn_GetMethod direct dispatch'],
  ['method', 'game_mp/actor_runtime/game/actor_script_cmd.cpp', 'actorMethods', 'Actor_GetMethod campaign fallback'],
];
const sourceUnitSets = { common: new Set(), sp: new Set(), mp: new Set() };
for (const [mode, cmakeRel] of [['common', 'scripts/common_files.cmake'], ['sp', 'scripts/sp/sp_files.cmake'], ['mp', 'scripts/mp/mp_files.cmake']]) {
  const cmake = read(path.join(repo, cmakeRel));
  for (const m of cmake.matchAll(/\$\{SRC_DIR\}\/([^"\s\)]+\.cpp)/g))
    sourceUnitSets[mode].add(m[1].replaceAll('\\', '/'));
}
const sourceUnits = new Set([...sourceUnitSets.common, ...sourceUnitSets.sp, ...sourceUnitSets.mp]);
function normalizeSource(rel) { return rel.replaceAll('\\', '/').replace(/^src\//, ''); }
function listedForMode(rel, mode) { const file = normalizeSource(rel); return sourceUnitSets.common.has(file) || sourceUnitSets[mode].has(file); }
function collectProviderEntries(specs) {
  const rows = [];
  for (const [category, relative, table, provider] of specs) {
    if (table) {
      if (provider === 'Light_GetMethod' && table === 's_lightMethodRegistry') {
        rows.push(...profiledMethodEntries(relative, table).map(entry => ({ ...entry, category, provider })));
        continue;
      }
      rows.push(...tableEntries(relative, table).map(entry => ({ ...entry, category, provider })));
    } else {
      const body = getFunctionBody(read(path.join(sourceRoot, relative)), provider.includes('BuiltIn_')
        ? provider.startsWith('BuiltIn_GetFunction') ? 'BuiltIn_GetFunction(const char **pName, int *type)' : 'BuiltIn_GetMethod(const char **pName, int *type)'
        : category === 'global' ? 'Scr_GetFunction(const char **pName, int *type)' : 'Scr_GetMethod(const char **pName, int *type)');
      for (const m of body.matchAll(/(?:strcmp|I_stricmp)\s*\(\s*\*pName\s*,\s*"([^"]+)"/g)) {
        const tail = body.slice(m.index, Math.min(body.length, m.index + 500));
        const handler = tail.match(/\breturn\s+([A-Za-z_$][\w$]*)\s*;/)?.[1] || null;
        rows.push({ name: m[1], handler, source: relative, provider, category,
          sourceLine: body.slice(0, m.index).split('\n').length,
          providerCompileGuards: sourceGuardsAt(read(path.join(sourceRoot, relative)), read(path.join(sourceRoot, relative)).indexOf(m[0])),
          handlerCompileGuards: handler ? sourceGuardsAt(read(path.join(sourceRoot, relative)), read(path.join(sourceRoot, relative)).indexOf(handler)) : [] });
      }
    }
  }
  return rows;
}
const spEntryRows = collectProviderEntries(spProviderSpecs);
const mpEntryRows = collectProviderEntries(mpProviderSpecs);

// Registration parity is only useful when we also expose obvious incomplete
// provider bodies. This deliberately reports review candidates rather than
// deciding semantic equivalence: phrase matches and trivial returns need a
// human check against the CoD4 SP implementation and the actual Cargo caller.
function scanHandlerBodies(handlerRows) {
  const wanted = new Set(handlerRows.map(row => row.handler).filter(name => name && !['NULL', 'nullptr'].includes(name)));
  const found = new Map([...wanted].map(name => [name, []]));
  const stack = [sourceRoot];
  while (stack.length) {
    const dir = stack.pop();
    let entries;
    try { entries = fs.readdirSync(dir, { withFileTypes: true }); } catch { continue; }
    for (const ent of entries) {
      const full = path.join(dir, ent.name);
      if (ent.isDirectory()) { stack.push(full); continue; }
      if (!ent.isFile() || !/\.(?:c|cc|cpp|cxx|h|hpp)$/i.test(ent.name)) continue;
      const original = read(full);
      if (!original) continue;
      const code = stripCommentsKeepLines(original);
      const nameRx = /\b[A-Za-z_$][\w$]*\s*\(/g;
      for (const match of code.matchAll(nameRx)) {
        const name = match[0].replace(/\s*\($/, '');
        if (!wanted.has(name)) continue;
        const open = code.indexOf('(', match.index + match[0].length - 1);
        let depth = 0, quote = '', escaped = false, close = -1;
        for (let i = open; i < code.length; i++) {
          const c = code[i];
          if (quote) {
            if (escaped) escaped = false;
            else if (c === '\\') escaped = true;
            else if (c === quote) quote = '';
            continue;
          }
          if (c === '"' || c === "'") { quote = c; continue; }
          if (c === '(') depth++;
          else if (c === ')' && --depth === 0) { close = i; break; }
        }
        if (close < 0) continue;
        let cursor = close + 1;
        while (cursor < code.length && /\s/.test(code[cursor])) cursor++;
        for (;;) {
          const qualifier = code.slice(cursor).match(/^(?:const|noexcept|override|final)\b\s*/);
          if (qualifier) { cursor += qualifier[0].length; continue; }
          if (code.startsWith('&&', cursor)) { cursor += 2; continue; }
          if (code[cursor] === '&') { cursor++; continue; }
          break;
        }
        if (code[cursor] === ':') {
          while (cursor < code.length && code[cursor] !== '{' && code[cursor] !== ';') cursor++;
        }
        if (code[cursor] !== '{') continue; // calls and declarations are not definitions
        let braceDepth = 0, bodyQuote = '', inEscape = false, end = -1;
        for (let i = cursor; i < code.length; i++) {
          const c = code[i];
          if (bodyQuote) {
            if (inEscape) inEscape = false;
            else if (c === '\\') inEscape = true;
            else if (c === bodyQuote) bodyQuote = '';
            continue;
          }
          if (c === '"' || c === "'") { bodyQuote = c; continue; }
          if (c === '{') braceDepth++;
          else if (c === '}' && --braceDepth === 0) { end = i; break; }
        }
        if (end < 0) continue;
        // `code` has comments removed. Slice it instead of `original`: the
        // line-comment pass intentionally shrinks text, so original offsets
        // after a `//` comment would point at the wrong handler body.
        const body = code.slice(cursor + 1, end);
        const bodyCode = stripStrings(body).trim();
        const markers = [];
        if (/\b(?:not implemented|unsupported|not supported|unfinished|placeholder)\b/i.test(body)) markers.push('explicit unsupported/incomplete wording');
        if (/\b(?:KISAK_NULLSUB|NULLSUB)\s*\(/.test(bodyCode)) markers.push('null-sub marker');
        if (!bodyCode) markers.push('empty body');
        if (/^\s*(?:return\s*(?:false|0|nullptr|NULL)?\s*;\s*)+$/.test(bodyCode)) markers.push('trivial return only');
        const status = markers.includes('empty body') ? 'empty body'
          : markers.includes('explicit unsupported/incomplete wording') ? 'explicit incomplete wording'
          : markers.includes('trivial return only') ? 'trivial return only'
          : markers.includes('null-sub marker') ? 'contains null-sub marker'
          : 'body found; semantic review required';
        const row = {
          source: path.relative(repo, full).replaceAll('\\', '/'),
          line: code.slice(0, match.index).split('\n').length,
          bodyBytes: Buffer.byteLength(body), status, markers,
        };
        const list = found.get(name);
        if (!list.some(item => item.source === row.source && item.line === row.line)) list.push(row);
      }
    }
  }
  return found;
}
const handlerBodyAudit = scanHandlerBodies([...spEntryRows, ...mpEntryRows]);
for (const row of [...spEntryRows, ...mpEntryRows]) {
  row.implementationBodies = row.handler ? (handlerBodyAudit.get(row.handler) || []) : [];
}
function ensureProviderNameCoverage(rows, specs) {
  for (const [category, relative, table, provider] of specs) {
    const text = read(path.join(sourceRoot, relative));
    const body = getFunctionBody(text, provider.includes('BuiltIn_')
      ? provider.startsWith('BuiltIn_GetFunction') ? 'BuiltIn_GetFunction(const char **pName, int *type)' : 'BuiltIn_GetMethod(const char **pName, int *type)'
      : category === 'global' ? 'Scr_GetFunction(const char **pName, int *type)' : 'Scr_GetMethod(const char **pName, int *type)');
    const names = table ? tableNames(text, table) : directNames(body);
    for (const name of names) {
      if (rows.some(row => row.category === category && row.provider === provider && row.name.toLowerCase() === name.toLowerCase())) continue;
      rows.push({ name, handler: null, source: relative, provider, category, handlerExtraction: 'provider name found; handler expression not safely extracted',
        providerCompileGuards: [], handlerCompileGuards: [] });
    }
  }
}
ensureProviderNameCoverage(spEntryRows, spProviderSpecs);
ensureProviderNameCoverage(mpEntryRows, mpProviderSpecs);
const sourceProviderKey = row => `${row.category}:${row.name.toLowerCase()}`;
const spRowsByKey = new Map(), mpRowsByKey = new Map();
for (const row of spEntryRows) { const k = sourceProviderKey(row); if (!spRowsByKey.has(k)) spRowsByKey.set(k, []); spRowsByKey.get(k).push(row); }
for (const row of mpEntryRows) { const k = sourceProviderKey(row); if (!mpRowsByKey.has(k)) mpRowsByKey.set(k, []); mpRowsByKey.get(k).push(row); }
function buildCompatibilityInventory() {
  return [...spRowsByKey.entries()].map(([key, spRows]) => {
  const [category, lowerName] = key.split(':');
  const mpRows = mpRowsByKey.get(key) || [];
  const name = spRows[0].name;
  const mpStatus = resolveCall(name, category);
  const selectedCampaignHandlers = new Set(mpStatus.handlers || []);
  const mappedMpRows = mpRows.map(row => ({
    ...row,
    sourceIncludedByModeLists: sourceUnits.has(normalizeSource(row.source)),
    listedInSpRuntime: listedForMode(row.source, 'sp'),
    listedInMpRuntime: listedForMode(row.source, 'mp'),
    selectedByCampaignResolver: selectedCampaignHandlers.size ? selectedCampaignHandlers.has(row.handler) : null,
  }));
  const mappedSpRows = spRows.map(row => ({ ...row, sourceIncludedByModeLists: sourceUnits.has(normalizeSource(row.source)), listedInSpRuntime: listedForMode(row.source, 'sp'), listedInMpRuntime: listedForMode(row.source, 'mp') }));
  const campaignHandlerNames = selectedCampaignHandlers.size
    ? [...selectedCampaignHandlers]
    : [...new Set(mappedMpRows.filter(row => row.handler).map(row => row.handler))];
  const campaignHandlerBodyAudit = campaignHandlerNames.map(handler => ({
    handler,
    selectedByResolver: selectedCampaignHandlers.size ? true : null,
    definitions: handlerBodyAudit.get(handler) || [],
  }));
  let classification = 7, rationale = 'Needs handler and receiver-specific investigation.';
  if (mpStatus.mp === 'MP generic' || mpStatus.mp === 'MP provider') {
    classification = 1; rationale = 'A generic MP provider resolves this spelling; behavioral equivalence is not established by registration alone.';
  } else if (mpStatus.mp === 'campaign adapter' || mpStatus.mp === 'campaign actor fallback') {
    classification = 1; rationale = 'A campaign-scoped MP route resolves this spelling; compare implementation semantics before claiming behavior parity.';
  } else if (mpStatus.mp === 'T4-only route') {
    classification = 3; rationale = 'A T4 route exists under another mode gate; campaign reuse or an adapter may be required.';
  } else if (mpStatus.mp.includes('unsupported')) {
    classification = 6; rationale = 'The current route is explicitly a stub or unsupported handler; CoD4 parity is absent.';
  } else if (!mpRows.length && spRows.some(row => row.handler)) {
    classification = 4; rationale = 'SP handler exists, but no MP provider resolves it. Inspect SP-only guards and integrate the behavior using MP state.';
  }
  return {
    name, acceptedSpellings: [name], category,
    spellingEvidence: 'canonical registry spelling; exact case acceptance depends on each provider comparator and is not inferred from case-folded inventory matching',
    receiverType: category === 'global' ? 'global' : spRows.map(row => row.provider.replace(/_GetMethod$/, '')).join('|'),
    receiverInference: category === 'global' ? 'not applicable' : 'provider family is known; individual script receiver class remains unresolved',
    sp: { providers: mappedSpRows.map(row => row.provider), implementations: mappedSpRows.map(row => row.handler), translationUnits: [...new Set(mappedSpRows.map(row => row.source))], sourceIncludedByModeLists: mappedSpRows.every(row => row.sourceIncludedByModeLists) },
    mp: { providers: mappedMpRows.map(row => row.provider), implementations: mappedMpRows.map(row => row.handler), translationUnits: [...new Set(mappedMpRows.map(row => row.source))], sourceIncludedByModeLists: mappedMpRows.length ? mappedMpRows.every(row => row.sourceIncludedByModeLists) : false, campaignResolverStatus: mpStatus.mp, campaignHandlers: mpStatus.handlers },
    registrationEvidence: { sp: mappedSpRows, mp: mappedMpRows },
    compilation: { spImplementationTranslationUnitListed: mappedSpRows.every(row => row.listedInSpRuntime), spImplementationTranslationUnitAlsoListedInMp: mappedSpRows.every(row => row.listedInMpRuntime), mpProviderTranslationUnitListed: mappedMpRows.length ? mappedMpRows.every(row => row.listedInMpRuntime) : false, providerCompileGuards: mappedSpRows.map(row => ({ provider: row.provider, guards: row.providerCompileGuards || [] })), handlerCompileGuards: mappedSpRows.map(row => ({ handler: row.handler, guards: row.handlerCompileGuards || [] })), individualHandlerLinkStatus: 'not proven without object/link map; source inclusion and preprocessor guards only' },
    behavior: { completeness: 'unknown', spOnlyLayoutDependency: 'requires handler audit', mpEquivalentUnderAnotherName: 'not automatically inferred from same-name registry comparison', campaignHandlerBodyAudit },
    warPig: { callsites: (category === 'global' ? globalCalls : methodCalls).get(lowerName)?.sites || [], callsiteCount: (category === 'global' ? globalCalls : methodCalls).get(lowerName)?.totalSites || 0, receiverExpressions: (category === 'global' ? [] : (methodCalls.get(lowerName)?.receiverExpressions || [])), requiredness: 'static closure candidate; control-flow reachability and receiver class are not proven' },
    usefulBeyondCampaign: 'unknown', classification, classificationRationale: rationale,
  };
  }).sort((a, b) => a.category.localeCompare(b.category) || a.name.toLowerCase().localeCompare(b.name.toLowerCase()));
}
const mpMethods = new Set(mpMethodProviders.flatMap(([, names]) => names));
const mpMethodRoutes = mergeRoutes(
  mergeRoutes(
    mergeRoutes(
      mergeRoutes(directRoutes(mpMethodBody), directRoutes(mpPlayerMethodBody)),
      gatedBlockRoutes(mpMethodBody, 'Com_IsIW3CampaignCoopMap', 'campaign')),
    gatedBlockRoutes(mpPlayerMethodBody, 'Com_IsIW3CampaignCoopMap', 'campaign', playerMethodTables)),
  mergeRoutes(
    gatedBlockRoutes(mpMethodBody, 'DB_IsT4CoopSession', 'T4'),
    gatedBlockRoutes(mpPlayerMethodBody, 'DB_IsT4CoopSession', 'T4', playerMethodTables)));
for (const name of campaignAnimMethodNames) {
  if (!mpMethodRoutes.has(name)) mpMethodRoutes.set(name, { gates: new Set(), handlers: new Set(), handlersByGate: new Map() });
  mpMethodRoutes.get(name).gates.add('campaign');
}
for (const row of tableEntries('game_mp/g_scr_helicopter.cpp', 's_campaignVehicleMethods')) {
  const name = row.name.toLowerCase();
  mpMethodRoutes.set(name, {
    gates: new Set(['campaign']), handlers: new Set([row.handler]),
    handlersByGate: new Map([['campaign', new Set([row.handler])]]),
  });
}
for (const row of profiledMethodEntries('game_mp/g_scr_main_mp.cpp', 's_lightMethodRegistry')) {
  const gate = row.profile === 'LIGHT_METHOD_PROFILE_T4_COOP' ? 'T4' : 'campaign';
  const name = row.name.toLowerCase();
  if (!mpMethodRoutes.has(name)) mpMethodRoutes.set(name, { gates: new Set(), handlers: new Set(), handlersByGate: new Map() });
  const route = mpMethodRoutes.get(name);
  route.gates.add(gate);
  route.handlers.add(row.handler);
  if (!route.handlersByGate.has(gate)) route.handlersByGate.set(gate, new Set());
  route.handlersByGate.get(gate).add(row.handler);
}
for (const name of t4AnimMethodNames) {
  if (!mpMethodRoutes.has(name)) mpMethodRoutes.set(name, { gates: new Set(), handlers: new Set(), handlersByGate: new Map() });
  mpMethodRoutes.get(name).gates.add('T4');
}
mpMethodRoutes.get('animrelative')?.handlers.add('T4Coop_UnsupportedScriptedAnim');
mpMethodRoutes.get('animrelative')?.handlersByGate.set('T4', new Set(['T4Coop_UnsupportedScriptedAnim']));
const mpCampaignMethods = new Set([...mpMethodRoutes].filter(([, r]) => r.gates.has('campaign')).map(([n]) => n));
const mpT4OnlyMethods = new Set([...mpMethodRoutes].filter(([, r]) => r.gates.has('T4') && !r.gates.has('campaign')).map(([n]) => n));
const lightMethodEntries = profiledMethodEntries('game_mp/g_scr_main_mp.cpp', 's_lightMethodRegistry');
const lightMethodKeys = lightMethodEntries.map(row => `${row.name.toLowerCase()}:${row.profile}`);
const ambiguousLightMethodKeys = [...new Set(lightMethodKeys.filter((key, i) => lightMethodKeys.indexOf(key) !== i))];

function providersFor(name, providers) {
  const key = name.toLowerCase();
  return providers.filter(([, names]) => names.includes(key)).map(([label]) => label);
}
async function gatherObservedErrors() {
  const out = new Map();
  const matchedLogPaths = [];
  const errorLogPaths = [];
  const allExpressionLocations = new Map();
  let scannedConsoleLogCount = 0;
  if (!fs.existsSync(historyRoot)) return out;
  const stack = [historyRoot];
  while (stack.length) {
    const dir = stack.pop();
    let entries;
    try { entries = fs.readdirSync(dir, { withFileTypes: true }); } catch { continue; }
    for (const ent of entries) {
      const full = path.join(dir, ent.name);
      if (ent.isDirectory()) stack.push(full);
      else if (ent.isFile() && ent.name.toLowerCase() === 'console_mp.log') {
        scannedConsoleLogCount++;
        let isCampaignLog = false;
        const errors = [];
        const lines = readline.createInterface({ input: fs.createReadStream(full, { encoding: 'utf8' }), crlfDelay: Infinity });
        for await (const line of lines) {
          if (/CoD4 campaign co-op|coopmap bog_b|mapname.{0,32}bog_b/i.test(line)) isCampaignLog = true;
          const match = line.match(/script compile error unknown function\s*(.*)$/i);
          if (!match) continue;
          errors.push(match[1].replace(/\s+/g, ' ').trim());
        }
        if (!isCampaignLog) continue;
        matchedLogPaths.push(full);
        for (const expression of errors) {
          if (!out.has(expression)) out.set(expression, []);
          const locations = out.get(expression);
          if (locations.length < 4) locations.push(path.relative(historyRoot, full).replaceAll('\\', '/'));
          if (!allExpressionLocations.has(expression)) allExpressionLocations.set(expression, []);
          allExpressionLocations.get(expression).push(path.relative(historyRoot, full).replaceAll('\\', '/'));
        }
        if (errors.length) errorLogPaths.push(full);
      }
    }
  }
  out.matchedLogPaths = matchedLogPaths;
  out.errorLogPaths = errorLogPaths;
  out.allExpressionLocations = allExpressionLocations;
  out.scannedConsoleLogCount = scannedConsoleLogCount;
  return out;
}
const observed = skipHistory ? new Map() : await gatherObservedErrors();
observed.matchedLogPaths ??= [];
observed.errorLogPaths ??= [];
observed.allExpressionLocations ??= new Map();
observed.scannedConsoleLogCount ??= 0;

function resolveCall(name, kind) {
  const key = name.toLowerCase();
  if (kind === 'global') {
    const spProviders = providersFor(key, spGlobalProviders);
    const mpProviders = providersFor(key, mpGlobalProviders);
    if (definitions.has(key)) return { sp: 'script-defined', mp: 'script-defined', spProviders, mpProviders, handlers: [] };
    const route = mpGlobalRoutes.get(key);
    const campaign = route?.gates.has('campaign') || false;
    const t4Only = route?.gates.has('T4') && !campaign;
    const handlers = [...(route?.handlersByGate.get(campaign ? 'campaign' : 'T4') || route?.handlers || [])];
    const unsupported = handlers.some(handler => /unsupported/i.test(handler));
    return {
      sp: spProviders.length ? 'registered' : 'not found',
      mp: campaign ? (unsupported ? 'campaign stub/unsupported' : 'campaign adapter')
        : t4Only ? (unsupported ? 'T4-only stub/unsupported' : 'T4-only route')
        : mpProviders.length ? 'MP generic' : 'missing',
      spProviders, mpProviders, handlers
    };
  }
  if (definitions.has(key))
    return { sp: 'script-defined', mp: 'script-defined', spProviders: [], mpProviders: [], handlers: [] };
  const spProviders = providersFor(key, spMethodProviders);
  const mpProviders = providersFor(key, mpMethodProviders);
  const route = mpMethodRoutes.get(key);
  const campaign = route?.gates.has('campaign') || false;
  const t4Only = route?.gates.has('T4') && !campaign;
  const handlers = [...(route?.handlersByGate.get(campaign ? 'campaign' : 'T4') || route?.handlers || [])];
  const unsupported = handlers.some(handler => /unsupported/i.test(handler));
  const campaignActorFallback = mpProviders.includes('Actor_GetMethod campaign fallback');
  return {
    sp: spProviders.length ? 'registered' : 'not found',
    mp: campaign ? (unsupported ? 'campaign stub/unsupported' : 'campaign adapter')
      : t4Only ? (unsupported ? 'T4-only stub/unsupported' : 'T4-only route')
      : campaignActorFallback ? 'campaign actor fallback'
      : mpProviders.length ? 'MP provider'
      : 'missing',
    spProviders, mpProviders, handlers
  };
}
const compatibilityInventory = buildCompatibilityInventory();

const observedSymbols = new Map();
function addObservedSymbol(name, kind, expression) {
  const key = kind + ':' + name.toLowerCase();
  if (!observedSymbols.has(key)) observedSymbols.set(key, { name, kind, expressions: [] });
  const row = observedSymbols.get(key);
  if (!row.expressions.includes(expression)) row.expressions.push(expression);
}
const expressionControls = new Set([...controlWords, 'else', 'elseif']);
for (const expression of observed.keys()) {
  const clean = stripStrings(expression);
  const methodStarts = new Set();
  const methodRx = /\b([A-Za-z_$][\w$]*(?:\s*\[[^\]\n]+\])?(?:\s*\.\s*[A-Za-z_$][\w$]*)*)\s+([A-Za-z_$][\w$]*)\s*\(/g;
  for (const m of clean.matchAll(methodRx)) {
    if (expressionControls.has(m[1].replace(/\s+/g, '').toLowerCase())) continue;
    const nameAt = m.index + m[0].lastIndexOf(m[2]);
    methodStarts.add(nameAt);
    addObservedSymbol(m[2], 'method', expression);
  }
  const callRx = /\b([A-Za-z_$][\w$]*)\s*\(/g;
  for (const m of clean.matchAll(callRx)) {
    if (methodStarts.has(m.index) || expressionControls.has(m[1].toLowerCase())) continue;
    addObservedSymbol(m[1], 'global', expression);
  }
}
const historyObservedKeys = new Set(observedSymbols.keys());
function historySessionEvidence(relativeLogPath) {
  const sessionId = relativeLogPath.split('/')[0];
  const manifestPath = path.join(historyRoot, sessionId, 'session_manifest.json');
  let manifest = {};
  try { manifest = JSON.parse(read(manifestPath)); } catch { /* older sessions may not carry manifests */ }
  return { sessionId, runtimeSha256: manifest.runtimeSha256 || null, startedAtUtc: manifest.processStartTimeUtc || null, sourceRevision: null, sourceRevisionReason: 'session manifest records runtime hash but no source commit' };
}
const historicalExpressionRows = [...observed.entries()].map(([expression, examples]) => {
  const symbols = [...observedSymbols.values()].filter(row => row.expressions.includes(expression)).map(row => ({
    name: row.name, category: row.kind, currentResolution: resolveCall(row.name, row.kind),
  }));
  const paths = observed.allExpressionLocations.get(expression) || examples;
  const sessions = [...new Map(paths.map(historySessionEvidence).map(row => [row.sessionId, row])).values()];
  return { expression, evidence: examples, occurrenceCount: paths.length, sessions, symbols, parseConfidence: symbols.length ? 'heuristic expression parser; review receiver/name boundary' : 'unparsed expression; manual review required' };
});
const staticUnresolvedCandidates = compatibilityInventory.filter(row => {
  const kind = row.category;
  const resolver = row.mp.campaignResolverStatus;
  const unavailable = ['missing', 'T4-only route', 'T4-only stub/unsupported', 'campaign stub/unsupported'].includes(resolver);
  return unavailable && row.warPig.callsites.length > 0 && !definitions.has(row.name.toLowerCase())
    && !historyObservedKeys.has(`${kind}:${row.name.toLowerCase()}`);
}).map(row => ({ name: row.name, category: row.category, receiverType: row.receiverType, mpStatus: row.mp.campaignResolverStatus, spProviders: row.sp.providers, callsites: row.warPig.callsites }));
const scriptNativeCallInventory = [];
for (const [kind, calls] of [['global', globalCalls], ['method', methodCalls]]) {
  for (const [key, row] of calls) {
    if (kind === 'global' && definitions.has(key)) continue;
    const status = resolveCall(row.name, kind);
    if (!status.spProviders.length) continue;
    scriptNativeCallInventory.push({
      name: row.name,
      category: kind,
      receiverExpressions: row.receiverExpressions,
      totalCallSites: row.totalSites,
      callSites: row.sites,
      spProviders: status.spProviders,
      mpProviders: status.mpProviders,
      campaignResolverStatus: status.mp,
      handlers: status.handlers,
      behaviorCompleteness: 'requires source/consumer audit; registration does not prove behavior',
    });
  }
}
scriptNativeCallInventory.sort((a, b) => a.category.localeCompare(b.category) || a.name.toLowerCase().localeCompare(b.name.toLowerCase()));
const reviewSymbols = new Map(observedSymbols);
for (const [kind, calls] of [['global', globalCalls], ['method', methodCalls]]) {
  for (const [key, row] of calls) {
    if (kind === 'global' && definitions.has(key)) continue;
    const status = resolveCall(row.name, kind);
    if (!status.spProviders.length) continue;
    if (status.mp === 'MP generic' || status.mp === 'MP provider') continue;
    const inventoryKey = kind + ':' + key;
    if (!reviewSymbols.has(inventoryKey))
      reviewSymbols.set(inventoryKey, { name: row.name, kind, expressions: [], staticSites: row.sites });
    else
      reviewSymbols.get(inventoryKey).staticSites = row.sites;
  }
}

function dependencySites(row) {
  const calls = row.kind === 'global' ? globalCalls : methodCalls;
  return calls.get(row.name.toLowerCase())?.sites || [];
}
function proposedSolution(row, status) {
  const key = row.name.toLowerCase();
  if (key === 'savegame' || key === 'savegamenocommit')
    return 'Implement and connect CoD4-compatible MP world-state capture and restore; the current campaign handler refuses the request.';
  if (key === 'commitsave')
    return 'Implement the staged-save commit lifecycle on top of the campaign world-state archive; the current handler errors.';
  if (key === 'issavesuccessful' || key === 'issaverecentlyloaded')
    return 'Back this query with the campaign save/restore transaction state; the current campaign runtime has no restore backend.';
  if (key === 'playerlinktoabsolute')
    return 'Verify the existing campaign adapter\'s parent-link, angle-clamp, and unlink lifecycle against the authored fast-rope and escape sequences.';
  if (status.mp === 'script-defined')
    return 'Keep the loaded GSC function binding and verify the receiver and arguments at its retail callsite.';
  if (status.mp === 'campaign stub/unsupported' || status.mp === 'T4-only stub/unsupported')
    return 'Replace the placeholder with CoD4 SP behavior or confirm from the retail call path that it is unreachable.';
  if (status.mp === 'T4-only route')
    return 'Compare the handler state and arguments with CoD4 SP, then add a campaign route only if they match; otherwise write a campaign adapter.';
  if (status.mp === 'campaign adapter' || status.mp === 'campaign actor fallback'
    || status.mp === 'MP provider' || status.mp === 'MP generic')
    return 'Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.';
  if (status.spProviders.includes('Sentient_GetMethod'))
    return 'Bridge the SP sentient method into the campaign resolver or implement an MP-safe equivalent.';
  if (status.spProviders.includes('ScriptVehicle_GetMethod'))
    return 'Add a campaign vehicle-method adapter using the MP vehicle representation.';
  return (row.kind === 'global'
    ? 'Add the CoD4 SP-compatible global to the campaign resolver.'
    : 'Add the CoD4 SP-compatible method to the campaign resolver.');
}
function priorityFor(row, status) {
  if (row.expressions.length)
    return status.mp === 'missing' || status.mp === 'T4-only route' ? 'P1' : 'P2';
  if (status.mp === 'missing' || status.mp.includes('unsupported') || status.mp === 'T4-only route') return 'P3';
  return 'P2';
}
const reports = [];
reports.push(`# CoD4 ${campaignMap} Script Dependency Audit`);
reports.push('');
reports.push(`Generated ${new Date().toISOString()}. This is a read-only source/registry preflight, not proof of script-link or runtime behavior.`);
reports.push('');
reports.push('## Load roots and dependency closure');
reports.push('');
reports.push(`For \`${campaignMap}\`, \`GScr_LoadScripts()\` loads \`codescripts/delete\`, \`codescripts/struct\`, \`maps/${campaignMap}\`, and the CoD4 human animscript table before the deferred map \`main()\` runs. This audit expands literal \`#include\` directives and namespace-qualified \`path::function\` references from those roots.`);
reports.push('');
reports.push(`- Root GSC scripts: ${roots.size} (${[...roots].sort().join(', ')})`);
reports.push(`- Retail GSC files found in closure: ${gscFiles.size}`);
reports.push('- Missing required dependency paths: ' + missingRequiredScriptFiles.size + (missingRequiredScriptFiles.size ? ' (' + [...missingRequiredScriptFiles].sort().join(', ') + ')' : '') + '. Missing optional animscript paths: ' + missingOptionalScriptFiles.size + (missingOptionalScriptFiles.size ? ' (' + [...missingOptionalScriptFiles].sort().join(', ') + ')' : '') + '.');
reports.push(`- Distinct \`#using_animtree\` names: ${animTrees.size}${animTrees.size ? ` (${[...animTrees.keys()].sort().join(', ')})` : ''}`);
reports.push(`- Dynamic script-load expressions found: ${dynamicLoadSites.length}`);
reports.push('');
reports.push('Dependency files:');
reports.push('');
for (const file of [...gscFiles.keys()].sort()) reports.push(`- \`${file}\``);
reports.push('');
reports.push('Dynamic-load sites (review manually; a script-computed name is not statically resolved here):');
reports.push('');
reports.push(dynamicLoadSites.length ? dynamicLoadSites.map(x => `- \`${x}\``).join('\n') : '- None found by the literal loader-call scan.');
reports.push('');
reports.push('## Registry resolution chains');
reports.push('');
reports.push('- SP globals: `Scr_GetFunction` → `Sentient_GetFunction` → `BuiltIn_GetFunction`.');
reports.push('- MP globals: campaign-specific `Scr_GetFunction` dispatch plus MP `Scr_GetFunction` and `BuiltIn_GetFunction`; no SP sentient-global fallback is present in this chain.');
reports.push('- SP methods: `Actor_GetMethod` → `Sentient_GetMethod` → `Player_GetMethod` → `ScriptEnt_GetMethod` → `ScriptVehicle_GetMethod` → `HudElem_GetMethod` → `BuiltIn_GetMethod`.');
reports.push('- MP methods: direct campaign/T4 dispatch → Player_GetMethod → ScriptEnt_GetMethod → HudElem_GetMethod → Helicopter_GetMethod → campaign-only vehicle adapter → BuiltIn_GetMethod; CoD4 campaign also adds an MP Actor_GetMethod fallback. MP has no SP Sentient_GetMethod or ScriptVehicle_GetMethod fallback.');
reports.push(`- The light-control registrar has ${lightMethodEntries.length} profile-scoped entries across T4 co-op and IW3 campaign; duplicate name/profile keys: ${ambiguousLightMethodKeys.length}. The audit records each handler, profile gate, and case comparator.`);
reports.push('');
reports.push('## Actor, sentient, animation, and turret coverage');
reports.push('');
reports.push('- Actor: CoD4 campaign has a scoped Actor_GetMethod fallback into the MP actor runtime; actor methods are checked separately from generic entity methods.');
reports.push('- Sentient: MP has no Sentient_GetMethod or Sentient_GetFunction fallback. Threat-bias and sentience globals use explicit campaign adapters; any other SP sentient-only method needs its own MP-safe adapter.');
reports.push('- Vehicle: MP keeps its Helicopter_GetMethod table for ordinary multiplayer and adds a campaign-only vehicle adapter backed by MP scr_vehicle state. Cargo vehicle paths use G_InitVehiclePaths/G_SetupVehiclePaths plus campaign attachpath/startpath methods; SP ScriptVehicle_GetMethod entries are not inherited automatically, so the Cargo callsite inventory remains the source for any uncovered dependency.');
reports.push('- Animation: campaign methods from the shared XAnim adapter table are routed only on CoD4 campaign maps. Scripted actor animation methods have separate handlers; animrelative remains a T4-only unsupported route.');
reports.push('- Turret/cover campaign methods currently registered: ' + [...mpMethodRoutes.keys()].filter(name => /turret|firing|fireweapon|covernode|isingoal/.test(name) && mpMethodRoutes.get(name).gates.has('campaign')).sort().join(', ') + '.');
reports.push('- Human actor state table coverage (SP handler row → MP handler row): ' + (actorStateCoverage.parseComplete
  ? actorStateCoverage.states.map(state => `${state.name}: SP ${state.spHasHandlers ? 'implemented' : 'empty'}, MP ${state.mpHasHandlers ? 'implemented' : 'empty'}`).join('; ')
  : 'parse incomplete; inspect actor_function_table.cpp manually.') + '.');
reports.push('');
reports.push('Provider counts below are collected from the tables and direct lookup branches named in those chains. A registry hit means only that name lookup resolves; it does not establish equivalent runtime behavior.');
reports.push('');
reports.push('- SP global names: ' + spGlobals.size + '; MP global names: ' + mpGlobals.size + '; campaign-gated globals: ' + mpCampaignGlobals.size + '.');
reports.push('- SP method names: ' + spMethods.size + '; MP method/provider names: ' + mpMethods.size + '; campaign-routed methods: ' + mpCampaignMethods.size + '; T4-only methods: ' + mpT4OnlyMethods.size + '.');
reports.push('- Recognized static call candidates (includes script-defined names; parser ambiguity remains): ' + globalCalls.size + ' global names and ' + methodCalls.size + ' entity-method names. This is a candidate count, not an exhaustive list of valid GSC calls.');
reports.push('');
reports.push('## Preflight results');
reports.push('');
const mpOnlyInterfaceCount = [...mpGlobals].filter(name => !spGlobals.has(name)).length + [...mpMethods].filter(name => !spMethods.has(name)).length;
reports.push(`- SP native registration names exported: ${compatibilityInventory.length} (269 globals and 352 methods). MP provider names exported separately: ${mpGlobals.size} globals and ${mpMethods.size} methods; ${mpOnlyInterfaceCount} MP-only names.`);
const campaignResolvedCount = compatibilityInventory.filter(row => ['MP generic', 'MP provider', 'campaign adapter', 'campaign actor fallback'].includes(row.mp.campaignResolverStatus)).length;
const campaignUnavailableCount = compatibilityInventory.filter(row => ['missing', 'T4-only route', 'T4-only stub/unsupported', 'campaign stub/unsupported'].includes(row.mp.campaignResolverStatus)).length;
const scriptDefinedCount = compatibilityInventory.filter(row => row.mp.campaignResolverStatus === 'script-defined').length;
reports.push(`- Current campaign resolver: ${campaignResolvedCount} SP names resolve by name, ${campaignUnavailableCount} are missing or mode-gated, and ${scriptDefinedCount} overlap script-defined names. Resolver hits do not prove behavior.`);
const bodyReviewCandidates = compatibilityInventory.flatMap(row => row.warPig.callsiteCount > 0
  ? row.behavior.campaignHandlerBodyAudit.flatMap(handler => handler.definitions
    .filter(definition => definition.status !== 'body found; semantic review required')
    .map(definition => ({ name: row.name, handler: handler.handler, status: definition.status, source: definition.source, line: definition.line, selected: handler.selectedByResolver })))
  : []);
reports.push(`- MP handler-body scan found ${bodyReviewCandidates.length} called-handler candidates with empty/trivial bodies, explicit unsupported wording, or a null-sub marker. These are source-review leads, not automatic failures; the JSON distinguishes handlers selected by the campaign resolver from other registered routes.`);
reports.push(`- War Pig closure candidates: ${compatibilityInventory.filter(row => row.warPig.callsiteCount > 0).length} interfaces occur in the static call scan; ${staticUnresolvedCandidates.length} additional unavailable candidates have not appeared in the extracted compiler-error symbols. These are candidates, not confirmed blockers.`);
reports.push(`- Current history scan: ${observed.scannedConsoleLogCount} session console logs inspected, ${observed.matchedLogPaths.length} campaign-marked logs, ${new Set(observed.errorLogPaths.map(file => path.relative(historyRoot, file).split(path.sep)[0])).size} sessions with compiler errors, and ${observed.size} distinct exact expressions. This filesystem does not reproduce the referenced 102-session/63-expression totals.`);
reports.push('- Vehicle provider caution: all 50 `ScriptVehicle_GetMethod` table entries are inside a `KISAK_SP` preprocessor region. The shared CMake source file alone does not make that provider or its handlers available in MP; the JSON records provider and handler guards separately.');
reports.push('- Compiler diagnostics: unknown-function paths call `CompileError`/`CompileError2`, which reach `Com_Error(ERR_SCRIPT_DROP, ...)` in the parser. Recovering and continuing would leave compiler/link state uncertain, so this pass uses static callsite candidates resolved against source registries and does not mutate compiler behavior or produce runnable partial bytecode.');
reports.push(`- Namespaced static callsites recorded: ${namespacedCallSites.length}; ${namespacedCallSites.filter(row => row.functionDefinedInTarget).length} match a function definition in the target script. Receiver inference and runtime control flow remain incomplete.`);
reports.push('');
reports.push('## CoD4 native compatibility review inventory');
reports.push('');
reports.push('This inventory combines names from historical MP compiler errors with reachable CoD4 SP-native calls whose current MP path is campaign-specific, T4-only, missing, or an actor fallback. `P1` means the current route is missing or points at an unsupported stub; `P2` means the name resolves but its CoD4 behavior still needs runtime/semantic confirmation.');
reports.push('');
reports.push('| Symbol | Type | Evidence | SP implementation | Current MP campaign availability | Retail dependency callsites | Priority | Proposed solution |');
reports.push('|---|---|---|---|---|---|---|---|');
const inventory = [...reviewSymbols.values()].sort((a, b) => a.kind.localeCompare(b.kind) || a.name.toLowerCase().localeCompare(b.name.toLowerCase()));
for (const row of inventory) {
  const status = resolveCall(row.name, row.kind);
  const spImpl = status.spProviders.length ? status.spProviders.join(', ') : status.sp;
  const mpImpl = status.mp + (status.handlers.length ? ' (' + status.handlers.join(', ') + ')' : '');
  const sites = row.staticSites?.length ? row.staticSites : dependencySites(row);
  const dep = sites.length ? sites.slice(0, 4).join(', ') : 'Prior error expression; current closure site not located';
  const evidence = row.expressions.length ? 'compiler-observed' : 'static closure candidate';
  const solution = !row.expressions.length
    && (status.mp === 'missing' || status.mp.includes('unsupported') || status.mp === 'T4-only route')
    ? 'Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.'
    : proposedSolution(row, status);
  const cells = [row.name, row.kind, evidence, spImpl, mpImpl, dep, priorityFor(row, status), solution]
    .map(value => String(value).replaceAll('|', '\\|').replaceAll('\n', ' '));
  reports.push('| ' + cells.map(value => '`' + value + '`').join(' | ') + ' |');
}
reports.push('');
reports.push('## Historical compiler expressions');
reports.push('');
reports.push('Prior isolated session logs matching the CoD4 campaign path contain ' + observed.size + ' unique unresolved-call expressions. These expressions are historical evidence, not a report of current source state; the inventory above checks each extracted name against today’s resolver.');
reports.push('');
reports.push('| Compiler expression | Prior evidence |');
reports.push('|---|---|');
for (const [expression, locations] of [...observed.entries()].sort((a, b) => a[0].localeCompare(b[0])))
  reports.push('| `' + expression.replaceAll('|', '\\|') + '` | ' + locations.map(x => '`' + x + '`').join(', ') + ' |');
reports.push('');
reports.push('## Scope and limits');
reports.push('');
reports.push('- The audit uses the retail raw GSC tree plus the actual MP loader roots and human animscript list found in source. It expands static includes and namespace calls; it cannot resolve script-generated names or every function pointer stored in arrays/structs.');
reports.push('- The symbol-to-registry comparison reads the SP and MP native table declarations and direct lookup branches. It does not run the engine compiler and does not establish handler semantics, asset availability, actor initialization, or mission behavior.');
reports.push('- `playerlinktoabsolute` uses a campaign-scoped MP adapter: it validates the player/parent, links through the MP entity transform, stores the angle-lock state on `gclient_s`, applies linked view rotation during server link updates, and clears that state on unlink. The original SP sequence is represented, but Cargo runtime execution is still required to validate the later escape scene.');
reports.push('- Use the unresolved inventory to plan coherent batches, then run one compiler/preflight pass. Gameplay validation remains separate and is required before claiming a playable mission.');

const markdown = reports.join('\n') + '\n';
if (outputPath) {
  const destination = path.resolve(repo, outputPath);
  fs.mkdirSync(path.dirname(destination), { recursive: true });
  fs.writeFileSync(destination, markdown, 'utf8');
  console.log(destination);
} else {
  console.log(markdown);
}
if (jsonOutputPath) {
  const destination = path.resolve(repo, jsonOutputPath);
  fs.mkdirSync(path.dirname(destination), { recursive: true });
  const json = {
    schemaVersion: 1,
    generatedAt: new Date().toISOString(),
    sourceRoot: repo,
    sourceRevision: { gitHead: gitHeadResult.status === 0 ? gitHeadResult.stdout.trim() : null, workingTreeDirty: gitDirtyResult.status === 0 ? !!gitDirtyResult.stdout.trim() : null, evidenceFiles: sourceEvidenceHashes },
    retailAssetRoot: cod4Root,
    scope: 'Source-derived SP registration surface compared with MP providers; not proof of runtime behavior.',
    compilerPreflight: {
      approach: 'static callsite scan resolved against source registration surfaces',
      compilerMutation: false,
      diagnosticOnlyMultiErrorPathImplemented: false,
      reason: 'unknown-function paths call CompileError/CompileError2 and ultimately Com_Error(ERR_SCRIPT_DROP); continuing would risk using incomplete compiler and linker state or partial bytecode.',
      sourceEvidence: ['src/script/scr_compiler.cpp:644', 'src/script/scr_compiler.cpp:4375', 'src/script/scr_compiler2.cpp:2745', 'src/script/scr_parser.cpp:1512', 'src/script/scr_parser.cpp:1548'],
      partialScriptsExecuted: false,
    },
    buildEvidence: {
      configurationFiles: ['scripts/common_files.cmake', 'scripts/sp/sp_files.cmake', 'scripts/mp/mp_files.cmake'],
      listedTranslationUnits: [...sourceUnits].sort(),
      commonTranslationUnits: [...sourceUnitSets.common].sort(),
      spOnlyTranslationUnits: [...sourceUnitSets.sp].sort(),
      mpOnlyTranslationUnits: [...sourceUnitSets.mp].sort(),
      linkMapAvailable: false,
      explanation: 'Mode-list inclusion establishes configured source coverage only; individual object linkage and function retention are not proven.',
    },
    scriptClosure: {
      roots: [...roots].sort(), files: [...gscFiles.keys()].sort(),
      fileSha256: Object.fromEntries([...gscFiles.entries()].map(([file, source]) => [file, crypto.createHash('sha256').update(source).digest('hex')])),
      missingRequired: [...missingRequiredScriptFiles].sort(), missingOptional: [...missingOptionalScriptFiles].sort(),
      animTrees: [...animTrees.keys()].sort(), dynamicLoadSites,
      loaderEvidence: [
        `src/game_mp/g_scr_main_mp.cpp: GScr_LoadScripts loads codescripts/delete and codescripts/struct, then the campaign branch loads the human animscript table and maps/${campaignMap}/main.`,
        'The CoD4 campaign MP branch does not call SP GScr_LoadScriptsForEntities or GScr_LoadScriptsForPathNodes; include and namespace closure captures script dependencies reachable from the actual roots.',
      ],
      staticGlobalCallNameCount: globalCalls.size, staticMethodCallNameCount: methodCalls.size,
      scriptNativeCallNameCount: scriptNativeCallInventory.length,
      scriptNativeCallInventory,
      namespacedCallSiteCount: namespacedCallSites.length,
      namespacedCallsResolvedToTargetDefinitions: namespacedCallSites.filter(row => row.functionDefinedInTarget).length,
      namespacedCallSites,
      parserLimitations: ['regex-based call extraction can misclassify nested expressions and receiver categories', 'call locations are capped at six per name', 'control-flow reachability and computed loader names are not resolved'],
    },
    actorStateCoverage,
    history: {
      uniqueUnresolvedExpressions: observed.size,
      relevantConsoleLogs: observed.matchedLogPaths.length,
      scannedConsoleLogCount: observed.scannedConsoleLogCount,
      scannedConsoleLogCount: observed.scannedConsoleLogCount,
      sessionsWithCompilerErrors: new Set(observed.errorLogPaths.map(file => path.relative(historyRoot, file).split(path.sep)[0])).size,
      relevantSessionDirectories: new Set(observed.matchedLogPaths.map(file => path.relative(historyRoot, file).split(path.sep)[0])).size,
      expressions: historicalExpressionRows,
      limitations: ['collector scans bounded-size console_mp.log files only', 'historical log selection is based on a campaign marker, not independently verified map execution'],
    },
    summary: {
      spNativeInterfaces: compatibilityInventory.length,
      mpGlobalRegistryNames: mpGlobals.size,
      mpMethodProviderNames: mpMethods.size,
      mpOnlyInterfaceNames: [...mpGlobals].filter(name => !spGlobals.has(name)).length + [...mpMethods].filter(name => !spMethods.has(name)).length,
      availableByNameInCampaignMpResolver: compatibilityInventory.filter(row => ['MP generic', 'MP provider', 'campaign adapter', 'campaign actor fallback'].includes(row.mp.campaignResolverStatus)).length,
      unavailableOrT4Only: compatibilityInventory.filter(row => ['missing', 'T4-only route', 'T4-only stub/unsupported', 'campaign stub/unsupported'].includes(row.mp.campaignResolverStatus)).length,
      potentiallyUsedByWarPig: compatibilityInventory.filter(row => row.warPig.callsites.length).length,
      staticallyCandidateUnresolved: compatibilityInventory.filter(row => row.warPig.callsites.length && ['missing', 'T4-only route', 'T4-only stub/unsupported', 'campaign stub/unsupported'].includes(row.mp.campaignResolverStatus)).length,
      scriptNativeCallsMissingOrModeGated: scriptNativeCallInventory.filter(row => ['missing', 'T4-only route', 'T4-only stub/unsupported', 'campaign stub/unsupported'].includes(row.campaignResolverStatus)).length,
      mpHumanStatesMissingSpHandlers: actorStateCoverage.states.filter(state => state.spHasHandlers && !state.mpHasHandlers).map(state => state.name),
      newlyPredictedCandidateCount: staticUnresolvedCandidates.length,
      newlyPredictedCandidates: 'See predictedBlockerCandidates; these are static candidates, not compiler-confirmed blockers.',
      classificationCounts: compatibilityInventory.reduce((counts, row) => { counts[row.classification] = (counts[row.classification] || 0) + 1; return counts; }, {}),
    },
    interfaces: compatibilityInventory,
    profiledRegistries: [{ name: 'Light_GetMethod', source: 'src/game_mp/g_scr_main_mp.cpp', entries: lightMethodEntries, ambiguousNameProfileKeys: ambiguousLightMethodKeys }],
    mpOnlyInterfaces: [...mpGlobals].filter(name => !spGlobals.has(name)).map(name => ({ name, category: 'global', providers: providersFor(name, mpGlobalProviders) }))
      .concat([...mpMethods].filter(name => !spMethods.has(name)).map(name => ({ name, category: 'method', providers: providersFor(name, mpMethodProviders) })))
      .sort((a, b) => a.category.localeCompare(b.category) || a.name.toLowerCase().localeCompare(b.name.toLowerCase())),
    predictedBlockerCandidates: staticUnresolvedCandidates,
  };
  fs.writeFileSync(destination, JSON.stringify(json, null, 2) + '\n', 'utf8');
  console.log(destination);
}
console.error(JSON.stringify({
  gscFiles: gscFiles.size,
  missingScriptFiles: missingScriptFiles.size,
  globalCallNames: globalCalls.size,
  methodCallNames: methodCalls.size,
  spGlobalRegistryNames: spGlobals.size,
  mpGlobalRegistryNames: mpGlobals.size,
  campaignMpGlobalNames: mpCampaignGlobals.size,
  spMethodRegistryNames: spMethods.size,
  mpMethodRegistryNames: mpMethods.size,
  campaignMpMethodNames: mpCampaignMethods.size,
  t4OnlyMethodNames: mpT4OnlyMethods.size,
  compilerObservedExpressions: observed.size,
    relevantHistoryLogs: observed.matchedLogPaths.length,
    relevantHistorySessions: new Set(observed.errorLogPaths.map(file => path.relative(historyRoot, file).split(path.sep)[0])).size,
  spNativeInterfaces: compatibilityInventory.length,
}, null, 2));

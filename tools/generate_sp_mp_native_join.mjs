#!/usr/bin/env node
// Rebuild the current source-derived SP/MP native matrix from the registry
// census and lexical handler-contract scan. This join keeps registration
// evidence distinct from handler evidence and does not claim semantic parity.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const evidence = path.join(repo, 'docs/reports/runtime_consolidation_20261122/evidence');
const audit = JSON.parse(fs.readFileSync(path.join(evidence, 'final_source_native_audit_2026-11-23.json'), 'utf8'));
const contractsFile = path.join(evidence, 'sp_mp_native_handler_contracts_2026-11-23.json');
const contractScan = JSON.parse(fs.readFileSync(contractsFile, 'utf8'));
if (audit.interfaces.length !== contractScan.interfaces.length
  || audit.interfaces.some((row, index) => row.name !== contractScan.interfaces[index]?.name)) {
  throw new Error('Registry audit and handler contract rows do not align by source-order/name.');
}

const rows = audit.interfaces.map((item, index) => {
  const contract = contractScan.interfaces[index];
  const providerContracts = (side) => {
    return (contract?.providers || []).filter(provider => provider.side === side).map(entry => ({
      handler: entry.handler,
      source: entry.source,
      definitionLine: entry.definitionLine ?? null,
      found: entry.found,
      cppParameters: entry.cppParameterList ?? null,
      scriptArgumentAccesses: entry.scriptArgumentAccesses ?? null,
      returnPushes: entry.returnPushes ?? null,
      errorCalls: entry.errorCalls ?? null,
      subsystemCalls: entry.subsystemCalls ?? null,
      stateFields: entry.receiverOrStateFieldsTouched ?? null,
      sourceAuditClass: String(item.classification),
    }));
  };
  const sp = item.registrationEvidence.sp;
  const mp = item.registrationEvidence.mp;
  return {
    name: item.name,
    category: item.category,
    receiverType: item.receiverType,
    spProviders: [...new Set(sp.map(row => row.provider))].join('; '),
    spImplementations: [...new Set(sp.map(row => row.handler).filter(Boolean))].join('; '),
    spReferences: sp.map(row => `${row.source}:${row.sourceLine}${row.handler ? ` [${row.handler}]` : ''}`).join('; '),
    mpProviders: [...new Set(mp.map(row => row.provider))].join('; '),
    mpImplementations: [...new Set(mp.map(row => row.handler).filter(Boolean))].join('; '),
    mpReferences: mp.map(row => `${row.source}:${row.sourceLine}${row.handler ? ` [${row.handler}]` : ''}`).join('; '),
    campaignMPStatus: item.mp.campaignResolverStatus,
    registryAuditClass: item.classification,
    registryAuditMeaning: item.classificationRationale,
    registryArgumentCountAndTypes: 'Not inferred by registration census; see lexical direct-access summaries and inspect handler bodies.',
    registryReturnContract: 'Not proven by registry census; see lexical return pushes and inspect handler bodies.',
    registrySideEffects: 'Not proven by registry census; see lexical subsystem/state references and inspect helper call graphs.',
    handlerContracts: { sp: providerContracts('SP'), mp: providerContracts('MP') },
    callSites: item.warPig.callsites.join('; '),
    callSiteCount: item.warPig.callsiteCount,
    rationale: item.classificationRationale,
  };
});

const summary = {
  sourceRevision: audit.sourceRevision,
  spRegistrations: rows.length,
  handlerReferences: contractScan.summary.providerImplementations,
  spProviderReferences: contractScan.interfaces.reduce((count, row) => count + row.providers.filter(provider => provider.side === 'SP').length, 0),
  mpProviderReferences: contractScan.interfaces.reduce((count, row) => count + row.providers.filter(provider => provider.side === 'MP').length, 0),
  registrationsWithLocatedSPProvider: contractScan.interfaces.filter(row => row.providers.some(provider => provider.side === 'SP' && provider.found)).length,
  registrationsWithLocatedMPProvider: contractScan.interfaces.filter(row => row.providers.some(provider => provider.side === 'MP' && provider.found)).length,
  unlocatedSPProviderReferences: contractScan.interfaces.reduce((count, row) => count + row.providers.filter(provider => provider.side === 'SP' && !provider.found).length, 0),
  unlocatedMPProviderReferences: contractScan.interfaces.reduce((count, row) => count + row.providers.filter(provider => provider.side === 'MP' && !provider.found).length, 0),
  limitations: contractScan.summary.limitation,
};
const joined = {
  generatedAt: new Date().toISOString(),
  sourceSnapshot: `Current dirty source at HEAD ${audit.sourceRevision.gitHead}; registry evidence and provider source hashes are embedded in the registry audit.`,
  summary,
  registrations: rows,
};
const jsonPath = path.join(evidence, 'sp_mp_script_native_contract_join_2026-11-23.json');
fs.writeFileSync(jsonPath, JSON.stringify(joined, null, 2) + '\n', 'utf8');

const headers = [
  'Name', 'Category', 'ReceiverType', 'SPProviders', 'SPImplementations', 'SPReferences',
  'MPProviders', 'MPImplementations', 'MPReferences', 'CampaignMPStatus', 'AuditClass',
  'AuditClassMeaning', 'ArgCountAndTypes', 'ReturnContract', 'SideEffects', 'CallSites',
  'CallSiteCount', 'Rationale',
];
const csvValue = value => `"${String(value ?? '').replaceAll('"', '""')}"`;
const csvRows = rows.map(row => [
  row.name, row.category, row.receiverType, row.spProviders, row.spImplementations,
  row.spReferences, row.mpProviders, row.mpImplementations, row.mpReferences,
  row.campaignMPStatus, row.registryAuditClass, row.registryAuditMeaning,
  row.registryArgumentCountAndTypes, row.registryReturnContract, row.registrySideEffects,
  row.callSites, row.callSiteCount, row.rationale,
]);
const csvPath = path.join(evidence, 'sp_mp_script_native_inventory_2026-11-23.csv');
fs.writeFileSync(csvPath, [headers.map(csvValue).join(','), ...csvRows.map(row => row.map(csvValue).join(','))].join('\r\n') + '\r\n', 'utf8');
console.log(JSON.stringify({ summary, jsonPath, csvPath }, null, 2));

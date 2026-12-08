# Synthetic contracts only: do not use retail inputs in CI.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'reconcile_four_builds_contract.ps1')
$cases = 0
function Expect-Rejection([scriptblock]$Operation) {
    $rejected = $false
    try { $null = & $Operation } catch { $rejected = $true }
    if (-not $rejected) { throw 'Invalid comparison input accepted' }
    $script:cases++
}
$manifest = '{"usa_retail":{"elf":"a","cache":"b"},"europe_retail":{"elf":"c","cache":"d"},"europe_beta":{"elf":"e","cache":"f"},"japan_retail":{"elf":"g","cache":"h","ledger":"i"}}'
$rows = Read-BuildManifest $manifest
if ($rows.Count -ne 4 -or $rows['japan_retail']['ledger'] -cne 'i') {
    throw 'Manifest fields not preserved'
}
$cases++
Expect-Rejection { Read-BuildManifest '{}' }
Expect-Rejection { Read-BuildManifest ($manifest.Replace('"europe_beta"', '"usa_retail"')) }
Expect-Rejection { Read-BuildManifest ($manifest.Replace('"elf":"e",', '')) }
Expect-Rejection { Read-BuildManifest ($manifest.Replace('"cache":"h"', '"cache":"h","cache":"j"')) }
Expect-Rejection { Read-BuildManifest ($manifest.Replace('"ledger":"i"', '"unexpected":"i"')) }

$fixture = [ordered]@{}
foreach ($key in (Get-AggregateKeys)) { $fixture[$key] = 0 }
$fixture['production_entries'] = 3
$fixture['reference_records'] = 3
$fixture['shared_retained'] = 2
$fixture['reference_only_withheld'] = 1
$fixture['production_only_mapped'] = 1
$fixture['shared_retained_elf_entry'] = 1
$fixture['shared_retained_direct_call'] = 1
$fixture['shared_retained_multiple_sources'] = 1
$fixture['shared_retained_unattributed'] = 1
$fixture['production_only_mapped_unattributed'] = 1
$fixture['shared_retained_reference_elf_entry'] = 1
$fixture['reference_only_withheld_reference_pointer_only'] = 1
$fixture['historical_records'] = 2
$fixture['historical_matched'] = 1
$fixture['historical_outside_inventory'] = 1
function Get-Lines($Map) {
    @($Map.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" })
}
$lines = @(Get-Lines $fixture)
$actual = Read-Aggregate $lines
if ($actual.Count -ne $fixture.Count -or $actual['production_entries'] -ne 3) {
    throw 'Aggregate fixture failed'
}
$cases++
Expect-Rejection { Read-Aggregate ($lines + 'production_entries=3') }
Expect-Rejection { Read-Aggregate ($lines + 'unexpected=0') }
Expect-Rejection { Read-Aggregate ($lines | Where-Object { $_ -cnotlike 'reference_records=*' }) }
Expect-Rejection { Read-Aggregate ($lines -replace '^production_entries=3$', 'production_entries=4') }
Expect-Rejection { Read-Aggregate ($lines -replace '^historical_matched=1$', 'historical_matched=2') }
Expect-Rejection { Read-Aggregate ($lines -replace '^shared_retained_reference_elf_entry=1$', 'shared_retained_reference_elf_entry=3') }
Expect-Rejection { Read-Aggregate ($lines -replace '^shared_retained_unattributed=1$', 'shared_retained_unattributed=2') }
Expect-Rejection { Read-Aggregate ($lines -replace '^production_entries=3$', 'production_entries=-3') }
$cold_manifest = '{"usa_retail":{"elf":"a"},"europe_retail":{"elf":"c"},"europe_beta":{"elf":"e"},"japan_retail":{"elf":"g","ledger":"i"}}'
$cold = Read-BuildManifest $cold_manifest -Cold
if ($cold.Count -ne 4 -or $cold['japan_retail']['ledger'] -cne 'i' -or
    $cold['usa_retail'].ContainsKey('cache')) {
    throw 'Cold manifest fields not preserved'
}
$cases++
Expect-Rejection { Read-BuildManifest $cold_manifest }
Expect-Rejection { Read-BuildManifest $manifest -Cold }
Expect-Rejection { Read-BuildManifest ($cold_manifest.Replace('"elf":"e"', '"cache":"f"')) -Cold }
if ($cases -ne 19) { throw 'Unexpected synthetic case count' }
Write-Output "four_build_contract_cases=$cases failures=0"

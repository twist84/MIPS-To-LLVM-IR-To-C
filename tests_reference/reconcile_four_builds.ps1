# Local-only four-build reconciliation. Never run private inputs in hosted CI.
param(
    [Parameter(Mandatory)][string]$Manifest,
    [Parameter(Mandatory)][string]$ProductionAudit,
    [Parameter(Mandatory)][string]$Consumer
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'reconcile_four_builds_contract.ps1')
$manifest_item = Get-Item -LiteralPath $Manifest
if ($manifest_item.Length -gt 64KB) { throw 'Manifest exceeds limit' }
$rows = Read-BuildManifest ([System.IO.File]::ReadAllText($manifest_item.FullName))
$base = $manifest_item.DirectoryName
$adapter = Join-Path $PSScriptRoot 'reconcile_discovery.ps1'

# Validate all input availability and distinct identities before any run.
$elf_hashes = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
$cache_hashes = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
$inputs = [ordered]@{}
foreach ($id in $script:build_ids) {
    $row = $rows[$id]
    $resolved = @{}
    foreach ($key in $row.Keys) {
        $path = [System.IO.Path]::GetFullPath($row[$key], $base)
        if (-not [System.IO.File]::Exists($path)) { throw "Missing $key for $id" }
        $resolved[$key] = $path
    }
    $elf_digest = (Get-FileHash -LiteralPath $resolved['elf'] -Algorithm SHA256).Hash
    $cache_digest = (Get-FileHash -LiteralPath $resolved['cache'] -Algorithm SHA256).Hash
    if (-not $elf_hashes.Add($elf_digest) -or -not $cache_hashes.Add($cache_digest)) {
        throw 'Repeated ELF or cache identity across builds'
    }
    $resolved['elf_digest'] = $elf_digest
    $resolved['cache_digest'] = $cache_digest
    $inputs[$id] = $resolved
}
$results = [ordered]@{}
foreach ($id in $script:build_ids) {
    $row = $inputs[$id]
    $arguments = @{
        Elf = $row['elf']; Cache = $row['cache']
        ProductionAudit = $ProductionAudit; Consumer = $Consumer
    }
    if ($row.ContainsKey('ledger')) { $arguments['Ledger'] = $row['ledger'] }
    $lines = @(& $adapter @arguments)
    $results[$id] = Read-Aggregate $lines
}
# Check that the preflight identities still hold, even for earlier builds.
foreach ($id in $script:build_ids) {
    $row = $inputs[$id]
    if ((Get-FileHash -LiteralPath $row['elf'] -Algorithm SHA256).Hash -cne $row['elf_digest'] -or
        (Get-FileHash -LiteralPath $row['cache'] -Algorithm SHA256).Hash -cne $row['cache_digest']) {
        throw "Input changed during four-build comparison: $id"
    }
}
# No paths, hashes, addresses, or raw tool output. No partial report on failure.
[ordered]@{
    schema = 'ee-four-build-reconciliation-v1'
    scope = 'same_image_entry_reconciliation'
    builds = $results
} | ConvertTo-Json -Depth 8

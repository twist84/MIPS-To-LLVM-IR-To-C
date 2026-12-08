# Local-only cold discovery. Never run proprietary inputs on hosted CI.
param(
    [Parameter(Mandatory)][string]$Manifest,
    [Parameter(Mandatory)][string]$Recompiler,
    [Parameter(Mandatory)][string]$ProductionAudit,
    [Parameter(Mandatory)][string]$Consumer
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$PSNativeCommandUseErrorActionPreference = $false
. (Join-Path $PSScriptRoot 'reconcile_four_builds_contract.ps1')
$manifest_item = Get-Item -LiteralPath $Manifest
if ($manifest_item.Length -gt 64KB) { throw 'Manifest exceeds limit' }
$rows = Read-BuildManifest ([System.IO.File]::ReadAllText($manifest_item.FullName)) -Cold
$base = $manifest_item.DirectoryName
$hashes = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
$identities = [ordered]@{}
$inputs = [ordered]@{}
foreach ($id in $script:build_ids) {
    $row = $rows[$id]
    $resolved = @{}
    foreach ($key in $row.Keys) {
        $path = [System.IO.Path]::GetFullPath($row[$key], $base)
        if (-not [System.IO.File]::Exists($path)) { throw "Missing $key for $id" }
        $resolved[$key] = $path
    }
    if ((Get-Item -LiteralPath $resolved['elf']).Length -gt 256MB) {
        throw "ELF exceeds reconciliation limit: $id"
    }
    $digest = (Get-FileHash -LiteralPath $resolved['elf'] -Algorithm SHA256).Hash
    if (-not $hashes.Add($digest)) { throw 'Repeated ELF identity across builds' }
    $identities[$id] = $digest
    $inputs[$id] = $resolved
}
$root = Join-Path ([System.IO.Path]::GetTempPath()) ('ee-cold-' + [Guid]::NewGuid().ToString('N'))
[void][System.IO.Directory]::CreateDirectory($root)
try {
    $generated = [ordered]@{}
    foreach ($id in $script:build_ids) {
        $row = $inputs[$id]
        $out = Join-Path $root $id
        if (Test-Path -LiteralPath $out) { throw 'Cold output already exists' }
        # In the pinned ee_recomp implementation the full discovery
        # snapshot is saved BEFORE max_functions caps IR emission.
        # Do not pass --function(s), --discovery-cache or any pilot.
        $null = & $Recompiler $row['elf'] $out '--max-functions=1' 2>&1
        if ($LASTEXITCODE -ne 0) { throw "Cold recompiler failed: $id" }
        $cache = Join-Path $out 'ee_discovery_cache.bin'
        if (-not [System.IO.File]::Exists($cache) -or
            (Get-Item -LiteralPath $cache).Length -lt 36) {
            throw "Cold discovery snapshot missing: $id"
        }
        if ((Get-FileHash -LiteralPath $row['elf'] -Algorithm SHA256).Hash -cne $identities[$id]) {
            throw "ELF changed during cold discovery: $id"
        }
        $generated[$id] = @{ elf = $row['elf']; cache = $cache }
        if ($row.ContainsKey('ledger')) { $generated[$id]['ledger'] = $row['ledger'] }
    }
    $generated_manifest = Join-Path $root 'generated.json'
    [System.IO.File]::WriteAllText($generated_manifest,
        ($generated | ConvertTo-Json -Depth 4), [System.Text.UTF8Encoding]::new($false))
    # The existing runner invokes the production cache-validating audit
    # for each ELF and refuses invalid or stale caches before comparison.
    $result = @(& (Join-Path $PSScriptRoot 'reconcile_four_builds.ps1')  -Manifest $generated_manifest -ProductionAudit $ProductionAudit -Consumer $Consumer)
    foreach ($id in $script:build_ids) {
        if ((Get-FileHash -LiteralPath $inputs[$id]['elf'] -Algorithm SHA256).Hash -cne $identities[$id]) {
            throw "ELF changed during reconciliation: $id"
        }
    }
    $result
} finally {
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction Stop
}

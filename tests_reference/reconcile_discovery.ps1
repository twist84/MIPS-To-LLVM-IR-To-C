# Local development adapter only. Requires PowerShell 7; no production
# dependency, no public artifacts, and no modification of ELF/cache/ledger.
param(
    [Parameter(Mandatory)][string]$Elf,
    [Parameter(Mandatory)][string]$Cache,
    [Parameter(Mandatory)][string]$ProductionAudit,
    [Parameter(Mandatory)][string]$Consumer,
    [string]$Ledger
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$PSNativeCommandUseErrorActionPreference = $false
$max_list = 16MB
$max_entries = 1000000

function Get-EntryKey([string]$Address) {
    if ($Address -cnotmatch '^0x[0-9a-fA-F]{1,8}$') {
        throw 'Invalid entry address'
    }
    $value = [Convert]::ToUInt32($Address.Substring(2), 16)
    if (($value % 4) -ne 0) { throw 'Unaligned entry address' }
    return ('0x{0:x8}' -f $value)
}

function Read-LabelMap($Object, [string[]]$Allowed) {
    if ($Object.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
        throw 'Invalid evidence map'
    }
    $map = [System.Collections.Generic.Dictionary[string,object]]::new(
        [System.StringComparer]::Ordinal)
    foreach ($property in $Object.EnumerateObject()) {
        $key = Get-EntryKey $property.Name
        if ($map.ContainsKey($key) -or $map.Count -ge $max_entries -or
            $property.Value.ValueKind -ne [System.Text.Json.JsonValueKind]::Array) {
            throw 'Duplicate or invalid evidence entry'
        }
        $labels = [System.Collections.Generic.HashSet[string]]::new(
            [System.StringComparer]::Ordinal)
        foreach ($item in $property.Value.EnumerateArray()) {
            if ($item.ValueKind -ne [System.Text.Json.JsonValueKind]::String) {
                throw 'Invalid evidence label'
            }
            $label = $item.GetString()
            if ($Allowed -cnotcontains $label -or -not $labels.Add($label)) {
                throw 'Unknown or duplicate evidence label'
            }
        }
        $map.Add($key, $labels)
    }
    return ,$map
}

function Get-UniqueProperty($Object, [string]$Name) {
    if ($Object.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
        throw 'Invalid evidence document'
    }
    $found = 0
    $value = $null
    foreach ($property in $Object.EnumerateObject()) {
        if ($property.Name -ceq $Name) {
            $found++
            $value = $property.Value
        }
    }
    if ($found -ne 1) { throw 'Missing or duplicate evidence property' }
    return $value
}

function Read-CacheFingerprint([string]$Path) {
    $stream = [System.IO.File]::OpenRead($Path)
    try {
        $reader = [System.IO.BinaryReader]::new($stream)
        if ([System.Text.Encoding]::ASCII.GetString($reader.ReadBytes(8)) -cne 'EEIDXC02') {
            throw 'Unexpected cache format'
        }
        return $reader.ReadUInt64().ToString('x16')
    } finally { $stream.Dispose() }
}

$elf_item = Get-Item -LiteralPath $Elf
if ($elf_item.Length -gt 256MB) { throw 'ELF exceeds reconciliation limit' }
$elf_hash = (Get-FileHash -LiteralPath $Elf -Algorithm SHA256).Hash
$cache_hash = (Get-FileHash -LiteralPath $Cache -Algorithm SHA256).Hash
$identity = Read-CacheFingerprint $Cache
$static_labels = @('elf_entry', 'stt_func', 'direct_call',
    'address_taken_heuristic', 'static_indirect_call')
$runtime_labels = @('runtime_cache_miss', 'runtime_table_sibling')

# The actual production tool validates the existing snapshot against the ELF.
$report_lines = & $ProductionAudit $Elf $Cache
if ($LASTEXITCODE -ne 0) { throw 'Production audit failed' }
$report_text = $report_lines -join "`n"
if ([System.Text.Encoding]::UTF8.GetByteCount($report_text) -gt $max_list) {
    throw 'Production audit report exceeds limit'
}
$report = [System.Text.Json.JsonDocument]::Parse([string]$report_text)
try {
    $source = Get-UniqueProperty $report.RootElement 'source'
    if ($source.ValueKind -ne [System.Text.Json.JsonValueKind]::String -or
        $source.GetString() -cne 'EEIDXC02') {
        throw 'Unexpected production audit source'
    }
    $inventory = Read-LabelMap (Get-UniqueProperty $report.RootElement 'entry_sources') $static_labels
} finally { $report.Dispose() }

$history_count = 0
$history_matched = 0
$history_outside = 0
if ($Ledger) {
    $ledger_item = Get-Item -LiteralPath $Ledger
    if ($ledger_item.Length -gt $max_list) { throw 'Ledger exceeds limit' }
    $document = [System.Text.Json.JsonDocument]::Parse(
        [System.IO.File]::ReadAllText($ledger_item.FullName))
    try {
        $digest = Get-UniqueProperty $document.RootElement 'elf_sha256'
        if ($digest.ValueKind -ne [System.Text.Json.JsonValueKind]::String -or
            $digest.GetString() -cnotmatch '^[0-9a-fA-F]{64}$' -or
            $digest.GetString() -ine $elf_hash) {
            throw 'Historical ledger ELF identity mismatch'
        }
        $history = Read-LabelMap (Get-UniqueProperty $document.RootElement 'entries') $runtime_labels
        $history_count = $history.Count
        foreach ($key in $history.Keys) {
            if ($history[$key].Count -eq 0) { throw 'Empty historical evidence' }
            if ($inventory.ContainsKey($key)) {
                $history_matched++
                $inventory[$key].UnionWith([System.Collections.Generic.IEnumerable[string]]$history[$key])
            } else {
                $history_outside++
            }
        }
    } finally { $document.Dispose() }
}
if ($history_count -ne ($history_matched + $history_outside)) {
    throw 'Historical evidence accounting mismatch'
}
if ((Get-FileHash -LiteralPath $Elf -Algorithm SHA256).Hash -cne $elf_hash -or
    (Get-FileHash -LiteralPath $Cache -Algorithm SHA256).Hash -cne $cache_hash) {
    throw 'Input changed during audit'
}

$rows = [System.Collections.Generic.List[string]]::new()
$rows.Add("EEIDXC02`t$identity")
foreach ($key in ($inventory.Keys | Sort-Object -CaseSensitive)) {
    $labels = @($inventory[$key] | Sort-Object -CaseSensitive)
    $value = if ($labels.Count -eq 0) { '-' } else { $labels -join ',' }
    $rows.Add("$key`t$value")
}
$temporary = [System.IO.Path]::GetTempFileName()
try {
    [System.IO.File]::WriteAllLines($temporary, $rows, [System.Text.Encoding]::ASCII)
    if ((Get-Item -LiteralPath $temporary).Length -gt $max_list) {
        throw 'Provenance export exceeds limit'
    }
    $consumer_lines = & $Consumer --reconcile-provenance $Elf $temporary
    if ($LASTEXITCODE -ne 0) { throw 'Reference reconciliation failed' }
    $consumer_lines
    Write-Output "historical_records=$history_count historical_matched=$history_matched historical_outside_inventory=$history_outside"
} finally { Remove-Item -LiteralPath $temporary -ErrorAction Stop }

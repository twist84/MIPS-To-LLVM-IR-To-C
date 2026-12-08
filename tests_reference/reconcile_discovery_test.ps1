# Synthetic local-adapter contract; no retail ELF or production artifacts.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$PSNativeCommandUseErrorActionPreference = $false
$adapter = Join-Path $PSScriptRoot 'reconcile_discovery.ps1'
$pwsh = (Get-Process -Id $PID).Path
$work = Join-Path ([System.IO.Path]::GetTempPath()) ([Guid]::NewGuid().ToString('N'))
[void][System.IO.Directory]::CreateDirectory($work)
$elf = Join-Path $work 'fixture.elf'
$cache = Join-Path $work 'fixture.cache'
$ledger = Join-Path $work 'fixture.json'
$audit = Join-Path $work 'audit.ps1'
$consumer = Join-Path $work 'consumer.ps1'
$report = Join-Path $work 'report.json'
$expected = Join-Path $work 'expected.txt'
$marker = Join-Path $work 'consumer-marker.txt'
$utf8 = [System.Text.UTF8Encoding]::new($false)
$ascii = [System.Text.Encoding]::ASCII
$cases = 0

function Write-Text([string]$Path, [string]$Text) {
    [System.IO.File]::WriteAllText($Path, $Text, $utf8)
}

function Write-Ledger([string]$Digest, [string]$Entries) {
    Write-Text $ledger ('{"elf_sha256":"' + $Digest + '","entries":' + $Entries + '}')
}

function Run-Case([string]$Name, [bool]$ShouldPass, [bool]$WithLedger,
    [string]$ExpectedSummary, [bool]$ExpectConsumer = $ShouldPass,
    [string]$FailureMessage = '') {
    Remove-Item -LiteralPath $marker -ErrorAction SilentlyContinue
    $arguments = @('-NoLogo', '-NoProfile', '-NonInteractive', '-File', $adapter,
        '-Elf', $elf, '-Cache', $cache, '-ProductionAudit', $audit,
        '-Consumer', $consumer)
    if ($WithLedger) { $arguments += @('-Ledger', $ledger) }
    $output = @(& $pwsh @arguments 2>&1)
    $code = $LASTEXITCODE
    $text = $output -join "`n"
    if (($code -eq 0) -ne $ShouldPass) {
        throw "Unexpected adapter exit in $Name : $text"
    }
    if ($ShouldPass -and ($output -cnotcontains $ExpectedSummary -or
        $output -cnotcontains 'synthetic_consumer=passed')) {
        throw "Incorrect aggregate output in $Name"
    }
    if (-not $ShouldPass -and $FailureMessage -and -not $text.Contains($FailureMessage)) {
        throw "Unexpected rejection in $Name : $text"
    }
    if ((Test-Path -LiteralPath $marker) -ne $ExpectConsumer) {
        throw "Unexpected consumer invocation in $Name"
    }
    if ($ExpectConsumer) {
        $export = [System.IO.File]::ReadAllText($marker)
        if (Test-Path -LiteralPath $export) { throw "Temporary export leaked in $Name" }
    }
    $script:cases++
    Write-Output "adapter_case=$Name passed=1"
}

try {
    # Deliberately synthetic files. The mock validates adapter behavior,
    # not the real production cache parser or ELF loader.
    [System.IO.File]::WriteAllBytes($elf, [byte[]](1, 2, 3, 4))
    $stream = [System.IO.File]::OpenWrite($cache)
    try {
        $writer = [System.IO.BinaryWriter]::new($stream)
        $writer.Write($ascii.GetBytes('EEIDXC02'))
        $writer.Write([uint64]0x1234)
    } finally { $stream.Dispose() }
    $digest = (Get-FileHash -LiteralPath $elf -Algorithm SHA256).Hash
    $env:EE_ADAPTER_REPORT = $report
    $env:EE_ADAPTER_EXPECTED = $expected
    $env:EE_ADAPTER_MARKER = $marker
    $env:EE_ADAPTER_ELF = $elf
    $env:EE_ADAPTER_CACHE = $cache
    $env:EE_ADAPTER_MOCK_FAILURE = 'none'
    Write-Text $audit @'
param([string]$Elf, [string]$Cache)
if ($Elf -cne $env:EE_ADAPTER_ELF -or $Cache -cne $env:EE_ADAPTER_CACHE) { exit 3 }
if ($env:EE_ADAPTER_MOCK_FAILURE -eq 'audit') { exit 4 }
[System.IO.File]::ReadAllText($env:EE_ADAPTER_REPORT)
if ($env:EE_ADAPTER_MOCK_FAILURE -eq 'mutation') {
    [System.IO.File]::AppendAllText($Cache, 'changed')
}
exit 0
'@
    Write-Text $consumer @'
param([string]$Mode, [string]$Elf, [string]$Export)
[System.IO.File]::WriteAllText($env:EE_ADAPTER_MARKER, $Export)
if ($Mode -cne '--reconcile-provenance' -or $Elf -cne $env:EE_ADAPTER_ELF) { exit 3 }
$actual = [System.IO.File]::ReadAllText($Export).Replace("`r`n", "`n")
$expected = [System.IO.File]::ReadAllText($env:EE_ADAPTER_EXPECTED).Replace("`r`n", "`n")
if ($actual -cne $expected) { exit 5 }
if ($env:EE_ADAPTER_MOCK_FAILURE -eq 'consumer') { exit 6 }
Write-Output 'synthetic_consumer=passed'
exit 0
'@
    $static = '{"source":"EEIDXC02","entry_sources":{"0x1000":["elf_entry"],"0x2000":[]}}'
    Write-Text $report $static
    Write-Text $expected "EEIDXC02`t0000000000001234`n0x00001000`telf_entry`n0x00002000`t-`n"
    Run-Case 'static_only' $true $false 'historical_records=0 historical_matched=0 historical_outside_inventory=0'

    Write-Ledger $digest '{"0x00001000":["runtime_cache_miss"],"0x2000":["runtime_table_sibling"],"0x3000":["runtime_cache_miss"]}'
    Write-Text $expected "EEIDXC02`t0000000000001234`n0x00001000`telf_entry,runtime_cache_miss`n0x00002000`truntime_table_sibling`n"
    Run-Case 'matched_and_outside' $true $true 'historical_records=3 historical_matched=2 historical_outside_inventory=1'

    Write-Ledger ('0' * 64) '{}'
    Run-Case 'wrong_identity' $false $true '' $false 'Historical ledger ELF identity mismatch'
    Write-Ledger $digest '{"0x1000":["direct_call"]}'
    Run-Case 'wrong_ledger_label' $false $true '' $false 'Unknown or duplicate evidence label'
    Write-Ledger $digest '{"0x1000":["runtime_cache_miss"],"0x00001000":["runtime_table_sibling"]}'
    Run-Case 'duplicate_normalized_address' $false $true '' $false 'Duplicate or invalid evidence entry'
    Write-Ledger $digest '{"0x1000":[]}'
    Run-Case 'empty_historical_evidence' $false $true '' $false 'Empty historical evidence'
    Write-Ledger $digest '{"0x1000":["runtime_cache_miss","runtime_cache_miss"]}'
    Run-Case 'duplicate_label' $false $true '' $false 'Unknown or duplicate evidence label'
    Write-Ledger $digest '{"0x1001":["runtime_cache_miss"]}'
    Run-Case 'unaligned_address' $false $true '' $false 'Unaligned entry address'
    Write-Text $report '{"source":"EEIDXC02","source":"EEIDXC02","entry_sources":{}}'
    Run-Case 'duplicate_report_property' $false $false '' $false 'Missing or duplicate evidence property'
    Write-Text $report '{"source":"EEIDXC02","entry_sources":{"0x1000":["runtime_cache_miss"]}}'
    Run-Case 'historical_label_in_static_report' $false $false '' $false 'Unknown or duplicate evidence label'
    Write-Text $report $static
    $env:EE_ADAPTER_MOCK_FAILURE = 'audit'
    Run-Case 'audit_failure' $false $false '' $false 'Production audit failed'
    $env:EE_ADAPTER_MOCK_FAILURE = 'consumer'
    Write-Text $expected "EEIDXC02`t0000000000001234`n0x00001000`telf_entry`n0x00002000`t-`n"
    Run-Case 'consumer_failure_cleanup' $false $false '' $true 'Reference reconciliation failed'
    $env:EE_ADAPTER_MOCK_FAILURE = 'mutation'
    Run-Case 'cache_changed' $false $false '' $false 'Input changed during audit'
    $env:EE_ADAPTER_MOCK_FAILURE = 'none'
    if ($cases -ne 13) { throw 'Incorrect fixture count' }
    Write-Output "adapter_cases=$cases failures=0"
} finally {
    foreach ($name in @('EE_ADAPTER_REPORT','EE_ADAPTER_EXPECTED','EE_ADAPTER_MARKER',
        'EE_ADAPTER_ELF','EE_ADAPTER_CACHE','EE_ADAPTER_MOCK_FAILURE')) {
        Remove-Item -LiteralPath "Env:$name" -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $work -Recurse -Force
}

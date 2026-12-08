# Pure aggregate and manifest validation for the local four-build adapter.
$script:build_ids = @('usa_retail', 'europe_retail', 'europe_beta', 'japan_retail')
$script:shared_buckets = @('shared_retained', 'shared_withheld', 'shared_conflicting')
$script:reference_buckets = $script:shared_buckets + @(
    'reference_only_retained', 'reference_only_withheld', 'reference_only_conflicting')
$script:production_buckets = $script:shared_buckets + @(
    'production_only_mapped', 'production_only_unmapped')
$script:reference_labels = @('elf_entry', 'symbol', 'call', 'frame', 'leaf',
    'tail_stub', 'pointer', 'array_slot', 'family_member', 'mixed_pointer',
    'pointer_only', 'path_hint', 'text_hint', 'identifier_hint',
    'small_scalar_hint', 'section_conflict')
$script:production_labels = @('elf_entry', 'stt_func', 'direct_call',
    'address_taken_heuristic', 'static_indirect_call', 'runtime_cache_miss',
    'runtime_table_sibling', 'unattributed', 'multiple_sources')
$script:summary_names = @('production_entries', 'reference_records') +
    $script:reference_buckets + @('production_only_mapped', 'production_only_unmapped',
    'historical_records', 'historical_matched', 'historical_outside_inventory')

function Get-AggregateKeys {
    $script:summary_names
    foreach ($bucket in $script:reference_buckets) {
        foreach ($label in $script:reference_labels) { "$($bucket)_reference_$label" }
    }
    foreach ($bucket in $script:production_buckets) {
        foreach ($label in $script:production_labels) { "$($bucket)_$label" }
    }
}

function Read-Aggregate([string[]]$Lines) {
    $allowed = @(Get-AggregateKeys)
    $counts = [System.Collections.Generic.Dictionary[string,long]]::new(
        [System.StringComparer]::Ordinal)
    foreach ($line in $Lines) {
        if ([string]::IsNullOrWhiteSpace($line)) { throw 'Empty aggregate line' }
        foreach ($token in ($line -split ' ')) {
            if ($token -cnotmatch '^([a-z_]+)=([0-9]{1,7})$') {
                throw 'Malformed aggregate token'
            }
            $key = $Matches[1]
            $value = [long]$Matches[2]
            if ($allowed -cnotcontains $key -or $counts.ContainsKey($key) -or
                $value -gt 1000000) { throw 'Unexpected or duplicate aggregate field' }
            $counts.Add($key, $value)
        }
    }
    if ($counts.Count -ne $allowed.Count) { throw 'Incomplete aggregate report' }
    $shared = 0L
    foreach ($bucket in $script:shared_buckets) { $shared += $counts[$bucket] }
    $reference_only = $counts['reference_only_retained'] +
        $counts['reference_only_withheld'] + $counts['reference_only_conflicting']
    if ($counts['reference_records'] -ne ($shared + $reference_only) -or
        $counts['production_entries'] -ne ($shared + $counts['production_only_mapped'] +
            $counts['production_only_unmapped']) -or
        $counts['historical_records'] -ne ($counts['historical_matched'] +
            $counts['historical_outside_inventory']) -or
        $counts['historical_matched'] -gt $counts['production_entries']) {
        throw 'Aggregate partition mismatch'
    }
    foreach ($bucket in $script:reference_buckets) {
        foreach ($label in $script:reference_labels) {
            if ($counts["$($bucket)_reference_$label"] -gt $counts[$bucket]) {
                throw 'Reference evidence exceeds bucket'
            }
        }
    }
    foreach ($bucket in $script:production_buckets) {
        foreach ($label in $script:production_labels) {
            if ($counts["$($bucket)_$label"] -gt $counts[$bucket]) {
                throw 'Production evidence exceeds bucket'
            }
        }
        if ($counts["$($bucket)_multiple_sources"] +
            $counts["$($bucket)_unattributed"] -gt $counts[$bucket]) {
            throw 'Contradictory provenance aggregate'
        }
    }
    $ordered = [ordered]@{}
    foreach ($key in $allowed) { $ordered[$key] = $counts[$key] }
    return $ordered
}

function Read-BuildManifest([string]$Text, [switch]$Cold) {
    $document = [System.Text.Json.JsonDocument]::Parse($Text)
    try {
        if ($document.RootElement.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
            throw 'Expected four-build manifest object'
        }
        $rows = [System.Collections.Generic.Dictionary[string,object]]::new(
            [System.StringComparer]::Ordinal)
        foreach ($entry in $document.RootElement.EnumerateObject()) {
            if ($script:build_ids -cnotcontains $entry.Name -or $rows.ContainsKey($entry.Name) -or
                $entry.Value.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
                throw 'Unknown or duplicate build'
            }
            $row = [System.Collections.Generic.Dictionary[string,string]]::new(
                [System.StringComparer]::Ordinal)
            foreach ($field in $entry.Value.EnumerateObject()) {
                $fields = if ($Cold) { @('elf', 'ledger') } else { @('elf', 'cache', 'ledger') }
                if ($fields -cnotcontains $field.Name -or
                    $row.ContainsKey($field.Name) -or
                    $field.Value.ValueKind -ne [System.Text.Json.JsonValueKind]::String -or
                    [string]::IsNullOrWhiteSpace($field.Value.GetString())) {
                    throw 'Unknown, duplicate or invalid manifest field'
                }
                $row.Add($field.Name, $field.Value.GetString())
            }
            if (-not $row.ContainsKey('elf') -or
                (-not $Cold -and -not $row.ContainsKey('cache'))) {
                throw 'Build lacks required input'
            }
            $rows.Add($entry.Name, $row)
        }
        if ($rows.Count -ne $script:build_ids.Count) { throw 'Expected exactly four builds' }
        return ,$rows
    } finally { $document.Dispose() }
}

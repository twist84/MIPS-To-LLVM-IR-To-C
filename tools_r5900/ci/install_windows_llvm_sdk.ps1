param(
    [Parameter(Mandatory=$true)][string]$Root
)
$ErrorActionPreference = 'Stop'
$version = '22.1.8'
$sha = 'd96c2cc1736f4eb7fa43cb9bbdf56d93551a9ae0a9aadb9c99c3c3b2b712a234'
$tempRoot = $env:RUNNER_TEMP
if ([string]::IsNullOrWhiteSpace($tempRoot)) {
    $tempRoot = [System.IO.Path]::GetTempPath()
}
$archive = Join-Path $tempRoot "llvm-sdk-$version-win-x64.tar.xz"
$url = "https://github.com/llvm/llvm-project/releases/download/llvmorg-$version/clang%2Bllvm-$version-x86_64-pc-windows-msvc.tar.xz"
if (Test-Path -LiteralPath $Root) {
    $destination = Get-Item -LiteralPath $Root -Force
    if (!$destination.PSIsContainer -or
        ($destination.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -or
        @(Get-ChildItem -LiteralPath $Root -Force).Count -ne 0) {
        throw "SDK destination must be absent or an ordinary empty directory: $Root"
    }
}
# Preserve the verified archive until the complete SDK has been published.
# A partial or checksum-invalid download is never used for extraction.
if (!(Test-Path -LiteralPath $archive -PathType Leaf) -or
    (Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash.ToLowerInvariant() -ne $sha) {
    & curl.exe --fail --location --retry 3 --output $archive $url
    if ($LASTEXITCODE -ne 0) { throw 'LLVM SDK download failed' }
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash.ToLowerInvariant() -ne $sha) {
        throw 'LLVM SDK archive checksum mismatch'
    }
} else {
    Write-Host "Reusing verified SDK archive: $archive"
}
# Python 3.12 tarfile handles XZ internally, unlike some Windows tar.exe
# installations which need an external xz program.
& python (Join-Path $PSScriptRoot 'extract_windows_llvm_sdk.py') $archive $Root $sha
if ($LASTEXITCODE -ne 0) {
    throw "LLVM SDK extraction failed; verified archive retained: $archive"
}
Remove-Item -LiteralPath $archive -Force
Write-Host "LLVM $version development SDK installed: $Root"

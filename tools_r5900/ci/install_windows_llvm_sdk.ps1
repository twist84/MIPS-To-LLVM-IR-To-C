param(
    [Parameter(Mandatory=$true)][string]$Root
)
$ErrorActionPreference = 'Stop'
$version = '22.1.8'
$sha = 'd96c2cc1736f4eb7fa43cb9bbdf56d93551a9ae0a9aadb9c99c3c3b2b712a234'
$archive = Join-Path $env:RUNNER_TEMP 'llvm-sdk-win-x64.tar.xz'
$url = "https://github.com/llvm/llvm-project/releases/download/llvmorg-$version/clang%2Bllvm-$version-x86_64-pc-windows-msvc.tar.xz"
if (Test-Path $Root) {
    throw "SDK destination must be fresh: $Root"
}
New-Item -ItemType Directory -Path $Root | Out-Null
try {
    & curl.exe --fail --location --retry 3 --output $archive $url
    if ($LASTEXITCODE -ne 0) { throw 'LLVM SDK download failed' }
    if ((Get-FileHash -Algorithm SHA256 $archive).Hash.ToLowerInvariant() -ne $sha) {
        throw 'LLVM SDK archive checksum mismatch'
    }
    & tar.exe -xf $archive -C $Root --strip-components=1
    if ($LASTEXITCODE -ne 0) { throw 'LLVM SDK extraction failed' }
    foreach ($relative in @('bin/clang.exe', 'bin/lld-link.exe', 'include/llvm/IR/Module.h',
                            'lib/cmake/llvm/LLVMConfig.cmake', 'lib/LLVMCore.lib',
                            'lib/LLVMIRReader.lib', 'lib/LLVMSupport.lib')) {
        if (!(Test-Path (Join-Path $Root $relative) -PathType Leaf)) {
            throw "Incomplete LLVM development SDK: $relative"
        }
    }
    Set-Content -Path (Join-Path $Root 'foundation-sdk-receipt.txt') -Value $sha -Encoding ascii
} finally {
    Remove-Item $archive -Force -ErrorAction SilentlyContinue
}

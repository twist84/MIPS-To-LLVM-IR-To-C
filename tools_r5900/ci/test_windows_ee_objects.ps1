# Windows production EE object emission and differential execution gate.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
Set-Location $root

function Invoke-Checked {
    param([string]$Executable, [string[]]$Arguments)
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Executable exited with code $LASTEXITCODE"
    }
}

$sdk = $env:FOUNDATION_LLVM_SDK
if (!$sdk) { throw 'Missing pinned LLVM SDK environment' }
$clang = Join-Path $sdk 'bin/clang.exe'
$cxx = Join-Path $sdk 'bin/clang++.exe'
$converter = Join-Path $root 'build-llvm-to-c-windows/llvm_to_c/llvm_to_c.exe'
$build = Join-Path $root 'build-ee-windows'
$wheelhouse = Join-Path $env:RUNNER_TEMP 'foundation-wheels-win'
$venv = Join-Path $build 'ee-venv'
New-Item -ItemType Directory -Force -Path $build, $wheelhouse | Out-Null

# Use the hosted runner's installed 3.12 interpreter, not the rolling
# default Python (which may be too new for the pinned binary wheel).
$pythonRoot = Join-Path $env:RUNNER_TOOL_CACHE 'Python'
$python = Get-ChildItem $pythonRoot -Directory |
    Where-Object { $_.Name -match '^3\.12\.\d+$' } |
    Sort-Object { [version]$_.Name } -Descending |
    ForEach-Object { Join-Path $_.FullName 'x64/python.exe' } |
    Where-Object { Test-Path $_ -PathType Leaf } |
    Select-Object -First 1
if (!$python) { throw 'Hosted Windows Python 3.12 x64 not found' }
Invoke-Checked $python @('-c', 'import sys, struct; assert sys.version_info[:2] == (3, 12) and struct.calcsize("P") == 8')
Invoke-Checked $python @('-m', 'venv', $venv)
$python = Join-Path $venv 'Scripts/python.exe'
if (!(Get-ChildItem $wheelhouse -Filter 'llvmlite-0.50.0-cp312-*-win_amd64.whl')) {
    Invoke-Checked $python @('-m', 'pip', 'download', '--only-binary=:all:', '--no-deps',
        '--dest', $wheelhouse, 'llvmlite==0.50.0')
}
Invoke-Checked $python @('-m', 'pip', 'install', '--no-index', '--find-links',
    $wheelhouse, 'llvmlite==0.50.0')
Invoke-Checked 'cmake' @('-S', '.', '-B', $build, '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release', "-DCMAKE_C_COMPILER=$clang", "-DCMAKE_CXX_COMPILER=$cxx",
    '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL', '-DMIPS_BUILD_R5900=ON',
    '-DMIPS_BUILD_R3000A=OFF', '-DMIPS_BUILD_LLVM_TO_C=OFF',
    "-DPython3_EXECUTABLE=$python")
Invoke-Checked 'cmake' @('--build', $build, '--parallel', '2', '--target',
    'ee_scalar_specialize_ir_fixture', 'ee_control_flow_ir_fixture',
    'ee_checked_ir_fixture', 'ee_mmi_ir_fixture', 'ee_fpu_compare_ir_fixture',
    'ee_vu0_transfer_ir_fixture')
$fixtures = Join-Path $build 'r5900'
$inventory = Join-Path $build 'llvm-to-c-inventory'
Invoke-Checked $python @('tests_llvm_to_c/audit_ee_ir.py', $converter,
    $fixtures, $inventory, $clang, '--ee-object-pilot')
Invoke-Checked $python @('tests_llvm_to_c/test_ee_build.py', $inventory,
    (Join-Path $fixtures 'ee_core.lib'), $converter, $clang)

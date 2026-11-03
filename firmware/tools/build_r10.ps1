[CmdletBinding()]
param([string]$ToolchainBin = '', [string]$SourceRoot = '')

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (-not $SourceRoot) { $SourceRoot = Split-Path -Parent $PSScriptRoot }
$SourceRoot = (Resolve-Path -LiteralPath $SourceRoot).Path
if (-not $ToolchainBin) { $ToolchainBin = $env:WCH_GCC_BIN }
if (-not $ToolchainBin) {
    $ToolchainBin = 'E:\MRS\MounRiver_Studio3\resources\app\resources\win32\components\WCH\Toolchain\RISC-V Embedded GCC12\bin'
}
$ToolchainBin = (Resolve-Path -LiteralPath $ToolchainBin).Path
$gcc = Join-Path $ToolchainBin 'riscv-wch-elf-gcc.exe'
$objcopy = Join-Path $ToolchainBin 'riscv-wch-elf-objcopy.exe'
foreach ($tool in @($gcc, $objcopy)) {
    if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) { throw "Missing WCH GCC12 tool: $tool" }
}
$outDir = Join-Path $SourceRoot 'build\p3'
New-Item -ItemType Directory -Path $outDir -Force | Out-Null
$outBase = Join-Path $outDir 'ch570q_p3'
foreach ($ext in @('.hex', '.bin')) {
    $oldOutput = $outBase + $ext
    if (Test-Path -LiteralPath $oldOutput) { Remove-Item -LiteralPath $oldOutput }
}
$target = @('-march=rv32imc_zba_zbb_zbc_zbs_xw', '-mabi=ilp32', '-mcmodel=medany', '-msmall-data-limit=8', '-mno-save-restore')
$flags = @('-std=gnu99', '-Os', '-g3', '-fsigned-char', '-ffunction-sections', '-fdata-sections', '-fno-common', '-fstack-usage', '-fno-builtin-memcpy', '-fno-builtin-memset', '-fno-tree-loop-distribute-patterns')
$defines = @('-DFREQ_SYS=100000000', '-DAPP_PROFILE=3', '-DP1_ROLE_TX=0', '-DP1_ACK_ENABLED=0', '-DP1_RF_CHANNEL=16', '-DP2_ROLE_MASTER=0', '-DP2_RF_CHANNEL=39', '-DP2_DIAG_BUTTON=0', '-DBOARD_HSE_CAP=-1', '-DP2_RF_PHY_PROPERTY=PHY_MODE_PHY_1M')
$dirs = @('app', 'board', 'core', 'drivers', 'services')
$includes = @($SourceRoot)
foreach ($dir in $dirs + @('vendor\wch\StdPeriphDriver\inc', 'vendor\wch\RVMSIS', 'vendor\wch\Startup', 'vendor\wch\RF')) {
    $includes += Join-Path $SourceRoot $dir
}
$includes = @($includes | Sort-Object -Unique | ForEach-Object { '-I' + $_ })
$excluded = @('p1_frame.c', 'radio_p1.c', 'button_led.c', 'diagnostics.c')
$projectSources = @($dirs | ForEach-Object {
    Get-ChildItem -LiteralPath (Join-Path $SourceRoot $_) -Filter '*.c' -File -Recurse |
        Where-Object { $_.Name -notin $excluded } | ForEach-Object { $_.FullName }
} | Sort-Object -Unique)
$vendorSources = @('CH57x_sys.c', 'CH57x_clk.c', 'CH57x_gpio.c', 'CH57x_uart.c', 'CH57x_timer.c') |
    ForEach-Object { Join-Path $SourceRoot ('vendor\wch\StdPeriphDriver\' + $_) }
function Invoke-Tool([string]$Exe, [string[]]$ToolArgs) {
    & $Exe @ToolArgs
    if ($LASTEXITCODE -ne 0) { throw "Tool failed ($LASTEXITCODE): $Exe" }
}
$objects = @()
foreach ($source in $projectSources + $vendorSources) {
    $relative = $source.Substring($SourceRoot.Length).TrimStart([char[]]@('\', '/'))
    $object = Join-Path $outDir ('obj\' + [IO.Path]::ChangeExtension($relative, '.o'))
    New-Item -ItemType Directory -Path (Split-Path -Parent $object) -Force | Out-Null
    $warnings = @('-Wall', '-Wextra')
    if ($source -in $projectSources) { $warnings += '-Werror' }
    Invoke-Tool $gcc ($target + $flags + $warnings + $defines + $includes + @('-MMD', '-MP', '-c', $source, '-o', $object))
    $objects += $object
}
$startup = Join-Path $outDir 'obj\startup_CH572.o'
Invoke-Tool $gcc ($target + $defines + $includes + @('-g3', '-x', 'assembler-with-cpp', '-c', (Join-Path $SourceRoot 'vendor\wch\Startup\startup_CH572.S'), '-o', $startup))
$objects += $startup
$link = $target + @('-nostartfiles', '--specs=nano.specs', '--specs=nosys.specs', '-T', (Join-Path $SourceRoot 'linker\P3.ld'), '-Wl,--gc-sections', '-Wl,--print-memory-usage', ('-Wl,-Map=' + $outBase + '.map')) + $objects
$link += @('-Wl,--wrap=memcpy', '-Wl,--wrap=memset', '-Wl,--start-group', (Join-Path $SourceRoot 'vendor\wch\RF\libCH57xRF.a'), '-lc', '-lm', '-lgcc', '-Wl,--end-group', '-o', ($outBase + '.elf'))
Invoke-Tool $gcc $link
Invoke-Tool $objcopy @('-O', 'ihex', ($outBase + '.elf'), ($outBase + '.hex'))
Invoke-Tool $objcopy @('-O', 'binary', ($outBase + '.elf'), ($outBase + '.bin'))
Write-Host "Built: $outBase.hex"
Write-Host "Built: $outBase.bin"

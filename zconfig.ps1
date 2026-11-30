$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$sourceRoot = $PSScriptRoot
$unattended = $false
$globalInstall = $false
$options = @($args)
foreach ($argument in $options) {
    if ($argument -ceq '--') { break }
    if ($argument -cin @('-h', '--help')) {
        Get-Content -LiteralPath (Join-Path $sourceRoot 'scripts/zconfig-help.txt')
        exit 0
    }
    if ($argument -cin @('-g', '--global')) { $globalInstall = $true }
    if ($argument -ceq '--non-interactive') { $unattended = $true }
}

if (!$unattended -and !$options.Count -and ![Console]::IsInputRedirected) {
    $compiler = Read-Host 'Compiler [clang]'
    $build = Read-Host 'Build [release]'
    $components = Read-Host 'Components [foundation]'
    $profile = Read-Host 'Profile [consumer]'
    if ($compiler) { $options += "--compiler=$compiler" }
    if ($build) { $options += "--build=$build" }
    if ($components) { $options += "--components=$components" }
    if ($profile) { $options += "--profile=$profile" }
}

$setup = Join-Path $sourceRoot 'scripts/setup-windows-tools.ps1'
$cache = $env:Z_DEPENDENCY_CACHE
$scratch = Join-Path ([IO.Path]::GetTempPath()) ("z-configure-" + [Guid]::NewGuid().ToString('N'))
if (!$cache) { $cache = Join-Path $scratch archives }
$interactive = !$unattended -and ![Console]::IsInputRedirected
$setupOptions = @{
    Cache = $cache
    Interactive = $interactive
    InstalledOnly = !$interactive -and !$globalInstall
    GlobalInstall = $globalInstall
    PreferInstalled = $true
}
$savedZprove = $env:ZPROVE_JS
try {
    & $setup @setupOptions -Tools @('cmake')

    [void] [IO.Directory]::CreateDirectory($scratch)
    $driver = Join-Path $sourceRoot 'cmake/ZConfigureCLI.cmake'
    & cmake "-DZ_CLI_SOURCE=$sourceRoot" "-DZ_CLI_CWD=$((Get-Location).Path)" `
        "-DZ_CLI_OUTPUT=$scratch" -P $driver -- @options
    if ($LASTEXITCODE) { exit $LASTEXITCODE }

    $buildHost, $target, $compiler, $buildDir = Get-Content -LiteralPath (Join-Path $scratch host)
    $selection = @(Get-Content -LiteralPath (Join-Path $scratch selection))
    $configure = @(Get-Content -LiteralPath (Join-Path $scratch configure))
    if ($target -ceq $buildHost) {
        & $setup @setupOptions -Tools @('cmake', 'ninja', $compiler) -Selection $selection
    } else {
        & $setup @setupOptions -Tools @('ninja')
    }
    & cmake -S $sourceRoot -B $buildDir -G Ninja @selection @configure
    exit $LASTEXITCODE
} catch {
    [Console]::Error.WriteLine("zconfig: $($_.Exception.Message)")
    exit 1
} finally {
    $env:ZPROVE_JS = $savedZprove
    if (Test-Path -LiteralPath $scratch) { Remove-Item -LiteralPath $scratch -Recurse }
}

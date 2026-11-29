$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$sourceRoot = $PSScriptRoot
$unattended = $false
$options = @($args)
foreach ($argument in $options) {
    if ($argument -ceq '--') { break }
    if ($argument -cin @('-h', '--help')) {
        Get-Content -LiteralPath (Join-Path $sourceRoot 'scripts/zconfig-help.txt')
        exit 0
    }
    if ($argument -ceq '--non-interactive') { $unattended = $true }
}

if (!$unattended -and !$options.Count -and ![Console]::IsInputRedirected) {
    $compiler = Read-Host 'Compiler [gcc]'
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
if (!$cache) { $cache = Join-Path $env:LOCALAPPDATA 'Z/dependencies' }
$scratch = Join-Path ([IO.Path]::GetTempPath()) ("z-configure-" + [Guid]::NewGuid().ToString('N'))
try {
    $cmake = Get-Command cmake.exe -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($cmake) {
        $version = (& $cmake.Source --version | Select-Object -First 1)
        if ($version -notmatch '^cmake version ([0-9]+\.[0-9]+)' -or
            [Version] $Matches[1] -lt [Version] '3.25') { $cmake = $null }
    }
    if (!$cmake) { & $setup -Cache $cache -Tools @('cmake') -Offline:$unattended }

    [void] [IO.Directory]::CreateDirectory($scratch)
    $driver = Join-Path $sourceRoot 'cmake/ZConfigureCLI.cmake'
    & cmake "-DZ_CLI_SOURCE=$sourceRoot" "-DZ_CLI_CWD=$((Get-Location).Path)" `
        "-DZ_CLI_OUTPUT=$scratch" -P $driver -- @options
    if ($LASTEXITCODE) { exit $LASTEXITCODE }

    $buildHost, $target, $compiler, $buildDir = Get-Content -LiteralPath (Join-Path $scratch host)
    $selection = @(Get-Content -LiteralPath (Join-Path $scratch selection))
    $configure = @(Get-Content -LiteralPath (Join-Path $scratch configure))
    if ($target -ceq $buildHost) {
        & $setup -Cache $cache -Tools @('cmake', 'ninja', $compiler) -Selection $selection -Offline:$unattended
    } elseif (!(Get-Command ninja.exe -CommandType Application -ErrorAction SilentlyContinue)) {
        & $setup -Cache $cache -Tools @('ninja') -Offline:$unattended
    }
    & cmake -S $sourceRoot -B $buildDir -G Ninja @selection @configure
    exit $LASTEXITCODE
} catch {
    [Console]::Error.WriteLine("zconfig: $($_.Exception.Message)")
    exit 1
} finally {
    if (Test-Path -LiteralPath $scratch) { Remove-Item -LiteralPath $scratch -Recurse }
}

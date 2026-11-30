$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$sourceRoot = $PSScriptRoot
$unattended = $false
$scope = ''
$options = @($args)
$configureOptions = $false
for ($i = 0; $i -lt $options.Count; ++$i) {
    $argument = [string] $options[$i]
    if ($argument -ceq '--') { $configureOptions = $true; break }
    if ($argument -cin @('-h', '--help')) {
        Get-Content -LiteralPath (Join-Path $sourceRoot 'scripts/zconfig-help.txt')
        exit 0
    }
    if ($argument -ceq '--scope') {
        if ($i + 1 -ge $options.Count -or !$options[$i + 1] -or $options[$i + 1] -like '-*') {
            [Console]::Error.WriteLine('zconfig: --scope requires a value')
            exit 1
        }
        $argument = "--scope=$($options[++$i])"
    }
    if ($argument -ceq '-s') { $argument = '--scope=system' }
    if ($argument -ceq '-u') { $argument = '--scope=user' }
    if ($argument.StartsWith('--scope=', [StringComparison]::Ordinal)) {
        $scope = $argument.Substring(8)
        if ($scope -cnotin 'system', 'user', 'local') {
            [Console]::Error.WriteLine('zconfig: scope must be system, user, or local')
            exit 1
        }
    } elseif ($argument -ceq '--non-interactive') {
        $unattended = $true
    } elseif ($argument -cmatch '^(-g|--global(=.*)?)$') {
        [Console]::Error.WriteLine("zconfig: unknown option: $argument")
        exit 1
    } else {
        $configureOptions = $true
        if ($argument -cmatch '^(-a|--(target|compiler|architecture|build|build-dir|toolchain|build-tools-dir|prefix|components|disable-components|profile|test-modules|integration-modules|interop-modules|example-modules|benchmark-modules))$') {
            ++$i
        }
    }
}

$interactive = !$unattended -and ![Console]::IsInputRedirected
if ($interactive -and !$scope) {
    $scope = Read-Host 'Dependency scope [local] (system/user/local)'
    if ($scope -and $scope -cnotin 'system', 'user', 'local') {
        [Console]::Error.WriteLine('zconfig: scope must be system, user, or local')
        exit 1
    }
}
if (!$scope) { $scope = 'local' }
if ($interactive -and !$configureOptions) {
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
$setupOptions = @{
    Cache = $cache
    Scope = $scope
    PreferInstalled = $true
}
$savedZprove = $env:ZPROVE_JS
$savedDependencyPath = $env:Z_DEPENDENCY_PATH
$savedPython = $env:Z_DEPENDENCY_PYTHON
$env:Z_DEPENDENCY_PYTHON = ''
$env:Z_DEPENDENCY_PATH = ''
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
    & cmake -S $sourceRoot -B $buildDir -G Ninja @selection @configure `
        "-DZ_DEPENDENCY_BIN_PATH=$env:Z_DEPENDENCY_PATH" `
        "-DZ_DEPENDENCY_PREFIX_PATH=$env:CMAKE_PREFIX_PATH" `
        "-DZ_DEPENDENCY_PKG_CONFIG_PATH=$env:PKG_CONFIG_PATH" `
        "-DZ_DEPENDENCY_PKG_CONFIG=$env:PKG_CONFIG" `
        "-DZ_DEPENDENCY_PYTHON_EXECUTABLE=$env:Z_DEPENDENCY_PYTHON"
    exit $LASTEXITCODE
} catch {
    [Console]::Error.WriteLine("zconfig: $($_.Exception.Message)")
    exit 1
} finally {
    $env:ZPROVE_JS = $savedZprove
    $env:Z_DEPENDENCY_PATH = $savedDependencyPath
    $env:Z_DEPENDENCY_PYTHON = $savedPython
    if (Test-Path -LiteralPath $scratch) { Remove-Item -LiteralPath $scratch -Recurse }
}

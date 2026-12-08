$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$sourceRoot = $PSScriptRoot
$unattended = $false
$scope = ''
$options = @(
    for ($i = 0; $i -lt $args.Count; ++$i) {
        $argument = [string] $args[$i]
        # pwsh -File splits drive-qualified values written as --option=C:\path.
        if ($argument -cmatch '^--(build-dir|toolchain|build-tools-dir|prefix)=[A-Za-z]$' -and
            $i + 1 -lt $args.Count -and $args[$i + 1] -match '^[\\/]') {
            $argument = "${argument}:$($args[++$i])"
        }
        $argument
    }
)
$promptCompiler = $true
$promptBuild = $true
$promptCoverage = $true
$promptProfiling = $true
$promptComponents = $true
$promptProfile = $true
for ($i = 0; $i -lt $options.Count; ++$i) {
    $argument = [string] $options[$i]
    if ($argument -ceq '--') { break }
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
        switch -CaseSensitive ($argument.Split('=')[0]) {
            '--compiler' { $promptCompiler = $false }
            '-L' { $promptCompiler = $false }
            '--build' { $promptBuild = $false }
            '-d' { $promptBuild = $false }
            { $_ -cin @('-C', '--build-coverage', '--no-build-coverage') } { $promptCoverage = $false }
            { $_ -cin @('-p', '--build-profiling', '--no-build-profiling') } { $promptProfiling = $false }
            '-D' { $promptCompiler = $false; $promptBuild = $false }
            '--components' { $promptComponents = $false }
            '--profile' { $promptProfile = $false }
        }
        if ($argument -cmatch '^(-a|--(target|compiler|architecture|build|build-dir|toolchain|build-tools-dir|prefix|components|disable-components|profile|test-modules|integration-modules|interop-modules|example-modules|benchmark-modules))$') {
            ++$i
        }
    }
}

$interactive = !$unattended -and ![Console]::IsInputRedirected
$setup = Join-Path $sourceRoot 'scripts/setup-windows-tools.ps1'
$cache = $env:Z_DEPENDENCY_CACHE
$scratch = Join-Path ([IO.Path]::GetTempPath()) ("z-configure-" + [Guid]::NewGuid().ToString('N'))
if (!$cache) { $cache = Join-Path $scratch archives }
$setupOptions = @{
    Cache = $cache
    PreferInstalled = $true
    OfferPackageScopes = $interactive
}
$savedZprove = $env:ZPROVE_JS
$savedDependencyPath = $env:Z_DEPENDENCY_PATH
$env:Z_DEPENDENCY_PATH = ''
try {
    if ($interactive) {
        $menu = Join-Path $sourceRoot 'zinstall.ps1'
        if (!$scope) { $scope = & $menu --select-z-choice 'Dependency scope' local user system }
        if ($promptCompiler) {
            $compiler = & $menu --select-z-choice 'Compiler' clang gcc
            $options = @("--compiler=$compiler") + $options
        }
        if ($promptBuild) {
            $build = & $menu --select-z-choice 'Build' release debug
            $options = @("--build=$build") + $options
        }
        if ($promptComponents) {
            $choices = @(Get-Content -LiteralPath (Join-Path $sourceRoot 'scripts/zconfig-components.txt') |
                Where-Object { $_ -cnotlike 'packet - *' })
            $components = & $menu --select-z-choice 'Components' @choices
            if ($components -ceq 'custom') { $components = Read-Host 'Component or bundle names (comma-separated)' }
            $options = @("--components=$components") + $options
        }
        if ($promptProfile) {
            $choices = @(Get-Content -LiteralPath (Join-Path $sourceRoot 'scripts/zconfig-profiles.txt'))
            $profile = & $menu --select-z-choice 'Profile' @choices
            $options = @("--profile=$profile") + $options
        }
        if ($promptCoverage -and ((& $menu --select-z-choice 'Coverage' off on) -ceq 'on')) {
            $options = @('--build-coverage') + $options
        }
        if ($promptProfiling -and ((& $menu --select-z-choice 'Profiling' off on) -ceq 'on')) {
            $options = @('--build-profiling') + $options
        }
    }
    if (!$scope) { $scope = 'local' }
    $setupOptions.Scope = $scope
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
        $clangProfileLibrary = ''
        if ($compiler -eq 'clang' -and $configure -contains '-DZ_COVERAGE=ON' -and
            !($configure -like '-DCMAKE_TOOLCHAIN_FILE=*')) {
            $setupOptions.ClangProfileLibrary = [ref] $clangProfileLibrary
        }
        & $setup @setupOptions -Tools @('cmake', 'ninja', $compiler) -Selection $selection
        if ($clangProfileLibrary) { $configure += "-DZ_CLANG_PROFILE_LIBRARY:FILEPATH=$clangProfileLibrary" }
    } else {
        & $setup @setupOptions -Tools @('ninja')
    }
    & cmake --fresh -S $sourceRoot -B $buildDir -G Ninja @selection @configure `
        "-DZ_DEPENDENCY_BIN_PATH=$env:Z_DEPENDENCY_PATH" `
        "-DZ_DEPENDENCY_PREFIX_PATH=$env:CMAKE_PREFIX_PATH" `
        "-DZ_DEPENDENCY_PKG_CONFIG_PATH=$env:PKG_CONFIG_PATH" `
        "-DZ_DEPENDENCY_PKG_CONFIG=$env:PKG_CONFIG"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }

    if ($target -ceq $buildHost) {
        $selectionDirectory = Join-Path $sourceRoot build
        $record = Join-Path $selectionDirectory '.z-build-dir'
        $temporary = Join-Path $selectionDirectory ('.z-build-dir.' + [Guid]::NewGuid().ToString('N'))
        try {
            [void] [IO.Directory]::CreateDirectory($selectionDirectory)
            [IO.File]::WriteAllText($temporary, "$([IO.Path]::GetFullPath($buildDir))`n",
                [Text.UTF8Encoding]::new($false))
            try { [IO.File]::Replace($temporary, $record, [NullString]::Value) }
            catch [IO.FileNotFoundException] {
                # Bootstrap the record, or replace one published concurrently.
                try { [IO.File]::Move($temporary, $record) }
                catch [IO.IOException] { [IO.File]::Replace($temporary, $record, [NullString]::Value) }
            }
        } catch [UnauthorizedAccessException], [IO.IOException] {
            Write-Warning "Could not record the native build in $record. Select the build directory explicitly."
        } finally {
            if ([IO.File]::Exists($temporary)) { Remove-Item -LiteralPath $temporary -ErrorAction SilentlyContinue }
        }
    }
    exit 0
} catch {
    [Console]::Error.WriteLine("zconfig: $($_.Exception.Message)")
    exit 1
} finally {
    $env:ZPROVE_JS = $savedZprove
    $env:Z_DEPENDENCY_PATH = $savedDependencyPath
    if (Test-Path -LiteralPath $scratch) { Remove-Item -LiteralPath $scratch -Recurse }
}

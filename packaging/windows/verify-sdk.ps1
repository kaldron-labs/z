param(
    [Parameter(Mandatory = $true)]
    [string] $Archive,
    [Parameter(Mandatory = $true)]
    [string] $Cache,

    [switch] $AllComponents,

    [ValidatePattern('^[0-9a-fA-F]{64}$')]
    [string] $SourceSha256
)

$ErrorActionPreference = 'Stop'

function Invoke-ZNative([string] $Program, [string[]] $Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "$Program failed with exit code $LASTEXITCODE" }
}

$root = (Get-Item -LiteralPath (Join-Path $PSScriptRoot '../..')).FullName
$release = (Get-Content -Raw -LiteralPath (Join-Path $root VERSION)).Trim()
$package = Get-Item -LiteralPath $Archive
$name = "zof-$release-windows-x64-gcc.zip"
if ($package.Name -cne $name) { throw "Expected $name" }
$checksum = (Get-Content -Raw -LiteralPath "$($package.FullName).sha256").Trim()
$hash = (Get-FileHash -LiteralPath $package.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
if ($checksum -cne "$hash  $name") { throw "SHA256 checksum mismatch for $name" }

$work = Join-Path ([IO.Path]::GetTempPath()) ('Z SDK check ' + [Guid]::NewGuid().ToString('N'))
$sdk = Join-Path $work 'relocated SDK'
$savedPath = $env:PATH
$savedPrefix = $env:CMAKE_PREFIX_PATH
$savedPkg = $env:PKG_CONFIG
$savedPkgPath = $env:PKG_CONFIG_PATH
$passed = $false
try {
    [void] [IO.Directory]::CreateDirectory($sdk)
    Invoke-ZNative "$env:SystemRoot/System32/tar.exe" @('-xf', $package.FullName, '-C', $sdk)
    $manifest = Get-Content -Raw -LiteralPath (Join-Path $sdk 'manifest.json') | ConvertFrom-Json
    if ($manifest.build.version -cne $release -or $manifest.runtime -cne 'UCRT' -or
        $manifest.build.components -cnotcontains 'http') {
        throw 'Expected the matching Windows UCRT HTTP SDK'
    }
    if ($SourceSha256 -and $manifest.source_archive_sha256 -cne $SourceSha256.ToLowerInvariant()) {
        throw 'Windows SDK source archive digest mismatch'
    }
    $notices = @{
        'zof/LICENSE' = 'LICENSE'
        'libzof-m/LICENSE.MersenneTwister' = 'zm/src/LICENSE.MersenneTwister'
        'libzof-tls/LICENSE.Apache-2.0' = 'ztls/src/engine/LICENSE.Apache-2.0'
        'libzof-tls/NOTICE.txt' = 'ztls/src/engine/NOTICE.txt'
    }
    if ($manifest.build.components -ccontains 'df_db') {
        foreach ($filename in 'LICENSE.GPL-3.0', 'LICENSE.GCC-exception-3.1', 'NOTICE.txt') {
            $notices["libzof-df-db/$filename"] = "zdf_db/src/$filename"
        }
    }
    foreach ($notice in $notices.GetEnumerator()) {
        $installed = Join-Path $sdk "share/doc/$($notice.Key)"
        if (!(Test-Path -LiteralPath $installed -PathType Leaf) -or
            (Get-FileHash -LiteralPath $installed).Hash -cne (Get-FileHash -LiteralPath (Join-Path $root $notice.Value)).Hash) {
            throw "Missing or altered SDK license notice: $($notice.Key)"
        }
    }
    $locks = Join-Path $root 'packaging/dependencies'
    foreach ($lock in Get-ChildItem -LiteralPath $locks -Filter 'windows-*.json') {
        $expected = (Get-FileHash -LiteralPath $lock.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($manifest.dependency_locks.($lock.Name) -cne $expected) {
            throw "Dependency lock mismatch for $($lock.Name)"
        }
    }

    $components = @('http')
    if ($AllComponents) {
        $components = @('all')
        $buildInfo = Join-Path $sdk 'ZBuildInfo.tsv'
        $metadata = @{}
        foreach ($line in Get-Content -LiteralPath $buildInfo) {
            $field, $value = $line -split "`t", 2
            $metadata.Add($field, $value)
        }
        foreach ($field in @('version', 'configuration', 'architecture', 'system', 'compiler', 'cpu_baseline')) {
            if ($metadata[$field] -cne $manifest.build.$field) { throw "SDK metadata mismatch for $field" }
        }
        if ($metadata.components -cne ($manifest.build.components -join ';')) {
            throw 'SDK component inventory differs from its manifest'
        }
    }

    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $env:CMAKE_PREFIX_PATH = ''
    $env:PKG_CONFIG = ''
    $env:PKG_CONFIG_PATH = ''
    & (Join-Path $root 'scripts/setup-windows-tools.ps1') -Cache $Cache -FixtureInstallRoot (Join-Path $Cache tools) `
        -Tools @('cmake', 'ninja', 'gcc') -Components $components -Offline
    if ($AllComponents) {
        Invoke-ZNative cmake.exe @("-DZ_BUILD_INFO=$buildInfo", '-P', (Join-Path $root 'packaging/release-components.cmake'))
        $inventory = Get-Content -LiteralPath (Join-Path $sdk 'install-inventory.txt')
        if (!$inventory) { throw 'Empty SDK installation inventory' }
        foreach ($path in $inventory) {
            if (!$path -or [IO.Path]::IsPathRooted($path) -or $path -match '(^|/)\.\.(/|$)' -or
                !(Test-Path -LiteralPath (Join-Path $sdk $path) -PathType Leaf)) {
                throw "Missing or invalid SDK inventory path: $path"
            }
        }
    }
    $env:PATH = "$(Join-Path $sdk bin);$env:PATH"
    $env:CMAKE_PREFIX_PATH = "$sdk;$env:CMAKE_PREFIX_PATH"
    $env:PKG_CONFIG_PATH = "$(Join-Path $sdk 'lib/pkgconfig');$env:PKG_CONFIG_PATH"

    $config = (Join-Path $sdk 'lib/cmake/zof').Replace('\', '/')
    foreach ($sample in @('http', 'network')) {
        $consumer = Join-Path $work "$sample consumer"
        Copy-Item -LiteralPath (Join-Path $root "packaging/tests/$sample") -Destination $consumer -Recurse
        foreach ($mode in @('OFF', 'ON')) {
            $build = Join-Path $work "$sample-$mode"
            Invoke-ZNative cmake.exe @('-S', $consumer, '-B', $build, '-G', 'Ninja',
                "-DZ_CONSUMER_PKG_CONFIG=$mode")
            if ($mode -ceq 'OFF') {
                $settings = Get-Content -LiteralPath (Join-Path $build 'CMakeCache.txt')
                if ($settings -notcontains "zof_DIR:PATH=$config") {
                    throw "$sample did not discover the relocated SDK"
                }
            }
            Invoke-ZNative cmake.exe @('--build', $build, '--parallel', '1')
            Invoke-ZNative ctest.exe @('--test-dir', $build, '--no-tests=error', '--output-on-failure')
        }
    }
    $passed = $true
    Write-Output 'Windows SDK checksum, license notices, dependency locks, and relocated network consumers passed'
} finally {
    $env:PATH = $savedPath
    $env:CMAKE_PREFIX_PATH = $savedPrefix
    $env:PKG_CONFIG = $savedPkg
    $env:PKG_CONFIG_PATH = $savedPkgPath
    if ($passed) {
        Remove-Item -LiteralPath $work -Recurse
    } elseif (Test-Path -LiteralPath $work) {
        Write-Host "Windows SDK verification retained at $work"
    }
}

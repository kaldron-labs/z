param(
    [Parameter(Mandatory = $true)]
    [string] $BuildDirectory,
    [Parameter(Mandatory = $true)]
    [string] $OutputDirectory,

    [ValidatePattern('^[0-9a-fA-F]{64}$')]
    [string] $SourceSha256
)

$ErrorActionPreference = 'Stop'

function Invoke-ZNative([string] $Program, [string[]] $Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "$Program failed with exit code $LASTEXITCODE" }
}

$root = (Get-Item -LiteralPath (Join-Path $PSScriptRoot '../..')).FullName
$build = (Get-Item -LiteralPath $BuildDirectory).FullName
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
$source = Select-String -LiteralPath (Join-Path $build 'CMakeCache.txt') -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$'
if (!$source -or (Get-Item -LiteralPath $source.Matches[0].Groups[1].Value).FullName -ine $root) {
    throw 'Use the SDK packager from the source checkout that configured the build'
}
$metadata = [ordered] @{}
foreach ($line in Get-Content -LiteralPath (Join-Path $build 'ZBuildInfo.tsv')) {
    $field, $value = $line -split "`t", 2
    $metadata.Add($field, $value)
}
if ($metadata.system -cne 'Windows' -or $metadata.architecture -notmatch '^(AMD64|x86_64)$' -or
    $metadata.cpu_baseline -cne 'x86-64' -or $metadata.compiler -cnotmatch '^GNU [0-9]' -or
    $metadata.configuration -cne 'Release' -or $metadata.version -cnotmatch '^[0-9]+\.[0-9]+\.[0-9]+$') {
    throw 'SDK packaging requires a Windows x64 GCC Release build with the x86-64 CPU baseline'
}
foreach ($program in @('cmake.exe', 'objdump.exe', 'ar.exe')) {
    Get-Command $program -CommandType Application -ErrorAction Stop | Out-Null
}

$name = "zof-$($metadata.version)-windows-x64-gcc"
[void] [IO.Directory]::CreateDirectory($output)
$archive = Join-Path $output "$name.zip"
$checksum = "$archive.sha256"
if ((Test-Path -LiteralPath $archive) -or (Test-Path -LiteralPath $checksum)) {
    throw "The output already contains $name"
}
$stage = Join-Path ([IO.Path]::GetTempPath()) ("Z SDK " + [Guid]::NewGuid().ToString('N'))
$pending = Join-Path $output ('.' + [Guid]::NewGuid().ToString('N') + '.zip')
try {
    Invoke-ZNative cmake.exe @('--install', $build, '--prefix', $stage)
    Copy-Item -LiteralPath (Join-Path $build 'ZBuildInfo.tsv') -Destination (Join-Path $stage 'ZBuildInfo.tsv')
    $files = Get-Content -LiteralPath (Join-Path $build 'install_manifest.txt') | ForEach-Object {
        [IO.Path]::GetRelativePath($stage, $_).Replace('\', '/')
    }
    if (!$files) { throw 'SDK installation did not produce an inventory' }
    $files | Set-Content -LiteralPath (Join-Path $stage 'install-inventory.txt') -Encoding utf8
    foreach ($file in @('include/zof/ZuLib.hh', 'include/zof/ZBuildConfig.hh',
                        'include/zof/ZVersion.hh', 'lib/ZuUTF8.o',
                        'lib/cmake/zof/zofConfig.cmake', 'lib/pkgconfig/Zu.pc',
                        'bin/libZu.dll')) {
        if (!(Test-Path -LiteralPath (Join-Path $stage $file) -PathType Leaf)) {
            throw "The staged SDK is missing $file"
        }
    }
    foreach ($library in Get-ChildItem -LiteralPath (Join-Path $stage bin) -Filter 'libZ*.dll') {
        $format = Invoke-ZNative objdump.exe @('-f', $library.FullName)
        if (($format -join "`n") -cnotmatch 'architecture: i386:x86-64') {
            throw "$($library.Name) is not an x64 DLL"
        }
        $import = Join-Path $stage "lib/$($library.Name).a"
        if (!(Invoke-ZNative ar.exe @('t', $import))) {
            throw "The import library is empty: $import"
        }
    }
    $imports = Invoke-ZNative objdump.exe @('-p', (Join-Path $stage 'bin/libZu.dll'))
    if (($imports -join "`n") -notmatch 'DLL Name: (api-ms-win-crt-\S+|ucrtbase\.dll)') {
        throw 'The staged Zu DLL does not import the Windows Universal CRT'
    }
    $sections = Invoke-ZNative objdump.exe @('-h', (Join-Path $stage 'lib/ZuUTF8.o'))
    if (($sections -join "`n") -cnotmatch '\.rsrc') { throw 'The UTF-8 manifest object has no resource section' }

    $locks = [ordered] @{}
    foreach ($lock in Get-ChildItem -LiteralPath (Join-Path $root 'packaging/dependencies') -Filter 'windows-*.json' |
             Sort-Object Name) {
        $locks[$lock.Name] = (Get-FileHash -LiteralPath $lock.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    $metadata.components = $metadata.components -split ';'
    $manifest = [ordered] @{ build = $metadata; runtime = 'UCRT'; dependency_locks = $locks }
    if ($SourceSha256) { $manifest.source_archive_sha256 = $SourceSha256.ToLowerInvariant() }
    [IO.File]::WriteAllText((Join-Path $stage 'manifest.json'), ($manifest | ConvertTo-Json -Depth 5),
        [Text.UTF8Encoding]::new($false))

    Invoke-ZNative "$env:SystemRoot/System32/tar.exe" @('-a', '-cf', $pending, '-C', $stage, '.')
    $hash = (Get-FileHash -LiteralPath $pending -Algorithm SHA256).Hash.ToLowerInvariant()
    [IO.File]::Move($pending, $archive)
    "$hash  $name.zip" | Set-Content -LiteralPath $checksum -Encoding ascii
    Write-Output $archive
} finally {
    if (Test-Path -LiteralPath $pending) { Remove-Item -LiteralPath $pending }
    if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse }
}

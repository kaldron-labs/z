param(
    [Parameter(Mandatory = $true)]
    [string] $Cache,
    [ValidateSet('git', 'cmake', 'ninja', 'gcc', 'clang', 'perl', 'node')]
    [string[]] $Tools = @('git', 'cmake', 'ninja', 'gcc'),
    [string[]] $Components,
    [string[]] $TestModules,
    [string[]] $Selection,
    [switch] $Foundation,
    [switch] $TLS,
    [switch] $Brotli,
    [switch] $Offline
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$lockPath = Join-Path $PSScriptRoot '../packaging/dependencies/windows-tools.json'
$lock = Get-Content -Raw -LiteralPath $lockPath | ConvertFrom-Json
$Cache = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Cache)
$downloads = Join-Path $Cache downloads
$installs = Join-Path $Cache tools
[void] [IO.Directory]::CreateDirectory($downloads)
[void] [IO.Directory]::CreateDirectory($installs)

function Save-ZArchive($Name, $Pin) {
    $extension = [IO.Path]::GetExtension(([Uri] $Pin.url).AbsolutePath)
    $archive = Join-Path $downloads "$Name-$($Pin.sha256)$extension"
    if (Test-Path -LiteralPath $archive -PathType Leaf) {
        if ((Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash -ne $Pin.sha256) {
            throw "Checksum mismatch for $archive"
        }
    } else {
        if ($Offline) { throw "Missing cached archive for $Name at $archive" }
        $download = Join-Path $downloads ([Guid]::NewGuid().ToString('N'))
        try {
            Write-Host "Downloading $Name"
            Invoke-WebRequest -UseBasicParsing -Uri $Pin.url -OutFile $download
            if ((Get-FileHash -Algorithm SHA256 -LiteralPath $download).Hash -ne $Pin.sha256) {
                throw "Checksum mismatch for $($Pin.url)"
            }
            try { [IO.File]::Move($download, $archive) }
            catch {
                if (!(Test-Path -LiteralPath $archive -PathType Leaf) -or
                    (Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash -ne $Pin.sha256) { throw }
            }
        } finally {
            if (Test-Path -LiteralPath $download) { Remove-Item -LiteralPath $download }
        }
    }
    return $archive
}

function Expand-ZArchive($Archive, $Directory, [string[]] $Options) {
    & "$env:SystemRoot\System32\tar.exe" -xf $Archive -C $Directory @Options
    if ($LASTEXITCODE -ne 0) { throw "Cannot extract $Archive" }
}

function Set-ZGccManifestSpec([string] $Gcc) {
    $manifest = & $Gcc '-print-file-name=default-manifest.o'
    if ($LASTEXITCODE -ne 0) { throw 'Cannot locate the GCC default manifest' }
    if (!(Test-Path -LiteralPath $manifest.Trim() -PathType Leaf)) { return }

    $dump = & $Gcc -dumpspecs
    if ($LASTEXITCODE -ne 0) { throw 'Cannot read the GCC specs' }
    $endfile = [regex]::Match(($dump -join "`n"), '(?m)^\*endfile:\n([^\n]+)').Groups[1].Value
    $optional = '%{!shared:%:if-exists(default-manifest.o%s)}'
    if (!$endfile.Contains($optional)) { return }

    # The pinned WinLibs driver splits paths returned by if-exists at spaces.
    # Ordinary startup-file lookup preserves the path and the manifest.
    $libgcc = & $Gcc -print-libgcc-file-name
    if ($LASTEXITCODE -ne 0) { throw 'Cannot locate the GCC runtime directory' }
    $specs = Join-Path (Split-Path -Parent $libgcc.Trim()) specs
    if (Test-Path -LiteralPath $specs) { throw "Unexpected GCC specs file at $specs" }
    $resolved = $endfile.Replace($optional, '%{!shared:default-manifest.o%s}')
    [IO.File]::WriteAllText($specs, "*endfile:`n$resolved`n")
}

if ($TestModules -and $Tools -notcontains 'node') { $Tools += 'node' }
# Compiler bundles can also contain CMake and Ninja. Prefer the separately
# pinned build tools whenever the selection requests them.
$toolBins = foreach ($name in @('cmake', 'ninja', 'git', 'node', 'perl', 'gcc', 'clang')) {
    if ($name -notin $Tools) { continue }
    $tool = $lock.$name
    $archive = Save-ZArchive $name $tool
    $revision = if ($name -eq 'gcc') { '-2' } else { '' }
    $install = Join-Path $installs "$name-$($tool.sha256.Substring(0, 16))$revision"
    $executable = Join-Path $install $tool.executable
    if (!(Test-Path -LiteralPath $executable -PathType Leaf)) {
        $stage = Join-Path $installs ([Guid]::NewGuid().ToString('N'))
        try {
            [void] [IO.Directory]::CreateDirectory($stage)
            Expand-ZArchive $archive $stage $tool.paths
            if (!(Test-Path -LiteralPath (Join-Path $stage $tool.executable) -PathType Leaf)) {
                throw "Archive for $name is missing $($tool.executable)"
            }
            if ($name -eq 'gcc') { Set-ZGccManifestSpec (Join-Path $stage $tool.executable) }
            try { [IO.Directory]::Move($stage, $install) }
            catch { if (!(Test-Path -LiteralPath $executable -PathType Leaf)) { throw } }
        } finally {
            if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse }
        }
    }

    Write-Host $executable
    Split-Path -Parent $executable
}
$env:PATH = ((@($toolBins) + ($env:PATH -split ';')) | Select-Object -Unique) -join ';'

function Initialize-ZGtkSdk([string] $Prefix) {
    $moduleDir = $env:GDK_PIXBUF_MODULEDIR
    $moduleFile = $env:GDK_PIXBUF_MODULE_FILE
    try {
        $env:GDK_PIXBUF_MODULEDIR = $null
        $env:GDK_PIXBUF_MODULE_FILE = $null
        & (Join-Path $Prefix 'bin/gdk-pixbuf-query-loaders.exe') --update-cache
        if ($LASTEXITCODE) { throw 'Cannot initialize the GTK image loaders' }
    } finally {
        $env:GDK_PIXBUF_MODULEDIR = $moduleDir
        $env:GDK_PIXBUF_MODULE_FILE = $moduleFile
    }
    & (Join-Path $Prefix 'bin/glib-compile-schemas.exe') (Join-Path $Prefix 'share/glib-2.0/schemas')
    if ($LASTEXITCODE) { throw 'Cannot compile the GTK settings schemas' }
    & (Join-Path $Prefix 'bin/update-mime-database.exe') (Join-Path $Prefix 'share/mime')
    if ($LASTEXITCODE) { throw 'Cannot compile the GTK MIME database' }
}

function Install-ZSdk($Name) {
    $sdkLockPath = Join-Path $PSScriptRoot "../packaging/dependencies/windows-$Name.json"
    $sdkLock = Get-Content -Raw -LiteralPath $sdkLockPath | ConvertFrom-Json
    $sdkId = (Get-FileHash -Algorithm SHA256 -LiteralPath $sdkLockPath).Hash.Substring(0, 16)
    $sdk = Join-Path $installs "ucrt-$sdkId"
    $archives = @{}
    foreach ($package in $sdkLock.PSObject.Properties) {
        $archives[$package.Name] = Save-ZArchive $package.Name $package.Value
    }
    if (!(Test-Path -LiteralPath $sdk -PathType Container)) {
        $stage = Join-Path $installs ([Guid]::NewGuid().ToString('N'))
        try {
            [void] [IO.Directory]::CreateDirectory($stage)
            foreach ($package in $sdkLock.PSObject.Properties) {
                $paths = @('ucrt64')
                if ($package.Value.paths) { $paths = @($package.Value.paths) }
                Expand-ZArchive $archives[$package.Name] $stage (@('--strip-components', '1') + $paths)
            }
            if ($Name -eq 'foundation') {
                & (Join-Path $PSScriptRoot '../mingw/mingw_bfd_dll.ps1') -Prefix $stage
            } elseif ($Name -eq 'postgresql') {
                # This SDK ships the libpq import library. The upstream private
                # flags describe the static libpq library.
                $metadata = Join-Path $stage 'lib/pkgconfig/libpq.pc'
                $lines = Get-Content -LiteralPath $metadata |
                    Where-Object { $_ -notmatch '^(Requires|Libs)\.private:' }
                [IO.File]::WriteAllLines($metadata, [string[]] $lines)
            } elseif ($Name -eq 'gtk') {
                Initialize-ZGtkSdk $stage
            }
            try { [IO.Directory]::Move($stage, $sdk) }
            catch { if (!(Test-Path -LiteralPath $sdk -PathType Container)) { throw } }
        } finally {
            if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse }
        }
    }

    $sdkBin = Join-Path $sdk bin
    if (($env:PATH -split ';') -notcontains $sdkBin) { $env:PATH = "$env:PATH;$sdkBin" }
    $env:CMAKE_PREFIX_PATH = "$sdk;$env:CMAKE_PREFIX_PATH"
    $env:PKG_CONFIG_PATH = "$(Join-Path $sdk 'lib/pkgconfig');$env:PKG_CONFIG_PATH"
    if ($Name -eq 'foundation') {
        $env:PKG_CONFIG = '"' + (Join-Path $sdkBin 'pkgconf.exe') + '"'
    }
    Write-Output $sdk
}

$requirements = @()
if ($Components -or $TestModules -or $Selection) {
    $resolverArgs = @('-DCMAKE_SYSTEM_NAME=Windows', "-DZ_TEST_MODULES=$($TestModules -join ';')",
        "-DZ_TLS_BROTLI=$($Brotli.IsPresent)") + @($Selection)
    if ($Components) { $resolverArgs += "-DZ_COMPONENTS=$($Components -join ';')" }
    $requirements = & cmake @resolverArgs -P (Join-Path $PSScriptRoot '../cmake/ResolveBuild.cmake')
    if ($LASTEXITCODE -ne 0) { throw 'Cannot resolve the requested Z components' }
    $requirements = $requirements -split ';'
    if ($requirements -contains 'binutils') { $Foundation = $true }
    if ($requirements -contains 'openssl') { $TLS = $true }
    if ($requirements -contains 'zprove') {
        if ($Tools -notcontains 'node') {
            & $PSCommandPath -Cache $Cache -Tools @('node') -Offline:$Offline
        }
        $zproveArgs = @('--cache', (Join-Path $Cache 'zprove'))
        if ($Offline) { $zproveArgs += '--offline' }
        $env:ZPROVE_JS = & node (Join-Path $PSScriptRoot 'setup-zprove.mjs') @zproveArgs
        if ($LASTEXITCODE -ne 0) { throw 'Cannot provision zprove' }
    }
    if ($resolverArgs -contains '-DZ_TLS_BROTLI=ON') { $Brotli = $true }
}

if ($Foundation -or $TLS -or $Brotli) { Install-ZSdk foundation }
if ($TLS -or $Brotli) { Install-ZSdk tls }
if ($Brotli -or $requirements -contains 'gtk') { Install-ZSdk brotli }
if ($requirements -contains 'sqlite') { Install-ZSdk sqlite }
if ($requirements -contains 'libpq') { Install-ZSdk postgresql }
if ($requirements -contains 'gtk') { Install-ZSdk gtk }

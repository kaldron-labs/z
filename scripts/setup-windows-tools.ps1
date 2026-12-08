param(
    [Parameter(Mandatory = $true)]
    [string] $Cache,
    [string] $FixtureInstallRoot,
    [ValidateSet('git', 'cmake', 'ninja', 'gcc', 'clang', 'perl', 'node', 'python')]
    [string[]] $Tools = @('git', 'cmake', 'ninja', 'clang'),
    [string[]] $Components,
    [string[]] $TestModules,
    [string[]] $Selection,
    [switch] $Foundation,
    [switch] $TLS,
    [switch] $Brotli,
    [switch] $Offline,
    [switch] $PreferInstalled,
    [switch] $OfferPackageScopes,
    [ValidateSet('system', 'user', 'local')]
    [string] $Scope = 'local'
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$lockPath = Join-Path $PSScriptRoot '../packaging/dependencies/windows-tools.json'
$lock = Get-Content -Raw -LiteralPath $lockPath | ConvertFrom-Json
$Cache = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Cache)
$downloads = Join-Path $Cache downloads
$scopeRoots = @{
    user = Join-Path $env:LOCALAPPDATA 'Programs/Portable Tools'
    system = Join-Path $env:ProgramFiles 'Portable Tools'
}
$localRoot = Join-Path $PSScriptRoot '../deps'
$localRoot = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($localRoot)
$sdkRoot = if ($FixtureInstallRoot) { $FixtureInstallRoot } else { $localRoot }

$wingetIds = @{
    git = 'Git.Git'
    cmake = 'Kitware.CMake'
    ninja = 'Ninja-build.Ninja'
    gcc = 'BrechtSanders.WinLibs.POSIX.UCRT'
    clang = 'BrechtSanders.WinLibs.POSIX.UCRT.LLVM'
    perl = 'StrawberryPerl.StrawberryPerl'
    node = 'OpenJS.NodeJS.LTS'
    python = 'Python.Python.3.13'
}
$programRoots = @{
    user = Join-Path $env:LOCALAPPDATA Programs
    system = $env:ProgramFiles
}

function Install-ZWinGetTool([string] $Name, [string] $Scope) {
    if ($FixtureInstallRoot -or $Offline) { return $false }
    # Keep the WinLibs release aligned with the UCRT compiler validated by Z.
    $version = @()
    if ($Name -eq 'gcc') { $version = @('--version', '16.2.0-14.0.0-r3') }
    if ($Name -eq 'clang') { $version = @('--version', '16.2.0-23.1.3-14.0.0-r3') }
    $machineInstallerType = if ($Name -eq 'cmake') { 'wix' } else { '' }
    $selected = $null
    if ($OfferPackageScopes) {
        $menu = Join-Path $PSScriptRoot '../zinstall.ps1'
        $selected = & $menu --offer-package-scopes $Scope $wingetIds[$Name] $machineInstallerType @version
        if ($selected) { $Scope = $selected }
    }
    if ($Scope -eq 'local') { return $false }
    $appAlias = Join-Path $env:LOCALAPPDATA 'Microsoft/WindowsApps/winget.exe'
    $winget = Get-Command winget.exe, $appAlias -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if (!$winget) { throw "WinGet is required for $Scope scope. Install App Installer or select local scope." }
    $scopeValue = if ($Scope -eq 'system') { 'machine' } else { 'user' }
    $options = @('install', '--id', $wingetIds[$Name], '--exact', '--source', 'winget',
        '--scope', $scopeValue, '--architecture', 'x64', '--silent', '--disable-interactivity',
        '--accept-source-agreements', '--accept-package-agreements')
    $options += $version
    if ($scopeValue -eq 'machine' -and $machineInstallerType) {
        $options += @('--installer-type', $machineInstallerType)
    }
    & $winget.Source @options | Out-Host
    # A missing package or release can use its upstream archive. An installer
    # that cannot run at the requested scope is an installation failure.
    if (!$selected -and $LASTEXITCODE -in 0x8A150014, 0x8A150017) {
        Write-Host "No matching WinGet installer for $($wingetIds[$Name]); using its upstream archive"
        return $false
    }
    if ($LASTEXITCODE) { throw "WinGet could not install $($wingetIds[$Name]) for scope $scopeValue ($LASTEXITCODE)" }
    return $true
}

function Add-ZDependencyBins([string[]] $Bins) {
    $env:Z_DEPENDENCY_PATH = ((@($env:Z_DEPENDENCY_PATH -split ';') + $Bins) |
        Where-Object { $_ } | Select-Object -Unique) -join ';'
}

function Add-ZSdkPrefix([string] $Sdk) {
    $bin = Join-Path $Sdk bin
    Add-ZDependencyBins @($bin)
    if (($env:PATH -split ';') -notcontains $bin) { $env:PATH = "$env:PATH;$bin" }
    $env:CMAKE_PREFIX_PATH = ((@($env:CMAKE_PREFIX_PATH -split ';') + $Sdk) |
        Where-Object { $_ } | Select-Object -Unique) -join ';'
    $env:PKG_CONFIG_PATH = ((@($env:PKG_CONFIG_PATH -split ';') + (Join-Path $Sdk 'lib/pkgconfig')) |
        Where-Object { $_ } | Select-Object -Unique) -join ';'
}

function Add-ZNodePackageBins {
    $pnpmHome = if ($env:PNPM_HOME) { $env:PNPM_HOME } else { Join-Path $env:LOCALAPPDATA pnpm }
    $nodeBins = @($pnpmHome, (Join-Path $pnpmHome bin),
        (Join-Path $localRoot 'pnpm/node_modules/.bin'), (Join-Path $localRoot 'npm/node_modules/.bin'))
    if ($env:APPDATA) { $nodeBins += Join-Path $env:APPDATA npm }
    $nodeBins = @($nodeBins | Where-Object { Test-Path -LiteralPath $_ -PathType Container })
    Add-ZDependencyBins $nodeBins
    $env:PATH = ((@($env:PATH -split ';') + $nodeBins) | Select-Object -Unique) -join ';'
}

if (!$FixtureInstallRoot) {
    Add-ZNodePackageBins
    if (Test-Path -LiteralPath (Join-Path $localRoot bin) -PathType Container) {
        Add-ZSdkPrefix $localRoot
    }
    foreach ($root in $localRoot, $scopeRoots.user, $scopeRoots.system) {
        foreach ($sdk in @(Get-ChildItem -LiteralPath $root -Directory -Filter 'ucrt-*' -ErrorAction SilentlyContinue)) {
            Add-ZSdkPrefix $sdk.FullName
        }
    }
}

function Save-ZArchive($Name, $Pin) {
    $extension = [IO.Path]::GetExtension(([Uri] $Pin.url).AbsolutePath)
    $archive = Join-Path $downloads "$Name-$($Pin.sha256)$extension"
    if (Test-Path -LiteralPath $archive -PathType Leaf) {
        if ((Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash -ne $Pin.sha256) {
            throw "Checksum mismatch for $archive"
        }
    } else {
        if ($Offline) { throw "Missing cached archive for $Name at $archive" }
        [void] [IO.Directory]::CreateDirectory($downloads)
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
    if (Test-Path -LiteralPath $specs) { return }
    $resolved = $endfile.Replace($optional, '%{!shared:default-manifest.o%s}')
    [IO.File]::WriteAllText($specs, "*endfile:`n$resolved`n")
}

function Find-ZInstalledTool([string] $Name) {
    $candidates = @((Get-Command "$Name.exe" -CommandType Application -All -ErrorAction SilentlyContinue).Source)
    foreach ($directory in $programRoots.user, $programRoots.system) {
        foreach ($relative in "CMake/bin/$Name.exe", "Ninja/$Name.exe", "nodejs/$Name.exe",
            "LLVM/bin/$Name.exe", "Git/cmd/$Name.exe") {
            $candidates += Join-Path $directory $relative
        }
        if ($Name -eq 'cmake') {
            $cmakeRoots = (Join-Path $directory CMake), (Join-Path $directory 'CMake/Portable')
            foreach ($distribution in @(Get-ChildItem -LiteralPath $cmakeRoots -Directory -Filter 'cmake-*-windows-x86_64' -ErrorAction SilentlyContinue)) {
                $candidates += Join-Path $distribution.FullName 'bin/cmake.exe'
            }
        }
    }
    $systemRoot = Split-Path -Qualifier $env:SystemRoot
    if ($systemRoot -and $Name -in 'gcc', 'clang') {
        $candidates += "$systemRoot/mingw64/bin/$Name.exe"
        $candidates += "$systemRoot/msys64/ucrt64/bin/$Name.exe"
        $candidates += "$systemRoot/msys64/clang64/bin/$Name.exe"
    }
    foreach ($root in (Join-Path $env:LOCALAPPDATA 'Microsoft/WinGet'), (Join-Path $env:ProgramFiles WinGet)) {
        $packages = Join-Path $root Packages
        $prefixes = @($wingetIds[$Name])
        if ($Name -eq 'gcc') { $prefixes += $wingetIds.clang }
        foreach ($id in $prefixes) {
            foreach ($package in @(Get-ChildItem -LiteralPath $packages -Directory -Filter "${id}_*" -ErrorAction SilentlyContinue)) {
                if ($Name -eq 'cmake') {
                    foreach ($distribution in @(Get-ChildItem -LiteralPath $package.FullName -Directory -Filter 'cmake-*-windows-x86_64')) {
                        $candidates += Join-Path $distribution.FullName 'bin/cmake.exe'
                    }
                } else {
                    $candidates += Join-Path $package.FullName $lock.$Name.executable
                }
            }
        }
        $candidates += Join-Path $root "Links/$Name.exe"
    }
    if ($Name -eq 'perl') { $candidates += "$systemRoot/Strawberry/perl/bin/perl.exe" }
    if ($Name -eq 'python') {
        foreach ($root in (Join-Path $programRoots.user Python), $programRoots.system) {
            foreach ($distribution in @(Get-ChildItem -LiteralPath $root -Directory -Filter 'Python3*' -ErrorAction SilentlyContinue)) {
                $candidates += Join-Path $distribution.FullName 'python.exe'
            }
        }
    }
    if ($Name -eq 'git') {
        foreach ($hive in 'HKCU:', 'HKLM:') {
            $installPath = Get-ItemPropertyValue -LiteralPath "$hive\Software\GitForWindows" -Name InstallPath -ErrorAction SilentlyContinue
            if ($installPath) { $candidates += Join-Path $installPath 'cmd/git.exe' }
        }
    }
    foreach ($root in $localRoot, $scopeRoots.user, $scopeRoots.system) {
        foreach ($toolDirectory in @(Get-ChildItem -LiteralPath $root -Directory -Filter "$Name-*" -ErrorAction SilentlyContinue)) {
            $candidates += Join-Path $toolDirectory.FullName $lock.$Name.executable
        }
    }
    foreach ($directory in $programRoots.user, $programRoots.system) {
        foreach ($relative in "WinLibs/mingw64/bin/$Name.exe", "WinLibs/GCC/mingw64/bin/$Name.exe",
            "WinLibs/Clang/mingw64/bin/$Name.exe") {
            $candidates += Join-Path $directory $relative
        }
    }
    :candidates foreach ($program in ($candidates | Where-Object { $_ } | Select-Object -Unique)) {
        if (!(Test-Path -LiteralPath $program -PathType Leaf)) { continue }
        if ($Name -eq 'python' -and $program -like '*\Microsoft\WindowsApps\python.exe') { continue }
        $versionOutput = & $program --version 2>$null
        if ($LASTEXITCODE -ne 0) { continue }
        $version = $versionOutput | Where-Object { $_ } | Select-Object -First 1
        if (!$version) { continue }
        switch ($Name) {
            'cmake' {
                if ($version -notmatch '^cmake version (\d+\.\d+)' -or [Version] $Matches[1] -lt [Version] '3.25') {
                    continue candidates
                }
                $cmakeVersion = $Matches[1]
                $target = (Get-Item -LiteralPath $program).Target | Select-Object -First 1
                if ($target -and ![IO.Path]::IsPathRooted($target)) {
                    $target = Join-Path (Split-Path -Parent $program) $target
                }
                $location = if ($target) { $target } else { $program }
                $prefix = Split-Path -Parent (Split-Path -Parent $location)
                # A WinLibs patch replaces pkgconf's backslash escapes before CMake parses the flags.
                if ($prefix) {
                    $module = Join-Path $prefix "share/cmake-$cmakeVersion/Modules/FindPkgConfig.cmake"
                    if ((Test-Path -LiteralPath $module -PathType Leaf) -and
                        (Select-String -LiteralPath $module -Pattern 'string\(REGEX REPLACE ".+" "/" _pkgconfig_invoke_result')) {
                        continue candidates
                    }
                }
            }
            'python' { if ($version -notmatch '^Python 3\.') { continue candidates } }
            'node' { if ($version -notmatch '^v(\d+\.\d+)' -or [Version] $Matches[1] -lt [Version] '22.12') { continue candidates } }
            { $_ -in 'gcc', 'clang' } {
                $directory = Split-Path -Parent $program
                $cxx = if ($Name -eq 'gcc') { Join-Path $directory 'g++.exe' } else { Join-Path $directory 'clang++.exe' }
                if (!(Test-Path -LiteralPath $cxx -PathType Leaf)) { continue candidates }
                $target = (& $program -dumpmachine 2>$null | Out-String).Trim()
                if ($LASTEXITCODE -ne 0 -or $target -notmatch '^x86_64-.*(mingw32|windows-gnu)$') { continue candidates }
                $macros = & $cxx -std=gnu++23 -dM -E -include _mingw.h -x c++ NUL 2>$null
                if ($LASTEXITCODE -ne 0 -or !($macros -match '^#define _UCRT\b') -or
                    !($macros -match '^#define __cpp_explicit_this_parameter\b')) { continue candidates }
            }
        }
        return $program
    }
}

if ($TestModules -and $Tools -notcontains 'node') { $Tools += 'node' }
# Compiler bundles can also contain CMake and Ninja. Prefer the separately
# pinned build tools whenever the selection requests them.
$toolBins = foreach ($name in @('cmake', 'ninja', 'git', 'node', 'python', 'perl', 'gcc', 'clang')) {
    if ($name -notin $Tools) { continue }
    if ($PreferInstalled) {
        $installed = Find-ZInstalledTool $name
        if ($installed) {
            Write-Host "Using installed $name at $installed"
            Split-Path -Parent $installed
            continue
        }
    }
    $tool = $lock.$name
    if (Install-ZWinGetTool $name $Scope) {
        $installed = Find-ZInstalledTool $name
        if (!$installed) { throw "WinGet installed $($wingetIds[$name]), but its supported executable was not found" }
        if ($name -in 'gcc', 'clang') {
            $gcc = Join-Path (Split-Path -Parent $installed) 'gcc.exe'
            if (Test-Path -LiteralPath $gcc -PathType Leaf) { Set-ZGccManifestSpec $gcc }
        }
        Write-Host "Using installed $name at $installed"
        Split-Path -Parent $installed
        continue
    }
    $toolRoot = $sdkRoot
    $revision = if ($name -eq 'gcc') { '-2' } else { '' }
    $install = Join-Path $toolRoot "$name-$($tool.sha256.Substring(0, 16))$revision"
    $executable = Join-Path $install $tool.executable
    if (!(Test-Path -LiteralPath $executable -PathType Leaf)) {
        $stage = Join-Path $toolRoot ([Guid]::NewGuid().ToString('N'))
        try {
            [void] [IO.Directory]::CreateDirectory($stage)
            $archive = Save-ZArchive $name $tool
            Expand-ZArchive $archive $stage $tool.paths
            if (!(Test-Path -LiteralPath (Join-Path $stage $tool.executable) -PathType Leaf)) {
                throw "Archive for $name is missing $($tool.executable)"
            }
            if ($name -in 'gcc', 'clang') {
                $gcc = Join-Path $stage $lock.gcc.executable
                if (Test-Path -LiteralPath $gcc -PathType Leaf) { Set-ZGccManifestSpec $gcc }
            }
            try { [IO.Directory]::Move($stage, $install) }
            catch { if (!(Test-Path -LiteralPath $executable -PathType Leaf)) { throw } }
        } finally {
            if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse }
        }
    }

    Write-Host $executable
    Split-Path -Parent $executable
}
Add-ZDependencyBins @($toolBins)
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

function Find-ZPkgConfig {
    $names = @('pkgconf.exe', 'pkg-config.exe')
    if ($env:PKG_CONFIG) { $names = @($env:PKG_CONFIG.Trim('"')) + $names }
    (Get-Command $names -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1).Source
}

function Use-ZInstalledSdk([string] $Name, [string[]] $Requirements) {
    $pkgConfig = Find-ZPkgConfig
    if (!$pkgConfig) { return $false }
    $prefixes = @($env:CMAKE_PREFIX_PATH -split ';' | Where-Object { $_ })
    $compiler = Get-Command gcc.exe, clang.exe -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($compiler) { $prefixes += Split-Path -Parent (Split-Path -Parent $compiler.Source) }
    $previousPkgPath = $env:PKG_CONFIG_PATH
    $pkgDirectories = foreach ($prefix in $prefixes) {
        foreach ($directory in 'lib/pkgconfig', 'share/pkgconfig') {
            $candidate = Join-Path $prefix $directory
            if (Test-Path -LiteralPath $candidate -PathType Container) { $candidate }
        }
    }
    $env:PKG_CONFIG_PATH = ((@($previousPkgPath -split ';') + @($pkgDirectories)) |
        Where-Object { $_ } | Select-Object -Unique) -join ';'
    $found = $false
    try {
        $modules = @(switch ($Name) {
            'foundation' {
                if (!$Requirements -or $Requirements -contains 'hwloc') { 'hwloc >= 2' }
                if (!$Requirements -or $Requirements -contains 'pcre') { 'libpcre' }
                if (!$Requirements -or $Requirements -contains 'c-ares') { 'libcares' }
            }
            'tls' { 'libcrypto >= 3.5' }
            'brotli' { 'libbrotlienc'; 'libbrotlidec' }
            'sqlite' { 'sqlite3 >= 3.37.0' }
            'postgresql' { 'libpq >= 16' }
            'gtk' { 'gtk+-3.0 >= 3.24.0' }
        })
        foreach ($module in $modules) {
            & $pkgConfig --exists $module 2>$null
            if ($LASTEXITCODE -ne 0) { return $false }
            $prefix = (& $pkgConfig --variable=prefix ($module -split ' ')[0] 2>$null | Select-Object -First 1)
            # pkgconf escapes spaces in its output. Environment paths need the literal spelling.
            if ($prefix) { $prefixes += $prefix.Trim('"').Replace('\ ', ' ') }
        }
        if ($Name -eq 'foundation') {
            if (!$Requirements -or $Requirements -contains 'binutils') {
                $bfd = $prefixes | Where-Object {
                    (Test-Path -LiteralPath (Join-Path $_ 'include/bfd.h') -PathType Leaf) -and
                    (Test-Path -LiteralPath (Join-Path $_ 'lib/libbfd.dll.a') -PathType Leaf) -and
                    (Test-Path -LiteralPath (Join-Path $_ 'lib/libiberty.a') -PathType Leaf)
                }
                if (!$bfd) { return $false }
            }
            if (!$Requirements -or $Requirements -contains 'iconv') {
                $iconv = $prefixes | Where-Object {
                    (Test-Path -LiteralPath (Join-Path $_ 'include/iconv.h') -PathType Leaf) -and
                    (Test-Path -LiteralPath (Join-Path $_ 'lib/libiconv.dll.a') -PathType Leaf)
                }
                if (!$iconv) { return $false }
            }
        }
        $env:PKG_CONFIG = '"' + $pkgConfig + '"'
        $env:CMAKE_PREFIX_PATH = ($prefixes | Select-Object -Unique) -join ';'
        foreach ($prefix in $prefixes) {
            $bin = Join-Path $prefix bin
            if ((Test-Path -LiteralPath $bin -PathType Container) -and ($env:PATH -split ';') -notcontains $bin) {
                $env:PATH = "$env:PATH;$bin"
            }
            if (Test-Path -LiteralPath $bin -PathType Container) { Add-ZDependencyBins @($bin) }
        }
        Write-Host "Using the installed $Name SDK"
        $found = $true
        return $true
    } finally {
        if (!$found) { $env:PKG_CONFIG_PATH = $previousPkgPath }
    }
}

function Test-ZInstalledRuntime([string[]] $Paths) {
    $files = @($Paths | Where-Object { $_ -match '/bin/[^/]+\.dll$' })
    if (!$files) { return $false }
    $directories = @($env:PATH -split ';' | ForEach-Object { $_.Trim('"') } |
        Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Container -ErrorAction SilentlyContinue) })
    foreach ($file in $files) {
        $dll = Split-Path -Leaf $file
        if (!($directories | Where-Object {
            Test-Path -LiteralPath (Join-Path $_ $dll) -PathType Leaf -ErrorAction SilentlyContinue
        })) {
            return $false
        }
    }
    return $true
}

function Find-ZInstalledGtkPackage([string] $Archive, [string[]] $Prefixes) {
    # The verified archive's manifest identifies the exact UCRT build, including
    # its headers and import libraries. GTK's own schemas, loaders and data
    # packages stay together in the prefix initialized below.
    $temporary = Join-Path ([IO.Path]::GetTempPath()) ([Guid]::NewGuid().ToString('N'))
    [void] [IO.Directory]::CreateDirectory($temporary)
    try {
        Expand-ZArchive $Archive $temporary @('.MTREE')
        $stream = [IO.File]::OpenRead((Join-Path $temporary '.MTREE'))
        try {
            $gzip = [IO.Compression.GZipStream]::new($stream, [IO.Compression.CompressionMode]::Decompress)
            $reader = [IO.StreamReader]::new($gzip)
            try {
                $files = @(foreach ($line in ($reader.ReadToEnd() -split "\n")) {
                    if ($line -match '^\./ucrt64/(bin/[^ /]+\.dll|include/[^ ]+|lib/[^ ]+) .*\bsha256digest=([a-f0-9]{64})\b') {
                        @{ Path = $Matches[1]; Hash = $Matches[2] }
                    }
                })
            } finally { $reader.Dispose() }
        } finally { $stream.Dispose() }
    } finally { Remove-Item -LiteralPath $temporary -Recurse }

    $dlls = @($files | Where-Object { $_.Path -like 'bin/*' })
    if (!$dlls -or !($files | Where-Object { $_.Path -like 'lib/*.dll.a' })) { return }
    $pathBins = @($env:PATH -split ';' | ForEach-Object { $_.Trim('"') } |
        Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Container -ErrorAction SilentlyContinue) })
    :prefixes foreach ($prefix in $Prefixes) {
        foreach ($dll in $dlls) {
            $runtime = foreach ($bin in $pathBins) {
                $candidate = Join-Path $bin (Split-Path -Leaf $dll.Path)
                if (Test-Path -LiteralPath $candidate -PathType Leaf) { $candidate; break }
            }
            if ($runtime -and (Get-FileHash -Algorithm SHA256 -LiteralPath $runtime).Hash -ne $dll.Hash) { continue prefixes }
        }
        foreach ($file in $files) {
            $candidate = Join-Path $prefix $file.Path
            if (!(Test-Path -LiteralPath $candidate -PathType Leaf) -or
                (Get-FileHash -Algorithm SHA256 -LiteralPath $candidate).Hash -ne $file.Hash) { continue prefixes }
        }
        return $prefix
    }
}

function Install-ZSdk($Name) {
    if ($Name -ne 'zverify' -and $PreferInstalled -and (Use-ZInstalledSdk $Name $requirements)) { return }
    $sdkLockPath = Join-Path $PSScriptRoot "../packaging/dependencies/windows-$Name.json"
    $sdkLock = Get-Content -Raw -LiteralPath $sdkLockPath | ConvertFrom-Json
    $sdkId = (Get-FileHash -Algorithm SHA256 -LiteralPath $sdkLockPath).Hash.Substring(0, 16)
    $packages = @($sdkLock.PSObject.Properties)
    if ($PreferInstalled -and $Name -eq 'foundation') {
        $capabilities = @{ hwloc = 'hwloc'; pcre = 'pcre'; 'c-ares' = 'c-ares'; libiconv = 'iconv'; binutils = 'binutils' }
        $packages = @(foreach ($package in $packages) {
            $installed = $false
            if ($package.Name -eq 'pkgconf') {
                $program = Find-ZPkgConfig
                if ($program) {
                    & $program --version 2>$null | Out-Null
                    $installed = $LASTEXITCODE -eq 0
                    if ($installed) { $env:PKG_CONFIG = '"' + $program + '"' }
                }
            } elseif ($capabilities.ContainsKey($package.Name)) {
                $installed = Use-ZInstalledSdk foundation @($capabilities[$package.Name])
            }
            if ($installed) { Write-Host "Reusing installed $($package.Name)" } else { $package }
        })
    }
    if ($PreferInstalled -and $Name -eq 'postgresql' -and (Test-ZInstalledRuntime $sdkLock.'openssl-runtime'.paths)) {
        Write-Host 'Reusing the installed OpenSSL runtime for PostgreSQL'
        $packages = @($packages | Where-Object Name -ne 'openssl-runtime')
    }
    if (!$packages.Count) { return }
    $archives = @{}
    if ($PreferInstalled -and $Name -eq 'gtk') {
        $prefixes = @($env:CMAKE_PREFIX_PATH -split ';')
        foreach ($bin in ($env:PATH -split ';' | ForEach-Object { $_.Trim('"') })) {
            if ($bin -and (Split-Path -Leaf $bin) -eq 'bin') { $prefixes += Split-Path -Parent $bin }
        }
        foreach ($directory in ($env:PKG_CONFIG_PATH -split ';')) {
            if ($directory -and (Split-Path -Leaf $directory) -eq 'pkgconfig') {
                $prefixes += Split-Path -Parent (Split-Path -Parent $directory)
            }
        }
        $prefixes = @($prefixes | Where-Object {
            $_ -and (Test-Path -LiteralPath (Join-Path $_ 'include') -PathType Container) -and
            (Test-Path -LiteralPath (Join-Path $_ 'lib') -PathType Container)
        } | Select-Object -Unique)
        $packages = @(foreach ($package in $packages) {
            if ($prefixes -and $package.Name -in 'expat', 'freetype', 'fribidi', 'libdeflate',
                    'libjpeg-turbo', 'libpng', 'libxml2', 'pcre2', 'pixman') {
                $archives[$package.Name] = Save-ZArchive $package.Name $package.Value
                $prefix = Find-ZInstalledGtkPackage $archives[$package.Name] $prefixes
                if ($prefix) {
                    Write-Host "Reusing installed $($package.Name) from $prefix"
                    Add-ZDependencyBins @((Join-Path $prefix bin))
                    $env:PATH = ((@($env:PATH -split ';') + (Join-Path $prefix bin)) | Select-Object -Unique) -join ';'
                    $env:CMAKE_PREFIX_PATH = ((@($env:CMAKE_PREFIX_PATH -split ';') + $prefix) | Select-Object -Unique) -join ';'
                    $env:PKG_CONFIG_PATH = ((@($env:PKG_CONFIG_PATH -split ';') + (Join-Path $prefix 'lib/pkgconfig')) |
                        Select-Object -Unique) -join ';'
                    continue
                }
            }
            $package
        })
    }
    if ($packages.Count -lt @($sdkLock.PSObject.Properties).Count) {
        $hash = [Security.Cryptography.SHA256]::Create()
        try {
            $contents = [Text.Encoding]::UTF8.GetBytes("$sdkId $($packages.Name -join ';')")
            $sdkId = [BitConverter]::ToString($hash.ComputeHash($contents)).Replace('-', '').Substring(0, 16)
        } finally {
            $hash.Dispose()
        }
    }
    $bundleRoot = $sdkRoot
    $bundleName = "ucrt-$sdkId"
    if ($Name -eq 'zverify') {
        if (!$FixtureInstallRoot -and $Scope -ne 'local') { $bundleRoot = $scopeRoots[$Scope] }
        $bundleName = "zverify-$sdkId"
    }
    $sdk = Join-Path $bundleRoot $bundleName
    if (!(Test-Path -LiteralPath $sdk -PathType Container)) {
        $stage = Join-Path $bundleRoot ([Guid]::NewGuid().ToString('N'))
        try {
            [void] [IO.Directory]::CreateDirectory($stage)
            foreach ($package in $packages) {
                if (!$archives.ContainsKey($package.Name)) {
                    $archives[$package.Name] = Save-ZArchive $package.Name $package.Value
                }
                $paths = @('ucrt64')
                if ($package.Value.paths) { $paths = @($package.Value.paths) }
                Expand-ZArchive $archives[$package.Name] $stage (@('--strip-components', '1') + $paths)
            }
            if ($Name -eq 'foundation' -and $packages.Name -contains 'binutils') {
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
    if ($Name -eq 'zverify') {
        $env:PATH = "$sdkBin;$env:PATH"
    } else {
        Add-ZSdkPrefix $sdk
    }
    $pkgConfig = Join-Path $sdkBin 'pkgconf.exe'
    if ($Name -eq 'foundation' -and (Test-Path -LiteralPath $pkgConfig -PathType Leaf)) {
        $env:PKG_CONFIG = '"' + $pkgConfig + '"'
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
    if ($requirements -contains 'analysis-clang') {
        $analysisOptions = @{
            Cache = $Cache; FixtureInstallRoot = $FixtureInstallRoot; Offline = $Offline
            PreferInstalled = $true; OfferPackageScopes = $OfferPackageScopes; Scope = $Scope
        }
        if (!(Get-Command git.exe -CommandType Application -ErrorAction SilentlyContinue)) {
            & $PSCommandPath @analysisOptions -Tools @('git')
        }
        if (!(Find-ZInstalledTool node)) {
            & $PSCommandPath @analysisOptions -Tools @('node')
        } else {
            $nodeBin = Split-Path -Parent (Find-ZInstalledTool node)
            $env:PATH = "$nodeBin;$env:PATH"
        }
        $analysisClang = Get-Command clang++.exe -CommandType Application -ErrorAction SilentlyContinue
        if ($analysisClang) {
            'struct Probe { void f(this Probe &) {} };' | & $analysisClang.Source -std=gnu++23 -fsyntax-only -x c++ - 2>$null
            if ($LASTEXITCODE) { $analysisClang = $null }
        }
        $buildPath = $env:PATH
        $buildDependencies = $env:Z_DEPENDENCY_PATH
        if (!$analysisClang) {
            & $PSCommandPath @analysisOptions -Tools @('clang')
            $analysisClang = Get-Command clang++.exe -CommandType Application -ErrorAction Stop
            $env:PATH = $buildPath
            $env:Z_DEPENDENCY_PATH = $buildDependencies
        }
        $tagBins = @()
        foreach ($name in 'global', 'gtags', 'ctags') {
            $tag = Get-Command "$name.exe" -CommandType Application -ErrorAction SilentlyContinue
            if (!$tag) { break }
            $version = & $tag.Source --version 2>$null
            if ($LASTEXITCODE -or ($name -eq 'ctags' -and !($version -match '^Universal Ctags '))) { break }
            $tagBins += Split-Path -Parent $tag.Source
        }
        if ($tagBins.Count -ne 3) {
            $tagSdk = Install-ZSdk zverify
            $tagBins = @(Join-Path $tagSdk bin)
        }
        $verifyArgs = @('--scope', $Scope, '--tool-path', (Split-Path -Parent $analysisClang.Source))
        foreach ($bin in ($tagBins | Select-Object -Unique)) { $verifyArgs += @('--tool-path', $bin) }
        if ($Offline) { $verifyArgs += '--offline' }
        & (Join-Path $PSScriptRoot '../tools/zverify/setup.ps1') @verifyArgs | Out-Host
        if ($LASTEXITCODE) { throw 'Cannot provision zverify' }
        $env:PATH = $buildPath
    }
    if ($requirements -contains 'zprove') {
        if ($Tools -notcontains 'node') {
            & $PSCommandPath -Cache $Cache -FixtureInstallRoot $FixtureInstallRoot -Tools @('node') `
                -Offline:$Offline -PreferInstalled:$PreferInstalled -OfferPackageScopes:$OfferPackageScopes -Scope $Scope
        }
        $zproveInstaller = Join-Path $PSScriptRoot 'install-zprove.ps1'
        if (!$FixtureInstallRoot) {
            $program = & $zproveInstaller --scope $Scope
        } else {
            $zproveArgs = @('--cache', (Join-Path $Cache 'zprove'))
            if ($Offline) { $zproveArgs += '--offline' }
            if ($PreferInstalled) { $program = & $zproveInstaller --find 2>$null }
            if (!$PreferInstalled -or $LASTEXITCODE) { $program = & $zproveInstaller @zproveArgs }
        }
        if ($LASTEXITCODE) { throw 'Cannot provision zprove' }
        $env:ZPROVE_JS = $program
        if (!$FixtureInstallRoot) { Add-ZNodePackageBins }
    }
    $nodeTools = @{
        'node-toml' = @{ Directory = 'toml'; Probe = 'parse' }
        'node-residue' = @{ Directory = '../zi/itest/residue'; Probe = 'node-residue' }
    }
    foreach ($tool in $nodeTools.Keys) {
        if ($requirements -notcontains $tool) { continue }
        $directory = Join-Path $PSScriptRoot $nodeTools[$tool].Directory
        & node (Join-Path $directory $nodeTools[$tool].Probe) 2>$null
        if ($LASTEXITCODE) {
            $packageManager = Get-Command pnpm.cmd -ErrorAction SilentlyContinue
            if ($packageManager) {
                $packageArgs = @('--dir', $directory, 'install', '--frozen-lockfile', '--ignore-scripts')
            } else {
                $packageManager = Get-Command npm.cmd -ErrorAction Stop
                $packageArgs = @('--prefix', $directory, 'ci', '--ignore-scripts')
            }
            if ($Offline) { $packageArgs += '--offline' }
            & $packageManager.Source @packageArgs
            if ($LASTEXITCODE) { throw "Cannot provision $tool" }
        }
    }
    $pythonPackages = @($requirements | Where-Object { $_ -eq 'python-cryptography' } |
        ForEach-Object { $_.Substring(7) })
    if ($requirements -contains 'python3' -or $pythonPackages) {
        if ($Tools -notcontains 'python') {
            & $PSCommandPath -Cache $Cache -FixtureInstallRoot $FixtureInstallRoot -Tools @('python') `
                -Offline:$Offline -PreferInstalled:$PreferInstalled -OfferPackageScopes:$OfferPackageScopes -Scope $Scope
        }
        if ($pythonPackages) {
            $helper = Join-Path $PSScriptRoot 'setup-python-packages.py'
            $python = & python -I $helper --scope $Scope --select
            if ($LASTEXITCODE) { throw 'Cannot select a Python virtual environment' }
            if ($python) { $probe = $python } else { $probe = (Get-Command python.exe).Source }
            $imports = 'import ' + ($pythonPackages -join ', ')
            & $probe -I -c $imports 2>$null
            if ($LASTEXITCODE) {
                $python = & python -I $helper --scope $Scope @pythonPackages
                if ($LASTEXITCODE) { throw 'Cannot provision Python packages' }
            }
            if ($python) {
                $env:Z_DEPENDENCY_PYTHON = $python
                $bin = Split-Path -Parent $python
                Add-ZDependencyBins @($bin)
                $env:PATH = "$bin;$env:PATH"
            }
        }
    }
    if ($resolverArgs -contains '-DZ_TLS_BROTLI=ON') { $Brotli = $true }
}

if ($Foundation -or $TLS -or $Brotli) { Install-ZSdk foundation }
if ($TLS -or $Brotli) { Install-ZSdk tls }
if ($Brotli -or $requirements -contains 'gtk') { Install-ZSdk brotli }
if ($requirements -contains 'sqlite') { Install-ZSdk sqlite }
if ($requirements -contains 'libpq') { Install-ZSdk postgresql }
if ($requirements -contains 'gtk') { Install-ZSdk gtk }

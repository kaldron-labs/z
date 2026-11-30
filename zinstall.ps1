$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

function Show-ZInstallUsage {
    @'
Usage: zinstall [OPTIONS] [DIRECTORY [DEPTH]]
Clone Z into a new directory and configure it.
  --directory DIRECTORY  Checkout directory (default: ./z)
  --depth DEPTH           Clone depth (default: 1)
  --non-interactive      Disable prompts and use provisioned tools
  -h, --help              Show this help
'@
}

function Find-ZGit {
    $candidates = @((Get-Command git.exe -CommandType Application -All -ErrorAction SilentlyContinue).Source)
    foreach ($scope in 'HKCU:', 'HKLM:') {
        $install = Get-ItemPropertyValue -LiteralPath "$scope\Software\GitForWindows" -Name InstallPath -ErrorAction SilentlyContinue
        if ($install) { $candidates += Join-Path $install 'cmd/git.exe' }
    }
    foreach ($git in ($candidates | Select-Object -Unique)) {
        if (!$git -or !(Test-Path -LiteralPath $git -PathType Leaf)) { continue }
        $version = & $git --version 2>$null
        if (!$LASTEXITCODE -and $version -match '^git version ') { return $git }
    }
}

function Install-ZGit($Offline) {
    $url = 'https://github.com/git-for-windows/git/releases/download/v2.56.1.windows.1/MinGit-2.56.1-64-bit.zip'
    $sha256 = '4a92850b6e917da4fd010669b614b55dccf5b0ec333a534cc4be4700dfefdafd'
    $cache = $env:Z_DEPENDENCY_CACHE
    if (!$cache) { $cache = Join-Path $env:LOCALAPPDATA 'Z/dependencies' }
    $downloads = Join-Path $cache downloads
    $tools = Join-Path $cache tools
    $archive = Join-Path $downloads "git-$sha256.zip"
    $stage = Join-Path $tools ([Guid]::NewGuid().ToString('N'))
    $install = Join-Path $tools "git-$($sha256.Substring(0, 16))"
    $git = Join-Path $install 'cmd/git.exe'

    if (!(Test-Path -LiteralPath $archive -PathType Leaf)) {
        if ($Offline) { throw "Git is required. Install Git or provision $archive and rerun zinstall.ps1." }
        [void] [IO.Directory]::CreateDirectory($downloads)
        $pending = Join-Path $downloads ([Guid]::NewGuid().ToString('N'))
        try {
            [Net.ServicePointManager]::SecurityProtocol =
                [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
            Write-Host 'Downloading Git'
            Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $pending
            if ((Get-FileHash -Algorithm SHA256 -LiteralPath $pending).Hash -ne $sha256) {
                throw 'Git archive checksum mismatch'
            }
            try { [IO.File]::Move($pending, $archive) }
            catch {
                if (!(Test-Path -LiteralPath $archive -PathType Leaf)) { throw }
            }
        } finally {
            if (Test-Path -LiteralPath $pending) { Remove-Item -LiteralPath $pending }
        }
    }
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash -ne $sha256) {
        throw "Git archive checksum mismatch for $archive"
    }
    if (!(Test-Path -LiteralPath $git -PathType Leaf)) {
        try {
            [void] [IO.Directory]::CreateDirectory($stage)
            & "$env:SystemRoot/System32/tar.exe" -xf $archive -C $stage
            if ($LASTEXITCODE -or !(Test-Path -LiteralPath (Join-Path $stage 'cmd/git.exe'))) {
                throw 'Cannot extract the portable Git archive'
            }
            try { [IO.Directory]::Move($stage, $install) }
            catch {
                if (!(Test-Path -LiteralPath $git -PathType Leaf)) { throw }
            }
        } finally {
            if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse }
        }
    }
    return $git
}

$destination = './z'
$depth = '1'
$position = 0
$unattended = $false
$parseOptions = $true
try {
    for ($i = 0; $i -lt $args.Count; ++$i) {
        $arg = [string] $args[$i]
        if ($parseOptions) {
            if ($arg -ceq '--' ) { $parseOptions = $false; continue }
            if ($arg -cin @('-h', '--help')) { Show-ZInstallUsage; exit 0 }
            if ($arg -ceq '--non-interactive') { $unattended = $true; continue }
            if ($arg -cin @('--directory', '--depth')) {
                if ($i + 1 -ge $args.Count -or !$args[$i + 1] -or $args[$i + 1] -like '--*') {
                    throw "$arg requires a value"
                }
                $arg = "$arg=$($args[++$i])"
            }
            if ($arg.StartsWith('--directory=', [StringComparison]::Ordinal)) {
                $destination = $arg.Substring(12)
                continue
            }
            if ($arg.StartsWith('--depth=', [StringComparison]::Ordinal)) {
                $depth = $arg.Substring(8)
                continue
            }
            if ($arg -like '--*') { throw "unknown option: $arg" }
        }
        switch ($position++) {
            0 { $destination = $arg }
            1 { $depth = $arg }
            default { throw 'too many arguments' }
        }
    }
    if (!$destination) { throw 'destination cannot be empty' }
    if ($depth -cnotmatch '\A[0-9]*[1-9][0-9]*\z') { throw 'depth must be a positive integer' }
} catch {
    Show-ZInstallUsage | ForEach-Object { [Console]::Error.WriteLine($_) }
    [Console]::Error.WriteLine("zinstall: $($_.Exception.Message)")
    exit 1
}

try {
    $directory = (Get-Item -LiteralPath (Get-Location).Path)
    for (; $directory; $directory = $directory.Parent) {
        if ((Test-Path -LiteralPath (Join-Path $directory.FullName 'CMakeLists.txt') -PathType Leaf) -and
            (Test-Path -LiteralPath (Join-Path $directory.FullName 'zu/src') -PathType Container) -and
            (Test-Path -LiteralPath (Join-Path $directory.FullName 'zfb/src') -PathType Container)) {
            throw "already inside a Z checkout; run $(Join-Path $directory.FullName 'zconfig.ps1')"
        }
    }
    if (!$unattended -and ![Console]::IsInputRedirected) {
        $edited = Read-Host "Clone directory [$destination]"
        if ($edited) { $destination = $edited }
    }
    $git = Find-ZGit
    if ($git) {
        Write-Host "Using installed Git at $git"
    } else {
        $git = Install-ZGit $unattended
    }
    $env:PATH = "$(Split-Path -Parent $git);$env:PATH"
    $clonePath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($destination)
    if (Test-Path -LiteralPath $clonePath) { throw "cannot claim new destination: $destination" }
    [void] (New-Item -ItemType Directory -Path $clonePath)
    & $git clone --depth $depth -- https://github.com/kaldron-labs/z $clonePath
    if ($LASTEXITCODE) { throw "Git clone failed for $destination" }
    Push-Location -LiteralPath $clonePath
    try {
        $options = @()
        if ($unattended) { $options += '--non-interactive' }
        & ./zconfig.ps1 @options
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    } finally {
        Pop-Location
    }
} catch {
    [Console]::Error.WriteLine("zinstall: $($_.Exception.Message)")
    exit 1
}

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

function Show-ZInstallUsage {
    @'
Usage: zinstall [OPTIONS] [DIRECTORY [DEPTH]]
Clone Z into a new directory and configure it.
  --directory DIRECTORY  Checkout directory (default: ./z)
  --depth DEPTH           Clone depth (default: 1)
  --compiler gcc|clang   Compiler family (default: clang)
  -g, --global           Install missing dependencies system-wide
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
    foreach ($programs in (Join-Path $env:LOCALAPPDATA 'Programs'), $env:ProgramFiles) {
        $candidates += Join-Path $programs 'Git/cmd/git.exe'
        $root = Join-Path $programs 'Portable Tools'
        foreach ($directory in @(Get-ChildItem -LiteralPath $root -Directory -Filter 'git-*' -ErrorAction SilentlyContinue)) {
            $candidates += Join-Path $directory.FullName 'cmd/git.exe'
        }
    }
    foreach ($git in ($candidates | Select-Object -Unique)) {
        if (!$git -or !(Test-Path -LiteralPath $git -PathType Leaf)) { continue }
        $version = & $git --version 2>$null
        if (!$LASTEXITCODE -and $version -match '^git version ') { return $git }
    }
}

function Install-ZGit([string] $Tools) {
    $url = 'https://github.com/git-for-windows/git/releases/download/v2.56.1.windows.1/MinGit-2.56.1-64-bit.zip'
    $sha256 = '4a92850b6e917da4fd010669b614b55dccf5b0ec333a534cc4be4700dfefdafd'
    $archive = [IO.Path]::GetTempFileName()
    $stage = Join-Path $tools ([Guid]::NewGuid().ToString('N'))
    $install = Join-Path $tools "git-$($sha256.Substring(0, 16))"
    $git = Join-Path $install 'cmd/git.exe'

    try {
        [void] [IO.Directory]::CreateDirectory($Tools)
        if (Test-Path -LiteralPath $git -PathType Leaf) { return $git }
        [Net.ServicePointManager]::SecurityProtocol =
            [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
        Write-Host 'Downloading Git'
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $archive
        if ((Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash -ne $sha256) {
            throw 'Git archive checksum mismatch'
        }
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
    } finally { Remove-Item -LiteralPath $archive }
    return $git
}

$destination = './z'
$depth = '1'
$compiler = ''
$position = 0
$unattended = $false
$globalInstall = $false
$parseOptions = $true
try {
    for ($i = 0; $i -lt $args.Count; ++$i) {
        $arg = [string] $args[$i]
        if ($parseOptions) {
            if ($arg -ceq '--' ) { $parseOptions = $false; continue }
            if ($arg -cin @('-h', '--help')) { Show-ZInstallUsage; exit 0 }
            if ($arg -cin @('-g', '--global')) { $globalInstall = $true; continue }
            if ($arg -ceq '--non-interactive') { $unattended = $true; continue }
            if ($arg -cin @('--directory', '--depth', '--compiler')) {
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
            if ($arg.StartsWith('--compiler=', [StringComparison]::Ordinal)) {
                $compiler = $arg.Substring(11)
                if ($compiler -cnotin 'gcc', 'clang') { throw 'compiler must be gcc or clang' }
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
        if ($globalInstall) {
            $scope = 'system'
        } elseif ($unattended -or [Console]::IsInputRedirected) {
            throw 'Git is required. Install it and rerun zinstall.ps1.'
        } else {
            $scope = Read-Host 'Install missing Git? [user/system/no]'
        }
        if ($scope -eq 'global') { $scope = 'system' }
        if ($scope -notin 'user', 'system') { throw 'Git installation declined' }
        $appAlias = Join-Path $env:LOCALAPPDATA 'Microsoft/WindowsApps/winget.exe'
        $winget = Get-Command winget.exe, $appAlias -CommandType Application -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($winget) {
            $scopeValue = if ($scope -eq 'system') { 'machine' } else { 'user' }
            & $winget.Source install --id Git.Git --exact --source winget --scope $scopeValue --architecture x64 `
                --silent --disable-interactivity --accept-source-agreements --accept-package-agreements | Out-Host
            if (!$LASTEXITCODE) {
                $git = Find-ZGit
                if (!$git) { throw 'WinGet installed Git.Git, but git.exe was not found' }
            } elseif ($LASTEXITCODE -notin 0x8A150010, 0x8A150014, 0x8A150017) {
                throw "WinGet could not install Git.Git for scope $scopeValue ($LASTEXITCODE)"
            }
        }
        if (!$git) {
            $programs = if ($scope -eq 'system') { $env:ProgramFiles } else { Join-Path $env:LOCALAPPDATA Programs }
            $git = Install-ZGit (Join-Path $programs 'Portable Tools')
        }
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
        if ($compiler) { $options += "--compiler=$compiler" }
        if ($globalInstall) { $options += '--global' }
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

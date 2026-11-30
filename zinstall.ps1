$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

function Show-ZInstallUsage {
    @'
Usage: zinstall [OPTIONS] [DIRECTORY [DEPTH]]
Clone or update Z, then configure it.
  --directory DIRECTORY  Checkout directory (default: ./z)
  --depth DEPTH           Clone depth (default: 1)
  --compiler gcc|clang   Compiler family (default: clang)
  --scope SCOPE          Install missing dependencies in system, user, or local
  -s                    Select system scope
  -u                    Select user scope
  --non-interactive      Disable prompts (scope defaults to local)
  -h, --help              Show this help
'@
}

# The bootstrap also provides the menu to the checkout's zconfig.ps1.
# Choices can include a " - description" suffix. Return the value alone.
function Select-ZChoice([string] $Title, [string[]] $Choices) {
    $selected = 0
    $minimumWidth = 24
    foreach ($choice in $Choices) { $minimumWidth = [Math]::Max($minimumWidth, $choice.Length + 6) }
    $cursorMenu = ![Console]::IsOutputRedirected -and [Console]::BufferWidth -ge $minimumWidth
    Write-Host $Title
    if ($cursorMenu) {
        Write-Host '  Up/Down or Tab/Shift+Tab to move'
        Write-Host '  Enter or a number to select'
    }
    for ($i = 0; $i -lt $Choices.Count; ++$i) {
        $marker = if ($i -eq $selected) { '>' } else { ' ' }
        Write-Host ("{0} {1}. {2}" -f $marker, ($i + 1), $Choices[$i])
    }
    if ($cursorMenu) {
        $bottom = [Console]::CursorTop
        $first = $bottom - $Choices.Count
        while ($true) {
            $key = [Console]::ReadKey($true)
            if ($key.Key -eq 'Enter') { break }
            if ($key.Key -eq 'Escape') { throw 'Selection cancelled' }
            $number = [int] $key.KeyChar - [int][char]'0'
            if ($number -ge 1 -and $number -le $Choices.Count) {
                $selected = $number - 1
                break
            }
            $previous = $selected
            if ($key.Key -eq 'UpArrow' -or ($key.Key -eq 'Tab' -and ($key.Modifiers -band [ConsoleModifiers]::Shift))) {
                $selected = ($selected + $Choices.Count - 1) % $Choices.Count
            } elseif ($key.Key -in 'DownArrow', 'Tab') {
                $selected = ($selected + 1) % $Choices.Count
            } else { continue }
            [Console]::SetCursorPosition(0, $first + $previous)
            [Console]::Write(' ')
            [Console]::SetCursorPosition(0, $first + $selected)
            [Console]::Write('>')
            [Console]::SetCursorPosition(0, $bottom)
        }
    } else {
        do {
            $answer = Read-Host 'Enter a number [1]'
            if (!$answer) { break }
            if ($answer -cmatch '^[1-9]$' -and [int] $answer -le $Choices.Count) {
                $selected = [int] $answer - 1
                break
            }
        } while ($true)
    }
    $choice = ($Choices[$selected] -split ' - ', 2)[0]
    Write-Host "${Title}: $choice"
    return $choice
}

function Find-ZWinGet {
    $appAlias = Join-Path $env:LOCALAPPDATA 'Microsoft/WindowsApps/winget.exe'
    Get-Command winget.exe, $appAlias -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1
}

function Select-ZPackageScope([string] $Scope, [string] $Id, [string] $MachineInstallerType,
                              [string[]] $InstallerOptions) {
    $winget = Find-ZWinGet
    if (!$winget) { return }
    $options = @('show', '--id', $Id, '--exact', '--source', 'winget',
        '--architecture', 'x64', '--accept-source-agreements', '--disable-interactivity')
    if ($InstallerOptions) { $options += $InstallerOptions }
    $available = @{}
    foreach ($candidate in 'user', 'system') {
        $scopeValue = if ($candidate -eq 'system') { 'machine' } else { 'user' }
        $query = $options + @('--scope', $scopeValue)
        if ($candidate -eq 'system' -and $MachineInstallerType) {
            $query += @('--installer-type', $MachineInstallerType)
        }
        $details = & $winget.Source @query 2>$null
        # WinGet shows package metadata even without an applicable installer.
        if (!$LASTEXITCODE -and ($details -match '^\s+[^:]+:\s+[0-9a-fA-F]{64}\s*$')) {
            $available[$candidate] = $true
        }
    }
    if (!$available.Count) { return }
    if ($available.Count -eq 1 -and $available[$Scope]) { return $Scope }
    $labels = @{
        local = 'local - Install in the checkout'
        user = 'user - Install with WinGet for the current user'
        system = 'system - Install with WinGet for all users'
    }
    $default = if ($available[$Scope]) { $Scope } else { 'local' }
    $choices = @($labels[$default])
    foreach ($candidate in 'user', 'system') {
        if ($candidate -ne $default -and $available[$candidate]) { $choices += $labels[$candidate] }
    }
    Select-ZChoice "Install $Id" $choices
}

if ($args.Count -gt 0 -and $args[0] -ceq '--select-z-choice') {
    if ($args.Count -lt 3 -or $args.Count -gt 11) { throw 'A menu requires a title and one to nine choices' }
    Select-ZChoice $args[1] $args[2..($args.Count - 1)]
    return
}
if ($args.Count -ge 4 -and $args[0] -ceq '--offer-package-scopes') {
    $installerOptions = @($args | Select-Object -Skip 4)
    Select-ZPackageScope $args[1] $args[2] $args[3] $installerOptions
    return
}

function Test-ZSourceRoot([string] $Path) {
    (Test-Path -LiteralPath (Join-Path $Path 'CMakeLists.txt') -PathType Leaf) -and
    (Test-Path -LiteralPath (Join-Path $Path 'zu/src') -PathType Container) -and
    (Test-Path -LiteralPath (Join-Path $Path 'zfb/src') -PathType Container)
}

function Find-ZGit([string] $CheckoutDeps) {
    $candidates = @((Get-Command git.exe -CommandType Application -All -ErrorAction SilentlyContinue).Source)
    if ($CheckoutDeps) {
        foreach ($directory in @(Get-ChildItem -LiteralPath $CheckoutDeps -Directory -Filter 'git-*' -ErrorAction SilentlyContinue)) {
            $candidates += Join-Path $directory.FullName 'cmd/git.exe'
        }
    }
    foreach ($scope in 'HKCU:', 'HKLM:') {
        $install = Get-ItemPropertyValue -LiteralPath "$scope\Software\GitForWindows" -Name InstallPath -ErrorAction SilentlyContinue
        if ($install) { $candidates += Join-Path $install 'cmd/git.exe' }
    }
    foreach ($root in (Join-Path $env:LOCALAPPDATA 'Microsoft/WinGet'), (Join-Path $env:ProgramFiles WinGet)) {
        $candidates += Join-Path $root 'Links/git.exe'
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
$promptDirectory = $true
$depth = '1'
$compiler = ''
$position = 0
$unattended = $false
$scope = ''
$parseOptions = $true
try {
    for ($i = 0; $i -lt $args.Count; ++$i) {
        $arg = [string] $args[$i]
        if ($parseOptions) {
            if ($arg -ceq '--' ) { $parseOptions = $false; continue }
            if ($arg -cin @('-h', '--help')) { Show-ZInstallUsage; exit 0 }
            if ($arg -ceq '-s') { $scope = 'system'; continue }
            if ($arg -ceq '-u') { $scope = 'user'; continue }
            if ($arg -ceq '--non-interactive') { $unattended = $true; continue }
            if ($arg -cin @('--directory', '--depth', '--compiler', '--scope')) {
                if ($i + 1 -ge $args.Count -or !$args[$i + 1] -or $args[$i + 1] -like '-*') {
                    throw "$arg requires a value"
                }
                $arg = "$arg=$($args[++$i])"
            }
            if ($arg.StartsWith('--directory=', [StringComparison]::Ordinal)) {
                $destination = $arg.Substring(12)
                $promptDirectory = $false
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
            if ($arg.StartsWith('--scope=', [StringComparison]::Ordinal)) {
                $scope = $arg.Substring(8)
                if ($scope -cnotin 'system', 'user', 'local') { throw 'scope must be system, user, or local' }
                continue
            }
            if ($arg -like '-*') { throw "unknown option: $arg" }
        }
        switch ($position++) {
            0 { $destination = $arg; $promptDirectory = $false }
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
        if (Test-ZSourceRoot $directory.FullName) {
            throw "already inside a Z checkout; run $(Join-Path $directory.FullName 'zconfig.ps1')"
        }
    }
    $interactive = !$unattended -and ![Console]::IsInputRedirected
    if ($interactive) {
        if ($promptDirectory) {
            $edited = Read-Host "Checkout directory [$destination]"
            if ($edited) { $destination = $edited }
        }
        if (!$scope) { $scope = Select-ZChoice 'Dependency scope' @('local', 'user', 'system') }
    }
    if (!$scope) { $scope = 'local' }
    if ($scope -cnotin 'system', 'user', 'local') { throw 'scope must be system, user, or local' }
    $clonePath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($destination)
    $entry = Get-Item -LiteralPath $clonePath -Force -ErrorAction SilentlyContinue
    $existingCheckout = $null -ne $entry
    $checkoutDeps = Join-Path $clonePath deps
    if ($existingCheckout -and
        (!$entry.PSIsContainer -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            !(Test-ZSourceRoot $clonePath) -or !(Test-Path -LiteralPath (Join-Path $clonePath '.git')))) {
        throw "destination is not a Z checkout: $destination"
    }
    $git = Find-ZGit $checkoutDeps
    if ($git) {
        Write-Host "Using installed Git at $git"
    } else {
        $selected = if ($interactive) { Select-ZPackageScope $scope 'Git.Git' }
        $gitScope = $scope
        if ($selected) { $gitScope = $selected }
        if ($gitScope -ne 'local') {
            $winget = Find-ZWinGet
            if (!$winget) { throw "WinGet is required for $gitScope scope. Install App Installer or select local scope." }
            $scopeValue = if ($gitScope -eq 'system') { 'machine' } else { 'user' }
            & $winget.Source install --id Git.Git --exact --source winget --scope $scopeValue --architecture x64 `
                --silent --disable-interactivity --accept-source-agreements --accept-package-agreements | Out-Host
            if (!$LASTEXITCODE) {
                $git = Find-ZGit
                if (!$git) { throw 'WinGet installed Git.Git, but git.exe was not found' }
            } elseif ($selected -or $LASTEXITCODE -notin 0x8A150014, 0x8A150017) {
                throw "WinGet could not install Git.Git for scope $scopeValue ($LASTEXITCODE)"
            }
        }
    }

    if (!$existingCheckout) { [void] (New-Item -ItemType Directory -Path $clonePath) }
    $portableGit = !$git
    if ($portableGit) {
        $git = Install-ZGit $checkoutDeps
    }
    $env:PATH = "$(Split-Path -Parent $git);$env:PATH"
    if ($existingCheckout) {
        $gitRoot = & $git -C $clonePath rev-parse --show-toplevel
        if ($LASTEXITCODE -or !$gitRoot -or
            [IO.Path]::GetFullPath($gitRoot) -ine [IO.Path]::GetFullPath($entry.FullName)) {
            throw "destination is not a Z checkout: $destination"
        }
        Write-Host "Updating existing Z checkout in $destination"
        & $git -C $clonePath pull --ff-only --no-rebase
        if ($LASTEXITCODE) { throw "Git pull failed for $destination" }
    } else {
        $cloneTarget = $clonePath
        if ($portableGit) {
            $cloneTarget = Join-Path $clonePath ('.checkout-' + [Guid]::NewGuid().ToString('N'))
        }
        try {
            & $git clone --depth $depth -- https://github.com/kaldron-labs/z $cloneTarget
            if ($LASTEXITCODE) { throw "Git clone failed for $destination" }
            if ($portableGit) {
                Get-ChildItem -LiteralPath $cloneTarget -Force |
                    Move-Item -Destination $clonePath -ErrorAction Stop
            }
        } finally {
            if ($portableGit -and (Test-Path -LiteralPath $cloneTarget)) {
                Remove-Item -LiteralPath $cloneTarget -Recurse -Force
            }
        }
    }
    Push-Location -LiteralPath $clonePath
    try {
        $options = @("--scope=$scope")
        if ($compiler) { $options += "--compiler=$compiler" }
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

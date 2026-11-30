param(
    [Parameter(Mandatory = $true)]
    [string] $Installer,
    [Parameter(Mandatory = $true)]
    [string] $WorkDirectory
)

$ErrorActionPreference = 'Stop'
$Installer = (Resolve-Path -LiteralPath $Installer).Path
$WorkDirectory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($WorkDirectory)
if (Test-Path -LiteralPath $WorkDirectory) { throw "Installer test directory already exists: $WorkDirectory" }
[void] [IO.Directory]::CreateDirectory($WorkDirectory)

function Assert-Checkout([string] $Parent, [string] $Name) {
    $checkout = Join-Path $Parent $Name
    $cacheFile = Join-Path $Parent "$Name-build/mingw-release/CMakeCache.txt"
    if (!(Test-Path -LiteralPath $cacheFile -PathType Leaf)) {
        throw "The installer did not configure $checkout"
    }
    $configuredSource = (Select-String -LiteralPath $cacheFile -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=').Line
    if ($configuredSource -ine "CMAKE_HOME_DIRECTORY:INTERNAL=$($checkout.Replace('\', '/'))") {
        throw "The build directory does not refer to $checkout"
    }
    if ((git.exe -C $checkout rev-parse --is-shallow-repository) -cne 'true') {
        throw "The installer did not make a shallow clone at $checkout"
    }
}

function Get-DownloadInventory {
    Get-ChildItem -LiteralPath (Join-Path $env:Z_DEPENDENCY_CACHE downloads) -File |
        ForEach-Object { "$($_.Name) $($_.Length) $($_.LastWriteTimeUtc.Ticks)" }
}

$systemPath = "$env:SystemRoot\System32;$env:SystemRoot"
$savedPath = $env:PATH
$savedCache = $env:Z_DEPENDENCY_CACHE
$env:Z_DEPENDENCY_CACHE = Join-Path $WorkDirectory dependencies
$env:PATH = $systemPath
Push-Location -LiteralPath $WorkDirectory
try {
    foreach ($tool in 'git', 'gcc', 'clang', 'cmake', 'ninja', 'bash', 'sh') {
        if (Get-Command "$tool.exe" -CommandType Application -ErrorAction SilentlyContinue) {
            throw "$tool is available before Windows onboarding"
        }
    }
    Get-Content -Raw -LiteralPath $Installer | Invoke-Expression
    Assert-Checkout $WorkDirectory z
    foreach ($tool in 'git', 'gcc', 'cmake', 'ninja') {
        $command = Get-Command "$tool.exe" -CommandType Application | Select-Object -First 1
        if ($tool -eq 'git' -and !$command.Source.StartsWith("$env:Z_DEPENDENCY_CACHE\", [StringComparison]::OrdinalIgnoreCase)) {
            $registered = foreach ($scope in 'HKCU:', 'HKLM:') {
                $path = Get-ItemPropertyValue -LiteralPath "$scope\Software\GitForWindows" -Name InstallPath -ErrorAction SilentlyContinue
                if ($path) { [IO.Path]::GetFullPath((Join-Path $path 'cmd/git.exe')) }
            }
            if ($command.Source -notin $registered -or
                (Get-ChildItem -LiteralPath (Join-Path $env:Z_DEPENDENCY_CACHE downloads) -Filter 'git-*.zip')) {
                throw 'Configuration failed to reuse the existing Git for Windows installation'
            }
            Write-Host "Piped Windows installer reused Git at $($command.Source)"
            continue
        }
        if (!$command.Source.StartsWith("$env:Z_DEPENDENCY_CACHE\", [StringComparison]::OrdinalIgnoreCase)) {
            throw "$tool did not come from the isolated dependency cache"
        }
    }
    Write-Host 'Piped Windows installer configured a fresh clone from an empty cache'

    $inventory = @(Get-DownloadInventory)
    $direct = Join-Path $WorkDirectory direct
    [void] [IO.Directory]::CreateDirectory($direct)
    Set-Location -LiteralPath $direct
    $env:PATH = $systemPath
    & $Installer --directory=downloaded --depth 1 --non-interactive
    if ($LASTEXITCODE) { throw 'The downloaded Windows installer failed' }
    Assert-Checkout $direct downloaded
    if (Compare-Object $inventory @(Get-DownloadInventory)) {
        throw 'The installer changed the download inventory of the populated cache'
    }
    Write-Host 'Downloaded Windows installer reused the populated cache'
} finally {
    Pop-Location
    $env:PATH = $savedPath
    $env:Z_DEPENDENCY_CACHE = $savedCache
}

param([Parameter(Mandatory = $true)] [string] $Prefix)

$ErrorActionPreference = 'Stop'
$cCompiler = (Get-Command gcc.exe -CommandType Application).Source
$dlltool = Join-Path (Split-Path -Parent $cCompiler) 'dlltool.exe'
$lib = Join-Path $Prefix lib
$bin = Join-Path $Prefix bin
$stage = Join-Path $Prefix ([Guid]::NewGuid().ToString('N'))

function Invoke-ZTool($Program, [string[]] $Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program exited with status $LASTEXITCODE" }
}

[void] [IO.Directory]::CreateDirectory($stage)
try {
    foreach ($name in @('libsframe', 'libbfd')) {
        $archive = Join-Path $lib "$name.a"
        $exports = Join-Path $stage "$name.o"
        $dll = Join-Path $bin "$name.dll"
        $import = Join-Path $lib "$name.dll.a"
        Invoke-ZTool $dlltool @('--export-all-symbols', '-e', $exports,
            '-l', $import, '-D', "$name.dll", $archive)
        $link = @('-shared', '-o', $dll, $exports, $archive, '-L', $lib)
        if ($name -eq 'libbfd') { $link += @('-liberty', '-lintl', '-lz', '-lzstd', '-lsframe') }
        Invoke-ZTool $cCompiler $link
    }
} finally {
    Remove-Item -LiteralPath $stage -Recurse
}

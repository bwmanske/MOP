param([switch]$WindowTest)
$ErrorActionPreference = 'Stop'
$base = (Get-Location).Path
$fixture = Join-Path $base ([guid]::NewGuid().ToString())
$target = Join-Path $fixture 'target'
$aliasPath = Join-Path $fixture 'alias'
New-Item -ItemType Directory -Path $fixture | Out-Null
try {
    New-Item -ItemType Directory -Path $target | Out-Null
    New-Item -ItemType Junction -Path $aliasPath -Target $target | Out-Null
    if ($WindowTest) {
        & $env:MOP_TEST_BINARY $env:MOP_TEST_APP $target $aliasPath
    } else {
        & $env:MOP_TEST_BINARY $target $aliasPath
    }
    if ($LASTEXITCODE -ne 0) { throw 'Junction identity regression' }
}
finally {
    # Non-recursive cleanup of the test link, then its empty target.
    # The window test temporarily renames the same junction to Ready.
    $renamed = Join-Path $fixture 'Ready'
    foreach ($entry in $aliasPath, $renamed, $target, $fixture) {
        if ([IO.Directory]::Exists($entry)) { [IO.Directory]::Delete($entry) }
    }
}

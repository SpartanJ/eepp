# Stage the upstream docs into a package's assets/manual directory.
param([Parameter(Mandatory = $true)][string]$Destination)
$ErrorActionPreference = 'Stop'
$Stage = Join-Path ([IO.Path]::GetTempPath()) ("ecode-manual-" + [Guid]::NewGuid())
New-Item -ItemType Directory -Path $Stage | Out-Null
try {
    $Repo = $env:ECODE_MANUAL_CHECKOUT
    if (-not $Repo) {
        $Repo = Join-Path $Stage 'checkout'
        & git init -q $Repo
        if ($LASTEXITCODE -ne 0) { throw 'Unable to initialize the documentation checkout' }
        $Ref = if ($env:ECODE_MANUAL_REF) { $env:ECODE_MANUAL_REF } else { 'main' }
        & git -C $Repo fetch -q --depth=1 https://github.com/SpartanJ/ecode.git $Ref
        if ($LASTEXITCODE -ne 0) { throw 'Unable to fetch the ecode documentation' }
        $Ref = 'FETCH_HEAD'
    } else {
        $Ref = if ($env:ECODE_MANUAL_REF) { $env:ECODE_MANUAL_REF } else { 'HEAD' }
    }
    $Commit = & git -C $Repo rev-parse --verify "$Ref^{commit}"
    if ($LASTEXITCODE -ne 0) { throw 'Unable to resolve the documentation commit' }
    $Zip = Join-Path $Stage 'docs.zip'
    & git -C $Repo archive --format=zip "--output=$Zip" $Commit -- docs README.md CODE_OF_CONDUCT.md CONTRIBUTING.md LICENSE
    if ($LASTEXITCODE -ne 0) { throw 'Unable to archive the ecode documentation' }
    $Root = Join-Path $Stage 'docs-root'
    Expand-Archive -LiteralPath $Zip -DestinationPath $Root
    if (-not (Test-Path -LiteralPath "$Root/docs/lsp.md")) { throw 'Documentation is incomplete' }

    $Utf8 = [Text.UTF8Encoding]::new($false)
    $Readme = Join-Path $Root 'README.md'
    $Content = [IO.File]::ReadAllText($Readme)
    if ($Content.StartsWith('<h1')) {
        $Content = [regex]::Replace($Content, '(?s)^<h1.*?</h1>\r?\n', "# ecode`n")
        [IO.File]::WriteAllText($Readme, $Content, $Utf8)
    }
    foreach ($Name in @('formatter', 'lsp')) {
        $Path = Join-Path $Root "docs/$Name.md"
        $Content = [IO.File]::ReadAllText($Path)
        $Content = $Content.Replace('README.md##plugins-configuration-files-location', 'README.md#plugins-configuration-files-location')
        $Content = $Content.Replace('](#language-support-table)', '](../README.md#language-support-table)')
        [IO.File]::WriteAllText($Path, $Content, $Utf8)
    }
    [IO.File]::WriteAllText((Join-Path $Root 'UPSTREAM.txt'), "Source: https://github.com/SpartanJ/ecode/tree/$Commit`n", $Utf8)
    $Target = Join-Path $Destination 'upstream'
    if (Test-Path -LiteralPath $Target) { Remove-Item -LiteralPath $Target -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $Target | Out-Null
    Get-ChildItem -LiteralPath $Root -Force | Copy-Item -Destination $Target -Recurse -Force
    Write-Host "Bundled ecode manual at $Commit"
} finally {
    Remove-Item -LiteralPath $Stage -Recurse -Force
}

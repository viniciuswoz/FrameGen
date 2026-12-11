# Extrai do CHANGELOG.md a secao de uma versao e grava as notas da release.
# Uso: ./tools/release-notes.ps1 -Tag v0.2.1 [-Out release-notes.md]
# No GitHub Actions tambem grava "title=<titulo>" em $GITHUB_OUTPUT.
param(
    [Parameter(Mandatory = $true)][string]$Tag,
    [string]$Out = "release-notes.md",
    [string]$Changelog = ""
)
$ErrorActionPreference = "Stop"
# $PSScriptRoot fica vazio no param() do Windows PowerShell 5.1 com -File
if (-not $Changelog) { $Changelog = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) "..\CHANGELOG.md" }

$lines = [System.IO.File]::ReadAllLines((Resolve-Path $Changelog), [System.Text.Encoding]::UTF8)
$pattern = "^## " + [regex]::Escape($Tag) + "(\s|$)"

$start = -1
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match $pattern) { $start = $i; break }
}
if ($start -lt 0) {
    Write-Error "CHANGELOG.md nao tem a secao '## $Tag - titulo'. Adicione-a antes de criar a tag."
    exit 1
}
$end = $lines.Count
for ($j = $start + 1; $j -lt $lines.Count; $j++) {
    if ($lines[$j] -match '^## ') { $end = $j; break }
}

$title = $lines[$start].Substring(3).Trim()          # ex.: "v0.2.1 — Placa de video ..."
$section = if ($end -gt $start + 1) { $lines[($start + 1)..($end - 1)] } else { @() }
$body = "## FrameGen $title`n`n" + (($section -join "`n").Trim()) + "`n"
if ($section.Count -eq 0 -or ($section -join "").Trim() -eq "") {
    Write-Error "A secao '## $Tag' do CHANGELOG.md esta vazia."
    exit 1
}

$outPath = if ([System.IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path (Get-Location) $Out }
[System.IO.File]::WriteAllText($outPath, $body, (New-Object System.Text.UTF8Encoding $false))
if ($env:GITHUB_OUTPUT) {
    [System.IO.File]::AppendAllText($env:GITHUB_OUTPUT, "title=$title`n", (New-Object System.Text.UTF8Encoding $false))
}
Write-Host "Notas de $Tag gravadas em $Out ($title)"

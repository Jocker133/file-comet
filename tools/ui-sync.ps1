param(
    [Parameter(Mandatory = $true)][string]$Target,   # racine du depot de l'application cible
    [switch]$Check                                    # ne rien ecrire : dire ou en est la copie
)
# tools/ui-sync.ps1 -- propage le kit d'interface (ui/) de File Comet vers une autre application.
#
# Le kit se modifie ICI et nulle part ailleurs ; chaque application en garde une COPIE dans son
# propre depot, et reste ainsi compilable seule. Ce script :
#   - exporte le ui/ du DERNIER COMMIT (jamais l'etat du disque : la copie doit pouvoir dire de
#     quel commit elle vient), et refuse si le kit a des modifications non commitees ;
#   - tient dans la copie un manifeste, ui/.ui-sync : commit d'origine + empreinte de chaque
#     fichier. Les empreintes ignorent les retours chariot : le depot cible peut extraire ses
#     fichiers en CRLF sans qu'ils passent pour modifies ;
#   - REFUSE si la copie a ete modifiee, amputee ou completee sur place, et montre la difference
#     avec sa version d'origine. Ce travail est a rapatrier dans File Comet (ou a abandonner)
#     avant de synchroniser : ecraser une copie modifiee perdrait ce travail sans le dire.
#
# Il ne commite rien dans le depot cible : la mise a jour y reste a relire et a commiter.

$ErrorActionPreference = 'Stop'
$Ref = Split-Path $PSScriptRoot -Parent
$Manifest = '.ui-sync'

function Fail([string]$msg) { Write-Host $msg -ForegroundColor Red; exit 1 }

if (-not (Test-Path -LiteralPath $Target -PathType Container)) { Fail "Dossier cible introuvable : $Target" }
$Target = (Resolve-Path -LiteralPath $Target).Path
if ($Target.TrimEnd('\') -ieq $Ref.TrimEnd('\')) { Fail "La cible est File Comet lui-meme : le kit de reference n'a pas de copie a synchroniser." }
$Dst = Join-Path $Target 'ui'

# Empreinte d'un fichier texte, retours chariot retires (Latin-1 = un octet par caractere).
function Get-NormHash([string]$path) {
    $lat = [Text.Encoding]::GetEncoding(28591)
    $bytes = $lat.GetBytes($lat.GetString([IO.File]::ReadAllBytes($path)).Replace("`r", ''))
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return ([BitConverter]::ToString($sha.ComputeHash($bytes))).Replace('-', '').ToLowerInvariant() }
    finally { $sha.Dispose() }
}

# { chemin relatif (separateur /) -> empreinte } pour un dossier, manifeste exclu.
function Get-Tree([string]$dir) {
    $t = @{}
    if (-not (Test-Path -LiteralPath $dir)) { return $t }
    $root = (Resolve-Path -LiteralPath $dir).Path.TrimEnd('\')
    foreach ($f in Get-ChildItem -LiteralPath $root -Recurse -File -Force) {
        $rel = $f.FullName.Substring($root.Length + 1).Replace('\', '/')
        if ($rel -eq $Manifest) { continue }
        $t[$rel] = Get-NormHash $f.FullName
    }
    return $t
}

# Extrait ui/ tel qu'au commit donne dans un dossier temporaire ; renvoie le chemin de ce ui/.
function Export-Ui([string]$commit, [string]$into) {
    New-Item -ItemType Directory -Force -Path $into | Out-Null
    $tarFile = Join-Path $into 'ui.tar'
    & git -C $Ref archive --format=tar -o $tarFile $commit ui
    if ($LASTEXITCODE -ne 0) { return $null }
    & tar -xf $tarFile -C $into
    if ($LASTEXITCODE -ne 0) { return $null }
    [IO.File]::Delete($tarFile)
    return (Join-Path $into 'ui')
}

# --- Le kit de reference : propre, et a quel commit ---
$dirty = & git -C $Ref status --porcelain -- ui
if ($dirty) {
    Write-Host "Le kit (ui/) a des modifications non commitees dans File Comet :" -ForegroundColor Yellow
    $dirty | ForEach-Object { Write-Host "  $_" }
    if (-not $Check) { Fail "Commitez-les d'abord : la copie doit porter le commit dont elle vient." }
    Write-Host "(-Check : on compare quand meme au dernier commit.)" -ForegroundColor Yellow
}
$head = (& git -C $Ref rev-parse HEAD).Trim()
$headShort = $head.Substring(0, 7)

$tmp = Join-Path ([IO.Path]::GetTempPath()) ("ui-sync-" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
try {
    $newUi = Export-Ui $head (Join-Path $tmp 'new')
    if (-not $newUi) { Fail "Export du kit impossible (git archive)." }
    $new = Get-Tree $newUi

    # --- La copie : etat attendu (manifeste) contre etat reel ---
    $old = @{}; $oldCommit = $null
    $manPath = Join-Path $Dst $Manifest
    if (Test-Path -LiteralPath $Dst) {
        if (-not (Test-Path -LiteralPath $manPath)) {
            $any = Get-ChildItem -LiteralPath $Dst -Recurse -File -Force | Select-Object -First 1
            if ($any) { Fail "$Dst existe mais n'a pas ete pose par ce script (pas de $Manifest). Rien n'est ecrase." }
        } else {
            foreach ($line in [IO.File]::ReadAllLines($manPath)) {
                if ($line -match '^source ([0-9a-f]{40})$') { $oldCommit = $Matches[1] }
                elseif ($line -match '^([0-9a-f]{64}) (.+)$') { $old[$Matches[2]] = $Matches[1] }
            }
            if (-not $oldCommit) { Fail "Manifeste illisible : $manPath" }
        }
    }
    $cur = Get-Tree $Dst
    $changed = @($old.Keys | Where-Object { $cur.ContainsKey($_) -and $cur[$_] -ne $old[$_] } | Sort-Object)
    $missing = @($old.Keys | Where-Object { -not $cur.ContainsKey($_) } | Sort-Object)
    $extra   = @($cur.Keys | Where-Object { -not $old.ContainsKey($_) } | Sort-Object)

    if ($changed.Count -or $missing.Count -or $extra.Count) {
        Write-Host "La copie a ete modifiee SUR PLACE depuis sa synchronisation (commit $($oldCommit.Substring(0, 7))) :" -ForegroundColor Red
        foreach ($r in $changed) { Write-Host "  modifie   ui/$r" }
        foreach ($r in $missing) { Write-Host "  supprime  ui/$r" }
        foreach ($r in $extra)   { Write-Host "  ajoute    ui/$r" }
        if ($changed.Count) {
            & git -C $Ref cat-file -e "$oldCommit^{commit}" 2>$null
            if ($LASTEXITCODE -eq 0) {
                # Diff calcule DEPUIS le dossier temporaire, entre origine/ui/... et copie/ui/... :
                # des en-tetes lisibles plutot que deux chemins temporaires complets.
                Export-Ui $oldCommit (Join-Path $tmp 'origine') | Out-Null
                foreach ($r in $changed) {
                    $to = Join-Path (Join-Path $tmp 'copie\ui') $r
                    New-Item -ItemType Directory -Force -Path (Split-Path $to) | Out-Null
                    [IO.File]::Copy((Join-Path $Dst $r), $to, $true)
                }
                Push-Location $tmp
                try {
                    foreach ($r in $changed) {
                        Write-Host ""
                        & git -c core.autocrlf=false -c core.safecrlf=false --no-pager diff --no-index --ignore-cr-at-eol -- "origine/ui/$r" "copie/ui/$r"
                    }
                } finally { Pop-Location }
            } else {
                Write-Host "(Le commit d'origine n'existe plus dans File Comet : difference indisponible.)" -ForegroundColor Yellow
            }
        }
        Write-Host ""
        Fail "REFUSE : rapatriez ces changements dans File Comet (ou annulez-les dans la copie), puis relancez."
    }

    # --- Ce que la synchronisation changerait ---
    $add = @($new.Keys | Where-Object { -not $old.ContainsKey($_) } | Sort-Object)
    $upd = @($new.Keys | Where-Object { $old.ContainsKey($_) -and $old[$_] -ne $new[$_] } | Sort-Object)
    $del = @($old.Keys | Where-Object { -not $new.ContainsKey($_) } | Sort-Object)
    $from = if ($oldCommit) { $oldCommit.Substring(0, 7) } else { '(aucune copie)' }

    if (-not ($add.Count -or $upd.Count -or $del.Count)) {
        Write-Host "Copie intacte et a jour (kit au commit $headShort)." -ForegroundColor Green
        if ($oldCommit -and $oldCommit -ne $head -and -not $Check) {
            # Contenu identique, commit plus recent : on rafraichit seulement l'origine notee.
            $lines = @("# Copie du kit d'interface de File Comet. NE PAS MODIFIER ICI : voir README.md.", "source $head")
            foreach ($r in ($new.Keys | Sort-Object)) { $lines += "$($new[$r]) $r" }
            [IO.File]::WriteAllText($manPath, (($lines -join "`n") + "`n"), (New-Object Text.UTF8Encoding $false))
        }
        exit 0
    }

    Write-Host "Kit : $from -> $headShort"
    foreach ($r in $add) { Write-Host "  + ui/$r" -ForegroundColor Green }
    foreach ($r in $upd) { Write-Host "  ~ ui/$r" -ForegroundColor Cyan }
    foreach ($r in $del) { Write-Host "  - ui/$r" -ForegroundColor Yellow }
    if ($Check) { Write-Host "(-Check : rien n'a ete ecrit.)"; exit 0 }

    # --- Application ---
    foreach ($r in $del) { [IO.File]::Delete((Join-Path $Dst $r)) }
    foreach ($r in ($add + $upd)) {
        $to = Join-Path $Dst $r
        New-Item -ItemType Directory -Force -Path (Split-Path $to) | Out-Null
        [IO.File]::Copy((Join-Path $newUi $r), $to, $true)
    }
    $lines = @("# Copie du kit d'interface de File Comet. NE PAS MODIFIER ICI : voir README.md.", "source $head")
    foreach ($r in ($new.Keys | Sort-Object)) { $lines += "$($new[$r]) $r" }
    [IO.File]::WriteAllText($manPath, (($lines -join "`n") + "`n"), (New-Object Text.UTF8Encoding $false))

    # Verification : ce qui est sur le disque est bien ce que le manifeste annonce.
    $after = Get-Tree $Dst
    $bad = @($new.Keys | Where-Object { $after[$_] -ne $new[$_] }) + @($after.Keys | Where-Object { -not $new.ContainsKey($_) })
    if ($bad.Count) { Fail "Verification apres copie en echec : $($bad -join ', ')" }

    Write-Host ""
    Write-Host "Synchronise : $($add.Count) ajoute(s), $($upd.Count) mis a jour, $($del.Count) retire(s)." -ForegroundColor Green
    Write-Host "A faire dans l'application : lancer ui\check.bat, puis relire et commiter ui/."
}
finally {
    # Un fichier tout juste extrait peut rester verrouille un instant (antivirus, indexation) :
    # quelques nouvelles tentatives, puis on le dit plutot que d'echouer apres coup.
    for ($i = 0; $i -lt 5 -and (Test-Path -LiteralPath $tmp); $i++) {
        try { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction Stop } catch { Start-Sleep -Milliseconds 300 }
    }
    if (Test-Path -LiteralPath $tmp) { Write-Host "(Dossier temporaire non supprime : $tmp)" -ForegroundColor Yellow }
}

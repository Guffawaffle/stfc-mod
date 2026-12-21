# Runs the game unattended, without a window, so that the mod saves the ship models it is asked for: it writes the
# art ids to exports\models\wanted.json, starts the game, waits for the mod to work through them, and ends the game.
# Does nothing while the game is running. Needs [exports] save_models and fetch_models set to true.
#
#   scripts\model-run.ps1 -Arts 14,344               these models
#   scripts\model-run.ps1 -LogsDir C:\battle-logs    the ships in the battle journals (.json, .csv) in a folder
#   scripts\model-run.ps1 -All                       every model in the hull table
#   scripts\model-run.ps1 -All -Limit 25 -PauseSeconds 20   a few at a time, slowly; run it again for the next ones
#
# -LogsDir and -All need exports\models\hulls.json, which the mod saves in any session with save_models on. Models
# already saved at their best level are left out, and so are those an earlier run found the game cannot give, which
# exports\models\unavailable.json lists. The game keeps its graphics, which the models are read from.
#
# The run is the real client logging in to your account, and it takes the place of a session on another device.
param(
    [int[]]$Arts = @(),
    [string]$LogsDir = "",
    [switch]$All,
    # The most models one run fetches, 0 for no limit, and how long to wait between two of them, so that the game's
    # servers are asked for no more than a player flying around would ask.
    [int]$Limit = 0,
    [int]$PauseSeconds = 0,
    [string]$GameDir = "C:\Games\Star Trek Fleet Command\STFC\default\game",
    # How long the run may take before it is given up on, and how long it may go without the mod reporting progress.
    [int]$TimeoutSeconds = 1800,
    [int]$StallSeconds = 300
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path "$GameDir\prime.exe")) {
    Write-Error "prime.exe not found in $GameDir; set -GameDir to the folder that holds it."
}
if (Get-Process prime -ErrorAction SilentlyContinue) {
    Write-Error "The game is running; close it first."
}
$settings = Get-Content "$GameDir\community_patch_settings.toml" -Raw
foreach ($key in "save_models", "fetch_models") {
    if ($settings -notmatch "(?m)^\s*$key\s*=\s*true") {
        Write-Error "Set $key = true under [exports] in community_patch_settings.toml first."
    }
}

$models = "$GameDir\exports\models"
New-Item -ItemType Directory -Force $models | Out-Null

# Hull id to art id. Hull ids are unsigned 32-bit numbers that some journals carry sign-extended.
$hulls = $null
if ($All -or $LogsDir) {
    if (-not (Test-Path "$models\hulls.json")) {
        Write-Error "$models\hulls.json is missing; play one session with save_models on first."
    }
    $hulls = Get-Content "$models\hulls.json" -Raw | ConvertFrom-Json -AsHashtable
}

$wanted = [System.Collections.Generic.SortedSet[long]]::new()
foreach ($art in $Arts) { [void]$wanted.Add($art) }
if ($All) {
    foreach ($hull in $hulls.Values) { if ($hull.art_id) { [void]$wanted.Add([long]$hull.art_id) } }
}
if ($LogsDir) {
    foreach ($file in Get-ChildItem $LogsDir -File | Where-Object { $_.Extension -in ".json", ".csv" }) {
        $text = [IO.File]::ReadAllText($file.FullName)
        # A CSV holds its journal with every quote doubled.
        foreach ($list in [regex]::Matches($text, '"{1,2}hull_ids"{1,2}\s*:\s*\[([^\]]*)\]')) {
            foreach ($id in [regex]::Matches($list.Groups[1].Value, '-?\d+')) {
                $hull = $hulls[[string]([long]$id.Value -band 0xFFFFFFFFL)]
                if ($hull -and $hull.art_id) { [void]$wanted.Add([long]$hull.art_id) }
            }
        }
    }
}

# Leave out what is saved at its best level already.
if (Test-Path "$models\models.json") {
    $saved = Get-Content "$models\models.json" -Raw | ConvertFrom-Json -AsHashtable
    foreach ($art in @($wanted)) {
        $entry = $saved[[string]$art]
        if ($entry -and $entry.quality -ge $entry.best -and (Test-Path "$models\$art.glb")) { [void]$wanted.Remove($art) }
    }
}
# And what an earlier run found the game cannot give, unless asked for by art id.
$unavailablePath = "$models\unavailable.json"
$unavailable     = @()
if (Test-Path $unavailablePath) { $unavailable = @(Get-Content $unavailablePath -Raw | ConvertFrom-Json) }
foreach ($art in $unavailable) { if ($Arts -notcontains $art) { [void]$wanted.Remove([long]$art) } }
if ($wanted.Count -eq 0) {
    Write-Host "Nothing to fetch: every model asked for is saved."
    exit 0
}
$left = 0
if ($Limit -gt 0 -and $wanted.Count -gt $Limit) {
    $left   = $wanted.Count - $Limit
    $wanted = @($wanted)[0..($Limit - 1)]
}
$wanted = @($wanted)
Write-Host "Fetching $($wanted.Count) models: $($wanted -join ', ')"

# With a pause the mod is given one model at a time; without, the whole list at once.
$fed = if ($PauseSeconds -gt 0) { 1 } else { $wanted.Count }
function Set-Wanted([long[]]$arts) { [IO.File]::WriteAllText("$models\wanted.json", "[" + ($arts -join ",") + "]") }
Set-Wanted $wanted[0..($fed - 1)]

$status  = "$models\fetch.json"
$started = Get-Date
# -batchmode alone: no window, but the graphics device stays, which the models and textures are read back from.
$game = Start-Process "$GameDir\prime.exe" -ArgumentList "-batchmode" -WorkingDirectory $GameDir -PassThru
$done     = $false
$progress = $started
$last     = ""
$handled  = 0
while (((Get-Date) - $started).TotalSeconds -lt $TimeoutSeconds -and -not $game.HasExited) {
    Start-Sleep -Seconds 3
    if (((Get-Date) - $progress).TotalSeconds -ge $StallSeconds) { break }
    $file = Get-Item $status -ErrorAction SilentlyContinue
    # The mod writes the file once it has read the list, and again as each model is saved or given up on.
    if (-not $file -or $file.LastWriteTime -lt $started) { continue }
    $text = Get-Content $status -Raw
    if ($text -eq $last) { continue }
    $last  = $text
    $state = $text | ConvertFrom-Json
    $count = @($state.saved).Count + @($state.failed).Count
    if ($count -le $handled) { continue }
    $handled  = $count
    $progress = Get-Date
    Write-Host ("{0,5}s  {1} of {2}: saved {3}, failed {4}" -f [int]((Get-Date) - $started).TotalSeconds, $handled,
        $wanted.Count, @($state.saved).Count, @($state.failed).Count)
    if ($handled -ge $wanted.Count) { $done = $true; break }
    if ($handled -ge $fed) {
        Start-Sleep -Seconds $PauseSeconds
        $progress = Get-Date
        Set-Wanted @($wanted[$fed])
        $fed++
    }
}

# The windowless game has nothing to close, so it is ended.
if (-not $game.HasExited) {
    Stop-Process -Id $game.Id -Force
    [void]$game.WaitForExit(45000)
}
Remove-Item "$models\wanted.json" -ErrorAction SilentlyContinue

$seconds = [int]((Get-Date) - $started).TotalSeconds
if (-not $last) {
    Write-Error "The mod reported nothing in ${seconds}s; see $GameDir\community_patch.log"
}
$state = $last | ConvertFrom-Json
Write-Host "Saved $(@($state.saved).Count) of $($wanted.Count) in ${seconds}s."
if (@($state.failed).Count) {
    Write-Host "Not available from the game: $(@($state.failed) -join ', ')"
    $unavailable = @($unavailable) + @($state.failed) | Sort-Object -Unique
    [IO.File]::WriteAllText($unavailablePath, "[" + ($unavailable -join ",") + "]")
}
if (-not $done) {
    Write-Host "Stopped before the list was finished; run it again to continue."
    exit 1
}
if ($left) { Write-Host "$left more to fetch; run it again for the next ones." }

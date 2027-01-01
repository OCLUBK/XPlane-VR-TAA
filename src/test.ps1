# Runs every headset-free scenario in parallel, each in its own folder.
param([switch]$PluginOnly)      # only the plugin tests
$root = Split-Path $PSScriptRoot -Parent
$cases = @(
    @{ n = 'still';        a = 'still' },
    @{ n = 'move';         a = 'move' },
    @{ n = 'move-noreproj'; a = 'move'; ini = 'debug=1' },      # negative control: ignores head motion
    @{ n = 'move-nosharp'; a = 'move'; ini = 'sharpness=0' },
    @{ n = 'still-nosharp'; a = 'still'; ini = 'sharpness=0' },
    @{ n = 'edge-high'; a = 'still'; edge = '1'; ini = "sharpness=1" }, @{ n = 'edge-low'; a = 'still'; edge = '1'; ini = "sharpness=0" },      # flicker next to window frames: the split must not be worse than the sharper one
    @{ n = 'edge-split'; a = 'still'; edge = '1'; ini = "sharpness=1`nsharpness_outside=0" }, @{ n = 'edge-split2'; a = 'still'; edge = '1'; ini = "sharpness=0`nsharpness_outside=1" },
    @{ n = 'off';          a = 'still'; ini = 'enabled=0' },     # must match no-AA exactly
    @{ n = 'toggle';       a = 'move toggle' },                  # switched off and on mid-run
    @{ n = 'auto';         a = 'move'; auto = '0.3' },           # automatic on/off comparison
    @{ n = 'fly';          a = 'fly' },                          # aircraft moving, plugin data
    @{ n = 'fly-late';     a = 'fly-late' },                     # data arrives later, camera a frame behind
    @{ n = 'fly-nohead';   a = 'fly-nohead' },                   # camera values without the head
    @{ n = 'fly-bad';      a = 'fly-bad' },                      # wrong data must be noticed and ignored
    @{ n = 'fly-noplug';   a = 'fly-noplug' },                   # negative control: stage 1 behaviour
    @{ n = 'still-menu';   a = 'still-menu' },                   # menu: off, on, sharpness 0 (must equal still-nosharp)
    @{ n = 'still-vector'; a = 'still'; vec = '1' },             # VectorXR next: same image, depth passed on
    @{ n = 'still-copy';   a = 'still'; env = '1' },             # runtime images that can't be sampled
    @{ n = 'wires';        a = 'fly'; det = '1' },               # thin wires, small text and a moving object
    @{ n = 'wires-1.2';    a = 'fly'; det = '1'; ini = 'detail=0' },   # the same, as in 1.2: must be worse
    @{ n = 'mask-still';    a = 'still'; mask = '1'; ini = 'mask=1' }, @{ n = 'mask-still-ref'; a = 'still'; mask = '2' },   # only the visible area drawn; must match its -ref there
    @{ n = 'mask-move';     a = 'move'; mask = '1'; ini = 'mask=1' }, @{ n = 'mask-move-ref'; a = 'move'; mask = '2' },
    @{ n = 'mask-fly';      a = 'fly'; mask = '1'; ini = 'mask=1' }, @{ n = 'mask-fly-ref'; a = 'fly'; mask = '2' },
    @{ n = 'mask-change';   a = 'move'; mask = '3'; ini = 'mask=1' },           # the area changes half way
    @{ n = 'picture';       a = 'still'; pic = '1'; ini = "jitter=0`nsharpness=0`nblend=1" },   # brightness and the other four against their formula
    @{ n = 'picture-two';       a = 'still'; pic = '2'; ini = "jitter=0`nsharpness=0`nblend=1" },   # separate pictures: menus show X-Plane's own colours in both areas
    @{ n = 'out';           a = 'out' }, @{ n = 'out-1.4'; a = 'out'; ini = 'outside=0' },                 # outside view, camera follows the aircraft; the second one must be worse
    @{ n = 'out-bad'; a = 'out-bad' },   # wrong camera values must be noticed: no worse than out-1.4
    @{ n = 'out-far'; a = 'out-far' }, @{ n = 'out-nohead'; a = 'out-nohead' }, @{ n = 'out-fast'; a = 'out-fast' }, @{ n = 'out-fast-1.4'; a = 'out-fast'; ini = 'outside=0' },   # far from the map centre; camera values without the head; 20 m a frame and no speed reported
    @{ n = 'out-tower';     a = 'out-tower' }, @{ n = 'out-tower-1.4'; a = 'out-tower'; ini = 'outside=0' },   # camera stands still
    @{ n = 'mask-off';      a = 'move'; mask = '1'; ini = 'mask=0' }              # negative control: must report errors, nothing is skipped
)
if ($PluginOnly) { $cases = @() }
# At normal rights (the OpenXR loader ignores layers otherwise), with the real loader and a stand-in headset. Each run has its own folder, so they run side by side.
$ld = 'C:\Program Files (x86)\Steam\steamapps\common\SteamVR\bin\win64\openxr_loader.dll'; $vj = 'C:\Program Files\VectorXR\vectorxr-layer\XR_APILAYER_DIENERTECH_VECTORXR.json'; $oj = "$root\test\order\XR_APILAYER_OFXRBridge.json"
$runs = @('none'); if (Test-Path $vj) { $runs += 'real', "off `"$vj`"" } else { 'VectorXR is not installed: its runs are skipped' }; if (Test-Path $oj) { $runs += "ofxr `"$oj`"" } else { 'no OFXR manifest in test\order: its run is skipped' }
# Something in the way at start: VR must still start. "admin" runs from here, so this window has to be an administrator's.
$blocks = @('blocked-nodll', 'blocked-baddll', 'blocked-write', 'blocked-ini'); if (([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole('Administrators')) { $blocks += 'blocked-admin' } else { 'not an administrator window: the blocked-admin run is skipped' }; $runs += $blocks
foreach ($x in $runs) {
    $w = "$root\test\plugin-$($x.Split(' ')[0])"; $b = if ($x -like 'blocked-*') { $x.Substring(8) } else { '' }; $m = if ($b) { 'none' } else { $x }; $h = "$w\XPTAA"; New-Item -ItemType Directory -Force "$h\64", "$h\taa", "$w\localdata" | Out-Null       # localdata: VectorXR's settings and logs for the test, not your own
    Remove-Item "$w\out.txt" -ErrorAction SilentlyContinue; Copy-Item "$root\test\plugintest.exe", "$root\test\XPLM_64.dll" $w -Force; Copy-Item "$root\bin\XPTAA.xpl" "$h\64\win.xpl" -Force; Copy-Item "$root\bin\taa.dll" "$h\taa" -Force; Remove-Item "$h\taa\aircraft.ini" -ErrorAction SilentlyContinue
    [regex]::Replace([IO.File]::ReadAllText("$root\bin\taa.ini"), "(?m)^sharpness = \S+", "sharpness = 0.385") -replace "(?m)^sharpness_outside = \S+", "sharpness_outside = 0.385" -replace "(?m)^debug = \S+", "debug = 3" | Set-Content "$h\taa\taa.ini" -Encoding ascii   # known starting point
    $old = $x -like 'ofxr*'; if ($old) { (Get-Content "$h\taa\taa.ini") -notmatch '^(sharpness|outside|night_outside|picture)_' | Set-Content "$h\taa\taa.ini" -Encoding ascii }      # this run starts with a settings file from 1.5.1
    "@cd /d `"$w`"", "@set NO_OUT=$(if ($old) { 1 })", "@set XR_RUNTIME_JSON=$root\test\order\runtime.json", "@set OFXR_BRIDGE_PROFILE_DIR=$root\test\order\profiles", "@set LOCALAPPDATA=$w\localdata", "@set BLOCKED=$b", "@`"$w\plugintest.exe`" `"$h`" `"$ld`" $m > out.txt 2>&1", "@echo finished >> out.txt" | Set-Content "$w\run.cmd" -Encoding ascii
    if ($b -eq 'admin') { Start-Process cmd.exe -ArgumentList '/c', "`"$w\run.cmd`"" -WindowStyle Hidden } else { explorer.exe "$w\run.cmd" }
}
$jobs = foreach ($c in $cases) {
    $d = "$root\test\$($c.n)"; New-Item -ItemType Directory -Force $d | Out-Null
    Copy-Item "$root\bin\taa.dll", "$root\test\selftest.exe" $d -Force
    Set-Content "$d\taa.ini" "$($c.ini)" -Encoding ascii
    $env:EDGE = $c.edge; $env:MASK = $c.mask; $env:PIC = $c.pic; $env:NO_SAMPLE = $c.env; $env:DETAIL = $c.det; $env:MOVER = $c.det; $env:FAKE_VECTORXR = $c.vec; $env:XPTAA_AUTOTEST = $c.auto
    Start-Process "$d\selftest.exe" -ArgumentList $c.a -WorkingDirectory $d -NoNewWindow -PassThru -RedirectStandardOutput "$d\out.txt"
}
$env:EDGE = $null; $env:MASK = $null; $env:PIC = $null; $env:NO_SAMPLE = $null; $env:DETAIL = $null; $env:MOVER = $null; $env:FAKE_VECTORXR = $null; $env:XPTAA_AUTOTEST = $null
if ($jobs) { $jobs | Wait-Process -Timeout 120 }
foreach ($c in $cases) { "{0,-15} {1}" -f $c.n, (Get-Content "$root\test\$($c.n)\out.txt" -Raw) }
foreach ($x in $runs) { $o = "$root\test\plugin-$($x.Split(' ')[0])\out.txt"; $k = 0; while ($k -lt 90 -and -not ((Test-Path $o) -and (Select-String -Path $o -Pattern "^finished" -Quiet))) { Start-Sleep 1; $k++ }; "===== plugin, $($x.Split(' ')[0])"; Get-Content $o }
if ($PluginOnly) { return }
# Full-size timing on its own, so the other cases don't distort it.
$d = "$root\test\timing"; New-Item -ItemType Directory -Force $d | Out-Null
Copy-Item "$root\bin\taa.dll", "$root\test\selftest.exe" $d -Force; Set-Content "$d\taa.ini" '' -Encoding ascii
Push-Location $d; & .\selftest.exe fly 4152 3334; Pop-Location
Get-Content "$d\taa.log" | Select-String 'STATS|GPU|skipped|WORLD' | ForEach-Object Line

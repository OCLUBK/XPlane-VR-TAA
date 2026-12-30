# Runs every headset-free scenario in parallel, each in its own folder.
$root = Split-Path $PSScriptRoot -Parent
$cases = @(
    @{ n = 'still';        a = 'still' },
    @{ n = 'move';         a = 'move' },
    @{ n = 'move-noreproj'; a = 'move'; ini = 'debug=1' },      # negative control: ignores head motion
    @{ n = 'move-nosharp'; a = 'move'; ini = 'sharpness=0' },
    @{ n = 'still-nosharp'; a = 'still'; ini = 'sharpness=0' },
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
    @{ n = 'mask-off';      a = 'move'; mask = '1'; ini = 'mask=0' }              # negative control: must report errors, nothing is skipped
)
$jobs = foreach ($c in $cases) {
    $d = "$root\test\$($c.n)"; New-Item -ItemType Directory -Force $d | Out-Null
    Copy-Item "$root\bin\taa.dll", "$root\test\selftest.exe" $d -Force
    Set-Content "$d\taa.ini" "$($c.ini)" -Encoding ascii
    $env:MASK = $c.mask; $env:PIC = $c.pic; $env:NO_SAMPLE = $c.env; $env:DETAIL = $c.det; $env:MOVER = $c.det; $env:FAKE_VECTORXR = $c.vec; $env:XPTAA_AUTOTEST = $c.auto
    Start-Process "$d\selftest.exe" -ArgumentList $c.a -WorkingDirectory $d -NoNewWindow -PassThru -RedirectStandardOutput "$d\out.txt"
}
$env:MASK = $null; $env:PIC = $null; $env:NO_SAMPLE = $null; $env:DETAIL = $null; $env:MOVER = $null; $env:FAKE_VECTORXR = $null; $env:XPTAA_AUTOTEST = $null
$jobs | Wait-Process -Timeout 120
foreach ($c in $cases) { "{0,-15} {1}" -f $c.n, (Get-Content "$root\test\$($c.n)\out.txt" -Raw) }
$h = "$root\test\XPTAA"; New-Item -ItemType Directory -Force "$h\64", "$h\taa" | Out-Null
Copy-Item "$root\bin\XPTAA.xpl" "$h\64\win.xpl" -Force; [regex]::Replace([IO.File]::ReadAllText("$root\bin\taa.ini"), "(?m)^sharpness = \S+", "sharpness = 0.385") -replace "(?m)^debug = \S+", "debug = 3" | Set-Content "$root\test\start.ini" -Encoding ascii   # known starting point
Copy-Item "$root\bin\taa.dll" "$h\taa" -Force; Copy-Item "$root\test\start.ini" "$h\taa\taa.ini" -Force
# At normal rights (the OpenXR loader ignores layers otherwise), with the real loader and a stand-in headset.
$out = "$root\test\plugintest.txt"; Remove-Item $out -ErrorAction SilentlyContinue
$ld = 'C:\Program Files (x86)\Steam\steamapps\common\SteamVR\bin\win64\openxr_loader.dll'; $vj = 'C:\Program Files\VectorXR\vectorxr-layer\XR_APILAYER_DIENERTECH_VECTORXR.json'; $oj = "$root\test\order\XR_APILAYER_OFXRBridge.json"
New-Item -ItemType Directory -Force "$root\test\localdata" | Out-Null       # VectorXR's settings and logs for the test, not your own
$runs = @('none'); if (Test-Path $vj) { $runs += 'real', "off `"$vj`"" } else { 'VectorXR is not installed: its runs are skipped' }; if (Test-Path $oj) { $runs += "ofxr `"$oj`"" } else { 'no OFXR manifest in test\order: its run is skipped' }
$cmd = @("@cd /d `"$root\test`"", "@set XR_RUNTIME_JSON=$root\test\order\runtime.json", "@set OFXR_BRIDGE_PROFILE_DIR=$root\test\order\profiles", "@set LOCALAPPDATA=$root\test\localdata")
foreach ($x in $runs) { $cmd += "@copy /y `"$root\test\start.ini`" `"$h\taa\taa.ini`" >nul", "@echo ===== $($x.Split(' ')[0]) >> `"$out`"", "@plugintest.exe `"$h`" `"$ld`" $x >> `"$out`" 2>&1" }
($cmd + "@echo finished >> `"$out`"") | Set-Content "$root\test\plugintest.cmd" -Encoding ascii
explorer.exe "$root\test\plugintest.cmd"; $k = 0; while ($k -lt 40 -and -not ((Test-Path $out) -and (Select-String -Path $out -Pattern "^finished" -Quiet))) { Start-Sleep 1; $k++ }
Get-Content $out; Get-Content "$h\taa\taa.log"
# Full-size timing on its own, so the other cases don't distort it.
$d = "$root\test\timing"; New-Item -ItemType Directory -Force $d | Out-Null
Copy-Item "$root\bin\taa.dll", "$root\test\selftest.exe" $d -Force; Set-Content "$d\taa.ini" '' -Encoding ascii
Push-Location $d; & .\selftest.exe fly 4152 3334; Pop-Location
Get-Content "$d\taa.log" | Select-String 'STATS|GPU|skipped|WORLD' | ForEach-Object Line

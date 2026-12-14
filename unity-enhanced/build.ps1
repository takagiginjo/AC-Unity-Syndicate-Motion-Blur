# Build Unity Enhanced locally or on a Windows GitHub runner.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
function Run-Checked { param([string]$Exe,[string[]]$Arguments) & $Exe @Arguments; if ($LASTEXITCODE -ne 0) { throw "$Exe exited with $LASTEXITCODE" } }
$pin = 'b4faaf6d7d5f78c4d52a65a8a75d109de862d6c6'
if (!(Test-Path upstream/.git)) {
  Run-Checked git @('init','upstream')
  Run-Checked git @('-C','upstream','remote','add','origin','https://github.com/TheWeaklessOne/ac-unity-dlss.git')
}
Run-Checked git @('-C','upstream','fetch','--depth','1','origin',$pin)
# Restore only our disposable source patch, not the user's project.
Run-Checked git @('-C','upstream','checkout','--detach','--force',$pin)
if (!(Test-Path reshade-sdk/.git)) { Run-Checked git @('clone','--depth','1','--branch','v6.8.0','https://github.com/crosire/reshade.git','reshade-sdk') }
Run-Checked git @('-C','reshade-sdk','submodule','update','--init','--depth','1','deps/imgui')
Run-Checked python @('unity-enhanced/patch.py')
$vswhere = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio/Installer/vswhere.exe'
if (!(Test-Path $vswhere)) { throw 'Install Visual Studio 2022 Build Tools with Desktop development with C++.' }
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio C++ x64 tools missing.' }
$vc = Join-Path $vs 'VC/Auxiliary/Build/vcvars64.bat'
New-Item -ItemType Directory -Force dist | Out-Null
$inc = (Resolve-Path reshade-sdk/include).Path
$imgui = (Resolve-Path reshade-sdk/deps/imgui).Path
$src = (Resolve-Path upstream/src/acu_hook.cpp).Path
$out = Join-Path (Resolve-Path dist).Path 'acu-hook.addon64'
if (Test-Path $out) { Remove-Item $out -Force }
$cmd = 'call "' + $vc + '" && cl /nologo /std:c++20 /EHsc /O2 /MD /LD /I"' + $inc + '" /I"' + $imgui + '" "' + $src + '" user32.lib d3d11.lib d3dcompiler.lib /link /OUT:"' + $out + '"'
Run-Checked cmd.exe @('/d','/c',$cmd)
if (!(Test-Path $out)) { throw 'Compiler produced no add-on.' }
Copy-Item upstream/LICENSE dist/LICENSE-upstream.txt -Force
Copy-Item unity-enhanced/README.md dist/README.md -Force
Get-ChildItem dist -File | Where-Object { $_.Extension -in '.lib','.exp' } | Remove-Item -Force
Write-Host "Built $out"

$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force build | Out-Null
function Run-Checked { param([string]$Exe,[string[]]$ArgsList) & $Exe @ArgsList; if ($LASTEXITCODE -ne 0) { throw "$Exe failed ($LASTEXITCODE)" } }
Run-Checked 'lld-link' @('/lib','/def:build/kernel32.def','/machine:x64','/out:build/kernel32.lib')
Run-Checked 'lld-link' @('/lib','/def:build/user32.def','/machine:x64','/out:build/user32.lib')
Run-Checked 'clang' @('--target=x86_64-pc-windows-msvc','-std=c11','-O2','-Wall','-Wextra','-Werror','-ffreestanding','-fno-builtin','-fno-stack-protector','-funwind-tables','-c','src/hunter.c','-o','build/hunter.obj')
Run-Checked 'lld-link' @('/dll','/entry:DllMain','/nodefaultlib','/machine:x64','/out:HPREnhancedHunter.addon64','build/hunter.obj','build/kernel32.lib','build/user32.lib')
Get-FileHash HPREnhancedHunter.addon64 -Algorithm SHA256

$log = Join-Path $PSScriptRoot 'HPR_ShaderHunter\Hunter.log'
Write-Host 'HPR Enhanced - live shader hunter log. Start the game if it is not running.'
while (!(Test-Path -LiteralPath $log)) { Start-Sleep -Milliseconds 500 }
Get-Content -LiteralPath $log -Tail 20 -Wait

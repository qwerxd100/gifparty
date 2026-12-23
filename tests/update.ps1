# The Windows updater: the installed program downloads the installer served here, installs it over itself and opens again.
param([string]$Dir, [string]$Setup)
$ErrorActionPreference = 'Stop'
$www = Join-Path $env:RUNNER_TEMP 'update'; New-Item -ItemType Directory -Force $www | Out-Null
Copy-Item $Setup $www/gifparty-setup.exe
$sum = (Get-FileHash $Setup -Algorithm SHA256).Hash.ToLower()
$asset = @{ name = 'gifparty-setup.exe'; browser_download_url = 'http://127.0.0.1:18099/gifparty-setup.exe'; digest = "sha256:$sum" }
$rsa = [Security.Cryptography.RSA]::Create(3072)
$text = [Text.Encoding]::ASCII.GetBytes("v99.0.0 gifparty-setup.exe sha256:$sum")
$sig = [Convert]::ToBase64String($rsa.SignData($text, [Security.Cryptography.HashAlgorithmName]::SHA256, [Security.Cryptography.RSASignaturePadding]::Pkcs1))
$env:GIFPARTY_UPDATE_KEY = [Convert]::ToBase64String($rsa.ExportParameters($false).Modulus)
@{ tag_name = 'v99.0.0'; body = "<!-- gifparty-setup.exe $sig -->"; assets = @($asset) } | ConvertTo-Json -Depth 4 | Set-Content -Encoding ascii $www/latest.json
$web = Start-Process python -ArgumentList '-m','http.server','18099','--bind','127.0.0.1','--directory',$www -PassThru -WindowStyle Hidden
$env:GIFPARTY_ALLOW_HTTP = '1'
$env:GIFPARTY_UPDATE_URL = 'http://127.0.0.1:18099/latest.json'
$mark = "$Dir\imageformats\qwebp.dll"
Remove-Item $mark # comes back only if the installer really ran
Start-Sleep 2
$old = Start-Process "$Dir\gifparty.exe" -ArgumentList '--update' -PassThru
$new = $null
foreach ($i in 1..60) {
  Start-Sleep 1
  $new = Get-Process gifparty -ErrorAction SilentlyContinue | Where-Object Id -ne $old.Id
  if ($new -and $old.HasExited -and (Test-Path $mark)) { break }
}
$ok = $new -and $old.HasExited -and (Test-Path $mark)
"after $i s: old one gone $($old.HasExited), installed $(Test-Path $mark), opened again $([bool]$new)"
Start-Sleep 2
Get-Process gifparty -ErrorAction SilentlyContinue | Stop-Process
Stop-Process $web
if (-not $ok) { throw 'the update did not take place' }

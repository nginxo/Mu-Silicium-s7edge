# Crea (una volta) un certificato di test e produce i cataloghi firmati per ufsexy e s7keys (out\winufs\*.cat).
# Uso: powershell -NoProfile -ExecutionPolicy Bypass -File strumenti\winsign\firma.ps1
$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$out = "$root\out\winufs"; $key = "$root\out\winsign"; New-Item -ItemType Directory -Force $key | Out-Null
$pfx = "$key\s7test.pfx"; $cer = "$key\s7test.cer"; $pw = ConvertTo-SecureString "s7test" -AsPlainText -Force
if (-not (Test-Path $pfx)) {
  $c = New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=S7 edge Test Signing" -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddYears(10) -KeyExportPolicy Exportable
  Export-PfxCertificate -Cert $c -FilePath $pfx -Password $pw | Out-Null
  Export-Certificate -Cert $c -FilePath $cer | Out-Null
  Remove-Item "Cert:\CurrentUser\My\$($c.Thumbprint)" -Force
}
$bin = "C:\Users\Public\wdk\microsoft.windows.sdk.cpp\c\bin\10.0.26100.0\x64"
foreach ($d in @(@{n="ufsexy"; inf="$root\sorgenti\winufs\ufsexy.inf"; sys="$out\ufsexy.sys"}, @{n="s7keys"; inf="$root\sorgenti\winkeys\s7keys.inf"; sys="$out\s7keys.sys"}, @{n="s7touch"; inf="$root\sorgenti\wintouch\s7touch.inf"; sys="$out\s7touch.sys"})) {
  & "$bin\signtool.exe" sign /f $pfx /p s7test /fd SHA256 $d.sys | Out-Null
  $w = "$key\$($d.n)"; Remove-Item $w -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force $w | Out-Null
  Copy-Item $d.inf "$w\$($d.n).inf"; Copy-Item $d.sys "$w\$($d.n).sys"
  $cdf = @"
[CatalogHeader]
Name=$($d.n).cat
PublicVersion=0x0000001
EncodingType=0x00010001
CATATTR1=0x10010001:OSAttr:2:10.0
[CatalogFiles]
<HASH>$($d.n).inf=$($d.n).inf
<HASH>$($d.n).sys=$($d.n).sys
"@
  Set-Content "$w\$($d.n).cdf" $cdf -Encoding ascii
  Push-Location $w; & "$bin\makecat.exe" -v "$($d.n).cdf" | Out-Null; Pop-Location
  & "$bin\signtool.exe" sign /f $pfx /p s7test /fd SHA256 "$w\$($d.n).cat" | Out-Null
  Copy-Item "$w\$($d.n).cat" "$out\$($d.n).cat" -Force
  "catalogo $($d.n).cat: $((Get-Item "$out\$($d.n).cat").Length) byte"
}
$thumb = (Get-PfxCertificate $cer).Thumbprint
Set-Content "$key\thumb.txt" $thumb -Encoding ascii
"cert $thumb"

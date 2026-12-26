<#
  Build APK PilahPintar dengan toolchain di C:\Users\<user>\fltools.

  Aplikasi hanya untuk HP Android 64-bit (arm64-v8a, ±19 MB).

  Contoh:
    .\tools\build_apk.ps1                 # mode simulasi
    .\tools\build_apk.ps1 -Firebase       # mode Firebase (butuh firebase_config.json)

  APK disimpan secara lokal di output/ dan diabaikan Git.
#>
param(
  [switch]$Firebase
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Tools = Join-Path $env:USERPROFILE 'fltools'
$Jdk = Get-ChildItem $Tools -Directory -Filter 'jdk-*' | Select-Object -First 1
if (-not $Jdk) { throw "JDK tidak ditemukan di $Tools" }

$env:JAVA_HOME = $Jdk.FullName
$env:ANDROID_HOME = Join-Path $Tools 'android-sdk'
$env:ANDROID_SDK_ROOT = $env:ANDROID_HOME
$env:GRADLE_USER_HOME = Join-Path $Tools 'gradle'
# Path TEMP Windows berbentuk pendek (LENOVO~1) membuat Java gagal membuka
# socket lokal; arahkan TEMP Java ke folder biasa.
$Tmp = Join-Path $Tools 'tmp'
New-Item -ItemType Directory -Force $Tmp | Out-Null
$env:TEMP = $Tmp
$env:TMP = $Tmp
$env:JAVA_TOOL_OPTIONS = "-Djdk.net.unixdomain.tmpdir=$Tmp -Djava.io.tmpdir=$Tmp"
$env:Path = "$($env:JAVA_HOME)\bin;$(Join-Path $Tools 'flutter\bin');$env:Path"

$buildArgs = @('build', 'apk', '--release', '--split-per-abi', '--target-platform', 'android-arm64')
$suffix = 'simulasi'
if ($Firebase) {
  $config = Join-Path $Root 'firebase_config.json'
  if (-not (Test-Path $config)) {
    throw 'firebase_config.json belum ada. Salin firebase_config.example.json lalu isi.'
  }
  $buildArgs += "--dart-define-from-file=$config"
  $suffix = 'firebase'
}

Push-Location $Root
try {
  # Java menulis info ke stderr; jangan anggap itu error PowerShell.
  $ErrorActionPreference = 'Continue'
  & flutter @buildArgs
  $exitCode = $LASTEXITCODE
  $ErrorActionPreference = 'Stop'
  if ($exitCode -ne 0) { throw "flutter build gagal ($exitCode)" }
  $version = (Select-String -Path 'pubspec.yaml' -Pattern '^version:\s*([^+\s]+)').Matches[0].Groups[1].Value
  $built = Join-Path $Root 'build\app\outputs\flutter-apk\app-arm64-v8a-release.apk'
  $out = Join-Path $Root 'output'
  New-Item -ItemType Directory -Path $out -Force | Out-Null
  $buildNumber = (Select-String -Path 'pubspec.yaml' -Pattern '^version:\s*[^+]+\+(\d+)').Matches[0].Groups[1].Value
  $target = Join-Path $out "PilahPintar-$version-build$buildNumber-$suffix-arm64.apk"
  Copy-Item -LiteralPath $built -Destination $target -Force
  Write-Host "APK lokal: $target"
} finally {
  Pop-Location
}

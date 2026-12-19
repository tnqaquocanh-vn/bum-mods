# Builds build\BumMods.exe with the newest mods inside (works without internet), then the release folder.
# First: build the mods (build.cmd in BumHub-src, VehicleHud-src, CleanView-src, ReShade-src). Pictures and icon: node make_art.js.
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
New-Item -ItemType Directory build -Force | Out-Null
node make_release.js; if ($LASTEXITCODE) { exit 1 }
$csc = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\Roslyn\csc.exe"
$fw = "$env:windir\Microsoft.NET\Framework64\v4.0.30319"
$a = '/nologo', '/noconfig', '/target:winexe', '/optimize+', '/platform:anycpu', '/langversion:latest', '/utf8output', '/codepage:65001', '/win32icon:art\icon.ico', '/win32manifest:app.manifest', '/out:build\BumMods.exe'
$a += 'mscorlib', 'System', 'System.Core', 'System.Xml', 'System.Xaml', 'System.Drawing', 'System.Windows.Forms', 'System.Web.Extensions', 'System.IO.Compression' | ForEach-Object { "/r:$fw\$_.dll" }
$a += 'WindowsBase', 'PresentationCore', 'PresentationFramework' | ForEach-Object { "/r:$fw\WPF\$_.dll" }
$a += '/res:Window.xaml,Window.xaml', '/res:art\icon.ico,icon.ico', '/res:release\catalog.json,catalog.json', '/res:art\icon.png,icon.png', '/res:art\banner.jpg,banner.jpg'
$cat = Get-Content release\catalog.json -Raw -Encoding UTF8 | ConvertFrom-Json
@($cat.packages.files) + @($cat.packages.art) | Where-Object { $_ } | ForEach-Object { $a += "/res:release\$($_.url.Replace('/', '\')),pack/$($_.sha256)" }
& $csc $a Core.cs App.cs; if ($LASTEXITCODE) { exit 1 }
node make_release.js build\BumMods.exe

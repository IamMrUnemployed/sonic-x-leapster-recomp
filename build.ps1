# Builds Sonic-X.exe from this repository and your own game files.
#   powershell -ExecutionPolicy Bypass -File build.ps1 -Rom "Sonic X (USA).bin" -Bios bios.bin
# Needs Windows, g++ (MinGW-w64) and Python with numpy in PATH. Takes a few minutes.
param([Parameter(Mandatory)][string]$Rom,[Parameter(Mandatory)][string]$Bios)
$ErrorActionPreference='Stop'
$Rom=(Resolve-Path -LiteralPath $Rom).Path; $Bios=(Resolve-Path -LiteralPath $Bios).Path
Set-Location $PSScriptRoot
function Run($exe){ & $exe @args; if($LASTEXITCODE){ throw "$exe failed" } }

# The generated code only fits these exact files
if((Get-FileHash -LiteralPath $Rom).Hash -ne '0d1cafb76139d48a9abdaa221dedac6409863140c254850cd47506157bd50d73'){ throw 'This is not the supported cartridge dump: Sonic X (USA)' }
if((Get-FileHash -LiteralPath $Bios).Hash -ne '3b4df6ca22524e67cddff6c9c53458d4bd46f963f9a6399a12bf516903560a2e'){ throw 'This is not the supported Leapster system ROM: 155-10072-a' }

# 1. Translate the ARCompact machine code to C++ (written to build\recomp\gen)
New-Item -ItemType Directory -Force build\recomp\data,build\obj | Out-Null
Copy-Item -LiteralPath $Rom 'build\Sonic X (USA).bin'; Copy-Item -LiteralPath $Bios build\recomp\data\bios.bin
Run g++ -std=c++20 -O2 -static recomp/codegen/arc_codegen.cpp recomp/decoder/arc_decoder.cpp -o build/codegen.exe
Push-Location build; try { Run .\codegen.exe } finally { Pop-Location }

# The data the translated system code runs with: our own sounds and start-up script plus its look-up tables
Run python sysdata/sysdata.py build/recomp/data/bios.bin build/sysdata.bin

# 2. Compile the generated code and the runtime, a few files at a time
Copy-Item recomp\runtime,recomp\hw build\recomp -Recurse -Force
$src=@(Get-ChildItem build\recomp\gen\*.cpp)+(Get-Item recomp\runtime\arc_cpu.cpp,recomp\hw\leapster_hw.cpp,windows\main_win32.cpp)
$jobs=[Math]::Max(1,[Math]::Min(4,[Environment]::ProcessorCount-1)); $running=@()
foreach($f in $src){
  while(@($running | Where-Object { !$_.HasExited }).Count -ge $jobs){ Start-Sleep -Milliseconds 200 }
  $opt=if($f.Name -like '*_chunk_*'){'-O1'}else{'-O3'}
  $p=Start-Process g++ "-std=c++20 $opt -Irecomp -c `"$($f.FullName.Substring($PSScriptRoot.Length+1))`" -o build/obj/$($f.BaseName).o" -NoNewWindow -PassThru
  $null=$p.Handle; $running+=$p
}
$running | ForEach-Object { $_.WaitForExit(); if($_.ExitCode){ throw 'Compiling failed' } }
'1 ICON "launcher/icon.ico"','SYSDATA 10 "build/sysdata.bin"' | Set-Content -Encoding ascii build\icon.rc
Run windres build/icon.rc build/obj/icon.o
$obj=Get-ChildItem build\obj\*.o | ForEach-Object { "build/obj/$($_.Name)" }
Run g++ @obj -static -mwindows -lwinmm -lgdi32 -o build/SonicX.exe

# 3. Pack the launcher
Add-Type -AssemblyName System.IO.Compression,System.IO.Compression.FileSystem
function Pack($zip,$files){ Remove-Item $zip -ErrorAction Ignore; $z=[IO.Compression.ZipFile]::Open("$PSScriptRoot\$zip",'Create')
  foreach($n in $files.Keys){ $null=[IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z,$files[$n],$n) }; $z.Dispose() }
Pack 'build\runtime.zip' @{'SonicX.exe'="$PSScriptRoot\build\SonicX.exe"}
Pack 'build\support.zip' @{'data/nvram.bin'="$PSScriptRoot\launcher\nvram.bin"}
Run "$env:windir\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /warn:0 /platform:x64 /target:winexe /define:LEAPSTER /r:Microsoft.CSharp.dll /r:System.IO.Compression.dll /r:System.IO.Compression.FileSystem.dll /win32icon:launcher\icon.ico "/resource:launcher\banners.png,banner" "/resource:build\runtime.zip,runtime" "/resource:build\support.zip,support" "/resource:launcher\Leapster.txt,list" /out:build\Sonic-X.exe launcher\launcher.cs
Pack 'build\Sonic-X-Launcher-v2.0-Windows-x64.zip' ([ordered]@{'Sonic-X.exe'="$PSScriptRoot\build\Sonic-X.exe";'recomplauncher.json'="$PSScriptRoot\recomplauncher.json";'LICENSE'="$PSScriptRoot\LICENSE";'BSD-3-Clause.txt'="$PSScriptRoot\BSD-3-Clause.txt"})
"Done: $PSScriptRoot\build\Sonic-X-Launcher-v2.0-Windows-x64.zip"

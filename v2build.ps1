$desktop=[Environment]::GetFolderPath("Desktop")
foreach($id in "Didj","Leapster"){
$def=$id.ToUpper()
foreach($mode in "test","release"){
$target="winexe"
$name="Sonic-$id.exe"
if($mode -eq "test"){$target="exe";$name="check$id.exe";$defs="$def,TEST"}else{$defs=$def}
$extra=if($id -eq "Leapster"){'/resource:support.zip,support'}else{'/resource:Didj/Saves/Profile.ini,seed'}
& "$env:windir\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /r:Microsoft.CSharp.dll $extra /warn:0 /platform:x64 /target:$target /define:$defs /out:$name "/win32icon:$id.ico" "/resource:Graphics/V2/banners.png,banner" "/resource:Graphics/${id}V2.zip,runtime" "/resource:$id.txt,list" /r:System.IO.Compression.dll /r:System.IO.Compression.FileSystem.dll launcher.cs
if($LASTEXITCODE){throw 'compile failed'}
}}

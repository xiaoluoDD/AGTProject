# Run with PowerShell 7 on a Qt MinGW build machine.
param(
    [Parameter(Mandatory)][string]$Qt,
    [Parameter(Mandatory)][string]$Mingw,
    [Parameter(Mandatory)][string]$MySql,
    [Parameter(Mandatory)][string]$OpenSslBin,
    [Parameter(Mandatory)][string]$Crt
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$src = (Resolve-Path "$Qt/../Src/qtbase").Path
$env:PATH = "$Qt/bin;$Mingw/bin;$env:PATH"
$build = "$root/build/DBViewer-release"
$dist = "$root/outputs/DBViewer"
$stage = "$build/stage-$([guid]::NewGuid().ToString('N'))/DBViewer"
$docs = "$stage/resources"
$licenses = "$docs/licenses"
foreach($dir in $build,$dist,$docs,$licenses,"$stage/plugins/sqldrivers","$stage/plugins/platforms","$stage/plugins/imageformats") {
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
}
Push-Location $build
try {
    qmake "$PSScriptRoot/DBViewer.pro"
    if($LASTEXITCODE) { throw 'qmake failed' }
    mingw32-make -j4
    if($LASTEXITCODE) { throw 'Build failed' }
    Copy-Item release/DBViewer.exe $stage
} finally { Pop-Location }

# Package only libraries used by the viewer. Never copy a development run directory.
foreach ($name in 'Core','Gui','Widgets','Sql') { Copy-Item "$Qt/bin/Qt6$name.dll" $stage }
foreach ($name in 'libgcc_s_seh-1','libstdc++-6','libwinpthread-1') { Copy-Item "$Mingw/bin/$name.dll" $stage }
foreach ($plugin in 'platforms/qwindows','sqldrivers/qsqlmysql','sqldrivers/qsqlite','imageformats/qico') {
    Copy-Item "$Qt/plugins/$plugin.dll" "$stage/plugins/$plugin.dll"
}
Copy-Item "$Qt/translations/qtbase_zh_CN.qm" $docs
# Use a client with native authentication built in. The MySQL 9 DLL searches
# the build machine's installation directory for that plugin.
if ((Get-Item "$MySql/lib/libmysql.dll").VersionInfo.FileMajorPart -ne 8) { throw 'Use MySQL 8 client' }
Copy-Item "$MySql/lib/libmysql.dll" $stage
foreach ($name in 'libssl-3-x64','libcrypto-3-x64') { Copy-Item "$OpenSslBin/$name.dll" $stage }
foreach ($name in 'msvcp140','vcruntime140','vcruntime140_1') { Copy-Item "$Crt/$name.dll" $stage }
Set-Content -LiteralPath "$stage/qt.conf" -Value @('[Paths]','Prefix=.','Plugins=plugins','Translations=resources') -Encoding ascii
Copy-Item "$PSScriptRoot/viewer.ico" $docs
Copy-Item "$PSScriptRoot/guide.html" "$stage/使用说明.html"
Copy-Item "$root/docs/agt-database-guide.html" $docs
$labels = [ordered]@{
    data_records='搬运明细'; model_bindings='车型绑定'; project_group_manual_counts='人工修正托数'
    assembly_plan_counters='计划累计基准'; production_instruction_server='当前生产指示'
    production_instruction_plc='当前 PLC 对比'; production_instruction_plc_pending_reports='PLC 待处理报文'
    production_instruction_errors='当前报错'; production_instruction_realtime='本班指示批次'
    production_instruction_server_history='历史生产指示'; production_instruction_plc_history='历史 PLC 对比'
    production_instruction_errors_history='历史报错'; statistics_info='便次统计'; shift_records='班次记录'
    actual_statistics_time_config='实际便次时段'; shift_config='班次设置'; connection_configs='连接与显示配置'
}
$dict = [ordered]@{}
foreach ($k in $labels.Keys) { $dict[$k] = [ordered]@{title=$labels[$k]; fields=[ordered]@{}} }
$html = Get-Content -LiteralPath "$docs/agt-database-guide.html" -Raw -Encoding utf8
$sheet = ($html.Split('id="sheet1"')[1].Split('</table>')[0])
$rows = [regex]::Matches($sheet,'<tr><td>(.*?)</td><td>(.*?)</td><td>(.*?)</td><td>(.*?)</td><td>(.*?)</td></tr>')
foreach ($r in $rows) {
    $g = $r.Groups
    $dict[$g[1].Value].fields[$g[2].Value] = @($g[3].Value,[Net.WebUtility]::HtmlDecode($g[5].Value))
}
if ($rows.Count -ne 108 -or ($dict.Values | Where-Object { !$_.fields.Count })) { throw 'Check dictionary' }
$dict | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$docs/agt.json" -Encoding utf8

Copy-Item "$MySql/LICENSE" "$licenses/MySQL.txt"
Copy-Item "$src/LICENSES/LGPL-3.0-only.txt","$src/LICENSES/GPL-3.0-only.txt","$src/LICENSES/Apache-2.0.txt" $licenses
foreach ($item in 'gcc','mingw-w64','winpthreads') { Copy-Item "$Mingw/licenses/$item" $licenses -Recurse }
$credits = qtattributionsscanner --output-format json -s "$src/src/3rdparty" | ConvertFrom-Json
if (!$credits) { throw 'Missing Qt notices' }
$notices = foreach ($c in $credits) {
    if ($c.QDocModule -notin 'qtcore','qtgui','qtwidgets','qtsql') {continue}
    "---- $($c.Name) $($c.Version) ----"
    $c.Copyright
    $c.License
    foreach ($file in $c.LicenseFile,$c.CopyrightFile) {
        if ($file -and (Test-Path -LiteralPath $file -PathType Leaf)) { Get-Content -LiteralPath $file -Raw }
    }
}
$notices | Set-Content "$licenses/Qt-third-party.txt" -Encoding utf8
$zip = "$dist/DBViewer-1.0.0-Win64.zip"
[IO.Compression.ZipFile]::CreateFromDirectory($stage,"$stage.zip",[IO.Compression.CompressionLevel]::Optimal,$true)
Copy-Item "$stage.zip" $zip -Force
Get-FileHash -LiteralPath $zip | Format-List

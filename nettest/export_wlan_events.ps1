<#
  export_wlan_events.ps1
  只读：导出本机无线网卡(WLAN-AutoConfig)事件日志，以及开机时间、系统更新、网卡电源管理等信息，
  供对照"某时刻本机Wi-Fi发生了什么"。不修改任何系统设置。
  用法：  powershell -NoProfile -ExecutionPolicy Bypass -File export_wlan_events.ps1 -Role AGT
          Role 填 AGT 或 SERVER（只用于区分输出文件名）；Since 为起始日期，默认 2026-10-20。
  输出：  脚本同目录下 export_<Role>\ 文件夹（wlan_events_<Role>.csv 和 summary_<Role>.txt）
#>
param(
    [string]$Role  = 'AGT',
    [string]$Since = '2026-10-20'
)

$ErrorActionPreference = 'Continue'
$outDir = Join-Path $PSScriptRoot ("export_" + $Role)
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$sumPath = Join-Path $outDir ("summary_" + $Role + ".txt")
$csvPath = Join-Path $outDir ("wlan_events_" + $Role + ".csv")
$sum = New-Object System.Text.StringBuilder
function Add-Line([string]$s) { [void]$sum.AppendLine($s); Write-Host $s }

Add-Line ("机器名: {0}    角色: {1}    导出时间: {2}" -f $env:COMPUTERNAME, $Role, (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
Add-Line ("起始日期: {0}" -f $Since)
Add-Line ""

# 1. 开机时间
try {
    $os = Get-CimInstance Win32_OperatingSystem
    Add-Line ("[开机时间] 最近一次开机: {0}" -f $os.LastBootUpTime)
} catch { Add-Line ("[开机时间] 读取失败: {0}" -f $_.Exception.Message) }
Add-Line ""

# 2. WLAN 事件日志：范围 + 导出
$logName = 'Microsoft-Windows-WLAN-AutoConfig/Operational'
try {
    $oldest = Get-WinEvent -LogName $logName -MaxEvents 1 -Oldest -ErrorAction Stop
    $newest = Get-WinEvent -LogName $logName -MaxEvents 1 -ErrorAction Stop
    Add-Line ("[WLAN日志] 最早记录: {0}" -f $oldest.TimeCreated)
    Add-Line ("[WLAN日志] 最新记录: {0}" -f $newest.TimeCreated)
    $sinceDt = [datetime]::Parse($Since)
    if ($oldest.TimeCreated -gt $sinceDt) {
        Add-Line ("[WLAN日志] 注意：最早记录晚于起始日期 {0}，更早的记录已被覆盖，拿不到。" -f $Since)
    }
    $evts = Get-WinEvent -LogName $logName -ErrorAction Stop | Where-Object { $_.TimeCreated -gt $sinceDt }
    $evts | Select-Object TimeCreated, Id, LevelDisplayName, Message |
        Export-Csv -Path $csvPath -NoTypeInformation -Encoding UTF8
    Add-Line ("[WLAN日志] 已导出 {0} 条到: {1}" -f @($evts).Count, $csvPath)
    Add-Line "[WLAN日志] 事件ID统计(前10):"
    $evts | Group-Object Id | Sort-Object Count -Descending | Select-Object -First 10 |
        ForEach-Object { Add-Line ("    ID {0}: {1} 条" -f $_.Name, $_.Count) }
} catch {
    Add-Line ("[WLAN日志] 读取失败(可能没有无线网卡或日志未启用): {0}" -f $_.Exception.Message)
}
Add-Line ""

# 3. 无线网卡电源管理
try {
    $nics = Get-NetAdapter -Physical | Where-Object { $_.PhysicalMediaType -match '802.11|Native' -or $_.InterfaceDescription -match 'Wireless|Wi-?Fi|WLAN' }
    foreach ($n in $nics) {
        Add-Line ("[网卡] {0} | {1} | 状态={2} | 速率={3}" -f $n.Name, $n.InterfaceDescription, $n.Status, $n.LinkSpeed)
        try {
            $pm = Get-NetAdapterPowerManagement -Name $n.Name -ErrorAction Stop
            Add-Line ("    允许计算机关闭此设备以节约电源(AllowComputerToTurnOffDevice): {0}" -f $pm.AllowComputerToTurnOffDevice)
        } catch { Add-Line ("    电源管理读取失败: {0}" -f $_.Exception.Message) }
    }
} catch { Add-Line ("[网卡] 读取失败: {0}" -f $_.Exception.Message) }
Add-Line ""

# 4. 最近的系统更新 / 驱动安装
try {
    Add-Line "[系统更新] 最近 10 条补丁:"
    Get-HotFix | Sort-Object InstalledOn -Descending | Select-Object -First 10 |
        ForEach-Object { Add-Line ("    {0}  {1}" -f $_.InstalledOn, $_.HotFixID) }
} catch { Add-Line ("[系统更新] 读取失败: {0}" -f $_.Exception.Message) }
try {
    Add-Line ("[系统更新] Windows Update 客户端事件(自 {0}):" -f $Since)
    $wu = Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = 'Microsoft-Windows-WindowsUpdateClient'; StartTime = [datetime]::Parse($Since) } -ErrorAction SilentlyContinue
    if ($wu) { $wu | Select-Object -First 20 | ForEach-Object { Add-Line ("    {0}  ID={1}  {2}" -f $_.TimeCreated, $_.Id, (($_.Message -split "`r?`n")[0])) } }
    else { Add-Line "    (无)" }
} catch { Add-Line ("[系统更新] 事件读取失败: {0}" -f $_.Exception.Message) }

[System.IO.File]::WriteAllText($sumPath, $sum.ToString(), (New-Object System.Text.UTF8Encoding($true)))
Write-Host ""
Write-Host ("完成。请把整个文件夹发给我: {0}" -f $outDir)

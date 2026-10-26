<#
  wifimon.ps1 —— 工控机无线信号 + 链路监视脚本（只读，不改任何设置，不影响生产）
  每秒记录：Wi-Fi 信号强度、接入点(BSSID)、信道、速率、到网关/到对端的 ping 结果。
  输出两个文件（在 -LogDir 下）：
    wifimon_<机器名>_<时间>.csv  每秒一行，便于用 Excel 画图
    wifimon_<机器名>_<时间>.log  事件日志（漫游、信号突降、丢包开始/恢复、每分钟统计）

  用法（在 AGT 机器上；对端填服务端）：
    powershell -ExecutionPolicy Bypass -File wifimon.ps1 -Target 172.29.229.241
  用法（在服务端机器上；对端填 AGT）：
    powershell -ExecutionPolicy Bypass -File wifimon.ps1 -Target 172.29.229.239
  参数：
    -Minutes 0      运行分钟数，0 = 一直运行，Ctrl+C 结束
    -Gateway x.x.x.x 手动指定网关(自动识别失败时用)
    -LogDir wifimon_logs
#>
param(
    [string]$Target = "172.29.229.241",
    [double]$Minutes = 0,
    [string]$Gateway = "",
    [string]$LogDir = ".\wifimon_logs"
)

$ErrorActionPreference = 'SilentlyContinue'
# 注意：不要修改 [Console]::OutputEncoding，否则 netsh 的中文输出会被错误解码

New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$base  = Join-Path $LogDir ("wifimon_{0}_{1}" -f $env:COMPUTERNAME, $stamp)
$utf8  = New-Object System.Text.UTF8Encoding($true)
$logW  = New-Object System.IO.StreamWriter(($base + ".log"), $true, $utf8); $logW.AutoFlush = $true
$csvW  = New-Object System.IO.StreamWriter(($base + ".csv"), $true, $utf8); $csvW.AutoFlush = $true

function Log([string]$tag, [string]$msg) {
    $line = "[{0}] [{1}] {2}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss.fff'), $tag.PadRight(8), $msg
    $logW.WriteLine($line)
    Write-Host $line
}

# ---- 解析 netsh wlan show interfaces（中英文系统都支持）
function Get-WifiInfo {
    # netsh 输出的代码页与中英文系统不同，键名可能乱码；这里主要按"值的形态"识别，键名仅作辅助
    $raw = netsh wlan show interfaces 2>&1
    $list = @(); $cur = $null; $hist = @()
    foreach ($ln in $raw) {
        $t = "$ln"
        if ($t -notmatch '^\s*(.+?)\s*[:：]\s*(.*)$') { continue }
        $k = $Matches[1].Trim(); $v = $Matches[2].Trim()
        $hist += $v
        if ($v -match '^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-') {          # GUID 行 = 新网卡开始
            if ($cur) { $list += $cur }
            $nm = ''; if ($hist.Count -ge 3) { $nm = $hist[$hist.Count - 3] }
            $cur = @{ name = $nm; macs = 0; nums = @() }
            continue
        }
        if (-not $cur) { continue }
        if     ($k -eq 'SSID')                                   { $cur.ssid = $v }
        elseif ($v -match '^([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}$') { $cur.macs++; if ($cur.macs -ge 2) { $cur.bssid = $v } }
        elseif ($v -match '^\d+\s*%$')                           { $cur.signal = [int]($v -replace '[^0-9]', '') }
        elseif ($v -match '^802\.11')                            { $cur.radio = $v }
        elseif ($v -match '^\d+(\.\d+)?$')                       { $cur.nums += $v }
        elseif ($k -match '^(State|状)' )                        { $cur.state = $v }
    }
    if ($cur) { $list += $cur }
    foreach ($c in $list) {
        # 数值行顺序：信道、接收速率、传输速率（信号为带%的行已单独识别）
        if ($c.nums.Count -ge 3) { $c.channel = $c.nums[0]; $c.rx = $c.nums[1]; $c.tx = $c.nums[2] }
        elseif ($c.nums.Count -eq 1) { $c.channel = $c.nums[0] }
        if (-not $c.state) { $c.state = $(if ($c.ssid) { 'connected' } else { 'disconnected' }) }
    }
    $conn = $list | Where-Object { $_.ssid } | Select-Object -First 1
    if (-not $conn) { $conn = $list | Select-Object -First 1 }
    return $conn
}
# ---- 启动信息
Log 'MAIN' ("wifimon 启动：机器={0}，对端={1}，运行={2}" -f $env:COMPUTERNAME, $Target, $(if ($Minutes -gt 0) { "$Minutes 分钟" } else { "不限(Ctrl+C 结束)" }))
Log 'MAIN' ("日志：{0}.log / {0}.csv" -f $base)
$ads = Get-NetAdapter | Where-Object { $_.Status -eq 'Up' }
foreach ($a in $ads) { Log 'NIC' ("{0} | {1} | 类型={2} | 速率={3}" -f $a.Name, $a.InterfaceDescription, $a.PhysicalMediaType, $a.LinkSpeed) }
$ipc = Get-NetIPAddress -AddressFamily IPv4 | Where-Object { $_.IPAddress -notlike '169.254*' -and $_.IPAddress -ne '127.0.0.1' }
foreach ($i in $ipc) { Log 'IP' ("{0}  接口={1}" -f $i.IPAddress, $i.InterfaceAlias) }

# ---- 找网关：到对端所走接口上的默认网关
if (-not $Gateway) {
    $fr = Find-NetRoute -RemoteIPAddress $Target | Where-Object { $_.InterfaceIndex } | Select-Object -First 1
    if ($fr) {
        $gw = Get-NetRoute -DestinationPrefix '0.0.0.0/0' -InterfaceIndex $fr.InterfaceIndex | Sort-Object RouteMetric | Select-Object -First 1
        if ($gw -and $gw.NextHop -and $gw.NextHop -ne '0.0.0.0') { $Gateway = $gw.NextHop }
        Log 'ROUTE' ("到 {0} 走接口索引 {1}，网关={2}" -f $Target, $fr.InterfaceIndex, $(if ($Gateway) { $Gateway } else { "(无，可能同网段直连)" }))
    }
}

$csvW.WriteLine("time,state,ssid,bssid,signal_pct,approx_dbm,channel,radio,rx_mbps,tx_mbps,gw_ok,gw_ms,target_ok,target_ms")

$pingT = New-Object System.Net.NetworkInformation.Ping
$pingG = New-Object System.Net.NetworkInformation.Ping
$end = if ($Minutes -gt 0) { (Get-Date).AddMinutes($Minutes) } else { [DateTime]::MaxValue }

# 统计/状态
$lastBssid = $null; $lastSig = $null
$tLoss = 0; $gLoss = 0   # 当前连续丢失
$mSig = New-Object System.Collections.Generic.List[int]; $mBssidChg = 0
$mT = 0; $mTlost = 0; $mG = 0; $mGlost = 0; $mTmax = 0; $mGmax = 0
$tickMin = Get-Date
$noWifiWarned = $false

try {
    while ((Get-Date) -lt $end) {
        $t0 = Get-Date
        $w = Get-WifiInfo
        # 异步同时 ping 网关和对端
        $tt = $pingT.SendPingAsync($Target, 1000)
        $tg = $null
        if ($Gateway) { $tg = $pingG.SendPingAsync($Gateway, 1000) }
        try { if ($tg) { [void][System.Threading.Tasks.Task]::WaitAll(@($tt, $tg)) } else { [void]$tt.Wait() } } catch {}
        $tOk = $false; $tMs = 0; $gOk = $false; $gMs = 0
        if ($tt.Status -eq 'RanToCompletion' -and $tt.Result.Status -eq 'Success') { $tOk = $true; $tMs = [int]$tt.Result.RoundtripTime }
        if ($tg -and $tg.Status -eq 'RanToCompletion' -and $tg.Result.Status -eq 'Success') { $gOk = $true; $gMs = [int]$tg.Result.RoundtripTime }

        $sig = $null; $dbm = ''
        if ($w -and $w.signal -ne $null) { $sig = [int]$w.signal; $dbm = [math]::Round($sig / 2 - 100) }
        elseif (-not $noWifiWarned) { $noWifiWarned = $true; Log 'WARN' "未读到无线网卡信息（可能没有无线网卡或 WLAN 服务未启动），仅记录 ping" }

        $csvW.WriteLine(("{0},{1},{2},{3},{4},{5},{6},{7},{8},{9},{10},{11},{12},{13}" -f `
            (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $w.state, $w.ssid, $w.bssid, $sig, $dbm, $w.channel, $w.radio, $w.rx, $w.tx, `
            [int]$gOk, $gMs, [int]$tOk, $tMs))

        # ---- 事件：漫游 / 信号突降
        if ($w -and $w.bssid) {
            if ($lastBssid -and $w.bssid -ne $lastBssid) {
                $mBssidChg++
                Log 'ROAM' ("接入点切换：{0} -> {1}（SSID={2} 信号={3}%）" -f $lastBssid, $w.bssid, $w.ssid, $sig)
            }
            $lastBssid = $w.bssid
        }
        if ($sig -ne $null) {
            $mSig.Add($sig)
            if ($lastSig -ne $null -and ($lastSig - $sig) -ge 20) { Log 'SIGNAL' ("信号突降：{0}% -> {1}%（约 {2} dBm）" -f $lastSig, $sig, $dbm) }
            $lastSig = $sig
        }
        if ($w -and $w.state -and $w.state -notmatch 'connected|已连接') { Log 'STATE' ("无线状态异常：{0}" -f $w.state) }

        # ---- 事件：丢包开始/恢复
        $mT++; if ($tOk) { if ($tMs -gt $mTmax) { $mTmax = $tMs } } else { $mTlost++ }
        if ($tOk) { if ($tLoss -ge 1) { Log 'TARGET' ("恢复：此前连续丢失 {0} 次" -f $tLoss) }; $tLoss = 0; if ($tMs -ge 200) { Log 'TARGET' ("延迟高：{0} ms（信号 {1}%）" -f $tMs, $sig) } }
        else { $tLoss++; if ($tLoss -eq 1 -or $tLoss % 10 -eq 0) { Log 'TARGET' ("丢失 连续第 {0} 次（信号 {1}%）" -f $tLoss, $sig) } }
        if ($Gateway) {
            $mG++; if ($gOk) { if ($gMs -gt $mGmax) { $mGmax = $gMs } } else { $mGlost++ }
            if ($gOk) { if ($gLoss -ge 1) { Log 'GATEWAY' ("恢复：此前连续丢失 {0} 次" -f $gLoss) }; $gLoss = 0; if ($gMs -ge 200) { Log 'GATEWAY' ("延迟高：{0} ms" -f $gMs) } }
            else { $gLoss++; if ($gLoss -eq 1 -or $gLoss % 10 -eq 0) { Log 'GATEWAY' ("丢失 连续第 {0} 次（信号 {1}%）" -f $gLoss, $sig) } }
        }

        # ---- 每分钟统计
        if (((Get-Date) - $tickMin).TotalSeconds -ge 60) {
            $avg = if ($mSig.Count) { [math]::Round(($mSig | Measure-Object -Average).Average) } else { '-' }
            $mn  = if ($mSig.Count) { ($mSig | Measure-Object -Minimum).Minimum } else { '-' }
            Log 'MINUTE' ("信号 平均={0}% 最低={1}% | 接入点切换={2}次 | 对端 丢包={3}/{4} 最大RTT={5}ms | 网关 {6}" -f `
                $avg, $mn, $mBssidChg, $mTlost, $mT, $mTmax, $(if ($Gateway) { "丢包={0}/{1} 最大RTT={2}ms" -f $mGlost, $mG, $mGmax } else { "未检测" }))
            $mSig.Clear(); $mBssidChg = 0; $mT = 0; $mTlost = 0; $mG = 0; $mGlost = 0; $mTmax = 0; $mGmax = 0
            $tickMin = Get-Date
        }

        $sleep = 1000 - [int]((Get-Date) - $t0).TotalMilliseconds
        if ($sleep -gt 0) { Start-Sleep -Milliseconds $sleep }
    }
}
finally {
    Log 'MAIN' "wifimon 结束"
    $logW.Close(); $csvW.Close()
}

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[Windows.Forms.Application]::EnableVisualStyles()

$form = New-Object Windows.Forms.Form
$form.Text = 'W5500 固件升级与遥测'
$form.StartPosition = 'CenterScreen'
$form.ClientSize = [Drawing.Size]::new(720, 772)
$form.MinimumSize = $form.Size
$form.Font = [Drawing.Font]::new('Microsoft YaHei UI', 10)

function Add-Control($type, $text, $x, $y, $width, $height) {
    $control = New-Object "Windows.Forms.$type"
    $control.Text = $text
    $control.SetBounds($x, $y, $width, $height)
    $form.Controls.Add($control)
    return $control
}

$null = Add-Control Label '板端 IP' 18 20 84 28
$ip = Add-Control TextBox '192.168.1.50' 106 17 210 28
$null = Add-Control Label 'TCP' 330 20 44 28
$port = Add-Control NumericUpDown '' 378 17 86 28
$port.Minimum = 1
$port.Maximum = 65535
$port.Value = 5001
$query = Add-Control Button '查询设备' 576 15 126 32
$query.Anchor = 'Top, Right'
$device = Add-Control Label '设备型号：—    运行版本：—    状态：—' 18 59 686 28
$device.Anchor = 'Top, Left, Right'
$device.AutoEllipsis = $true

$null = Add-Control Label '固件镜像' 18 101 84 28
$image = Add-Control TextBox '' 106 98 456 28
$image.Anchor = 'Top, Left, Right'
$browse = Add-Control Button '选择文件…' 576 96 126 32
$browse.Anchor = 'Top, Right'
$versionLabel = Add-Control Label '构建版本' 18 141 84 28
$version = Add-Control TextBox '' 106 138 210 28
$version.MaxLength = 16
$exportHex = Add-Control Button 'HEX 转 BIN…' 336 136 132 34
$useOtaBin = Add-Control Button '使用 OTA BIN' 474 136 96 34
$upload = Add-Control Button '开始升级' 576 136 126 34
$upload.Anchor = 'Top, Right'
$upload.FlatStyle = 'System'
$upload.Enabled = $false

$imageHint = Add-Control Label '可点击「使用 OTA BIN」选择工程的 SRAM 版固件。' 18 174 684 20
$imageHint.Anchor = 'Top, Left, Right'
$imageHint.AutoEllipsis = $true
$progress = Add-Control ProgressBar '' 18 197 684 17
$progress.Anchor = 'Top, Left, Right'
$status = Add-Control Label '就绪' 18 221 684 25
$status.Anchor = 'Top, Left, Right'
$status.AutoEllipsis = $true
$telemetryTitle = Add-Control Label '实时遥测 · UDP 5002' 18 251 420 25
$listen = Add-Control Button '重新监听' 576 248 126 31
$listen.Anchor = 'Top, Right'
$temperature = Add-Control Label '温度：— °C' 18 294 324 27
$busVoltage = Add-Control Label '母线电压：— V' 365 294 337 27
$currentA = Add-Control Label '电机 A 相电流：—' 18 328 684 25
$currentB = Add-Control Label '电机 B 相电流：—' 18 354 684 25
$speed = Add-Control Label '霍尔测速：—    MT6816 转速：—' 18 380 684 25
$null = Add-Control Label '霍尔目标转速' 18 410 114 25
$hallTarget = Add-Control NumericUpDown '' 134 407 144 28
$hallTarget.AccessibleName = '霍尔目标转速 (RPM)'
$null = Add-Control Label 'RPM' 284 410 50 25
$null = Add-Control Label 'SPI 目标转速' 365 410 114 25
$spiTarget = Add-Control NumericUpDown '' 481 407 144 28
$spiTarget.AccessibleName = 'SPI MT6816 目标转速 (RPM)'
$null = Add-Control Label 'RPM' 631 410 50 25
foreach ($targetInput in @($hallTarget, $spiTarget)) {
    $targetInput.Minimum = [int]::MinValue
    $targetInput.Maximum = [int]::MaxValue
    $targetInput.DecimalPlaces = 1
}
$null = Add-Control Label '目标转速仅在本窗口内保留。' 18 439 684 23
$udpStatus = Add-Control Label '正在启动 UDP 监听…' 18 469 684 25
$udpStatus.Anchor = 'Top, Left, Right'
$udpStatus.AutoEllipsis = $true

$tabs = Add-Control TabControl '' 18 505 684 247
$tabs.Anchor = 'Top, Bottom, Left, Right'
$logTab = New-Object Windows.Forms.TabPage('升级日志')
$channelsTab = New-Object Windows.Forms.TabPage('UDP 全部通道')
$firmwareTab = New-Object Windows.Forms.TabPage('固件版本与 OTA 标志')
$tabs.TabPages.AddRange(@($logTab, $channelsTab, $firmwareTab))
$log = New-Object Windows.Forms.TextBox
$log.Multiline = $true
$log.ReadOnly = $true
$log.ScrollBars = 'Vertical'
$log.Dock = 'Fill'
$logTab.Controls.Add($log)

$firmwareActions = New-Object Windows.Forms.FlowLayoutPanel
$firmwareActions.Dock = 'Top'
$firmwareActions.Height = 72
$firmwareTab.Controls.Add($firmwareActions)
$refreshSlots = New-Object Windows.Forms.Button
$refreshSlots.Text = '刷新固件槽'
$refreshSlots.AutoSize = $true
$rollback = New-Object Windows.Forms.Button
$rollback.Text = '回滚到选中版本'
$rollback.AutoSize = $true
$abort = New-Object Windows.Forms.Button
$abort.Text = '取消待激活下载'
$abort.AutoSize = $true
$restoreBoot = New-Object Windows.Forms.Button
$restoreBoot.Text = '通过 J-Link 恢复 Bootloader'
$restoreBoot.AutoSize = $true
$provisionBoard = New-Object Windows.Forms.Button
$provisionBoard.Text = '新板首次安装 OTA'
$provisionBoard.AutoSize = $true
$firmwareActions.Controls.AddRange(@($refreshSlots, $rollback, $abort, $restoreBoot, $provisionBoard))
$firmwareActions.SetFlowBreak($abort, $true)
$otaFlags = New-Object Windows.Forms.Label
$otaFlags.Dock = 'Bottom'
$otaFlags.Height = 54
$otaFlags.Text = '点击刷新查看设备中的十个固件槽和 OTA 标志'
$firmwareTab.Controls.Add($otaFlags)
$slots = New-Object Windows.Forms.ListView
$slots.View = 'Details'
$slots.FullRowSelect = $true
$slots.MultiSelect = $false
$slots.Dock = 'Fill'
[void]$slots.Columns.Add('槽', 60)
[void]$slots.Columns.Add('版本', 185)
[void]$slots.Columns.Add('字节数', 95)
[void]$slots.Columns.Add('标志', 285)
$firmwareTab.Controls.Add($slots)
$slots.BringToFront()

$channels = New-Object Windows.Forms.ListView
$channels.View = 'Details'
$channels.FullRowSelect = $true
$channels.Dock = 'Fill'
[void]$channels.Columns.Add('通道', 72)
[void]$channels.Columns.Add('信号', 325)
[void]$channels.Columns.Add('UDP 原始值', 150)
$channelsTab.Controls.Add($channels)
# 旧版 47 列数据仍可接收，只显示共同的 I0～I40。
$channelNames = @(
    'IAA ADC', 'IBA ADC', 'ICA ADC', '保留', 'IAB ADC', 'IBB ADC', 'ICB ADC', '保留',
    '温度 ADC', '母线电压 ADC', '电机 B A 相 (A)', '电机 B B 相 (A)', '电机 B C 相 (A)', '温度 (°C)',
    '电机 A 霍尔 A', '电机 A 霍尔 B', '电机 A 霍尔 C', '保留',
    '保留', '保留', '保留', '保留', '保留', '保留',
    '保留', '保留', '电机 A A 相 (A)', '电机 A B 相 (A)', '电机 A C 相 (A)',
    '保留', '保留', '保留',
    '外部霍尔 U', '外部霍尔 V', '外部霍尔 W', '外部霍尔转速 (RPM)',
    'MT6816 原始角度', 'MT6816 机械角度 (°)', 'MT6816 弱磁标志', 'MT6816 机械转速 (RPM)', '保留'
)
for ($i = 0; $i -lt $channelNames.Count; ++$i) {
    $channel = $channels.Items.Add(('I{0}' -f $i))
    [void]$channel.SubItems.Add($channelNames[$i])
    [void]$channel.SubItems.Add('—')
}

# 对应 3.3 V ADC 参考和 90 kΩ / 10 kΩ 母线分压。
$busFullScale = 3.3 * (1 + 90000.0 / 10000.0)
$udpPort = 5002
$script:udp = $null
$script:lastTelemetry = $null
$telemetryClock = [Diagnostics.Stopwatch]::StartNew()
$telemetryTimer = New-Object Windows.Forms.Timer
$telemetryTimer.Interval = 100

function Reset-Telemetry {
    $script:lastTelemetry = $null
    $temperature.Text = '温度：— °C'
    $busVoltage.Text = '母线电压：— V'
    $currentA.Text = '电机 A 相电流：—'
    $currentB.Text = '电机 B 相电流：—'
    $speed.Text = '霍尔测速：—    MT6816 转速：—'
    foreach ($channel in $channels.Items) { $channel.SubItems[2].Text = '—' }
    if ($script:udp) { $udpStatus.Text = "等待 $($ip.Text.Trim()) 的 UDP 遥测…" }
}

function Start-Telemetry {
    $telemetryTimer.Stop()
    if ($script:udp) { $script:udp.Dispose() }
    $script:udp = $null
    Reset-Telemetry
    $socket = [Net.Sockets.UdpClient]::new()
    try {
        $socket.ExclusiveAddressUse = $true
        $socket.Client.Bind([Net.IPEndPoint]::new([Net.IPAddress]::Any, $udpPort))
        $socket.Client.Blocking = $false
        $script:udp = $socket
        $udpStatus.Text = "等待 $($ip.Text.Trim()) 的 UDP 遥测…"
        $telemetryTimer.Start()
    } catch {
        $socket.Dispose()
        $udpStatus.Text = "无法监听 UDP $udpPort；如 VOFA+ 正在接收，请先停止接收再重新监听"
        Add-Log $_.Exception.Message
    }
}

function Format-TelemetryValue([string]$value) {
    if ($value -eq 'nan') { return '—' }
    return $value
}

function Show-Telemetry([string[]]$values) {
    $temperature.Text = '温度：{0} °C' -f (Format-TelemetryValue $values[13])
    $adc = [uint16]0
    if ([uint16]::TryParse($values[9], [ref]$adc)) {
        $busVoltage.Text = '母线电压：{0:F2} V（ADC {1}）' -f ($adc * $busFullScale / 65535), $adc
    } else {
        $busVoltage.Text = '母线电压：— V'
    }
    $currentA.Text = '电机 A 相电流：{0} / {1} / {2} A' -f
        (Format-TelemetryValue $values[26]), (Format-TelemetryValue $values[27]), (Format-TelemetryValue $values[28])
    $currentB.Text = '电机 B 相电流：{0} / {1} / {2} A' -f
        (Format-TelemetryValue $values[10]), (Format-TelemetryValue $values[11]), (Format-TelemetryValue $values[12])
    $speed.Text = '霍尔测速：{0} RPM    MT6816 转速：{1} RPM' -f
        (Format-TelemetryValue $values[35]), (Format-TelemetryValue $values[39])
    $channels.BeginUpdate()
    for ($i = 0; $i -lt $channelNames.Count; ++$i) {
        $channels.Items[$i].SubItems[2].Text = $values[$i]
    }
    $channels.EndUpdate()
    $script:lastTelemetry = $telemetryClock.ElapsedMilliseconds
    $udpStatus.Text = "接收中 · $($ip.Text.Trim()) · $(Get-Date -Format 'HH:mm:ss.fff')"
}

$telemetryTimer.Add_Tick({
    # 只刷新最新的合法采样，避免 100 Hz 遥测堆积成界面刷新队列。
    $latest = $null
    $badFrame = $false
    $peer = [Net.IPEndPoint]::new([Net.IPAddress]::Any, 0)
    $board = $null
    if (-not [Net.IPAddress]::TryParse($ip.Text.Trim(), [ref]$board)) { return }
    for ($packet = 0; $packet -lt 128 -and $script:udp.Client.Poll(0, [Net.Sockets.SelectMode]::SelectRead); ++$packet) {
        try { $bytes = $script:udp.Receive([ref]$peer) }
        catch { break }
        if (-not $peer.Address.Equals($board)) { continue }
        $line = [Text.Encoding]::ASCII.GetString($bytes).Trim()
        $values = $line.Split(',')
        if ($values.Count -in @($channelNames.Count, 47) -and
            $line -match '^(?:nan|[+-]?\d+(?:\.\d+)?)(?:,(?:nan|[+-]?\d+(?:\.\d+)?))*$') {
            $latest = $values
        } else {
            $badFrame = $true
        }
    }
    if ($latest) {
        Show-Telemetry $latest
    } elseif ($null -ne $script:lastTelemetry -and
              ($telemetryClock.ElapsedMilliseconds - $script:lastTelemetry) -gt 2000) {
        $udpStatus.Text = '遥测已超时，显示上次收到的数值'
    } elseif ($badFrame -and $null -eq $script:lastTelemetry) {
        $udpStatus.Text = "收到不匹配的 UDP 报文，预期为 $($channelNames.Count) 或 47 列 FireWater"
    }
})

$form.Add_Shown({ Start-Telemetry })
$listen.Add_Click({ Start-Telemetry })
$ip.Add_TextChanged({ Reset-Telemetry })

$openFile = New-Object Windows.Forms.OpenFileDialog
$openFile.Title = '选择用于 OTA 的固件镜像'
$openFile.Filter = '固件镜像 (*.bin)|*.bin'
$openFile.CheckFileExists = $true
$defaultOtaBin = Join-Path (Split-Path -Parent $PSScriptRoot) 'build\ota_app\ota_app.bin'
$defaultBootHex = Join-Path (Split-Path -Parent $PSScriptRoot) 'build\bootloader\bootloader.hex'
$otaDirectory = Split-Path -Parent $defaultOtaBin
if (Test-Path -LiteralPath $otaDirectory -PathType Container) { $openFile.InitialDirectory = $otaDirectory }
$script:otaImageReady = $false
$browse.Add_Click({
    if ($openFile.ShowDialog($form) -eq [Windows.Forms.DialogResult]::OK) {
        $image.Text = $openFile.FileName
    }
})

function Update-ImageSelection {
    $script:otaImageReady = $false
    $upload.Enabled = $false
    $versionLabel.Text = '构建版本'
    $version.ReadOnly = $false
    $version.Clear()
    $imageHint.Text = '请选择用于 OTA 的 SRAM 版 ota_app.bin。'
    if ([string]::IsNullOrWhiteSpace($image.Text) -or
        [IO.Path]::GetExtension($image.Text) -ine '.bin' -or
        -not (Test-Path -LiteralPath $image.Text -PathType Leaf)) { return }
    $file = Get-Item -LiteralPath $image.Text
    $metadataPath = $image.Text + '.version.json'
    if (Test-Path -LiteralPath $metadataPath -PathType Leaf) {
        try {
            $metadata = Get-Content -LiteralPath $metadataPath -Raw -Encoding UTF8 | ConvertFrom-Json -ErrorAction Stop
            if ($metadata.version -match '^\d{4}-\d{2}-\d{2} \d{2}:\d{2}$') {
                $version.Text = $metadata.version
                $version.ReadOnly = $true
                if ($metadata.source -eq 'hex_mtime') { $versionLabel.Text = 'HEX 版本' }
            }
        } catch {
            Add-Log '无法读取 BIN 配套的构建版本记录'
        }
    }
    if (-not $version.Text) {
        $versionLabel.Text = '文件版本'
        $version.Text = $file.LastWriteTimeUtc.AddHours(8).ToString('yyyy-MM-dd HH:mm',
            [Globalization.CultureInfo]::InvariantCulture)
    }
    $imageHint.Text = '启动向量与 SRAM 应用不匹配，请使用 OTA BIN。'
    try {
        $stream = $file.OpenRead()
        try {
            $vector = New-Object byte[] 8
            if ($stream.Read($vector, 0, $vector.Length) -eq $vector.Length) {
                $stack = [BitConverter]::ToUInt32($vector, 0)
                $reset = [BitConverter]::ToUInt32($vector, 4)
                if ($reset -ge 0x08000000 -and $reset -lt 0x08020000) {
                    $imageHint.Text = '这是片内 Flash 固件，请点击「使用 OTA BIN」。'
                } elseif ($file.Length -le 0x40000 -and ($stack -band 7) -eq 0 -and
                    $stack -gt 0x24040000 -and $stack -le 0x24060000 -and ($reset -band 1) -eq 1 -and
                    $reset -ge 0x24000001 -and $reset -le (0x24000000 + $file.Length)) {
                    $script:otaImageReady = $true
                    $upload.Enabled = $null -eq $script:job
                    $imageHint.Text = 'SRAM 启动向量匹配，可通过 OTA 上传。'
                }
            }
        } finally {
            $stream.Dispose()
        }
    } catch {
        $imageHint.Text = '无法读取固件文件'
    }
}

$image.Add_TextChanged({ Update-ImageSelection })
$useOtaBin.Add_Click({
    if (-not (Test-Path -LiteralPath $defaultOtaBin -PathType Leaf)) {
        $imageHint.Text = '未找到 build\ota_app\ota_app.bin，请先构建 OTA 固件。'
        return
    }
    if ($image.Text -eq $defaultOtaBin) { Update-ImageSelection }
    else { $image.Text = $defaultOtaBin }
})

$openHex = New-Object Windows.Forms.OpenFileDialog
$openHex.Title = '选择要转换的 Intel HEX 固件'
$openHex.Filter = 'Intel HEX 固件 (*.hex)|*.hex'
$openHex.CheckFileExists = $true
$buildOutput = Join-Path (Split-Path -Parent $PSScriptRoot) 'build\double_ffoc'
if (Test-Path -LiteralPath $buildOutput -PathType Container) { $openHex.InitialDirectory = $buildOutput }
$saveBin = New-Object Windows.Forms.SaveFileDialog
$saveBin.Title = '保存转换后的 BIN'
$saveBin.Filter = 'BIN 固件 (*.bin)|*.bin'
$saveBin.DefaultExt = 'bin'
$saveBin.AddExtension = $true
$saveBin.OverwritePrompt = $true

function Add-Log([string]$message) {
    $log.AppendText(('{0:HH:mm:ss}  {1}' -f (Get-Date), $message) + [Environment]::NewLine)
}

function Set-Busy([bool]$busy) {
    foreach ($control in @($ip, $port, $query, $image, $browse, $version, $useOtaBin, $exportHex,
                           $refreshSlots, $rollback, $abort, $restoreBoot, $provisionBoard, $slots)) {
        $control.Enabled = -not $busy
    }
    $upload.Enabled = -not $busy -and $script:otaImageReady
}

# Windows PowerShell 5.1 的 ProcessStartInfo 需要用一个字符串传递参数。
# 对双引号及其前面的反斜杠做转义，保留路径中的空格和特殊字符。
function Quote-ProcessArgument([string]$value) {
    return '"' + (($value -replace '(\*)"', '$1$1\"') -replace '(\+)$', '$1$1') + '"'
}

$timer = New-Object Windows.Forms.Timer
$timer.Interval = 50
$script:job = $null

function Start-Ota([string]$action) {
    if ($null -ne $script:job) { return }
    $address = $null
    if (-not [Net.IPAddress]::TryParse($ip.Text.Trim(), [ref]$address)) {
        $status.Text = '请输入有效的板端 IP 地址'
        return
    }
    $arguments = @('-B', (Join-Path $PSScriptRoot 'ota_upload.py'), '--json',
                   '--ip', $address.ToString(), '--port', [string][int]$port.Value, $action)
    if ($action -eq 'upload') {
        if (-not $script:otaImageReady) {
            $status.Text = $imageHint.Text
            return
        }
        if ($version.Text -notmatch '^\d{4}-\d{2}-\d{2} \d{2}:\d{2}$') {
            $status.Text = '请选择带构建版本的 BIN，或输入 YYYY-MM-DD HH:mm'
            return
        }
        $arguments += @((Resolve-Path -LiteralPath $image.Text).ProviderPath, '--version', $version.Text)
    } elseif ($action -eq 'rollback') {
        if ($slots.SelectedItems.Count -ne 1 -or
            -not ($slots.SelectedItems[0].Tag.flags -band 1) -or
            ($slots.SelectedItems[0].Tag.flags -band 34)) {
            $otaFlags.Text = '请选择一个已保存且当前未运行的版本'
            return
        }
        $arguments += [string]$slots.SelectedItems[0].Tag.slot
    } elseif ($action -eq 'list') {
        $slots.Items.Clear()
        $otaFlags.Text = '正在读取固件槽和 OTA 状态…'
    }

    Start-PythonAction $action $arguments ('正在连接 {0}:{1}…' -f $address, [int]$port.Value)
}

function Start-HexExport([string]$source, [string]$destination, [bool]$overwrite) {
    $arguments = @('-B', (Join-Path $PSScriptRoot 'hex_to_bin.py'), '--json', $source, $destination)
    if ($overwrite) { $arguments += '--overwrite' }
    $tabs.SelectedTab = $logTab
    Start-PythonAction 'convert' $arguments '正在导出 BIN…'
}

function Start-BoardFlash([switch]$FirstInstall) {
    if ($null -ne $script:job) { return }
    $address = $null
    if (-not [Net.IPAddress]::TryParse($ip.Text.Trim(), [ref]$address) -or
        $address.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork) {
        $status.Text = '请输入用于复位后验证的板端 IPv4 地址'
        return
    }
    $jlink = Join-Path $env:USERPROFILE '.eide\tools\jlink\JLink.exe'
    if (-not (Test-Path -LiteralPath $jlink -PathType Leaf)) {
        $installed = Get-Command JLink.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        $jlink = if ($installed) { $installed.Source } else { Join-Path $env:ProgramFiles 'SEGGER\JLink\JLink.exe' }
    }
    if (-not (Test-Path -LiteralPath $jlink -PathType Leaf)) {
        $status.Text = '未找到 J-Link Commander，请安装 EIDE 的 J-Link 工具或将 JLink.exe 加入 PATH'
        return
    }
    if (-not (Test-Path -LiteralPath $defaultBootHex -PathType Leaf)) {
        $status.Text = '未找到 build\bootloader\bootloader.hex，请先运行 OTA 构建'
        return
    }

    $target = '{0}:{1}' -f $address, [int]$port.Value
    $arguments = @('-B')
    if ($FirstInstall) {
        $build = Join-Path (Split-Path -Parent $PSScriptRoot) 'build'
        foreach ($artifact in @('provision\provision.hex', 'provision\provision.axf', 'ota_app\ota_app.slot')) {
            if (-not (Test-Path -LiteralPath (Join-Path $build $artifact) -PathType Leaf)) {
                $status.Text = "未找到 build\$artifact，请先运行 tools\build_bootloader.ps1"
                return
            }
        }
        $server = Join-Path (Split-Path -Parent $jlink) 'JLinkGDBServerCL.exe'
        $gdb = Join-Path $env:USERPROFILE '.eide\tools\gcc_arm\bin\arm-none-eabi-gdb.exe'
        if (-not (Test-Path -LiteralPath $gdb -PathType Leaf)) {
            $installedGdb = Get-Command arm-none-eabi-gdb.exe -CommandType Application -ErrorAction SilentlyContinue |
                Select-Object -First 1
            if ($installedGdb) { $gdb = $installedGdb.Source }
        }
        if (-not (Test-Path -LiteralPath $server -PathType Leaf) -or
            -not (Test-Path -LiteralPath $gdb -PathType Leaf)) {
            $status.Text = '新板安装需要 J-Link GDB Server 和 ARM GDB，请检查 EIDE 工具安装'
            return
        }
        $action = 'provision-board'
        $title = '新板首次安装 OTA'
        $confirmation = "请确认这是待初始化的新板。上位机将备份片内 Flash，写入外部固件槽 0，再覆盖片内程序并查询 $target。"
        $arguments += @((Join-Path $PSScriptRoot 'provision_ota_board.py'), $jlink, $server, $gdb, $build)
    } else {
        $action = 'restore-boot'
        $title = '恢复 Bootloader'
        $confirmation = "将覆盖 SWD 所连接板卡的片内程序，并在复位后查询 $target。"
        $arguments += @((Join-Path $PSScriptRoot 'restore_bootloader.py'), $jlink, $defaultBootHex)
    }
    $confirmation += "`r`n`r`n请确认电机已停机、IDE 调试已退出，电脑上只连接了目标板的 J-Link，网线已接好。"
    if ([Windows.Forms.MessageBox]::Show($form, $confirmation, $title, 'YesNo', 'Warning', 'Button2') -ne
        [Windows.Forms.DialogResult]::Yes) { return }

    $slots.Items.Clear()
    $otaFlags.Text = '恢复后点击刷新查看固件槽和 OTA 标志'
    $tabs.SelectedTab = $logTab
    $arguments += @($address.ToString(), [string][int]$port.Value)
    Start-PythonAction $action $arguments "正在通过 J-Link 执行$title…"
}

function Start-PythonAction([string]$action, [string[]]$arguments, [string]$description) {
    if ($null -ne $script:job) { return }
    $start = New-Object Diagnostics.ProcessStartInfo
    $start.FileName = Join-Path $env:USERPROFILE '.eide\bin\python36\python3.exe'
    if (-not (Test-Path -LiteralPath $start.FileName -PathType Leaf)) {
        $launcher = Get-Command py.exe -ErrorAction SilentlyContinue
        if ($launcher) {
            $start.FileName = $launcher.Source
            $arguments = @('-3') + $arguments
        } else {
            $start.FileName = 'python.exe'
        }
    }
    $start.Arguments = ($arguments | ForEach-Object { Quote-ProcessArgument $_ }) -join ' '
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $start.StandardOutputEncoding = [Text.Encoding]::UTF8
    $start.StandardErrorEncoding = [Text.Encoding]::UTF8
    $start.EnvironmentVariables['PYTHONIOENCODING'] = 'utf-8'

    try {
        $process = [Diagnostics.Process]::Start($start)
        $script:job = @{
            Process = $process
            Output = $process.StandardOutput.ReadLineAsync()
            ErrorOutput = $process.StandardError.ReadLineAsync()
            Action = $action
            ErrorText = ''
        }
    } catch {
        $status.Text = '无法启动 Python 工具'
        Add-Log $_.Exception.Message
        return
    }
    if ($action -ne 'convert') {
        $progress.Value = 0
        $device.Text = '设备型号：—    运行版本：—    状态：—'
    }
    $status.Text = $description
    Add-Log $description
    Set-Busy $true
    $timer.Start()
}

function Show-WorkerEvent([string]$line) {
    try {
        $event = ConvertFrom-Json -InputObject $line -ErrorAction Stop
    } catch {
        Add-Log $line
        return
    }
    switch ($event.event) {
        'progress' {
            $percent = [int][Math]::Floor(100 * $event.confirmed / $event.total)
            $progress.Value = $percent
            $status.Text = '已确认写入 {0:N0} / {1:N0} 字节 ({2}%)' -f $event.confirmed, $event.total, $percent
        }
        'device' {
            $device.Text = '设备型号：{0}    运行版本：{1}    状态：{2}' -f $event.model, $event.version, $event.state
            Add-Log $device.Text
        }
        'message' {
            $status.Text = $event.text
            Add-Log $event.text
        }
        'error' {
            $script:job.ErrorText = $event.text
            Add-Log $event.text
        }
        'slot' {
            $item = $slots.Items.Add([string]$event.slot)
            $item.Tag = $event
            [void]$item.SubItems.Add($event.version)
            [void]$item.SubItems.Add([string]$event.size)
            $labels = @()
            if ($event.flags -band 1) { $labels += '已校验保存' }
            if ($event.flags -band 2) { $labels += '运行中' }
            if ($event.flags -band 4) { $labels += '上一版' }
            if ($event.flags -band 8) { $labels += '候选' }
            if ($event.flags -band 16) { $labels += '曾启动失败' }
            [void]$item.SubItems.Add(($labels -join ' / '))
        }
        'flags' {
            $phases = @('已确认', '待激活', '准备复位', '试运行', '已回滚')
            $reasons = @('—', '看门狗复位', '试运行未确认', '镜像损坏')
            $previous = if ($event.previous -eq 254) { '原始恢复镜像' } elseif ($event.previous -eq 255) { '—' } else { $event.previous }
            $candidate = if ($event.candidate -eq 255) { '—' } else { $event.candidate }
            $health = @()
            if ($event.flags -band 1) { $health += 'IWDG 开启' }
            if ($event.flags -band 4) { $health += '下载中' }
            if ($event.flags -band 8) { $health += '镜像校验通过' }
            if ($event.flags -band 16) { $health += '等待复位' }
            if ($event.flags -band 32) { $health += 'ADC 正常' }
            if ($event.flags -band 64) { $health += 'W5500 就绪' }
            if ($event.flags -band 128) { $health += '正在替换历史槽' }
            $otaFlags.Text = "状态：{0} · 当前槽 {1} · 上一版 {2} · 候选槽 {3} · 原因 {4}`r`n{5} · 复位标志 0x{6:X8} · 已写 {7}/{8}" -f
                $phases[$event.phase], $event.active, $previous, $candidate, $reasons[$event.reason],
                ($health -join ' / '), [long]$event.reset, $event.offset, $event.total
        }
    }
}

$timer.Add_Tick({
    $job = $script:job
    foreach ($stream in @('Output', 'ErrorOutput')) {
        for ($i = 0; $i -lt 256 -and $null -ne $job[$stream] -and $job[$stream].IsCompleted; ++$i) {
            $line = $job[$stream].Result
            if ($null -eq $line) {
                $job[$stream] = $null
                break
            }
            if ($stream -eq 'Output') {
                Show-WorkerEvent $line
                $job.Output = $job.Process.StandardOutput.ReadLineAsync()
            } else {
                Add-Log $line
                $job.ErrorOutput = $job.Process.StandardError.ReadLineAsync()
            }
        }
    }
    if ($job.Process.HasExited -and $null -eq $job.Output -and $null -eq $job.ErrorOutput) {
        $timer.Stop()
        if ($job.Process.ExitCode -ne 0) {
            $status.Text = if ($job.ErrorText) { $job.ErrorText } else { '操作失败，详情见日志' }
        } elseif ($job.Action -eq 'info') {
            $status.Text = '查询完成'
        } elseif ($job.Action -in @('upload', 'rollback')) {
            $progress.Value = 100
            $status.Text = '已确认运行目标镜像'
        } elseif ($job.Action -in @('restore-boot', 'provision-board')) {
            $progress.Value = 100
        } elseif ($job.Action -eq 'list') {
            $status.Text = '固件槽和 OTA 状态已更新'
        } elseif ($job.Action -eq 'abort') {
            $status.Text = '下载已取消'
        } else {
            $status.Text = 'BIN 已导出，原始起始地址见日志'
            Add-Log '格式转换保留原程序的链接地址。导出的文件须与板端引导程序的加载地址匹配。'
        }
        $job.Process.Dispose()
        $script:job = $null
        Set-Busy $false
        if ($job.Action -in @('upload', 'rollback', 'abort') -and $tabs.SelectedTab -eq $firmwareTab) {
            Start-Ota 'list'
        }
    }
})

$query.Add_Click({ Start-Ota 'info' })
$upload.Add_Click({ Start-Ota 'upload' })
$refreshSlots.Add_Click({ Start-Ota 'list' })
$rollback.Add_Click({ Start-Ota 'rollback' })
$abort.Add_Click({ Start-Ota 'abort' })
$restoreBoot.Add_Click({ Start-BoardFlash })
$provisionBoard.Add_Click({ Start-BoardFlash -FirstInstall })
$exportHex.Add_Click({
    if ($openHex.ShowDialog($form) -ne [Windows.Forms.DialogResult]::OK) { return }
    $saveBin.InitialDirectory = [IO.Path]::GetDirectoryName($openHex.FileName)
    $saveBin.FileName = [IO.Path]::GetFileNameWithoutExtension($openHex.FileName) + '.bin'
    if ($saveBin.ShowDialog($form) -eq [Windows.Forms.DialogResult]::OK) {
        $overwrite = Test-Path -LiteralPath $saveBin.FileName -PathType Leaf
        Start-HexExport $openHex.FileName $saveBin.FileName $overwrite
    }
})
$form.Add_FormClosing({
    param($sender, $eventArgs)
    if ($null -ne $script:job -and $script:job.Action -in @('restore-boot', 'provision-board')) {
        $eventArgs.Cancel = $true
        Add-Log '请等待 J-Link 操作结束后再关闭窗口。'
    }
})
$form.Add_FormClosed({
    $telemetryTimer.Stop()
    if ($script:udp) { $script:udp.Dispose() }
    $telemetryTimer.Dispose()
    $timer.Stop()
    if ($null -ne $script:job) {
        try {
            if (-not $script:job.Process.HasExited) { $script:job.Process.Kill() }
        } catch [InvalidOperationException] {
            # 进程可能在关闭窗口时自行结束。
        } finally {
            $script:job.Process.Dispose()
        }
    }
    $timer.Dispose()
    $openFile.Dispose()
    $openHex.Dispose()
    $saveBin.Dispose()
})
[void]$form.ShowDialog()
$form.Dispose()

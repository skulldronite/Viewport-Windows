# Repeatable on-screen load for measuring the Viewport stream.
# Maximized, topmost, DPI-aware WPF window animating at ~60 updates/s. Closes after -Seconds,
# on a click or on Esc. Writes start time and achieved update rate to load-status.txt.
# Run: powershell -NoProfile -STA -File load.ps1 [-Seconds 90]
param([int]$Seconds = 90)

$ErrorActionPreference = 'Stop'
$status = Join-Path $PSScriptRoot 'load-status.txt'

Add-Type -Namespace Load -Name Native -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(System.IntPtr c);
'@
[void][Load.Native]::SetProcessDpiAwarenessContext([IntPtr](-4))  # per monitor v2
Add-Type -AssemblyName PresentationFramework, PresentationCore, WindowsBase

[xml]$xaml = @'
<Window xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
        xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
        Title="Viewport load" WindowStyle="None" ResizeMode="NoResize"
        WindowState="Maximized" Topmost="True" UseLayoutRounding="True">
  <Grid>
    <Grid.Background>
      <LinearGradientBrush x:Name="Gradient" StartPoint="0,0" EndPoint="1,1">
        <GradientStop Offset="0" Color="#102060"/>
        <GradientStop x:Name="Mid" Offset="0.5" Color="#20A090"/>
        <GradientStop Offset="1" Color="#F0A030"/>
      </LinearGradientBrush>
    </Grid.Background>
    <Grid.ColumnDefinitions>
      <ColumnDefinition Width="3*"/>
      <ColumnDefinition Width="2*"/>
    </Grid.ColumnDefinitions>
    <Border Grid.Column="0" Margin="40" Background="White" ClipToBounds="True">
      <Canvas ClipToBounds="True">
        <TextBlock x:Name="Text" FontFamily="Segoe UI" FontSize="11" Foreground="Black"
                   TextOptions.TextFormattingMode="Display">
          <TextBlock.RenderTransform><TranslateTransform x:Name="Scroll" X="12"/></TextBlock.RenderTransform>
        </TextBlock>
      </Canvas>
    </Border>
    <Canvas x:Name="Overlay" Grid.ColumnSpan="2">
      <Rectangle x:Name="Block" Width="180" Height="180" Fill="#E02050" Stroke="White" StrokeThickness="4"/>
      <TextBlock x:Name="Counter" Canvas.Right="30" Canvas.Top="20" FontFamily="Consolas"
                 FontSize="36" Foreground="White"/>
    </Canvas>
  </Grid>
</Window>
'@
$window = [Windows.Markup.XamlReader]::Load((New-Object Xml.XmlNodeReader $xaml))
$gradient = $window.FindName('Gradient'); $mid = $window.FindName('Mid')
$text = $window.FindName('Text'); $scroll = $window.FindName('Scroll')
$overlay = $window.FindName('Overlay'); $block = $window.FindName('Block')
$counter = $window.FindName('Counter')

# Fixed seed so every run shows the same text. 120 lines repeat; three copies cover the panel.
$random = New-Object Random 1234
$words = 'viewport latency frame encoder packet desktop capture cursor stream bitrate window pixel network keyframe quick brown fox 0123456789 {}[]()<>;:=+-'.Split(' ')
$lines = 1..120 | ForEach-Object {
    $line = ('{0:D3} ' -f $_) + ((1..28 | ForEach-Object { $words[$random.Next($words.Count)] }) -join ' ')
    $line
}
$page = ($lines -join "`n") + "`n"
$text.Text = $page * 3

$script:frames = 0
$script:next = 0.0
$clock = New-Object Diagnostics.Stopwatch

$render = [EventHandler] {
    $t = $clock.Elapsed.TotalSeconds
    if ($t -ge $Seconds) { $window.Close(); return }
    if ($t -lt $script:next) { return }
    $script:next += 1.0 / 60
    if ($script:next -lt $t) { $script:next = $t }
    $script:frames++

    $pageHeight = $text.ActualHeight / 3
    if ($pageHeight -gt 0) { $scroll.Y = -(($t * 120) % $pageHeight) }

    $a = $t * 0.8
    $gradient.StartPoint = New-Object Windows.Point((0.5 + 0.5 * [Math]::Cos($a)), (0.5 + 0.5 * [Math]::Sin($a)))
    $gradient.EndPoint = New-Object Windows.Point((0.5 - 0.5 * [Math]::Cos($a)), (0.5 - 0.5 * [Math]::Sin($a)))
    $mid.Offset = 0.5 + 0.3 * [Math]::Sin($t * 1.7)

    $w = [Math]::Max(1, $overlay.ActualWidth - $block.Width)
    $h = [Math]::Max(1, $overlay.ActualHeight - $block.Height)
    $x = ($t * 520) % (2 * $w); if ($x -gt $w) { $x = 2 * $w - $x }
    $y = ($t * 340) % (2 * $h); if ($y -gt $h) { $y = 2 * $h - $y }
    [Windows.Controls.Canvas]::SetLeft($block, $x)
    [Windows.Controls.Canvas]::SetTop($block, $y)
    $counter.Text = '{0:000.00} s  #{1}' -f $t, $script:frames
}

$window.Add_ContentRendered({
    $window.Activate() | Out-Null
    $clock.Start()
    "started $(Get-Date -Format 'HH:mm:ss')" | Set-Content $status
    [Windows.Media.CompositionTarget]::add_Rendering($render)
})
$window.Add_MouseDown({ $window.Close() })
$window.Add_KeyDown({ if ($_.Key -eq 'Escape') { $window.Close() } })
$window.Add_Closed({
    [Windows.Media.CompositionTarget]::remove_Rendering($render)
    $elapsed = $clock.Elapsed.TotalSeconds
    "ended $(Get-Date -Format 'HH:mm:ss') after $([Math]::Round($elapsed, 1)) s, $($script:frames) updates, $([Math]::Round($script:frames / [Math]::Max($elapsed, 0.001), 1))/s" |
        Add-Content $status
})
[void]$window.ShowDialog()

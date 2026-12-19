param([string]$Out = 'C:\Users\Public\aero_live_110.png')
Add-Type -AssemblyName System.Drawing
$tmp = [System.IO.Path]::ChangeExtension($Out, '.tmp.png')
$b = New-Object System.Drawing.Bitmap 1280,800
$g = [System.Drawing.Graphics]::FromImage($b)
$g.CopyFromScreen(0,0,0,0,$b.Size)
$g.Dispose()
$b.Save($tmp, [System.Drawing.Imaging.ImageFormat]::Png)
$b.Dispose()
Move-Item -Force -LiteralPath $tmp -Destination $Out
Write-Output "shot saved $Out"

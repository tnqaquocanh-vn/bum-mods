# Draws icon.png (left half: dark corners and yellow, right half: clear); then: node ..\VehicleHud-src\make_icon.js .
Add-Type -AssemblyName System.Drawing
$b=New-Object Drawing.Bitmap 256,256; $g=[Drawing.Graphics]::FromImage($b); $g.SmoothingMode='AntiAlias'
function Round($x,$y,$w,$h,$r){$p=New-Object Drawing.Drawing2D.GraphicsPath;$d=2*$r;$p.AddArc($x,$y,$d,$d,180,90);$p.AddArc($x+$w-$d,$y,$d,$d,270,90);$p.AddArc($x+$w-$d,$y+$h-$d,$d,$d,0,90);$p.AddArc($x,$y+$h-$d,$d,$d,90,90);$p.CloseFigure();$p}
function Half($x,$w,$top,$bottom,$sun,$hill,$near){
  $g.SetClip((Round 8 8 240 240 52)); $g.SetClip((New-Object Drawing.Rectangle $x,0,$w,256),'Intersect')
  $g.FillRectangle((New-Object Drawing.Drawing2D.LinearGradientBrush (New-Object Drawing.Point 0,0),(New-Object Drawing.Point 0,256),$top,$bottom),0,0,256,256)
  $g.FillEllipse((New-Object Drawing.SolidBrush $sun),88,58,80,80)
  $g.FillPolygon((New-Object Drawing.SolidBrush $hill),[Drawing.Point[]]@('0,190','70,112','128,172','182,120','256,196','256,256','0,256'))
  $g.FillPolygon((New-Object Drawing.SolidBrush $near),[Drawing.Point[]]@('0,212','128,186','256,214','256,256','0,256')) }
$c={param($r,$q,$s)[Drawing.Color]::FromArgb($r,$q,$s)}
Half 0 128 (&$c 92 74 34) (&$c 150 116 52) (&$c 190 150 66) (&$c 70 56 28) (&$c 42 34 18)
Half 128 128 (&$c 38 132 230) (&$c 150 214 250) (&$c 255 246 214) (&$c 34 126 112) (&$c 20 84 78)
$g.ResetClip(); $g.FillRectangle([Drawing.Brushes]::White,124,8,8,240)
$b.Save("$PSScriptRoot\icon.png")

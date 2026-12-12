$ErrorActionPreference = "Continue"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;using System.Runtime.InteropServices;
public class GNX{
[DllImport("user32.dll")]public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out RECT r);
[DllImport("user32.dll")]public static extern bool PrintWindow(IntPtr h,IntPtr hdc,uint f);
[StructLayout(LayoutKind.Sequential)]public struct RECT{public int L,T,R,B;}}
"@
[GNX]::SetProcessDPIAware() | Out-Null
$d = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
$p = Get-Process ClamAVGuard-x64 -ErrorAction SilentlyContinue | Where-Object MainWindowHandle -ne 0 | Select-Object -First 1
if (-not $p) { "no window"; exit 1 }
$h = $p.MainWindowHandle
$wr = New-Object GNX+RECT
[void][GNX]::GetWindowRect($h, [ref]$wr)
$ww = $wr.R - $wr.L
$wh = $wr.B - $wr.T
"window=${ww}x${wh} at $($wr.L),$($wr.T)"
$bmp = New-Object System.Drawing.Bitmap $ww, $wh
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[void][GNX]::PrintWindow($h, $hdc, 0)
$g.ReleaseHdc($hdc)
$g.Dispose()
$bmp.Save("$d\z201-x64-main.png")
$bmp.Dispose()
"saved z201-x64-main.png"

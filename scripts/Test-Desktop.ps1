param([Parameter(Mandatory)][string]$Exe,[string]$Evidence,[string]$Pdf,[switch]$CheckSupport)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class ErpUi {
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h,uint msg,IntPtr w,IntPtr l);
 [DllImport("user32.dll",EntryPoint="SendMessageW",CharSet=CharSet.Unicode)] public static extern IntPtr SetText(IntPtr h,uint msg,IntPtr w,string text);
 [DllImport("user32.dll",EntryPoint="GetWindowLongW")] public static extern int GetWindowLong(IntPtr h,int index);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h,IntPtr dc,uint flags);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out Rect rect);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h,StringBuilder b,int cap);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h,StringBuilder b,int cap);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
 [DllImport("user32.dll")] public static extern bool EnumWindows(Callback f,IntPtr data);
 public delegate bool Callback(IntPtr h,IntPtr data);
 public static IntPtr Find(uint id,string cls){
  IntPtr found=IntPtr.Zero;
  EnumWindows(delegate(IntPtr h,IntPtr d){uint pid;GetWindowThreadProcessId(h,out pid);if(pid!=id)return true;
   var b=new StringBuilder(150);GetClassName(h,b,150);if(b.ToString()!=cls)return true;found=h;return false;},IntPtr.Zero);
  return found;
 }
 public struct Rect {public int Left,Top,Right,Bottom;}
}
'@
function AppWindow([string]$Class) {
    for($i=0;$i -lt 80;$i++){
        $handle=[ErpUi]::Find($proc.Id,$Class)
        if($handle -ne [IntPtr]::Zero -and [ErpUi]::IsWindowVisible($handle)){return $handle}
        if($proc.HasExited){throw "Process exited $($proc.ExitCode)"}
        Start-Sleep -Milliseconds 120
    }
    throw "Missing window $Class"
}
function Item($h,[int]$id) {
    $child=[ErpUi]::GetDlgItem($h,$id)
    if($child -eq [IntPtr]::Zero){throw "Missing control $id"}
    $child
}
function Msg($h,$message,$w,$l) {[ErpUi]::SendMessage($h,[uint32]$message,[IntPtr]$w,[IntPtr]$l).ToInt64()}
function Cmd($h,$id) { $null=Msg $h 273 $id 0 }
function Fill($h,$id,[string]$v){$null=[ErpUi]::SetText((Item $h $id),12,[IntPtr]::Zero,$v)}
function Check($ok,$name){if(!$ok){throw $name};Write-Output "PASS $name"}
function State($h){(Msg (Item $h 14) 4100 0 0)}
function Capture($h,$name){
    if(!$Evidence){return}
    [ErpUi+Rect]$rect=New-Object ErpUi+Rect
    $null=[ErpUi]::GetWindowRect($h,[ref]$rect)
    $bitmap=New-Object Drawing.Bitmap ($rect.Right-$rect.Left),($rect.Bottom-$rect.Top)
    $graphics=[Drawing.Graphics]::FromImage($bitmap)
    try{
        $dc=$graphics.GetHdc()
        try{if(![ErpUi]::PrintWindow($h,$dc,2)){throw 'Window capture failed'}}finally{$graphics.ReleaseHdc($dc)}
        # PrintWindow returns a mirrored bitmap for a WS_EX_LAYOUTRTL window.
        if (([ErpUi]::GetWindowLong($h,-20) -band 0x400000) -ne 0) { $bitmap.RotateFlip([Drawing.RotateFlipType]::RotateNoneFlipX) }
        $bitmap.Save((Join-Path $Evidence $name),[Drawing.Imaging.ImageFormat]::Png)
    }finally{$graphics.Dispose();$bitmap.Dispose()}
}
if($Evidence){$null=New-Item -ItemType Directory -Force $Evidence}
$testDir=Join-Path ([IO.Path]::GetTempPath()) ('nativeerp-ui-'+[Guid]::NewGuid())
$null=New-Item -ItemType Directory $testDir
$oldWorkspace=$env:NATIVE_ERP_WORKSPACE
try{
    $env:NATIVE_ERP_WORKSPACE=$testDir
    $proc=Start-Process -FilePath $Exe -PassThru
    $h=AppWindow 'NativeERP.Main'
    Check ((State $h) -eq 0) 'empty start'
    Capture $h 'desktop-ar.png'
    Cmd $h 32
    $h=AppWindow 'NativeERP.Main'
    $caption=New-Object Text.StringBuilder 130
    $null=[ErpUi]::GetWindowText($h,$caption,130)
    Check ($caption.ToString().Contains('Company records')) 'English layout'
    Capture $h 'desktop-en.png'
    Fill $h 40 'UI-TEST'
    Fill $h 41 'Acceptance workspace'
    Cmd $h 20
    Check ((Msg (Item $h 11) 326 0 0) -eq 1) 'create company'
    Fill $h 40 'CT-UI'
    Fill $h 41 'Network service'
    Fill $h 43 '2500'
    Cmd $h 20
    Check ((State $h) -eq 1) 'contract visible'
    if($CheckSupport){
        $existing=@(Get-Process -Name QuickAssist -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Id)
        Cmd $h 31
        $supportWindow=$null
        for($i=0;$i -lt 80 -and !$supportWindow;$i++){
            $supportWindow=Get-Process -Name QuickAssist -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
            if(!$supportWindow){Start-Sleep -Milliseconds 200}
        }
        Check ($null -ne $supportWindow) 'Quick Assist window open'
    }
    Fill $h 12 'missing search value'
    Start-Sleep -Milliseconds 450
    Check ((State $h) -eq 0) 'search excludes'
    Fill $h 12 'service'
    Start-Sleep -Milliseconds 450
    Check ((State $h) -eq 1) 'search includes'
    if($CheckSupport){
        $supportWindow.Refresh()
        Check (!$supportWindow.HasExited -and $supportWindow.MainWindowHandle -ne 0 -and (State $h) -eq 1) 'ERP search while Quick Assist is open'
        if($existing -notcontains $supportWindow.Id){$null=$supportWindow.CloseMainWindow()}
    }
    Cmd $h 36
    $rdp=AppWindow 'NativeERP.RDP'
    Check ((Item $rdp 101) -ne [IntPtr]::Zero) 'RDP endpoint form'
    $null=Msg $rdp 16 0 0
    Cmd $h 33
    $image=AppWindow 'NativeERP.Image'
    Check ((Item $image 8) -ne [IntPtr]::Zero) 'image processing window'
    $null=Msg $image 16 0 0
    Cmd $h 30
    $reader=AppWindow 'NativeERP.PDF'
    Check ((Item $reader 23) -ne [IntPtr]::Zero) 'PDF inspector window'
    $null=Msg $reader 16 0 0
    $null=Msg $h 16 0 0
    if(!$proc.WaitForExit(5000)){throw 'Window failed to close'}
    $proc=if($Pdf){Start-Process -FilePath $Exe -ArgumentList ('"'+$Pdf+'"') -PassThru}else{Start-Process -FilePath $Exe -PassThru}
    $h=AppWindow 'NativeERP.Main'
    Check ((State $h) -eq 1) 'contract persists after restart'
    if($Pdf){
        $reader=AppWindow 'NativeERP.PDF'
        Check ((Msg (Item $reader 23) 4100 0 0) -gt 0) 'real PDF page has selectable objects'
        Capture $reader 'pdf-inspector.png'
        $null=Msg $reader 16 0 0
    }
    $null=Msg $h 16 0 0
    Check ($proc.WaitForExit(5000) -and $proc.ExitCode -eq 0) 'clean exit'
} finally {
    if($proc -and !$proc.HasExited){$proc.Kill();$proc.WaitForExit()}
    $env:NATIVE_ERP_WORKSPACE=$oldWorkspace
    Remove-Item -LiteralPath $testDir -Recurse -Force
}

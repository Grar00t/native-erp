param([Parameter(Mandatory)][string]$Exe,[string]$Evidence,[string]$Pdf,[switch]$CheckSupport)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\FileHash.ps1"
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class ErpUi {
 [DllImport("user32.dll",EntryPoint="SendMessageW",CharSet=CharSet.Unicode)] public static extern IntPtr ReadText(IntPtr h,uint msg,IntPtr capacity,StringBuilder text);
 [DllImport("user32.dll",EntryPoint="PostMessageW")] public static extern bool Post(IntPtr h,uint msg,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h,uint msg,IntPtr w,IntPtr l);
 [DllImport("user32.dll",EntryPoint="SendMessageW",CharSet=CharSet.Unicode)] public static extern IntPtr SetText(IntPtr h,uint msg,IntPtr w,string text);
 [DllImport("user32.dll",EntryPoint="GetWindowLongW")] public static extern int GetWindowLong(IntPtr h,int index);
 [DllImport("user32.dll")] public static extern bool RedrawWindow(IntPtr h,IntPtr rect,IntPtr region,uint flags);
 [DllImport("dwmapi.dll")] public static extern int DwmFlush();
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h,IntPtr dc,uint flags);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out Rect rect);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h,StringBuilder b,int cap);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h,StringBuilder b,int cap);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
 [DllImport("user32.dll")] public static extern bool EnumWindows(Callback f,IntPtr data);
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h,Callback f,IntPtr data);
 public delegate bool Callback(IntPtr h,IntPtr data);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern uint WaitForSingleObject(IntPtr handle,uint timeout);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern bool GetExitCodeProcess(IntPtr handle,out uint code);
 public static string DialogText(IntPtr window){
  var texts=new StringBuilder();
  EnumChildWindows(window,delegate(IntPtr child,IntPtr unused){
    var cls=new StringBuilder(60); GetClassName(child,cls,60);
    if(cls.ToString()=="Static"){
      var label=new StringBuilder(600); ReadText(child,13,(IntPtr)600,label);
      texts.Append(label);
    }
    return true;
  },IntPtr.Zero);
  return texts.ToString();
 }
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
function ControlText($h,$id){
    $buffer=New-Object Text.StringBuilder 1024
    $null=[ErpUi]::ReadText((Item $h $id),13,[IntPtr]1024,$buffer)
    $buffer.ToString()
}
function AwaitResult($panel,[string]$prefix){
    for($i=0;$i -lt 140;$i++){
        $value=ControlText $panel 208
        if($value.StartsWith($prefix)){return $value}
        if($value -and $value -ne 'Checking records…'){throw "Unexpected recovery result: $value"}
        Start-Sleep -Milliseconds 100
    }
    throw "Missing recovery result: $prefix"
}
function Transaction($h,$operation,$ref,$detail,$quantity,$price){
    $null=Msg (Item $h 15) 334 $operation 0
    Cmd $h (65536+15)
    Fill $h 40 $ref
    Fill $h 41 $detail
    Fill $h 42 $quantity
    Fill $h 43 $price
}
function Capture($h,$name){
    if(!$Evidence){return}
    [ErpUi+Rect]$rect=New-Object ErpUi+Rect
    $null=[ErpUi]::GetWindowRect($h,[ref]$rect)
    $bitmap=New-Object Drawing.Bitmap ($rect.Right-$rect.Left),($rect.Bottom-$rect.Top)
    $graphics=[Drawing.Graphics]::FromImage($bitmap)
    try{
        $painted=$false
        for($attempt=0;$attempt -lt 10 -and !$painted;$attempt++){
            $null=[ErpUi]::RedrawWindow($h,[IntPtr]::Zero,[IntPtr]::Zero,389)
            $null=[ErpUi]::DwmFlush()
            $flags=if($attempt -lt 3){2}else{0}
            $dc=$graphics.GetHdc()
            try{$drawn=[ErpUi]::PrintWindow($h,$dc,$flags)}finally{$graphics.ReleaseHdc($dc)}
            if($drawn){
                $samples=0
                for($y=54;$y -lt $bitmap.Height-12;$y+=39){
                    for($x=20;$x -lt $bitmap.Width-12;$x+=59){
                        $color=$bitmap.GetPixel($x,$y)
                        if($color.R -gt 32 -or $color.G -gt 32 -or $color.B -gt 32){$samples++}
                    }
                }
                $painted=$samples -ge 6
            }
            if(!$painted){Start-Sleep -Milliseconds 120}
        }
        if(!$painted){throw "Window client area did not render for $name"}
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
    Cmd $h 61
    $panel=AppWindow 'NativeERP.Recovery'
    Capture $panel 'recovery-ar.png'
    Check ((([ErpUi]::GetWindowLong($panel,-20) -band 0x400000) -ne 0) -and (ControlText $panel 206) -eq 'استعادة إلى ملف جديد') 'Arabic recovery window and action'
    $null=Msg $panel 16 0 0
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
    Transaction $h 4 'PO-4' 'Cables' '4' '125'
    Cmd $h 20
    Transaction $h 5 'GR-3' 'PO-4' '3' ''
    Cmd $h 20
    Transaction $h 6 'INV-2' 'PO-4' '2' '125'
    Cmd $h 20
    Check ((State $h) -eq 4) 'contract, order, receipt and invoice posted'
    $backup=Join-Path $testDir 'نسخة السجلات.sqlite3'
    $restored=Join-Path $testDir 'recovered workspace.sqlite3'
    Cmd $h 60
    $panel=AppWindow 'NativeERP.Recovery'
    Fill $panel 202 $backup
    Cmd $panel 206
    $result=AwaitResult $panel 'Backup saved.'
    Check ((Test-Path -LiteralPath $backup) -and $result.Contains('Orders 1') -and $result.Contains('Invoices 1')) 'live backup and verified counts'
    Capture $panel 'backup-en.png'
    Cmd $panel 206
    $null=AwaitResult $panel 'The destination already exists'
    Check (Test-Path -LiteralPath $backup) 'existing backup refused'
    $null=Msg $panel 16 0 0
    $null=Msg $h 16 0 0
    Check ($proc.WaitForExit(5000) -and $proc.ExitCode -eq 0) 'clean exit'
    $original=Join-Path $testDir 'records.sqlite3'
    $before=(Get-Sha256 $original)
    $backupBefore=(Get-Sha256 $backup)
    $broken=Join-Path $testDir 'unreadable-workspace'
    $null=New-Item -ItemType Directory -Path $broken
    [IO.File]::WriteAllText((Join-Path $broken 'preferences.ini'),"[UI]`nlanguage=en`n")
    $env:NATIVE_ERP_WORKSPACE=$broken
    $proc=Start-Process -FilePath $Exe -ArgumentList '--recover' -PassThru
    $panel=AppWindow 'NativeERP.Recovery'
    Check (!(Test-Path (Join-Path $broken 'records.sqlite3'))) 'standalone recovery starts without a default database'
    $null=Msg $panel 16 0 0
    if(!$proc.WaitForExit(5000)){throw 'Standalone recovery did not close'}
    $badFile=Join-Path $broken 'records.sqlite3'
    [IO.File]::WriteAllText($badFile,'damaged workspace')
    $proc=Start-Process -FilePath $Exe -PassThru
    $panel=AppWindow 'NativeERP.Recovery'
    Check ((ControlText $panel 208).StartsWith('Could not open the workspace')) 'damaged default opens recovery'
    Fill $panel 201 $badFile
    Fill $panel 202 $restored
    Cmd $panel 206
    $null=AwaitResult $panel 'Database integrity check failed'
    Check (!(Test-Path -LiteralPath $restored)) 'bad backup creates no destination'
    Fill $panel 201 $backup
    Cmd $panel 205
    $result=AwaitResult $panel 'Verified.'
    Check ($result.Contains('Contracts 1') -and $result.Contains('Events 5')) 'verify backup before restore'
    Cmd $panel 206
    $result=AwaitResult $panel 'Restored.'
    Check ([ErpUi]::IsWindowEnabled((Item $panel 207)) -and $result.Contains('Receipts 1')) 'restore to new workspace'
    Check ((ControlText $panel 209).EndsWith([IO.Path]::GetFileName($restored))) 'verified destination path displayed'
    Capture $panel 'recovery-en.png'
    Cmd $panel 207
    Check ($proc.WaitForExit(7000)) 'open restored workspace from the recovery window'
    $child=$null
    for($i=0;$i -lt 100 -and !$child;$i++){
        $child=Get-Process -Name NativeERP -ErrorAction SilentlyContinue | Where-Object {
            $_.MainWindowTitle.Contains($restored)
        } | Select-Object -First 1
        if(!$child){Start-Sleep -Milliseconds 100}
    }
    if(!$child){throw 'Restored workspace window did not open'}
    $proc=$child
    $processHandle=$proc.Handle
    $h=AppWindow 'NativeERP.Main'
    Check ((State $h) -eq 4) 'reopened restored register'
    Transaction $h 6 'INV-OVER' 'PO-4' '2' '125'
    $null=[ErpUi]::Post($h,273,[IntPtr]20,[IntPtr]::Zero)
    $denied=AppWindow '#32770'
    Check ([ErpUi]::DialogText($denied).Contains('unbilled')) 'over-invoicing blocked on restored order'
    $null=Msg $denied 16 0 0
    for($i=0;$i -lt 50 -and ![ErpUi]::IsWindowEnabled($h);$i++){Start-Sleep -Milliseconds 100}
    if(![ErpUi]::IsWindowEnabled($h)){throw 'The invoice dialog did not dismiss'}
    Check ((State $h) -eq 4) 'rejected invoice leaves register unchanged'
    Transaction $h 6 'INV-LAST' 'PO-4' '1' '125'
    Cmd $h 20
    Check ((State $h) -eq 5) 'remaining unit posted on restored order'
    $null=Msg $h 16 0 0
    $wait=[ErpUi]::WaitForSingleObject($processHandle,15000)
    [uint32]$exitCode=259
    $readCode=[ErpUi]::GetExitCodeProcess($processHandle,[ref]$exitCode)
    if($wait -ne 0 -or !$readCode -or $exitCode -ne 0){
        throw "Restored process $($proc.Id) wait=$wait readExit=$readCode exit=$exitCode"
    }
    Check ($exitCode -eq 0) 'restored workspace closed'
    Check (((Get-Sha256 $original) -eq $before) -and ((Get-Sha256 $backup) -eq $backupBefore) -and [IO.File]::ReadAllText($badFile) -eq 'damaged workspace') 'original, backup and damaged file preserved'
} finally {
    if($proc -and !$proc.HasExited){$proc.Kill();$proc.WaitForExit()}
    $env:NATIVE_ERP_WORKSPACE=$oldWorkspace
    Remove-Item -LiteralPath $testDir -Recurse -Force
}

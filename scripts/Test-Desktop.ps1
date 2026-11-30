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
 [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr h);
 public static IntPtr FileNameEdit(IntPtr dialog){
  var known=IntPtr.Zero; var byId=IntPtr.Zero;
  EnumChildWindows(dialog,delegate(IntPtr child,IntPtr unused){
    var cls=new StringBuilder(64); GetClassName(child,cls,64);
    if(cls.ToString()!="Edit" || !IsWindowVisible(child))return true;
    var text=new StringBuilder(300); ReadText(child,13,(IntPtr)300,text);
    if(text.ToString().StartsWith("purchase-order",StringComparison.OrdinalIgnoreCase)){known=child;return false;}
    for(var p=child;p!=IntPtr.Zero && p!=dialog;p=GetParent(p)){
      int id=GetDlgCtrlID(p);
      if(id==0x47c || id==0x480){byId=child;break;}
    }
    return true;
  },IntPtr.Zero);
  return known!=IntPtr.Zero?known:byId;
 }
 public static IntPtr Find(uint id,string cls){
  IntPtr found=IntPtr.Zero;
  EnumWindows(delegate(IntPtr h,IntPtr d){uint pid;GetWindowThreadProcessId(h,out pid);if(pid!=id)return true;
   var b=new StringBuilder(150);GetClassName(h,b,150);if(b.ToString()!=cls || !IsWindowVisible(h))return true;found=h;return false;},IntPtr.Zero);
  return found;
 }
 [DllImport("user32.dll",EntryPoint="GetPropW",CharSet=CharSet.Unicode)] public static extern IntPtr GetProp(IntPtr window,string name);
 [StructLayout(LayoutKind.Sequential)]
 struct WindowInfo {
  public uint size;
  public Rect window, client;
  public uint style, exStyle, status, borderX, borderY;
  public ushort atom, version;
 }
 [DllImport("user32.dll",SetLastError=true)] static extern bool GetWindowInfo(IntPtr h,ref WindowInfo info);
 [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr h);
 [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr h,IntPtr dc);
 [DllImport("gdi32.dll")] static extern uint SetLayout(IntPtr dc,uint layout);
 [DllImport("gdi32.dll",SetLastError=true)] static extern bool BitBlt(IntPtr dst,int x,int y,int w,int h,IntPtr src,int sx,int sy,uint rop);
 public static Rect ClientBounds(IntPtr h) {
  var info=new WindowInfo(); info.size=(uint)Marshal.SizeOf(typeof(WindowInfo));
  if(!GetWindowInfo(h,ref info)) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
  return info.client;
 }
 public static void CopyClient(IntPtr window,IntPtr destination,int width,int height) {
  IntPtr source=GetDC(window);
  if(source==IntPtr.Zero) throw new InvalidOperationException("GetDC failed");
  uint layout=SetLayout(source,0); // Physical left-to-right bitmap for either window style.
  try {
   if(layout==0xffffffff || !BitBlt(destination,0,0,width,height,source,0,0,0x40cc0020))
    throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
  } finally {
   if(layout!=0xffffffff) SetLayout(source,layout);
   ReleaseDC(window,source);
  }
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
function WindowRect($window) {
    $rect = New-Object ErpUi+Rect
    if (![ErpUi]::GetWindowRect($window,[ref]$rect)) { throw 'GetWindowRect failed' }
    return $rect
}
function CheckRail($main,[bool]$rtl) {
    $nav = WindowRect (Item $main 70)
    $body = WindowRect (Item $main 14)
    Check $(if ($rtl) { $nav.Left -ge $body.Right } else { $nav.Right -le $body.Left }) 'navigation on language side'
}
function AwaitResult($panel,[string]$prefix){
    $clock=[Diagnostics.Stopwatch]::StartNew()
    $value=''
    while($clock.Elapsed.TotalSeconds -lt 60){
        $value=ControlText $panel 208
        if($value.StartsWith($prefix)){
            if([ErpUi]::IsWindowEnabled((Item $panel 206))){return $value}
        }
        elseif($value -and $value -ne 'Checking records…'){throw "Unexpected recovery result: $value"}
        Start-Sleep -Milliseconds 100
    }
    throw "Missing recovery result [$prefix] after $([int]$clock.Elapsed.TotalSeconds)s, last status [$value]"
}
function Transaction($h,$operation,$ref,$detail,$quantity,$price){
    $null=Msg (Item $h 15) 334 $operation 0
    Cmd $h (65536+15)
    Fill $h 40 $ref
    Fill $h 41 $detail
    Fill $h 42 $quantity
    Fill $h 43 $price
}
function OpenOrder($main,[string]$reference){
    Cmd $main 63
    $view=AppWindow 'NativeERP.Order'
    Fill $view 301 $reference
    Cmd $view 302
    return $view
}
function ExportOrder($view,[string]$path,[string]$result){
    $null=[ErpUi]::Post($view,273,[IntPtr]306,[IntPtr]::Zero)
    $dialog=AppWindow '#32770'
    $edit=[IntPtr]::Zero
    for($i=0;$i -lt 120 -and $edit -eq [IntPtr]::Zero;$i++){
        $edit=[ErpUi]::FileNameEdit($dialog)
        if($edit -eq [IntPtr]::Zero){Start-Sleep -Milliseconds 100}
    }
    if($edit -eq [IntPtr]::Zero){throw 'Missing filename edit in Save As'}
    $null=[ErpUi]::SetText($edit,12,[IntPtr]::Zero,$path)
    $null=[ErpUi]::Post($dialog,273,[IntPtr]1,[ErpUi]::GetDlgItem($dialog,1))
    for($i=0;$i -lt 200;$i++){
        if((ControlText $view 309) -eq $result){return}
        Start-Sleep -Milliseconds 100
    }
    throw "Unexpected export status: $(ControlText $view 309)"
}
function AwaitExit($handle){
    $wait=[ErpUi]::WaitForSingleObject($handle,30000)
    [uint32]$exitCode=259
    $readCode=[ErpUi]::GetExitCodeProcess($handle,[ref]$exitCode)
    if($wait -ne 0 -or !$readCode -or $exitCode -ne 0){
        throw "Process $($proc.Id) wait=$wait readExit=$readCode exit=$exitCode"
    }
    return $true
}
function CloseApp($window){
    $handle=$proc.Handle
    if(![ErpUi]::Post($window,16,[IntPtr]::Zero,[IntPtr]::Zero)){throw 'Could not post WM_CLOSE'}
    return (AwaitExit $handle)
}
function Read-LayoutTokens([string]$source) {
    $header=[IO.File]::ReadAllText((Join-Path $source 'src/theme.h'))
    $tokens=@{}
    foreach($name in 'RAIL_W','TOPBAR_H','GUTTER','RAIL_ITEM_H'){
        $found=[regex]::Match($header,('\bX\(\s*'+$name+'\s*,\s*(\d+)\s*\)'))
        if(!$found.Success){throw "Missing layout token $name"}
        $tokens[$name]=[int]$found.Groups[1].Value
    }
    $unit=[regex]::Match($header,'\bNATIVE_UNIT\s*=\s*(\d+)')
    if(!$unit.Success){throw 'Missing layout token NATIVE_UNIT'}
    $tokens.UNIT=[int]$unit.Groups[1].Value
    return $tokens
}
function Capture-DesktopClient($window,[bool]$rtl){
    $direction=if($rtl){'ar'}else{'en'}
    $box=[ErpUi]::ClientBounds($window)
    $width=$box.Right-$box.Left
    $height=$box.Bottom-$box.Top
    $nav=WindowRect (Item $window 70)
    $center=($nav.Left+$nav.Right)/2.0-$box.Left
    $side=if($rtl){$center -gt $width/2.0}else{$center -lt $width/2.0}
    $t=$receipt.layout_tokens
    $samples=[ordered]@{
        chrome=@($t.UNIT,$t.UNIT,'#0B1626')
        canvas=@(($t.RAIL_W+$t.GUTTER+$t.UNIT),($t.TOPBAR_H+$t.GUTTER+$t.UNIT),'#F4F7FB')
        pill=@(([int]($t.RAIL_W/2)),([int]($t.TOPBAR_H+$t.RAIL_ITEM_H/2)),'#1668DC')
    }
    $bitmap=[Drawing.Bitmap]::new($width,$height,[Drawing.Imaging.PixelFormat]::Format32bppRgb)
    $graphics=[Drawing.Graphics]::FromImage($bitmap)
    try{
        $null=[ErpUi]::RedrawWindow($window,[IntPtr]::Zero,[IntPtr]::Zero,389)
        $null=[ErpUi]::DwmFlush()
        $dc=$graphics.GetHdc()
        try{[ErpUi]::CopyClient($window,$dc,$width,$height)}finally{$graphics.ReleaseHdc($dc)}
        $file="desktop-$direction.png"
        if($Evidence){$bitmap.Save((Join-Path $Evidence $file),[Drawing.Imaging.ImageFormat]::Png)}
        $pixels=[ordered]@{}
        foreach($name in $samples.Keys){
            $x,$y,$expected=$samples[$name]
            if($rtl){$x=$width-1-$x}
            $color=$bitmap.GetPixel($x,$y)
            $actual='#{0:X2}{1:X2}{2:X2}' -f $color.R,$color.G,$color.B
            $ok=$actual -ceq $expected
            $pixels[$name]=[ordered]@{x=$x;y=$y;actual=$actual;expected=$expected;pass=$ok}
            Write-Host "$direction $name ($x,$y) sampled=$actual expected=$expected pass=$ok"
        }
        Write-Host "$direction rail center=$center client midpoint=$($width/2.0) pass=$side"
        $receipt.directions[$direction]=[ordered]@{
            screenshot=$file;width=$width;height=$height;rtl=$rtl;rail_center_x=$center
            rail_side_pass=$side;pixels=$pixels
        }
    }finally{$graphics.Dispose();$bitmap.Dispose()}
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
$oldPaint=$env:NATIVE_ERP_MEASURE_PAINT
$source=if($env:NATIVE_ERP_ACCEPTANCE_SOURCE){$env:NATIVE_ERP_ACCEPTANCE_SOURCE}else{Split-Path -Parent $PSScriptRoot}
$receipt=[ordered]@{
    source_commit=(& git -C $source rev-parse HEAD)
    harness_commit=(& git -C $PSScriptRoot rev-parse HEAD)
    exe_sha256=(Get-Sha256 $Exe)
    dll_sha256=(Get-Sha256 (Join-Path (Split-Path -Parent $Exe) 'pdfium.dll'))
    status='failed';tolerance=0;capture='BitBlt client DC in physical LTR order'
    layout_tokens=(Read-LayoutTokens $source);directions=[ordered]@{}
    first_paint_ms=$null;start_qpc=$null;paint_qpc=$null;qpc_frequency=[Diagnostics.Stopwatch]::Frequency
    working_set_bytes=$null;working_set_MiB=$null
}
try{
    $env:NATIVE_ERP_WORKSPACE=$testDir
    $env:NATIVE_ERP_MEASURE_PAINT='1'
    $startTicks=[Diagnostics.Stopwatch]::GetTimestamp()
    $proc=Start-Process -FilePath $Exe -PassThru
    $h=AppWindow 'NativeERP.Main'
    $timeout=[Diagnostics.Stopwatch]::StartNew()
    do {
        $paintTicks=[ErpUi]::GetProp($h,'NativeERP.FirstPaintQpc').ToInt64()
        if ($paintTicks -eq 0) { Start-Sleep -Milliseconds 10 }
    } while ($paintTicks -eq 0 -and $timeout.Elapsed.TotalSeconds -lt 10)
    Check ($paintTicks -gt $startTicks) 'first visible client paint timestamp'
    $coldMs=1000.0*($paintTicks-$startTicks)/[Diagnostics.Stopwatch]::Frequency
    $receipt.start_qpc=$startTicks
    $receipt.paint_qpc=$paintTicks
    $receipt.first_paint_ms=[Math]::Round($coldMs,3)
    $env:NATIVE_ERP_MEASURE_PAINT=$oldPaint
    Check ((State $h) -eq 0) 'empty start'
    CheckRail $h $true
    foreach ($id in 400..406) { Check ((ControlText $h $id) -match ' 0$') "workspace KPI $id starts at zero" }
    Check ([ErpUi]::IsWindowVisible((Item $h 74))) 'visible create-company action'
    $expanded=WindowRect (Item $h 70)
    Cmd $h 73
    $narrow=WindowRect (Item $h 70)
    Check (($expanded.Right-$expanded.Left) -gt ($narrow.Right-$narrow.Left)) 'navigation collapses'
    Cmd $h 73
    Capture-DesktopClient $h $true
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
    CheckRail $h $false
    Capture-DesktopClient $h $false
    Cmd $h 74
    Check ([ErpUi]::IsWindowVisible((Item $h 40))) 'create-company action opens posting form'
    Fill $h 40 'UI-TEST'
    Fill $h 41 'Acceptance workspace'
    Cmd $h 20
    Check ((Msg (Item $h 11) 326 0 0) -eq 1) 'create company'
    Fill $h 40 'CT-UI'
    Fill $h 41 'Network service'
    Fill $h 43 '2500'
    Cmd $h 20
    Check ((State $h) -eq 1) 'contract visible'
    Cmd $h 70
    Check ((ControlText $h 400) -eq 'Companies 1' -and (ControlText $h 401) -eq 'Contracts 1' -and (ControlText $h 406) -eq 'Events 2') 'workspace counts reflect both postings'
    Check (![ErpUi]::IsWindowVisible((Item $h 74))) 'first-company action closes after posting'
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
    $proc.Refresh()
    $workingBytes=$proc.WorkingSet64
    $receipt.working_set_bytes=$workingBytes
    $receipt.working_set_MiB=[Math]::Round($workingBytes/1MB,3)
    foreach($dir in 'ar','en'){
        $capture=$receipt.directions[$dir]
        if(!$capture.rail_side_pass -or $capture.pixels.Count -ne 3 -or
           @($capture.pixels.Values | Where-Object { !$_.pass }).Count){
            throw "Desktop acceptance failed for $dir. See each sampled and expected RGB above."
        }
    }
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
    $null=CloseApp $h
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
    # Schema v2 posts one INVENTORY/GRNI journal for the receipt in this fixture.
    $versionHeader=Join-Path $source 'src/store_migrate.h'
    $hasReceiptJournal=(Test-Path $versionHeader) -and ([IO.File]::ReadAllText($versionHeader) -match '#define\s+STORE_SCHEMA_VERSION\s+2\b')
    $journalCount=if($hasReceiptJournal){1}else{0}
    $registerCount=4+$journalCount
    Check ((State $h) -eq $registerCount) 'register includes all posted documents and journals'
    Cmd $h 70
    Check ([ErpUi]::IsWindowVisible((Item $h 408)) -and (Msg (Item $h 408) 4100 0 0) -eq 5) 'dashboard shows five grouped activity references'
    Check ((ControlText $h 405) -match (" "+$journalCount+'$')) 'workspace ledger count'
    Check ((ControlText $h 21) -like "5 of 5 references*$registerCount of $registerCount register records") 'preview and register counts reflect their displayed units'
    Capture $h 'dashboard-populated-en.png'
    Cmd $h 32
    $h=AppWindow 'NativeERP.Main'
    CheckRail $h $true
    Capture $h 'dashboard-populated-ar.png'
    Cmd $h 32
    $h=AppWindow 'NativeERP.Main'
    $reportHash='80e20e5a8f05d99087fdecd69d204a42f698aa2584962bb26603e022d897efc2'
    $view=OpenOrder $h 'PO-4'
    $balance=@(310..314 | ForEach-Object {ControlText $view $_}) -join ','
    Check ($balance -eq '4,3,2,1,1') 'order reconciliation shows five exact quantities'
    Check ((Msg (Item $view 304) 4100 0 0) -eq 2) 'order shows its receipt and invoice'
    Check ((ControlText $view 305) -ceq $reportHash) 'on-screen digest matches the order fixture'
    Capture $view 'order-en.png'
    $export=Join-Path $testDir 'كشف أمر الشراء.json'
    ExportOrder $view $export $export
    Check ((Get-Sha256 $export) -ceq $reportHash) 'native Save As exports the displayed bytes'
    $contents=[IO.File]::ReadAllText($export) | ConvertFrom-Json
    Check ($contents.receipts[0].reference -eq 'GR-3' -and $contents.invoices[0].reference -eq 'INV-2' -and $contents.available_to_invoice -ceq '1') 'export carries both document references and billable balance'
    if($Evidence){Copy-Item -LiteralPath $export -Destination (Join-Path $Evidence 'order-statement.json')}
    ExportOrder $view $export 'File exists. Choose a new name.'
    Check ((Get-Sha256 $export) -ceq $reportHash) 'existing report cannot be overwritten'
    Fill $view 301 'missing'
    Cmd $view 302
    Check ((ControlText $view 305) -eq '' -and ![ErpUi]::IsWindowEnabled((Item $view 306)) -and (ControlText $view 309) -like 'Order not found*') 'missing reference clears the previous statement'
    Fill $view 301 'PO-4'
    Cmd $view 302
    Cmd $view 307
    Check ((ControlText $h 41) -eq 'PO-4' -and (ControlText $h 42) -eq '1' -and (ControlText $h 40) -eq '' -and (State $h) -eq $registerCount) 'prepare receipt without posting'
    Transaction $h 5 '' '' '' ''
    $null=Msg (Item $h 13) 334 3 0
    Cmd $h (65536+13)
    $null=Msg (Item $h 14) 256 36 0
    Cmd $h 63
    $view=AppWindow 'NativeERP.Order'
    Check ((ControlText $view 301) -eq 'PO-4' -and (ControlText $view 305) -ceq $reportHash) 'selected receipt opens its owning purchase order'
    $null=Msg $view 16 0 0
    Check ((Msg (Item $h 14) 4108 -1 2) -ge 0) 'closing reconciliation preserves the selected register row'
    $null=Msg (Item $h 13) 334 0 0
    Cmd $h (65536+13)
    Cmd $h 32
    $h=AppWindow 'NativeERP.Main'
    $view=OpenOrder $h 'PO-4'
    Check ((ControlText $view 302) -eq 'عرض الأمر' -and (ControlText $view 305) -ceq $reportHash) 'Arabic view produces the same digest'
    foreach ($id in 301,305,310,311,312,313,314) {
        Check (([ErpUi]::GetWindowLong((Item $view $id),-20) -band 0x402000) -eq 0) "Arabic reference, digest or quantity field $id reads LTR"
    }
    Capture $view 'order-ar.png'
    $null=Msg $view 16 0 0
    Cmd $h 32
    $h=AppWindow 'NativeERP.Main'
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
    Check (CloseApp $h) 'clean exit'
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
    $null=CloseApp $panel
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
    $recoveryHandle=$proc.Handle
    Cmd $panel 207
    Check (AwaitExit $recoveryHandle) 'open restored workspace from the recovery window'
    $child=$null
    for($i=0;$i -lt 100 -and !$child;$i++){
        $child=Get-Process -Name NativeERP -ErrorAction SilentlyContinue | Where-Object {
            $_.MainWindowTitle.Contains($restored)
        } | Select-Object -First 1
        if(!$child){Start-Sleep -Milliseconds 100}
    }
    if(!$child){throw 'Restored workspace window did not open'}
    $proc=$child
    $h=AppWindow 'NativeERP.Main'
    Check ((State $h) -eq $registerCount) 'reopened restored register'
    Transaction $h 6 'INV-OVER' 'PO-4' '2' '125'
    $null=[ErpUi]::Post($h,273,[IntPtr]20,[IntPtr]::Zero)
    $denied=AppWindow '#32770'
    $denial=[ErpUi]::DialogText($denied)
    Check ($denial.Contains('unbilled quantity 1') -and $denial.Contains('unit price 125 halalas')) 'over-invoicing blocked with actual quantity and unit price'
    $null=Msg $denied 16 0 0
    for($i=0;$i -lt 50 -and ![ErpUi]::IsWindowEnabled($h);$i++){Start-Sleep -Milliseconds 100}
    if(![ErpUi]::IsWindowEnabled($h)){throw 'The invoice dialog did not dismiss'}
    Check ((State $h) -eq $registerCount) 'rejected invoice leaves register unchanged'
    Transaction $h 6 '' '' '' ''
    $view=OpenOrder $h 'PO-4'
    Cmd $view 308
    Check ((ControlText $h 40) -eq '' -and (ControlText $h 41) -eq 'PO-4' -and (ControlText $h 42) -eq '1' -and (ControlText $h 43) -eq '125' -and (State $h) -eq $registerCount) 'prepare matched invoice from a restored order'
    Fill $h 40 'INV-LAST'
    Cmd $h 20
    Check ((State $h) -eq ($registerCount+1)) 'remaining unit posted on restored order'
    $view=OpenOrder $h 'PO-4'
    Check ((ControlText $view 314) -eq '0' -and (ControlText $view 313) -eq '1' -and ![ErpUi]::IsWindowEnabled((Item $view 308)) -and (ControlText $view 305) -cne $reportHash) 'posting updates the digest and exhausts the invoice balance'
    $null=Msg $view 16 0 0
    Check (CloseApp $h) 'restored workspace closed'
    Check (((Get-Sha256 $original) -eq $before) -and ((Get-Sha256 $backup) -eq $backupBefore) -and [IO.File]::ReadAllText($badFile) -eq 'damaged workspace') 'original, backup and damaged file preserved'
    if ($Evidence) {
        $metrics=[ordered]@{ cold_start_ms=[Math]::Round($coldMs,3); working_set_bytes=$workingBytes;
            working_set_MiB=[Math]::Round($workingBytes/1MB,3);
            start_method='QPC before Start-Process through first visible client+children paint and GdiFlush';
            sample='New process and empty workspace; OS file cache uncontrolled; working set after a matching search' }
        [IO.File]::WriteAllText((Join-Path $Evidence 'measurements.json'),($metrics | ConvertTo-Json))
    }
    $receipt.status='passed'
} finally {
    if($Evidence){[IO.File]::WriteAllText((Join-Path $Evidence 'acceptance.json'),($receipt | ConvertTo-Json -Depth 8))}
    $env:NATIVE_ERP_MEASURE_PAINT=$oldPaint
    if($proc -and !$proc.HasExited){$proc.Kill();$proc.WaitForExit()}
    $env:NATIVE_ERP_WORKSPACE=$oldWorkspace
    Remove-Item -LiteralPath $testDir -Recurse -Force
}

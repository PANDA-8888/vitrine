Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing @"
using System; using System.Text; using System.Runtime.InteropServices; using System.Windows.Forms; using System.Drawing; using System.Diagnostics; using System.Threading;
public class P {
 public struct R { public int l,t,r,b; public override string ToString(){return l+","+t+" "+(r-l)+"x"+(b-t);} }
 [StructLayout(LayoutKind.Sequential)] public struct ABD { public int cb; public IntPtr h; public uint msg; public uint edge; public R rc; public IntPtr l; }
 [DllImport("user32")] public static extern bool SetProcessDPIAware();
 [DllImport("user32")] public static extern bool GetWindowRect(IntPtr h, out R r);
 [DllImport("user32")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x,int y,int w,int c,uint f);
 [DllImport("user32")] public static extern bool ShowWindow(IntPtr h,int c);
 [DllImport("user32")] public static extern bool SystemParametersInfo(uint a,uint b,out R r,uint c);
 [DllImport("shell32")] public static extern IntPtr SHAppBarMessage(uint m, ref ABD d);
 public delegate bool E(IntPtr h, IntPtr l);
 [DllImport("user32")] public static extern bool EnumWindows(E e, IntPtr l);
 [DllImport("user32",CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s,int n);
 [DllImport("user32")] public static extern bool IsWindowVisible(IntPtr h);
 static string Rect(IntPtr h){R r;GetWindowRect(h,out r);return r.ToString();}
 static void Wait(int ms){var w=Stopwatch.StartNew();while(w.ElapsedMilliseconds<ms){Application.DoEvents();Thread.Sleep(5);}}
 static IntPtr Find(string cls){IntPtr f=IntPtr.Zero;for(int i=0;i<40&&f==IntPtr.Zero;i++){EnumWindows((h,l)=>{var s=new StringBuilder(99);GetClassName(h,s,99);if(IsWindowVisible(h)&&s.ToString()==cls){f=h;return false;}return true;},IntPtr.Zero);Wait(200);}return f;}
 static ABD d; static void Strip(int px){d.edge=1;d.rc=new R{l=0,t=0,r=Screen.PrimaryScreen.Bounds.Width,b=px};SHAppBarMessage(2,ref d);d.rc.t=0;d.rc.b=px;SHAppBarMessage(3,ref d);}
 static string Work(){R r;SystemParametersInfo(48,0,out r,0);return r.ToString();}
 public static void Go(){ SetProcessDPIAware();
  var f=new Form{FormBorderStyle=FormBorderStyle.None,ShowInTaskbar=false,Size=new Size(10,10)};f.Show();
  d=new ABD();d.cb=Marshal.SizeOf(typeof(ABD));d.h=f.Handle;d.msg=0x8123;SHAppBarMessage(0,ref d);Strip(32);Wait(800);Console.WriteLine("work "+Work());
  foreach(var a in new[]{new[]{"notepad.exe","","Notepad"},new[]{"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe","--no-first-run about:blank","Chrome_WidgetWin_1"},new[]{"explorer.exe","C:\\Windows","CabinetWClass"}}){
   try{Process.Start(a[0],a[1]);}catch(Exception e){Console.WriteLine(a[0]+" "+e.Message);continue;}
   var h=Find(a[2]);Console.WriteLine("== "+a[2]+" "+h);if(h==IntPtr.Zero)continue;Wait(1500);ShowWindow(h,9);Wait(300);SetWindowPos(h,IntPtr.Zero,200,150,800,500,4);Wait(400);Console.WriteLine("normal "+Rect(h));
   ShowWindow(h,3);Wait(700);R r;GetWindowRect(h,out r);Console.WriteLine("max "+r);
   foreach(uint fl in new uint[]{0x4214,0x0214,0x0414,0x2614}){bool ok=SetWindowPos(h,IntPtr.Zero,r.l,r.t-32,r.r-r.l,r.b-r.t+32,fl);Wait(40);var x=Rect(h);Wait(500);Console.WriteLine("setpos "+fl.ToString("X")+" "+ok+" -> "+x+" | "+Rect(h));}
   for(int i=0;i<3;i++){var w=Stopwatch.StartNew();Strip(0);long t0=w.ElapsedMilliseconds;GetWindowRect(h,out r);while(r.t>-5&&w.ElapsedMilliseconds<1500){Wait(5);GetWindowRect(h,out r);}Console.Write("strip0 "+t0+"ms "+w.ElapsedMilliseconds+"ms "+Rect(h)+" work "+Work());
    ShowWindow(h,9);Wait(400);Console.Write(" restored "+Rect(h));Strip(32);Wait(400);Console.Write(" strip "+Rect(h));ShowWindow(h,3);Wait(400);Console.WriteLine(" max "+Rect(h));}
   ShowWindow(h,6);Wait(300);
  }
  SHAppBarMessage(1,ref d);
 }}
"@
[P]::Go()

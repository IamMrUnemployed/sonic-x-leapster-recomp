using System;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Drawing;
using System.Windows.Forms;
using System.Linq;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Collections.Generic;
using System.Threading.Tasks;
[assembly: AssemblyVersion("2.1.0.0")]
[assembly: AssemblyFileVersion("2.1.0.0")]
class Launcher:Form {
#if DIDJ
 const string id="Didj", game="SonicTheHedgehog.exe", key="App.so", title="Sonic the Hedgehog";
#else
 const string id="Leapster", game="SonicX.exe", key="Sonic X (USA).bin", title="Sonic X";
#endif
 static string root=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"MrUnemployed",id);
 static string dir=Path.Combine(root,"Game");
 // Set by RecompLauncher: everything the game writes goes there and the launcher window only shows progress
 static readonly string managed=Environment.GetEnvironmentVariable("RECOMPLAUNCHER_DATA");
 const string bios="data/bios.bin";
 static Stream Resource(string name){return Assembly.GetExecutingAssembly().GetManifestResourceStream(name);}
 static string[] files=new StreamReader(Resource("list")).ReadToEnd().Split(new[]{'\r','\n'},StringSplitOptions.RemoveEmptyEntries);
 static string Hash(Stream input){using(input)using(var h=SHA256.Create())return BitConverter.ToString(h.ComputeHash(input)).Replace("-","").ToLowerInvariant();}
 static void Runtime(string folder){
 using(var archive=new ZipArchive(Resource("runtime"))){
 foreach(var item in archive.Entries){
 string path=Path.Combine(folder,item.Name);
 if(File.Exists(path)&&Hash(File.OpenRead(path))==Hash(item.Open()))continue;
 string tmp=path+".new";item.ExtractToFile(tmp,true);
 if(File.Exists(path))File.Replace(tmp,path,null);else File.Move(tmp,path);
 }}}
 static void Install(string source,string system){
 Directory.CreateDirectory(root);
 Directory.CreateDirectory(Path.GetDirectoryName(dir));string stage=Path.Combine(Path.GetDirectoryName(dir),Guid.NewGuid().ToString("N"));
 Directory.CreateDirectory(stage);
 try{
 using(var zip=id=="Didj"?ZipFile.OpenRead(source):new ZipArchive(Resource("support"))){
 string prefix="";
 if(id=="Didj"){
 var matches=zip.Entries.Select(e=>e.FullName.Replace('\\','/')).Where(n=>n==key||n.EndsWith("/"+key,StringComparison.OrdinalIgnoreCase)).ToArray();
 if(matches.Length!=1)throw new IOException("Choose a ZIP with one copy of "+key);
 prefix=matches[0].Substring(0,matches[0].Length-key.Length);}
 var index=zip==null?null:zip.Entries.ToDictionary(e=>e.FullName.Replace('\\','/'),StringComparer.OrdinalIgnoreCase);
 int done=0;foreach(string line in files){if(report!=null && ++done%40==0)report(done*100/files.Length);
 string name=line.Substring(65), dest=Path.Combine(stage,name);
 Directory.CreateDirectory(Path.GetDirectoryName(dest));
 if(id=="Didj"||name!=key&&name!=bios){
 ZipArchiveEntry entry;
 if(!index.TryGetValue(prefix+name,out entry))throw new IOException("Missing "+name);
 if(entry.Length>134217728)throw new IOException("Unexpected size for "+name);
 entry.ExtractToFile(dest);
 }else{
 File.Copy(name==key?source:system,dest);}
 if(name=="data/nvram.bin"?new FileInfo(dest).Length!=512:Hash(File.OpenRead(dest))!=line.Substring(0,64))throw new IOException(name==bios?"This is not the supported Leapster system ROM (155-10072-a).":"Incompatible file: "+name+". Choose the supported USA release.");
 }}
 Runtime(stage);Seed(stage);
 Directory.CreateDirectory(Path.Combine(stage,"Saves"));
 Directory.CreateDirectory(Path.Combine(stage,"Profiles"));
 if(Directory.Exists(dir)){if(Directory.EnumerateFileSystemEntries(dir).Any())throw new IOException("This folder already contains files. Choose an empty install folder.");Directory.Delete(dir,false);}
 Directory.Move(stage,dir);
 }finally{if(Directory.Exists(stage))Directory.Delete(stage,true);}
 }
 static bool Ready(){
 if(!didj && File.Exists(Path.Combine(dir,key))){
 using(var support=new ZipArchive(Resource("support"))){
 foreach(string line in files){
 var name=line.Substring(65);
 if(name==key)continue;
 string path=Path.Combine(dir,name);
 if(File.Exists(path)&&(name=="data/nvram.bin"||Hash(File.OpenRead(path))==line.Substring(0,64)))continue;
 Directory.CreateDirectory(Path.GetDirectoryName(path));
 var item=support.GetEntry(name);
 if(item==null)return false;
 string temp=path+"."+Guid.NewGuid().ToString("N");
 item.ExtractToFile(temp);
 if(File.Exists(path))File.Replace(temp,path,null);else File.Move(temp,path);
 }}}
 return files.All(l=>File.Exists(Path.Combine(dir,l.Substring(65))));}
 static Process Run(){
 Seed(dir);Runtime(dir);if(!File.Exists(quality))File.WriteAllText(quality,Preference());
 return Process.Start(new ProcessStartInfo(Path.Combine(dir,game)){WorkingDirectory=dir,UseShellExecute=false});}
 static string config {get{return Path.Combine(root,"location.txt");}}
 static string full=title+" (LeapFrog "+id+")";
 static Action<int> report;
 static void Seed(string folder){
 if(id!="Didj")return;
 string path=Path.Combine(folder,"Saves","Profile.ini");
 Directory.CreateDirectory(Path.GetDirectoryName(path));
 if(!File.Exists(path))using(var input=Resource("seed"))using(var output=File.Open(path,FileMode.CreateNew))input.CopyTo(output);
 }
 static void SaveLocation(){
 Directory.CreateDirectory(root);
 File.WriteAllText(config,dir);
 }
 static void Shortcut(bool desktop,string custom=null){
 string folder=custom??Environment.GetFolderPath(desktop?Environment.SpecialFolder.DesktopDirectory:Environment.SpecialFolder.Programs);
 Directory.CreateDirectory(folder);
 dynamic shell=Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));
 dynamic link=shell.CreateShortcut(Path.Combine(folder,full+".lnk"));
 link.TargetPath=Application.ExecutablePath;
 link.Arguments="--play";
 link.WorkingDirectory=Application.StartupPath;
 link.IconLocation=Application.ExecutablePath+",0";
 link.Save();
 }
 static readonly bool didj=id=="Didj";
 static readonly Color ink=Color.FromArgb(11,34,70);
 static readonly Color accent=didj?Color.FromArgb(255,201,34):Color.FromArgb(0,92,191);
 static readonly Color paper=didj?Color.FromArgb(255,253,244):Color.FromArgb(245,250,255);
 readonly Image header=Image.FromStream(Resource("banner"));
 readonly Panel setup=new Panel(), home=new Panel();
 readonly CheckBox desktop=new CheckBox(),menu=new CheckBox();
 readonly TextBox fileBox=new TextBox(),systemBox=new TextBox(),destination=new TextBox();
 readonly ProgressBar bar=new ProgressBar();
 readonly ToolTip hints=new ToolTip();
 Button install,play;
 bool busy,installed,finished;
 string input="",system="";
 static string prefs {get{return Path.Combine(root,"display.txt");}}
 static readonly string[] factors={"3","4","6","8","16"};
 static readonly Size[] sizes=(didj?new[]{Size.Empty,new Size(640,480),new Size(800,600),new Size(960,720),new Size(1280,960),Size.Empty,new Size(1440,1080),new Size(1600,1200),new Size(1920,1440),new Size(2880,2160)}
 :new[]{Size.Empty,new Size(480,480),new Size(640,640),new Size(800,800),new Size(960,960),Size.Empty,new Size(1120,1120),new Size(1280,1280),new Size(1600,1600),new Size(1920,1920)})
 .Concat(new[]{new Size(960,540),new Size(1152,648),new Size(1280,720),new Size(1366,768),new Size(1600,900),new Size(1920,1080),new Size(2560,1440),new Size(3200,1800),new Size(3840,2160),new Size(1280,800),new Size(1440,900),new Size(1920,1200),new Size(2560,1600),new Size(2560,1080),new Size(3440,1440)}).ToArray();
 static readonly string[] modes=sizes.Select((r,i)=>i==0?"Default window":i==5?"Fullscreen (desktop resolution)":r.Width+" × "+r.Height+"    "+(i<10?(didj?"4:3":"Square"):i<19?"Widescreen":i<23?"16:10":"Ultrawide")).ToArray();
 static string quality {get{return Path.Combine(dir,"upscale.ini");}}
 static string Preference(){
 if(File.Exists(quality))return File.ReadAllText(quality).Trim();
 var old=Path.Combine(root,"graphics.txt");
 if(File.Exists(old))return File.ReadAllText(old).Trim()=="original"?"off4":"3";
 return "4";
 }
 static bool Enhanced(){return !Preference().StartsWith("off");}
 static int Mode(){
 int n;
 return File.Exists(prefs)&&int.TryParse(File.ReadAllText(prefs),out n)&&n>=0&&n<modes.Length?n:0;
 }
 [System.Runtime.InteropServices.DllImport("user32.dll")]static extern bool PostMessage(IntPtr h,int msg,int key,int param);
 [System.Runtime.InteropServices.DllImport("user32.dll")]static extern bool GetClientRect(IntPtr h,out Rectangle r);
 [System.Runtime.InteropServices.DllImport("user32.dll")]static extern bool GetWindowRect(IntPtr h,out Rectangle r);
 [System.Runtime.InteropServices.DllImport("user32.dll")]static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int width,int height,uint flags);
 static string screen {get{return Path.Combine(dir,"screen.cfg");}}
 static string[] ScreenOptions(){
 if(File.Exists(screen)){
 var v=File.ReadAllText(screen).Trim().Split(' ');
 if(v.Length==2)return v;
 }
 return new[]{"1","0"};
 }
 static void Display(IntPtr h,int mode){
 if(mode==0)return;
 if(mode==5){PostMessage(h,256,122,1);PostMessage(h,257,122,unchecked((int)0xc0000001));return;}
 Rectangle r,c;
 if(!GetWindowRect(h,out r)||!GetClientRect(h,out c))return;
 var area=Screen.FromHandle(h).WorkingArea;
 int borderX=r.Width-r.X-c.Width,borderY=r.Height-r.Y-c.Height;
 Size target=sizes[mode];
 if(mode<10 && ScreenOptions()[0]=="1")target=new Size(target.Width,(int)Math.Round(target.Width*9.0/16));
 double ratio=Math.Min(1.0,Math.Min((area.Width-borderX)/(double)target.Width,(area.Height-borderY)/(double)target.Height));
 if(ratio<=0)return;
 int width=(int)Math.Round(target.Width*ratio)+borderX;
 int height=(int)Math.Round(target.Height*ratio)+borderY;
 SetWindowPos(h,IntPtr.Zero,area.Left+(area.Width-width)/2,area.Top+(area.Height-height)/2,width,height,20);
 }
 class Banner:Control{
 public Image art;
 public Banner(){DoubleBuffered=true;}
 protected override void OnPaint(PaintEventArgs e){
 e.Graphics.InterpolationMode=System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;
 var g=e.Graphics;
 int start=didj?0:(art.Height+1)/2;
 g.DrawImage(art,ClientRectangle,new Rectangle(0,start,art.Width,art.Height/2-2),GraphicsUnit.Pixel);
 int center=didj?420:269;
 using(var fade=new System.Drawing.Drawing2D.LinearGradientBrush(new Rectangle(0,150,840,61),Color.FromArgb(0,2,17,51),Color.FromArgb(235,2,17,51),90f)){
 g.FillRectangle(fade,0,150,840,60);
 }
 g.TextRenderingHint=System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
 using(var f=new Font("Segoe UI",16,FontStyle.Bold|FontStyle.Italic,GraphicsUnit.Pixel))
 using(var small=new Font("Segoe UI",13,FontStyle.Bold,GraphicsUnit.Pixel))
 using(var gold=new SolidBrush(Color.FromArgb(255,222,74)))
 using(var fmt=new StringFormat{Alignment=StringAlignment.Center}){
 g.DrawString("WINDOWS PORT",f,Brushes.Black,center+1,168,fmt);
 g.DrawString("WINDOWS PORT",f,gold,center,167,fmt);
 g.DrawString("Developed by MrUnemployed",small,Brushes.Black,center+1,188,fmt);
 g.DrawString("Developed by MrUnemployed",small,Brushes.White,center,187,fmt);
 }

 }}
 Button ActionButton(Control parent,string text,int x,int y,int width,int height,EventHandler click,bool primary=false){
 var b=new Button{Text=text,FlatStyle=FlatStyle.Flat,Cursor=Cursors.Hand,BackColor=primary?accent:Color.White,
 ForeColor=primary&&!didj?Color.White:ink,Font=new Font("Segoe UI",primary?13:10,FontStyle.Bold)};
 b.FlatAppearance.BorderColor=primary?accent:Color.FromArgb(179,196,211);
 b.FlatAppearance.MouseOverBackColor=primary?(didj?Color.Gold:Color.RoyalBlue):Color.FromArgb(226,240,253);
 b.FlatAppearance.BorderSize=primary?0:1;
 b.SetBounds(x,y,width,height);b.Click+=click;parent.Controls.Add(b);return b;
 }
 void Row(int y,string caption,TextBox field,string action,EventHandler click){
 var label=new Label{Text=caption,TextAlign=ContentAlignment.MiddleLeft,Font=new Font("Segoe UI",10,FontStyle.Bold)};
 label.SetBounds(26,y,132,36);setup.Controls.Add(label);
 var border=new Panel{BackColor=Color.White,BorderStyle=BorderStyle.FixedSingle};
 border.SetBounds(159,y,498,36);setup.Controls.Add(border);
 field.ReadOnly=true;field.BorderStyle=BorderStyle.None;field.BackColor=Color.White;field.ForeColor=ink;
 field.SetBounds(10,7,476,23);field.Cursor=Cursors.Hand;field.Click+=click;border.Controls.Add(field);
 ActionButton(setup,action,668,y,146,36,click);
 }
 void Option(CheckBox box,string label,int x){
 box.Text=label;box.Cursor=Cursors.Hand;box.SetBounds(x,didj?144:195,134,36);
 box.TextAlign=ContentAlignment.MiddleLeft;setup.Controls.Add(box);
 }
 void State(){
 installed=Ready();
 setup.Visible=!installed;home.Visible=installed;
 ClientSize=new Size(840,installed?318:didj?425:476);
 AcceptButton=installed?play:install;
 destination.Text=string.IsNullOrEmpty(managed)&&dir.StartsWith(root+"\\")?"%LOCALAPPDATA%\\MrUnemployed\\"+id+"\\Game":dir;destination.Select(destination.Text.Length,0);destination.ScrollToCaret();
 hints.SetToolTip(destination,dir);
 fileBox.Text=input==""?(didj?"Choose your Didj game (.zip)":"Choose your Sonic X cartridge (.bin)"):Path.GetFileName(input);
 hints.SetToolTip(fileBox,input);
 systemBox.Text=system==""?"Choose your Leapster system ROM (.bin)":Path.GetFileName(system);
 hints.SetToolTip(systemBox,system);
 install.Text="Install";play.Text="Play";bar.Visible=false;
 }
 string Ask(string filter){
 using(var f=new OpenFileDialog{Title=full,InitialDirectory=Application.StartupPath,Filter=filter,RestoreDirectory=true})
 return f.ShowDialog(this)==DialogResult.OK?f.FileName:"";
 }
 void Pick(object sender,EventArgs e){
 string file=Ask(didj?"Didj game (*.zip)|*.zip":"Leapster cartridge (*.bin)|*.bin");
 if(file=="")return;
 input=file;
 if(!didj&&system=="")system=FindSystem(Path.GetDirectoryName(file));
 State();
 }
 void PickSystem(object sender,EventArgs e){
 string file=Ask("Leapster system ROM (*.bin)|*.bin");
 if(file!=""){system=file;State();}
 }
 static string FindSystem(string folder){
 string hash=files.First(l=>l.Substring(65)==bios).Substring(0,64);
 try{return new DirectoryInfo(folder).GetFiles("*.bin").Where(f=>f.Length==2097152&&Hash(f.OpenRead())==hash).Select(f=>f.FullName).FirstOrDefault()??"";}
 catch(IOException){return "";}catch(UnauthorizedAccessException){return "";}
 }
 void Browse(object sender,EventArgs e){
 using(var dialog=new FolderBrowserDialog{Description="Choose where to create the "+full+" folder",ShowNewFolderButton=true}){
 if(dialog.ShowDialog(this)!=DialogResult.OK)return;
 var path=Path.Combine(dialog.SelectedPath,full);
 if(Directory.Exists(path)&&Directory.EnumerateFileSystemEntries(path).Any()){
 MessageBox.Show(this,"That game folder already contains files. Choose another location.",full);return;}
 dir=path;State();}
 }
 void Settings(object sender,EventArgs e){
 using(var dialog=new Form{Text="Display settings",Font=Font,StartPosition=FormStartPosition.CenterParent,FormBorderStyle=FormBorderStyle.FixedDialog,MaximizeBox=false,MinimizeBox=false,ClientSize=new Size(448,447),BackColor=paper,ForeColor=ink,ShowInTaskbar=false}){
 var label=new Label{Text="Window size at launch",AutoSize=true,Location=new Point(22,20)};
 var list=new ComboBox{DropDownStyle=ComboBoxStyle.DropDownList,Location=new Point(24,50),Width=398};
 list.Items.AddRange(modes);list.SelectedIndex=Mode();list.MaxDropDownItems=10;
 var screenValues=ScreenOptions();
 var fitLabel=new Label{Text="Picture   (F10)",Location=new Point(22,98),AutoSize=true};
 var fit=new ComboBox{DropDownStyle=ComboBoxStyle.DropDownList,Location=new Point(155,94),Width=267};
 fit.Items.AddRange(new[]{(didj?"Widescreen camera":"Ambient sides"),(didj?"Original 4:3":"Original square")});
 fit.SelectedIndex=screenValues[0]=="0"?1:0;
 int[] limits=didj?new[]{30,24,20,15}:new[]{60,40,30,24,20,15};
 var capLabel=new Label{Text="Frame limit",Location=new Point(22,197),AutoSize=true};
 var cap=new ComboBox{DropDownStyle=ComboBoxStyle.DropDownList,Location=new Point(155,193),Width=267};
 foreach(int n in limits)cap.Items.Add(n+" FPS"+(n==limits[0]?"  (native)":""));
 cap.SelectedIndex=Math.Max(0,Array.FindIndex(limits,n=>n.ToString()==screenValues[1]));
 Action refreshSizes=()=>{
 int old=list.SelectedIndex;list.BeginUpdate();list.Items.Clear();
 for(int i=0;i<modes.Length;i++){
 var size=sizes[i];
 list.Items.Add(fit.SelectedIndex==0 && i>0 && i<10 && i!=5?size.Width+" × "+Math.Round(size.Width*9.0/16)+"    Widescreen":modes[i]);
 }
 list.SelectedIndex=old;list.EndUpdate();};
 fit.SelectedIndexChanged+=(control,arg)=>refreshSizes();refreshSizes();
 var tip=new Label{Text=(didj?"Wide shows more of the level in wide windows. F11 toggles fullscreen.":"The square game stays intact. Soft colors fill the sides. F11 toggles fullscreen."),Location=new Point(22,243),Size=new Size(404,55)};
 var filter=new CheckBox{Text="Upscaling",AutoSize=true,Checked=Enhanced(),Location=new Point(24,147),Cursor=Cursors.Hand};
 var level=new ComboBox{DropDownStyle=ComboBoxStyle.DropDownList,Location=new Point(155,143),Width=267};
 level.Items.AddRange(factors.Select(f=>f+"×"+(f=="4"?"   Default":f=="16"?"   Highest load":"")).ToArray());
 level.SelectedIndex=Array.IndexOf(factors,Preference().Replace("off",""));
 if(level.SelectedIndex<0)level.SelectedIndex=1;
 var hint=new Label{Text="F12 cycles Off, 3×, 4×, 6×, 8× and 16×. "+(didj?"Large textures may use a lower factor. ":"")+"The frame limit changes display rate only.",Location=new Point(22,301),Size=new Size(402,72)};
 dialog.Controls.AddRange(new Control[]{label,list,tip,filter,level,hint,fitLabel,fit,capLabel,cap});
 dialog.CancelButton=ActionButton(dialog,"Cancel",186,388,103,38,(s,a)=>dialog.Close());
 dialog.AcceptButton=ActionButton(dialog,"Save",301,388,121,38,(s,a)=>dialog.DialogResult=DialogResult.OK,true);
 if(dialog.ShowDialog(this)==DialogResult.OK){
 try{Directory.CreateDirectory(root);File.WriteAllText(screen,(fit.SelectedIndex==0?"1 ":"0 ")+limits[cap.SelectedIndex]);File.WriteAllText(prefs,list.SelectedIndex.ToString());File.WriteAllText(quality,(filter.Checked?"":"off")+factors[level.SelectedIndex]);}catch(Exception ex){MessageBox.Show(ex.Message);}
 }}
 }
 async void Go(object sender,EventArgs args){await Step(sender,args);}
 async Task Step(object sender,EventArgs args){
 if(busy)return;
 if(!installed&&input==""){Pick(sender,args);if(input=="")return;}
 if(!installed&&!didj&&system==""){PickSystem(sender,args);if(system=="")return;}
 busy=true;setup.Enabled=home.Enabled=false;
 try{
 if(!installed){
 install.Text="Installing…";bar.Value=0;bar.Visible=true;
 await Task.Run(()=>Install(input,system));if(string.IsNullOrEmpty(managed))SaveLocation();
 foreach(bool desk in new[]{true,false}){
 if(!(desk?desktop:menu).Checked)continue;
 try{Shortcut(desk);}catch(Exception ex){MessageBox.Show("Installed successfully. Shortcut creation failed. "+ex.Message);}
 }
 }else{
 play.Text="Starting…";
 int mode=Mode();
 using(var p=Run()){
 await Task.Run(()=>{
 for(int i=0;i<70;i++){
 if(p.WaitForExit(300))throw new IOException("Game closed during startup (0x"+p.ExitCode.ToString("X8")+").");
 p.Refresh();
 if(p.MainWindowHandle!=IntPtr.Zero&&p.Responding){Display(p.MainWindowHandle,mode);return;}
 }
 throw new IOException("The game is taking longer than expected to respond.");});
 WindowState=FormWindowState.Minimized;
 await Task.Run(()=>p.WaitForExit());WindowState=FormWindowState.Normal;
 if(p.ExitCode!=0)throw new IOException("Game exit code 0x"+p.ExitCode.ToString("X8"));
 finished=true;
 }}
 }catch(Exception ex){MessageBox.Show(this,ex.Message,full);}
 finally{busy=false;setup.Enabled=home.Enabled=true;State();}
 }
 Launcher(){
 Text=full+"  |  Version 2.1";Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);
 Font=new Font("Segoe UI",10);BackColor=paper;ForeColor=ink;AutoScaleMode=AutoScaleMode.None;
 StartPosition=FormStartPosition.CenterScreen;MaximizeBox=false;FormBorderStyle=FormBorderStyle.FixedSingle;DoubleBuffered=true;
 Controls.Add(new Banner{art=header,Bounds=new Rectangle(0,0,840,210)});
 int row=didj?0:51;
 setup.SetBounds(0,210,840,215+row);home.SetBounds(0,210,840,108);Controls.Add(setup);Controls.Add(home);
 Row(23,"Game file",fileBox,"Choose file…",Pick);
 if(!didj)Row(74,"System ROM",systemBox,"Choose file…",PickSystem);
 Row(74+row,"Install folder",destination,"Browse…",Browse);
 var label=new Label{Text="Shortcuts",TextAlign=ContentAlignment.MiddleLeft,Font=new Font("Segoe UI",10,FontStyle.Bold)};
 label.SetBounds(26,144+row,130,36);setup.Controls.Add(label);
 Option(desktop,"Desktop",159);Option(menu,"Start menu",316);
 install=ActionButton(setup,"Install",586,135+row,228,54,Go,true);
 bar.SetBounds(26,199+row,788,7);setup.Controls.Add(bar);
 play=ActionButton(home,"Play",26,24,403,60,Go,true);
 var folder=ActionButton(home,"Open file location",447,24,193,60,(s,e)=>Process.Start("explorer.exe","\""+dir+"\""));
 hints.SetToolTip(folder,dir);
 ActionButton(home,"Settings",654,24,160,60,Settings);
 report=n=>BeginInvoke(new Action(()=>bar.Value=Math.Min(100,n)));
 FormClosing+=(s,e)=>e.Cancel=busy;
 State();
 }
 [STAThread] static int Main(string[] args){
 using(var mutex=new System.Threading.Mutex(false,"Local\\MrUnemployed"+id)){
 try{if(!mutex.WaitOne(0)){MessageBox.Show("The launcher is already running.");return 1;}}catch(System.Threading.AbandonedMutexException){}
 Application.EnableVisualStyles();
#if TEST
 root=Path.Combine(Environment.CurrentDirectory,"qaV2-"+id);
 dir=Path.Combine(root,"Game");
 using(var window=new Launcher()){
 Application.ThreadException+=(sender,ev)=>{Console.WriteLine(ev.Exception);Environment.Exit(7);};
 window.Shown+=async (sender,ev)=>{
 await Task.Delay(200);
 using(var img=new Bitmap(window.Width,window.Height)){
 window.DrawToBitmap(img,new Rectangle(Point.Empty,img.Size));img.Save(id+"-setup.png");}
 if(!window.installed){
 window.input=args[0];if(!didj)window.system=FindSystem(Path.GetDirectoryName(args[0]));window.install.PerformClick();
 while(window.busy)await Task.Delay(100);
 }
 if(!window.installed)Environment.Exit(3);
 Application.DoEvents();
 using(var img=new Bitmap(window.Width,window.Height)){
 window.DrawToBitmap(img,new Rectangle(Point.Empty,img.Size));img.Save(id+"-home.png");}
 window.Close();};
 Application.Run(window);
 if(!didj){
 File.Delete(Path.Combine(dir,"data","nvram.bin"));
 if(!Ready())return 11;
 }
 File.Delete(Path.Combine(dir,game));
 File.WriteAllText(quality,"off4");
 if(Enhanced())return 8;
 File.WriteAllText(quality,"16");File.WriteAllText(screen,didj?"1 20":"1 30");
 if(!Enhanced())return 9;
 using(var proc=Run()){
 for(int i=0;i<17;i++){
 if(proc.WaitForExit(1000))return 4;
 proc.Refresh();
 if(i==6)Display(proc.MainWindowHandle,10);
 if(i==10)Display(proc.MainWindowHandle,24);
 if(i==12)Display(proc.MainWindowHandle,5);
 if(i==9||i==11||i==14){Console.WriteLine(proc.MainWindowTitle);Rectangle c;GetClientRect(proc.MainWindowHandle,out c);Console.WriteLine(c);}
 if(i>=8&&!proc.Responding)return 5;
 }
 proc.Kill();proc.WaitForExit();}
 }
#else
 if(!string.IsNullOrEmpty(managed)){root=managed;dir=Path.Combine(root,"Game");}
 else if(File.Exists(config))dir=File.ReadAllText(config);
 Func<string,string> option=n=>(args.LastOrDefault(a=>a.StartsWith(n+"="))??n+"=").Substring(n.Length+1);
 var window=new Launcher{input=option("--rom"),system=option("--bios")};
 window.State();
 if(args.Contains("--play"))window.Shown+=async(s,e)=>{
 if(!window.installed&&window.input!=""&&window.system!="")await window.Step(s,e);
 if(window.installed)await window.Step(s,e);
 if(window.finished&&!string.IsNullOrEmpty(managed))window.Close();};
 Application.Run(window);
#endif
 return 0;}}
}



using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;
using Microsoft.Win32;

static class Setup {
    const string AppExe="gui/bin/ODDTAKE.exe", Uninstaller="Installer/Uninstall ODDTAKE.exe",
                 StateFile="Installer/install-state.tsv", Launcher="ODDTAKE.exe", Manifest="release-manifest.tsv";
    const string RegistryKey=@"Software\Microsoft\Windows\CurrentVersion\Uninstall\ODDTAKE.Studio";
    const string StartName="ODDTAKE (Installed).lnk", DeskName="ODDTAKE (Installed).lnk";
    const long MaxFile=128L<<20, MaxTotal=512L<<20;
    static readonly StringComparer CI=StringComparer.OrdinalIgnoreCase;
    static readonly Encoding Utf8=new UTF8Encoding(false,true);
    static readonly Regex Hex=new Regex(@"\A[0-9a-f]{64}\z",RegexOptions.CultureInvariant);
    static readonly Regex SafePart=new Regex(@"\A[A-Za-z0-9_. -]{1,120}\z",RegexOptions.CultureInvariant);
    static readonly Regex Reserved=new Regex(@"\A(?:con|prn|aux|nul|com[0-9]|lpt[0-9])(?:\.|\z)",RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);

    sealed class InstallPaths {
        public string Profile, Local, Parent, Root, Start, Desk, FixtureReg;
        public bool Test;
        public static InstallPaths Live(string selectedParent,bool existingRoot){
            var x=new InstallPaths();
            x.Profile=Canonical(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile));
            x.Local=Canonical(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData));
            var desktop=Canonical(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory));
            var programs=Canonical(Environment.GetFolderPath(Environment.SpecialFolder.Programs));
            x.Parent=Canonical(selectedParent??Path.Combine(x.Local,"Programs"));
            x.Root=Canonical(Path.Combine(x.Parent,"ODDTAKE"));
            var data=Canonical(Path.Combine(x.Local,"ODDTAKE"));
            if(!Below(x.Root,x.Profile)||Below(x.Root,data)||CI.Equals(x.Root,data)||
               Below(x.Root,Path.Combine(desktop,"ODDTAKE"))||CI.Equals(x.Root,Path.Combine(desktop,"ODDTAKE")))
                throw new IOException("Choose a private installer folder inside your profile, separate from ODDTAKE projects and settings.");
            CheckParents(x.Profile); CheckParents(x.Local); CheckParents(x.Parent);
            if(selectedParent!=null&&!Directory.Exists(x.Parent))throw new IOException("Choose an existing folder for the install.");
            if(existingRoot&&!Directory.Exists(x.Root))throw new IOException("This install folder no longer exists.");
            x.Start=Path.Combine(programs,StartName);
            x.Desk=Path.Combine(desktop,DeskName);
            return x;
        }
    #if FIXTURE
        public static InstallPaths Fixture(string sandbox) {
            sandbox=Canonical(sandbox);
            if(!Path.GetFileName(sandbox).StartsWith("ODDTAKE-setup-fixture-",StringComparison.Ordinal)||
               !File.Exists(Path.Combine(sandbox,"fixture.marker")))
                throw new IOException("A generated test sandbox and marker are required.");
            CheckParents(sandbox);
            var x=new InstallPaths{Profile=sandbox,Local=Path.Combine(sandbox,"local"),Test=true};
            x.Parent=Path.Combine(x.Local,"Programs");
            x.Root=Path.Combine(x.Parent,"ODDTAKE");
            x.Start=Path.Combine(sandbox,"Start Menu",StartName);
            x.Desk=Path.Combine(sandbox,"Desktop",DeskName);
            x.FixtureReg=Path.Combine(sandbox,"fixture-uninstall.txt");
            return x;
        }
    #endif
    }
    static string Canonical(string path){
        if(String.IsNullOrWhiteSpace(path))throw new IOException("A local folder is required.");
        string result=Path.GetFullPath(path).TrimEnd('\\');
        if(!Regex.IsMatch(result,@"\A[Cc]:\\")||result.StartsWith(@"\\",StringComparison.Ordinal))
            throw new IOException("Choose an ordinary local folder on C:.");
        return result;
    }
    static bool Below(string path,string parent){return path.StartsWith(parent.TrimEnd('\\')+"\\",StringComparison.OrdinalIgnoreCase);}
    static FileAttributes? Info(string path){
        try{return File.GetAttributes(path);}catch(FileNotFoundException){return null;}catch(DirectoryNotFoundException){return null;}
    }
    static void CheckParents(string path){
        for(string p=Canonical(path);!String.IsNullOrEmpty(p)&&p.Length>3;p=Path.GetDirectoryName(p)){
            var attr=Info(p);
            if(attr.HasValue&&((attr.Value&FileAttributes.ReparsePoint)!=0||(attr.Value&FileAttributes.Directory)==0))
                throw new IOException("A folder is redirected or not a directory: "+Path.GetFileName(p));
        }
    }
    static bool PlainFile(string path){
        CheckParents(Path.GetDirectoryName(path));
        var attr=Info(path);
        return attr.HasValue&&(attr.Value&(FileAttributes.Directory|FileAttributes.ReparsePoint))==0;
    }
    static void Refuse(string path) {
        if(Info(path).HasValue)throw new IOException("Already exists and won't be overwritten: "+Path.GetFileName(path));
    }
    static string Relative(string value){
        if(String.IsNullOrWhiteSpace(value)||value.Length>220||value.Contains("\\"))
            throw new IOException("Bad package path.");
        foreach(string part in value.Split('/')){
            if(!SafePart.IsMatch(part)||part[0]==' '||part.EndsWith(".")||part.EndsWith(" ")||
               part=="."||part==".."||Reserved.IsMatch(part))throw new IOException("Bad package path: "+value);
        }
        return value;
    }
    static string At(string root,string relative){
        var path=Canonical(Path.Combine(root,Relative(relative).Replace('/','\\')));
        if(!Below(path,root))throw new IOException("Bad package destination.");
        return path;
    }
    static string Sha(Stream stream){using(var h=SHA256.Create())return Convert.ToBase64String(h.ComputeHash(stream));}
    static string ShaBytes(byte[] bytes){using(var h=SHA256.Create())return HexText(h.ComputeHash(bytes));}
    static string HexText(byte[] bytes){return BitConverter.ToString(bytes).Replace("-","").ToLowerInvariant();}
    static string HexSha(Stream stream){using(var h=SHA256.Create())return HexText(h.ComputeHash(stream));}
    static string ShaFile(string path){
        if(!PlainFile(path))throw new IOException("Not an ordinary package file: "+Path.GetFileName(path));
        using(var input=File.Open(path,FileMode.Open,FileAccess.Read,FileShare.Read))return HexSha(input);
    }
    static byte[] ReadSmall(string file,long size){
        if(!PlainFile(file))throw new IOException("Missing or redirected file: "+Path.GetFileName(file));
        using(var s=File.Open(file,FileMode.Open,FileAccess.Read,FileShare.Read)){
            if(s.Length<1||s.Length>size)throw new IOException("Invalid file length.");
            byte[] data=new byte[s.Length]; int at=0,n;
            while(at<data.Length&&(n=s.Read(data,at,data.Length-at))>0)at+=n;
            if(at!=data.Length)throw new IOException("File read was incomplete.");
            return data;
        }
    }
    sealed class Row {
        public string Path, Hash; public long Size;
        public string Line {get {return Hash+"\t"+Size.ToString(CultureInfo.InvariantCulture)+"\t"+Path;}}
    }
    static List<Row> Rows(string text){
        var rows=new List<Row>();
        var paths=new HashSet<string>(CI);
        long total=0;
        foreach(string line in text.Split('\n')){
            if(line.Length==0)continue;
            var fields=line.Split('\t');
            long size;
            if(fields.Length!=3||!Hex.IsMatch(fields[0])||!Int64.TryParse(fields[1],NumberStyles.None,CultureInfo.InvariantCulture,out size)||
               size<1||size>MaxFile||!paths.Add(Relative(fields[2]))||
               CI.Equals(fields[2],StateFile)||CI.Equals(fields[2],Manifest))
                throw new IOException("Invalid or duplicate release manifest entry.");
            total+=size;
            if(total>MaxTotal||rows.Count>=1500)throw new IOException("The release exceeds the install budget.");
            rows.Add(new Row{Path=fields[2],Hash=fields[0],Size=size});
        }
        if(!paths.Contains(AppExe)||!paths.Contains(Uninstaller)||!paths.Contains(Launcher))throw new IOException("Release needs both the app and uninstall components.");
        foreach(var row in rows){
            string q=row.Path;
            while(q.Contains("/")){
                q=q.Substring(0,q.LastIndexOf('/'));
                if(paths.Contains(q))throw new IOException("Release contains a path collision.");
            }
        }
        return rows;
    }
    sealed class CheckedBundle : IDisposable {
        public ZipArchive Zip;
        public readonly Dictionary<string,ZipArchiveEntry> Entries=new Dictionary<string,ZipArchiveEntry>(StringComparer.Ordinal);
        public string ManifestText;
        public List<Row> Files;
        public CheckedBundle(Stream stream) {
            Zip=new ZipArchive(stream,ZipArchiveMode.Read,false);
            try{
                var names=new HashSet<string>(CI);
                foreach(var e in Zip.Entries){
                    if(!names.Add(Relative(e.FullName))||((e.ExternalAttributes>>16)&0xf000)==0xa000||
                       (e.ExternalAttributes&(int)FileAttributes.ReparsePoint)!=0)
                        throw new IOException("Duplicate or redirected entry in release.");
                    Entries.Add(e.FullName,e);
                }
                ZipArchiveEntry manifest;
                if(!Entries.TryGetValue(Manifest,out manifest)||manifest.Length<1||manifest.Length>256*1024)
                    throw new IOException("Release manifest is not present.");
                using(var data=manifest.Open())using(var copy=new MemoryStream()){
                    var bytes=new byte[16384]; int count;
                    while((count=data.Read(bytes,0,bytes.Length))>0){
                        if(copy.Length+count>256*1024)throw new IOException("Oversized embedded manifest.");
                        copy.Write(bytes,0,count);
                    }
                    var exact=copy.ToArray();
                    if(!String.Equals(ShaBytes(exact),BuildInfo.ManifestHash,StringComparison.Ordinal))
                        throw new IOException("Built-in release manifest failed integrity verification.");
                    ManifestText=Utf8.GetString(exact);
                }
                Files=Rows(ManifestText);
                if(Entries.Count!=Files.Count+1)throw new IOException("Unexpected file in release payload.");
                foreach(var row in Files) StreamCheck(row,null);
            }catch{Zip.Dispose();throw;}
        }
        public void StreamCheck(Row row,Stream destination){
            ZipArchiveEntry entry;
            if(!Entries.TryGetValue(row.Path,out entry)||entry.Length!=row.Size)
                throw new IOException("Release file or exact length missing: "+row.Path);
            using(var h=SHA256.Create())using(var data=entry.Open()){
                var bytes=new byte[65536]; long len=0; int size;
                while((size=data.Read(bytes,0,bytes.Length))>0){
                    len+=size;
                    if(len>row.Size)throw new IOException("Release file exceeds verified length: "+row.Path);
                    h.TransformBlock(bytes,0,size,bytes,0);
                    if(destination!=null)destination.Write(bytes,0,size);
                }
                h.TransformFinalBlock(new byte[0],0,0);
                if(len!=row.Size||HexText(h.Hash)!=row.Hash)throw new IOException("Release file failed SHA-256: "+row.Path);
            }
        }
        public void Dispose(){Zip.Dispose();}
    }

    static RegistryKey Existing(){return Registry.CurrentUser.OpenSubKey(RegistryKey);}
    static void EnsureNew(InstallPaths p){
        if(p.Test){Refuse(p.FixtureReg);return;}
        using(var key=Existing())if(key!=null)throw new IOException("An installed ODDTAKE is already registered. Uninstall its program files first; project data stays.");
    }
    static void Register(InstallPaths p,string stateHash,string uninstallHash){
        EnsureNew(p);
        if(p.Test){WriteNew(p.FixtureReg,Utf8.GetBytes(p.Root+"\n"+stateHash+"\n"+uninstallHash));return;}
        var full=At(p.Root,Uninstaller);
        var invoke="$ErrorActionPreference='Stop'; $p="+PS(full)+"; $b=[IO.File]::ReadAllBytes($p); "+
                   "$s=[Security.Cryptography.SHA256]::Create(); try {$h=[BitConverter]::ToString($s.ComputeHash($b)).Replace('-','').ToLowerInvariant()} finally {$s.Dispose()}; "+
                   "if($h -ne "+PS(uninstallHash)+"){throw 'ODDTAKE uninstall component integrity check failed'}; "+
                   "$a=[Reflection.Assembly]::Load($b); exit [int]($a.EntryPoint.Invoke($null,(,[string[]]@("+PS(p.Root)+","+PS(stateHash)+"))))";
        string quiet=invoke.Replace(PS(stateHash)+"))))",PS(stateHash)+","+PS("--app-only")+"))))");
        string encoded=Convert.ToBase64String(Encoding.Unicode.GetBytes(invoke));
        string powershell=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System),@"WindowsPowerShell\v1.0\powershell.exe");
        var command="\""+powershell+"\" -NoProfile -NonInteractive -STA -WindowStyle Hidden -EncodedCommand "+encoded;
        if(!File.Exists(powershell))throw new IOException("Windows PowerShell needed for Apps uninstall is missing.");
        using(var key=Registry.CurrentUser.CreateSubKey(RegistryKey)){
            key.SetValue("InstallLocation",p.Root);
            key.SetValue("OwnedStateSha256",stateHash);
            key.SetValue("DisplayName","ODDTAKE");
            key.SetValue("DisplayVersion",BuildInfo.Version);
            key.SetValue("DisplayIcon",At(p.Root,AppExe));
            key.SetValue("QuietUninstallString","\""+powershell+"\" -NoProfile -NonInteractive -STA -WindowStyle Hidden -EncodedCommand "+Convert.ToBase64String(Encoding.Unicode.GetBytes(quiet)));
            key.SetValue("UninstallString",command);
            key.SetValue("NoModify",1,RegistryValueKind.DWord);
            key.SetValue("NoRepair",1,RegistryValueKind.DWord);
            key.SetValue("Publisher","ODDTAKE");
        }
    }
    static string PS(string text){return "'"+text.Replace("'","''")+"'";}
    static void ConfirmRegistration(InstallPaths p,string stateHash){
        if(p.Test){
            var data=Utf8.GetString(ReadSmall(p.FixtureReg,4096)).Split('\n');
            if(data.Length!=3||!CI.Equals(data[0],p.Root)||data[1]!=stateHash)
                throw new IOException("Fixture does not own this installation.");
            return;
        }
        using(var key=Existing()){
            if(key==null||!CI.Equals(key.GetValue("InstallLocation") as string,p.Root)||
               (key.GetValue("OwnedStateSha256") as string)!=stateHash)
                throw new IOException("Windows Apps does not own this exact ODDTAKE installation.");
        }
    }
    static void Unregister(InstallPaths p,string stateHash){
        ConfirmRegistration(p,stateHash);
        if(p.Test)File.Delete(p.FixtureReg);
        else Registry.CurrentUser.DeleteSubKey(RegistryKey,false);
    }
    static void WriteNew(string path,byte[] content){
        CheckParents(Path.GetDirectoryName(path)); Refuse(path);
        using(var f=new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None)){f.Write(content,0,content.Length);f.Flush();}
    }
    static void MakeLink(string path,string target,string working,string stagedPath){
        CheckParents(Path.GetDirectoryName(path));
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        CheckParents(Path.GetDirectoryName(path));
        Refuse(path); Refuse(stagedPath);
        var type=Type.GetTypeFromProgID("WScript.Shell");
        if(type==null)throw new IOException("Windows shortcut support is missing.");
        dynamic shell=Activator.CreateInstance(type);
        dynamic link=shell.CreateShortcut(stagedPath);
        link.TargetPath=target; link.WorkingDirectory=working; link.Description="Start ODDTAKE Studio";
        link.Save();
        if(!PlainFile(stagedPath))throw new IOException("Could not create the app shortcut.");
        File.Move(stagedPath,path);
    }
    static void RemoveOwned(string path,string hash,List<string> retained){
        if(!Info(path).HasValue)return;
        if(!PlainFile(path)||ShaFile(path)!=hash){retained.Add(path);return;}
        try{File.Delete(path);}catch(IOException){retained.Add(path);}catch(UnauthorizedAccessException){retained.Add(path);}
    }
    static void DropEmpty(string path,string stop){
        for(string p=path;Below(p,stop);p=Path.GetDirectoryName(p)){
            try{
                CheckParents(p);
                if(!Directory.Exists(p)||Directory.EnumerateFileSystemEntries(p).Any())return;
                Directory.Delete(p,false);
            }catch(IOException){return;}catch(UnauthorizedAccessException){return;}
        }
    }
    static string Install(InstallPaths paths,bool desktop,Stream payload){
        using(var bundle=new CheckedBundle(payload)){
            EnsureNew(paths); CheckParents(paths.Parent); Refuse(paths.Root);
            CheckParents(Path.GetDirectoryName(paths.Start)); Refuse(paths.Start);
            if(desktop){CheckParents(Path.GetDirectoryName(paths.Desk));Refuse(paths.Desk);}
            long bytes=bundle.Files.Sum(row=>row.Size);
            if(!paths.Test&&new DriveInfo("C").AvailableFreeSpace-bytes<(50L<<30))
                throw new IOException("Not enough C: space to stay above the 50 GiB floor.");
            Directory.CreateDirectory(paths.Parent);
            var stage=Canonical(Path.Combine(paths.Parent,".oddtake-setup-"+Guid.NewGuid().ToString("N")));
            Refuse(stage);Directory.CreateDirectory(stage);
            bool moved=false; string regHash=null, startHash=null, desktopHash=null;
            
            try{
                foreach(var row in bundle.Files){
                    string output=At(stage,row.Path); CheckParents(Path.GetDirectoryName(output));
                    Directory.CreateDirectory(Path.GetDirectoryName(output));
                    using(var s=new FileStream(output,FileMode.CreateNew,FileAccess.Write,FileShare.None))bundle.StreamCheck(row,s);
                }
                Refuse(paths.Root);CheckParents(paths.Parent);
                Directory.Move(stage,paths.Root);moved=true;
                var exe=At(paths.Root,Launcher);
                MakeLink(paths.Start,exe,paths.Root,At(paths.Root,"Installer/start.lnk"));
                startHash=ShaFile(paths.Start);
                if(desktop){MakeLink(paths.Desk,exe,paths.Root,At(paths.Root,"Installer/desktop.lnk"));desktopHash=ShaFile(paths.Desk);}
                string state=BuildInfo.Version+"\n"+startHash+"\n"+(desktopHash??"-")+"\n"+bundle.ManifestText;
                regHash=ShaBytes(Utf8.GetBytes(state));WriteNew(At(paths.Root,StateFile),Utf8.GetBytes(state));
                Register(paths,regHash,bundle.Files.Single(x=>x.Path==Uninstaller).Hash);
                return regHash;
            }catch{
                var remaining=new List<string>();
                if(regHash!=null){try{Unregister(paths,regHash);}catch(IOException){}catch(UnauthorizedAccessException){}}
                if(startHash!=null)RemoveOwned(paths.Start,startHash,remaining);
                if(desktopHash!=null)RemoveOwned(paths.Desk,desktopHash,remaining);
                var location=moved?paths.Root:stage;
                if(moved&&regHash!=null)RemoveOwned(At(location,StateFile),regHash,remaining);
                foreach(var row in bundle.Files){
                    string path=At(location,row.Path);
                    if(!moved&&PlainFile(path))File.Delete(path);
                    else if(moved)RemoveOwned(path,row.Hash,remaining);
                    DropEmpty(Path.GetDirectoryName(path),paths.Parent);
                }
                DropEmpty(location,paths.Parent);
                throw;
            }
        }
    }
    static List<string> Uninstall(InstallPaths paths,string expected){
        if(!Hex.IsMatch(expected??""))throw new IOException("Uninstall request is not bound to a verified installation.");
        CheckParents(paths.Root);
        ConfirmRegistration(paths,expected);
        string state=At(paths.Root,StateFile);
        var bytes=ReadSmall(state,256*1024);
        if(ShaBytes(bytes)!=expected)throw new IOException("Install ownership record changed; won't remove unknown files.");
        var blocks=Utf8.GetString(bytes).Split(new[]{'\n'},4);
        if(blocks.Length!=4||!Hex.IsMatch(blocks[1])||(blocks[2]!="-"&&!Hex.IsMatch(blocks[2])))
            throw new IOException("Install ownership record is incomplete.");
        var rows=Rows(blocks[3]);
        var left=new List<string>();
        // An open application is not forcibly closed. Verify removability before altering the installation.
        foreach(var row in rows){
            string path=At(paths.Root,row.Path);
            if(!Info(path).HasValue||!PlainFile(path)||ShaFile(path)!=row.Hash)continue;
            using(var guard=File.Open(path,FileMode.Open,FileAccess.ReadWrite,FileShare.None)){}
        }
        RemoveOwned(paths.Start,blocks[1],left);
        if(blocks[2]!="-")RemoveOwned(paths.Desk,blocks[2],left);
        foreach(var row in rows){
            string path=At(paths.Root,row.Path);
            try{RemoveOwned(path,row.Hash,left);}catch(IOException){left.Add(path);}catch(UnauthorizedAccessException){left.Add(path);}
        }
        if(left.Any(path=>rows.Any(row=>CI.Equals(At(paths.Root,row.Path),path)&&PlainFile(path)&&ShaFile(path)==row.Hash)))
            throw new IOException("An owned app file could not be removed. Close ODDTAKE and retry. User data is unchanged.");
        Unregister(paths,expected);
        RemoveOwned(state,expected,left);
        foreach(var row in rows)DropEmpty(Path.GetDirectoryName(At(paths.Root,row.Path)),paths.Parent);
        DropEmpty(paths.Root,paths.Parent);
        if(Directory.Exists(paths.Root)&&!left.Contains(paths.Root,CI))left.Add(paths.Root);
        return left;
    }
    // No model bundles or project roots are owned by this setup. Exact known preferences
    // are the only optional removal until the app has an explicit data ownership ledger.
    static List<Row> SettingsTargets(InstallPaths paths){
        var rows=new List<Row>();
        foreach(string name in new[]{"desktop.ini","writer.role","video.role","dialogue.role"}){
            string rel="ODDTAKE/"+name;
            string path=At(paths.Local,rel);
            try{
                if(PlainFile(path)&&new FileInfo(path).Length<=64*1024)
                    rows.Add(new Row{Path=rel,Hash=ShaFile(path),Size=new FileInfo(path).Length});
            }catch(IOException){}catch(UnauthorizedAccessException){}
        }
        return rows;
    }
    static List<Row> ChosenSettings(List<Row> targets,bool selected,bool destructiveConfirm){
        return selected&&destructiveConfirm?targets:new List<Row>();
    }
    static List<Row> AskOptionalData(InstallPaths paths){
        var targets=SettingsTargets(paths);
        using(var pane=new Form()){
            pane.Text="Uninstall ODDTAKE: keep your data";
            pane.ClientSize=new System.Drawing.Size(560,225);
            pane.StartPosition=FormStartPosition.CenterScreen;
            pane.FormBorderStyle=FormBorderStyle.FixedDialog;
            pane.MaximizeBox=false; pane.MinimizeBox=false;
            var explain=new Label{Left=17,Top=15,Width=527,Height=72,
                Text="Only program files will be removed by default.\nModels: no bundles owned by this installer. External model downloads stay.\nProjects and media: this installer owns no project roots. All projects stay."};
            var settings=new CheckBox{Left=17,Top=92,Width=512,Height=30,Checked=false,
                Enabled=targets.Count>0,Text=targets.Count>0?"Also remove the shared ODDTAKE app preferences":"App preferences: no removable settings were found."};
            var detail=new Label{Left=36,Top=124,Width=502,Height=43,
                Text=targets.Count>0?String.Join(", ",targets.Select(t=>Path.GetFileName(t.Path)))+"\nin "+Path.Combine(paths.Local,"ODDTAKE"):""};
            var keep=new Button{Left=290,Top=176,Width=112,Height=31,Text="Keep settings",DialogResult=DialogResult.Cancel};
            var proceed=new Button{Left=410,Top=176,Width=132,Height=31,Text="Continue",DialogResult=DialogResult.OK};
            pane.Controls.AddRange(new Control[]{explain,settings,detail,keep,proceed});
            pane.AcceptButton=keep; pane.CancelButton=keep;
            bool selected=pane.ShowDialog()==DialogResult.OK&&settings.Checked;
            if(!selected)return ChosenSettings(targets,false,false);
            string affected=String.Join("\n",targets.Select(t=>At(paths.Local,t.Path)));
            bool confirmed=MessageBox.Show("Permanently remove these shared preference files? This also resets settings in your other ODDTAKE copies.\n\n"+affected+
                        "\n\nModels, projects, media and voice profiles will not be deleted.",
                        "Remove ODDTAKE settings",MessageBoxButtons.YesNo,MessageBoxIcon.Warning,MessageBoxDefaultButton.Button2)
                        ==DialogResult.Yes;
            return ChosenSettings(targets,selected,confirmed);
        }
    }
    static void RemoveSettings(InstallPaths paths,List<Row> selected,List<string> retained){
        foreach(var row in selected){
            try{RemoveOwned(At(paths.Local,row.Path),row.Hash,retained);}
            catch(IOException){retained.Add(At(paths.Local,row.Path));}
            catch(UnauthorizedAccessException){retained.Add(At(paths.Local,row.Path));}
        }
    }

    static void LaunchInstalled() {
        string actual=Canonical(Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location));
        var paths=InstallPaths.Live(Path.GetDirectoryName(actual),true);
        if(!CI.Equals(paths.Root,actual))throw new IOException("This launcher is outside the registered ODDTAKE install.");
        string expected;
        using(var k=Existing())expected=k==null?null:k.GetValue("OwnedStateSha256") as string;
        if(!Hex.IsMatch(expected??""))throw new IOException("ODDTAKE's installation record is unavailable.");
        ConfirmRegistration(paths,expected);
        var bytes=ReadSmall(At(actual,StateFile),256*1024);
        if(ShaBytes(bytes)!=expected)throw new IOException("Installed receipt changed. Reinstall from a trusted copy.");
        var blocks=Utf8.GetString(bytes).Split(new[]{'\n'},4);
        if(blocks.Length!=4)throw new IOException("Installed receipt is incomplete.");
        foreach(var row in Rows(blocks[3])){
            string full=At(actual,row.Path);
            if(!PlainFile(full)||new FileInfo(full).Length!=row.Size||ShaFile(full)!=row.Hash)
                throw new IOException("Installed file failed integrity verification: "+row.Path);
        }
        var start=new ProcessStartInfo(At(actual,AppExe)){UseShellExecute=false,WorkingDirectory=actual};
        var remove=start.EnvironmentVariables.Keys.Cast<string>().Where(k=>
            k.StartsWith("ODDTAKE_",StringComparison.OrdinalIgnoreCase)||
            k.StartsWith("PYTHON",StringComparison.OrdinalIgnoreCase)||
            CI.Equals(k,"IMAGEIO_FFMPEG_EXE")||CI.Equals(k,"__PYVENV_LAUNCHER__")).ToArray();
        foreach(string key in remove)start.EnvironmentVariables.Remove(key);
        start.EnvironmentVariables["PYTHONNOUSERSITE"]="1";
        using(var process=Process.Start(start))if(process==null)throw new IOException("Windows did not start ODDTAKE.");
    }
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]
    struct TrustFile {public uint cbStruct;[MarshalAs(UnmanagedType.LPWStr)]public string path;public IntPtr handle,subject;}
    [StructLayout(LayoutKind.Sequential)]
    struct TrustData {
        public uint cbStruct;public IntPtr policy,sip;public uint ui,revocation,choice;
        public IntPtr file;public uint action;public IntPtr state,url;public uint flags,uiContext;public IntPtr signatureSettings;
    }
    [DllImport("wintrust.dll",ExactSpelling=true)]
    static extern uint WinVerifyTrust(IntPtr hwnd,ref Guid action,ref TrustData data);
    static void VerifyPublisher(){
        if(BuildInfo.Publisher=="LOCAL-UNSIGNED")return;
        if(!Hex.IsMatch(BuildInfo.Publisher))throw new IOException("Expected signing identity is not configured.");
        string exe=Assembly.GetExecutingAssembly().Location;
        var file=new TrustFile{cbStruct=(uint)Marshal.SizeOf(typeof(TrustFile)),path=exe};
        IntPtr pointer=Marshal.AllocCoTaskMem(Marshal.SizeOf(typeof(TrustFile)));
        Marshal.StructureToPtr(file,pointer,false);
        try{
            var action=new Guid("00AAC56B-CD44-11D0-8CC2-00C04FC295EE");
            var data=new TrustData{cbStruct=(uint)Marshal.SizeOf(typeof(TrustData)),ui=2,choice=1,file=pointer,flags=0x1000};
            if(WinVerifyTrust(new IntPtr(-1),ref action,ref data)!=0)
                throw new IOException("Windows could not verify the Authenticode signature. Get a trusted ODDTAKE release.");
            using(var certificate=new X509Certificate2(X509Certificate.CreateFromSignedFile(exe)))
                if(ShaBytes(certificate.RawData)!=BuildInfo.Publisher)
                    throw new IOException("The setup signer is not the expected ODDTAKE publisher.");
        }finally{Marshal.DestroyStructure(pointer,typeof(TrustFile));Marshal.FreeCoTaskMem(pointer);}
    }
    [STAThread]
    public static int Main(string[] args){
        try{
            using(var mutex=new Mutex(false,@"Local\ODDTAKE.Setup."+WindowsIdentity.GetCurrent().User.Value)){
                bool acquired;
                try{acquired=mutex.WaitOne(0);}catch(AbandonedMutexException){acquired=true;}
                if(!acquired)throw new IOException("Another setup or uninstall job is already running.");
                try{
                #if FIXTURE
                    if(args.Length<2)throw new IOException("Fixture build has no access to the actual profile.");
                    var paths=InstallPaths.Fixture(args[1]);
                    if(args[0]=="--fixture-install"&&args.Length==2){
                        Stream payload=Assembly.GetExecutingAssembly().GetManifestResourceStream("ODDTAKERelease");
                        if(payload==null)throw new IOException("Fixture bundle missing.");
                        Console.WriteLine(Install(paths,true,payload));
                        return 0;
                    }
                    if((args[0]=="--fixture-uninstall"||args[0]=="--fixture-decline-settings"||args[0]=="--fixture-confirm-settings")&&args.Length==3){
                        var selected=ChosenSettings(SettingsTargets(paths),args[0]!="--fixture-uninstall",args[0]=="--fixture-confirm-settings");
                        var retained=Uninstall(paths,args[2]);RemoveSettings(paths,selected,retained);
                        foreach(string item in retained)Console.WriteLine("PRESERVED "+item);
                        return 0;
                    }
                    throw new IOException("Unknown fixture action.");
                #elif LAUNCHER
                    if(args.Length!=0)throw new IOException("Open installed ODDTAKE from its shortcut.");
                    LaunchInstalled();return 0;
                #elif UNINSTALLER
                    bool quiet=args.Length==3&&args[2]=="--app-only";
                    if(args.Length!=2&&!quiet)throw new IOException("Open Settings > Apps and select ODDTAKE > Uninstall.");
                    string target=Canonical(args[0]);
                    var paths=InstallPaths.Live(Path.GetDirectoryName(target),true);
                    if(!CI.Equals(target,paths.Root))throw new IOException("Uninstall target is not a valid ODDTAKE app folder.");
                    if(!quiet&&MessageBox.Show("Remove ODDTAKE program files? Your projects, voices, and models stay.",
                                       "Uninstall ODDTAKE",MessageBoxButtons.OKCancel)!=DialogResult.OK)return 1;
                    var selected=quiet?new List<Row>():AskOptionalData(paths);
                    var retained=Uninstall(paths,args[1]);RemoveSettings(paths,selected,retained);
                    if(quiet)return 0;
                    MessageBox.Show(retained.Count==0?"ODDTAKE was removed. Your projects and settings were kept.":
                        "ODDTAKE was removed. Changed or unowned files were kept.", "Uninstall ODDTAKE");
                    return 0;
                #else
                    if(args.Length!=0)throw new IOException("Open ODDTAKE Setup directly.");
                    VerifyPublisher();
                    string trust=BuildInfo.Publisher=="LOCAL-UNSIGNED"?
                        "Unsigned local build. Continue only if this was built by you or received directly from your trusted developer.\n\n":"";
                    if(MessageBox.Show(trust+"Install ODDTAKE for your Windows account?\n\nThis setup installs program files only. Local generation needs Python 3.12 and configured models; the Vulkan renderer also needs the x64 Microsoft Visual C++ runtime and your GPU driver. No dependencies or models are downloaded.",
                                       "ODDTAKE Setup",MessageBoxButtons.OKCancel)!=DialogResult.OK)return 1;
                    string parent=null;
                    var location=MessageBox.Show("Use the standard per-user install folder?\n\nYes: standard folder. No: choose a private folder.",
                                                 "ODDTAKE Setup",MessageBoxButtons.YesNoCancel);
                    if(location==DialogResult.Cancel)return 1;
                    if(location==DialogResult.No){
                        using(var chooser=new FolderBrowserDialog()){
                            chooser.Description="Choose an existing private parent. Setup creates a new ODDTAKE folder inside it.";
                            chooser.ShowNewFolderButton=false;
                            if(chooser.ShowDialog()!=DialogResult.OK)return 1;
                            parent=chooser.SelectedPath;
                        }
                    }
                    var paths=InstallPaths.Live(parent,false);
                    bool desktop=MessageBox.Show("Also create ODDTAKE (Installed) on the desktop? Your current shortcuts won't be touched.",
                                                 "ODDTAKE Setup",MessageBoxButtons.YesNo)==DialogResult.Yes;
                    Stream payload=Assembly.GetExecutingAssembly().GetManifestResourceStream("ODDTAKERelease");
                    if(payload==null)throw new IOException("The embedded release payload is missing.");
                    Install(paths,desktop,payload);
                    MessageBox.Show("ODDTAKE installed. Open it from the Start menu.\n\n"+paths.Root,"ODDTAKE Setup");
                    return 0;
                #endif
                }finally{mutex.ReleaseMutex();}
            }
        }catch(Exception e){
        #if FIXTURE
            Console.Error.WriteLine(e.Message);
        #else
            MessageBox.Show(e.Message,"ODDTAKE Setup",MessageBoxButtons.OK,MessageBoxIcon.Error);
        #endif
            return 2;
        }
    }
}

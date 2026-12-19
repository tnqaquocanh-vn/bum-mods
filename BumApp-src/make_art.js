// Draws the app's icon and the pictures of the mods (own vector drawings). usage: node make_art.js
const fs=require("fs"),path=require("path"),cp=require("child_process");process.chdir(__dirname);fs.mkdirSync("build/art",{recursive:true});
let seed=7;const rnd=()=>(seed=(seed*16807)%2147483647)/2147483647;
const grad=(stops,a="0,0",b="0,1")=>`<LinearGradientBrush StartPoint="${a}" EndPoint="${b}">${stops.map(([c,o])=>`<GradientStop Color="${c}" Offset="${o}"/>`).join("")}</LinearGradientBrush>`;
const rect=(x,y,w,h,fill,r=0,extra="")=>`<Rectangle Canvas.Left="${x}" Canvas.Top="${y}" Width="${w}" Height="${h}" RadiusX="${r}" RadiusY="${r}" ${extra} ${fill[0]=="<"?`><Rectangle.Fill>${fill}</Rectangle.Fill></Rectangle>`:`Fill="${fill}"/>`}`;
const ell=(cx,cy,r,fill,extra="")=>`<Ellipse Canvas.Left="${cx-r}" Canvas.Top="${cy-r}" Width="${2*r}" Height="${2*r}" ${extra} ${fill[0]=="<"?`><Ellipse.Fill>${fill}</Ellipse.Fill></Ellipse>`:`Fill="${fill}"/>`}`;
const pth=(d,fill,extra="")=>`<Path Data="${d}" Fill="${fill}" ${extra}/>`;
const line=(d,c,w,extra="")=>`<Path Data="${d}" Stroke="${c}" StrokeThickness="${w}" StrokeStartLineCap="Round" StrokeEndLineCap="Round" ${extra}/>`;
const glow=(cx,cy,r,c)=>ell(cx,cy,r,`<RadialGradientBrush><GradientStop Color="${c}" Offset="0"/><GradientStop Color="#00${c.slice(-6)}" Offset="1"/></RadialGradientBrush>`);
const txt=(s,x,y,size,c,w=400,extra="")=>`<TextBlock Text="${s}" Canvas.Left="${x-w/2}" Canvas.Top="${y-size*.68}" Width="${w}" TextAlignment="Center" FontFamily="Segoe UI" FontWeight="Bold" FontSize="${size}" Foreground="${c}" ${extra}/>`;
function palm(x,y,h,c,lean=1){const tx=x+lean*h*.16,ty=y-h;let s=line(`M${x},${y} Q${x-lean*h*.04},${y-h*.55} ${tx},${ty}`,c,h*.035);
 for(const [a,l] of [[-172,.42],[-150,.46],[-122,.4],[-95,.33],[-62,.4],[-32,.46],[-8,.42],[14,.3],[168,.3]]){const r=a*Math.PI/180,L=l*h,ex=tx+Math.cos(r)*L,ey=ty+Math.sin(r)*L*.55+L*.42,mx=tx+Math.cos(r)*L*.55,my=ty+Math.sin(r)*L*.75-L*.05;
  s+=pth(`M${tx},${ty} Q${mx},${my-L*.07} ${ex},${ey} Q${mx},${my+L*.16} ${tx},${ty+h*.02} Z`,c)}return s}
function city(x0,x1,base,max,c,win){let s="",x=x0;while(x<x1){const w=26+rnd()*52,h=max*(.28+rnd()*.72);s+=rect(x.toFixed(0),(base-h).toFixed(0),(w+1).toFixed(0),h.toFixed(0),c);
  if(win)for(let i=0;i<h*w/420;i++)if(rnd()<.55)s+=rect((x+5+Math.floor(rnd()*(w-10)/8)*8).toFixed(0),(base-h+8+Math.floor(rnd()*(h-16)/11)*11).toFixed(0),3,5,win[Math.floor(rnd()*win.length)],0,`Opacity="${(.4+rnd()*.6).toFixed(2)}"`);
  x+=w}return s}
function sunset(w,h,o={}){const hz=h*.66,cx=w*(o.sun??.62),r=h*.27;let s=rect(0,0,w,h,grad([["#1B1040",0],["#5A1F6E",.28],["#C93A7C",.48],["#FF8A5C",.62],["#FFC27A",.67]]));
 for(let i=0;i<60;i++)s+=ell((rnd()*w).toFixed(0),(rnd()*h*.3).toFixed(0),(.6+rnd()*1.2).toFixed(1),"#FFFFFF",`Opacity="${(rnd()*.7).toFixed(2)}"`);
 s+=glow(cx,hz-r*.5,r*2.6,"#88FFB070")+ell(cx,hz-r*.45,r,grad([["#FFE39A",0],["#FF9F5C",.45],["#FF4F86",1]]));
 for(let i=0;i<5;i++)s+=rect(cx-r,hz-r*.5+i*r*.2,2*r,2+i*2.2,"#E2587E",0,'Opacity="0.75"');
 for(const [x,y,l] of [[.08,.36,.2],[.3,.43,.16],[.78,.3,.18],[.86,.45,.12]])s+=rect(w*x,h*y,w*l,h*.012,"#FFD0A8",h*.006,'Opacity="0.30"');
 s+=city(0,w,hz,h*.26,"#4A1B5E")+city(0,w*.42,hz,h*.4,"#2A1245",["#FFD28A","#FF8FB0","#8FE3FF"])+city(w*.8,w,hz,h*.36,"#2A1245",["#FFD28A","#FF8FB0","#8FE3FF"]);
 s+=rect(0,hz,w,h-hz,grad([["#C2457F",0],["#5A1F6E",.35],["#160C2C",1]]));
 for(let i=0;i<26;i++){const y=hz+4+i*i*.32*(h/450),l=r*(.5+rnd()*1.3);s+=rect((cx-l+rnd()*r*.5).toFixed(0),y.toFixed(0),(l*1.6).toFixed(0),(1.5+i*.12).toFixed(1),"#FFC27A",1,`Opacity="${(.65-i*.022).toFixed(2)}"`)}
 return s}
const cv=(w,h,s)=>`<Canvas xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Width="${w}" Height="${h}" ClipToBounds="True">${s}</Canvas>`;
const out=(n,w,h,s)=>fs.writeFileSync(`build/art/${n}.xaml`,cv(w,h,s));
const dark="#120926";
// banner
{const w=1500,h=560;out("banner",w,h,sunset(w,h,{sun:.68})+pth(`M0,${h} L0,${h*.93} Q${w*.3},${h*.86} ${w*.6},${h*.92} T${w},${h*.88} L${w},${h} Z`,dark)+palm(w*.46,h*.95,h*.62,dark)+palm(w*.53,h*.95,h*.45,dark,-1)+palm(w*.9,h*.95,h*.8,dark,-1)+palm(w*.965,h*.95,h*.58,dark))}
// gauge
{const w=800,h=450,cx=400,cy=250,R=165,P=(a,r)=>{const t=a*Math.PI/180;return (cx+Math.cos(t)*r).toFixed(1)+","+(cy+Math.sin(t)*r).toFixed(1)},arc=(a,b,r)=>`M${P(a,r)} A${r},${r} 0 ${b-a>180?1:0} 1 ${P(b,r)}`;
 let s=`<Canvas Width="${w}" Height="${h}"><Canvas.Effect><BlurEffect Radius="9"/></Canvas.Effect>${sunset(w,h,{sun:.5})}</Canvas>`+rect(0,0,w,h,"#8C0E0820")+palm(70,470,330,dark)+palm(740,470,370,dark,-1);
 s+=glow(cx,cy,260,"#55FF6B8B")+ell(cx,cy,R+22,"#E60D1019")+line(arc(135,405,R),"#333A4C",16);
 s+=`<Path Data="${arc(135,322,R)}" StrokeThickness="16" StrokeStartLineCap="Round" StrokeEndLineCap="Round"><Path.Stroke>${grad([["#FF6B8B",0],["#FF9F5C",1]],"0,0","1,0")}</Path.Stroke><Path.Effect><DropShadowEffect Color="#FF6B8B" BlurRadius="26" ShadowDepth="0"/></Path.Effect></Path>`;
 for(let i=0;i<=9;i++){const a=135+i*30;s+=line(`M${P(a,R-18)} L${P(a,R-32)}`,i>7?"#FF6B8B":"#AEB6C4",3)}
 s+=txt("128",cx,cy-4,96,"#FFFFFF")+txt("KM/H",cx,cy+52,20,"#9AA4B2")+rect(cx-78,cy+80,156,38,"#1C2130",10)+txt("001284.6",cx,cy+98,23,"#FFC79A");
 s+=`<Path Data="M${cx-228},${cy} h-26 m10,-11 l-11,11 l11,11 M${cx+228},${cy} h26 m-10,-11 l11,11 l-11,11" Stroke="#6FE0B0" StrokeThickness="6" StrokeLineJoin="Round"/>`;out("gauge",w,h,s)}
// clear picture: before | after
{const w=800,h=450;seed=7;const sc=()=>{seed=11;return sunset(w,h,{sun:.5})+pth(`M0,450 L0,418 Q300,392 800,420 L800,450 Z`,dark)+palm(150,430,300,dark)+palm(660,430,330,dark,-1)};
 let s=sc()+`<Canvas Width="${w}" Height="${h}" Clip="M0,0 H400 V450 H0 Z">${sc()}${rect(0,0,w,h,"#7A3A2E08")}${rect(0,0,w,h,"#66100A06")}${rect(0,0,w,h,`<RadialGradientBrush RadiusX="0.75" RadiusY="0.8"><GradientStop Color="#00000000" Offset="0.45"/><GradientStop Color="#E6000000" Offset="1"/></RadialGradientBrush>`)}${rect(0,0,w,70,grad([["#CC000000",0],["#00000000",1]]))}${rect(0,380,w,70,grad([["#00000000",0],["#CC000000",1]]))}</Canvas>`;
 s+=rect(398,0,4,h,"#FFFFFF")+ell(400,225,27,"#FFFFFF")+`<Path Data="M392,215 l-10,10 l10,10 M408,215 l10,10 l-10,10" Stroke="#C93A7C" StrokeThickness="5" StrokeStartLineCap="Round" StrokeEndLineCap="Round" StrokeLineJoin="Round"/>`;out("clean",w,h,s)}
// colour look: a road under palms, as the game shows it | as the look shows it
{const w=800,h=450;const sc=(p)=>{seed=23;let s=rect(0,0,w,h,grad([[p.s1,0],[p.s2,.6]]))+glow(600,96,230,p.sun)+ell(600,96,34,p.disc);
 for(const [x,y,l] of [[90,92,170],[190,74,120],[420,120,190],[660,170,150]])for(let i=0;i<5;i++)s+=ell(x+i*l/5,y-Math.sin(i/4*Math.PI)*15,14+Math.sin(i/4*Math.PI)*13,p.cloud);
 s+=pth("M0,272 Q120,206 260,240 T520,226 T800,250 L800,320 L0,320 Z",p.far)+pth("M0,290 Q160,250 330,276 T640,262 T800,282 L800,340 L0,340 Z",p.mid);
 s+=rect(0,296,w,154,grad([[p.g1,0],[p.g2,1]]))+pth("M372,296 L428,296 L700,450 L100,450 Z",p.road)+pth("M372,296 L366,296 L72,450 L100,450 Z M428,296 L434,296 L728,450 L700,450 Z",p.edge);
 for(const [y,q] of [[306,1],[324,1.7],[350,2.7],[388,4.2],[432,6]])s+=pth(`M${400-q},${y} L${400+q},${y} L${400+q*1.35},${y+q*5} L${400-q*1.35},${y+q*5} Z`,p.mark);
 for(let i=0;i<46;i++){const r=10+rnd()*20,left=rnd()<.5,d=rnd(),x=left?330-d*340:470+d*340;s+=ell(x.toFixed(0),(296+d*26-r*.4).toFixed(0),r.toFixed(0),i%3?p.b1:p.b2)}
 return s+palm(66,438,330,p.tree)+palm(232,372,210,p.tree)+palm(744,440,350,p.tree,-1)+palm(580,366,200,p.tree,-1)};
 const flat={s1:"#8FB0C4",s2:"#C6D3D6",sun:"#33FFFFFF",disc:"#EEF2EE",cloud:"#DDE4E6",far:"#8FA5A3",mid:"#7E9A86",g1:"#86A37E",g2:"#6E8C68",road:"#80868A",edge:"#A3A79E",mark:"#D2D2BE",b1:"#6C8F6C",b2:"#7FA27A",tree:"#4B6253"};
 const film={s1:"#1F6FB8",s2:"#BFE0EE",sun:"#AAFFE9B0",disc:"#FFFBEA",cloud:"#FFFFFF",far:"#5F8496",mid:"#4A6A3C",g1:"#6E7F36",g2:"#333D16",road:"#37343A",edge:"#A8874F",mark:"#FFD98A",b1:"#3F5A22",b2:"#5C7A2C",tree:"#1B1E12"};
 let s=sc(film)+`<Canvas Width="${w}" Height="${h}" Clip="M0,0 H400 V450 H0 Z">${sc(flat)}</Canvas>`;
 s+=rect(398,0,4,h,"#FFFFFF")+ell(400,225,27,"#FFFFFF")+`<Path Data="M392,215 l-10,10 l10,10 M408,215 l10,10 l-10,10" Stroke="#C93A7C" StrokeThickness="5" StrokeStartLineCap="Round" StrokeEndLineCap="Round" StrokeLineJoin="Round"/>`;out("colour",w,h,s)}
// icon
for(const n of [16,20,24,32,40,48,64,256]){const k=n/256,small=n<40;let s=`<Canvas Width="256" Height="256" Clip="M${small?"0,56 A56,56 0 0 1 56,0 H200 A56,56 0 0 1 256,56 V200 A56,56 0 0 1 200,256 H56 A56,56 0 0 1 0,200 Z":"8,62 A54,54 0 0 1 62,8 H194 A54,54 0 0 1 248,62 V194 A54,54 0 0 1 194,248 H62 A54,54 0 0 1 8,194 Z"}"><Canvas.RenderTransform><ScaleTransform ScaleX="${k}" ScaleY="${k}"/></Canvas.RenderTransform>`;
 s+=rect(0,0,256,256,grad([["#2B1458",0],["#6A2175",.55],["#1A0D33",1]]))+(small?"":glow(128,128,150,"#66FF9F5C"))+ell(128,128,small?108:96,grad([["#FFD98A",0],["#FF9F5C",.4],["#FF4F86",1]]));
 if(!small){for(let i=0;i<4;i++){const y=160+i*17,c=Math.sqrt(97*97-(y-128)**2);s+=rect((128-c).toFixed(1),y,(2*c).toFixed(1),4+i*2.5,"#5A1C6C")}}
 // the B: two bowls, drawn as one solid letter
 s+=`<Path Fill="#FFFFFF" Data="F1 M84,62 H140 C171,62 188,77 188,99 C188,112 181,121 171,126 C186,131 195,142 195,159 C195,183 176,197 144,197 H84 Z M113,87 V115 H138 C152,115 158,110 158,101 C158,92 152,87 138,87 Z M113,139 V171 H142 C157,171 164,166 164,155 C164,144 157,139 142,139 Z">${small?"":`<Path.Effect><DropShadowEffect BlurRadius="${18}" ShadowDepth="4" Opacity="0.55" Color="#1A0530"/></Path.Effect>`}</Path></Canvas>`;out("icon"+n,n,n,s)}
fs.writeFileSync("build/art/r.ps1",`Add-Type -AssemblyName PresentationFramework
Get-ChildItem '${path.resolve("build/art")}' -Filter *.xaml | ForEach-Object { $v=[Windows.Markup.XamlReader]::Parse([IO.File]::ReadAllText($_.FullName)); $s=New-Object Windows.Size $v.Width,$v.Height; $v.Measure($s); $v.Arrange((New-Object Windows.Rect $s)); $v.UpdateLayout()
$b=New-Object Windows.Media.Imaging.RenderTargetBitmap ([int]$v.Width),([int]$v.Height),96,96,([Windows.Media.PixelFormats]::Pbgra32); $b.Render($v)
if($_.BaseName -like 'icon*'){$e=New-Object Windows.Media.Imaging.PngBitmapEncoder;$x='.png'}else{$e=New-Object Windows.Media.Imaging.JpegBitmapEncoder;$e.QualityLevel=90;$x='.jpg'}
$e.Frames.Add([Windows.Media.Imaging.BitmapFrame]::Create($b)); $f=[IO.File]::Create($_.FullName.Replace('.xaml',$x)); $e.Save($f); $f.Close() }`);
cp.execFileSync("powershell",["-STA","-NoProfile","-ExecutionPolicy","Bypass","-File","build/art/r.ps1"],{stdio:"inherit"});
const sizes=[16,20,24,32,40,48,64,256],png=sizes.map(n=>fs.readFileSync(`build/art/icon${n}.png`));const hd=Buffer.alloc(6+16*sizes.length);hd.writeUInt16LE(1,2);hd.writeUInt16LE(sizes.length,4);let at=hd.length;
sizes.forEach((n,i)=>{const o=6+16*i;hd[o]=n&255;hd[o+1]=n&255;hd.writeUInt16LE(1,o+4);hd.writeUInt16LE(32,o+6);hd.writeUInt32LE(png[i].length,o+8);hd.writeUInt32LE(at,o+12);at+=png[i].length});
fs.writeFileSync("art/icon.ico",Buffer.concat([hd,...png]));fs.copyFileSync("build/art/icon256.png","art/icon.png");for(const n of ["banner","gauge","clean","colour"])fs.copyFileSync(`build/art/${n}.jpg`,`art/${n}.jpg`);

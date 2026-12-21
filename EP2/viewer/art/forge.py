"""Arena II • Northstar miniatures. Run with Blender in background, factory startup.
Arguments after -- are optional asset names, --draft, --publish and --render.
All authoring distances are in miniature units. Front is -Y. +Z is up.
"""
import bpy, bmesh, math, random, sys, json, struct, zlib, base64
from math import sin,cos,pi,tau,sqrt
from mathutils import Vector as V, Matrix, Euler
from collections import defaultdict
from pathlib import Path

ROOT=Path(__file__).parent
args=sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else []
scene=bpy.context.scene
bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene
bpy.context.preferences.filepaths.save_version=0
Z=V((0,0,1)); X=V((1,0,0)); Y=V((0,1,0))
swatches={}
materials={}
def linear(col):
    def cv(n):
        v=int(n,16)/255
        return v/12.92 if v<=.04045 else ((v+.055)/1.055)**2.4
    return tuple(cv(col[i:i+2]) for i in (0,2,4))
def paint(name,col,metal=0,rough=.6,grain=0):
    swatches[name]=[col,metal,rough]
    m=materials[name]=bpy.data.materials.new(name)
    m.use_nodes=True
    tree=m.node_tree
    bs=tree.nodes.get("Principled BSDF")
    bs.inputs["Metallic"].default_value=metal
    bs.inputs["Roughness"].default_value=rough
    clr=linear(col)
    m.diffuse_color=bs.inputs['Base Color'].default_value=(*clr,1)
    if grain:
        def node(ty,x,y):
            n=tree.nodes.new('ShaderNode'+ty); n.location=(x,y);return n
        coord=node('TexCoord',-1150,150)
        noise=node('TexNoise',-810,100)
        noise.inputs['Scale'].default_value=grain
        noise.inputs['Detail'].default_value=3.4
        noise.inputs['Roughness'].default_value=.72
        tree.links.new(coord.outputs['Object'],noise.inputs['Vector'])
        ramp=node('ValToRGB',-550,230)
        for e,v,p in zip(ramp.color_ramp.elements,[.58,1.32],[.26,.76]):
            e.position=p;e.color=(*[c*v for c in clr],1)
        tree.links.new(noise.outputs['Fac'],ramp.inputs[0])
        tree.links.new(ramp.outputs[0],bs.inputs['Base Color'])
        b=node('Bump',-280,-130);b.inputs['Strength'].default_value=.24
        b.inputs['Distance'].default_value=.24/grain
        tree.links.new(noise.outputs['Fac'],b.inputs['Height'])
        tree.links.new(b.outputs[0],bs.inputs['Normal'])
    return name

steel=paint('Plate','778da3',.81,.30,125)
white=paint('Argent','e7f7ff',.77,.205)
ink=paint('Gunmetal','253345',.7,.34,135)
mail=paint('Mail','394358',.68,.48,220)
black=paint('Shadow','100e17',.14,.55)
team=paint('Field','1243a4',.04,.53,154)
light=paint('Azure','3683d8',.08,.44,154)
deep=paint('Indigo','0c1e52',.04,.58,142)
ivory=paint('Ivory','fff6db',.08,.42,115)
snow=paint('Plume','faffff',.06,.33)
age=paint('Dynasty','e6ae48',.8,.27)
leather=paint('Harness','4b251a',.08,.48,82)
hide=paint('Bay','6e3423',.04,.52,120)
mane=paint('Mane','25181d',0,.58,130)
oak=paint('Walnut','824122',.02,.52,26)
cedar=paint('Elm','ba7136',.01,.57,43)
rope=paint('Hemp','d2ac76',0,.69,106)
slate=paint('Slate','19324e',.22,.46,46)
mortar=paint('Mortar','63574e',0,.88,40)
stone=[paint('Ashlar %d'%i,c,0,.73,22) for i,c in enumerate(['b7aa91','a99a80','c2b69e','cfbea0','998e79','dfcfaf'])]
buffer=defaultdict(lambda:[[],[],[]])
def part(name,joint=0):
    global group
    group=(name,joint)
def mesh(mat,verts,faces,smooth=False):
    vs,fs,sh=buffer[group,mat]
    n=len(vs)
    vs.extend(tuple(v) for v in verts)
    fs.extend(tuple(i+n for i in face) for face in faces)
    sh.extend(smooth if isinstance(smooth,list) else [smooth]*len(faces))
def strip(mat,rows,closed=True,caps=True,smooth=True):
    n=len(rows[0]);m=len(rows)
    v=sum(rows,[]);f=[]
    for j in range(m-1):
        for i in range(n-int(not closed)):
            a=j*n+i;b=j*n+(i+1)%n;f.append((a,b,b+n,a+n))
    sm=[smooth]*len(f)
    if caps:
        f.extend([tuple(reversed(range(n))),tuple(range((m-1)*n,m*n))]);sm.extend([False,False])
    mesh(mat,v,f,sm)
def sides(n):
    return n if fine else max(5,round(n*.48))
def loft(mat,rows,n=24,offset=0,smooth=True):
    # Ring centre (x,y,z), two radii, optional front/back lean.
    n=sides(n);rings=[]
    for x,y,z,w,d,*tilt in rows:
        rings.append([(x+w*cos(a),y+d*sin(a),z+(tilt[0] if tilt else 0)*sin(a)) for a in (i*tau/n+offset for i in range(n))])
    strip(mat,rings,smooth=smooth)
def orb(mat,p,r,n=16,rot=(0,0,0)):
    m=Euler(rot).to_matrix();l=max(4,sides(n)//2);n=sides(n);w,d,h=r if isinstance(r,tuple) else (r,)*3
    rings=[]
    for j in range(l+1):
        e=pi*(j/l-.5)*.998
        rings.append([V(p)+m@V((w*cos(a)*cos(e),d*sin(a)*cos(e),h*sin(e))) for a in (i*tau/n for i in range(n))])
    strip(mat,rings)
def frame(axis):
    a=V(axis).normalized()
    b=a.cross(Z if abs(a.z)<.95 else Y).normalized()
    return b,a.cross(b),a
def shaft(mat,a,b,r,s=None,n=14,sm=True):
    if s==None:s=r
    x,y,z=frame(V(b)-V(a));n=sides(n)
    strip(mat,[[V(p)+(x*cos(i*tau/n)+y*sin(i*tau/n))*k for i in range(n)] for p,k in [(a,r),(b,s)]],smooth=sm)
def pipe(mat,pts,r,n=10):
    pts=list(map(V,pts));rings=[];n=sides(n)
    old=None
    for j,p in enumerate(pts):
        axis=pts[min(j+1,len(pts)-1)]-pts[max(0,j-1)]
        a,b,c=frame(axis)
        if old is not None:
            b=c.cross(old).normalized();a=b.cross(c)
        old=a
        w=r[j] if isinstance(r,list) else r
        rings.append([p+(a*cos(i*tau/n)+b*sin(i*tau/n))*w for i in range(n)])
    strip(mat,rings)
def hoop(mat,p,r,t,axis=Z,n=32,ratio=1):
    a,b,c=frame(axis);n=sides(n)
    pipe(mat,[V(p)+r*(a*cos(i*tau/n)+ratio*b*sin(i*tau/n)) for i in range(n+1)],t,8)
def box(mat,p,size,rot=(0,0,0),edge=.009):
    m=rot if isinstance(rot,Matrix) else Euler(rot).to_matrix()
    x,y,z=[v/2 for v in size];b=min(edge,min(x,y,z)*.45) if fine else 0
    def row(h,r):
        i=x-r;j=y-r
        ring=[(-i,-j),(i,-j),(i,j),(-i,j)] if not b else [(-i+b,-j),(i-b,-j),(i,-j+b),(i,j-b),(i-b,j),(-i+b,j),(-i,j-b),(-i,-j+b)]
        return [V(p)+m@V((u,v,h)) for u,v in ring]
    strip(mat,[row(-z,b),row(b-z,0),row(z-b,0),row(z,b)] if b else [row(-z,0),row(z,0)],smooth=False)
def strut(mat,a,b,w,d=None,edge=.008):
    v=V(b)-V(a)
    box(mat,(V(a)+V(b))*.5,(w,d or w,v.length),v.to_track_quat('Z','Y').to_matrix(),edge)
def plate(mat,pts,delta):
    strip(mat,[list(map(V,pts)),[V(x)+V(delta) for x in pts]],smooth=False)
def banner(x,y,z,w,h,trim,angle=0):
    def point(t,j):
        s=w*t;v=.14*w*sin(8*t)*t
        return V((x+s*cos(angle)-v*sin(angle),y+s*sin(angle)+v*cos(angle),z-h*j+.085*w*sin(t*7)*t+.3*h*max(t-.7,0)*2*sin(j*pi)))
    for a,b,m in [(0,.072,trim),(.072,.92,team),(.92,1,trim)]:
        n=18 if fine else 7
        strip(m,[[point(i/n,j) for j in (a,b)] for i in range(n+1)],False,False,False)
    for xx in (.18,.28):
        strip(ivory,[[point(xx+u,j) for j in (.072,.92)] for u in (0,.045)],False,False,False)
def flush(label,collection):
    objs=[]
    for ((name,joint),mat),(vs,fs,smooth) in buffer.items():
        data=bpy.data.meshes.new(name)
        data.from_pydata(vs,[],fs)
        bm=bmesh.new();bm.from_mesh(data)
        for i,f in enumerate(bm.faces):f.smooth=smooth[i]
        bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
        bm.to_mesh(data);bm.free();data.update()
        o=bpy.data.objects.new(name+' • '+mat,data);data.materials.append(materials[mat])
        o["joint"]=joint
        collection.objects.link(o);objs.append(o)
    buffer.clear()
    return objs


def kite(p,size,turn,trim,tilt=.08):
    # Ridged kite shield with rolled border and a faceted polar star.
    m=Euler((tilt,0,turn)).to_matrix()
    def point(x,z,d):
        return V(p)+m@V((x*size,(.37*abs(x)-d)*size,z*size))
    profile=[(0,-.56),(.16,-.39),(.28,-.13),(.328,.12),(.32,.37),(.21,.405),(0,.435),(-.21,.405),(-.32,.37),(-.328,.12),(-.28,-.13),(-.16,-.39)]
    for q,mat,depth in [(1,ink,0),(.982,trim,.032),(.91,deep,.042),(.86,team,.048)]:
        for s in (-1,1):
            path=[(x*s,z) for x,z in profile[:7]]
            plate(mat,[point(q*x,q*z,depth) for x,z in path],m@V((0,.045*size,0)))
    for s in (-1,1):
        if fine:
            for a,b in zip(profile[:6],profile[1:7]):
                for t in [0,.5]:
                    x,z=[.945*(u*(1-t)+v*t) for u,v in zip(a,b)]
                    orb(ink,point(x*s,z,.036),.0095*size,8)
            for k in range(2):
                plate(ivory,[point(x*s,z-.064*k,.06) for x,z in [(.06,.024),(.235,.14),(.197,.048),(.096,-.01)]],m@V((0,.012*size,0)))
    outline=[]
    for i in range(16):
        a=i*tau/16
        r=.067 if i%2 else (.144 if i%4 else .237)
        outline.append(point(sin(a)*r,cos(a)*r*(1.38 if i!=8 else 1.65)+.046,.074))
    mesh(ivory,outline+[point(0,.046,.127)],[(16,i,(i+1)%16) for i in range(16)])
    orb(trim,point(0,.046,.113),.052*size,12)
    orb(deep,point(0,.046,.147),.031*size,12)

def feather(x,y,z,h,fan,sweep):
    def pos(t):
        return V((x+fan*t**1.3,y+sweep*t**1.35,z+h*(sin(t*2.12)+.04*t)))
    rows=[]
    n=18 if fine else 7
    for j in range(n+1):
        t=j/n
        d=V((fan*.5,1,-1.6*t)).normalized()
        u=V((.6,0,0)) if abs(fan)<.09 else V((.95,.23,.0))
        w=(.044+.025*h)*sin(max(.002,t)*pi)**.68
        c=pos(t);rows.append([c-w*(d*.63+u),c+V((0,-.025,0)),c+w*(d*.63+u)])
    strip(snow,rows,False,False,True)
    if fine:
        pipe(ivory,[pos(j/n)+V((0,-.024,0)) for j in range(n+1)],.005,6)
        for j in range(3,n-1):
            for k in (0,2):shaft(snow,rows[j-2][1],rows[j][k],.007,.001,5)

def helm(z,rider):
    trim=white if rider else age
    part("04 • Great helm")
    loft(mail,[(0,0,z-.23,.215,.176),(0,0,z-.105,.161,.143),(0,0,z,.132,.138)])
    loft(ink,[(0,-.011,z-.136,.122,.13),(0,-.013,z-.026,.163,.168),(0,0,z+.085,.154,.146)])
    loft(steel,[(0,0,z+.03,.183,.192),(0,.007,z+.089,.177,.175),(0,.016,z+.163,.131,.137),(0,.018,z+.206,.067,.071),(0,.021,z+.215,.018,.024)],28)
    for s in (-1,1):
        # Cheek plates sweep up to a narrow visor slit.
        rows=[]
        for i in range(10):
            a=1.93*i/9
            u,v=sin(a)*s,cos(a)
            rows.append([(u*.139,-v*.177,z-.171+.053*(1-v)),(u*.166,-v*.24,z-.059+.036*(1-v)),(u*.171,-v*.214,z+.002+.022*(1-v))])
        strip(steel,rows,False,False)
        for j in (0,2):pipe(trim,[r[j] for r in rows],.008,8)
        if fine:
            for i in [1,2,3,4]:
                a=.155*i
                pipe(black,[(sin(a)*s*.157,-cos(a)*.225,z-.078),(sin(a)*s*.165,-cos(a)*.243,z-.053),(sin(a)*s*.17,-cos(a)*.226,z-.027)],.007,7)
        orb(trim,(s*.169,.008,z+.008),(.019,.035,.035),12)
    if not rider:
        loft(steel,[(0,0,z+.041,.235,.25),(0,0,z+.064,.225,.242),(0,0,z+.108,.163,.172)])
    for t in (-1,1):
        pipe(trim,[(t*.005,-.237,z-.056),(t*.011,-.224,z+.041),(t*.013,-.155,z+.132),(t*.008,-.066,z+.198),(t*.006,.022,z+.216)],.011)
    hoop(trim,(0,0,z+.047),.184 if rider else .233,.012,ratio=1.065)
    if rider:
        shaft(ink,(0,.018,z+.179),(0,.018,z+.275),.054,.037)
        hoop(white,(0,.018,z+.254),.046,.012)
        for i in range(-3,4):
            feather(0,.02,z+.238,.381-abs(i)*.051,.085*i,.39+.078*i)
    else:
        shaft(age,(0,.019,z+.209),(0,.019,z+.239),.035,.025)
        orb(age,(0,.019,z+.235),.025)
        pipe(team,[(0,.019,z+.24),(0,.11,z+.29),(0,.245,z+.199),(0,.283,z+.107)],[.026,.059,.044,.003])

def cape(z,riding):
    part("03 • Mantle")
    def pt(t,u):
        return V((u*(.28+.23*t)+.058*sin(4*t),.105+(.849 if riding else .42)*t+.07*sin(u*12+t*2)*(.22+t)-.064*u*u,z+1.418-t*(.44 if riding else 1.03)-.055*u*u+.05*sin(8*u+t)*t))
    n=26 if fine else 12
    for l,h,c in [(0,.91,team),(.91,.935,ivory),(.935,1,deep)]:
        strip(c,[[pt(l+(h-l)*i/8,2*j/n-1) for j in range(n+1)] for i in range(9)],False,False)
    for s in (-1,1):pipe(white if riding else age,[pt(i/14,s) for i in range(15)],.012)

def warrior(riding):
    z=.613 if riding else 0
    trim=white if riding else age
    part("01 • Sabatons")
    for s in (-1,1):
        if riding:
            hip=(s*.155,.028,1.486);knee=(s*.376,-.236,1.179);heel=(s*.407,-.042,.787)
        else:
            hip=(s*.129,0,.863);knee=(s*.188,-.095-s*.137,.48);heel=(s*.255,.047-s*.212,.11)
        a,b,c=map(V,(hip,knee,heel))
        leg=1 if s<0 else 2
        part("01 • Thigh",0 if riding else leg)
        shaft(deep,a,b,.141,.104)
        part("01 • Sabatons",0 if riding else leg+4)
        shaft(leather,b,c,.09,.067)
        for f,g,r,d in [(.08,.36,.1,.096),(.37,.85,.097,.066),(.86,.97,.079,.078)]:
            shaft(steel,b.lerp(c,f),b.lerp(c,g),r,d)
            shaft(trim,b.lerp(c,g-.032),b.lerp(c,g),d+.005,d+.005)
        orb(ink,b,(.119,.122,.112))
        orb(steel,b+V((0,-.053,0)),(.123,.095,.102))
        orb(trim,b+V((s*.103,-.075,0)),.026,10)
        box(leather,c+V((0,-.035,-.076)),(.171,.318,.06),edge=.017)
        orb(ink,c+V((0,-.039,-.027)),(.088,.167,.079))
        for i in range(3):
            orb(steel,c+V((0,-.076-.044*i,-.008-i*.011)),(.086-i*.004,.052,.065-.008*i),12)
        if riding:
            pipe(white,[c+V((s*.069,-.123,.127)),c+V((s*.102,-.123,-.096)),c+V((-s*.105,-.123,-.096)),c+V((-s*.084,-.123,.129))],.014)
            strut(leather,c+V((s*.071,-.123,.12)),(s*.335,.075,1.375),.03,.05)
    part("02 • Cuirass")
    cape(z,riding)
    part("02 • Cuirass")
    def band(mat,h1,h2,w1,w2,d1,d2):
        loft(mat,[(0,0,h1+z,w1,d1),(0,0,h2+z,w2,d2)])
    if not riding:
        band(mail,.641,.99,.307,.213,.216,.156)
        for j in range(3):
            band(steel,.715+.074*j,.798+.074*j,.312-j*.026,.286-j*.026,.215-.014*j,.196-.014*j)
            band(trim,.714+.074*j,.73+.074*j,.313-j*.026,.312-j*.026,.22-.014*j,.212-.014*j)
        plate(team,[(-.132,-.216,.98),(.128,-.216,.98),(.155,-.26,.579),(.046,-.273,.469),(-.156,-.258,.55)],(0,.014,0))
        for s in (-1,1):strut(ivory,(s*.097,-.221,.974),(s*.119,-.274,.55),.016)
    band(ink,.87,1.426,.216,.262,.159,.129)
    loft(steel,[(0,0,z+.942,.202,.154),(0,-.016,z+1.15,.248,.181),(0,-.017,z+1.29,.298,.199),(0,0,z+1.37,.279,.173),(0,0,z+1.445,.159,.146)])
    for i in range(3):
        h=.975+.054*i
        band(steel,h,h+.064,.222+.015*i,.231+.015*i,.188+i*.014,.199+i*.014)
        band(trim,h,h+.013,.228+.015*i,.227+.015*i,.194+i*.014,.196+i*.014)
    band(leather,.912,.998,.237,.232,.195,.19)
    box(trim,(0,-.199,z+.955),(.125,.032,.081))
    box(ink,(0,-.222,z+.955),(.075,.022,.048))
    for s in (-1,1):
        pipe(trim,[(0,-.224,z+1.16),(.119*s,-.207,z+1.242),(.218*s,-.156,z+1.365)],.012)
        orb(white,(.183*s,-.151,z+1.344),(.041,.029,.041))
    for h in (1.396,1.443):
        hoop(team,(0,0,z+h),.195,.046,ratio=.92)
    helm(z+1.611,riding)
    part("05 • Vambraces")
    for s in (-1,1):
        part("05 • Vambraces",9 if s<0 else 10)
        a=V((s*.299,0,z+1.304));b=V((s*.411,.012,z+1.003))
        c=V((.306,-.312,z+1.101)) if s>0 else V((-.498,-.282,z+1.181))
        if s<0 and not riding:b=V((-.484,.016,1.124));c=V((-.551,-.298,1.251))
        shaft(mail,a,b,.124,.085)
        for j in range(3):
            m=a.lerp(b,.34-.18*j)
            orb(steel,m,(.144+j*.012,.173+j*.01,.121+j*.014))
            hoop(trim,m-V((0,0,.019)),.145+j*.012,.011,ratio=1.18)
        orb(ink,b,.109)
        shaft(steel,b,c,.11,.079)
        for u in (.13,.78,.87):shaft(trim,b.lerp(c,u),b.lerp(c,u+.051),.119-u*.033)
        orb(leather,c,.092,14)
        for j in range(4):
            orb(steel,c+V((s*.049,-.043,(j-1.5)*.035)),(.049,.06,.024),10)
        if s>0:
            part("06 • Escutcheon",10)
            kite((.396,-.432,z+1.057),.81 if riding else 1.067,.49 if riding else .32,trim,-.11)
        elif riding:
            part("07 • Lance",9)
            d=V((-.205,-.862,.797)).normalized()
            def at(t):return c+d*t
            shaft(oak,at(-.775),at(1.75),.056,.027)
            shaft(white,at(-.82),at(-.735),.052,.064)
            shaft(steel,at(.151),at(.354),.143,.041,18)
            shaft(white,at(.151),at(.173),.149,.149,22)
            for j in range(11):
                t=.325+j*.126
                shaft(white if j%2 else team,at(t),at(t+.126),.052-j*.002,.05-j*.002)
            shaft(ink,at(1.69),at(1.83),.045,.04)
            shaft(white,at(1.81),at(2.15),.079,.002,6,False)
            banner(*at(1.66),.62,.147,white,1.44)
        else:
            part("07 • Falchion",9)
            d=V((-.32,-.247,.978)).normalized();u=V((.95,-.11,.28)).normalized();v=d.cross(u)
            def at(t):return c+d*t
            shaft(leather,at(-.22),at(.19),.033)
            orb(trim,at(-.218),(.057,.051,.061))
            pipe(trim,[at(.186)-u*.19,at(.137)-u*.093,at(.146),at(.137)+u*.093,at(.186)+u*.19],.024)
            orb(trim,at(.156),.055)
            blade=[]
            for t,w in [(.18,.066),(.38,.058),(.791,.069),(.914,.052),(1.07,.002)]:
                q=at(t)+u*(t*t*.063)
                blade.append([q+u*w,q+v*.018,q-u*w,q-v*.018])
            strip(white,blade,smooth=False)
            pipe(steel,[r[3] for r in blade[:4]],.007)


def horse():
    part("08 • Destrier")
    # Barrel, haunch, shoulder and the arched neck.
    orb(hide,(0,.055,1.004),(.329,.777,.387),28)
    orb(hide,(0,.476,1.018),(.342,.389,.398),24)
    orb(hide,(0,-.407,1.066),(.304,.341,.376),24)
    loft(hide,[(0,-.372,.962,.246,.245),(0,-.47,1.172,.291,.324),(0,-.59,1.389,.239,.275),(0,-.693,1.613,.184,.248),(0,-.769,1.76,.124,.19),(0,-.848,1.827,.101,.117)])
    for s in (-1,1):
        for front in (True,False):
            lifted=front and s==1
            x=s*.19
            if front:
                a=(x,-.43,1.046);b=(x,-.4,.704)
                c=(x,-.56 if lifted else -.404,.534);d=(x,-.387 if lifted else -.437,.299 if lifted else .162)
            else:
                a=(x,.55,1.035);b=(x,.36+s*.09,.703)
                c=(x,.635+s*.151,.509);d=(x,.565+s*.224,.155)
            a,b,c,d=map(V,(a,b,c,d))
            leg=(3 if front else 1)+(s>0)
            part("08 • Destrier",leg)
            orb(hide,a,(.151,.202,.271))
            shaft(hide,a,b,.158,.096)
            shaft(hide,b,c,.094,.065)
            part("08 • Cannon bone",leg+4)
            orb(hide,c,.076)
            shaft(mane,c,d,.057,.043)
            orb(mane,d,.056)
            shaft(ivory,d.lerp(c,.22),d,.051,.055)
            e=d+V((0,-.046,-.081))
            shaft(hide,d,e,.049,.058)
            loft(ink,[(x,e.y-.026,e.z-.073,.087,.108),(x,e.y-.022,e.z-.051,.086,.11),(x,e.y,e.z+.021,.066,.068)],14)
            part("08 • Destrier",leg)
            shaft(steel,b.lerp(c,.4),b.lerp(c,.93),.11,.087)
            shaft(white,b.lerp(c,.85),c,.091)
            part("08 • Cannon bone",leg+4)
            shaft(team,c.lerp(d,.12),c.lerp(d,.56),.072,.058)
            for t in (.14,.53):shaft(white,c.lerp(d,t),c.lerp(d,t+.06),.075-.021*t)
    part("08 • Destrier")
    for i in range(9):
        u=i/8
        pipe(mane,[(0,-.888+.473*u,1.833-.535*u),(.012,-.758+.497*u,1.89-.54*u),(.06,-.598+.506*u,1.72-.51*u)],[.038,.057,.003],10)
    part("09 • Barding")
    # Draped caparison with a scalloped, lined hem.
    for s in (-1,1):
        def pt(t,u):
            y=-.624+1.409*t
            w=.355+.014*cos(t*9)+.029*sin(28*t)*u
            return V((s*(w-.1*max(0,1-u*4)**2-.094*((t-.5)*2)**8),y,1.319-u*(.525+.068*cos(18.85*t)+.085*t)))
        n=40 if fine else 16
        for lo,hi,m in [(0,.787,team),(.787,.838,ivory),(.838,.971,deep),(.971,1,white)]:
            strip(m,[[pt(i/n,lo+j*(hi-lo)/5) for j in range(6)] for i in range(n+1)],False,False)
        for t in (.099,.881):
            kite((s*.383,-.624+1.409*t,1.073),.371,s*1.571,white)
        for i in range(6):
            y=.311+i*.084
            z=1.269-.017*i*i*.37
            pts=[(s*.383*sin(j*pi/16),y+sin(j*pi/16)*.023,z+.161*cos(j*pi/16)) for j in range(10)]
            strip(steel,[[V(p),V(p)+V((0,.116,-.032))] for p in pts],False,False)
            pipe(white,pts,.012,8)
        pipe(white,[(s*.367,-.435,1.193),(s*.282,-.68,1.032),(0,-.767,.91)],.039)
        pipe(ink,[(s*.378,-.411,1.135),(s*.296,-.684,.973),(0,-.773,.848)],.041)
    orb(white,(0,-.785,.947),(.081,.033,.092))
    orb(team,(0,-.814,.946),(.052,.026,.063))
    orb(leather,(0,.027,1.386),(.307,.387,.088))
    for i in range(6):
        u=i/6;rows=[]
        for v in (u,u+.207):
            y=-.437-.336*v;z=1.198+.544*v;w=.316-.158*v
            rows.append([(w*sin(t),y+.30*cos(t),z+.076*cos(t)) for t in (-2.41+4.82*j/18 for j in range(19))])
        strip(steel,rows,False,False)
        pipe(white,rows[0],.015)
        for s in (-1,1):orb(white,(s*(.319-.158*u),-.459-.336*u,1.226+.544*u),.018,8)
    part("10 • Chamfron")
    loft(hide,[(0,-1.181,1.328,.087,.104),(0,-1.177,1.381,.119,.119),(0,-1.124,1.5,.106,.142),(0,-.969,1.627,.149,.214),(0,-.915,1.769,.154,.174),(0,-.879,1.841,.122,.12)])
    orb(mane,(0,-1.191,1.347),(.113,.113,.073))
    for s in (-1,1):
        loft(hide,[(.092*s,-.87,1.794,.064,.078),(.117*s,-.866,1.938,.047,.044),(.133*s,-.896,2.011,.004,.008)],14)
        orb(black,(.144*s,-1.016,1.677),(.029,.044,.023))
        orb(snow,(.166*s,-1.035,1.68),.009,8)
        orb(black,(.082*s,-1.268,1.392),(.025,.024,.036))
        hoop(white,(s*.131,-1.148,1.425),.049,.011,X,16)
        pipe(leather,[(s*.135,-1.142,1.433),(s*.172,-.935,1.673),(s*.127,-.824,1.818)],.017)
        pipe(leather,[(s*.141,-1.145,1.422),(s*.203,-.897,1.387),(s*.219,-.598,1.439),(s*.259,-.292,1.695)],.012)
        pipe(white,[(s*.053,-1.275,1.493),(s*.088,-1.172,1.674),(s*.151,-1.047,1.766),(s*.134,-.936,1.84)],.018)
    for mat,z,y,w,d in [(leather,1.439,-1.152,.128,.157),(white,1.469,-1.144,.125,.153)]:
        loft(mat,[(0,y,z,w,d),(0,y+.011,z+.031,w,d)])
    rows=[]
    for z,y,w in [(1.47,-1.288,.044),(1.675,-1.164,.094),(1.77,-1.079,.164),(1.849,-.953,.132)]:
        rows.append([(-w,y+.045,z),(0,y-.029,z+.014),(w,y+.045,z)])
    strip(steel,rows,False,False,False)
    pipe(white,[r[1] for r in rows],.019)
    orb(team,(0,-1.151,1.732),(.052,.024,.073))
    for j in range(11 if fine else 4):
        u=j*.93
        pipe(mane if j%3 else leather,[(.04*cos(u),.741,1.221),(.063*cos(u),.96,1.144),(.11*cos(u),1.048,.933),(.065*cos(u)+.069,1.113,.648),(.09*cos(u)+.184,1.011+.065*sin(u),.275+.112*sin(u))],[.046,.059,.052,.05,.005])
    warrior(True)

def artillery():
    part("01 • Oak carriage")
    for s in (-1,1):
        x=s*.425
        box(oak,(x,0,.501),(.151,2.146,.175))
        box(cedar,(x,0,.598),(.164,2.12,.043))
        for j in (-1,1):
            y=j*.734
            box(ink,(x,y,.524),(.183,.213,.208))
            box(white,(x,y,.639),(.188,.126,.024))
            shaft(ink,(-.822,y,.39),(.822,y,.39),.075)
            part("02 • Spoked wheels",1 if y>0 else 2)
            wheel=V((.695*s,y,.387))
            for k in range(12 if fine else 8):
                a=tau*k/(12 if fine else 8);v=V((0,cos(a),sin(a)))
                strut(cedar,wheel+v*.067,wheel+v*.314,.046,.051)
                if fine:orb(white,wheel+v*.342+X*.071*s,.015,8)
            for r,t,m in [(.324,.062,oak),(.368,.024,ink),(.288,.014,cedar)]:
                hoop(m,wheel,r,t,X)
            for k in (-1,1):hoop(white,wheel+X*s*k*.056,.349,.016,X)
            for a,b,r,m in [(-.106,.106,.118,oak),(.078,.124,.106,steel),(.119,.149,.076,white),(.146,.175,.049,ink)]:
                shaft(m,wheel+X*a*s,wheel+X*b*s,r,n=12)
            part("01 • Oak carriage")
        for j in (-1,1):
            strut(oak,(x,j*.882,.57),(.226*s,0,1.033),.134)
        for y in (-.92,0,.92):
            box(ink,(x,y,.502),(.175,.076,.2))
            orb(white,(s*.513,y,.507),.023,8)
    for y in [-.897,-.38,0,.38,.897]:
        box(oak,(0,y,.51),(.892,.132,.146))
    shaft(ink,(0,0,.58),(0,0,.772),.376,n=32)
    for h,r,m in [(.643,.387,white),(.732,.394,steel),(.805,.315,oak)]:shaft(m,(0,0,h),(0,0,h+.058),r,n=32)
    part("03 • Torsion frame")
    for s in (-1,1):
        x=.515*s
        for y in (-.153,.153):
            box(oak,(x,y,1.144),(.128,2.417,.183))
        for y in (-.865,-.546):
            box(steel,(x,y,1.177),(.078,.192,.879))
        for j in range(13 if fine else 6):
            a=tau*j/(13 if fine else 6)
            pipe(rope,[(x+.121*cos(a+t*.091),-.665+.12*sin(a+t*.091),.827+t*.091) for t in range(9)],.031 if fine else .053,7)
        for z in (.786,.885,1.397,1.518):
            shaft(ink,(x,-.665,z-.056),(x,-.665,z+.065),.227,n=18)
            hoop(white,(x,-.665,z+.042),.223,.02)
        shaft(steel,(x,-.665,1.529),(x,-.665,1.658),.098,n=8,sm=False)
        strut(white,(x-.151,-.665,1.627),(x+.151,-.665,1.627),.045)
        path=[V((x,-.665,1.161)),V((s*.945,-.578,1.168)),V((s*1.34,-.347,1.179)),V((s*1.642,-.009,1.188))]
        for j,(a,b) in enumerate(zip(path,path[1:])):
            strut(oak,a,b,.159-j*.022)
            strut(white,a+Z*(.081-j*.011),b+Z*(.081-j*.011),.029,.078)
            strut(ink,a.lerp(b,.72),a.lerp(b,.884),.181-j*.022)
        shaft(white,path[-2].lerp(path[-1],.745),path[-1],.091,.063)
        for dz in (0,.026):
            shaft(rope,path[-1]+Z*dz,(0,1.015,1.277+dz),.017)
    for z in (.831,1.467):
        box(oak,(0,-.66,z),(1.448,.349,.132))
        box(white,(0,-.842,z),(1.466,.04,.034))
    part("04 • Windlass")
    for s in (-1,1):
        box(cedar,(s*.122,0,1.138),(.127,2.715,.186))
        box(steel,(s*.108,0,1.241),(.096,2.723,.032))
        box(team,(s*.559,-.865,.887),(.319,.041,.404))
        kite((s*.557,-.911,.926),.49,0,white)
    shaft(ink,(-.617,1.059,.888),(.617,1.059,.888),.081)
    for i in range(-6,7):
        hoop(rope,(i*.038,1.059,.888),.114,.022,X,14)
    for s in (-1,1):
        hoop(steel,(s*.521,1.059,.888),.219,.024,X)
        for j in range(6):
            a=j*pi/3
            shaft(white,(s*.521,1.059,.888),(s*.521,1.059+.246*cos(a),.888+.246*sin(a)),.021)
    for s in (-1,1):
        box(steel,(s*.515,1.041,1.146),(.167,.133,.212))
        box(steel,(s*.515,-1.367,1.146),(.162,.111,.212))
        for i in (-1,1):
            box(white,(s*.515,i*.342+.29,1.149),(.162,.065,.214))
            orb(ink,(s*.515,i*.342+.29,1.264),.027,9)
        strut(oak,(s*.425,.696,.589),(s*.515,.824,1.144),.114)
        strut(steel,(s*.591,1.061,.888),(s*.699,1.211,.592),.041)
        shaft(cedar,(s*.699,1.211,.592),(s*.86,1.211,.592),.039)
        box(team,(s*.49,.271,1.25),(.161,.399,.024))
        for k in [-1,1]:box(white,(s*.49,.271+k*.187,1.266),(.162,.035,.016))
        for k in range(5):
            shaft(rope,(s*.516,.87+.037*k,1.045),(s*.516,.87+.037*k,1.257),.014)
    part("05 • Quarrel")
    shaft(cedar,(0,-1.374,1.319),(0,1.059,1.319),.05)
    shaft(white,(0,-1.262,1.319),(0,-1.434,1.319),.067)
    shaft(steel,(0,-1.427,1.319),(0,-1.851,1.319),.141,.001,5,False)
    for s in (-1,1):
        plate(white,[(0,-1.831,1.319),(.194*s,-1.338,1.319),(0,-1.491,1.319)],(0,0,.025))
        plate(team,[(0,.631,1.321),(0,1.043,1.321),(s*.096,1.051,1.478)],(.018,0,0))


def stronghold():
    rand=random.Random(32)
    def battlement(x,y,z,length,depth,height,across=False):
        def block(m,l,d,h,w,b,a):
            p=(x+d,y+l,z+h) if across else (x+l,y+d,z+h)
            box(m,p,(b,w,a) if across else (w,b,a),edge=.007)
        block(mortar,0,0,height*.5,length,depth-.035,height)
        rows=round(height/.108);step=height/rows
        for j in range(rows if fine else 0):
            n=round(length/.226)+(j%2)
            for i in range(n):
                block(rand.choice(stone[:4]),length*((i+.5)/n-.5),0,(j+.5)*step,length/n-.005,depth+rand.uniform(-.013,.018),step-.006)
        if not fine:block(stone[0],0,0,height*.5,length,depth,height)
        for h,b,c in [(.071,.1,stone[4]),(height-.088,.067,stone[4]),(height,.086,stone[5])]:
            block(c,0,0,h,length+.018,depth+b,.081)
        n=max(3,round(length/.335))
        for i in range(n):
            a=length*((i+.5)/n-.5)
            block(stone[1+i%3],a,0,height+.127,.174,depth,.2)
            block(stone[5],a,0,height+.224,.187,depth+.022,.037)
            if fine:block(stone[1],a,0,height-.16,.112,depth+.133,.124)
    def spire(x,y,z,w,h):
        shaft(slate,(x,y,z),(x,y,z+h),w,.012,20,False)
        for j in range(7 if fine else 3):
            u=j/(7 if fine else 3)
            r=w*(1-u)
            shaft(deep if j%2 else team,(x,y,z+h*u),(x,y,z+h*(u+.15)),r*1.068,max(.015,r-.156*w),20,False)
        for j in range(10 if fine else 5):
            a=j*tau/(10 if fine else 5)
            shaft(slate,(x+w*1.067*cos(a),y+w*1.067*sin(a),z),(x,y,z+h+.026),.015,.006,7)
        hoop(age,(x,y,z+.012),w*1.068,.015)
        orb(age,(x,y,z+h),.045)
    def tower(x,y,w,h,roof):
        shaft(mortar,(x,y,.017),(x,y,h),w*.953,n=32)
        count=round(h/.103)
        if fine:
            for j in range(count):
                n=round(w*tau/.17)
                for i in range(n):
                    a=(i+j*.5)*tau/n
                    box(rand.choice(stone[:4]),(x+w*.91*cos(a),y+w*.91*sin(a),h*(j+.5)/count),
                        (w*.18,w*1.93*sin(pi/n),h/count-.006),(0,0,a),.005)
        else:shaft(stone[1],(x,y,0),(x,y,h),w,n=22)
        for z,r,b,c in [(.016,1.14,.177,stone[4]),(.19,1.105,.068,stone[5]),(h*.49,1.056,.051,stone[3]),(h-.161,1.081,.091,stone[4]),(h-.086,1.19,.106,stone[2]),(h+.018,1.185,.039,stone[5])]:
            shaft(c,(x,y,z),(x,y,z+b),w*r,n=28,sm=False)
        for j in range(10):
            a=j*tau/10;u=cos(a);v=sin(a)
            if fine:
                box(stone[1],(x+w*u,y+w*v,h-.208),(.135,.096,.177),(0,0,a))
            if j%2==0:
                box(black,(x+w*u,y+w*v,h-.398),(.023,.045,.157),(0,0,a))
            if not roof:
                box(stone[2],(x+w*u,y+w*v,h+.128),(.133,.121,.174),(0,0,a))
                box(stone[5],(x+w*u,y+w*v,h+.217),(.14,.125,.033),(0,0,a))
        if roof:spire(x,y,h+.047,w*1.33,w*2.03)
    def arch(x,y,z,r,side,depth):
        def pt(u,v):
            return (x+depth,y+u,z+v) if side else (x+u,y-depth,z+v)
        vec=(-depth*1.2,0,0) if side else (0,depth*1.2,0)
        plate(black,[pt(-r,-1.4*r),pt(r,-1.4*r)]+[pt(r*cos(j*pi/12),r*sin(j*pi/12)) for j in range(13)],vec)
        for j in range(9):
            a=j*pi/9;b=a+pi/9-.024
            plate(stone[2+j%2],[pt(R*cos(A),R*sin(A)) for A,R in [(a,r),(b,r),(b,r*1.33),(a,r*1.33)]],vec)
        for s in (-1,1):
            strut(stone[5],pt(s*r*1.16,0),pt(s*r*1.16,-r*1.42),r*.31)
    part("01 • Ramparts")
    box(stone[4],(0,0,.066),(3.237,3.088,.13),edge=.029)
    for s in (-1,1):
        battlement(1.387*s,0,.102,2.61,.218,1.01,True)
        battlement(s*.93,-1.308,.102,.973,.223,.916)
    battlement(0,1.286,.102,2.85,.21,1.091)
    for s in (-1,1):
        for t in (-1,1):
            part("02 • Curtain towers")
            tower(s*1.354,t*1.308,.326,1.616 if t<0 else 1.797,t>0)
            if t<0:
                shaft(ink,(s*1.354,-1.308,1.56),(s*1.354,-1.308,2.406),.02)
                orb(age,(s*1.354,-1.308,2.42),.038)
                banner(s*1.354,-1.308,2.354,.576,.228,age,.20)
                kite((s*1.354,-1.651,.999),.44,0,age)
    for s in (-1,1):
        for v in (-.624,.0,.624):
            box(stone[4],(s*1.521,v,.411),(.161,.186,.676))
            box(stone[5],(s*1.521,v,.773),(.178,.206,.064))
            box(black,(s*1.514,v+.265,.814),(.032,.041,.2))
            box(stone[5],(s*1.516,v+.265,.71),(.067,.109,.026))
        box(team,(s*1.516,0,.923),(.028,.374,.506))
        for i in (-1,1):box(age,(s*1.543,.174*i,.923),(.024,.029,.509))
        kite((s*1.546,0,.929),.421,s*pi/2,age)
    part("03 • Barbican")
    battlement(0,-1.287,.106,1.185,.517,1.283)
    arch(0,-1.556,.586,.311,False,.069)
    for s in (-1,1):
        for j in range(5):
            box(oak if j%2 else leather,(s*(j+.5)*.061,-1.631,.364),(.058,.026,.43))
        for z in (.23,.496):
            box(ink,(s*.154,-1.656,z),(.269,.018,.029))
        hoop(age,(s*.063,-1.668,.373),.034,.009,Y,16)
    for i in range(-4,5):
        x=i*.064
        box(steel,(x,-1.642,.554+sqrt(.31**2-x*x)/2),(.024,.023,.19+sqrt(.31**2-x*x)))
    for z in (.554,.681,.802):
        box(steel,(0,-1.65,z),(.565 if z<.75 else .39,.019,.025))
    for s in (-1,1):
        box(stone[4],(s*.471,-1.56,.699),(.133,.153,1.211))
        box(team,(s*.471,-1.655,.994),(.142,.026,.531))
        for x in (-.055,.055):box(age,(s*.471+x,-1.679,.994),(.013,.02,.531))
        orb(age,(s*.471,-1.689,.971),.035)
    kite((0,-1.635,1.217),.413,0,age)
    for j in range(5):
        box(cedar,(0,-1.623-j*.086,.129-j*.021),(.722,.081,.057))
    for s in (-1,1):strut(ink,(s*.293,-1.575,.171),(s*.293,-2.027,.071),.04)
    part("04 • Great hall")
    for s in (-1,1):
        battlement(0,.235+s*.573,.122,1.52,.167,2.068)
        battlement(s*.69,.235,.122,1.176,.169,2.068,True)
    box(slate,(0,.235,2.179),(1.51,1.306,.14))
    for z in (.958,1.323,1.979):
        box(stone[5],(0,.235,z),(1.612,1.365,.067))
    for j in (-1,0,1):
        arch(j*.316,-.447,1.716,.093,False,.053)
        arch(.795,.22+j*.316,1.716,.093,True,.053)
    for s in (-1,1):
        tower(s*.688,.788,.199,2.339,True)
        tower(s*.685,-.334,.17,2.251,False)
    part("05 • Keep and pennant")
    tower(0,.241,.511,2.768,True)
    for j in range(8):
        a=j*tau/8
        box(team,(.513*cos(a),.241+.513*sin(a),2.382),(.04,.18,.336),(0,0,a))
        box(age,(.535*cos(a),.241+.535*sin(a),2.262),(.028,.176,.023),(0,0,a))
    shaft(ink,(0,.241,3.652),(0,.241,4.38),.021)
    orb(age,(0,.241,4.382),.049)
    banner(0,.241,4.32,.925,.343,age,.22)


def terrain(radius,castle):
    part("Field • display only")
    turf=paint('Heath','59653d',0,.86,45) if 'Heath' not in materials else 'Heath'
    grass=['788745','b7a15a','626e2a','948145']
    for i,c in enumerate(grass):
        if c not in materials:paint(c,c)
    r=radius
    for k,z,t,w in [(ink,-.152,.095,1),(white,-.057,.012,1.003),(leather,-.046,.036,.99),(turf,-.02,.022,.976)]:
        shaft(k,(0,0,z*r),(0,0,(z+t)*r),w*r,n=112)
    hoop(steel,(0,0,-.144*r),r,.012*r,n=104)
    rng=random.Random(481);u=rng.random
    for i in range(475):
        a=tau*u();b=r*sqrt(u())*.937;x=b*cos(a);y=b*sin(a)
        if castle and max(abs(x),abs(y))<1.64: continue
        if abs(x)<.32 and abs(y)<r*.9:continue
        z=.003*r
        if i%5==0:
            orb(rng.choice(stone), (x,y,z),(.029*r*u()+.01,.02*r,.017*r),8,(0,.08,u()*5))
        if u()+sin(x*9/r)*cos(y*4/r)<.34:continue
        c=rng.choice(grass)
        for j in range(12):
            dx=(u()-.5)*.092*r;dy=(u()-.5)*.092*r
            mesh(c,[(x+dx*.4,y+dy*.4,z),(x+dx*.4+.009*r,y+dy*.4+.003*r,z),(x+dx,y+dy,z+(.035+.053*u())*r)],[(0,1,2)])
        if u()<.108:orb(ivory,(x,y,.064*r),.009*r,7)
def studio():
    scene.render.engine='CYCLES'
    pref=bpy.context.preferences.addons["cycles"].preferences
    try:
        pref.compute_device_type='OPTIX'; pref.get_devices()
        for d in pref.devices:d.use=d.type=='OPTIX' and '5080' in d.name
        if any(d.use for d in pref.devices):scene.cycles.device='GPU'
    except Exception as e:print(e)
    scene.cycles.samples=6 if '--draft' in args else 40
    scene.cycles.use_denoising=True
    scene.cycles.max_bounces=5
    scene.render.resolution_percentage=100
    scene.render.resolution_x=scene.render.resolution_y=768 if '--draft' in args else 1800
    scene.render.image_settings.file_format='PNG'
    scene.render.film_transparent=False
    scene.view_settings.view_transform='AgX'
    scene.view_settings.look='AgX - Medium High Contrast'
    scene.world=bpy.data.worlds.new('Dawn • fill')
    scene.world.color=(.19,.245,.345)
    cam=bpy.data.cameras.new("Portrait");cam.type='ORTHO'
    camera=bpy.data.objects.new('Portrait',cam)
    scene.collection.objects.link(camera);scene.camera=camera
    def softbox(p,energy,size,tint):
        data=bpy.data.lights.new('Softbox','AREA')
        data.shape='DISK';data.size=size;data.energy=energy;data.color=tint
        ob=bpy.data.objects.new('Softbox',data)
        ob.location=p;ob.rotation_euler=(V((0,0,1.1))-V(p)).to_track_quat('-Z','Y').to_euler()
        scene.collection.objects.link(ob)
    softbox((-3.8,-4.9,6.4),680,4.1,(1,.83,.665))
    softbox((4.5,-2.8,3.5),460,3.6,(.65,.806,1))
    softbox((-.4,3.7,5.5),1025,2.9,(.72,.924,1))
    softbox((-.6,-4.7,1.55),88,1.1,(1,.928,.778))
    mat=paint('Studio','1c2931',.13,.69,3)
    part("Studio")
    box(mat,(0,0,-.06),(180,180,.12),edge=0)
    flush('ground',scene.collection)
    return camera
def pack(objs):
    # Indexed positions at 1/4096th of a miniature unit. Keep split normals.
    out=bytearray()
    for o in objs:
        d=o.data;d.calc_loop_triangles()
        mat=o.data.materials[0].name
        keys={};verts=bytearray();indices=bytearray()
        normals=d.corner_normals
        for tri in d.loop_triangles:
            for i in tri.loops:
                p=d.vertices[d.loops[i].vertex_index].co
                a=normals[i].vector
                k=struct.pack('<3h3b',round(p.x*4096),round(p.z*4096),round(-p.y*4096),round(a.x*127),round(a.z*127),round(-a.y*127))
                if k not in keys:
                    keys[k]=len(keys);verts.extend(k)
                indices.extend(struct.pack('<I',keys[k]))
        out.extend(struct.pack('<BBII',list(swatches).index(mat),o['joint'],len(keys),len(indices)//4))
        out.extend(verts);out.extend(indices)
    return base64.b64encode(zlib.compress(out,7)).decode('ascii')
def collection(name):
    c=bpy.data.collections.new(name)
    scene.collection.children.link(c)
    return c
catalog=[('knight',6,horse,1.39,.94,.30,4.4),('shield',1,lambda:warrior(False),.814,.47,.245,2.85),('ballista',7,artillery,1.758,.68,.586,4.29),('castle',17,stronghold,2.48,.526,.445,6.72)]
fine=True
cam=studio()
library={};views=[];fine=True
for name,num,build,r,angle,pitch,span in catalog:
    if any(t[0] in args for t in catalog) and name not in args:continue
    c=collection(name.capitalize())
    fine=True;build()
    objs=flush(name,c)
    print(name,sum(len(o.data.polygons) for o in objs),'faces',flush=True)
    if '--publish' in args:
        library[str(num)]=[pack(objs)]
        fine=False;build()
        tmp=collection('Realtime')
        proxy=flush(name,tmp)
        library[str(num)].append(pack(proxy))
        for o in proxy:bpy.data.objects.remove(o,do_unlink=True)
        bpy.data.collections.remove(tmp);fine=True
    terrain(r,name=='castle');flush('Heath',c)
    for o in c.objects:o.location.z+=.156*r
    c.hide_render=True;c.hide_viewport=True
    target=V((0,0,{'shield':1.072,'knight':1.32,'ballista':.69,'castle':1.685}[name]+.156*r))
    direction=V((sin(angle)*cos(pitch),-cos(angle)*cos(pitch),sin(pitch)))
    views.append((c,target,direction,span,name))
def select(view):
    c,target,direction,span,name=view
    for col,*rest in views:col.hide_render=col.hide_viewport=col!=c
    cam.location=target+direction*24
    cam.rotation_euler=(-direction).to_track_quat('-Z','Y').to_euler()
    cam.data.ortho_scale=span
    scene.render.filepath=str(ROOT/'preview'/(name+('_draft' if '--draft' in args else '')+'.png'))
    bpy.context.view_layer.update()
if '--publish' in args:
    if len(library)!=4:raise ValueError("Publish the whole set together")
    select(views[0])
    bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'northstar.blend'),compress=True)
    out='const NorthstarData='+json.dumps([list(swatches.items()),library],separators=(',',':'))+';\n'
    (ROOT/'northstar.js').write_text(out,encoding='utf8')
if '--draft' in args or '--render' in args:
    for view in views:
        select(view);bpy.ops.render.render(write_still=True)

# SPDX-License-Identifier: GPL-3.0-or-later
"""Ghost VR • Twilight Loft v2. Run with Blender --background --factory-startup --python-exit-code 1 --python build_loft.py -- /new/output/directory"""
import bpy as b, math, random, sys
from math import sin, cos, pi, tau, radians as deg
from pathlib import Path
from mathutils import Vector, Matrix
if not b.app.background or b.data.filepath or '--factory-startup' not in sys.argv:
    raise RuntimeError("Run in a fresh background Blender factory session only")
dest=Path(sys.argv[sys.argv.index('--')+1]).resolve()
dest.mkdir(parents=True,exist_ok=True)
blend=dest/'Twilight Loft v2.blend'
if blend.exists(): raise FileExistsError(blend)
b.ops.wm.read_factory_settings(use_empty=True)
S=b.context.scene
S.name="Twilight Loft  •  Ghost VR"
S.unit_settings.system='METRIC'
S.render.engine='CYCLES'
S.cycles.samples=48
S.cycles.use_denoising=True
S.cycles.max_bounces=5
S.cycles.diffuse_bounces=3
S.cycles.sample_clamp_indirect=4
S.render.resolution_x,S.render.resolution_y,S.render.resolution_percentage=1920,1080,100
S.render.image_settings.file_format='PNG'
S.view_settings.view_transform='AgX'
S.view_settings.look='AgX - Medium High Contrast'
S.world=b.data.worlds.new("Dusk")
S.world.color=(.055,.065,.16)
random.seed(31)
def rgb(h):
    return tuple(((int(h[i:i+2],16)/255+.055)/1.055)**2.4 for i in (0,2,4))
def mat(name,h,rough=.44,metal=0,emit=0,texture=0):
    m=b.data.materials.new(name)
    m.diffuse_color=(*rgb(h),1)
    if b.app.version < (5,0,0):m.use_nodes=True
    nd=m.node_tree.nodes
    wire=m.node_tree.links.new
    p=nd.get("Principled BSDF")
    p.inputs['Base Color'].default_value=m.diffuse_color
    p.inputs['Roughness'].default_value=rough
    p.inputs['Metallic'].default_value=metal
    if emit:
        p.inputs['Emission Color'].default_value=m.diffuse_color
        p.inputs['Emission Strength'].default_value=emit
        m.cycles.emission_sampling='NONE'
    if texture:
        noise=nd.new('ShaderNodeTexNoise')
        tc=nd.new('ShaderNodeTexCoord')
        noise.inputs['Scale'].default_value=texture if texture>0 else 4
        noise.inputs['Detail'].default_value=3
        if texture<0:
            scale=nd.new('ShaderNodeVectorMath')
            scale.operation='MULTIPLY'
            scale.inputs[1].default_value=(.85,13,13)
            wire(tc.outputs['Generated'],scale.inputs[0])
            wire(scale.outputs[0],noise.inputs[0])
        else:wire(tc.outputs['Object'],noise.inputs[0])
        ramp=nd.new('ShaderNodeValToRGB')
        ramp.color_ramp.elements[0].color=(*(x*.42 for x in rgb(h)),1)
        ramp.color_ramp.elements[1].color=(*(x*1.52 for x in rgb(h)),1)
        wire(noise.outputs['Fac'],ramp.inputs[0])
        wire(ramp.outputs[0],p.inputs['Base Color'])
        bump=nd.new('ShaderNodeBump')
        bump.inputs['Strength'].default_value=.28 if texture>0 else .13
        bump.inputs['Distance'].default_value=.002
        wire(noise.outputs['Fac'],bump.inputs['Height'])
        wire(bump.outputs['Normal'],p.inputs['Normal'])
    return m
night=mat("Midnight • acoustic shell","20213e",.82,texture=95)
felt=mat("Twilight • soft baffles","252943",.87,texture=160)
ink=mat("Ink • brushed satin","16192c",.35,.35)
rubber=mat("Soft graphite","141520",.57)
obsidian=mat("Black optical glass","060b1e",.17,.54)
silver=mat("Frosted alloy","afb4cf",.26,.62)
snow=mat("Pearl ceramic","f3f5ff",.28,.08)
pearl=mat("Cloud grey","b7c1d9")
oak=mat("Honey oak","b07043",.41,texture=-1)
walnut=mat("Rafter • oiled walnut","925033",.5,texture=-1)
edge=mat("Butterscotch edge","e5a060",.37,texture=-1)
floors=[mat("Parquet "+str(i),v,.39,texture=-1) for i,v in enumerate(['955941','95513c','90533e','9d6047','854832'])]
brass=mat("Brushed gold","e29542",.32,.56)
yellow=mat("Lamplight • enamel","ffad29",.28,.21)
coral=mat("Persimmon • linen","ef7043",.82,texture=180)
denim=mat("Rug • tufted indigo","20274b",.95,texture=195)
leaf=[mat('Foliage '+str(i),h,.47) for i,h in enumerate(['4d9d64','98ca57','227964','cdce51'])]
cyan=mat("Glacier","26e9ff",emit=3)
blue=mat("Electric","286fff",emit=4)
pink=mat("Rose","ff409e",emit=3)
lilac=mat("Orchid","bc7bff",emit=2)
warm=mat("Ember","ffab51",emit=4)
cream=mat("Opal","ffe7a7",emit=5)
X=(pi/2,0,0)
Y=(0,pi/2,0)
O=(0,0,0)
parent=None
def group(name):
    global C,parent
    parent=None
    C=b.data.collections.new(name)
    S.collection.children.link(C)
def obj(name,data,p,rot=O):
    o=b.data.objects.new(name,data)
    C.objects.link(o)
    o.parent=parent
    o.location=p
    o.rotation_euler=rot
    return o
def root(name,p=O,angle=0):
    o=obj(name,None,p,(0,0,deg(angle)))
    o.empty_display_type='PLAIN_AXES'
    o.empty_display_size=.065
    return o
def mesh(name,verts,faces,m,p=O,rot=O,bevel=0,smooth=False):
    data=b.data.meshes.new(name)
    data.from_pydata(verts,[],faces)
    data.materials.append(m)
    data.update()
    o=obj(name,data,p,rot)
    if smooth:
        for poly in data.polygons:poly.use_smooth=True
    if bevel:
        bev=o.modifiers.new("Rolled edge",'BEVEL')
        bev.width=bevel
        bev.segments=4
        bev.harden_normals=True
        o.modifiers.new("Surface normals",'WEIGHTED_NORMAL')
    return o
cube=[(x,y,z) for z in (-1,1) for y in (-1,1) for x in (-1,1)]
cf=[(0,2,3,1),(4,5,7,6),(0,1,5,4),(1,3,7,5),(3,2,6,7),(2,0,4,6)]
def box(n,p,d,m,r=.007,rot=O):
    return mesh(n,[(x*d[0]/2,y*d[1]/2,z*d[2]/2) for x,y,z in cube],cf,m,p,rot,min(r,min(d)*.48))
def rings(n,rows,m,p=O,rot=O,bevel=0,smooth=True,closed=False):
    N=len(rows[0]);L=len(rows)
    faces=[]
    for j in range(L if closed else L-1):
        for i in range(N):
            a=j*N; c=((j+1)%L)*N; k=(i+1)%N
            faces.append((a+i,a+k,c+k,c+i))
    if not closed:faces.extend([list(reversed(range(N))),list(range((L-1)*N,L*N))])
    return mesh(n,sum(rows,[]),faces,m,p,rot,bevel,smooth)
def lathe(n,p,profile,m,rot=O,steps=48,r=0,smooth=True):
    rows=[[(rad*cos(i*tau/steps),rad*sin(i*tau/steps),z) for i in range(steps)] for rad,z in profile]
    o=rings(n,rows,m,p,rot,r,smooth)
    o.data.polygons[-1].use_smooth=o.data.polygons[-2].use_smooth=False
    return o
def cyl(n,p,r,h,m,rot=O,e=.002,N=48):
    return lathe(n,p,[(r,-h/2),(r,h/2)],m,rot,N,min(e,h*.42,r*.42))
def oval(n,p,d,m,rot=O):
    o=lathe(n,p,[(cos(a*pi/20),sin(a*pi/20)) for a in range(-10,11)],m,rot,32)
    o.scale=d
    return o
def loop(n,p,R,r,m,rot=O,sides=80):
    rows=[ [((R+r*cos(j*tau/12))*cos(i*tau/sides),(R+r*cos(j*tau/12))*sin(i*tau/sides),r*sin(j*tau/12)) for i in range(sides)] for j in range(12)]
    return rings(n,rows,m,p,rot,closed=True)
def path(n,pts,r,m,cyclic=False,poly=False):
    data=b.data.curves.new(n,'CURVE')
    data.dimensions='3D';data.resolution_u=12;data.bevel_depth=r;data.bevel_resolution=4
    s=data.splines.new('POLY' if poly else 'BEZIER')
    if poly:
        s.points.add(len(pts)-1)
        for a,p in zip(s.points,pts):a.co=(*p,1)
    else:
        s.bezier_points.add(len(pts)-1)
        for a,p in zip(s.bezier_points,pts):
            a.co=p;a.handle_left_type=a.handle_right_type='AUTO'
    s.use_cyclic_u=cyclic
    data.materials.append(m)
    return obj(n,data,O)
def rod(n,p,q,r,m):
    v=Vector(q)-Vector(p)
    return cyl(n,(Vector(q)+Vector(p))*.5,r,v.length,m,v.to_track_quat('Z','Y').to_euler())
def light(n,p,col,w,size,target=None,width=None):
    data=b.data.lights.new(n,'AREA' if target else 'POINT')
    data.color=rgb(col);data.energy=w
    if target:
        data.shape='RECTANGLE' if width else 'DISK'
        data.size=size
        if width:data.size_y=width
    else:data.shadow_soft_size=size
    return obj(n,data,p,(Vector(target)-Vector(p)).to_track_quat('-Z','Y').to_euler() if target else O)
def panel(n,p,w,h,depth,r,m):
    # Rounded front profile with a much smaller rolled lip.
    pts=[]
    for i,(x,z) in enumerate([(1,1),(-1,1),(-1,-1),(1,-1)]):
        for j in range(9):
            a=i*pi/2+j*pi/16
            pts.append((x*(w/2-r)+r*cos(a),z*(h/2-r)+r*sin(a)))
    return rings(n,[[(x,y,z) for x,z in pts] for y in (depth/2,-depth/2)],m,p,bevel=min(.003,depth*.24),smooth=False)
group("01   |   Timber & acoustic shell")
box('Subfloor',(0,.2,-.102),(8.2,8.2,.12),rubber)
for j in range(40):
    y=-3.7+.2*j
    start=-4.05
    for end in [-2.7+random.uniform(-.7,.7),random.uniform(-1,1),2.6+random.uniform(-.6,.6),4.05]:
        box('Waxed oak plank',((start+end)/2,y,-.021),(end-start-.002,.199,.042),random.choice(floors),.0015)
        start=end
# True opening around the lens and solid gable ends.
def gable(y,window):
    for sign in [-1,1]:
        a=sign*4
        verts=[(0,y,0),(a,y,0),(a,y,1.94),(0,y,4.14)]
        if window:
            verts=[(sign*1.28,y,0),(a,y,0),(a,y,1.94),(sign*1.28,y,3.436)]
        mesh('Gable',verts,[(0,1,2,3)],night)
    if window:
        for z,h in [(0.335,.67),(3.25,.04)]:
            if z<1:box('Apron',(0,y+.045,z),(2.56,.09,h),night,0)
        mesh('Crown',[(-1.28,y,3.23),(1.28,y,3.23),(1.28,y,3.436),(0,y,4.14),(-1.28,y,3.436)],[(0,1,2,3,4)],night)
        for i in range(128):
            verts=[]
            for j in (i,i+1):
                a=tau*j/128;u=cos(a);v=sin(a)
                for k in (1.04,1.28/max(abs(u),abs(v))):verts.append((u*k,y,1.95+v*k))
            if i==0: skirt=[];faces=[]
            skirt.extend(verts);faces.append((4*i,4*i+1,4*i+3,4*i+2))
        mesh('Window surround',skirt,faces,night)
gable(4.15,True);gable(-3.78,False)
for side in [-1,1]:
    box('Knee wall',(side*4.06,.18,.97),(.12,8.1,1.94),night)
    box('Pitched ceiling',(side*2,.18,3.04),(4.62,8.15,.105),night,.008,(0,side*math.atan(.55),0))
    for y in [-3.6,-1.62,.35,2.4,4.02]:
        box('Exposed rafter',(side*1.99,y,2.87),(4.61,.21,.23),walnut,.028,(0,side*math.atan(.55),0))
    for x in [1.32,3.43]:
        box('Purlin',(side*x,.15,4.02-.55*x),(8.05,.14,.15),oak,.015,(0,0,pi/2))
    for i in range(4):
        h=2.06-.165*i
        panel('Felt cloud',(side*(1.46+i*.32),4.092,1.89-i*.075),.274,h,.078,.115,felt)
    box("Baseboard",(side*4,.2,.08),(.09,8,.16),oak)
box('Ridge beam',(0,.16,3.94),(8.15,.21,.28),walnut,.022,(0,0,pi/2))
for y in (4.11,-3.74):
    box("Baseboard",(0,y,.08),(8,.09,.16),walnut,.01)
    box("Footlight",(0,y-.044,.125),(7.94,.014,.009),warm,.003)
for rad,depth,y,m in [(1.26,.085,4.05,ink),(1.17,.055,4.016,felt),(1.105,.026,4.01,brass),(1.064,.026,4.015,ink)]:
    loop('Concentric portal',(0,y,1.95),rad,depth,m,X,144)
loop("Luminous inner glazing",(0,4.025,1.95),1.04,.008,lilac,X,144)
for x in [-1,1]:
    for j in [-2.68,1.37]:
        parent=root("Roof light",(x*2.35,j,4.14-2.35*.55-.087))
        parent.rotation_euler.y=x*math.atan(.55)
        box("Velux surround",O,(1.8,1.62,.102),oak,.04)
        box("Recess",(0,0,-.055),(1.66,1.48,.06),ink,.03)
        box("Evening glass",(0,0,-.09),(1.57,1.39,.015),mat('Celestial','5272da',emit=.78))
        for t in [-.24,.24]:box("Glazing bar",(t,0,-.11),(.038,1.41,.054),ink)
        parent=None
group('02   |   Orbit rug')
cyl("Bound pile",(0,2.31,.016),1.68,.032,denim,e=.013,N=160).scale.y=.86
for r,w,h in [(1.656,.007,"3d4378"),(1.54,.011,"7599ed"),(1.455,.007,"c168b0"),(1.42,.003,"b05ba1")]:
    loop("Woven orbit",(0,2.31,.031),r,w,mat("Silk thread",h,.66,emit=.18),sides=160).scale.y=.86


group('03   |   Beyond the window • model city')
# Thin, self-lit scenic flats sit outside the loft at several distances.
def flat(n,h,power=1):
    m=mat(n,h)
    tree=m.node_tree
    e=tree.nodes.new('ShaderNodeEmission')
    e.inputs[0].default_value=(*rgb(h),1)
    e.inputs[1].default_value=power
    tree.links.new(e.outputs[0],tree.nodes.get('Material Output').inputs[0])
    m.cycles.emission_sampling='NONE'
    return m
sky=flat('Sky • blue hour','999aff',1.09)
nd=sky.node_tree.nodes;wire=sky.node_tree.links.new
tc=nd.new('ShaderNodeTexCoord');sep=nd.new('ShaderNodeSeparateXYZ')
ramp=nd.new('ShaderNodeValToRGB')
r=ramp.color_ramp
r.elements[0].color=(*rgb('dd94ae'),1);r.elements[1].color=(*rgb('333383'),1)
for t,h in [(.39,'cf88d3'),(.52,'8175de'),(.72,'414dbb')]:
    r.elements.new(t).color=(*rgb(h),1)
wire(tc.outputs['Generated'],sep.inputs[0]);wire(sep.outputs['Z'],ramp.inputs[0]);wire(ramp.outputs[0],nd.get('Emission').inputs[0])
box("Horizon",(0,15,4.2),(32,.1,10.6),sky,0)
moon=flat("Apricot moon",'ffb56f',2.45)
cres=[];fs=[]
for i in range(65):
    a=deg(-130+180*i/64)
    cres.extend([(.31*cos(a),0,.31*sin(a)),(.31*cos(a)-.122*sin(pi*i/64),0,.31*sin(a)+.11*sin(pi*i/64))])
    if i:fs.append((i*2-2,i*2-1,i*2+1,i*2))
mesh('Crescent',cres,fs,moon,(1.02,12,4.34))
for i in range(65):
    sz=random.uniform(.006,.019)
    oval("Evening star",(random.uniform(-4,4),13,random.uniform(3.35,6.6)),(sz,sz,sz),cream)
glows=[flat('Windows • gold','ffad68',1.8),flat('Windows • periwinkle','a0aafa'),flat('Windows • rose','f77d8d',1.4)]
for l,(y,h,height) in enumerate([(10.8,'8476bc',2.57),(9.3,'635caa',2.13),(7.7,'434c93',1.76),(6.35,'29356b',1.23)]):
    town=flat('Skyline '+str(l),h)
    x=-5
    vv=[[],[],[]];ff=[[],[],[]]
    while x<5:
        w=random.uniform(.19,.62)
        z=height+random.uniform(-.35,.4)
        if l==1 and 0<x<.6:z+=.51
        box('Terrace',(x+w/2,y,z/2),(w,.38,z),town,.007)
        box('Roofline',(x+w*.59,y,z+.035),(w*.42,.23,.074),town,.006)
        if random.random()<.14:
            lathe('Belfry',(x+w/2,y,z),[(w*.22,0),(w*.22,.19),(.006,.67)],town,steps=6)
        for i in range(int(w/.079)):
            for j in range(6):
                if random.random()>.23:continue
                k=random.randrange(3)
                a=x+.044+.079*i;zz=z-.08-j*.103
                ix=len(vv[k])
                vv[k].extend([(a+dx,y-.195,zz+dz) for dx,dz in [(0,0),(.026,0),(.026,.039),(0,.039)]])
                ff[k].append(tuple(range(ix,ix+4)))
        x+=w+.012
    for i in range(3):mesh('Lit windows',vv[i],ff[i],glows[i])
viaduct=flat("Night train","202954")
box("Viaduct",(0,5.62,1.14),(8,.16,.104),viaduct)
for j in range(-11,12):
    x=.37*j
    box('Pier',(x,5.62,.52),(.071,.14,1.01),viaduct)
    path('Arch',[(x,5.62,.86),(x+.045,5.62,1.02),(x+.185,5.62,1.071),(x+.325,5.62,1.02),(x+.37,5.62,.86)],.035,viaduct)
group("04   |   PC VR • workbench")
parent=root("Desk • PC VR",(-2.74,3.34,0),22)
desk=parent;desk.scale=(.947,)*3
box("Slab",(0,0,.801),(2.09,.824,.085),oak,.036)
box("Desk • soft lower band",(0,.005,.73),(2.04,.79,.07),ink,.022)
for x in [-.874,.874]:
    box('Pedestal',(x,0,.371),(.275,.729,.721),walnut,.026)
    for z in [.157,.388,.613]:
        panel("Pull drawer",(x,-.372,z),.246,.21,.03,.025,ink)
        box('Recessed pull',(x,-.391,z+.065),(.094,.012,.008),brass)
box("Mouse mat",(.077,-.19,.849),(.84,.355,.009),rubber)
box("Monitor riser",(.025,.206,1.011),(.077,.058,.33),ink)
box("Screen foot",(.025,.155,.86),(.38,.206,.023),ink)
panel("Monitor",(.025,.16,1.246),1.04,.586,.057,.032,rubber)
panel('Desktop',(.025,.126,1.246),1.011,.553,.012,.02,flat("Pacific","06749d",.86))
for i,h in enumerate(['15c4cf','1393bd','125d99','223980']):
    pts=[];fs=[]
    for j in range(65):
        t=j/64
        a=.025+.994*(t-.5)
        z=1.328-.069*i+.076*sin(t*5.2+i*.64-1.6)+.041*t
        pts.extend([(a,.118-i*.001,.979),(a,.118-i*.001,z)])
        if j:fs.append((j*2-2,j*2,j*2+1,j*2-1))
    mesh("Wave • desktop",pts,fs,flat('Wallpaper',h,1.2))
box("Keyboard • alloy",(.06,-.178,.866),(.44,.157,.028),ink)
for j in range(5):
    for i in range(15):
        if j==0 and 4<=i<=9:continue
        box("Key",(.06+(i-7)*.028,-.235+j*.028,.889),(.024,.024,.016),[silver,cyan,rubber,pearl][(j+i)%4] if i>=13 or i==0 else rubber,.003)
box('Space',(.046,-.235,.889),(.159,.024,.016),pearl)
oval('Mouse',(.386,-.21,.873),(.042,.065,.028),pearl)
box("Tower",(-.727,.084,1.162),(.31,.53,.628),ink,.026)
panel("Intake",(-.727,-.188,1.162),.273,.565,.024,.024,obsidian)
for z in [1.046,1.289]:
    # Neutral rings catch room reflections. The runtime projects live LED strips onto them.
    loop("Cooling • halo",(-.727,-.204,z),.097,.005,pearl,X)
    loop("Intake • bevel",(-.727,-.204,z),.108,.003,silver,X)
    for k in range(4):
        t=tau*(k+.5)/4
        cyl("Intake • mounting bolt",(-.727+.136*cos(t),-.207,z+.136*sin(t)),.004,.008,silver,X,N=12)
    for j in range(9):
        a=j*tau/9
        oval('Impeller',(-.727+.056*cos(a),-.21,z+.056*sin(a)),(.042,.007,.015),felt,(0,-a+.36,0))
    cyl("Hub",(-.727,-.219,z),.023,.014,ink,X)
    loop("Bearing",(-.727,-.228,z),.0175,.0018,brass,X)
    cyl("Rotor",(-.727,-.23,z),.009,.004,silver,X,N=24)
for i in range(22):
    box("Exhaust grille",(-.568,-.11+.017*i,1.278),(.005,.007,.277),rubber,.002)
for x in [-.842,-.816]:
    panel("USB • PC",(x,-.206,1.389),.014,.028,.008,.003,rubber)
box("Status",(-.727,-.21,1.394),(.08,.013,.008),cyan)
light("Monitor wash",(.05,.074,1.18),"53cfff",7,.51,(.07,-.38,.8),.27)
def plant(p,s):
    global parent
    old=parent
    parent=root("Pothos",p);parent.scale=(s,)*3
    lathe("Clay",(0,0,0),[(.077,0),(.088,.012),(.107,.15),(.101,.162),(.09,.164)],snow)
    cyl("Earth",(0,0,.158),.09,.009,rubber)
    for i in range(19):
        t=i*2.4;d=random.uniform(.115,.248);z=random.uniform(.21,.47)
        if i%4==0:z=.12
        pt=(d*cos(t),d*sin(t),z)
        path("Stem",[(0,0,.154),(pt[0]*.63,pt[1]*.63,max(z,.28)),pt],.003,leaf[2])
        o=oval("Leaf",pt,(.087,.047,.009),random.choice(leaf),(random.uniform(-.5,.5),.44 if z<.28 else -.46,t))
    parent=old
plant((.82,.017,.842),.97)
cyl('Lamp • foot',(.531,.27,.87),.111,.05,yellow)
p1=(.53,.27,.9);p2=(.79,.27,1.46);p3=(.512,.062,1.762)
for a,q in [(p1,p2),(p2,p3)]:
    rod('Lamp • pivot arm',a,q,.022,yellow)
    cyl("Lamp • hinge",q,.049,.07,ink,X)
lathe("Shade",(.512,.062,1.684),[(.13,-.073),(.128,-.043),(.074,.057),(.041,.074),(.04,.097)],yellow,r=.009)
cyl("Shade • diffuser",(.512,.062,1.611),.124,.008,cream)
light("Desk lamp",(.51,.06,1.59),"ffbc62",11,.18,(.42,-.07,.84))
def visor(n,p,s,color,version,angle=0):
    global parent
    old=parent;parent=root(n,p,angle);parent.scale=(s,)*3
    loop("Comfort band",(0,.063,.099),.113,.016,rubber if version=="psvr" else color,(-.29,0,0)).scale=(.985,1.18,1)
    if version!="psvr":path("Top strap",[(0,-.068,.115),(0,.012,.204),(0,.127,.201),(0,.19,.068)],.013,color)
    panel("Face cushion",(0,-.032,.073),.252,.127,.072,.054,rubber)
    panel(n+' • shell',(0,-.08,.078),.263,.147,.093,.052,color)
    if version=='psvr':
        panel("Curved visor",(0,-.128,.074),.252,.117,.036,.048,obsidian)
        for x in [-.102,.102,0]:
            panel("Optical fiducial",(x,-.148,.074),.035 if x==0 else .014,.012 if x==0 else .026,.006,.005,blue)
        loop("Crown",(0,.049,.146),.132,.019,snow,(-.34,0,0)).scale=(.92,1.09,1)
        panel("Forehead pad",(0,-.057,.162),.218,.066,.071,.032,rubber)
    elif version==3:
        for x in [-.066,0,.066]:
            panel("Tracking pod",(x,-.129,.078),.027,.073,.011,.013,rubber)
            for z in [.06,.095]:cyl("Camera",(x,-.137,z),.008,.005,obsidian,X)
    else:
        for x in [-.103,.103]:
            for z in [.044,.112]:cyl('Camera',(x,-.128,z),.008,.006,obsidian,X)
    for x in [-.135,.135]:
        cyl('Pivot',(x,-.024,.095),.027,.013,pearl if color==snow else ink,Y)
    parent=old
visor("PC VR",(-.364,-.239,.845),1.03,rubber,'pc',12)
sys.path.insert(0,str(Path(__file__).resolve().parent))
import station
group("05   |   Hardware gallery")
parent=root("Hardware gallery",(3.077,2.733,0),-44)
gallery=parent
violet=mat("Velour","56396a",.78)
box("Carcass",(0,.056,1.158),(1.473,.568,2.305),walnut,.064)
for i in range(3):
    z=.63+.51*i
    panel("Soft cove",(0,-.235,z+.237),1.344,.455,.03,.075,violet)
    box("Display ledge",(0,-.49,z-.018),(1.407,.55,.055),oak,.026)
    box("Underlight",(0,-.50,z+.454),(.953,.035,.01),lilac)
    light("Orchid pool",(0,-.535,z+.422),("72aaff","9b8cff","c889ff")[i],4,.72,(0,-.45,z),.16)
    if i==0:continue
    for j in [-1,1]:
        cyl("Display • base",(-.25+j*.084,-.456,z+.015),.084,.014,ink)
    box("Display • charging rail",(.30,-.508,z+.017),(.493,.274,.018),rubber,.008)
    box("Display • charge",(.30,-.647,z+.017),(.064,.002,.003),cyan)
    if i==1 and '--quest3' in sys.argv:
        station.quest3(sys.argv[sys.argv.index('--quest3')+1],obj,ink,z)
        continue
    if i==2 and '--quest3s' in sys.argv:
        station.quest3s(sys.argv[sys.argv.index('--quest3s')+1],obj,snow,rubber,obsidian,z)
    else:
        visor('Quest 3' if i==1 else 'Quest 3S',(-.25,-.46,z+.022),1.16,snow,3 if i==1 else 2)
    if i==2 and '--touch' in sys.argv:
        station.touch_pair(sys.argv[sys.argv.index('--touch')+1],obj,snow,z)
        for side in (-1,1):
            cyl("Touch Plus • cradle",(.30+side*.106,-.505,z+.036),.059,.024,ink,e=.008)
        continue
    for sign in [-1,1]:
        x=.30+sign*.116
        cyl("Charging dock",(x,-.518,z+.039),.075,.026,ink)
        rod("Touch grip",(x,-.52,z+.05),(x+sign*.031,-.55,z+.195),.032,snow)
        cyl("Touch pad",(x+sign*.03,-.547,z+.196),.052,.042,snow,(.65,0,0))
        cyl("Thumb disk",(x+sign*.03,-.559,z+.218),.046,.009,rubber,(.65,0,0))
        cyl("Thumbstick",(x+sign*.014,-.58,z+.236),.012,.024,ink,(.65,0,0))
box("Top cap",(0,-.49,2.16),(1.414,.56,.069),oak,.033)
parent=root("PS4 station",(-.326,-.49,.535))
if '--ps4' in sys.argv:
    station.console(sys.argv[sys.argv.index('--ps4')+1],mesh,rubber,silver,brass)
    light("PS4 • shelf wash",(.05,-.225,.388),"9ebcff",.53,.32,(0,-.116,.13),.14)
else:
    for side in [-1,1]:
        for k in range(25):
            box("PS4 • side vent",(side*.26-.019,-.164+k*.014,.178),(.008,.006,.02),obsidian,.001)
    for i in range(2):
        box("PS4 • tier",(-.019,.008*i,.146+.064*i),(.53,.397,.055),rubber if i==0 else ink,.008)
        box("PS4 • accent",(-.121,.008*i,.175+.064*i),(.006,.397,.0028),blue)
    box('PS4 • disc opening',(-.129,-.196,.177),(.288,.007,.009),obsidian,.002)
    box('PS4 • disc lip',(-.129,-.198,.185),(.288,.004,.002),silver,.0005)
    box('Front LED',(-.121,-.188,.209),(.006,.007,.06),blue)
    for x in [.12,.177]:
        box("USB • bezel",(x,-.192,.21),(.039,.009,.017),silver)
        box("USB • socket",(x,-.199,.21),(.033,.007,.013),obsidian)
parent=gallery
parent=root("PS VR station",(.285,-.494,.147))
if '--psvr' in sys.argv:
    station.headset(sys.argv[sys.argv.index('--psvr')+1],obj)
else:
    visor("PS VR • original",(-.104,-.041,.494),1.39,snow,'psvr',-9)
for i in range(2):
    x=.155+.109*i
    cyl("Move • cradle",(x,0,.509),.056,.032,ink)
    if '--psvr' in sys.argv:
        light('Beacon glow',(x,-.03,.718),'ff58af' if not i else '49baff',.24,.037)
        continue
    lathe("Move • wand",(x,0,.52),[(.025,0),(.025,.046),(.019,.152),(.028,.22),(.027,.239),(.018,.245)],rubber)
    for z in [.555,.726,.749]:
        loop("Move • grip seam",(x,0,z),.025,.0018,ink)
    cyl("Move • select",(x,-.026,.689),.012,.011,rubber,X)
    for z in [.708,.666]:cyl("Button",(x,-.027,z),.009,.008,silver,X)
    oval("Move • beacon",(x,0,.801),(.045,)*3,pink if not i else cyan)
    light('Beacon glow',(x,-.03,.798),'ff58af' if not i else '49baff',.38,.056)


group("07   |   PS5 • front USB-C & launch light")
dock_yaw=-46
parent=root("PS5 • dock",(3.28,1.16,0),dock_yaw)
dock=parent
lathe("Turned oak side table",O,[(.275,.003),(.31,.03),(.296,.07),(.28,.319),(.309,.356),(.34,.363),(.354,.375),(.354,.412),(.34,.429)],oak,steps=96)
loop("Solid brass inlay",(0,0,.37),.344,.005,brass)
for j in range(48):
    theta=tau*j/48
    rod("Pedestal • fluting",(.305*cos(theta),.305*sin(theta),.049),
        (.286*cos(theta),.286*sin(theta),.335),.006,walnut)
# Original disc edition, modelled in metres. The foot is centred on the
# asymmetrical enclosure rather than on the USB port.
cyl("PS5 • plinth",(.013,0,.436),.0745,.014,rubber,e=.004)
loop("PS5 • plinth trim",(.013,0,.433),.073,.0007,silver)
lightmat=mat("PS5 • light guide","318aff",emit=3)
dock['launch']=0.0
dock.id_properties_ui('launch').update(min=0.,max=1.,description='Idle blue to launch white')
def driven(owner,prop,ix,control,key,formula):
    f=owner.driver_add(prop,ix) if ix is not None else owner.driver_add(prop)
    d=f.driver;v=d.variables.new();v.name='value';v.type='SINGLE_PROP'
    v.targets[0].id=control;v.targets[0].data_path='["'+key+'"]'
    d.expression=formula
em=lightmat.node_tree.nodes.get('Principled BSDF').inputs
for idx,exp in [(0,'.03 + .97*value'),(1,'.25 + .75*value'),(2,'1.0')]:
    driven(em['Emission Color'],'default_value',idx,dock,'launch',exp)
driven(em['Emission Strength'],'default_value',None,dock,'launch','3+2*value')
# Swept side plates. Independent profiles for the front and back edges
# twist in opposite directions. The drive widens only the lower right.
base_z=.443
def plate(t,a,side):
    f=.5-.5*cos(pi*t)
    width=.0415-.021*((1-f)*(1-a)**4+f*a**4)+.0015*cos(2*pi*t)+.002*cos(pi*a)
    if side==1:
        drive=.0688-.0248*(t*t*(3-2*t))
        lip=min(1.,a/.091)
        back=min(1.,(1-a)/.44)
        width+=max(0,drive-width)*lip*lip*(3-2*lip)*back*back*(3-2*back)
    return side*width
def height(t):return base_z+.390*t
def core_width(t):return .017+.010*t*t
rows=[]
for j in range(25):
    t=j/24;w=core_width(t)
    rows.append([(-w,-.120,height(t)),(w,-.120,height(t)),(w,.120,height(t)),(-w,.120,height(t))])
rings('PS5 • black central chassis',rows,obsidian,bevel=.004,smooth=False)
for side in [-1,1]:
    verts=[];fs=[]
    for j in range(33):
        t=j/32
        for i in range(41):
            a=i/40
            x=plate(t,a,side)-side*.0014
            verts.append((x,.26*a-.13,height(t)))
            if i*j:
                k=len(verts)-1
                face=(k-42,k-41,k,k-1)
                fs.append(face if side>0 else tuple(reversed(face)))
    o=mesh("PS5 • flowing porcelain",verts,fs,snow,smooth=True)
    mod=o.modifiers.new("Plate thickness","SOLIDIFY");mod.thickness=.0028;mod.offset=0
    mod=o.modifiers.new("Soft edge","BEVEL");mod.width=.001;mod.segments=3
    # Dark backing and fins stop at the inside of the front lip, before
    # the drive shoulder flares out. A wide fin would pierce the drive.
    if side<0:
        inner=[]
        for j in range(25):
            t=j/24
            w=abs(plate(t,0,side))-.002
            inner.append([(-w,-.108,height(t)),(w,-.108,height(t)),(w,-.096,height(t)),(-w,-.096,height(t))])
        rings("PS5 • vent liner",inner,rubber,bevel=.001,smooth=False)
    for j in range(32):
        t=(j+.5)/32
        w=abs(plate(t,0,side))-.0022
        box("PS5 • intake",(side*w*.5,-.112,height(t)),(w,.014,.006),rubber,.001)
        w=abs(plate(t,1,side))-.004
        box("PS5 • exhaust",(side*w*.5,.111,height(t)),(w,.013,.005),ink,.0007)
    for i in range(27):
        a=(i+1)/28
        w=abs(plate(1,a,side))-.004
        box("PS5 • crown fin",(side*w*.5,.252*a-.126,height(1)-.006),(w,.004,.009),ink,.0008)
    path("PS5 • status strip",[(side*core_width(t),-.120,height(t)) for t in (.5,.61,.74,.87,.96,.985)]+
        [(side*.027,y,height(1)-.002) for y in (-.116,-.094,-.046,0)],.00175,lightmat)
# Recess the optical drive slit on the chamfered face. Keep it attached to
# the changing side contour at every height.
path("PS5 • disc slot",[(plate(t,.044,1),-.1192,height(t)) for t in (.046,.12,.20,.29,.37)],.0019,obsidian)
for z in [.042,.066]:box("Power & eject",(0,-.121,base_z+z),(.0024,.002,.014),silver,.0008)
box("USB-A • surround",(0,-.121,base_z+.186),(.007,.003,.016),silver)
box("USB-A • port",(0,-.123,base_z+.186),(.005,.002,.013),rubber)
box("USB-A • tongue",(-.001,-.124,base_z+.186),(.0015,.001,.010),blue,.0004)
port_z=base_z+.1665
box("USB-C • rim",(0,-.121,port_z),(.008,.003,.013),silver)
box("USB-C • plug",(0,-.135,port_z),(.009,.026,.014),rubber,.002)
cyl("Strain relief",(0,-.155,port_z),.0045,.017,rubber,X)
for i in range(4):
    loop("USB-C • grip",(0,-.149-i*.003,port_z),.0045,.00055,ink,X)
light("Console • cast",(-.035,-.139,.754),"287aff",.17,.055)
def to_room(p):
    return dock.location+Matrix.Rotation(deg(dock_yaw),3,'Z')@Vector(p)
group("08   |   PS VR2 • tether rig")
# Ground contact from the pedestal to the edge of the viewer, with slack below the camera.
eye=Vector((0,-.48,1.24))
pts=[to_room(p) for p in [(0,-.161,port_z),(0,-.195,port_z-.002),(0,-.288,.562),(0,-.358,.446),(0,-.372,.398),(0,-.378,.268),(0,-.394,.108),(-.019,-.422,.043),(-.081,-.459,.013),(-.158,-.471,.009)]]
# Drape over the rug edge. The pile sits 32 mm above the boards.
pts.extend([(2.56,.963,.009),(2.233,1.078,.009),(1.89,1.26,.009),(1.556,1.399,.009),(1.376,1.388,.009),(1.311,1.371,.016),(1.264,1.355,.036),
            (1.216,1.343,.046),(1.131,1.334,.049),(1.027,1.328,.045),(.828,1.279,.044),
            (.68,1.159,.044),(.626,1.047,.048),(.6,.993,.044),(.569,.953,.023),(.543,.927,.01),
            (.495,.828,.009),(.462,.638,.009),(.492,.414,.009),(.584,.125,.009),(.596,-.182,.009),
            (.543,-.493,.009),(.413,-.69,.019),(.318,-.769,.093),(.265,-.79,.325),
            (.209,-.738,.797),(.127,-.641,1.087),(.061,-.562,1.172),(.026,-.516,1.205)])
# Only headset cameras dissolve the very near tether. Fixed in seat space so
# a panorama has no visible cross section, even at the rear seam.
tether_mat=rubber.copy()
tether_mat.name="Tether • near wearer fade"
nodes=tether_mat.node_tree.nodes;wire=tether_mat.node_tree.links.new
geo=nodes.new("ShaderNodeNewGeometry")
dist=nodes.new("ShaderNodeVectorMath");dist.operation='DISTANCE'
dist.inputs[1].default_value=eye
wire(geo.outputs['Position'],dist.inputs[0])
fade=nodes.new("ShaderNodeMapRange")
fade.interpolation_type='SMOOTHERSTEP'
fade.inputs[1].default_value=.31
fade.inputs[2].default_value=.96
wire(dist.outputs['Value'],fade.inputs[0])
mix=nodes.new("ShaderNodeMixShader");clear=nodes.new("ShaderNodeBsdfTransparent")
wire(fade.outputs[0],mix.inputs[0]);wire(clear.outputs[0],mix.inputs[1])
wire(nodes.get('Principled BSDF').outputs[0],mix.inputs[2])
wire(mix.outputs[0],nodes.get('Material Output').inputs[0])
tether=path("PS VR2 • continuous tether",pts,.004,tether_mat)
target=root("HMD • move tether end",pts[-1])
target.empty_display_type='SPHERE';target.empty_display_size=.047
target['hint']="Small headset adjustments only • independent of camera to allow room inspection"
for i,w in [(len(pts)-3,.17),(len(pts)-2,.66),(len(pts)-1,1.)]:
    h=tether.modifiers.new('Headset falloff','HOOK')
    h.object=target
    h.matrix_inverse=Matrix.Translation(-Vector(pts[-1]))
    h.strength=w
    h.vertex_indices_set([3*i,3*i+1,3*i+2])
group('09   |   Reading nook • reverse view')
parent=root("Rear wall",(0,-3.645,0),180)
box("Wainscot",(0,0,.48),(7.98,.16,.96),walnut)
box("Shelf cap",(0,-.078,.973),(7.93,.16,.041),oak)
for i in range(15):
    panel("Sound diffuser",((i-7)*.365,-.043,1.76),.314,1.387,.085,.106,felt)
for x in [-1.57,1.57]:
    box("Book shelf",(x,-.164,1.334),(1.24,.326,.065),oak,.019)
    box("Book shelf",(x,-.164,1.989),(1.24,.326,.065),oak,.019)
    for z in [1.372,2.027]:
        for i in range(11):
            a=x-.49+i*.066
            h=random.uniform(.21,.356)
            box('Spine',(a,-.215,z+h/2),(.061,.177,h),random.choice([denim,coral,pearl,brass,ink]),.006)
            box('Band',(a,-.306,z+.062),(.048,.005,.012),edge,.001)
        plant((x+.38,-.207,z),.78)
for rr,m in [(.48,lilac),(.392,blue),(.298,cyan)]:
    loop("Neon orbit",(0,-.16,1.961),rr,.006,m,X)
panel("Visor motif",(0,-.184,1.961),.386,.153,.041,.067,snow)
light("Neon bloom",(0,-.29,1.96),"727aff",13,.31)
box('Sofa base',(0,-.726,.269),(2.86,1.092,.42),ink,.171)
box('Backrest',(0,-.338,.718),(2.842,.327,.83),denim,.142)
for x in [-1.351,1.351]:box("Armrest",(x,-.809,.593),(.27,.98,.528),denim,.126)
for x in [-.79,0,.79]:
    box('Seat',(x,-.856,.504),(.78,.849,.245),felt,.098)
    box('Cushion',(x,-.535,.924),(.786,.298,.726),felt,.136,(deg(-11),0,0))
for s in [-1,1]:
    box("Throw pillow",(s*.948,-.895,.856),(.494,.252,.493),coral,.124,(deg(-14),deg(14*s),0))
    plant((s*2.24,-.886,0),2.65)
parent=None
for side in [-1]:
    parent=root("Wall • side",(side*3.958,-.556,0),-90*side)
    for i in [-2,-1,0,1,2]:
        panel("Absorber",(i*.712,0,.988),.654,1.626,.092,.116,felt)
    box('Credenza',(0,-.278,.332),(3.675,.544,.645),ink,.047)
    box('Credenza top',(0,-.278,.673),(3.721,.569,.062),oak,.023)
    for i in range(6):
        panel("Cabinet front",((i-2.5)*.597,-.55,.337),.574,.517,.028,.052,walnut)
    plant((1.24,-.27,.707),1.57)
    box('Deck plinth',(-.374,-.358,.755),(.65,.394,.095),walnut,.026)
    cyl('Platter',(-.44,-.346,.812),.181,.032,ink)
    cyl('Record',(-.44,-.346,.838),.164,.018,obsidian)
    cyl('Centre',(-.44,-.346,.849),.042,.006,coral)
    rod('Pickup',(-.16,-.236,.882),(-.342,-.419,.866),.008,silver)
    cyl('Arm rest',(-.16,-.236,.839),.027,.073,ink)
    for x in [-1.025,.38]:
        box('Bookshelf speaker',(x,-.263,.911),(.235,.224,.414),ink,.021)
        for z,r in [(.833,.085),(1.029,.044)]:
            cyl('Driver',(x,-.383,z),r,.022,rubber,X)
            loop('Suspension',(x,-.399,z),r*.886,.004,brass,X)
            oval('Dust cap',(x,-.403,z),(r*.32,r*.12,r*.32),felt)

    for i in range(3):
        x=-1.24+.676*i
        panel("Record sleeve",(x,-.112,1.144),.552,.552,.047,.023,[coral,denim,brass][i])
        cyl("Vinyl",(x,-.148,1.144),.208,.024,obsidian,X)
        cyl("Label",(x,-.168,1.144),.069,.018,[pearl,yellow,coral][i],X)
    parent=None


group('10   |   Practical lights & skylight')
light("Moonlight",(0,3.83,2.1),"758fff",105,1.97,(0,1.1,.43))
light("Sky fill",(-1.3,.01,2.81),"829fff",92,3.4,(0,2.5,.4))
light("Key • apricot",(-2.01,1.23,2.35),"ffd1ac",63,1.72,(-1.765,2.66,.711))
light("Lilac rim",(2.235,.613,2.098),"aa91ff",71,2.15,(1.187,2.568,.728))
light("Console • fill",(0,.01,1.83),"dfd8ff",32,2.6,(.09,2.45,.8))
for s in [-1,1]:
    light("Cove • warm",(s*1.65,3.879,.20),"ff962d",4,.741,(s*1.65,4.099,.015),.084)
    light("Rafter pool",(s*1.921,3.19,2.316),"9682ff",16,1.18,(s*1.7,4.15,2.5))
    light("Nook pool",(s*2.35,-1.84,2.316),"ffb880",53,1.48,(s*1.37,-3.3,.724))
light('Reading light',(0,-.7,2.82),'94a3ff',145,2.68,(0,-2.62,.45))
group('09B   |   Side wall • arcade & landing')
parent=root('Landing and door',(3.923,-.39,0),-90)
box("Door • architrave",(-.86,-.016,1.014),(1.208,.105,2.035),oak,.036)
box("Door • inset",(-.86,-.088,.973),(1.03,.057,1.944),walnut,.021)
for i in range(7):
    box("Door • flute",(-1.302+i*.147,-.129,.978),(.124,.044,1.839),oak,.015)
for j in range(3):
    cyl("Door • port",(-.86,-.165,1.695-.251*j),.106,.037,ink,X)
    cyl("Door • glass",(-.86,-.184,1.695-.251*j),.084,.018,lilac,X)
rod('Handle',(-.459,-.202,.787),(-.459,-.202,1.116),.021,brass)
for z in [.81,1.097]:rod("Latch",(-.459,-.124,z),(-.459,-.202,z),.018,brass)
for i in range(3):
    x=.15+.21*i
    panel('Diffuser',(x,-.035,1),.155,1.72,.1,.074,felt)
# A little abstract, original orbit arcade cabinet.
arcade=root("Orbit cabinet",(1.304,-.275,0),-8)
parent=arcade
box('Cabinet',(0,-.165,.823),(.818,.568,1.644),ink,.067)
for x in [-.396,.396]:
    box('Tangerine rails',(x,-.16,.83),(.07,.641,1.66),coral,.028)
    box('Rail luminaire',(x,-.49,1.22),(.011,.013,.708),pink)
panel('Marquee',(0,-.462,1.53),.694,.162,.065,.044,denim)
for x,m in zip([-.168,0,.168],[cyan,pink,warm]):
    loop("Orbit",(x,-.503,1.53),.047,.006,m,X)
panel("CRT • glass",(0,-.464,1.175),.65,.462,.035,.068,obsidian)
for rr,m in [(.157,lilac),(.113,blue),(.069,pink)]:loop("Orbit",(0,-.49,1.175),rr,.003,m,X)
oval('Planet',(-.103,-.498,1.225),(.03,.012,.03),cyan)
oval('Star',(0,-.498,1.175),(.037,.013,.037),warm)
box('Control panel',(0,-.592,.86),(.846,.358,.094),walnut,.032)
for x in [-.207,.168]:
    cyl('Stick',(x,-.587,.952),.011,.092,silver)
    oval("Ball",(x,-.587,1.007),(.034,)*3,coral)
    for i,m in enumerate([pink,cyan]):
        cyl("Fire",(x+.092+i*.064,-.616,.924),.026,.028,m)
panel("Coin return",(0,-.469,.49),.198,.25,.037,.023,obsidian)
for x in [-.045,.045]:panel("Slot",(x,-.499,.509),.014,.074,.013,.005,warm)
light('Arcade • bleed',(0,-.613,1.168),"9656ff",4,.3)
parent=None
light('Arcade spot',(2.09,-.983,2.411),'ffcc9a',77,1.51,(3.94,-.5,.752))
light('Vinyl spot',(-2.09,-.983,2.411),'ffcc9a',68,1.51,(-3.94,-.5,.752))
group('09C   |   Roof lanterns')
for y in [-2.57,-.82,1.54,3.37]:
    box("Fixture",(0,y,3.769),(.202,.755,.135),ink,.037)
    box("Lantern",(0,y,3.706),(.137,.669,.026),warm,.011)
    light('Vault glow',(0,y,3.649),'ffbb7d',12,.56,(0,y,2.65),.115)
for sign in [-1,1]:
    box('Eave',(sign*3.958,.157,1.89),(8.012,.122,.219),walnut,.021,(0,0,pi/2))
    box('Eave • light strip',(sign*3.892,.157,1.835),(8.012,.012,.014),warm,.003,(0,0,pi/2))
group('02B   |   Pile • surface detail')
# Small clumps of pile. One mesh for the whole rug.
random.seed(47)
verts=[];fs=[]
for i in range(56000):
    a=random.random()*tau;r=1.649*math.sqrt(random.random())
    x=r*cos(a);y=2.31+.86*r*sin(a)
    k=len(verts);w=random.uniform(.002,.006)
    verts.extend([(x-w,y-w,.031),(x+w,y-w,.031),(x,y+w,.031),(x+.003,y,.034+random.random()*.004)])
    fs.extend([(k,k+1,k+3),(k+1,k+2,k+3),(k+2,k,k+3)])
mesh('Tufted wool • optional detail',verts,fs,denim)

group("11   |   Cameras & UI clearance • guides only")
def camera(name,p,look,lens):
    data=b.data.cameras.new(name)
    data.lens=lens;data.clip_start=.025;data.clip_end=100
    data.display_size=.18
    return obj(name,data,p,(Vector(look)-Vector(p)).to_track_quat('-Z','Y').to_euler())
front=camera('01 • Player',eye,(0,4.15,.783),15.85)
reverse=camera('02 • Behind the player',eye,(0,-3.48,1.0),16.7)
detail=camera('03 • PS5 cable',(2.42,.542,.865),(3.28,1.16,.618),49)
left=camera('04 • PlayStation VR',(1.32,.82,1.35),(3.077,2.733,1.385),34)
camera('10 • Seated right',eye,(3.08,1.884,.96),30)
camera('09 • Workbench',(-1.69,1.11,1.49),(-2.74,3.34,1.095),34)
down=camera('05 • Look down',eye,(.6,.495,.116),16.2)
pano=camera('06 • Seated 360',eye,eye+Vector((0,1,0)),18)
pano.data.type='PANO'
pano.data.panorama_type='EQUIRECTANGULAR'
for cam in (front,reverse,down,pano):cam.data.clip_start=.155
guide=root("Home • clearance • toggle overlays",eye+Vector((0,1.38,-.137)))
guide.empty_display_type='CUBE';guide.empty_display_size=1
guide.scale=(.724,.032,.394)
guide.rotation_euler.x=-.096
guide['description']="Central safe composition (1.448 m × 0.788 m), no interface baked into scene"
for look,vec in [('07 • Vinyl',(-1,0,-.102)),('08 • Arcade',(1,0,-.102))]:
    camera(look,eye,eye+Vector(vec),19.6).data.clip_start=.155
S.camera=front
S.render.filepath="//Player.png"
readme=b.data.texts.new("START HERE")
readme.write("""TWILIGHT LOFT   /   GHOST VR
01 Player is the seated view. Use the other cameras to inspect details and the lounge.
The Home clearance empty only appears in overlays. It does not render.
Move HMD • move tether end a few centimetres to pose the free end. The endpoint is independent of the inspection cameras.
Select PS5 • dock and adjust its launch property from 0 to 1 to fade the LED from blue to white.
All geometry and materials are local. Nothing is linked from the concept artwork.
""")
for a in b.context.screen.areas if b.context.screen else []:
    if a.type=='VIEW_3D':
        space=a.spaces.active
        space.region_3d.view_perspective='CAMERA'
        space.region_3d.view_camera_zoom=8
        space.overlay.show_overlays=False
        space.shading.color_type='MATERIAL'
        space.shading.light='STUDIO'
        space.shading.show_cavity=True
b.context.view_layer.update()
b.ops.wm.save_as_mainfile(filepath=str(blend),compress=True)
print('Saved',blend,len(S.objects),'objects')

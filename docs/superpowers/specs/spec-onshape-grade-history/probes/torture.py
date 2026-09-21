import FreeCAD as App, Part, Sketcher, math
from FreeCAD import Vector as V
R=3.0; PD=5.0; H=30.0

import os
SETTLE=int(os.environ.get('SETTLE','0'))
def settle(d):
    for _ in range(SETTLE):
        for o in d.Objects: o.touch()
        d.recompute()
def near(a,b,t=1e-3): return abs(a-b)<t

def build(W=40.0,T=10.0,chamfer=False,hole=False):
    d=App.newDocument("t"); b=d.addObject("PartDesign::Body","Body")
    s1=b.newObject("Sketcher::SketchObject","S1")
    s1.AttachmentSupport=[(d.getObject("XY_Plane") or b.Origin.OriginFeatures[3],"")]; s1.MapMode="FlatFace"
    p=[V(0,0,0),V(W,0,0),V(W,H,0),V(0,H,0)]
    for i in range(4): s1.addGeometry(Part.LineSegment(p[i],p[(i+1)%4]))
    for i in range(4): s1.addConstraint(Sketcher.Constraint("Coincident",i,2,(i+1)%4,1))
    s1.addConstraint(Sketcher.Constraint("Horizontal",0)); s1.addConstraint(Sketcher.Constraint("Horizontal",2))
    s1.addConstraint(Sketcher.Constraint("Vertical",1)); s1.addConstraint(Sketcher.Constraint("Vertical",3))
    s1.addConstraint(Sketcher.Constraint("Coincident",0,1,-1,1))
    ci=s1.addConstraint(Sketcher.Constraint("DistanceX",0,1,0,2,W)); s1.renameConstraint(ci,"width")
    s1.addConstraint(Sketcher.Constraint("DistanceY",1,1,1,2,H))
    if hole: add_hole(d,s1)
    pad=b.newObject("PartDesign::Pad","Pad"); pad.Profile=s1; pad.Length=T; d.recompute(); settle(d)
    return d,b,s1,pad

def add_hole(d,s1):
    g=s1.addGeometry(Part.Circle(V(30,15,0),V(0,0,1),3))
    s1.addConstraint(Sketcher.Constraint("Diameter",g,6))
    s1.addConstraint(Sketcher.Constraint("DistanceX",-1,1,g,3,30))
    s1.addConstraint(Sketcher.Constraint("DistanceY",-1,1,g,3,15))

def pick_vertical_edges_at_x(shape,x):
    out=[]
    for i,e in enumerate(shape.Edges):
        if len(e.Vertexes)==2 and isinstance(e.Curve,Part.Line):
            a,c=e.Vertexes[0].Point,e.Vertexes[1].Point
            if near(a.x,x) and near(c.x,x) and near(a.y,c.y) and not near(a.z,c.z) and (near(a.y,0) or near(a.y,H)):
                out.append("Edge%d"%(i+1))
    return out

def top_face(shape,z):
    for i,f in enumerate(shape.Faces):
        if isinstance(f.Surface,Part.Plane) and near(f.CenterOfMass.z,z) and f.normalAt(0,0).z>0.9:
            return "Face%d"%(i+1)

def finish(d,b,s1,pad,W,T,chamfer=False):
    names=pick_vertical_edges_at_x(pad.Shape,W); assert len(names)==2,names
    fil=b.newObject("PartDesign::Fillet","Fillet"); fil.Base=(pad,names); fil.Radius=R; d.recompute(); settle(d)
    last=fil
    if chamfer:
        # top arc of fillet at x~W, z=T
        arcs=[ "Edge%d"%(i+1) for i,e in enumerate(fil.Shape.Edges) if isinstance(e.Curve,Part.Circle) and near(e.Vertexes[0].Point.z,T) and e.Vertexes[0].Point.x>W-R-0.1 and near(e.Vertexes[0].Point.y,0) or False]
        arcs=[ "Edge%d"%(i+1) for i,e in enumerate(fil.Shape.Edges) if isinstance(e.Curve,Part.Circle) and near(e.Vertexes[0].Point.z,T) and near(e.Vertexes[-1].Point.z,T) and min(e.Vertexes[0].Point.y,e.Vertexes[-1].Point.y)<1e-3 and max(e.Vertexes[0].Point.x,e.Vertexes[-1].Point.x)>W-1e-3]
        assert len(arcs)==1,arcs
        ch=b.newObject("PartDesign::Chamfer","Chamfer"); ch.Base=(fil,arcs); ch.Size=1.0; d.recompute(); settle(d); last=ch
    tf=top_face(last.Shape,T); assert tf
    s2=b.newObject("Sketcher::SketchObject","S2"); s2.AttachmentSupport=[(last,tf)]; s2.MapMode="FlatFace"; d.recompute(); settle(d)
    o=s2.Placement.Base
    return d,b,s1,pad,fil,last,s2,tf,o

def add_circle_and_pocket(d,b,s2,last):
    # place circle so that its GLOBAL center is (10,15): convert via sketch placement
    loc=s2.Placement.inverse().multVec(V(10,15,0)); 
    g=s2.addGeometry(Part.Circle(V(loc.x,loc.y,0),V(0,0,1),4))
    s2.addConstraint(Sketcher.Constraint("Diameter",g,8))
    s2.addConstraint(Sketcher.Constraint("DistanceX",-1,1,g,3,loc.x))
    s2.addConstraint(Sketcher.Constraint("DistanceY",-1,1,g,3,loc.y))
    pk=b.newObject("PartDesign::Pocket","Pocket"); pk.Profile=s2; pk.Type=0; pk.Length=PD; d.recompute(); settle(d)
    return pk

def analyze(d,b,W,T,hole,chamfer,label):
    res={}
    bad=[o.Name+":"+"/".join(o.State) for o in d.Objects if ("Invalid" in o.State or "Error" in str(o.State)) or (hasattr(o,"isValid") and not o.isValid())]
    sh=b.Shape
    res["errors"]=bad
    res["valid"]=sh.isValid(); res["solids"]=len(sh.Solids); res["vol"]=round(sh.Volume,3)
    exp=W*H*T-2*(R*R-math.pi*R*R/4)*T-math.pi*16*PD-(math.pi*9*T if hole else 0)
    res["exp_vol"]=None if chamfer else round(exp,3)
    cyl=[]
    for f in sh.Faces:
        if isinstance(f.Surface,Part.Cylinder):
            c=f.Surface; cyl.append((round(c.Radius,2),round(c.Center.x,2),round(c.Center.y,2),round(f.BoundBox.ZMin,2),round(f.BoundBox.ZMax,2)))
    res["cyl"]=sorted(cyl)
    return res

def scenario(edit, chamfer=False):
    W=40.0;T=10.0
    d,b,s1,pad=build(W,T)
    d,b,s1,pad,fil,last,s2,tf,o=finish(d,b,s1,pad,W,T,chamfer)
    pk=add_circle_and_pocket(d,b,s2,last)
    base=analyze(d,b,W,T,False,chamfer,"base")
    hole=False
    if edit=="E1": W=60.0; s1.setDatum("width",App.Units.Quantity("60 mm"))
    elif edit=="E2": T=20.0; pad.Length=T
    elif edit=="E3": hole=True; add_hole(d,s1)
    d.recompute()
    edited=analyze(d,b,W,T,hole,chamfer,edit)
    edited["s2_origin"]=(round(s2.Placement.Base.x,2),round(s2.Placement.Base.y,2),round(s2.Placement.Base.z,2))
    # ground truth: fresh build with final params
    d2,b2,s12,pad2=build(W,T,hole=hole)
    d2,b2,s12,pad2,fil2,last2,s22,tf2,o2=finish(d2,b2,s12,pad2,W,T,chamfer)
    add_circle_and_pocket(d2,b2,s22,last2)
    fresh=analyze(d2,b2,W,T,hole,chamfer,"fresh")
    App.closeDocument(d.Name); App.closeDocument(d2.Name)
    return base,edited,fresh

for name,edit,ch in [("BASE","none",False),("E1","E1",False),("E2","E2",False),("E3","E3",False),("E4 chamfer+E1","E1",True)]:
    try:
        base,ed,fr=scenario(edit,ch)
        print("=====",name); 
        if name=="BASE": print("base:",base)
        print("edited:",ed); print("fresh :",fr)
        ok = (not ed["errors"]) and ed["valid"] and ed["solids"]==1 and abs(ed["vol"]-fr["vol"])<0.001*fr["vol"] and ed["cyl"]==fr["cyl"] and (ed["exp_vol"] is None or abs(ed["vol"]-ed["exp_vol"])<0.001*ed["exp_vol"])
        print("VERDICT:", "PASS" if ok else "FAIL")
    except Exception as e:
        import traceback; print("=====",name,"EXCEPTION",e); traceback.print_exc()

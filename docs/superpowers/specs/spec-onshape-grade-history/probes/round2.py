import os,time,tempfile
SP="/private/tmp/claude-501/-Users-laptop-Documents-Coding-projects-EasyCad/66eff2f3-0d62-4068-892a-b27c38e705e6/scratchpad"
src=open(SP+"/torture.py").read().split("for name,edit,ch in")[0]
src=src.replace("    if hole: add_hole(d,s1)\n","    if hole: add_hole(d,s1)\n    if MOD: MOD(s1)\n",1)
exec("MOD=None\n"+src)

def notch(s1):
    s1.delGeometry(2)   # old top edge (W,H)->(0,H); geo 3 becomes 2
    W=s1.getDatum("width").Value
    pts=[V(W,H,0),V(25,H,0),V(25,H-5,0),V(15,H-5,0),V(15,H,0),V(0,H,0)]
    ids=[s1.addGeometry(Part.LineSegment(pts[i],pts[i+1])) for i in range(5)]
    s1.addConstraint(Sketcher.Constraint("Coincident",1,2,ids[0],1))
    for i in range(4): s1.addConstraint(Sketcher.Constraint("Coincident",ids[i],2,ids[i+1],1))
    s1.addConstraint(Sketcher.Constraint("Coincident",ids[4],2,2,1))
    for i in (0,2,4): s1.addConstraint(Sketcher.Constraint("Horizontal",ids[i]))
    for i in (1,3): s1.addConstraint(Sketcher.Constraint("Vertical",ids[i]))

def full(W=40.0,T=10.0,chamfer=False):
    d,b,s1,pad=build(W,T)
    d,b,s1,pad,fil,last,s2,tf,o=finish(d,b,s1,pad,W,T,chamfer)
    pk=add_circle_and_pocket(d,b,s2,last)
    return d,b,s1,pad,fil,s2,pk

def summ(d,b):
    bad=[o.Name+":"+"/".join(o.State) for o in d.Objects if ("Invalid" in o.State or hasattr(o,"isValid") and not o.isValid())]
    sh=b.Shape; cyl=sorted((round(f.Surface.Radius,2),round(f.Surface.Center.x,2),round(f.Surface.Center.y,2),round(f.BoundBox.ZMin,2),round(f.BoundBox.ZMax,2)) for f in sh.Faces if isinstance(f.Surface,Part.Cylinder))
    return dict(errors=bad,valid=sh.isValid(),solids=len(sh.Solids),vol=round(sh.Volume,3),cyl=cyl)

def verdict(ed,fr):
    ok=(not ed["errors"]) and ed["valid"] and ed["solids"]==1 and abs(ed["vol"]-fr["vol"])<=0.001*fr["vol"] and ed["cyl"]==fr["cyl"]
    return "PASS" if ok else "FAIL"

def report(name,ed,fr,extra=""):
    print("=====",name,verdict(ed,fr),extra); print("  edited:",ed); print("  fresh :",fr)

def close(*ds):
    for d in ds: App.closeDocument(d.Name)

def run(name,fn):
    try: fn()
    except Exception as e:
        import traceback; print("=====",name,"EXCEPTION:",e); traceback.print_exc()

def H1():
    d,b,s1,pad,fil,s2,pk=full()
    p=os.path.join(tempfile.gettempdir(),"h1.FCStd"); d.saveAs(p); close(d)
    d=App.openDocument(p); b=d.getObject("Body"); s1=d.getObject("S1")
    s1.setDatum("width",App.Units.Quantity("60 mm")); d.recompute()
    ed=summ(d,b)
    d2,b2,*_=full(60.0); fr=summ(d2,b2); report("H1 save/reopen then width 40->60",ed,fr); close(d,d2)
def H1b():  # reopen, edit, WITHOUT settle on reopened doc, then save reopen twice
    d,b,s1,pad,fil,s2,pk=full()
    p=os.path.join(tempfile.gettempdir(),"h1b.FCStd"); d.saveAs(p); close(d)
    for i in range(2):
        d=App.openDocument(p); d.recompute(); d.save(); close(d)
    d=App.openDocument(p); b=d.getObject("Body"); d.getObject("S1").setDatum("width",App.Units.Quantity("60 mm")); d.recompute()
    ed=summ(d,b); d2,b2,*_=full(60.0); report("H1b 2 extra save/load cycles then width edit",ed,summ(d2,b2)); close(d,d2)
def H2():
    d,b,s1,pad,fil,s2,pk=full(); notch(s1); d.recompute(); ed=summ(d,b)
    global MOD; MOD=notch
    d2,b2,*_=full(); MOD=None; report("H2 notch added to profile (top face outline changes)",ed,summ(d2,b2)); close(d,d2)
def H3():
    d,b,s1,pad,fil,s2,pk=full()
    tipbefore=b.Tip; b.Tip=pad; d.recompute()
    tf=top_face(pad.Shape,10.0)
    s3=b.newObject("Sketcher::SketchObject","S3"); s3.AttachmentSupport=[(pad,tf)]; s3.MapMode="FlatFace"; d.recompute()
    l=s3.Placement.inverse()
    q=[l.multVec(V(x,y,10)) for x,y in [(25,10),(35,10),(35,20),(25,20)]]
    for i in range(4): s3.addGeometry(Part.LineSegment(V(q[i].x,q[i].y,0),V(q[(i+1)%4].x,q[(i+1)%4].y,0)))
    for i in range(4): s3.addConstraint(Sketcher.Constraint("Coincident",i,2,(i+1)%4,1))
    p2=b.newObject("PartDesign::Pad","Pad2"); p2.Profile=s3; p2.Length=4; d.recompute(); settle(d)
    b.Tip=pk; d.recompute(); settle(d)
    print("  H3 order:",[o.Name for o in b.Group if o.isDerivedFrom("PartDesign::Feature")],"Fillet.Base:",fil.Base[0].Name,"BaseFeature:",fil.BaseFeature.Name if fil.BaseFeature else None,"Tip:",b.Tip.Name)
    ed=summ(d,b)
    # fresh: pad, boss, fillet, S2, pocket
    d2,b2,s12,pad2=build(); tf2=top_face(pad2.Shape,10.0)
    s32=b2.newObject("Sketcher::SketchObject","S3"); s32.AttachmentSupport=[(pad2,tf2)]; s32.MapMode="FlatFace"; d2.recompute()
    l=s32.Placement.inverse(); q=[l.multVec(V(x,y,10)) for x,y in [(25,10),(35,10),(35,20),(25,20)]]
    for i in range(4): s32.addGeometry(Part.LineSegment(V(q[i].x,q[i].y,0),V(q[(i+1)%4].x,q[(i+1)%4].y,0)))
    for i in range(4): s32.addConstraint(Sketcher.Constraint("Coincident",i,2,(i+1)%4,1))
    pp=b2.newObject("PartDesign::Pad","Pad2"); pp.Profile=s32; pp.Length=4; d2.recompute(); settle(d2)
    names=pick_vertical_edges_at_x(b2.Shape,40)
    f2=b2.newObject("PartDesign::Fillet","Fillet"); f2.Base=(pp,names); f2.Radius=R; d2.recompute(); settle(d2)
    tf3=top_face(f2.Shape,10.0)
    s22=b2.newObject("Sketcher::SketchObject","S2"); s22.AttachmentSupport=[(f2,tf3)]; s22.MapMode="FlatFace"; d2.recompute(); add_circle_and_pocket(d2,b2,s22,f2)
    report("H3 insert boss pad between Pad and Fillet",ed,summ(d2,b2)); close(d,d2)
def H4():
    d,b,s1,pad,fil,s2,pk=full()
    print("  H4 Suppressed property on Fillet:",hasattr(fil,"Suppressed"))
    if hasattr(fil,"Suppressed"): fil.Suppressed=True
    else: b.removeObject(fil); d.recompute()
    d.recompute(); ed=summ(d,b); print("  s2 states",s2.State,"pk",pk.State,"fil",fil.State if d.getObject("Fillet") else None)
    d2,b2,s12,pad2=build(); tf=top_face(pad2.Shape,10.0)
    s22=b2.newObject("Sketcher::SketchObject","S2"); s22.AttachmentSupport=[(pad2,tf)]; s22.MapMode="FlatFace"; d2.recompute(); add_circle_and_pocket(d2,b2,s22,pad2)
    report("H4 suppress Fillet",ed,summ(d2,b2)); close(d,d2)
def H5():
    global R
    d,b,s1,pad,fil,s2,pk=full(); fil.Radius=8.0; d.recompute(); R=8.0
    ed=summ(d,b); d2,b2,*_=full(); fr=summ(d2,b2); R=3.0
    report("H5 fillet radius 3->8",ed,fr); close(d,d2)
def H6():
    d,b,s1,pad,fil,s2,pk=full()
    idx=[i for i,c in enumerate(s1.Constraints) if c.Type=="DistanceY"][0]
    s1.setDatum(idx,App.Units.Quantity("4 mm")); d.recompute()
    ed=summ(d,b)
    print("===== H6 IMPOSSIBLE edit height 30->4"); print("  edited:",ed)
    print("  per-object:",[(o.Name,list(o.State)) for o in d.Objects if o.isDerivedFrom("PartDesign::Feature") or o.isDerivedFrom("Sketcher::SketchObject")])
    print("  body.Shape vol",round(b.Shape.Volume,3),"(base vol was 11710.044 -> if equal, stale geometry shown)")
def H7():
    d,b,s1,pad,fil,s2,pk=full()
    s1.setDatum("width",App.Units.Quantity("60 mm")); t=time.time(); d.recompute(); dt=(time.time()-t)*1000
    print("===== H7 recompute after width edit: %.0f ms"%dt); close(d)
for n,f in [("H1",H1),("H1b",H1b),("H2",H2),("H3",H3),("H4",H4),("H5",H5),("H6",H6),("H7",H7)]: run(n,f)

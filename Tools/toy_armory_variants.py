"""Original Mapwar shop models for the Toy Wars equipment classes.

Profiles use (forward, up), in centimetres relative to the shared hand mount.
The shapes and decoration belong to Mapwar; gameplay values live in ToyWeaponCatalog.h.
"""
from math import cos, hypot, sin, tau


def strut(p, start, end, radius, width, color, x=0):
    z, y = start
    dz, dy = end[0]-z, end[1]-y
    length = hypot(dz, dy)
    nz, ny = -dy*radius/length, dz*radius/length
    p.plate([(z+nz,y+ny), (end[0]+nz,end[1]+ny),
             (end[0]-nz,end[1]-ny), (z-nz,y-ny)], width, color, x, bevel=.35)


def open_tail(p, back, high, low, color):
    """Three moulded rails leave a through-hole visible from either side."""
    strut(p,(back,high),(-4,high),1.35,2.6,color)
    strut(p,(back,low),(-4,high-2),1.25,2.6,color)
    p.box(back-1.7,back+1.7,low-1,high+1.3,3.4,"ink")


def carry_loop(p, back, front, foot, crown, color):
    strut(p,(back,foot),(back+3,crown),1.25,2.25,color)
    strut(p,(front,foot),(front-3,crown),1.25,2.25,color)
    p.box(back+1.5,front-1.5,crown-1.25,crown+1.25,2.6,color)


def spool(p, z, y, width, r, paint, rim):
    """A transverse toy reel with visible cheeks on the two outside faces."""
    p.lathe([(-width,r*.82,r*.82),(-width+.7,r,r),(width-.7,r,r),(width,r*.82,r*.82)],
            paint,y=y,z=z,axis="lateral",sides=16)
    for side in (-1,1):
        at=side*width
        p.lathe([(at-.4,r*.66,r*.66),(at+.4,r*.66,r*.66)],rim,y=y,z=z,axis="lateral",sides=12)
    p.dial(z,y,width+.45,max(1.2,r*.31),paint)


def mg_quick(p):
    # Side-folding roller-skate frame, short fluted nose and a swept-down battery.
    p.plate([(-10,2),(-5,-1),(13,0),(19,4),(16,9),(-8,10)],3.8,"teal")
    for side in (-1,1):
        strut(p,(-11,3),(5,8),.9,.56,"pale",side*4.2)
    p.box(-13,-10,.5,8.3,4.8,"plum")
    p.dial(-7,4,4.3,2.1,"yellow")
    p.plate([(6,-1),(11,-1),(17,-8),(16,-11),(10,-10)],2.6,"navy")
    p.collar(15,26,3.1,"steel",6)
    p.nozzle(29,3.8,"yellow",6)
    p.box(2,10,8.8,12,1.4,"edge"); p.lamp(2,9,11.8,1.4,"teal")
    p.badge(1,13,3.5,1.1,3.81)
    return (0,6,29)


def mg_custom(p):
    # Arcade camera: open trapezoid at the shoulder, elevated finder, film reel.
    open_tail(p,-24,8,-5,"plum")
    p.plate([(-10,2),(5,-1),(18,1),(28,5),(23,11),(-8,11)],4.7,"blue")
    p.box(-5,15,2,9,4.9,"navy"); p.badge(-4,13,5.7,1.35,4.91)
    spool(p,12,-3.5,4.0,5,"teal","steel")
    carry_loop(p,-8,14,10,16.9,"pale")
    p.lamp(-3,8,18,1.6,"red")
    p.collar(23,38,3.0,"steel",6); p.collar(32,35,3.6,"teal",6)
    p.nozzle(42,4.1,"plum",6)
    return (0,6,42)


def mg_heavy(p):
    # Battery-powered arcade cabinet with a high roof and a wide hanging cassette.
    p.stock(-27,9,"yellow")
    p.plate([(-11,0),(12,-2),(27,3),(30,11),(24,14),(-9,12)],5.2,"plum")
    p.box(-7,13,3,10,5.5,"navy"); p.badge(-6,12,6.8,1.45,5.51)
    p.box(7,22,-11,2,5.6,"yellow",corner=2); p.box(6,23,-12,-8.5,6.2,"ink")
    p.chevrons(10,-4,5.68,"plum",3)
    p.collar(24,43,4.3,"steel",7)
    for z in (28,32,36):
        p.collar(z,z+1.5,5.45,"ink",7)
    p.nozzle(49,6.15,"yellow",7)
    p.lamp(-5,7,12.2,2.1,"red")
    return (0,7,49)


def sg_quick(p):
    # Two short stacked whistle chambers with a single bell and a knuckle loop.
    open_tail(p,-14,7,-3,"red")
    p.box(-6,14,-1,9,4.2,"navy"); p.badge(-5,11,5,1.25,4.21)
    p.collar(11,27,3.3,"steel",7.2); p.nozzle(33,4.4,"red",7.2)
    p.collar(10,26,2.3,"yellow",1.6); p.collar(24,28,2.8,"plum",1.6)
    strut(p,(9,1),(15,-5),1.2,2.7,"teal")
    strut(p,(15,-5),(24,1),1.0,2.7,"teal")
    p.dial(-4,2,4.3,1.45,"yellow")
    return (0,7.2,33)


def sg_custom(p):
    # Long trombone slide with open space between its lower rail and two bells.
    p.stock(-22,8,"blue")
    p.plate([(-10,1),(11,-1),(22,3),(20,10),(-8,11)],5,"teal")
    p.box(-8,11,2,9,5.2,"navy"); p.badge(-7,10,5.7,1.3,5.21)
    for x in (-2.7,2.7):
        p.collar(15,43,2.6,"steel",7,x); p.nozzle(47,3,"plum",7,x)
    p.collar(12,39,1.05,"pale",-2.4)
    for z in (13,32):
        p.box(z,z+2.8,-3.6,6,4.6,"blue")
    p.collar(17,28,2,"yellow",-2.4)
    p.lamp(-5,8,10.5,1.8,"teal"); p.dial(3,1.8,5.2,1.4,"yellow")
    return (-2.7,7,47)


def sg_heavy(p):
    # A three-bell parade horn; the top bell is the pulse point.
    p.plate([(-30,-4),(-23,-8),(-6,-1),(4,7),(-4,10),(-27,10)],4.5,"plum")
    p.box(-32,-28,-6,10,4.8,"ink")
    p.box(-10,19,-2,12,6.2,"yellow",corner=2); p.badge(-8,10,6,1.5,6.21)
    for x,y,r,end in ((0,9.8,3.8,45),(-3.9,3.5,3.15,40),(3.9,3.5,3.15,40)):
        p.collar(11,end-2,r,"steel",y,x); p.nozzle(end,r+1,"red",y,x)
    p.box(11,27,-4,1.6,7,"navy",corner=1.9)
    p.vents(12,-3,4,7.05); spool(p,5,-5,5.3,4.5,"plum","pale")
    p.lamp(-7,3,11.9,2,"red")
    return (0,9.8,45)


def rifle_custom(p):
    # A school observatory: an open long stock, double-shell telescope and sunshade.
    open_tail(p,-33,9,-7,"pale")
    p.plate([(-12,1),(10,-1),(36,3),(42,8),(35,11),(-10,11)],4.2,"blue")
    p.badge(-8,12,5.2,1.5,4.21)
    p.box(9,18,-5,1,3,"navy"); p.collar(31,61,2.0,"steel",6.8)
    p.collar(45,50,2.8,"yellow",6.8); p.nozzle(67,4.2,"teal",6.8)
    for z in (-6,11):
        p.box(z,z+3.2,9,15.1,2.45,"ink")
    p.lathe([(-16,3.2,3.2),(-13,3.8,3.8),(-4,2.9,2.9),(10,3,3),(18,5.2,5.2),(24,5.2,5.2)],"pale",y=17)
    p.collar(20,24.7,5.55,"navy",17); p.collar(24.7,25.1,4.55,"teal",17)
    p.dial(2,17,2.9,3.3,"yellow")
    for x in (-3.5,3.5):
        strut(p,(33,4),(43,-4),.85,1.15,"navy",x)
    return (0,6.8,67)


def carousel(p,count,radius,bore,tip,band_positions,trim):
    """The rotating section is a separate rigid skin; its hub carries the central light."""
    p.m.bone("Rotor","Grip",(0,0,0)); p.weight={"Rotor":1}
    for i in range(count):
        angle=tau*i/count
        x,y=radius*cos(angle),radius*sin(angle)
        p.collar(9,tip-2,bore,"steel",y,x)
        p.nozzle(tip,bore*1.11,trim,y,x)
    p.collar(8,tip,1.9,"edge")
    p.nozzle(tip+.5,2.15,trim)
    for z in band_positions:
        p.collar(z,z+2.7,radius+bore+.3,"navy")
        p.collar(z+.6,z+1.5,radius+bore+.55,trim)
    p.weight={"Grip":1}
    return (0,0,tip+.5)


def gat_quick(p):
    # A streamlined three-spoke pinwheel and a short open shoulder brace.
    open_tail(p,-23,7,-4,"teal")
    p.box(-14,12,-4,9,5.8,"navy",corner=2); p.badge(-12,4,4.6,1.4,5.81)
    p.collar(4,12,6.4,"teal")
    p.plate([(-15,-2),(-11,-8),(-1,-7),(4,-1)],4.1,"yellow")
    p.lamp(-9,1,8.6,2,"lime"); p.dial(5,3,5.9,1.7,"red")
    return carousel(p,3,3.8,2.1,39,(12,29),"teal")


def gat_custom(p):
    # Five brass pipes, side flywheel and a tall square carrying bridge.
    p.plate([(-29,0),(-21,-5),(4,-4),(15,2),(11,10),(-23,11)],7.2,"blue")
    p.box(-23,2,2,9,7.5,"navy"); p.badge(-22,-4,5.8,1.6,7.51)
    spool(p,-11,-4.5,7.1,6.0,"plum","yellow")
    carry_loop(p,-22,4,9.8,20,"teal")
    p.lamp(-16,-4,21.2,1.3,"pale"); p.collar(4,13,8.2,"steel")
    return carousel(p,5,4.8,2.2,51,(15,37),"yellow")


def gat_heavy(p):
    # Eight organ pipes, broad rear counterweight and twin side power reels.
    p.box(-34,10,-5,11,8.2,"navy",corner=3)
    p.plate([(-32,3),(-23,-2),(6,0),(14,7),(7,14),(-26,15)],8.5,"yellow")
    p.badge(-24,-3,7,1.65,8.51); p.vents(-3,5,3,8.55)
    spool(p,-18,-7,8.7,7.1,"plum","yellow")
    p.box(-31,-24,11,17,4.1,"ink"); p.lamp(-28,-20,15,2,"red")
    p.collar(2,14,10.2,"plum")
    return carousel(p,8,6.4,2.05,59,(15,40,50),"red")


def baz_quick(p):
    # A little fizzy-drink bottle. The tail is tapered; its neck widens into a short rim.
    p.lathe([(-20,3.7,3.7),(-17,5.9,5.9),(-10,6.5,6.5),(7,6.5,6.5),(14,4.5,4.5),
             (24,4.45,4.45),(31,6.2,6.2)],"lime",y=6)
    p.collar(-17,-14,6.25,"teal",6); p.collar(18,22,5.1,"navy",6)
    p.nozzle(37,7.4,"yellow",6)
    p.box(-9,10,1.1,8.5,6.3,"teal"); p.badge(-8,9,5.5,1.25,6.31)
    for x in (-2.9,2.9):
        strut(p,(-18,5),(-23,-.5),1,.75,"steel",x)
        strut(p,(-23,-.5),(-9,1),1,.75,"steel",x)
    p.plate([(7,11),(11,16),(14,16),(14,10.5)],1.7,"red")
    return (0,6,37)


def baz_custom(p):
    # A collapsible telescope: stepped silver/lime sleeves and an offset finder.
    p.lathe([(-29,5.3,5.3),(-26,7.8,7.8),(-11,7.8,7.8),(-7,6.2,6.2),
             (8,6.2,6.2),(13,7.8,7.8),(30,7.8,7.8)],"teal",y=7)
    p.collar(22,39,8.4,"steel",7); p.collar(33,47,9,"green",7)
    p.collar(43,53,9.4,"pale",7); p.nozzle(58,10.25,"teal",7)
    for z,r in ((-23,8.1),(-15,8.1),(25,8.6),(36,9.2)):
        p.collar(z,z+1.3,r,"navy",7)
    p.box(-9,14,1.8,10,7.05,"navy"); p.badge(-8,12,5.8,1.45,7.06)
    p.box(-16,-11,12,16,3,"blue"); p.box(3,7,12,16,3,"blue")
    p.lathe([(-19,2,2),(-17,2.8,2.8),(1,2.2,2.2),(7,3.3,3.3),(11,3.3,3.3)],"blue",x=2,y=17)
    p.collar(10.5,11.5,2.9,"yellow",17,2)
    return (0,7,58)


def baz_heavy(p):
    # A marching-band sousaphone bell, with a counterweight box and a high loop handle.
    p.lathe([(-34,7,7),(-29,9.4,9.4),(-19,9.4,9.4),(-12,6.8,6.8),(11,6.8,6.8),
             (25,7.9,7.9),(34,8.4,8.4),(45,10,10),(54,13,13),(59,14,14)],"green",y=7)
    p.box(-29,-14,-4,12,8.6,"plum",corner=2.5)
    p.box(-14,15,1,12,7.6,"navy"); p.badge(-12,10,6.2,1.6,7.61)
    carry_loop(p,-12,12,12,20,"yellow")
    for z,r in ((20,8.6),(29,8.9),(39,10.2),(49,12.4)):
        p.collar(z,z+2.2,r,"steel",7)
    p.nozzle(63,14.3,"yellow",7)
    p.vents(-28,1,4,8.65); p.dial(8,5,7.7,2.5,"red")
    return (0,7,63)


def gren_quick(p):
    # Toy bubble pistol, one little transverse soap cartridge and a broad short cup.
    p.plate([(-11,1),(-7,-1),(13,1),(19,6),(13,10),(-8,10)],4,"teal")
    spool(p,9,-2.8,4.3,5.1,"plum","yellow")
    p.box(-7,11,3,9,4.2,"navy"); p.badge(-6,10,5.9,1.3,4.21)
    p.lathe([(13,3.6,3.6),(18,4.1,4.1),(24,5.3,5.3),(28,5.6,5.6)],"green",y=6.5)
    p.nozzle(32,6.4,"lime",6.5); p.lamp(-6,2,9.7,1.6,"yellow")
    p.dial(-7,2,4.12,1.55,"red")
    return (0,6.5,32)


def gren_custom(p):
    # A gumball dispenser with a vertical-sided jar, dial and long scalloped nose.
    open_tail(p,-21,7,-5,"plum")
    p.box(-9,24,0,10,5.8,"green",corner=2)
    p.badge(-8,10,5.7,1.4,5.81)
    p.collar(19,43,5.2,"teal",6); p.nozzle(48,6.6,"plum",6)
    for z in (27,33,39):
        p.collar(z,z+1.3,5.6,"pale",6)
    spool(p,10,-3,5.5,7.1,"plum","teal")
    p.box(5,16,9,12,3.9,"navy")
    p.plate([(6,12),(16,12),(18,17),(14,20),(8,20),(4,17)],3.5,"teal")
    p.box(6.5,16,19,21,3.7,"yellow"); p.dial(10,16,3.5,2,"pale")
    return (0,6,48)


def gren_heavy(p):
    # A chunky marble hopper and an oversize winding wheel distinguish the burst model front and back.
    p.stock(-26,9,"plum")
    p.plate([(-12,0),(11,-2),(26,1),(31,7),(23,12),(-9,12)],6.5,"yellow")
    p.box(-10,11,2,9.5,6.7,"navy"); p.badge(-8,9,6,1.45,6.71)
    spool(p,13,-5,7.1,9,"red","pale")
    p.plate([(-8,11),(5,11),(11,21),(-11,21)],5,"green")
    p.box(-12,12,20,23,5.7,"lime",corner=1.2)
    p.chevrons(-6,15,5.05,"pale",3)
    p.collar(23,43,6.5,"green",6.8); p.collar(31,35,8,"plum",6.8)
    p.nozzle(52,9,"yellow",6.8)
    return (0,6.8,52)


MODELS = {
    ("MachineGun","quick"): mg_quick, ("MachineGun","custom"): mg_custom, ("MachineGun","heavy"): mg_heavy,
    ("Shotgun","quick"): sg_quick, ("Shotgun","custom"): sg_custom, ("Shotgun","heavy"): sg_heavy,
    ("Rifle","custom"): rifle_custom,
    ("Gatling","quick"): gat_quick, ("Gatling","custom"): gat_custom, ("Gatling","heavy"): gat_heavy,
    ("Bazooka","quick"): baz_quick, ("Bazooka","custom"): baz_custom, ("Bazooka","heavy"): baz_heavy,
    ("Grenade","quick"): gren_quick, ("Grenade","custom"): gren_custom, ("Grenade","heavy"): gren_heavy,
}

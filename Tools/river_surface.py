"""Cut the mapped channel out of the DEM and join the river, banks and bridge decks."""

import struct

import numpy as np
import shapely
from shapely.geometry import box
from shapely.geometry.polygon import orient

from survey_pavement import polygon_triangles, street_vertices


def terrain_height(ground, xy):
    """Interpolate the two triangles of the original two-metre terrain cell."""
    xy = np.asarray(xy)
    u, v = np.clip((xy.T+249)/2, 0, 249)
    x, y = u.astype(int), v.astype(int)
    a, b = u-x, v-y
    right, top = np.minimum(x+1, 249), np.minimum(y+1, 249)
    samples = ground[::-1]
    return ((1-np.maximum(a,b))*samples[y,x] + np.minimum(a,b)*samples[top,right] +
            np.maximum(a-b,0)*samples[y,right] + np.maximum(b-a,0)*samples[top,x])


def plane_height(coeff, xy):
    return xy @ coeff[:2] + coeff[2]


def crossings(wet, tiles):
    """Locate bridges in the source, also recognizing unlabelled roads that cross both banks."""
    spans = [p for p,_,_ in tiles.get("bridge",()) if wet.intersects(p)]
    shore = wet.boundary.difference(box(-250,-250,250,250).boundary)
    for centerline,width,_ in tiles.get("road_centerline",()):
        if not wet.intersects(centerline):
            continue
        for reach in shapely.get_parts(centerline.intersection(wet)):
            if reach.geom_type!="LineString" or reach.length<.1:
                continue
            ends = shapely.points([reach.coords[0], reach.coords[-1]])
            if np.any(shapely.distance(ends,shore)>.02):
                continue
            # A tangent on a curving shore can enter and exit along the same bank.
            # A crossing enters the channel interior for a substantial part of its span.
            middle = reach.interpolate(.5,normalized=True)
            if middle.distance(shore) >= .18*reach.length:
                spans.append(reach.buffer(width/2, quad_segs=2))
    return shapely.union_all(spans)


def surface_planes(water, ground, origin):
    """Retain each survey plane. Estimate levels only for polygons without a survey."""
    shapes = [p for p, _, _ in water]
    offset = np.array([0.,0.,origin])
    planes = [None if coeff is None else np.asarray(coeff)-offset for _,coeff,_ in water]
    measured = [i for i,p in enumerate(planes) if p is not None]
    index = shapely.STRtree([shapes[i] for i in measured]) if measured else None
    for i, p in enumerate(shapes):
        if planes[i] is not None:
            continue
        # Where OSM completes a surveyed reach, continue the level at their shared shore.
        neighbours = [] if index is None else index.query(p,predicate="dwithin",distance=.02)
        if len(neighbours):
            nearest = max((measured[j] for j in neighbours),
                          key=lambda j: p.boundary.intersection(shapes[j].boundary).length)
            planes[i] = planes[nearest]
            continue
        l,b,r,t = p.bounds
        axis = np.arange(-249,250,2)
        x,y = np.meshgrid(axis[(axis>=l)&(axis<=r)],axis[(axis>=b)&(axis<=t)])
        inside = shapely.contains_xy(p,x,y)
        sample = np.column_stack((x[inside],y[inside]))
        if not len(sample):
            sample = np.asarray(p.representative_point().coords)
        channel = np.percentile(terrain_height(ground,sample),20)
        shore = shapely.get_coordinates(p.boundary.segmentize(4))
        shore = shore[np.max(np.abs(shore),axis=1)<249.999]
        # A coarse DEM can be filled to the height of the quay or bridge above the water.
        level = min(channel, np.percentile(terrain_height(ground,shore),25)-.65) if len(shore) else channel
        planes[i] = np.array([0.,0.,level])
    return shapes, np.asarray(planes)


def cut_terrain(base, wet):
    cells = base.reshape(-1,3,8)
    l,b,r,t = wet.bounds
    xy = cells[:,:,:2]
    selected = np.flatnonzero((xy[:,:,0].max(axis=1)>=l)&(xy[:,:,0].min(axis=1)<=r)&
                              (xy[:,:,1].max(axis=1)>=b)&(xy[:,:,1].min(axis=1)<=t))
    polygons = shapely.polygons(xy[selected])
    shapely.prepare(wet)
    inside = shapely.covers(wet,polygons)
    keep = np.ones(len(cells),dtype=bool)
    keep[selected[inside]] = False
    edges = np.flatnonzero(~inside & shapely.intersects(wet,polygons))
    remnants = []
    for k, remainder in zip(edges,shapely.difference(polygons[edges],wet)):
        if remainder.area >= polygons[k].area-1e-10:
            continue
        idx = selected[k]
        keep[idx] = False
        tri = cells[idx].astype(float)
        basis = np.linalg.inv(tri[1:,:2]-tri[0,:2])
        for patch in polygon_triangles(remainder):
            remnants.append(tri[0]+(patch-tri[0,:2]) @ basis @ (tri[1:]-tri[0]))
    return np.concatenate([cells[keep].reshape(-1,8), *remnants]).astype("<f4",copy=False)


def bank_faces(wet, spans, ground, level_at):
    walls = []
    openings = spans.buffer(.02)
    for poly in shapely.get_parts(wet):
        poly = orient(poly,sign=1.)
        shoreline = poly.boundary
        banks = [(part,-3.) for part in shapely.get_parts(shoreline.difference(openings))]
        # A wall at a bridge abutment is visible from the water, but must let the player
        # step between the deck and the road even if their source elevations differ.
        banks.extend((part,-4.) for part in shapely.get_parts(shoreline.intersection(openings)))
        for bank,material in banks:
            if bank.geom_type!="LineString":
                continue
            coords = np.asarray(bank.coords)[:,:2]
            for a,b in zip(coords[:-1],coords[1:]):
                vector = b-a
                if np.linalg.norm(vector)<1e-7 or np.any((a==b)&(np.abs(a)>=249.99999)):
                    continue
                # Split at the original terrain triangle edges so the quay meets every bank vertex.
                cuts = [0.,1.]
                for s,e,offset in ((a[0],b[0],1),(a[1],b[1],1),(a[1]-a[0],b[1]-b[0],0)):
                    if abs(e-s)>1e-8:
                        values = np.arange(np.ceil((min(s,e)-offset)/2),np.ceil((max(s,e)-offset)/2))*2+offset
                        cuts.extend((values[(values>min(s,e))&(values<max(s,e))]-s)/(e-s))
                pts = a+np.unique(cuts)[:,None]*vector
                z = terrain_height(ground,pts)
                water_z = level_at(pts)-.12
                top,low = np.column_stack((pts,z)),np.column_stack((pts,water_z))
                normal = np.array([-vector[1],vector[0],0])/np.linalg.norm(vector)
                def vertices(xyz):
                    # The district renderer gives these bank faces their own paving material.
                    return np.column_stack((xyz,np.full(len(xyz),material),-xyz[:,2]/4,np.broadcast_to(normal,xyz.shape)))
                top,low = vertices(top),vertices(low)
                walls.append(np.stack((top[:-1],top[1:],low[1:],top[:-1],low[1:],low[:-1]),axis=1).reshape(-1,8))
    return np.concatenate(walls).astype("<f4") if walls else np.empty((0,8),dtype="<f4")


def bridge_decks(wet, spans, survey, ground, level_at):
    """A mapped crossing keeps its road surface, even when a DEM samples the channel below."""
    if spans.is_empty:
        return np.empty((0,8),dtype="<f4")
    measured = np.asarray(survey,dtype=float)
    normals = np.cross(measured[:,1]-measured[:,0],measured[:,2]-measured[:,0])
    top = abs(normals[:,2])>.1*np.linalg.norm(normals,axis=1)
    measured,normals = measured[top],normals[top]
    index = shapely.STRtree(shapely.polygons(measured[:,:,:2]))
    boundary = wet.boundary.difference(box(-250,-250,250,250).boundary)
    decks = []
    for span in shapely.get_parts(spans):
        if span.geom_type!="Polygon" or span.area<1e-7:
            continue
        ids = index.query(span,predicate="intersects")
        uncovered = span.difference(shapely.union_all(index.geometries.take(ids))) if len(ids) else span
        if uncovered.area<1e-7:
            continue
        shore = boundary.intersection(span)
        anchors = shapely.get_coordinates(shore.segmentize(2))
        if not len(anchors):
            anchors = np.asarray(span.exterior.segmentize(4).coords)
        center = anchors.mean(axis=0)
        heights = terrain_height(ground,anchors)
        gradient = np.linalg.lstsq(anchors-center,heights-heights.mean(),rcond=.02)[0]
        # Sample long decks along their length, retaining all mapped vertices at the sides.
        l,b,r,t = uncovered.bounds
        x,y = np.meshgrid(np.arange(np.floor(l/8)*8,r,8),np.arange(np.floor(b/8)*8,t,8))
        cells = shapely.box(x.ravel(),y.ravel(),x.ravel()+8,y.ravel()+8)
        points = [xy for part in shapely.intersection(cells,uncovered) for xy in polygon_triangles(part)]
        if not points:
            continue
        xy = np.concatenate(points)
        z = np.maximum((xy-center) @ gradient+heights.mean(),level_at(xy)+.45)
        pts = shapely.points(xy)
        if not shore.is_empty:
            mix = np.minimum(1.,shapely.distance(pts,shore)/2)
            z = terrain_height(ground,xy)*(1-mix)+z*mix
        # Meet the original surveyed pavement at partial-coverage seams.
        if len(ids):
            i,j = index.query(pts,predicate="dwithin",distance=.00005)
            if len(i):
                n,p = normals[j],measured[j,0]
                h = p[:,2]-((xy[i]-p[:,:2])*n[:,:2]).sum(axis=1)/n[:,2]
                order = np.argsort(-abs(z[i]-h),kind="stable")
                z[i[order]] = h[order]
        decks.append(street_vertices(np.column_stack((xy,z))))
    return np.concatenate(decks) if decks else np.empty((0,8),dtype="<f4")


def build(base, ground, origin, water, roads, survey):
    """Return dry terrain, bank walls, fallback road decks and independent visible water."""
    empty = np.empty((0,8),dtype="<f4")
    if not water:
        return base,empty,empty,np.empty((0,3),dtype="<f4")
    shapes,planes = surface_planes(water,ground,origin)
    wet = shapely.union_all(shapes)
    spans = wet.intersection(shapely.union_all([p for p,_,_ in roads if wet.intersects(p)]))
    index = shapely.STRtree(shapes)
    def level_at(xy):
        coeff = planes[index.nearest(shapely.points(xy))]
        return np.sum(coeff[:,:2]*xy,axis=1)+coeff[:,2]
    triangles = [np.column_stack((xy,plane_height(plane,xy)))
                 for p,plane in zip(shapes,planes) for xy in polygon_triangles(p)]
    surface = np.concatenate(triangles).astype("<f4") if triangles else np.empty((0,3),dtype="<f4")
    return cut_terrain(base,wet),bank_faces(wet,spans,ground,level_at),bridge_decks(wet,spans,survey,ground,level_at),surface


def write(path, surface):
    with path.open("wb") as output:
        output.write(struct.pack("<4sI",b"MWW1",len(surface)))
        output.write(np.asarray(surface,dtype="<f4").tobytes())

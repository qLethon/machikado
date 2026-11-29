
"""Place authored garment UV islands in the portrait atlas without disturbing other surfaces."""
import numpy as np


def free_rectangle(pixels, faces, width, height, size):
    step = 8
    cols, rows = (width+step-1)//step, (height+step-1)//step
    samples = pixels[faces]
    lo = np.maximum(0, np.floor((samples.min(1)-step)/step).astype(int))
    hi = np.minimum([cols, rows], np.ceil((samples.max(1)+step)/step).astype(int))
    field = np.zeros((rows+1, cols+1), dtype=np.int32)
    for x, y, sign in [(lo[:,0], lo[:,1], 1), (lo[:,0], hi[:,1], -1),
                       (hi[:,0], lo[:,1], -1), (hi[:,0], hi[:,1], 1)]:
        np.add.at(field, (y,x), sign)
    used = field.cumsum(0).cumsum(1)[:-1, :-1] > 0
    sums = np.pad(used, ((1,0),(1,0))).cumsum(0).cumsum(1)
    w, h = [(v+step-1)//step for v in size]
    if w<=cols and h<=rows:
        areas = sums[h:,w:] - sums[:-h,w:] - sums[h:,:-w] + sums[:-h,:-w]
        for y,x in np.argwhere(areas==0):
            if x*step+size[0]<=width and y*step+size[1]<=height:
                return int(x*step), int(y*step)
    return 0,height


def place(uv, indices, charts, size):
    """Return source vertex indices, atlas UVs, draw indices, height and image rectangles.

    Each chart supplies image dimensions, triangle IDs and their top-down corner UVs.
    Split only the corners that need their own UV, preserving skin weights and other channels.
    """
    width,height = size
    pixels = uv*np.array(size)
    faces = indices.reshape(-1,3).copy()
    source = np.arange(len(uv))
    layout = []
    for name,(chart_size,ids,coords) in charts.items():
        if chart_size[0]>width:
            raise ValueError(f'Garment chart {name} is wider than the character atlas')
        x,y = free_rectangle(pixels,faces,width,height,chart_size)
        height = max(height,y+chart_size[1])
        corners = np.column_stack((faces[ids].ravel(),np.asarray(coords).reshape(-1,2)))
        unique, remap = np.unique(corners,axis=0,return_inverse=True)
        faces[ids] = len(source)+remap.reshape(-1,3)
        source = np.concatenate((source,unique[:,0].astype(int)))
        pixels = np.vstack((pixels, unique[:,1:]*chart_size+[x,y]))
        layout.append((name,x,y))
    return source,pixels/[width,height],faces.ravel(),height,layout

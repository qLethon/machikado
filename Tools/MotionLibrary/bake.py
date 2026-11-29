"""Retarget HY-Motion takes, fit the toys with two-bone IK and bake in-place gameplay clips."""
from pathlib import Path
from functools import lru_cache
import numpy as np
from scipy.spatial.transform import Rotation as R
from scipy.signal import find_peaks
from prepare import SAMPLES
from catalog import weapons
from grip import grip_pose
from preview_rig import standing_scale
E=np.eye(3)
def unit(a):
    return a/np.maximum(np.linalg.norm(a,axis=-1,keepdims=True),1e-9)
def mv(r,v):return np.einsum('...ij,...j->...i',r,v)
def inv(m):return m.swapaxes(-1,-2)
def deg(ax,a):
    v=np.zeros(np.asarray(a).shape+(3,));v[...,ax]=np.deg2rad(a);return R.from_rotvec(v).as_matrix()
def ease(x):x=np.clip(x,0,1);return x*x*(3-2*x)
def peak(u,c,w):return np.exp(-((u-c)/w)**2)
def pulse(u):return np.sin(np.pi*np.clip(u,0,1))
def rotpart(mat,strength,limit=.5):
    v=R.from_matrix(mat).as_rotvec();return R.from_rotvec(np.clip(v,-limit,limit)*strength).as_matrix()
def between(a,b):
    a,b=unit(a),unit(b);axis=np.cross(a,b);s=np.linalg.norm(axis,axis=-1)
    angle=np.arctan2(s,np.sum(a*b,axis=-1));return R.from_rotvec(unit(axis)*angle[...,None]).as_matrix()
def qseq(mat):
    q=R.from_matrix(mat).as_quat()
    sign=np.r_[1,np.cumprod(np.where((q[:-1]*q[1:]).sum(axis=1)<0,-1,1))];return q*sign[:,None]
def height(u):
    return np.where((u>.23)&(u<.78),np.sin(np.pi*np.clip((u-.23)/.55,0,1))**1.02,0)

SPADE_SECTIONS=(0.,.48,.75,1.)

def spade_stroke(kind,t):
    if kind not in ('wind','swing','recover','strike','airstrike','layer'):return None
    if kind in ('wind','swing','recover'):
        u=t+('wind','swing','recover').index(kind)
    else:u=np.interp(t,SPADE_SECTIONS,[0,1,2,3])
    lift=ease(u/.93)
    drop=ease((u-1.08)/.90)
    settle=ease(u-2)
    return lift-drop,drop-settle,np.sin(np.pi*np.clip((u-1.08)/.90,0,1))**2,ease(u/.53)*(1-ease((u-2.18)/.82))

def spade_acting(c,t,gait,amp,phase,low,air,compress,look,stroke):
    """Chest-local wrist goals and tool orientation for the one-handed carry."""
    kind=c['kind']
    brisk=gait in ('Run','Sprint')
    dx,dz=c.get('dx',0),c.get('dz',0)
    # The left foot starts in front; the right arm comes forward with it.
    step=np.cos(phase)*amp*(1. if dz>=0 else -1.)
    pace=amp*(1. if brisk else .24)
    side=abs(dx)*(.55 if dz else 1.)
    arc=step*(.111 if brisk else .072)*(1.-.44*side)*(1.-.45*low)
    right=np.column_stack((-.091-.018*amp+.020*step*dx,
                           -.341+.058*pace+.047*low+.087*air+.30*compress,
                           .074+arc+.056*pace+.052*low+.048*air))
    left=np.column_stack((.072+.027*amp-.022*step*dx+.034*air,
                          -.362+.061*pace+.039*low+.087*air+.25*compress,
                          .047-arc*1.20+.062*pace+.05*low+.060*air))
    yaw=-28.-4*amp-6*air-6*step*dx
    pitch=24.-13*pace-30*low-35*air-48*compress-12*step+.40*look
    roll=-79.+6*step+4*low
    if kind in ('equip','swap','stow','airdraw'):
        hidden=ease(t) if kind=='stow' else 1-ease(t)
        right+=hidden[:,None]*[-.034,.015,-.195]
        yaw-=40*hidden
        pitch+=36*hidden
    if kind=='double':
        lift=np.sin(np.pi*t)**2
        right+=lift[:,None]*[-.045,.15,.025]
        left+=lift[:,None]*[.11,.080,-.035]
        pitch-=60*lift
        yaw-=14*lift
    if kind=='hit':
        recoil=peak(t,.27,.16)
        right+=recoil[:,None]*[-.020,.066,-.033]
        left+=recoil[:,None]*[.027,.055,.035]
        pitch-=17*recoil
    if kind in ('ko','respawn'):
        drop=ease(t) if kind=='ko' else 1-ease(t)
        right+=drop[:,None]*[-.065,.075,-.045]
        left+=drop[:,None]*[.092,.078,-.032]
        yaw-=46*drop
    # The three sections share endpoints with the full and moving versions.
    support=np.zeros_like(t)
    if stroke is not None:
        prep,finish,sweep,support=stroke
        carry=1-prep-finish
        right=right*carry[:,None]+prep[:,None]*[-.013,.324,.145]+finish[:,None]*[.070,-.236,.244]
        right[:,2]+=.119*sweep
        yaw=yaw*carry-13*prep+5*finish
        pitch=pitch*carry-127*prep+52*finish-8*sweep
        roll=roll*carry-85*prep-103*finish
    return right,left,deg(1,yaw)@deg(0,pitch)@deg(2,roll),support

PROFILES={
 'Spade':([-.17,.030,.11],-23,-27,.16),'MachineGun':([-.043,.147,.14],19,-2,.072),
 'Shotgun':([-.11,.126,.115],24,-3,.14),'Rifle':([-.086,.187,.100],15,0,.18),
 'Gatling':([-.068,.067,.125],25,7,.12),'Bazooka':([-.122,.242,.082],18,-4,.155),
 'Grenade':([-.023,.100,.120],32,-15,.095)}
SMPL_PARENTS=[-1,0,0,0,1,2,3,4,5,6,7,8,9,9,9,12,13,14,16,17,18,19]
@lru_cache(maxsize=None)
def take(name):
    with np.load(SAMPLES / (name+'.npz')) as raw:
        j = raw['points'].astype(float)
        q = raw['quat'].astype(float)
    g = R.from_quat(q.reshape(-1,4)).as_matrix().reshape(len(j),22,3,3)
    family=name.split('/')[-1].rsplit('-',1)[0]
    if family.endswith(('Jump','Leap')):
        clearance=np.minimum(j[:,7,1],j[:,8,1])
        apex=int(np.argmax(clearance[4:-4])+4)
        floor=np.percentile(clearance,12)
        threshold=floor+max(.02,(clearance[apex]-floor)*.16)
        left=right=apex
        while left>1 and clearance[left]>threshold:left-=1
        while right<len(j)-2 and clearance[right]>threshold:right+=1
        if left<apex<right:
            frames=np.interp(np.linspace(0,1,len(j)),[0,.23,.52,.78,1],
                             [max(0,left-12),left,apex,right,min(len(j)-1,right+14)])
            lower=np.minimum(frames.astype(int),len(j)-2)
            a=frames-lower
            j=j[lower]*(1-a[:,None,None])+j[lower+1]*a[:,None,None]
            delta=R.from_matrix((inv(g[lower])@g[lower+1]).reshape(-1,3,3)).as_rotvec().reshape(-1,22,3)
            g=g[lower]@R.from_rotvec((delta*a[:,None,None]).reshape(-1,3)).as_matrix().reshape(-1,22,3,3)
    return j,g
@lru_cache(maxsize=None)
def stride_cycle(name):
    positions, rotations = take(name)
    # Match two passes of the same foot. Some sidesteps contain only a half
    # stride, so use opposing extrema to estimate their full period.
    feet = positions[:, 7, 1] - positions[:, 8, 1]
    peaks = [find_peaks(sign * feet, distance=12, prominence=max(.003, np.ptp(feet)*.12))[0]
             for sign in (1, -1)]
    candidates = []
    for side, extrema in enumerate(peaks):
        for start, end in zip(extrema, extrema[1:]):
            if not 16 <= end-start <= 54 or not np.any((peaks[1-side]>start)&(peaks[1-side]<end)):
                continue
            rel = positions[:, [7,8,18,19,20,21]] - positions[:, :1]
            error = np.mean(np.linalg.norm(rel[end]-rel[start],axis=-1))
            candidates.append((error,start,end,side))
    if candidates:
        _, start, end, side = min(candidates)
    else:
        side = 0 if len(peaks[0]) else 1
        center = peaks[side][len(peaks[side])//2] if len(peaks[side]) else len(feet)//2
        distance = abs(peaks[1-side]-center)
        duration = int(np.clip(2*min(distance) if len(distance) else 30, 18, min(54,len(feet)-1)))
        start = int(np.clip(center,0,len(feet)-duration-1))
        end = start + duration
        side = (side*.5 + (start-center)/duration)*2
    window = slice(start,end+1)
    root = positions[window, :1]
    local = positions[window] - root + root[0]
    # Keep the small cyclic pelvis sway, remove travel across the scene.
    alpha = np.linspace(0,1,len(root))[:,None,None]
    local += root-root[0]-alpha*(root[-1]-root[0])
    base = rotations[start]
    tangent = R.from_matrix((inv(base)@rotations[window]).reshape(-1,3,3)).as_rotvec().reshape(len(root),22,3)
    def spectrum(values):
        closed = values-alpha*(values[-1]-values[0])
        return np.fft.rfft(closed[:-1], axis=0)[:3] / (len(closed)-1)
    return spectrum(local), spectrum(tangent), base, (.25-side*.5)%1

def running_loop(c):
    return c.get('gait') in ('Run','Sprint') and c.get('loop') and c['kind'] in ('move','layer')

def pencil_locomotion(c):
    return (c.get('weapon')=='Spade' and c.get('gait') in ('Walk','Run','Sprint')
            and c['kind'] in ('move','start','accelerate','stop','brake','reverse'))

def pencil_arms(joints, bases, light, weight, rest, reach):
    # Map shoulder-relative hands and elbow planes in the performed chest frame.
    torso=inv(bases[:,9])
    wrists={}; elbows={}
    for side,sgn,shoulder,other_knee in [('R',-1,17,4),('L',1,16,5)]:
        arm=mv(torso,joints[:,shoulder+2]-joints[:,shoulder])
        fore=mv(torso,joints[:,shoulder+4]-joints[:,shoulder+2])
        fit=reach/np.mean(np.linalg.norm(arm,axis=1)+np.linalg.norm(fore,axis=1))
        path=fit*(arm+fore)
        if light:
            target=rest[side]+(path-path[0])*[.94,.66,.86]
        else:
            # The carrying hand stays near the ribs; retain the opposite knee's
            # fore/aft excursion when the baton limits the performed arm pump.
            knee=mv(torso,joints[:,other_knee]-joints[:,0])[:,2]*fit
            target=[sgn*.066,-.205,.120]+(path-path.mean(axis=0))*[.54,.85,.75]
            target[:,2]+=.58*(knee-knee.mean())
        wrists[side]=rest[side]+(target-rest[side])*weight[:,None]
        elbows[side]=arm
    return wrists,elbows

def pencil_grip(finger,forearm,guide):
    # Keep the wrist in line with the solved forearm. The tip projection fixes
    # roll around that axis without importing the take's absolute wrist twist.
    def axes(a,b):
        a=unit(a)
        across=unit(np.cross(a,b))
        return np.stack((a,np.cross(across,a),across),axis=-1)
    return axes(forearm,guide)@inv(axes(finger,np.array([0.,0.,1.])))

def crouch_posture(c):
    return c['kind'] in ('down','up','low','lowready') or c.get('gait')=='Low' or c.get('low',False)

@lru_cache(maxsize=3)
def crouch_depth(name):
    joints,_=take(name)
    hips=joints[:,0]-.5*(joints[:,7]+joints[:,8])
    depth=np.maximum.accumulate(hips[0,1]-hips[:,1])
    end=int(np.argmax(depth))
    keep=np.r_[0,np.where(np.diff(depth[:end+1])>.0001)[0]+1]
    return depth[keep]/depth[end],keep/(len(joints)-1),hips[0,2]

def sample_stride(name,time):
    pos, tangent, base, offset = stride_cycle(name)
    phase = np.exp(2j*np.pi*(time[:,None]+offset)*np.arange(1,3))
    def evaluate(coeff):
        return coeff[0].real + 2*np.einsum('tk,kjc->tjc',phase,coeff[1:]).real
    rotations = R.from_rotvec(evaluate(tangent).reshape(-1,3)).as_matrix().reshape(-1,22,3,3)
    return evaluate(pos), base@rotations

def sample(name,time,loop):
    j,g=take(name);z=np.clip(time,0,1)*(len(j)-1);idx=np.minimum(z.astype(int),len(j)-2);a=z-idx
    pos=j[idx]*(1-a[:,None,None])+j[idx+1]*a[:,None,None]
    left=g[idx];right=g[idx+1];dr=R.from_matrix((inv(left)@right).reshape(-1,3,3)).as_rotvec().reshape(len(time),22,3)*a[:,None,None]
    mat=left@R.from_rotvec(dr.reshape(-1,3)).as_matrix().reshape(left.shape)
    if loop:
        # Remove the end-to-start drift without resetting the first pose.
        pos-= (pos[-1]-pos[0])[None]*ease(time)[:,None,None]
        close=R.from_matrix(inv(mat[-1])@mat[0]).as_rotvec()
        off=R.from_rotvec((ease(time)[:,None,None]*close[None]).reshape(-1,3)).as_matrix().reshape(mat.shape)
        mat=mat@off
    return pos,mat

@lru_cache(maxsize=3)
def overhead_landmarks(name):
    points,_=take(name)
    height=(points[:,20:22,1]-points[:,16:18,1]).mean(axis=1)
    high=np.argmax(height)
    raised=np.flatnonzero(height>height.max()-.055)
    bottom=high+int(np.argmin(height[high:]))
    initial=np.flatnonzero(height[:raised[0]]<height[0]+.06)
    return np.array([initial[-1] if len(initial) else 0,raised[0],raised[-1],bottom,len(height)-1])/(len(height)-1)

def arm_basis(along,hinge):
    along=unit(along)
    across=unit(hinge-along*np.sum(along*hinge,axis=-1,keepdims=True))
    return np.stack((along,across,np.cross(along,across)),axis=-1)

def orient_elbow(v,g,s):
    # Both segments share the elbow hinge. Independent shortest-arc rotations
    # from the bind pose can disagree by a half turn when a hand goes overhead.
    upper,lower=v['Forearm'+s],v['Hand'+s]
    up=mv(g['Arm'+s],upper);down=mv(g['Forearm'+s],lower)
    hinge=unit(np.cross(up,down));bind=unit(np.cross(upper,[0,0,1]))
    g['Arm'+s]=arm_basis(up,hinge)@arm_basis(upper,bind).T
    g['Forearm'+s]=arm_basis(down,hinge)@arm_basis(lower,bind).T

def distribute_roll(fore,hand,axis):
    target=between(mv(hand,axis),mv(fore,axis))@hand
    roll=R.from_matrix(inv(fore)@target).as_rotvec()@unit(axis)
    roll=np.unwrap(roll)
    turn=np.clip(.5*roll,-np.deg2rad(82),np.deg2rad(82))
    return fore@R.from_rotvec(turn[:,None]*unit(axis)).as_matrix()

def fit_gun_mount(rig,weapon,mount,prop,shoulders,offsets):
    # A feasible elbow lies on a circle about the shoulder-to-wrist axis.
    # When even its best point would fold the wrist, move the rigid toy until
    # the capped forearm and upper arm meet. Both contacts travel together.
    for _ in range(8):
        for side in 'RL':
            a=np.linalg.norm(rig.v['Forearm'+side]);b=np.linalg.norm(rig.v['Hand'+side])
            palm=unit(mv(prop@rig.grips[weapon,side][1],rig.v['Middle1'+side]))
            ray=mount+offsets[side]-shoulders[side]
            axis=unit(ray)
            length=np.clip(np.linalg.norm(ray,axis=1),abs(a-b)+.0001,a+b-.0007)
            mount+=axis*(length-np.linalg.norm(ray,axis=1))[:,None]
            angle=np.arccos(np.clip(np.sum(axis*palm,axis=1),-1,1))
            cone=np.arccos(np.clip((length**2+b*b-a*a)/(2*length*b),-1,1))
            bend=angle-cone
            excess=np.maximum(np.abs(bend)-np.deg2rad(44.),0.)
            lateral=unit(axis-palm*np.sum(axis*palm,axis=1)[:,None])
            turn=np.sign(bend)*np.minimum(np.abs(bend),np.deg2rad(44.))
            fore=palm*np.cos(turn)[:,None]+lateral*np.sin(turn)[:,None]
            elbow=axis*length[:,None]-b*fore
            error=np.linalg.norm(elbow,axis=1)-a
            mount-=unit(elbow)*(error*(excess>1e-5))[:,None]
    return mount

class Baker:
    def __init__(self,g):
        self.nodes={n.get('name'):n for n in g['nodes']};self.parents={g['nodes'][c].get('name'):n.get('name') for n in g['nodes'] for c in n.get('children',[])}
        self.v={n:np.array(v.get('translation',[0,0,0]),float) for n,v in self.nodes.items() if n}
        self.body_scale=(np.linalg.norm(self.v['ShinL'])+np.linalg.norm(self.v['FootL']))/.74
        self.fit=standing_scale(g)
        fitted={k:v*self.fit for k,v in self.v.items()}
        self.grips={}
        for w in weapons:
            for s in ('R',) if w=='Spade' else ('R','L'):
                wrist,palm,local=grip_pose(fitted,w,s)
                self.grips[w,s]=(wrist/self.fit,palm,local)
        self.spade_support=grip_pose(fitted,'Spade','L')
    def bake(self,c):
        result=self.author(c)
        if c.get('weapon'):
            from armed_retarget import fit_performance
            fit_performance(self,c,result)
        return result

    def author(self,c):
        # 60 Hz preserves exact equip and warmup timing; longer loops use 30 Hz.
        ticks=c['ticks'];step=2 if ticks%2==0 and ticks>42 else 1
        n=ticks//step+1;t=np.linspace(0,1,n);zero=np.zeros(n);one=np.ones(n)
        style=c.get('style',0)
        kind=c['kind'];w=c.get('weapon');loop=c.get('loop',False);group=c['group']
        stroke=spade_stroke(kind,t) if w=='Spade' else None
        source_time=c['phase'][0]+(c['phase'][1]-c['phase'][0])*t if kind=='jump' and 'phase' in c else t
        if w=='Spade' and kind in ('wind','swing','recover'):
            k=('wind','swing','recover').index(kind)
            start,end=SPADE_SECTIONS[k:k+2]
            source_time=start+(end-start)*t
        cyclic_stride=loop and (kind=='move' or (kind=='layer' and (c.get('dx') or c.get('dz'))))
        run=running_loop(c) and c['take'].startswith('Kimodo/')
        base_take=('Kimodo/LightRun-'+str(style) if run and not pencil_locomotion(c) else c['take'])
        if kind=='lightstrike':
            raw,rotations=take(base_take)
            wrist=mv(inv(rotations[:,9]),raw[:,21]-raw[:,17])
            end=np.argmax((wrist-wrist[0])@np.array([1.,.55,.35]))/(len(raw)-1)
            end=np.clip(end,.22,.80)
            source_time=np.interp(t,[0,.20,.54,.71,1],[0,end*.15,end,end+.45*(1-end),1])
        j,source=sample_stride(base_take,source_time) if cyclic_stride else sample(base_take,source_time,loop)
        acted=None
        if stroke is not None and c['take'].startswith('Kimodo/'):
            raw='Kimodo/SpadeOverhead-'+str(style)
            times=np.interp(source_time,[0,.455,.506,.75,1],overhead_landmarks(raw))
            joints,bases=sample(raw,times,False)
            if kind in ('wind','swing','recover','strike','airstrike'):
                j,source=joints,bases
            source_rest=take(raw)[0][0]
            acted_reach=np.linalg.norm(source_rest[19]-source_rest[17])+np.linalg.norm(source_rest[21]-source_rest[19])
            # Chest-local positions retain the performance on top of a moving lower body.
            acted=np.einsum('nij,nkj->nki',inv(bases[:,9]),joints-joints[:,9:10])
        vec=lambda p:np.broadcast_to(np.asarray(p,float),(n,3)).copy()
        mats=lambda m:np.broadcast_to(m,(n,3,3)).copy()
        ready=kind in ('ready','weaplook','lowready');gait=c.get('gait','Walk');dx=c.get('dx',0);dz=c.get('dz',0)
        moving=kind in ('move','start','accelerate','stop','brake','reverse') or (kind=='layer' and (dx or dz))
        low=one*(kind in ('low','lowready') or (moving and gait=='Low') or c.get('low',False))
        if kind=='down':low=ease(t)
        if kind=='up':low=1-ease(t)
        crouched=crouch_posture(c) and c['take'].startswith('Kimodo/')
        if crouched:
            name='Kimodo/Crouch-'+str(style)
            depth,frames,standing_hip=crouch_depth(name)
            squat,squat_rot=sample(name,np.interp(low,depth,frames),False)
            hip_back=squat[:,0,2]-.5*(squat[:,7,2]+squat[:,8,2])-standing_hip
            if kind in ('down','up','low','lowready'):
                j,source=squat,squat_rot
        stride=t.copy();amp=one.copy()
        if kind in ('start','accelerate'):amp=(.03+.97*ease(t)) if kind=='start' else (.55+.45*ease(t))
        if kind in ('brake','stop'):amp=1-.94*ease(t) if kind=='brake' else 1-ease(t)
        if kind=='reverse':amp=.62+.38*np.abs(2*t-1)
        if not moving:amp=zero
        if gait in ('Run','Sprint'):stride=t*(1 if loop else 1.35)
        phase=2*np.pi*stride
        jump=kind in ('jump','double','airdraw','airstrike') or (kind=='layer' and c.get('air'))
        jp=t.copy();air=zero.copy();compress=zero.copy()
        if jump:
            if 'phase' in c:jp=c['phase'][0]+(c['phase'][1]-c['phase'][0])*t
            if kind=='double':jp=.22+.62*t
            if kind in ('airstrike','airdraw') or kind=='layer':jp=.31+.40*t
            air=height(jp);compress=.13*peak(jp,.16,.085)+.18*peak(jp,.82,.072)
        if jump:
            compress*= (.83,1,1.17)[style]
        if kind=='jump' and c.get('moving'):
            moving=True;dz=c.get('dz',1);gait='Run'
            amp=.75*(1-air);stride=(jp-.72)*2.1;phase=2*np.pi*stride
        if kind=='hover':air=.60+.03*np.sin(2*np.pi*t)
        if kind=='ko':low=.85*ease(t)
        if kind=='respawn':low=.64*(1-ease(t))
        ap=c.get('pitch',0)
        if kind=='look':ap=ap*(.88+.12*np.cos(2*np.pi*t))
        if not isinstance(ap,np.ndarray):ap=one*ap
        weight=np.sin(t*2*np.pi) if loop else np.sin(np.pi*source_time)
        wob=source[:,0];relative=j[:,0]-j[0,0]
        yaw=zero.copy();lean=zero.copy();tilt=zero.copy()
        if kind in ('turn','reverse'):yaw=c.get('sign',1)*(90 if kind=='turn' else 172)*ease(t)
        if w=='Spade' and kind in ('turn','reverse'):
            yaw=c.get('sign',1)*(15 if kind=='turn' else 22)*np.sin(np.pi*t)**2
        if kind=='hit':lean=-16*dz*peak(t,.27,.16);tilt=-15*dx*peak(t,.27,.16)
        if kind=='ko':lean=28*ease(t);tilt=15*ease(t)
        if kind=='respawn':lean=15*(1-ease(t))
        if moving:lean+=amp*(8 if gait=='Sprint' else 4 if gait=='Run' else 1.3)
        if crouched:
            trunk=squat[:,9]-squat[:,0]
            lean+=low*np.clip(np.rad2deg(np.arctan2(trunk[:,2],trunk[:,1])),0,25)*.65
        if stroke is not None:lean+=-7*stroke[0]+13*stroke[1]
        # Three acting directions share the contact schedule and game timing.
        # The springier performance leads with one knee; the quieter one absorbs weight.
        spring=(1.,1.22,.79)[style]
        if jump:
            tilt+=(-2.5,7.,-1.2)[style]*air
            lean+=(2.,-3.2,5.)[style]*air
        pelvis=rotpart(wob,.15,.32)@deg(1,yaw)@deg(2,tilt*.32)
        g={'Pelvis':pelvis}
        chest=pelvis@rotpart(inv(wob)@source[:,9],.29,.46)@deg(0,lean+8*low+ap*.50)@deg(2,tilt+.95*weight)
        head=chest@rotpart(inv(source[:,9])@source[:,15],.55,.45)@deg(0,-lean*.54-5*low+ap*.23)@deg(2,(2.6 if not moving else 1.4)*weight-tilt*.30)
        chest=chest@deg(2,(.9,2.5,.35)[style]*weight)
        head=head@deg(2,(1.5,4.6,-.6)[style]*(air if jump else weight))
        g['Chest']=chest;g['Head']=head
        v=self.v;scale=self.body_scale;origin=vec(v['Pelvis'])
        foot_rest={s:v['Pelvis']+v['Thigh'+s]+v['Shin'+s]+v['Foot'+s] for s in ('L','R')}
        bounce=(.012 if gait=='Walk' else .030 if gait=='Sprint' else .022)*(-np.cos(2*phase))*(1-.65*low)
        origin[:,1]+=scale*(-.011-.275*low-compress+.34*air+spring*bounce*amp +.0028*spring*weight)
        origin[:,0]+=scale*(.010*weight*(1-amp)+.024*np.sin(phase)*amp)
        origin[:,2]+=scale*(.014*low+.012*amp)
        if crouched:
            # Lower the hips into the knees and leave the shoes on the floor.
            # Match the game's 49 cm clearance change across different rig scales.
            origin[:,1]-=(.445/self.fit-.275*scale)*low
            origin[:,2]+=np.clip(hip_back,-.18,.015)*scale
        if run:
            leg_length=np.mean(np.linalg.norm(j[:,4]-j[:,1],axis=1)+np.linalg.norm(j[:,7]-j[:,4],axis=1))
            leg_fit=scale*.74/leg_length
            origin[:,1]=v['Pelvis'][1]-.075*scale+.60*leg_fit*(j[:,0,1]-np.mean(j[:-1,0,1]))
            origin[:,0]=v['Pelvis'][0]+.65*leg_fit*(j[:,0,0]-np.mean(j[:-1,0,0]))
        if stroke is not None:origin[:,1]-=.038*scale*stroke[1]
        if kind in ('look','idle','explore') or w:origin[:,0]+=np.clip(relative[:,0],-.10,.10)*.10
        if kind=='double':
            origin[:,1]+=scale*(.23+.09*peak(t,.42,.25))
        if kind=='ko':origin[:,0]+=.09*ease(t);origin[:,1]-=.055*ease(t)
        if kind=='respawn':origin[:,1]-=.06*(1-ease(t))
        if kind=='hit':origin[:,0]-=.045*dx*peak(t,.27,.20);origin[:,2]-=.045*dz*peak(t,.27,.20)
        def chain(s,a,b,d,base,goal,pole):
            first=np.linalg.norm(v[b+s]);second=np.linalg.norm(v[d+s]);diff=goal-base;dv=unit(diff)
            length=np.clip(np.linalg.norm(diff,axis=1),abs(first-second)+.002,first+second-.0006)
            along=(first**2+length**2-second**2)/(2*length)
            perp=unit(pole-dv*np.sum(pole*dv,axis=1)[:,None])
            joint=base+dv*along[:,None]+perp*np.sqrt(np.maximum(.0000001,first**2-along**2))[:,None]
            end=base+dv*length[:,None]
            g[a+s]=between(vec(v[b+s]),joint-base)
            g[b+s]=between(vec(v[d+s]),end-joint)
            return end
        for s,sign in [('L',1),('R',-1)]:
            ph=stride+(.5 if sign<0 else 0);cycle=ph%1;p=.5-.5*np.cos(ph*2*np.pi)
            dist={'Walk':.165,'Run':.225,'Sprint':.285,'Low':.11}[gait]*scale*(1.,1.08,.90)[style]
            direction=unit(np.array([dx,0,dz],float))
            # Support lasts half a cycle; the travelling foot follows a smooth swing arc.
            progress=np.where(cycle<.5,.5-cycle*2,-.5+ease((cycle-.5)*2))
            lift=np.where(cycle>.5,np.sin(np.pi*(cycle-.5)*2)**2,0)*amp
            foot=vec(foot_rest[s]);foot+=direction[None,:]*(dist*2*progress*amp)[:,None]
            # Use the acted swing height and stride when the foot is off the ground.
            leg=j[:,7 if sign>0 else 8]-j[:,1 if sign>0 else 2]
            swing=np.clip((leg[:,1]+.77)*.18,-.018,.039)
            foot[:,1]+=lift*scale*swing
            foot+=direction[None,:]*(lift*scale*np.clip(leg[:,2]*.12,-.034,.034))[:,None]
            foot[:,0]+=sign*.035*low*scale
            foot[:,1]+=scale*(lift*(.052 if gait=='Walk' else .094 if gait in ('Run','Sprint') else .036)+air*(.39+.045*(sign>0)))
            foot[:,2]+=scale*(-air*(.125 if sign>0 else .055)+.015*low)
            if run:
                ankle=j[:,7 if sign>0 else 8]
                toe=j[:,10 if sign>0 else 11]
                along=ankle[:,2]-j[:,0,2]
                # Preserve the performed pull-back, heel recovery and flight.
                # Map travel into the input direction while keeping knees facing forward.
                lateral=abs(direction[0])
                foot=vec(foot_rest[s])
                travel=(along-.5*(along.max()+along.min()))*leg_fit*(1.-.48*lateral)
                foot+=travel[:,None]*direction
                foot[:,0]+=sign*.045*scale*lateral
                clearance=np.maximum(0.,ankle[:,1]-np.percentile(ankle[:-1,1],18))*leg_fit
                toe_vec=toe-ankle
                angle=np.arctan2(-toe_vec[:,1],np.maximum(.015,toe_vec[:,2]))
                sole_pitch=np.clip(np.rad2deg(angle-np.median(angle[clearance<=.012])),-15,32)*np.clip(clearance/(.06*scale),0,1)
                # Let the shoe roll around the ball of the foot without pushing
                # the toe through the street on a rig with longer shoes.
                foot[:,1]+=clearance*(1.-.22*lateral)+scale*.155*np.sin(np.deg2rad(np.maximum(0,sole_pitch)))
            if jump:
                gather=(.023,.038,.012)[style]
                foot[:,0]-=scale*sign*air*gather
                # A tucked trailing ankle, an accented lead knee, or a compact two-foot tuck.
                foot[:,1]+=scale*air*((.035,.145,.020)[style] if sign>0 else (.065,.018,.034)[style])
                foot[:,2]+=scale*air*((-.090,.063,-.015)[style] if sign>0 else (-.035,-.140,-.012)[style])
            if jump and w:
                # Keep the knees gathered, with a lead foot in the direction of travel.
                foot[:,0] += scale*air*(-.023*sign + .045*dx)
                foot[:,2] += scale*air*((.08 if sign>0 else -.065)*dz)
                raw_leg=j[:,7 if sign>0 else 8]-j[:,1 if sign>0 else 2]
                foot[:,2] += scale*air*np.clip(raw_leg[:,2],-.24,.24)*.28
            if moving and dx:
                foot[:,0]=sign*np.maximum(.034*scale,sign*foot[:,0])
            if kind=='double':
                foot[:,1]+=scale*(.23+.12*peak(t,.47 if sign>0 else .34,.24))
                foot[:,2]-=.085*scale*peak(t,.4,.3)
            if kind in ('turn','reverse'):
                pitchstep=np.sin(np.pi*t)**2
                ft=foot-origin;ft=mv(deg(1,yaw),ft);foot=origin+ft;foot[:,1]+=.052*np.maximum(0,sign*np.sin(2*np.pi*t))*pitchstep
            if kind=='ko':foot[:,2]-=(.21 if sign<0 else .05)*ease(t)
            if kind=='respawn':foot[:,2]-=(.17 if sign<0 else .04)*(1-ease(t))
            base=origin+mv(pelvis,v['Thigh'+s]);pole=mv(deg(1,yaw),vec([.105*sign,.07,1]))
            chain(s,'Thigh','Shin','Foot',base,foot,pole)
            g['Foot'+s]=deg(1,yaw)@deg(0,(-11*lift+((18,25,9)[style]+(5 if sign<0 else 0))*air)*scale)
            if run:
                g['Foot'+s]=deg(0,sole_pitch)
        chestbase=origin+mv(pelvis,v['Chest'])
        prop_rot=mats(E);recoil=zero.copy()
        if w:
            bind,swivel,pitch,length=PROFILES[w]
            center=vec(bind)*scale;want=one.copy()
            if jump:
                weight_class={'Spade':.40,'MachineGun':.52,'Shotgun':.73,'Rifle':.68,'Gatling':1.,'Bazooka':.91,'Grenade':.76}[w]
                center[:,1]+=scale*(.020*air-.17*compress)*weight_class
                center[:,2]-=scale*(.018*air+.09*compress)*weight_class
                center[:,1]+=scale*air*(.005,.043,-.013)[style]
                center[:,2]+=scale*air*(0.,-.018,.015)[style]
                lean_prop=air*(2.5+weight_class*3)-compress*22*weight_class
                pitch=pitch+lean_prop
                swivel=swivel+air*dx*3.5
            if kind in ('equip','swap','airdraw','lift'):want=ease(t)
            if kind=='stow':want=1-ease(t)
            center[:,0]-=.075*(1-want);center[:,1]-=.21*(1-want);center[:,2]-=.12*(1-want)
            if kind=='swap':center[:,0]+=.085*pulse(t);center[:,2]+=.045*pulse(t)
            zoom=one*(kind in ('zoomhold','zoomfire'))
            if kind=='zoomin':zoom=ease(t)
            if kind=='zoomout':zoom=1-ease(t)
            center[:,1]+=.08*zoom;center[:,2]-=.036*zoom
            if kind in ('fire','zoomfire','arcfire','startfire'):recoil=np.sin(np.pi*np.clip(t/.44,0,1))**1.2*(1-.22*t)
            if kind in ('recoverfire','endfire'):recoil=(1-ease(t))*.74
            if kind=='burst' or (kind=='layer' and w!='Spade'):
                count=4 if w in ('MachineGun','Gatling') else 1
                recoil=(.5-.5*np.cos(2*np.pi*t*count))**3
            if kind in ('warmup','cool','cancel'):
                env=ease(t) if kind=='warmup' else (1-ease(t))*(1 if kind=='cool' else .55)
                center[:,1]+=.019*env;center[:,0]+=.008*np.sin(2*np.pi*5*t)*env
            if w=='Grenade' and kind in ('arcup','arcfire','arcrest'):
                arc=ease(t) if kind=='arcup' else 1-ease(t) if kind=='arcrest' else one
                ap=ap-18*arc;center[:,1]+=.042*arc
            recoil_size={'MachineGun':.026,'Shotgun':.075,'Rifle':.042,'Gatling':.033,'Bazooka':.084,'Grenade':.045,'Spade':0}[w]
            center[:,2]-=recoil*recoil_size*spring;center[:,1]+=recoil*recoil_size*.48
            center[:,1]+=.012*weight+.008*amp*np.cos(phase)
            chest=chest@deg(0,-recoil*recoil_size*72)
            g['Chest']=chest;g['Head']=head@deg(0,-recoil*recoil_size*19)
            prop_rot=chest@deg(1,swivel+12*(1-want))@deg(0,pitch+ap*.72-17*(1-want)-recoil*recoil_size*120)
            grip_origin=chestbase+mv(chest,center)
            if w=='Spade':
                right,free_hand,local,support=spade_acting(c,t,gait,amp,phase,low,air,compress,ap,stroke)
                pencil=kind=='lightstrike' or pencil_locomotion(c)
                if pencil:
                    light=kind=='lightstrike'
                    # Both ends of the swipe meet the existing one-handed ready pose.
                    pencil_weight=ease(t/.13)*ease((1-t)/.24) if light else amp*(.70 if gait=='Walk' else 1.)
                    joints,bases=(j,source) if light else sample_stride('Kimodo/PencilRun-'+str(style),stride)
                    reach=(np.linalg.norm(v['ForearmR'])+np.linalg.norm(v['HandR']))/scale
                    hands,elbows=pencil_arms(joints,bases,light,pencil_weight,{'R':right,'L':free_hand},reach)
                    right,free_hand=hands['R'],hands['L']
                if acted is not None:local=local@deg(2,30*stroke[1])
                prop_rot=chest@local
                grip_origin=chestbase+mv(chest,v['ArmR']+right*scale)-mv(prop_rot,self.grips[w,'R'][0])
            # Keep both wrists inside their reachable spheres while the rigid toy moves.
            offsets={s:mv(prop_rot,self.grips[w,s][0]) for s in 'RL' if (w,s) in self.grips}
            if w=='Spade' and support.any():
                offsets['L']=mv(prop_rot,self.spade_support[0]/self.fit)
                if acted is not None:
                    shoulder_mid=(v['ArmL']+v['ArmR'])*.5
                    reach=np.linalg.norm(v['ForearmR'])+np.linalg.norm(v['HandR'])
                    mid=(acted[:,20:22]-acted[:,16:18]).mean(axis=1)*(reach/acted_reach)
                    # Joined wrists pass in front of the chest and face. On the
                    # source rig the hands are farther apart during this crossing.
                    waist=ease((-mid[:,1]/scale-.035)/.21)
                    clearance=(.173+.137*waist+.160*np.exp(-(mid[:,1]/(.18*scale))**2)+.045*stroke[2])*scale
                    mid[:,2]=np.maximum(mid[:,2],clearance)
                    target=chestbase+mv(chest,shoulder_mid+mid)-.5*(offsets['L']+offsets['R'])
                    grip_origin+=(target-grip_origin)*support[:,None]
            for _ in range(8 if acted is not None else 4):
                for s,offset in offsets.items():
                    shoulder=chestbase+mv(chest,v['Arm'+s])
                    delta=grip_origin+offset-shoulder
                    reach=np.linalg.norm(v['Forearm'+s])+np.linalg.norm(v['Hand'+s])-.001
                    if acted is not None:reach*=.976
                    correction=np.maximum(0,np.linalg.norm(delta,axis=1)-reach)
                    if w=='Spade' and s=='L':correction*=support
                    grip_origin-=unit(delta)*correction[:,None]
            if w!='Spade':
                shoulders={s:chestbase+mv(chest,v['Arm'+s]) for s in 'RL'}
                fit_gun_mount(self,w,grip_origin,prop_rot,shoulders,offsets)
        for s,sign,ix in [('L',1,20),('R',-1,21)]:
            shoulder=chestbase+mv(chest,v['Arm'+s])
            rawarm=(j[:,ix]-j[:,16 if s=='L' else 17])*scale
            neutral=vec([sign*.085,-.35,.075])*scale
            rawarm=np.clip(rawarm,[-.45,-.55,-.32],[.45,.42,.50])
            normdir=neutral*.72+rawarm*.28
            normdir[:,2]+=sign*np.sin(phase)*amp*(.16 if gait in ('Run','Sprint') else .102)
            normdir[:,1]+=amp*(.06 if gait in ('Run','Sprint') else .012)+air*.095
            normdir[:,0]+=sign*(.018*air+.024*low);normdir[:,2]+=.105*low+.09*air
            if run:
                upper=16 if sign>0 else 17
                normdir=mv(inv(chest),j[:,ix]-j[:,upper])*leg_fit
            if kind=='hit':normdir[:,2]+=.15*peak(t,.24,.22);normdir[:,1]+=.12*peak(t,.24,.22)
            goal=shoulder+mv(chest,normdir)
            if w and (w,s) in self.grips:goal=grip_origin+offsets[s]
            acted_elbow=j[:,18 if s=='L' else 19]-j[:,16 if s=='L' else 17]
            pole=mv(chest,vec([sign*.32,-.70,-.32])+.50*acted_elbow)
            if w=='Spade':
                if s=='L':
                    goal=shoulder+mv(chest,free_hand*scale)
                    if run and not pencil:
                        goal=shoulder+mv(chest,normdir)
                    if s in offsets:goal+=(grip_origin+offsets[s]-goal)*support[:,None]
                pole=mv(chest,vec([sign*.52,-.32,-.85]))
                if s in offsets:
                    palm=self.grips[w,'R'][1] if s=='R' else self.spade_support[1]
                    fingers=unit(mv(prop_rot@palm,v['Middle1'+s]))
                    weight=1. if s=='R' else support[:,None]
                    pole=(1.-.76*weight)*pole-.76*weight*fingers
                    if acted is not None:
                        ix=16 if s=='L' else 17
                        source_arm=mv(chest,acted[:,ix+4]-acted[:,ix])
                        source_elbow=mv(chest,acted[:,ix+2]-acted[:,ix])
                        mapped=mv(between(source_arm,goal-shoulder),source_elbow)
                        perpendicular=mapped-unit(goal-shoulder)*np.sum(mapped*unit(goal-shoulder),axis=1)[:,None]
                        pole=pole+support[:,None]*perpendicular*5.
                if c['take'].startswith('Kimodo/'):
                    axis=unit(goal-shoulder)
                    side_axis=mv(chest,vec([sign,0.,0.]))
                    outside=unit(side_axis-axis*np.sum(side_axis*axis,axis=1)[:,None])
                    tangent=np.cross(axis,outside)
                    # Keep a stable outward bend even when the tracked arm is
                    # almost straight, where the measured elbow plane vanishes.
                    bend=np.tanh(2*np.sum(tangent*pole,axis=1))
                    pole=outside+.95*bend[:,None]*tangent
                if pencil:
                    tracked=mv(chest,unit(elbows[s])+[sign*.16,-.14,-.36])
                    pole=pole*(1-pencil_weight[:,None])+tracked*pencil_weight[:,None]
            end=chain(s,'Arm','Forearm','Hand',shoulder,goal,pole)
            if w=='Spade' and c['take'].startswith('Kimodo/'):orient_elbow(v,g,s)
            if w and (s=='R' or w!='Spade'):
                if w=='Spade' and pencil:
                    forearm=mv(g['ForearmR'],v['HandR'])
                    if light:
                        # Lead with the elbow, then let the shaft follow through in
                        # one continuous arc. Both ends meet the relaxed carry.
                        load=ease(t/.26)*(1-ease((t-.26)/.24))
                        sweep=ease((t-.29)/.30)*(1-ease((t-.62)/.38))
                        prop_rot=chest@deg(1,-39*load+82*sweep)@deg(0,-28*load+10*sweep)@local
                        # Turn the pencil with the forearm before the wrist folds.
                        shaft=prop_rot[:,:,2]
                        finger=self.grips[w,'R'][1]@v['Middle1R']
                        palm=unit(mv(prop_rot,finger))
                        arm=unit(forearm)
                        dot=np.sum(arm*palm,axis=1)-np.sum(palm*shaft,axis=1)*np.sum(arm*shaft,axis=1)
                        twist=np.unwrap(np.arctan2(np.sum(shaft*np.cross(palm,arm),axis=1),dot))
                        prop_rot=prop_rot@deg(2,np.clip(np.rad2deg(twist),-80,80)*pencil_weight)
                        palm=mv(prop_rot,finger)
                        align=R.from_matrix(between(palm,forearm)).as_rotvec()
                        bend=np.linalg.norm(align,axis=1)
                        amount=np.maximum(0.,1.-np.deg2rad(43)/np.maximum(bend,1e-6))
                        prop_rot=R.from_rotvec(align*amount[:,None]).as_matrix()@prop_rot
                    else:
                        guide=mv(chest,vec([-.34,.88,.55]))
                        fitted=pencil_grip(self.grips[w,'R'][1]@v['Middle1R'],forearm,guide)
                        change=R.from_matrix(inv(prop_rot)@fitted).as_rotvec()
                        prop_rot=prop_rot@R.from_rotvec(change*pencil_weight[:,None]).as_matrix()
                    grip_origin=end-mv(prop_rot,self.grips[w,'R'][0])
                g['Hand'+s]=prop_rot@self.grips[w,s][1]
                # Share palm roll with the forearm, keeping the IK wrist in place.
                fore=g['Forearm'+s];hand=g['Hand'+s];axis=v['Hand'+s]
                g['Forearm'+s]=(distribute_roll(fore,hand,axis) if w=='Spade' and c['take'].startswith('Kimodo/')
                                else between(mv(hand,axis),mv(fore,axis))@hand)
            else:
                hand=g['Forearm'+s]@deg(0,-5)
                if w=='Spade' and support.any():
                    palm=prop_rot@self.spade_support[1]
                    turn=R.from_matrix(inv(hand)@palm).as_rotvec()
                    hand=hand@R.from_rotvec(turn*support[:,None]).as_matrix()
                    fore=g['Forearm'+s];axis=v['Hand'+s]
                    g['Forearm'+s]=(distribute_roll(fore,hand,axis) if c['take'].startswith('Kimodo/')
                                    else between(mv(hand,axis),mv(fore,axis))@hand)
                g['Hand'+s]=hand
        # Gameplay physics moves the character through the world. Store only the
        # local hip compression and tuck, with no duplicate flight trajectory.
        if jump and w:
            origin[:,1]-=scale*.34*air
            if kind=='double':origin[:,1]-=scale*(.23+.09*peak(t,.42,.25))
        rotation={};translation={'Pelvis':origin};scales={}
        for bone,world in g.items():
            parent=self.parents.get(bone)
            rotation[bone]=qseq(inv(g[parent])@world if parent in g else world)
        for s in 'RL':
            if (w,s) in self.grips:
                wrist,palm,fingers=self.grips[w,s]
                for bone,quat in fingers.items():
                    rotation[bone]=quat[None,:].copy()
                if s=='R':translation['Accessory']=(-palm.T@wrist)[None,:]
        if w=='Spade':
            for finger,curl in (('Index',15),('Middle',22),('Ring',28),('Little',33),('Thumb',0)):
                for joint,fraction in ((1,.72),(2,1.),(3,.48)):
                    key=finger+str(joint)+'L'
                    rest=deg(2,-curl*fraction)
                    if support.any():
                        turn=R.from_matrix(rest.T@R.from_quat(self.spade_support[2][key]).as_matrix()).as_rotvec()
                        rotation[key]=qseq(rest@R.from_rotvec(turn*support[:,None]).as_matrix())
                    elif curl:rotation[key]=R.from_matrix(rest).as_quat()[None,:]
        for wid in weapons:
            bone='Prop'+wid
            # Hide the outgoing toy near the end of holstering; all unrelated toys stay hidden.
            show=one.copy() if wid==w else zero.copy()
            if wid==w and kind in ('equip','airdraw','swap'):show=ease(np.minimum(t*8,1))
            if wid==w and kind=='stow':show=ease(np.minimum((1-t)*8,1))
            scales[bone]=np.repeat(np.maximum(.0001,show)[:,None],3,axis=1)
            if wid==w:rotation[bone]=qseq(inv(g['HandR'])@prop_rot)
        if w=='Gatling':
            turns=3*t if kind in ('burst','layer') else 2*t*t if kind=='warmup' else 1-(1-t)**2 if kind in ('cool','cancel') else zero
            rotation['PropRotor']=qseq(deg(2,360*turns))
        # The character's own ponytail and long locks follow the head's angular velocity.
        h=R.from_matrix(inv(chest)@g['Head']).as_rotvec();drive=np.clip(np.gradient(h,axis=0)*4,-.11,.11)
        for bone in self.v:
            if not (bone.startswith('Hair.Pony.') or bone.startswith('Hair.Back.')):continue
            damp=np.zeros_like(drive);vel=np.zeros(3)
            for i in range(1,n):vel=.70*vel+.14*(-drive[i-1]-damp[i-1]);damp[i]=damp[i-1]+vel
            rotation[bone]=qseq(R.from_rotvec(damp*.65).as_matrix())
        if loop:
            for array in list(rotation.values())+list(translation.values())+list(scales.values()):
                if len(array)>1:array[-1]=array[0] if array.shape[1]!=4 or np.dot(array[-2],array[0])>=0 else -array[0]
        return np.linspace(0,ticks/60,n),rotation,translation,scales



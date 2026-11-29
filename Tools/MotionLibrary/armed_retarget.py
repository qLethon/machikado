"""Retarget the conditioned performance, retaining foot plants and closing rigid toy contacts."""
from functools import lru_cache
import numpy as np
from scipy.spatial.transform import Rotation as R

from armed_jobs import performance,samples_path
from bake import SAMPLES, arm_basis, fit_gun_mount, between, distribute_roll, ease, inv, mv, qseq, unit

@lru_cache(maxsize=24)
def recorded(key,slot):
    with np.load(samples_path(SAMPLES,key)) as take:
        return take['points'][slot].astype(float),take['quat'][slot].astype(float)

def sampled(c,t):
    role,phase=performance(c)
    points,quats=recorded(role['id'],c.get('style',0))
    f=(phase[0]+(phase[1]-phase[0])*t)*(len(points)-1)
    i=np.clip(f.astype(int),0,len(points)-2)
    a=f-i
    joints=points[i]+a[:,None,None]*(points[i+1]-points[i])
    q=quats[i];other=quats[i+1]
    sign=np.where(np.sum(q*other,axis=-1,keepdims=True)<0,-1,1)
    q=q+(other*sign-q)*a[:,None,None]
    if c.get('loop'):
        # Close in root-relative space without importing locomotion across the level.
        joints-=joints[:,:1].copy()
        joints-=ease(t)[:,None,None]*(joints[-1]-joints[0])
    bases=R.from_quat(q.reshape(-1,4)).as_matrix().reshape(len(t),-1,3,3)
    if c.get('loop'):
        closing=R.from_matrix(inv(bases[-1])@bases[0]).as_rotvec()
        steps=ease(t)[:,None,None]*closing[None]
        bases=bases@R.from_rotvec(steps.reshape(-1,3)).as_matrix().reshape(bases.shape)
    return joints,bases

def limit_vector(v,maximum):
    return v*np.minimum(1.,maximum/np.maximum(np.linalg.norm(v,axis=-1,keepdims=True),1e-9))

def turn_towards(start,target,weight,limit):
    vector=R.from_matrix(inv(start)@target).as_rotvec()
    return start@R.from_rotvec(limit_vector(vector*weight,np.deg2rad(limit))).as_matrix()

def plane(vector,axis):
    return vector-np.sum(vector*axis,axis=-1,keepdims=True)*axis

def signed_angle(a,b,axis):
    return np.arctan2(np.sum(np.cross(a,b)*axis,axis=-1),np.sum(a*b,axis=-1))

def rotate_about(axis,angle,vector):
    return mv(R.from_rotvec(axis*angle[:,None]).as_matrix(),vector)

def sleeve_clearance(rig,s,chest,goal,axis,offset,height,pole,best,limit,reference,loop):
    # Keep the generated elbow whenever the sleeve already clears the torso.
    # Search only the reachable wrist arc, using the swept forearm rather than
    # checking its endpoints (both endpoints can be outside a jacket).
    half_width=abs(rig.v['Arm'+s][0])+.043/rig.fit
    depth=.125/rig.fit
    offsets=np.deg2rad(np.arange(-90,91,10))
    angles=np.clip(reference[:,None]+offsets,-limit[:,None],limit[:,None])
    rays=best[:,None]*np.cos(angles)[:,:,None]+np.cross(axis,best)[:,None]*np.sin(angles)[:,:,None]
    elbows=axis[:,None]*offset[:,None,None]+rays*height[:,None,None]
    local=rig.v['Arm'+s]+np.einsum('nji,nkj->nki',chest,elbows)
    wrist=rig.v['Arm'+s]+mv(inv(chest),goal)
    cost=np.zeros(angles.shape)
    for fraction in (.1,.4,.7,.9):
        segment=local*(1-fraction)+wrist[:,None]*fraction
        radius=(segment[:,:,0]/half_width)**2+((segment[:,:,2]+.012/rig.fit)/depth)**2
        torso_weight=ease(np.clip((segment[:,:,1]*rig.fit+.16)/.12,0.,1.))
        overlap=np.maximum(1-radius,0.)*torso_weight
        cost+=overlap**2
    nearest=np.argmin(np.abs(angles-reference[:,None]),axis=1)
    collision=cost[np.arange(len(cost)),nearest]
    cost+=.036*(angles-reference[:,None])**2
    weights=np.exp(-28*(cost-cost.min(axis=1,keepdims=True)))
    delta=np.sum(weights*(angles-reference[:,None]),axis=1)/weights.sum(axis=1)
    delta*=np.minimum(1.,collision*5.)
    # An elbow can pass on either side of the sleeve. Ease between those two
    # valid solutions as the body moves through their shared minimum.
    pad=np.r_[delta[-4:-1],delta,delta[1:4]] if loop else np.pad(delta,3,mode="edge")
    delta=np.convolve(pad,np.array([1,2,3,4,3,2,1])/16.,mode="valid")
    return rotate_about(axis,np.clip(reference+delta,-limit,limit)-reference,pole)

def fit_arm(rig,s,chest,shoulder,target,old_upper,guide,palm,weight,cap,is_pencil,loop):
    upper,lower=rig.v['Forearm'+s],rig.v['Hand'+s]
    a,b=np.linalg.norm(upper),np.linalg.norm(lower)
    ray=target-shoulder
    axis=unit(ray)
    length=np.clip(np.linalg.norm(ray,axis=1),abs(a-b)+1e-5,a+b-1e-5)
    x=(a*a-b*b+length*length)/(2*length)
    h=np.sqrt(np.maximum(1e-12,a*a-x*x))
    original=unit(plane(mv(old_upper,upper),axis))
    tracked=unit(plane(guide,axis))
    # Keep the elbow on the performed side throughout a rapid overhead swing.
    offset=signed_angle(original,tracked,axis)
    limit=np.deg2rad(28 if is_pencil else 115)
    adjustment=np.clip(offset,-limit,limit)
    if is_pencil:
        # The source elbow crosses the wrist ray in an overhead swing. Its
        # projected direction carries less information near full extension.
        bend=np.linalg.norm(plane(guide,axis),axis=1)/np.maximum(1e-9,np.linalg.norm(guide,axis=1))
        adjustment=limit*np.sin(offset)*np.minimum(1.,bend/.45)
    pole=rotate_about(axis,adjustment,original)
    # On the circle of reachable elbows, choose the solution nearest to the
    # performed elbow that also stays within the requested wrist bend.
    forward=unit(mv(palm,rig.v['Middle1'+s]))
    orth=plane(forward,axis);radius=np.linalg.norm(orth,axis=1)
    best=-unit(orth)
    allowed=(b*np.cos(np.deg2rad(cap))-(length-x)*np.sum(axis*forward,axis=1))/np.maximum(1e-9,h*radius)
    arc=np.arccos(np.clip(allowed,-1,1))
    angle=signed_angle(best,pole,axis)
    correction=np.clip(angle,-arc,arc)-angle
    pole=rotate_about(axis,correction*weight,pole)
    if not is_pencil:
        pole=sleeve_clearance(rig,s,chest,ray,axis,x,h,pole,best,arc,np.clip(angle,-arc,arc),loop)
    elbow=axis*x[:,None]+pole*h[:,None]
    fore=axis*length[:,None]-elbow
    hinge=unit(np.cross(elbow,fore))
    bind=unit(np.cross(upper,[0.,0.,1.]))
    up=arm_basis(elbow,hinge)@arm_basis(upper,bind).T
    low=arm_basis(fore,hinge)@arm_basis(lower,bind).T
    low=distribute_roll(low,palm,lower)
    # The two segments have different bind axes on each character. Limit axial
    # rotation in the elbow's own local frame after aligning the world-space hinge.
    local=R.from_matrix(inv(up)@low).as_quat()
    twist=2*np.arctan2(local[:,:3]@unit(lower),local[:,3])
    twist=np.unwrap((twist+np.pi)%(2*np.pi)-np.pi)
    correction=np.clip(twist,-np.deg2rad(84),np.deg2rad(84))-twist
    low=low@R.from_rotvec(correction[:,None]*unit(lower)).as_matrix()
    return up,low

def fit_knees(rig,rot,pelvis,source,points):
    # Retain each planted ankle and the gait's contact times. The generated
    # knee plane determines how the two leg bones bend around that fixed ankle.
    for s,j in [('L',1),('R',2)]:
        thigh,shin,foot=(b+s for b in ('Thigh','Shin','Foot'))
        old_up=pelvis@R.from_quat(rot[thigh]).as_matrix()
        old_low=old_up@R.from_quat(rot[shin]).as_matrix()
        old_foot=old_low@R.from_quat(rot[foot]).as_matrix()
        knee=mv(old_up,rig.v[shin]);ankle=knee+mv(old_low,rig.v[foot])
        axis=unit(ankle)
        tracked=mv(pelvis@inv(source[:,0]),points[:,j+3]-points[:,j])
        old_plane=plane(knee,axis)
        angle=signed_angle(unit(old_plane),unit(plane(tracked,axis)),axis)
        angle=np.clip(angle,-np.deg2rad(22),np.deg2rad(22))
        # At full extension bend has no stable azimuth.
        angle*=np.minimum(1.,np.linalg.norm(old_plane,axis=1)*rig.fit/.045)
        turn=R.from_rotvec(axis*angle[:,None]).as_matrix()
        up=turn@old_up;low=turn@old_low
        rot[thigh]=qseq(inv(pelvis)@up)
        rot[shin]=qseq(inv(up)@low)
        rot[foot]=qseq(inv(low)@old_foot)

def fit_performance(rig,c,result):
    times,rot,tr,_=result
    t=times/times[-1]
    points,source=sampled(c,t)
    old={};base={}
    for j in ('Pelvis','Chest','ArmR','ArmL','ForearmR','ForearmL','HandR','HandL'):
        parent=rig.parents.get(j);g=old.get(parent,np.eye(3))
        old[j]=g@R.from_quat(rot[j]).as_matrix()
        base[j]=base.get(parent,0)+mv(g,tr.get(j,rig.v[j]))
    pelvis=old['Pelvis']
    chest=turn_towards(old['Chest'],pelvis@inv(source[:,0])@source[:,9],.45,12)
    coupled=chest@inv(old['Chest'])
    fit_knees(rig,rot,pelvis,source,points)
    weapon=c['weapon'];pencil=weapon=='Spade'
    prop=old['HandR']@R.from_quat(rot['Prop'+weapon]).as_matrix()
    mount=base['HandR']+mv(old['HandR'],tr['Accessory'])
    mount=base['Chest']+mv(coupled,mount-base['Chest'])
    prop=coupled@prop
    hand_world={s:coupled@old['Hand'+s] for s in 'RL'}
    support=np.ones(len(t))
    if pencil:
        grip=rig.spade_support[2]['Thumb1L']
        full=R.from_quat(grip).magnitude()
        support=np.clip(R.from_quat(rot.get('Thumb1L',[[0,0,0,1]])).magnitude()/max(full,1e-8),0,1)
        if c['kind'] not in ('wind','swing','recover','strike','airstrike','layer'):
            support=np.zeros(len(t))
        support=np.broadcast_to(support,(len(t),))
    source_space=chest@inv(source[:,9])
    path={};elbows={};shoulders={};offsets={}
    for s,j in [('L',16),('R',17)]:
        shoulders[s]=base['Chest']+mv(chest,rig.v['Arm'+s])
        reach=np.linalg.norm(rig.v['Forearm'+s])+np.linalg.norm(rig.v['Hand'+s])
        length=np.mean(np.linalg.norm(points[:,j+2]-points[:,j],axis=1)+np.linalg.norm(points[:,j+4]-points[:,j+2],axis=1))
        path[s]=shoulders[s]+mv(source_space,points[:,j+4]-points[:,j])*(reach/length)
        elbows[s]=mv(source_space,points[:,j+2]-points[:,j])
        offset=(rig.spade_support[0]/rig.fit if pencil and s=='L' else rig.grips[weapon,s][0])
        offsets[s]=mv(prop,offset)
    error=path['R']-(mount+offsets['R'])
    error+=support[:,None]*(path['L']-(mount+offsets['L']))
    mount+=limit_vector(error/(1+support[:,None]),.065/rig.fit)*(.35 if pencil else .7)
    # Project the rigid prop into the intersection of the reachable arm spheres.
    for _ in range(8):
        for s in 'RL':
            delta=mount+offsets[s]-shoulders[s]
            reach=np.linalg.norm(rig.v['Forearm'+s])+np.linalg.norm(rig.v['Hand'+s])-.0006
            over=np.maximum(0.,np.linalg.norm(delta,axis=1)-reach)
            mount-=unit(delta)*over[:,None]*(support[:,None] if s=='L' else 1)
    if not pencil:
        # Scale the clearance to the character's shoulder width. A bulky
        # sleeve needs room in front of the coat as well as at the grip.
        front=np.zeros(len(t))
        for s in 'RL':
            wrist=mv(inv(chest),mount+offsets[s]-base['Chest'])
            half_width=abs(rig.v['Arm'+s][0])+.04/rig.fit
            surface=.15/rig.fit*np.sqrt(np.maximum(0,1-(wrist[:,0]/half_width)**2))
            torso_weight=ease(np.clip((wrist[:,1]*rig.fit+.16)/.12,0.,1.))
            front=np.maximum(front,np.where(np.abs(wrist[:,0])<half_width,(surface-wrist[:,2])*torso_weight,0))
        mount+=chest[:,:,2]*np.minimum(front,.09/rig.fit)[:,None]
        fit_gun_mount(rig,weapon,mount,prop,shoulders,offsets)
    rot['Chest']=qseq(inv(pelvis)@chest)
    for s in 'RL':
        weight=support if s=='L' else np.ones(len(t))
        goal=mount+offsets[s]
        palm=hand_world[s]
        if pencil and s=='L':
            # During one-handed carries the left wrist follows the performed arm.
            old_goal=base['Chest']+mv(coupled,base['HandL']-base['Chest'])
            free=old_goal+.75*limit_vector(path[s]-old_goal,.19/rig.fit)
            goal=free+(goal-free)*weight[:,None]
        cap=42 if pencil and s=='R' and (c['kind']=='lightstrike' or c.get('gait') in ('Walk','Run','Sprint') and c['kind']=='move') else 68 if pencil else 46
        up,low=fit_arm(rig,s,chest,shoulders[s],goal,coupled@old['Arm'+s],
                       elbows[s],palm,weight,cap,pencil,c.get("loop",False))
        if pencil and s=='L':
            free=turn_towards(low,source_space@source[:,20],.55,32)
            delta=R.from_matrix(inv(free)@palm).as_rotvec()
            palm=free@R.from_rotvec(delta*weight[:,None]).as_matrix()
        rot['Arm'+s]=qseq(inv(chest)@up)
        rot['Forearm'+s]=qseq(inv(up)@low)
        rot['Hand'+s]=qseq(inv(low)@palm)
    if c.get('loop'):
        for joint in ('Chest','ArmR','ArmL','ForearmR','ForearmL','HandR','HandL','ThighR','ThighL','ShinR','ShinL','FootR','FootL'):
            q=rot[joint];q[-1]=q[0] if q[-2]@q[0]>=0 else -q[0]

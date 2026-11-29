"""Game performances conditioned on the actual rigid toy and its contact intervals."""
from zlib import crc32
import numpy as np

from catalog import weapons

HOLDS = {
    'Spade': 'She carries a short red toy pencil in her right hand; the left arm balances freely.',
    'MachineGun': 'Both hands hold a compact toy blaster, right on its rear grip and left on the front grip.',
    'Shotgun': 'Her right hand holds the stock grip and her left supports the broad front of a long foam toy.',
    'Rifle': 'She holds a long narrow scoped toy near her shoulder, right hand at the grip and left beneath the front.',
    'Gatling': 'She balances a bulky spinning festival toy low in front, grasping its rear grip in the right hand and supporting the front with the left.',
    'Bazooka': 'She balances a large hollow toy tube at her shoulder, right on the grip, left under its forward barrel.',
    'Grenade': 'She cradles a round toy drum launcher with the right hand on its grip and the left beneath the drum.',
}

ACTIONS = {
    'hover':'She floats in place, knees softly bent, balancing the toy with a steady grip.',
    'ready':'She quietly holds the toy at the ready, breathing evenly.',
    'lowready':'She holds a steady crouched ready pose.',
    'equip':'She draws the toy from her side and settles into the ready position.',
    'stow':'She lowers the toy from ready to her side to put it away.',
    'swap':'She brings the incoming toy across her body and settles into its ready position.',
    'down':'She bends both knees smoothly from standing into the ready crouch.',
    'up':'She straightens both legs and returns from a crouch to standing ready.',
    'start':'She pushes off from standing into a fast run.',
    'accelerate':'She accelerates from a run into a sprint.',
    'brake':'She checks her momentum and decelerates from a sprint.',
    'stop':'She takes the last steps of a sprint and settles in place.',
    'ko':'She loses balance and slumps down.',
    'respawn':'She rises, steadies herself and resumes her ready stance.',
    'fire':'She gives one short pulse with the toy, absorbing its recoil.',
    'startfire':'She begins a burst, bracing both arms.',
    'burst':'She maintains a short burst, absorbing repeated small pulses.',
    'endfire':'She ends a burst and relaxes into ready.',
    'recoverfire':'She brings the toy back on line after one pulse.',
    'zoomin':'She raises the toy from hip level to look through its scope.',
    'zoomhold':'She holds the scope steadily at eye level.',
    'zoomout':'She lowers the scope and returns to the ready pose.',
    'zoomfire':'She looks through the scope and absorbs one pulse.',
    'warmup':'She braces as the toy starts to spin.',
    'cool':'She eases back into ready as the spinning toy slows.',
    'cancel':'She interrupts the spin-up and returns to ready.',
    'lift':'She lifts the bulky toy from her side onto her shoulder.',
    'arcup':'She raises the front of the drum toy to point upward.',
    'arcfire':'She holds the drum elevated through a single pulse.',
    'arcrest':'She returns the raised drum to the regular ready stance.',
    'lightstrike':'She makes a light one-handed sideways pencil swipe and returns to ready.',
    'strike':'She brings her free hand onto the pencil, raises it overhead, swings down and releases back into ready.',
    'airstrike':'She joins both hands on the pencil, swings it down in mid-air and recovers.',
    'airdraw':'She draws the pencil while in the air and settles with it in her right hand.',
    'double':'She springs again in the air with knees tucked, then prepares to land.',
}

def direction(c):
    x,z=c.get('dx',0),c.get('dz',0)
    return ' and '.join(d for active,d in [(z>0,'forward'),(z<0,'backward'),(x>0,'to her left'),(x<0,'to her right')] if active) or 'in place'

def performance(c):
    # A continuous action across phase boundaries is sampled from the same inference.
    w=c['weapon']
    if c.get('jumpDir'):
        key=f"{w}_JumpCycle{c['jumpDir']}"
        return {**c,'id':key,'phase':(0.,1.),'ticks':68},tuple(c['phase'])
    if w=='Spade' and c['kind'] in ('wind','swing','recover','strike'):
        bounds={'wind':(0.,.48),'swing':(.48,.75),'recover':(.75,1.),'strike':(0.,1.)}
        return {**c,'id':'Spade_Combo','kind':'strike','ticks':38},bounds[c['kind']]
    return c,(0.,1.)

def description(c):
    w,k=c['weapon'],c['kind']
    if k=='jump':
        action=f"She dips, jumps {direction(c)}, rises, descends, then lands softly."
    elif k in ('move','layer'):
        gait={'Run':'runs','Walk':'walks','Low':'moves in a low crouch','Sprint':'sprints'}[c['gait']]
        action=f"She {gait} {direction(c)}." if c.get('dx') or c.get('dz') else 'She holds still.'
        if c.get('air'):action='She is in mid-air.'
        elif c.get('low') and not (c.get('dz') or c.get('dx')):action='She stays crouched.'
        if k=='layer':
            action+=(' She brings her left hand to the pencil for a two-handed swing and returns to the carry.'
                     if w=='Spade' else ' She pulses the toy while maintaining her balance.')
    elif k=='weaplook':action='She maintains her stance and angles the toy '+('upward.' if c['pitch']<0 else 'downward.')
    elif k in ('turn','reverse'):
        side='left' if c['sign']>0 else 'right'
        action=f"She pivots {side}"+(' to reverse direction.' if k=='reverse' else ' and steadies herself.')
    elif k=='hit':action=f"She recoils from a bump {direction(c)} and steadies herself."
    else:action=ACTIONS[k]
    prompt='An agile game heroine. '+HOLDS[w]+' '+action+' Her elbows share the movement with her wrists.'
    return dict(id=c['id'],prompt=prompt,seed=10000+crc32(c['id'].encode('ascii'))%1000000)

def samples_path(root,key):
    return root/'Kimodo'/'Armed'/key.split('_',1)[0]/(key+'.npz')

def left_contact(c,rot,skeleton):
    if c['weapon']!='Spade':
        return np.ones(len(rot['Pelvis']),dtype=bool)
    key='Thumb1L'
    if c['kind'] not in ('strike','wind','swing','recover','airstrike','layer'):
        return np.zeros(len(rot['Pelvis']),dtype=bool)
    target=skeleton.spade_support[2][key]
    return np.broadcast_to(np.abs(rot[key]@target)>1.-1e-5,(len(rot['Pelvis']),))

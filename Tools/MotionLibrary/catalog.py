"""Motion list and playback timing in 60 Hz game frames."""
from math import sqrt
items=[]
def clip(key,label,group,take,frames,kind,**data):
    items.append(dict(id=key,label=label,group=group,take=take,ticks=frames,kind=kind,**data))
def common(key,label,group,take,ticks,kind,**kw):
    clip(key,label,group,take,ticks,kind,**kw)
directions={'F':('前',0,1),'B':('後',0,-1),'L':('左',1,0),'R':('右',-1,0),
 'FL':('左前',1,1),'FR':('右前',-1,1),'BL':('左後',1,-1),'BR':('右後',-1,-1)}
weapons={
 'Spade':('赤えんぴつ','Swing',12),'MachineGun':('マシンガン','Compact',26),
 'Shotgun':('ショットガン','Wide',22),'Rifle':('ライフル','Zoom',31),
 'Gatling':('ガトリング','Heavy',30),'Bazooka':('バズーカ','Shoulder',34),
 'Grenade':('グレネード','Arc',34)}
common('Stand','立ち待機・呼吸','待機・照準','Calm',108,'idle',loop=True)
for k,t,angle in [('Up','上',-32),('Center','正面',0),('Down','下',30)]:
 common('Look'+k,t+'への照準','待機・照準','Look',60,'look',pitch=angle,loop=True)
for side,sign in [('L',1),('R',-1)]:
 common('Turn'+side,('左' if sign==1 else '右')+'への踏み替え','待機・照準','Turn',42,'turn',sign=sign)
for prefix,lbl,take,tempo,low in [('Walk','歩き','Walk',56,False),('Run','走り','Jog',42,False),('Low','しゃがみ歩き','LowWalk',70,True)]:
 for k,(jp,x,z) in directions.items():
  common(prefix+k,lbl+'・'+jp,'しゃがみ' if low else '移動',('Back' if k=='B' and prefix=='Walk' else 'Side' if k in ('L','R') and prefix=='Walk' else take),tempo,'move',dx=x,dz=z,gait=prefix,loop=True)
for k,l,take,ticks,kind in [('SprintStart','静止からダッシュ','Start',36,'start'),('RunToSprint','走りからダッシュ','Dash',32,'accelerate'),('SprintLoop','ダッシュ維持','Dash',34,'move'),('SprintBrake','ダッシュ減速','Stop',30,'brake'),('SprintStop','停止して足をそろえる','Stop',40,'stop')]:
 common(k,l,'ダッシュ',take,ticks,kind,dx=0,dz=1,gait='Sprint',loop=(kind=='move'))
for side,sign in [('L',1),('R',-1)]:
 common('Reverse'+side,'急反転・'+('左回り' if sign==1 else '右回り'),'ダッシュ','Turn',46,'reverse',sign=sign,dx=0,dz=1,gait='Run')
for k,l,kind,tick in [('CrouchEnter','腰を落とす','down',27),('CrouchIdle','しゃがみ待機','low',90),('CrouchExit','立ち上がる','up',29)]:
 common(k,l,'しゃがみ','Crouch',tick,kind,loop=(kind=='low'))
jump_phases=[('Jump','垂直ジャンプ全体',0,1,65),('JumpTakeoff','踏み切り',0,.29,20),('JumpRise','上昇',.28,.49,15),('JumpApex','頂点',.47,.58,10),('JumpFall','落下',.56,.78,17),('LandStand','その場の着地',.76,1,21),('JumpRunning','走り幅跳び',0,1,61),('LandRun','着地して走り続ける',.71,1,26)]
for k,l,a,b,t in jump_phases:
 common(k,l,'ジャンプ・着地','Leap' if k in ('JumpRunning','LandRun') else 'Jump',t,'jump',phase=[a,b],moving=(k in ('JumpRunning','LandRun')))
for k,l,x,z in [('Front','正面',0,1),('Back','背後',0,-1),('Left','左',1,0),('Right','右',-1,0)]:
 common('Hit'+k,'被弾・'+l,'被弾・復帰','Flinch',24,'hit',dx=x,dz=z)
common('Knockout','撃破時に崩れる','被弾・復帰','Tumble',37,'ko')
common('Respawn','復帰して構え直す','被弾・復帰','Return',44,'respawn')
for k,l,t,tk,kind in [('Idle','自然な立ち待機','Calm',120,'explore'),('Walk','軽い腕振りで街歩き','Walk',66,'move'),('Jog','散策の小走り','Jog',49,'move'),('Start','街歩きから走り出す','Start',48,'start')]:
 common('Explore'+k,l,'散策',t,tk,kind,dx=0,dz=1,gait='Walk' if k=='Walk' else 'Run',loop=(k!='Start'))
spec={
 'Spade':[('Windup','振りかぶり','wind',19),('Swoosh','振り抜き','swing',16),('Recover','振り戻し','recover',21),('Combo','ひと振り全体','strike',38),('AirSwing','空中の振り抜き','airstrike',37),('DoubleJump','二段ジャンプ','double',44),('AirDraw','空中で持ち替え','airdraw',12)],
 'MachineGun':[('Start','撃ち始め','startfire',13),('Burst','連射中の細かな反動','burst',40),('End','撃ち止めて戻る','endfire',18)],
 'Shotgun':[('Pulse','一発の大きな反動','fire',18),('Recover','次の一発へ構え戻し','recoverfire',21)],
 'Rifle':[('ZoomIn','ズームに入る','zoomin',20),('ZoomHold','ズームを保つ','zoomhold',82),('Pulse','ズーム中の一発','zoomfire',28),('ZoomOut','ズームを解く','zoomout',21),('HipPulse','通常構えでの一発','fire',26)],
 'Gatling':[('WindUp','回転待ち・0.65秒','warmup',39),('SpinFire','連射中の振動','burst',46),('WindDown','撃ち止め・回転停止','cool',29),('Cancel','回転待ちを途中解除','cancel',22)],
 'Bazooka':[('Lift','肩に載せる','lift',33),('Pulse','発射の反動','fire',24),('Recover','肩の構えに戻る','recoverfire',28)],
 'Grenade':[('Lift','丸い発射器を持ち上げる','arcup',25),('Pulse','山なりの弾を撃ち出す','arcfire',26),('Recover','発射器を下げて戻る','arcrest',25)]}
for w,(label,take,draw) in weapons.items():
 def add(s,l,kind,t,source=None,**kw):clip(w+'_'+s,l,label,source or take,t,kind,weapon=w,**kw)
 add('Ready','立ち構え','ready',90,loop=True)
 add('Low','しゃがみ構え','lowready',78,loop=True)
 add('Equip','取り出す','equip',draw,'Draw')
 add('Swap','持ち替え途中から構え完了','swap',draw,'Draw')
 add('Stow','しまう','stow',draw,'Draw')
 add('AimUp','上向きの構え','weaplook',58,pitch=-27,loop=True)
 add('AimDown','下向きの構え','weaplook',58,pitch=26,loop=True)
 for s,l,kind,tk in spec[w]:
  src=('Swing' if w=='Spade' and kind in ('wind','swing','recover','strike','airstrike') else 'Jump' if kind=='double' else 'Draw' if kind=='airdraw' else 'Warm' if kind in ('warmup','cool','cancel') else 'Pulse' if kind in ('fire','burst','startfire','endfire','recoverfire','zoomfire','arcfire') else take)
  add(s,l,kind,tk,src,loop=(kind in ('burst','zoomhold')))
 for s,l,dx,dz,low,air in [('WalkUse','歩きながら',0,1,False,False),('SideLUse','左へ移動しながら',1,0,False,False),('SideRUse','右へ移動しながら',-1,0,False,False),('LowUse','しゃがんだまま',0,0,True,False),('LowMoveUse','しゃがみ歩きで',0,1,True,False),('AirUse','空中で',0,0,False,True)]:
  add(s,l+('振る' if w=='Spade' else '撃つ'),'layer',50 if not air else 45,'Jump' if air else 'Crouch' if low and not dz else 'LowWalk' if low else 'Side' if dx else 'Walk',dx=dx,dz=dz,gait='Low' if low else 'Walk',low=low,air=air,loop=not air)
for w,(label,take,draw) in weapons.items():
 for suffix,title,mode in [('CrouchEnter','構えたまま腰を落とす','down'),('CrouchExit','構えたまま立ち上がる','up')]:
  clip(w+'_'+suffix,title,label,'Crouch',28,mode,weapon=w)
 for prefix,title,ticks in [('Walk','構え歩き',56),('Run','構えを保って走る',42),('Low','しゃがみ歩き',70)]:
  for suffix,(direction,dx,dz) in directions.items():
   base='LowWalk' if prefix=='Low' else 'Jog' if prefix=='Run' else 'Side' if suffix in ('L','R') else 'Back' if suffix=='B' else 'Walk'
   clip(w+'_'+prefix+suffix,title+'・'+direction,label,base,ticks,'move',weapon=w,gait=prefix,dx=dx,dz=dz,loop=True)
clip("Spade_Light","片手で振る","赤えんぴつ","PencilSwipe",29,"lightstrike",weapon="Spade")
assert len({c['id'] for c in items})==len(items)

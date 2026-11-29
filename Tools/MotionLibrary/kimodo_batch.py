"""Batched inference with independent seeds and hand constraints for every performance."""
import numpy as np
from prepare import compact

def generate_batch(gen, jobs):
    import torch
    from kimodo.sanitize import sanitize_texts
    torch.set_float32_matmul_precision('high')
    model,_,device=gen._get_model(text_encoder_precision='nf4')
    skeleton=model.skeleton
    names=np.array(skeleton.bone_order_names)
    parents=skeleton.joint_parents.cpu().numpy()
    rest=skeleton.neutral_joints.cpu().numpy()
    prompts=[];headings=[];lengths=[];conditions=[];initial=[]
    steps=jobs[0][0]['diffusion_steps']
    with torch.inference_mode():
        for request,targets in jobs:
            n=request['num_frames'];inputs=gen._read_inputs({**request,**targets})
            pose=gen._build_target_pose_scaffold(inputs,skeleton,n,device)
            constraints=gen._build_effector_constraints(inputs,pose,skeleton,device)
            if len(constraints)!=len(set(targets['target_effector_names'])):
                raise ValueError('Missing hand constraint: '+request['description'])
            heading=gen._resolve_first_heading_angle(inputs,constraints)
            count=request['num_variations']
            prompts.extend([request['description']]*count)
            lengths.extend([n]*count);headings.extend([heading]*count)
            conditions.extend([constraints]*count)
            rng=torch.Generator(device=device).manual_seed(request['random_seed'])
            initial.append(torch.randn((count,n,model.motion_rep.motion_rep_dim),generator=rng,device=device))
        lens=torch.tensor(lengths,device=device)
        n=max(lengths)
        mask=torch.arange(n,device=device)[None]<lens[:,None]
        motion=torch.cat([torch.nn.functional.pad(noise,(0,0,0,n-noise.shape[1])) for noise in initial])
        target,observed=model.motion_rep.create_conditions_from_constraints_batched(conditions,lens,True,device)
        observed=observed.long() if observed.dtype==torch.bool else observed
        embeddings,words=model.text_encoder(sanitize_texts(prompts))
        embeddings=embeddings.to(device)
        text_mask=torch.arange(embeddings.shape[1],device=device)[None]<torch.tensor(words,device=device)[:,None]
        heading=torch.tensor(headings,device=device)
        # The deterministic DDIM schedule is identical for all 100 steps and for
        # every toy. Cache it once, including the sampler's scalar coefficients.
        diff=model.diffusion
        selected,mapped=diff.space_timesteps(steps);diff.calc_diffusion_vars(selected)
        prev=diff.alphas_cumprod_prev.sqrt()
        remaining=(1-diff.alphas_cumprod_prev).sqrt()
        for step in reversed(range(steps)):
            timestep=mapped[step].expand(len(prompts))
            clean=model.denoiser([2.,2.],motion,mask,embeddings,text_mask,timestep,
                                 heading,observed,target,cfg_type='separated')
            noise=(diff.sqrt_recip_alphas_cumprod[step]*motion-clean)/diff.sqrt_recipm1_alphas_cumprod[step]
            motion=clean*prev[step]+remaining[step]*noise
        out=model.motion_rep.inverse(motion,is_normalized=True,return_numpy=False)
        locals_=out['local_rot_mats'].cpu().numpy()
        roots=out['root_positions'].cpu().numpy()
    samples=[]
    for start in range(0,len(prompts),3):
        group=[]
        for i in range(start,start+3):
            length=lengths[i]
            group.append(compact(dict(names=names,parents=parents,rest=rest,
                                      local=locals_[i,:length],root=roots[i,:length]),'Kimodo'))
        samples.append(group)
    return samples

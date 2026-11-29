#include "MapwarBodyMesh.h"
#include "Animation/Skeleton.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"

namespace {
FVector BodyVector(runner::Vec p) { return FVector(p.z,-p.x,p.y); }
}

UMapwarBodyMesh* UMapwarBodyMesh::Get(const runner::Model& model,bool plainHands,UMaterialInterface* material) {
    auto& cached=model.bodyMesh[plainHands ? 1 : 0];
    if (auto* existing=cached.Get()) return existing;
    auto* mesh=NewObject<UMapwarBodyMesh>();
    auto* skeleton=NewObject<USkeleton>(mesh);
    mesh->SetSkeleton(skeleton);
    FReferenceSkeleton reference;
    {
        FReferenceSkeletonModifier builder(reference,skeleton);
        for (const auto& b:model.bones) {
            const FString name=UTF8_TO_TCHAR(b.name.c_str());
            FVector relative=BodyVector(b.pivot);
            if (b.parent>=0) relative-=BodyVector(model.bones[b.parent].pivot);
            builder.Add(FMeshBoneInfo(FName(*name),name,b.parent),FTransform(relative*100.));
        }
    }
    mesh->SetRefSkeleton(reference);
    skeleton->MergeAllBonesToBoneTree(mesh,false);
    mesh->CalculateInvRefMatrices();
    mesh->SetHasVertexColors(true);
    mesh->NeverStream=true;
    mesh->AddLODInfo();
    mesh->GetMaterials().Emplace(material);
    mesh->AllocateResourceForRendering();
    auto* resource=mesh->GetResourceForRendering();
    auto& lod=*new FSkeletalMeshLODRenderData();
    resource->LODRenderData.Add(&lod);
    lod.bStreamedDataInlined=true;
    resource->NumInlinedLODs=1;
    for (int i=0;i<int(model.bones.size());++i) lod.ActiveBoneIndices.Add(i);
    lod.RequiredBones=lod.ActiveBoneIndices;

    TArray<int32> panel;
    panel.Init(INDEX_NONE,int32(model.vertices.size()));
    for (int i=0;i<int(model.skirtVertices.size());++i) panel[model.skirtVertices[i]]=i;
    TArray<uint32> triangles[2];
    for (size_t i=0;i<model.indices.size();i+=3) {
        const int* tri=model.indices.data()+i;
        const auto& a=model.vertices[tri[0]];
        bool legacy=!plainHands;
        bool cloth=false;
        for (int k=0;k<3;++k) {
            const auto& v=model.vertices[tri[k]];
            const auto& joint=model.bones[v.joints[0]].name;
            legacy &= (joint=="HandR" || joint=="Pulse") && a.uv[0]==v.uv[0] && a.uv[1]==v.uv[1];
            cloth |= panel[tri[k]]>=0 && panel[tri[k]]<int(model.skirt.size());
        }
        if (legacy) continue;
        for (int k=0;k<3;++k) {
            triangles[cloth].Add(tri[k]);
            if (cloth) mesh->SkirtTriangles.Add(panel[tri[k]]);
        }
    }
    TArray<int32> sources;
    TArray<uint32> indices;
#if WITH_DEV_AUTOMATION_TESTS
    mesh->SourceToRender.Init(INDEX_NONE,int32(model.vertices.size()));
#endif
    for (int part=0;part<2;++part) {
        if (triangles[part].IsEmpty()) continue;
        if (part) mesh->GetMaterials().Emplace(material);
        auto& section=lod.RenderSections.AddDefaulted_GetRef();
        section.MaterialIndex=part;
        section.BaseIndex=indices.Num();
        section.BaseVertexIndex=sources.Num();
        section.NumTriangles=triangles[part].Num()/3;
        section.BoneMap=lod.ActiveBoneIndices;
        section.bUnifiedBoneMap=true;
        TArray<int32> remap;
        remap.Init(INDEX_NONE,int32(model.vertices.size()));
        for (int source:triangles[part]) {
            if (remap[source]==INDEX_NONE) {
                remap[source]=sources.Add(source);
#if WITH_DEV_AUTOMATION_TESTS
                mesh->SourceToRender[source]=remap[source];
#endif
            }
            indices.Add(remap[source]);
        }
        section.NumVertices=sources.Num()-section.BaseVertexIndex;
        section.DuplicatedVerticesBuffer.Init(section.NumVertices,{});
    }
    // Both material sections index the same palette, including while the crouch panel is hidden.
    lod.UnifiedBoneMap=lod.RenderSections[0].BoneMap;
    resource->InitUnifiedBoneMapFromLODs();
    auto& buffers=lod.StaticVertexBuffers;
    const bool cpuAccess=WITH_DEV_AUTOMATION_TESTS;
    buffers.PositionVertexBuffer.Init(sources.Num(),cpuAccess);
    buffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
    buffers.StaticMeshVertexBuffer.Init(sources.Num(),1,cpuAccess);
    TArray<FColor> colors;
    TArray<FSkinWeightInfo> weights;
    weights.SetNumZeroed(sources.Num());
    FBox bounds(ForceInit);
    for (int i=0;i<sources.Num();++i) {
        const auto& v=model.vertices[sources[i]];
        const FVector position=BodyVector(v.position)*100.;
        bounds+=position;
        buffers.PositionVertexBuffer.VertexPosition(i)=FVector3f(position);
        const FVector3f normal(BodyVector(v.normal)), tangent(1,0,0);
        buffers.StaticMeshVertexBuffer.SetVertexTangents(i,tangent,FVector3f::CrossProduct(normal,tangent),normal);
        buffers.StaticMeshVertexBuffer.SetVertexUV(i,0,FVector2f(v.uv[0],v.uv[1]));
        FLinearColor light=FLinearColor::Black;
        if (!model.studioLighting.empty()) {
            const auto& c=model.studioLighting[sources[i]];
            light=FLinearColor(c[0],c[1],c[2]);
        }
        colors.Add(light.ToFColor(false));
        int total=0;
        for (int k=0;k<4;++k) {
            weights[i].InfluenceBones[k]=v.joints[k];
            weights[i].InfluenceWeights[k]=FMath::RoundToInt(65535.f*v.weights[k]);
            total+=weights[i].InfluenceWeights[k];
        }
        weights[i].InfluenceWeights[0]+=65535-total;
    }
    buffers.ColorVertexBuffer.InitFromColorArray(colors);
    lod.SkinWeightVertexBuffer.SetMaxBoneInfluences(4);
    lod.SkinWeightVertexBuffer.SetUse16BitBoneIndex(model.bones.size()>256);
    lod.SkinWeightVertexBuffer.SetUse16BitBoneWeight(true);
    lod.SkinWeightVertexBuffer.SetNeedsCPUAccess(cpuAccess);
    lod.SkinWeightVertexBuffer=weights;
    lod.MultiSizeIndexContainer.RebuildIndexBuffer(sources.Num()>65535 ? 4 : 2,indices);
    // The bind-pose extent also has to contain a stepping leg, flying hair and knockout poses.
    mesh->SetImportedBounds(FBoxSphereBounds(bounds.ExpandBy(bounds.GetSize().Z*.65)));
    mesh->InitResources();
    cached=mesh;
    return mesh;
}

void UMapwarBodyComponent::Apply(const runner::RenderPose& pose,bool resetHistory) {
    auto& next=GetEditableComponentSpaceTransforms();
    check(next.Num()==int(pose.bones.size()));
    // Multiple pose updates before a draw all use the last displayed pose as their history.
    if (LastPoseFrame!=GFrameCounter) {
        PreviousFrameBones=GetComponentSpaceTransforms();
        DiscardFrameVelocity=false;
    }
    DiscardFrameVelocity |= resetHistory || LastPoseFrame==MAX_uint64;
    for (int i=0;i<next.Num();++i) {
        const auto& bone=pose.bones[i];
        const auto rotation=FRotationMatrix::MakeFromXZ(BodyVector(bone.axes.forward),BodyVector(bone.axes.up)).ToQuat();
        next[i]=FTransform(rotation,BodyVector(bone.pivot)*100.,FVector(bone.scale));
    }
    if (DiscardFrameVelocity) PreviousFrameBones=next;
    // PoseableMeshComponent also refreshes its pose when rendering or re-registering.
    // Keep its authoritative parent-relative pose in sync with the gameplay solver.
    const auto& reference=GetSkinnedAsset()->GetRefSkeleton();
    for (int i=0;i<next.Num();++i) {
        const int parent=reference.GetParentIndex(i);
        BoneSpaceTransforms[i]=parent==INDEX_NONE ? next[i] : next[i].GetRelativeTransform(next[parent]);
    }
    RefreshBoneTransforms();
    GetEditableComponentSpaceTransforms()=PreviousFrameBones;
    if (DiscardFrameVelocity) ClearMotionVector();
    LastPoseFrame=GFrameCounter;
}

#if WITH_DEV_AUTOMATION_TESTS
TArray<FVector> UMapwarBodyComponent::SamplePositions(bool previous) const {
    const auto* mesh=CastChecked<UMapwarBodyMesh>(GetSkinnedAsset());
    const auto& lod=mesh->GetResourceForRendering()->LODRenderData[0];
    TArray<FMatrix44f> palette;
    const auto& poses=previous ? GetPreviousComponentTransformsArray() : GetComponentSpaceTransforms();
    for (int i=0;i<poses.Num();++i) palette.Add(mesh->GetRefBasesInvMatrix()[i]*FMatrix44f(poses[i].ToMatrixWithScale()));
    TArray<FVector> samples;
    samples.Init(FVector::ZeroVector,mesh->SourceToRender.Num());
    for (int i=0;i<samples.Num();++i) {
        const int render=mesh->SourceToRender[i];
        if (render==INDEX_NONE) continue;
        const FVector3f p=lod.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(render);
        const auto skin=lod.SkinWeightVertexBuffer.GetVertexSkinWeights(render);
        FVector3f point=FVector3f::ZeroVector;
        for (int k=0;k<4 && skin.InfluenceWeights[k];++k)
            point+=FVector3f(palette[skin.InfluenceBones[k]].TransformPosition(p))*(skin.InfluenceWeights[k]/65535.f);
        samples[i]=FVector(point);
    }
    return samples;
}
#endif

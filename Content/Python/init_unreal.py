"""Create the district's material in the installed engine's native asset format."""

import os
import hashlib
import json
import shutil
import struct
import tempfile
from pathlib import Path
import unreal


def texture_import_source(image):
    # Interchange saves the absolute filename in its node graph as well as the
    # asset import record. Keep both paths independent of a developer's profile.
    base = Path(os.environ["ProgramData"]) if os.name == "nt" else Path("/var/tmp")
    digest = hashlib.sha256(image.read_bytes()).hexdigest()
    target = base / "MapwarBuild" / "TextureSources" / digest / image.name
    if target.is_file() and hashlib.sha256(target.read_bytes()).hexdigest() == digest:
        return target
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as stage:
        copy = Path(stage) / image.name
        shutil.copyfile(image, copy)
        if hashlib.sha256(copy.read_bytes()).hexdigest() != digest:
            raise RuntimeError("Texture changed during import: " + image.name)
        os.replace(copy, target)
    return target


def prepare():
    path = "/Game/Generated/M_District"
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        return
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        "M_District", "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew()
    )
    if not material:
        raise RuntimeError("Could not create district material")
    edit = unreal.MaterialEditingLibrary
    tex = edit.create_material_expression(
        material, unreal.MaterialExpressionTextureSampleParameter2D
    )
    tex.set_editor_property("parameter_name", "Surface")
    tex.set_editor_property(
        "texture", unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    )
    tint = edit.create_material_expression(
        material, unreal.MaterialExpressionVectorParameter
    )
    tint.set_editor_property("parameter_name", "Tint")
    tint.set_editor_property("default_value", unreal.LinearColor(1, 1, 1, 1))
    base = edit.create_material_expression(material, unreal.MaterialExpressionMultiply)
    edit.connect_material_expressions(tex, "RGB", base, "A")
    edit.connect_material_expressions(tint, "", base, "B")
    edit.connect_material_property(base, "", unreal.MaterialProperty.MP_BASE_COLOR)
    rough = edit.create_material_expression(
        material, unreal.MaterialExpressionScalarParameter
    )
    rough.set_editor_property("parameter_name", "Roughness")
    rough.set_editor_property("default_value", 0.72)
    mask = edit.create_material_expression(
        material, unreal.MaterialExpressionTextureSampleParameter2D
    )
    mask.set_editor_property("parameter_name", "RoughMask")
    mask.set_editor_property(
        "texture", unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    )
    scale = edit.create_material_expression(material, unreal.MaterialExpressionMultiply)
    edit.connect_material_expressions(mask, "R", scale, "A")
    edit.connect_material_expressions(rough, "", scale, "B")
    edit.connect_material_property(scale, "", unreal.MaterialProperty.MP_ROUGHNESS)
    glow = edit.create_material_expression(
        material, unreal.MaterialExpressionVectorParameter
    )
    glow.set_editor_property("parameter_name", "Glow")
    glow.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 1))
    edit.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material):
        raise RuntimeError("Could not save district material")


# The district-wide colour map carries road outlines and markings. This second
# UV scale keeps individual grains and surface normals visible at eye level.
def prepare_street_detail():
    mat = unreal.load_asset("/Game/Generated/M_District")
    edit = unreal.MaterialEditingLibrary
    if "StreetGrain" in map(str, edit.get_texture_parameter_names(mat)):
        return
    prop = unreal.MaterialProperty.MP_BASE_COLOR
    base = edit.get_material_property_input_node(mat, prop)
    uv = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    uv.set_editor_property("u_tiling", 180.0)
    uv.set_editor_property("v_tiling", 180.0)
    grain = edit.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D)
    grain.set_editor_property("parameter_name","StreetGrain")
    grain.set_editor_property("texture",unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture"))
    normal = edit.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D)
    normal.set_editor_property("parameter_name","StreetNormal")
    normal.set_editor_property("texture",unreal.load_asset("/Engine/EngineMaterials/DefaultNormal"))
    normal.set_editor_property("sampler_type",unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    edit.connect_material_expressions(uv,"",grain,"UVs")
    edit.connect_material_expressions(uv,"",normal,"UVs")
    result = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    edit.connect_material_expressions(base,"",result,"A")
    edit.connect_material_expressions(grain,"RGB",result,"B")
    edit.connect_material_property(result,"",prop)
    edit.connect_material_property(normal,"RGB",unreal.MaterialProperty.MP_NORMAL)
    edit.recompile_material(mat)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("Could not save street material")

def prepare_photo_fill():
    mat = unreal.load_asset("/Game/Generated/M_District")
    edit = unreal.MaterialEditingLibrary
    if "DiffuseFill" in map(str, edit.get_scalar_parameter_names(mat)):
        return
    # A photograph already contains shadows. Preserve its indirect component
    # when the in-game sun casts a second shadow onto the same facade.
    glow_prop = unreal.MaterialProperty.MP_EMISSIVE_COLOR
    glow = edit.get_material_property_input_node(mat, glow_prop)
    base = edit.get_material_property_input_node(mat, unreal.MaterialProperty.MP_BASE_COLOR)
    fill = edit.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
    fill.set_editor_property("parameter_name", "DiffuseFill")
    fill.set_editor_property("default_value", 0.0)
    product = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    result = edit.create_material_expression(mat, unreal.MaterialExpressionAdd)
    edit.connect_material_expressions(base, "", product, "A")
    edit.connect_material_expressions(fill, "", product, "B")
    edit.connect_material_expressions(glow, "", result, "A")
    edit.connect_material_expressions(product, "", result, "B")
    edit.connect_material_property(result, "", glow_prop)
    edit.recompile_material(mat)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("Could not save the facade lighting material")


def prepare_toy_enamel():
    name = "M_ToyEnamel"
    lib, edit = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    if lib.does_asset_exist("/Game/Generated/" + name):
        return
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    pigment = edit.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D)
    pigment.set_editor_property("parameter_name", "Surface")
    pigment.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture"))
    normal = edit.create_material_expression(mat, unreal.MaterialExpressionPixelNormalWS)
    view = edit.create_material_expression(mat, unreal.MaterialExpressionCameraVectorWS)
    shade = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
    shade.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for key in ("Paint", "N", "V"):
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", key)
        inputs.append(entry)
    shade.set_editor_property("inputs", inputs)
    shade.set_editor_property("code", """
        float3 n = normalize(N);
        float3 key = normalize(float3(-.36,-.48,.8));
        float diffuse = smoothstep(-.45,.83,dot(n,key));
        float glint = pow(saturate(dot(n,normalize(key+normalize(V)))),28.);
        return Paint * lerp(float3(.50,.48,.56),float3(1.08,1.06,1.02),diffuse)
             + float3(.095,.102,.105)*glint;
    """)
    for node, output, key in ((pigment, "RGB", "Paint"), (normal, "", "N"), (view, "", "V")):
        if not edit.connect_material_expressions(node, output, shade, key):
            raise RuntimeError("Could not connect enamel input " + key)
    edit.connect_material_property(shade, "", unreal.MaterialProperty.MP_BASE_COLOR)
    fill = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    fill.set_editor_property("const_b", 1650.)
    edit.connect_material_expressions(shade, "", fill, "A")
    edit.connect_material_property(fill, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(mat)
    if not lib.save_loaded_asset(mat):
        raise RuntimeError("Could not save the toy enamel material")


def prepare_character_portrait(capture_without_velocity=False, gpu_skin=False):
    name = "M_CharacterPortraitCapture" if capture_without_velocity else "M_CharacterPortrait"
    version = "7" if capture_without_velocity else "9"
    if gpu_skin:
        name, version = "M_CharacterPortraitSkinned", "10"
    library, edit = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    path = "/Game/Generated/" + name
    if library.does_asset_exist(path):
        mat = library.load_asset(path)
        if library.get_metadata_tag(mat, "MapwarPortrait") == version:
            return
        edit.delete_all_material_expressions(mat)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    if gpu_skin or capture_without_velocity:
        mat.set_editor_property("used_with_skeletal_mesh", True)
    surface = edit.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D)
    surface.set_editor_property("parameter_name", "Surface")
    surface.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture"))
    mask = edit.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    normal = edit.create_material_expression(mat, unreal.MaterialExpressionPixelNormalWS)
    sun = edit.create_material_expression(mat, unreal.MaterialExpressionSkyAtmosphereLightDirection)
    local_sun = edit.create_material_expression(mat, unreal.MaterialExpressionTransform)
    local_sun.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
    local_sun.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
    if not edit.connect_material_expressions(sun, "", local_sun, ""):
        raise RuntimeError("Could not transform the sunlight into character space")
    shade = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
    shade.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for key in ("Pigment", "Region", "WorldNormal", "Sun", "LocalSun"):
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", key)
        inputs.append(entry)
    shade.set_editor_property("inputs", inputs)
    shade.set_editor_property("code", """
        float nl = dot(normalize(WorldNormal), Sun);
        float cover = saturate(Region.y);
        if (Region.x > .83) {
            float lit = smoothstep(-.24, .06, nl) * (1. - .82 * cover);
            return Pigment * lerp(float3(.72,.58,.71), float3(1.04,.97,1.), lit);
        }
        if (Region.x > .5) {
            // Slide a painted cheek boundary toward the temple as the face turns into
            // the sun. Keep the nose and mouth clear of triangulated normal shadows.
            float2 light = LocalSun.xy / max(length(LocalSun.xy), .001);
            float side = -(Region.z * 2. - 1.) * light.y;
            float edge = .51 + .35 * light.x;
            float cheek = smoothstep(edge - .11, edge + .10, side);
            float jaw = 1. - smoothstep(-.78, -.51, WorldNormal.z);
            float shadow = max(max(cheek, .55 * jaw), .83 * cover);
            return Pigment * lerp(float3(1.,.99,.98), float3(.97,.66,.59), shadow);
        }
        if (Region.x > .25) {
            // The neck and limbs retain a warm shadow at grazing angles.
            float lit = smoothstep(-.38, -.15, nl) * (1. - .94 * cover);
            return Pigment * lerp(float3(.92,.51,.43), float3(1.,.98,.96), lit);
        }
        return Pigment;
    """)
    for node, output, key in ((surface, "RGB", "Pigment"), (mask, "", "Region"),
                              (normal, "", "WorldNormal"), (sun, "", "Sun"), (local_sun, "", "LocalSun")):
        if not edit.connect_material_expressions(node, output, shade, key):
            raise RuntimeError(f"Could not connect the character lighting input {key}")
    if not capture_without_velocity:
        pulse = edit.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
        pulse.set_editor_property("parameter_name", "SpawnProtection")
        pulse.set_editor_property("use_custom_primitive_data", True)
        pulse.set_editor_property("primitive_data_index", 0)
        protected = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
        protected.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        for key in ("Skin", "Pulse"):
            entry = unreal.CustomInput()
            entry.set_editor_property("input_name", key)
            inputs.append(entry)
        protected.set_editor_property("inputs", inputs)
        protected.set_editor_property("code", """
            float value = saturate(dot(Skin, float3(.2126, .7152, .0722)));
            float3 lime = float3(.74, .94, .39) * (.72 + 1.15 * sqrt(value));
            return lerp(Skin, lime, .46 * Pulse);
        """)
        edit.connect_material_expressions(shade, "", protected, "Skin")
        edit.connect_material_expressions(pulse, "", protected, "Pulse")
        shade = protected
    # Default-lit diffuse receives real street shadows. The fill preserves illustrated
    # colors in shade at the street camera's daylight exposure.
    fill = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    fill.set_editor_property("const_b", 2200.)
    edit.connect_material_expressions(shade, "", fill, "A")
    edit.connect_material_property(shade, "", unreal.MaterialProperty.MP_BASE_COLOR)
    edit.connect_material_property(fill, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    rough = edit.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
    rough.set_editor_property("parameter_name", "Roughness")
    rough.set_editor_property("default_value", .82)
    edit.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
    if not capture_without_velocity and not gpu_skin:
        previous = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
        previous.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        uv_names = ("DeltaXY", "DeltaZFrame", "FrameHigh")
        for key in uv_names:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", key)
            inputs.append(pin)
        previous.set_editor_property("inputs", inputs)
        # A paused or otherwise held pose must only draw deformation velocity once.
        previous.set_editor_property("code", """
            uint frame = uint(DeltaZFrame.y) | (uint(FrameHigh.x) << 11) | (uint(FrameHigh.y) << 22);
            return frame == View.FrameNumber ? float3(DeltaXY, DeltaZFrame.x) : float3(0, 0, 0);
        """)
        for index, key in enumerate(uv_names, 1):
            uv = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
            uv.set_editor_property("coordinate_index", index)
            if not edit.connect_material_expressions(uv, "", previous, key):
                raise RuntimeError("Could not connect character deformation UV" + str(index))
        switch = edit.create_material_expression(mat, unreal.MaterialExpressionPreviousFrameSwitch)
        zero = edit.create_material_expression(mat, unreal.MaterialExpressionVectorParameter)
        zero.set_editor_property("parameter_name", "CurrentPoseOffset")
        zero.set_editor_property("default_value", unreal.LinearColor(0, 0, 0, 0))
        for src, out, key in ((zero, "RGB", "Current Frame"), (previous, "", "Previous Frame")):
            if not edit.connect_material_expressions(src, out, switch, key):
                raise RuntimeError("Could not connect character deformation " + key)
        if not edit.connect_material_property(switch, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError("Could not connect character world position offset")
    edit.recompile_material(mat)
    library.set_metadata_tag(mat, "MapwarPortrait", version)
    if not library.save_loaded_asset(mat):
        raise RuntimeError("Could not save the character portrait material")


def prepare_paved_street():
    library = unreal.EditorAssetLibrary
    path = "/Game/Generated/M_PavedStreet"
    if library.does_asset_exist(path):
        mat = library.load_asset(path)
        if library.get_metadata_tag(mat, "MapwarPavement") == "1":
            return
    else:
        mat = library.duplicate_asset("/Game/Generated/M_District", path)
    edit = unreal.MaterialEditingLibrary
    field = edit.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D)
    field.set_editor_property("parameter_name", "PavingDirection")
    field.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture"))
    uv = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    detail = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
    detail.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    inputs = []
    for name in ("MapUV", "Field"):
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", name)
        inputs.append(entry)
    detail.set_editor_property("inputs", inputs)
    detail.set_editor_property("code", """
        float2 m = (MapUV - 0.5) * 500.0;
        float2 axis = float2(cos(Field.r * 3.141593), sin(Field.r * 3.141593));
        float2 p = float2(dot(m, axis), dot(m, float2(-axis.y, axis.x)));
        float footprint = max(length(ddx(m)), length(ddy(m)));
        float aa = max(0.001, footprint * 0.5);
        float shade;
        if (Field.b > 0.65) {
            float dist = length((frac(p / 0.060 + 0.5) - 0.5) * 0.060);
            shade = 0.14 * (1.0 - smoothstep(0.010-aa, 0.010+aa, dist));
        } else if (Field.b > 0.1) {
            float dist = abs(frac(p.y / 0.075 + 0.5) - 0.5) * 0.075;
            shade = 0.14 * (1.0 - smoothstep(0.009-aa, 0.009+aa, dist));
        } else {
            float2 tile = p / float2(0.30, 0.15);
            tile.x += 0.5 * frac(floor(tile.y) * 0.5) * 2.0;
            float2 edge = abs(frac(tile + 0.5) - 0.5) * float2(0.30, 0.15);
            shade = -0.32 * (1.0 - smoothstep(0.003-aa, 0.003+aa, min(edge.x, edge.y)));
        }
        float fade = 1.0 - smoothstep(0.008, 0.035, footprint);
        return 1.0 + Field.g * fade * shade;
    """)
    edit.connect_material_expressions(uv, "", detail, "MapUV")
    edit.connect_material_expressions(field, "RGB", detail, "Field")
    for prop in (unreal.MaterialProperty.MP_BASE_COLOR, unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        original = edit.get_material_property_input_node(mat, prop)
        result = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        edit.connect_material_expressions(original, "", result, "A")
        edit.connect_material_expressions(detail, "", result, "B")
        edit.connect_material_property(result, "", prop)
    edit.recompile_material(mat)
    library.set_metadata_tag(mat, "MapwarPavement", "1")
    if not library.save_loaded_asset(mat):
        raise RuntimeError("Could not save the pavement material")


def prepare_survey_photo():
    library = unreal.EditorAssetLibrary
    path = "/Game/Generated/M_SurveyPhoto"
    if library.does_asset_exist(path):
        mat = library.load_asset(path)
        if library.get_metadata_tag(mat, "MapwarPhotoUV") == "1":
            return
    else:
        mat = library.duplicate_asset("/Game/Generated/M_District", path)
    edit = unreal.MaterialEditingLibrary
    nodes = [edit.get_material_property_input_node(mat, unreal.MaterialProperty.MP_BASE_COLOR)]
    while nodes:
        node = nodes.pop()
        if isinstance(node, unreal.MaterialExpressionTextureSampleParameter2D) and str(node.get_editor_property("parameter_name")) == "Surface":
            break
        nodes.extend(child for child in edit.get_inputs_for_material_expression(mat, node) if child is not None)
    else:
        raise RuntimeError("Survey master is missing the Surface texture")
    coarse = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    fine = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    fine.set_editor_property("coordinate_index", 1)
    fine.set_editor_property("u_tiling", 1/1024)
    fine.set_editor_property("v_tiling", 1/1024)
    uv = edit.create_material_expression(mat, unreal.MaterialExpressionAdd)
    edit.connect_material_expressions(coarse, "", uv, "A")
    edit.connect_material_expressions(fine, "", uv, "B")
    edit.connect_material_expressions(uv, "", node, "UVs")
    edit.recompile_material(mat)
    library.set_metadata_tag(mat, "MapwarPhotoUV", "1")
    if not library.save_loaded_asset(mat):
        raise RuntimeError("Could not save the survey photo material")


def prepare_untextured_wall():
    """Give footprint-only walls a matte mineral finish in metres."""
    path = "/Game/Generated/M_UntexturedWall"
    library, edit = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    if library.does_asset_exist(path):
        return
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        "M_UntexturedWall", "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    finish = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
    finish.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    coords = []
    for index, name in enumerate(("WallUV", "EdgeDistances")):
        uv = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
        uv.set_editor_property("coordinate_index", index)
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        coords.append((uv, pin))
    finish.set_editor_property("inputs", [pin for uv, pin in coords])
    normal = unreal.CustomOutput()
    normal.set_editor_property("output_name", "FinishNormal")
    normal.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    finish.set_editor_property("additional_outputs", [normal])
    finish.set_editor_property("code", """
        float2 p = WallUV;
        float2 pitch = float2(2.8, 1.15);
        float2 panel = p / pitch;
        float2 fromJoint = (frac(panel + .5) - .5) * pitch;
        float2 footprint = max(fwidth(p), .002);
        float2 fade = 1. - smoothstep(.025, .18, footprint);
        float2 groove = (1. - smoothstep(.005, .026 + footprint * .5, abs(fromJoint))) * fade;
        float tallWall = smoothstep(1.2, 2.4, EdgeDistances.x + EdgeDistances.y);
        float joint = max(groove.x, groove.y) * tallWall;
        float rim = (1. - smoothstep(0., .10, EdgeDistances.y)) * tallWall;
        float foot = 1. - smoothstep(0., 1.1, EdgeDistances.x);
        float2 slope = -.24 * sign(fromJoint) * groove * tallWall;
        FinishNormal = normalize(float3(slope.x, slope.y + .42 * rim, 1.));
        float variation = sin(dot(floor(panel), float2(7.31, 3.17))) * .016 * tallWall;
        float mineral = .29 + variation - .033 * joint - .047 * foot;
        return mineral * float3(1.04, 1.015, .965);
    """)
    for uv, pin in coords:
        if not edit.connect_material_expressions(uv, "", finish, str(pin.get_editor_property("input_name"))):
            raise RuntimeError("Could not connect exterior surface coordinates")
    rough = edit.create_material_expression(mat, unreal.MaterialExpressionConstant)
    rough.set_editor_property("r", .88)
    for node, output, prop in ((finish, "", unreal.MaterialProperty.MP_BASE_COLOR),
                               (finish, "FinishNormal", unreal.MaterialProperty.MP_NORMAL),
                               (rough, "", unreal.MaterialProperty.MP_ROUGHNESS)):
        if not edit.connect_material_property(node, output, prop):
            raise RuntimeError("Could not connect the exterior surface finish")
    edit.recompile_material(mat)
    if not library.save_loaded_asset(mat):
        raise RuntimeError("Could not save the untextured wall material")


def prepare_tree(outdoor=False):
    name = "M_SummerFoliage" if outdoor else "M_StreetTree"
    path = "/Game/Generated/" + name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        return
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("opacity_mask_clip_value", .35)
    edit = unreal.MaterialEditingLibrary
    surface = edit.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D)
    surface.set_editor_property("parameter_name", "Surface")
    surface.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture"))
    edit.connect_material_property(surface, "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
    edit.connect_material_property(surface, "A", unreal.MaterialProperty.MP_OPACITY_MASK)
    if outdoor:
        mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        # Let sunlight through leaves; the photographed branches and trunks stay opaque.
        transmit = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
        pigment = unreal.CustomInput()
        pigment.set_editor_property("input_name", "Albedo")
        transmit.set_editor_property("inputs", [pigment])
        transmit.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        transmit.set_editor_property("code", "return Albedo * .55 * saturate(8. * (Albedo.g - Albedo.r));")
        edit.connect_material_expressions(surface, "RGB", transmit, "Albedo")
        edit.connect_material_property(transmit, "", unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    else:
        sky = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        sky.set_editor_property("const_b", 1100.0)
        edit.connect_material_expressions(surface, "RGB", sky, "A")
        edit.connect_material_property(sky, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(mat)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("Could not save the street tree material")


def prepare_pulse_flash():
    path = "/Game/Generated/M_PulseFlash"
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        return
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    sprite = unreal.AssetImportTask()
    content = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()))
    sprite.filename = str(texture_import_source(content / "District/FPS/pulse-flash.png"))
    sprite.destination_path = "/Game/Generated"
    sprite.destination_name = "T_PulseFlash"
    sprite.automated = sprite.replace_existing = sprite.save = True
    tools.import_asset_tasks([sprite])
    texture = unreal.load_asset("/Game/Generated/T_PulseFlash")
    if not texture:
        raise RuntimeError("Could not import the pulse flash texture")
    texture.set_editor_property("address_x", unreal.TextureAddress.TA_CLAMP)
    texture.set_editor_property("address_y", unreal.TextureAddress.TA_CLAMP)
    unreal.EditorAssetLibrary.save_loaded_asset(texture)
    mat = tools.create_asset(
        "M_PulseFlash", "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    edit = unreal.MaterialEditingLibrary
    def node(kind):
        return edit.create_material_expression(mat, kind)
    connect = edit.connect_material_expressions
    surface = node(unreal.MaterialExpressionTextureSample)
    surface.set_editor_property("texture", texture)
    # Scale around the muzzle while keeping the camera-facing quad at its maximum size.
    uv = node(unreal.MaterialExpressionTextureCoordinate)
    center = node(unreal.MaterialExpressionSubtract)
    center.set_editor_property("const_b", .5)
    connect(uv, "", center, "A")
    scale = node(unreal.MaterialExpressionScalarParameter)
    scale.set_editor_property("parameter_name", "UVScale")
    scale.set_editor_property("default_value", 1.)
    product = node(unreal.MaterialExpressionMultiply)
    connect(center, "", product, "A")
    connect(scale, "", product, "B")
    coords = node(unreal.MaterialExpressionAdd)
    coords.set_editor_property("const_b", .5)
    connect(product, "", coords, "A")
    connect(coords, "", surface, "Coordinates")
    brightness = node(unreal.MaterialExpressionScalarParameter)
    brightness.set_editor_property("parameter_name", "Brightness")
    glow = node(unreal.MaterialExpressionMultiply)
    connect(surface, "RGB", glow, "A")
    connect(brightness, "", glow, "B")
    edit.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.connect_material_property(surface, "A", unreal.MaterialProperty.MP_OPACITY)
    edit.recompile_material(mat)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("Could not save the pulse flash material")


def prepare_pulse_trail():
    if unreal.EditorAssetLibrary.does_asset_exist("/Game/Generated/M_PulseTrail"):
        return
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        "M_PulseTrail", "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)
    edit = unreal.MaterialEditingLibrary
    color = edit.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    glow = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    glow.set_editor_property("const_b", 9000.)
    if not edit.connect_material_expressions(color, "", glow, "A"):
        raise RuntimeError("Could not connect the trail vertex colors")
    edit.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.connect_material_property(color, "A", unreal.MaterialProperty.MP_OPACITY)
    edit.recompile_material(mat)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("Could not save the pulse trail material")


def prepare_rocket_smoke():
    name = "M_RocketSmoke"
    library, edit = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    if library.does_asset_exist("/Game/Generated/" + name):
        return
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)
    color = edit.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    exposure = edit.create_material_expression(mat, unreal.MaterialExpressionEyeAdaptation)
    tint = edit.create_material_expression(mat, unreal.MaterialExpressionDivide)
    edit.connect_material_expressions(color, "", tint, "A")
    edit.connect_material_expressions(exposure, "", tint, "B")
    uv = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    puff = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
    puff.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    coords, density = unreal.CustomInput(), unreal.CustomInput()
    coords.set_editor_property("input_name", "UV")
    density.set_editor_property("input_name", "Density")
    puff.set_editor_property("inputs", [coords, density])
    puff.set_editor_property("code", """
        float2 p = 2 * UV - 1;
        float2 a = (p - float2(.18,.12)) * float2(1.45,1.65);
        float2 b = (p + float2(.23,.12)) * float2(1.65,1.48);
        float soft = saturate(1 - dot(p,p));
        return Density * soft * (.36*soft + .38*saturate(1-dot(a,a)) + .26*saturate(1-dot(b,b)));""")
    edit.connect_material_expressions(uv, "", puff, "UV")
    edit.connect_material_expressions(color, "A", puff, "Density")
    edit.connect_material_property(tint, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.connect_material_property(puff, "", unreal.MaterialProperty.MP_OPACITY)
    edit.recompile_material(mat)
    if not library.save_loaded_asset(mat):
        raise RuntimeError("Could not save the rocket smoke material")


def prepare_river_water():
    name = "M_RiverWater"
    library, edit = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    path = "/Game/Generated/" + name
    if library.does_asset_exist(path):
        mat = library.load_asset(path)
        if library.get_metadata_tag(mat, "MapwarRiverShader") == "2":
            return
        edit.delete_all_material_expressions(mat)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("tangent_space_normal", False)
    uv = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    time = edit.create_material_expression(mat, unreal.MaterialExpressionTime)
    slope = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
    slope.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for key in ("Metres", "Seconds"):
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", key)
        inputs.append(entry)
    slope.set_editor_property("inputs", inputs)
    slope.set_editor_property("code", """
        // Bend coherent ripple groups around broader, slowly travelling eddies.
        // Their amplitudes vary locally, breaking up regularly crossed wave crests.
        float2 p = Metres + Seconds*float2(.13,-.07);
        float a = sin(dot(p,float2(.81,.36)) + .8*sin(dot(p,float2(.21,-.39))));
        float b = sin(dot(p,float2(-.53,.67)) + .7*sin(dot(p,float2(.41,.18))));
        float c = sin(dot(p,float2(.29,-.42)) + .65*a);
        float2 q = Metres + float2(a+.45*c, b-.6*a)*.61;
        float2 dirA = float2(2.4,4.8), dirB = float2(-1.8,7.3), dirC = float2(6.1,12.1);
        float3 phase = float3(dot(q,dirA)+Seconds*1.36+.7*b,
                              dot(q,dirB)-Seconds*1.82+.9*c,
                              dot(q,dirC)+Seconds*2.19+1.4*a);
        float3 group = float3(.68+.32*b, .50+.44*c, .55+.39*a);
        float3 s = cos(phase)*group*saturate(1.0-fwidth(phase)/3.14);
        float2 gradient = s.x*.0125*dirA + s.y*.0065*dirB + s.z*.003*dirC;
        return normalize(float3(-gradient, 1.0));""")
    edit.connect_material_expressions(uv, "", slope, "Metres")
    edit.connect_material_expressions(time, "", slope, "Seconds")
    edit.connect_material_property(slope, "", unreal.MaterialProperty.MP_NORMAL)
    color = edit.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
    color.set_editor_property("constant", unreal.LinearColor(.027, .082, .086))
    edit.connect_material_property(color, "", unreal.MaterialProperty.MP_BASE_COLOR)
    # Keep the water visible on shaded quays under the fixed outdoor exposure.
    fill = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    fill.set_editor_property("const_b", 950.0)
    edit.connect_material_expressions(color, "", fill, "A")
    edit.connect_material_property(fill, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    for prop, value in ((unreal.MaterialProperty.MP_ROUGHNESS, .21), (unreal.MaterialProperty.MP_SPECULAR, .28)):
        scalar = edit.create_material_expression(mat, unreal.MaterialExpressionConstant)
        scalar.set_editor_property("r", value)
        edit.connect_material_property(scalar, "", prop)
    edit.recompile_material(mat)
    library.set_metadata_tag(mat, "MapwarRiverShader", "2")
    if not library.save_loaded_asset(mat):
        raise RuntimeError("Could not save the river water material")


def configure_garden_pool(mat, edit):
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_SINGLE_LAYER_WATER)
    mat.set_editor_property("refraction_method", unreal.RefractionMode.RM_PIXEL_NORMAL_OFFSET)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("tangent_space_normal", True)
    prop = unreal.MaterialProperty

    def scalar(value, x, y):
        node = edit.create_material_expression(mat, unreal.MaterialExpressionConstant, x, y)
        node.set_editor_property("r", value)
        return node

    def colour(rgb, x, y):
        node = edit.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, x, y)
        node.set_editor_property("constant", unreal.LinearColor(*rgb))
        return node

    def bind(node, target, pin):
        if not edit.connect_material_expressions(node, "", target, pin):
            raise RuntimeError(f"Could not bind garden pool input {pin}")

    def surface(node, pin):
        if not edit.connect_material_property(node, "", pin):
            raise RuntimeError(f"Could not bind garden pool property {pin}")

    # Dielectric F0 = ((1.333 - 1) / (1.333 + 1))^2; UE Specular = F0 / .08.
    # Opacity blends the lit top surface with volume transport in Single Layer Water.
    black = colour((0., 0., 0.), -280, -530)
    surface(black, prop.MP_BASE_COLOR)
    surface(black, prop.MP_EMISSIVE_COLOR)
    surface(scalar(.255, -280, -420), prop.MP_SPECULAR)
    surface(scalar(.045, -280, -330), prop.MP_ROUGHNESS)
    surface(scalar(0., -280, -240), prop.MP_OPACITY)
    # On a flat, shallow pool, the scene-colour offset follows the small
    # ripple slopes. A constant screen offset would project distant banks and
    # duplicate floating lilies onto the bed, especially in the aerial view.
    surface(scalar(1.11, -280, -150), prop.MP_REFRACTION)

    uv = edit.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -880, 20)
    time = edit.create_material_expression(mat, unreal.MaterialExpressionTime, -880, 140)
    def animated(name, output, code, y):
        node = edit.create_material_expression(mat, unreal.MaterialExpressionCustom, -570, y)
        node.set_editor_property("description", name)
        node.set_editor_property("output_type", output)
        inputs = []
        for label in ("Metres", "Seconds"):
            entry = unreal.CustomInput()
            entry.set_editor_property("input_name", label)
            inputs.append(entry)
        node.set_editor_property("inputs", inputs)
        node.set_editor_property("code", code)
        bind(uv, node, "Metres")
        bind(time, node, "Seconds")
        return node

    normal = animated("Capillary waves and fountain impacts", unreal.CustomMaterialOutputType.CMOT_FLOAT3, """
        float2 p = Metres;
        float2 q = p + .14 * float2(sin(p.y * .66 + Seconds * .21), sin(p.x * .81 - Seconds * .19));
        float3 phase = float3(dot(q, float2(2.9, 1.4)) - Seconds * 1.4,
                              dot(q, float2(-3.1, 5.6)) - Seconds * 1.9,
                              dot(q, float2(8.8, 9.1)) + Seconds * 2.8);
        float3 wave = cos(phase) * saturate(1.0 - fwidth(phase) / 3.14159);
        float2 slope = wave.x * float2(.010, .005) + wave.y * float2(-.004, .007)
                     + wave.z * float2(.002, .002);

        // Fold the basin into eight sectors to locate the nearest actual jet.
        // Only its lower bowl has impacts at radii 1.92 and 2.30 m.
        float2 centre = p - float2(0, -3);
        if (dot(centre, centre) < 7.0)
        {
            float theta = floor((atan2(centre.y, centre.x) + 3.14159) / .785398) * .785398
                        - 3.14159 + .392699;
            float2 ray = float2(cos(theta), sin(theta));
            [unroll] for (int i = 0; i < 2; ++i)
            {
                float2 delta = centre - ray * (1.92 + .38 * i);
                float radius = length(delta);
                float ring = 21.0 * radius - Seconds * 5.6 + i * 1.9;
                float envelope = 1.0 - smoothstep(.12, .67, radius);
                slope += delta / max(radius, .035) * (.038 * envelope * cos(ring)
                       * saturate(1.0 - fwidth(ring) / 3.14159));
            }
        }
        return normalize(float3(-slope, 1.0));
    """, -90)
    surface(normal, prop.MP_NORMAL)

    # Coefficients are per centimetre. Shallow tile remains visible while a
    # longer optical path absorbs more red light. The scene supplies the reflection.
    volume = edit.create_material_expression(mat, unreal.MaterialExpressionSingleLayerWaterMaterialOutput, -45, 390)
    bind(colour((.00032, .00066, .00072), -335, 290), volume, "ScatteringCoefficients")
    bind(colour((.0090, .0035, .0019), -335, 405), volume, "AbsorptionCoefficients")
    bind(scalar(.08, -335, 525), volume, "PhaseG")
    caustic = animated("Rippled light on the pool bed", unreal.CustomMaterialOutputType.CMOT_FLOAT1, """
        float2 q = Metres + .15 * sin(Metres.yx * 2.4 + Seconds * float2(.62, -.45));
        float2 phase = float2(dot(q, float2(11, 3)) - Seconds * 1.0,
                              dot(q, float2(-4, 12)) + Seconds * .78);
        float band = abs(sin(phase.x) + .84 * sin(phase.y));
        float lines = (1.0 - smoothstep(.06, .25, band))
                    * saturate(1.0 - max(fwidth(phase.x), fwidth(phase.y)) / 2.5);
        return .99 + .18 * lines;
    """, 630)
    bind(caustic, volume, "ColorScaleBehindWater")


def configure_garden_jets(mat, edit):
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", False)
    shade = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
    shade.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    sources = [("Metres", unreal.MaterialExpressionTextureCoordinate),
               ("Seconds", unreal.MaterialExpressionTime), ("ViewDir", unreal.MaterialExpressionCameraVectorWS),
               ("SunDir", unreal.MaterialExpressionSkyAtmosphereLightDirection),
               ("SurfaceNormal", unreal.MaterialExpressionPixelNormalWS)]
    inputs = []
    for key, _ in sources:
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", key)
        inputs.append(entry)
    shade.set_editor_property("inputs", inputs)
    for key, expression in sources:
        source = edit.create_material_expression(mat, expression)
        if not edit.connect_material_expressions(source, "", shade, key):
            raise RuntimeError(f"Could not bind garden jet input {key}")
    # UV.y is height in metres. Moving streaks follow the falling sheet at
    # a constant world speed on each curved spout, in front of the stone.
    code = """
        float3 N = normalize(SurfaceNormal);
        float3 V = normalize(ViewDir);
        float3 H = normalize(V + normalize(SunDir));
        float rim = pow(1.0 - saturate(abs(dot(N,V))), 2.0);
        float phase = Metres.y*19.0 + Seconds*11.0 + 2.6*sin(Metres.x*3.4);
        float crest = smoothstep(.48,.97,sin(phase)) * saturate(1.0-fwidth(phase)/3.14);
        float glint = pow(saturate(dot(N,H)), 24.0);
        float3 light = lerp(float3(650,2900,3300),float3(5100,7400,7600),rim);
        light += float3(4600,5000,4900)*(glint + crest*(.25+.45*rim));
        return float4(light, saturate(.28 + .29*rim + .18*crest + .18*glint));
    """
    shade.set_editor_property("code", code)
    for channels, prop in [("rgb", unreal.MaterialProperty.MP_EMISSIVE_COLOR), ("a", unreal.MaterialProperty.MP_OPACITY)]:
        mask = edit.create_material_expression(mat, unreal.MaterialExpressionComponentMask)
        for channel in "rgba":
            mask.set_editor_property(channel, channel in channels)
        if not (edit.connect_material_expressions(shade, "", mask, "") and edit.connect_material_property(mask, "", prop)):
            raise RuntimeError(f"Could not bind garden jet output {channels}")


def prepare_garden_water(jets=False):
    name = "M_GardenJets" if jets else "M_GardenWater"
    library, edit = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    version = "1" if jets else "5"
    path = "/Game/Generated/" + name
    if library.does_asset_exist(path):
        mat = library.load_asset(path)
        if library.get_metadata_tag(mat, "MapwarGardenWater") == version:
            return
        # Snapshot the graph before deleting nodes; the UE 5.8 bulk removal
        # mutates its own iterator and can leave old output pins behind.
        for expression in edit.get_material_expressions(mat):
            edit.delete_material_expression(mat, expression)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    if jets:
        configure_garden_jets(mat, edit)
    else:
        configure_garden_pool(mat, edit)
    edit.recompile_material(mat)
    library.set_metadata_tag(mat, "MapwarGardenWater", version)
    if not library.save_loaded_asset(mat):
        raise RuntimeError("Could not save " + name)


def prepare_district_boundary():
    name = "M_DistrictBoundary"
    if unreal.EditorAssetLibrary.does_asset_exist("/Game/Generated/" + name):
        return
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, "/Game/Generated", unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)
    edit = unreal.MaterialEditingLibrary
    color = edit.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    glow = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    glow.set_editor_property("const_b", 6500.)
    if not (edit.connect_material_expressions(color, "", glow, "A") and
            edit.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR) and
            edit.connect_material_property(color, "A", unreal.MaterialProperty.MP_OPACITY)):
        raise RuntimeError("Could not connect the district boundary material")
    edit.recompile_material(mat)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("Could not save the district boundary material")


def prepare_facades():
    content = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()))
    with (content / "District" / "district.mesh").open("rb") as mesh:
        magic, sections = struct.unpack("<4sI", mesh.read(8))
    if magic != b"MW04":
        return
    destination = "/Game/Generated/Facades"
    source = Path(tempfile.gettempdir()) / "mapwar-geo" / "facade-atlases"
    manifest = content / "District" / "facades.json"
    digests = json.loads(manifest.read_bytes()) if manifest.exists() else {}
    for i in range(sections - 9):
        name = f"Kannai_{i}"
        asset_path = f"{destination}/{name}"
        filename = name + (".png" if name + ".png" in digests else ".jpg")
        expected = digests.get(filename, digests.get(name))
        if unreal.EditorAssetLibrary.does_asset_exist(asset_path) and not os.getenv("MAPWAR_REIMPORT_FACADES"):
            if not expected:
                continue
            asset = unreal.EditorAssetLibrary.load_asset(asset_path)
            if unreal.EditorAssetLibrary.get_metadata_tag(asset, "MapwarSourceHash") == expected:
                continue
        path = source / filename
        if not path.is_file():
            raise RuntimeError(f"Run Tools/build_district.py to rebuild the facade photographs: {path}")
        task = unreal.AssetImportTask()
        task.filename = str(texture_import_source(path))
        task.destination_path = destination
        task.automated = True
        task.replace_existing = True
        task.save = True
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        if not unreal.EditorAssetLibrary.does_asset_exist(f"{destination}/{name}"):
            raise RuntimeError(f"Could not import facade {name}")
        asset = unreal.EditorAssetLibrary.load_asset(asset_path)
        asset.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
        if expected:
            unreal.EditorAssetLibrary.set_metadata_tag(asset, "MapwarSourceHash", expected)
        unreal.EditorAssetLibrary.save_loaded_asset(asset)


def prepare_summer_clouds():
    path = "/Game/Generated/MI_SummerClouds"
    library, edit = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    parent = unreal.load_asset("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst")
    if not parent:
        raise RuntimeError("Missing engine volumetric cloud material")
    instance = unreal.load_asset(path) if library.does_asset_exist(path) else None
    if not instance:
        instance = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            "MI_SummerClouds", "/Game/Generated", unreal.MaterialInstanceConstant,
            unreal.MaterialInstanceConstantFactoryNew())
    changed = False
    if instance.get_editor_property("parent") != parent:
        edit.set_material_instance_parent(instance, parent)
        changed = True
    for name, value in (("Layout_CloudGlobalScale", 125.), ("Cloud_GlobalCoverage", -.19), ("Cloud_GlobalDensity", .034)):
        if abs(edit.get_material_instance_scalar_parameter_value(instance, name)-value) > 1e-6:
            edit.set_material_instance_scalar_parameter_value(instance, name, value)
            changed = True
    # The four channels select low, middle, high and storm cloud profiles.
    vectors = {
        "Layout_CloudType": unreal.LinearColor(1.10, .14, .20, 0.),
        "Noise_Strength": unreal.LinearColor(.90, .20, .08, 2.5),
        "Cloud_AlbedoColor": unreal.LinearColor(.99, .99, .98, .45),
    }
    for name, value in vectors.items():
        if edit.get_material_instance_vector_parameter_value(instance, name) != value:
            edit.set_material_instance_vector_parameter_value(instance, name, value)
            changed = True
    if not edit.get_material_instance_static_switch_parameter_value(instance, "UseNoise3"):
        edit.set_material_instance_static_switch_parameter_value(instance, "UseNoise3", True)
        changed = True
    if changed and not library.save_loaded_asset(instance):
        raise RuntimeError("Could not save summer cloud material")


def prepare_sound(name):
    content = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()))
    source = content / "District" / (name + ".wav")
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    path = "/Game/Generated/" + name
    library = unreal.EditorAssetLibrary
    if library.does_asset_exist(path):
        asset = library.load_asset(path)
        if library.get_metadata_tag(asset, "MapwarSourceHash") == digest:
            return
    task = unreal.AssetImportTask()
    task.filename = str(source)
    task.destination_path = "/Game/Generated"
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    if not task.imported_object_paths:
        raise RuntimeError(f"Could not import sound {name}")
    asset = library.load_asset(path)
    library.set_metadata_tag(asset, "MapwarSourceHash", digest)
    if not library.save_loaded_asset(asset):
        raise RuntimeError(f"Could not save sound {name}")


def prepare_nox_voice():
    content = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()))
    folder = content / "District" / "Voice"
    manifest = folder / "nox-bank.json"
    if not manifest.is_file():
        raise RuntimeError("Generate the Nox voice bank with Tools/Voice/build_nox.py before building")
    library = unreal.EditorAssetLibrary
    for line in json.loads(manifest.read_text(encoding="utf-8"))["lines"]:
        name = "nox_" + line["id"]
        source = folder / (name + ".wav")
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        if digest != line["sha256"]:
            raise RuntimeError(f"Nox voice source checksum mismatch: {name}")
        path = "/Game/Generated/Nox/" + name
        if library.does_asset_exist(path):
            asset = library.load_asset(path)
            if library.get_metadata_tag(asset, "MapwarSourceHash") == digest:
                continue
        task = unreal.AssetImportTask()
        task.filename = str(source)
        task.destination_path = "/Game/Generated/Nox"
        task.automated = True
        task.replace_existing = True
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        if not task.imported_object_paths:
            raise RuntimeError(f"Could not import Nox voice {name}")
        asset = library.load_asset(path)
        asset.set_editor_property("compression_quality", 100)
        asset.set_editor_property("sound_asset_compression_type", unreal.SoundAssetCompressionType.PCM)
        asset.set_editor_property("loading_behavior", unreal.SoundWaveLoadingBehavior.FORCE_INLINE)
        library.set_metadata_tag(asset, "MapwarSourceHash", digest)
        library.set_metadata_tag(asset, "MapwarVoiceText", line["text"])
        library.set_metadata_tag(asset, "MapwarVoiceSource", "AI-generated original voice. Built with Fish Audio.")
        if not library.save_loaded_asset(asset):
            raise RuntimeError(f"Could not save Nox voice {name}")


# UnrealEditor -game uses the prepared assets without an editor world.
if not unreal.SystemLibrary.parse_param(unreal.SystemLibrary.get_command_line(), "game"):
    prepare()
    prepare_street_detail()
    prepare_photo_fill()
    prepare_character_portrait()
    prepare_character_portrait(capture_without_velocity=True)
    prepare_character_portrait(gpu_skin=True)
    prepare_toy_enamel()
    prepare_paved_street()
    prepare_survey_photo()
    prepare_untextured_wall()
    prepare_tree()
    prepare_tree(outdoor=True)
    prepare_river_water()
    prepare_garden_water()
    prepare_garden_water(jets=True)
    prepare_district_boundary()
    prepare_pulse_flash()
    prepare_pulse_trail()
    prepare_rocket_smoke()
    prepare_summer_clouds()
    prepare_facades()
    prepare_nox_voice()
    for name in ("pulse_reflection", "pulse_impact", "chime", "landing"):
        prepare_sound(name)
    content = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()))
    for pattern in ("step_*.wav", "weapon_*.wav", "feedback_*.wav"):
        for source in sorted((content / "District").glob(pattern)):
            prepare_sound(source.stem)
